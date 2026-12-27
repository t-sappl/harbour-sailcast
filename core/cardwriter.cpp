// SPDX-License-Identifier: GPL-3.0-or-later
#include "cardwriter.h"

#include <functional>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QRunnable>
#include <QStorageInfo>
#include <QThreadPool>

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "localfolders.h"

// The thread reaches the writer as long as it lives (as DownloadManager::VerifyShared)
struct CardWriter::Shared
{
    QMutex mutex;
    CardWriter *target = nullptr;

    void post(const std::function<void(CardWriter *)> &send)
    {
        QMutexLocker lock(&mutex);
        if (target) {
            send(target);       // another thread: the signal is queued
        }
    }
};

class CardWriter::Task : public QRunnable
{
public:
    explicit Task(const std::function<void()> &work) : m_work(work) {}
    void run() override { m_work(); }
private:
    std::function<void()> m_work;
};

namespace {
const int SlowMs = 300;

int problemsOf(const QString &cardRoot, int error)
{
    int problems = (error == ENOSPC || error == EDQUOT) ? CardWriter::NoSpace : 0;
    if (cardRoot.isEmpty()) {
        return problems;
    }
    const QStorageInfo info(cardRoot);
    if (!QFileInfo(cardRoot).isDir() || !info.isValid()
            || QDir::cleanPath(info.rootPath()) != QDir::cleanPath(cardRoot)) {
        return CardWriter::CardLost;
    }
    if (info.isReadOnly()) {
        return CardWriter::ReadOnly;
    }
    if (info.bytesAvailable() >= 0 && info.bytesAvailable() < 5 * 1024 * 1024) {
        problems |= CardWriter::NoSpace;
    }
    return problems;
}
}

CardWriter::File::~File()
{
    if (fd >= 0) {
        ::close(fd);
    }
}

CardWriter::CardWriter(QObject *parent)
    : QObject(parent)
    , m_shared(new Shared)
    , m_pool(new QThreadPool)
{
    m_shared->target = this;
    m_pool->setMaxThreadCount(1);       // one thread: the order of the calls stays
}

CardWriter::~CardWriter()
{
    {
        QMutexLocker lock(&m_shared->mutex);
        m_shared->target = nullptr;
    }
    // A card that does not answer must not keep the app from closing: the thread is left behind
    if (m_pool->waitForDone(2000)) {
        delete m_pool;
    } else {
        qWarning("Downloads: a card does not take the data - not waiting for it");
    }
}

bool CardWriter::waitForDone(int msecs)
{
    return m_pool->waitForDone(msecs);
}

CardWriter::FilePtr CardWriter::open(qint64 episodeId, const QString &path, const QString &cardRoot)
{
    FilePtr file(new File);
    file->token = ++m_lastToken;
    file->episodeId = episodeId;
    file->path = path;
    file->cardRoot = cardRoot;
    const QSharedPointer<Shared> shared = m_shared;
    m_pool->start(new Task([shared, file]() {
        QElapsedTimer clock;
        clock.start();
        file->fd = ::open(QFile::encodeName(file->path).constData(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0666);
        int error = file->fd < 0 ? errno : 0;
        struct stat info;
        if (file->fd >= 0 && ::fstat(file->fd, &info) != 0) {
            error = errno;
            ::close(file->fd);
            file->fd = -1;
        }
        const bool ok = file->fd >= 0;
        file->failed = !ok;
        const qint64 size = ok ? qint64(info.st_size) : 0;
        const int problems = ok ? 0 : problemsOf(file->cardRoot, error);
        if (clock.elapsed() > SlowMs) {
            qInfo("Downloads: opening a file on the card took %lld ms", (long long)clock.elapsed());
        }
        shared->post([=](CardWriter *w) { emit w->opened(file->token, file->episodeId, ok, size, error, problems); });
    }));
    return file;
}

void CardWriter::write(const FilePtr &file, const QByteArray &data)
{
    file->pendingBytes += data.size();
    const QSharedPointer<Shared> shared = m_shared;
    m_pool->start(new Task([shared, file, data]() {
        if (file->failed || file->fd < 0) {
            file->pendingBytes -= data.size();
            return;
        }
        QElapsedTimer clock;
        clock.start();
        int error = 0;
        qint64 done = 0;
        while (done < data.size()) {
            const ssize_t n = ::write(file->fd, data.constData() + done, size_t(data.size() - done));
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                error = n < 0 ? errno : ENOSPC;
                break;
            }
            done += n;
        }
        const qint64 ms = clock.elapsed();
        file->writes += 1;
        if (ms > file->slowestWriteMs.load()) {
            file->slowestWriteMs = int(ms);
        }
        if (ms > SlowMs && !file->slowLogged) {
            file->slowLogged = true;
            qInfo("Downloads: writing %d KB to the card took %lld ms", int(data.size() / 1024), (long long)ms);
        }
        file->pendingBytes -= data.size();
        if (done < data.size()) {
            file->failed = true;
            const int problems = problemsOf(file->cardRoot, error);
            qInfo("Downloads: writing to the card failed (errno %d)", error);
            shared->post([=](CardWriter *w) { emit w->writeFailed(file->token, file->episodeId, problems); });
        } else {
            shared->post([=](CardWriter *w) { emit w->written(file->token, file->episodeId); });
        }
    }));
}

void CardWriter::truncate(const FilePtr &file)
{
    const QSharedPointer<Shared> shared = m_shared;
    m_pool->start(new Task([shared, file]() {
        if (file->fd >= 0 && ::ftruncate(file->fd, 0) != 0) {
            const int error = errno;
            file->failed = true;
            const int problems = problemsOf(file->cardRoot, error);
            qInfo("Downloads: a half download could not be emptied (errno %d)", error);
            shared->post([=](CardWriter *w) { emit w->writeFailed(file->token, file->episodeId, problems); });
        }
    }));
}

void CardWriter::finish(const FilePtr &file)
{
    const QSharedPointer<Shared> shared = m_shared;
    m_pool->start(new Task([shared, file]() {
        int handover = -1;
        int error = 0;
        if (!file->failed && file->fd >= 0) {
            handover = ::fcntl(file->fd, F_DUPFD_CLOEXEC, 0);
            if (handover < 0) {
                error = errno;
            } else {
                ::close(file->fd);      // not the last holder of the file: returns at once
                file->fd = -1;
            }
        }
        const bool ok = handover >= 0;
        const int problems = ok ? 0 : problemsOf(file->cardRoot, error);
        shared->post([=](CardWriter *w) { emit w->finished(file->token, file->episodeId, ok, handover, problems); });
    }));
}

void CardWriter::close(const FilePtr &file, bool remove)
{
    const QSharedPointer<Shared> shared = m_shared;
    m_pool->start(new Task([shared, file, remove]() {
        QElapsedTimer clock;
        clock.start();
        if (remove && file->fd >= 0 && ::ftruncate(file->fd, 0) != 0) {
            qInfo("Downloads: a half download could not be emptied (errno %d)", errno);
        }
        if (remove && LocalFolders::sysUnlink(QFile::encodeName(file->path).constData()) != 0 && errno != ENOENT) {
            qWarning("Downloads: %s not removed (errno %d)", qPrintable(QFileInfo(file->path).fileName()), errno);
        }
        if (file->fd >= 0) {
            ::close(file->fd);
            file->fd = -1;
        }
        file->failed = true;
        if (clock.elapsed() > SlowMs) {
            qInfo("Downloads: %s a half download on the card took %lld ms", remove ? "removing" : "closing",
                  (long long)clock.elapsed());
        }
        shared->post([=](CardWriter *w) { emit w->closed(file->episodeId); });
    }));
}

void CardWriter::closeDescriptor(int fd)
{
    m_pool->start(new Task([fd]() { ::close(fd); }));
}

void CardWriter::remove(qint64 episodeId, const QString &path)
{
    FilePtr file(new File);
    file->episodeId = episodeId;
    file->path = path;
    close(file, true);
}
