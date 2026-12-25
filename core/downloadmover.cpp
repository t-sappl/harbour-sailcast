// SPDX-License-Identifier: GPL-3.0-or-later
#include "downloadmover.h"
#include "localfolders.h"

#include <QAtomicInt>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QRunnable>
#include <QStorageInfo>
#include <QThreadPool>
#include <QWaitCondition>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "cardfolder.h"
#include "removablemedia.h"

// The worker reaches the mover only while it lives (same pattern as the
// card jobs of DownloadManager): the destructor clears `target` under the
// mutex and wakes a worker that waits for an answer
struct DownloadMover::Shared
{
    QMutex mutex;
    QWaitCondition answered;
    DownloadMover *target = nullptr;
    int answer = DownloadMover::Pending;
    QString finalTarget;
    QAtomicInt stop;            // MoveSummary::Stop, 0 = go on
};

namespace {
const char PartSuffix[] = ".part";
const qint64 FatLimit = 4294967295LL;          // largest file on vfat
const qint64 ChunkBytes = 1024 * 1024;
const qint64 SyncEvery = 64LL * 1024 * 1024;   // fdatasync + drop the written pages

QByteArray native(const QString &path)
{
    return QFile::encodeName(path);
}

// The folder is the root of a mounted file system right now (as in
// DownloadManager: a folder left behind or the parent file system is not)
bool isMountRoot(const QString &root)
{
    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        return false;
    }
    const QStorageInfo info(root);
    return info.isValid() && info.isReady() && QDir::cleanPath(info.rootPath()) == QDir::cleanPath(root);
}

// A card of an item is there as the known one, mounted and writable
bool cardThere(const QString &cardId, const QString &uuid, const QString &mount)
{
    if (cardId.isEmpty()) {
        return true;
    }
    return isMountRoot(mount) && RemovableMedia::usableNow(cardId, uuid);
}

// A card of an item that is not there any more (EIO / ENOENT of a vanished
// mount): only then a write error means "card removed"
bool cardGone(const QString &cardId, const QString &uuid, const QString &mount)
{
    return !cardId.isEmpty() && !cardThere(cardId, uuid, mount);
}

QString withEpisodeNumber(const QString &target, qint64 episodeId)
{
    const QFileInfo info(target);
    const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
    return info.absolutePath() + QLatin1Char('/') + info.completeBaseName()
            + QStringLiteral(" (%1)").arg(episodeId) + suffix;
}

bool exists(const QString &path)
{
    struct stat st;
    return ::stat(native(path).constData(), &st) == 0 || errno != ENOENT;
}

// fsync of a folder: makes a rename durable. vfat may answer EINVAL; that
// and "not supported" count as done.
int syncFolder(const QString &folder)
{
    const int fd = ::open(native(folder).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return errno;
    }
    int error = 0;
    if (::fsync(fd) != 0 && errno != EINVAL && errno != ENOTSUP && errno != EROFS) {
        error = errno;
    }
    ::close(fd);
    return error;
}

// Free bytes for an unprivileged writer (-1 = unknown)
qint64 freeAt(const QString &folder)
{
    struct statvfs st;
    if (::statvfs(native(folder).constData(), &st) != 0) {
        return -1;
    }
    return qint64(st.f_bavail) * qint64(st.f_frsize);
}

// Creates the folder of a target. On a card only below its mount point, one
// level at a time (mkdir, never mkpath): a card that went away makes it fail
// instead of creating folders on the phone below the empty mount point.
bool makeFolder(const QString &folder, const QString &mount, int *error)
{
    if (error) {
        *error = EIO;
    }
    if (LocalFolders::isProtected(folder)) {        // (478)
        return false;
    }
    if (QFileInfo(folder).isDir()) {
        return true;
    }
    if (mount.isEmpty()) {
        return QDir().mkpath(folder);
    }
    const QString root = QDir::cleanPath(mount);
    const QString clean = QDir::cleanPath(folder);
    if (!clean.startsWith(root + QLatin1Char('/')) || !isMountRoot(root)) {
        return false;
    }
    const QStringList parts = clean.mid(root.size() + 1).split(QLatin1Char('/'), QString::SkipEmptyParts);
    QString path = root;
    for (int i = 0; i < parts.size(); ++i) {
        path += QLatin1Char('/') + parts.at(i);
        if (::mkdir(native(path).constData(), 0755) != 0 && errno != EEXIST) {
            if (error) {
                *error = errno;
            }
            return false;
        }
    }
    return QFileInfo(folder).isDir();
}

ssize_t readSome(int fd, char *buffer, size_t size)
{
    for (;;) {
        const ssize_t n = ::read(fd, buffer, size);
        if (n >= 0 || errno != EINTR) {
            return n;
        }
    }
}

bool writeAll(int fd, const char *buffer, size_t size)
{
    while (size > 0) {
        const ssize_t n = ::write(fd, buffer, size);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        buffer += n;
        size -= size_t(n);
    }
    return true;
}

// (400, review) A folder a move may clean up on a card: a podcast folder
// directly in the current or a previous card folder, or a previous card
// folder itself or a folder above it - never the current card folder or a
// folder above it, never the mount point, never any other folder of the
// card (an archive folder there, Music, ...). Case ignored (vfat/exFAT).
// Only ever removed with rmdir when empty.
bool isCardCleanupFolder(const QString &folder, const QString &mountPoint)
{
    const QString mount = QDir::cleanPath(mountPoint);
    const QString clean = QDir::cleanPath(folder);
    if (mount.isEmpty() || !clean.startsWith(mount + QLatin1Char('/'), Qt::CaseInsensitive)) {
        return false;
    }
    const QString current = CardFolder::root(mount);
    if (CardFolder::sameOrAbove(clean, current)) {
        return false;
    }
    const QString parent = QFileInfo(clean).absolutePath();
    if (parent.compare(current, Qt::CaseInsensitive) == 0) {
        return true;
    }
    const QStringList previous = CardFolder::previous();
    for (int i = 0; i < previous.size(); ++i) {
        const QString old = QDir::cleanPath(mount + QLatin1Char('/') + previous.at(i));
        if (parent.compare(old, Qt::CaseInsensitive) == 0 || CardFolder::sameOrAbove(clean, old)) {
            return true;
        }
    }
    return false;
}

// The folder has no entries (0) or an error / entries (-1)
bool folderEmpty(const QString &folder)
{
    DIR *dir = ::opendir(native(folder).constData());
    if (!dir) {
        return false;
    }
    bool empty = true;
    while (struct dirent *entry = ::readdir(dir)) {
        const char *name = entry->d_name;
        if (!(name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0)))) {
            empty = false;
            break;
        }
    }
    ::closedir(dir);
    return empty;
}
} // namespace

// The worker of one job
class MoveJob : public QRunnable
{
public:
    MoveJob(const QSharedPointer<DownloadMover::Shared> &shared, const QList<MoveItem> &items, bool timing)
        : m_shared(shared), m_items(items), m_timing(timing) {}

    void run() override
    {
        QElapsedTimer total;
        total.start();
        removeOldParts();
        QByteArray buffer(int(ChunkBytes), Qt::Uninitialized);
        int index = 0;
        for (; index < m_items.size(); ++index) {
            if (m_shared->stop.load() != MoveSummary::None) {
                m_stop = m_shared->stop.load();
                break;
            }
            const MoveItem &item = m_items.at(index);
            // Both cards asked before each file (a card swapped in between)
            if (!cardThere(item.targetCard, item.targetUuid, item.targetMount)
                    || !cardThere(item.sourceCard, item.sourceUuid, item.sourceMount)) {
                m_stop = MoveSummary::CardRemoved;
                break;
            }
            if (item.rename) {
                moveByRename(index, item);
            } else if (item.cardRename) {
                moveByCardRename(index, item);
            } else {
                moveByCopy(index, item, buffer.data());
            }
            post("onItemDone", index);
            if (m_stop != MoveSummary::None) {
                ++index;    // that file is counted already
                break;
            }
        }
        m_notMoved += m_items.size() - index;
        qInfo("Move: %d moved, %d skipped, %d failed, %d not moved, %d old copies kept, stop %d, %lld MB in %lld ms",
              m_moved, m_skipped, m_failed, m_notMoved, m_oldKept, m_stop,
              (long long)(m_bytesMoved / (1024 * 1024)), (long long)total.elapsed());
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onFinished", Qt::QueuedConnection,
                                      Q_ARG(int, m_moved), Q_ARG(int, m_skipped), Q_ARG(int, m_failed),
                                      Q_ARG(int, m_notMoved), Q_ARG(int, m_oldKept), Q_ARG(int, m_stop),
                                      Q_ARG(qint64, m_bytesMoved), Q_ARG(QStringList, m_phoneFolders.toList()),
                                      Q_ARG(QStringList, m_cardFolders.toList()));
        }
    }

private:
    void post(const char *method, int index)
    {
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, method, Qt::QueuedConnection, Q_ARG(int, index));
        }
    }

    void progress(int index, qint64 bytes, qint64 size)
    {
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onProgress", Qt::QueuedConnection, Q_ARG(int, index),
                                      Q_ARG(qint64, bytes), Q_ARG(qint64, size));
        }
    }

    // Asks the GUI thread and waits for its answer. Pending = the app closes
    // (nothing is removed then: the database may or may not have the new path)
    int handshake(int index, QString *target, bool check = false)
    {
        QMutexLocker lock(&m_shared->mutex);
        if (!m_shared->target) {
            return DownloadMover::Pending;
        }
        m_shared->answer = DownloadMover::Pending;
        m_shared->finalTarget = *target;
        QMetaObject::invokeMethod(m_shared->target, "onReady", Qt::QueuedConnection, Q_ARG(int, index),
                                  Q_ARG(QString, *target), Q_ARG(bool, check));
        while (m_shared->answer == DownloadMover::Pending && m_shared->target) {
            m_shared->answered.wait(&m_shared->mutex, 500);
        }
        *target = m_shared->finalTarget;
        return m_shared->answer;
    }

    // (398, 14b) ".part" files a stopped move of the same episodes left at the
    // target: removed before the job starts (only names of this job, so a
    // resumable download's part file is never touched)
    void removeOldParts()
    {
        for (int i = 0; i < m_items.size(); ++i) {
            const MoveItem &item = m_items.at(i);
            if (item.rename || item.cardRename || !cardThere(item.targetCard, item.targetUuid, item.targetMount)) {
                continue;
            }
            const QString names[2] = { item.target + QLatin1String(PartSuffix),
                                       withEpisodeNumber(item.target, item.episodeId) + QLatin1String(PartSuffix) };
            for (int n = 0; n < 2; ++n) {
                if (LocalFolders::sysUnlink(native(names[n]).constData()) == 0) {
                    qInfo("Move: old part file removed: %s", qPrintable(QFileInfo(names[n]).fileName()));
                }
            }
        }
    }

    void moveByRename(int index, const MoveItem &item)
    {
        QElapsedTimer clock;
        clock.start();
        QString target = item.target;
        const int answer = handshake(index, &target);
        if (answer == DownloadMover::Pending) {
            m_stop = MoveSummary::Exit;
            ++m_notMoved;
            return;
        }
        if (answer == DownloadMover::Accept) {
            ++m_moved;
            m_bytesMoved += qMax<qint64>(0, item.bytes);
            const qint64 renameMs = clock.restart();
            syncFolder(QFileInfo(target).absolutePath());
            if (!item.adopt) {      // (419) never a folder of the other program
                m_phoneFolders.insert(QFileInfo(item.source).absolutePath());
            }
            qInfo("Move: %s (rename) - rename %lld ms, folder sync %lld ms", qPrintable(QFileInfo(target).fileName()),
                  (long long)renameMs, (long long)clock.elapsed());
        } else if (answer == DownloadMover::Skip) {
            ++m_skipped;
        } else if (answer == DownloadMover::Fail) {
            ++m_failed;
        } else {
            ++m_notMoved;
        }
    }

    // (401b) Counts an answer that did not take the file over
    void countRefused(int answer)
    {
        if (answer == DownloadMover::Skip) {
            ++m_skipped;
        } else if (answer == DownloadMover::Fail) {
            ++m_failed;
        } else {
            ++m_notMoved;
        }
    }

    // (401b) Back to the old name after a refused or failed commit (the
    // database still has it) - only while the card is there as the known one
    void renameBack(const MoveItem &item, const QString &target)
    {
        int error = EIO;
        if (!cardGone(item.sourceCard, item.sourceUuid, item.sourceMount)) {
            error = LocalFolders::sysRename(native(target).constData(), native(item.source).constData()) == 0 ? 0 : errno;
        }
        if (error != 0) {
            // The file stays at the new name; "Rescan folder" finds it (it
            // looks in the earlier card folders as well)
            qWarning("Move: %s could not be renamed back (errno %d) - it stays in the new folder",
                     qPrintable(QFileInfo(target).fileName()), error);
            return;
        }
        syncFolder(QFileInfo(item.source).absolutePath());
    }

    // (401b) Earlier card folder -> current card folder on the same card: a
    // rename instead of a copy (no data written, no long fsync). The GUI
    // thread checks first, then the file is renamed, both folders synced,
    // the card asked again, and only then the database changed.
    void moveByCardRename(int index, const MoveItem &item)
    {
        QElapsedTimer clock;
        clock.start();
        QString target = item.target;
        int answer = handshake(index, &target, true);
        if (answer == DownloadMover::Pending) {
            m_stop = MoveSummary::Exit;
            ++m_notMoved;
            return;
        }
        if (answer != DownloadMover::Accept) {
            countRefused(answer);
            return;
        }
        target = item.target;
        // From here on the GUI thread holds the episode (no delete); every
        // way out below ends with the second handshake or releaseHold()
        const QString folder = QFileInfo(target).absolutePath();
        int folderErrno = 0;
        if (!makeFolder(folder, item.targetMount, &folderErrno)) {
            releaseHold(index);
            writeFailed(item, folderErrno, QString(), "creating the folder");
            return;
        }
        struct stat st;
        if (::stat(native(item.source).constData(), &st) != 0) {
            const int error = errno;
            releaseHold(index);
            if (cardGone(item.sourceCard, item.sourceUuid, item.sourceMount)) {
                m_stop = MoveSummary::CardRemoved;
                ++m_notMoved;
            } else if (error == ENOENT) {
                ++m_notMoved;       // deleted meanwhile (as moveByCopy)
            } else {
                qWarning("Move: cannot look at %s (errno %d)", qPrintable(QFileInfo(item.source).fileName()), error);
                if (error == EIO) {
                    m_stop = MoveSummary::Error;
                }
                ++m_failed;
            }
            return;
        }
        // (400, review Gemini) Never a file onto itself (vfat ignores case)
        struct stat targetSt;
        if (::stat(native(target).constData(), &targetSt) == 0 && targetSt.st_dev == st.st_dev
                && targetSt.st_ino == st.st_ino) {
            releaseHold(index);
            ++m_notMoved;       // (Opus review) not "skipped (playing)"
            qWarning("Move: %s is the same file as its target - not moved", qPrintable(QFileInfo(item.source).fileName()));
            return;
        }
        // A name in use: the episode number; that in use too: not moved
        if (exists(target)) {
            target = withEpisodeNumber(item.target, item.episodeId);
            if (exists(target)) {
                releaseHold(index);
                qWarning("Move: name already taken at the target: %s", qPrintable(QFileInfo(target).fileName()));
                ++m_failed;
                return;
            }
        }
        // (Opus review) A stop or the app closing since the check: nothing renamed
        if (m_shared->stop.load() != MoveSummary::None) {
            releaseHold(index);
            m_stop = m_shared->stop.load();
            ++m_notMoved;
            return;
        }
        if (LocalFolders::sysRename(native(item.source).constData(), native(target).constData()) != 0) {
            const int error = errno;
            releaseHold(index);
            if (error == EXDEV) {
                // Not the same file system after all (should not happen on one card)
                qWarning("Move: %s is not on the same file system as its target", qPrintable(QFileInfo(item.source).fileName()));
                ++m_failed;
                return;
            }
            writeFailed(item, error, QString(), "renaming");
            return;
        }
        const qint64 renameMs = clock.restart();
        // (14c a) The new name is durable before the database points to it
        // (on vfat both folders share the FAT: both are synced)
        int folderError = syncFolder(folder);
        const QString sourceFolder = QFileInfo(item.source).absolutePath();
        if (folderError == 0 && sourceFolder != folder) {
            folderError = syncFolder(sourceFolder);
        }
        const qint64 syncMs = clock.restart();
        if (folderError != 0) {
            qWarning("Move: folder sync after renaming %s failed (errno %d)", qPrintable(QFileInfo(target).fileName()),
                     folderError);
            if (cardGone(item.targetCard, item.targetUuid, item.targetMount)) {
                releaseHold(index);
                m_stop = MoveSummary::CardRemoved;
                ++m_notMoved;
                return;
            }
            // (Opus review) The hold ends only when the old name is back
            renameBack(item, target);
            releaseHold(index);
            if (folderError == EIO || folderError == EROFS) {
                m_stop = MoveSummary::Error;
            }
            ++m_failed;
            return;
        }
        // The card is asked again. (Review) Gone now: the new name is synced
        // already, so the database still takes it (with the old one it would
        // point to a file that is not there); the job ends after this file
        const bool cardStillThere = cardThere(item.targetCard, item.targetUuid, item.targetMount);
        if (!cardStillThere) {
            qWarning("Move: the card went after renaming %s - the database gets the new name",
                     qPrintable(QFileInfo(target).fileName()));
        }
        answer = handshake(index, &target, false);
        if (!cardStillThere) {
            m_stop = MoveSummary::CardRemoved;
        }
        if (answer == DownloadMover::Pending) {
            // The app closes before the GUI thread answered: the database still
            // has the old name (the decider never ran) - back to it
            m_stop = MoveSummary::Exit;
            renameBack(item, target);
            ++m_notMoved;
            return;
        }
        if (answer != DownloadMover::Accept) {
            // (412, code review) Never unlink here: the stop is for the whole job
            // (one podcast of several was unsubscribed), the file may belong to
            // another podcast or be a kept one - and it is the only copy. Back to
            // the old name; the removal deletes what is the unsubscribed podcast's.
            renameBack(item, target);
            releaseHold(index);     // only now: the file has its old name (or is gone)
            countRefused(answer);
            return;
        }
        ++m_moved;
        m_bytesMoved += qMax<qint64>(0, item.bytes);
        if (!item.adopt) {          // (419) never a folder of the other program
            m_cardFolders.insert(sourceFolder + QLatin1Char('\t') + item.sourceMount + QLatin1Char('\t')
                                 + item.sourceCard + QLatin1Char('\t') + item.sourceUuid);
        }
        qInfo("Move: %s (rename on the card) - rename %lld ms, folder sync %lld ms",
              qPrintable(QFileInfo(target).fileName()), (long long)renameMs, (long long)syncMs);
        if (m_timing) {
            qInfo("TIMING move file (card rename): %lld ms rename, %lld ms folder sync, %lld ms database",
                  (long long)renameMs, (long long)syncMs, (long long)clock.elapsed());
        }
    }

    // (401b) Ends the hold of a checked card rename item without a commit
    void releaseHold(int index)
    {
        QMutexLocker lock(&m_shared->mutex);
        if (m_shared->target) {
            QMetaObject::invokeMethod(m_shared->target, "onReleased", Qt::QueuedConnection, Q_ARG(int, index));
        }
    }

    // Removes a file of ours at the target (a part or a refused copy) - only
    // while its card is there, never on a vanished mount point
    void dropTarget(const MoveItem &item, const QString &path)
    {
        if (cardGone(item.targetCard, item.targetUuid, item.targetMount)) {
            return;
        }
        LocalFolders::sysUnlink(native(path).constData());
    }

    // A write error: what it means for the job
    void writeFailed(const MoveItem &item, int error, const QString &part, const char *what)
    {
        qWarning("Move: %s of %s failed (errno %d)", what, qPrintable(QFileInfo(item.target).fileName()), error);
        if (cardGone(item.targetCard, item.targetUuid, item.targetMount)
                || cardGone(item.sourceCard, item.sourceUuid, item.sourceMount)) {
            m_stop = MoveSummary::CardRemoved;      // nothing touched on the card
            ++m_notMoved;
            return;
        }
        dropTarget(item, part);
        if (error == ENOSPC || error == EDQUOT) {
            m_stop = MoveSummary::NoSpace;
            ++m_notMoved;
        } else if (error == EIO || error == EROFS) {
            m_stop = MoveSummary::Error;            // (14c e) never go on with the next file
            ++m_failed;
        } else {
            ++m_failed;
        }
    }

    void moveByCopy(int index, const MoveItem &item, char *buffer)
    {
        QElapsedTimer clock;
        clock.start();
        const QString folder = QFileInfo(item.target).absolutePath();
        int folderErrno = 0;
        if (!makeFolder(folder, item.targetMount, &folderErrno)) {
            writeFailed(item, folderErrno, QString(), "creating the folder");
            return;
        }
        const int src = ::open(native(item.source).constData(), O_RDONLY | O_CLOEXEC);
        if (src < 0) {
            const int error = errno;
            qWarning("Move: cannot open %s (errno %d)", qPrintable(QFileInfo(item.source).fileName()), error);
            if (cardGone(item.sourceCard, item.sourceUuid, item.sourceMount)) {
                m_stop = MoveSummary::CardRemoved;
                ++m_notMoved;
            } else if (error == EIO) {
                m_stop = MoveSummary::Error;
                ++m_failed;
            } else if (error == ENOENT) {
                // (398b, review of test 4.344 B6) Deleted meanwhile (its card is
                // there): not a failure - the banner said "1 failed (original
                // kept)" for a file the user had just deleted
                ++m_notMoved;
            } else {
                ++m_failed;
            }
            return;
        }
        struct stat st;
        const qint64 size = ::fstat(src, &st) == 0 ? qint64(st.st_size) : -1;
        // (400, review Gemini) Never a file onto itself (vfat ignores case:
        // Podcasts/x and podcasts/x are one file)
        struct stat targetSt;
        if (size >= 0 && ::stat(native(item.target).constData(), &targetSt) == 0
                && targetSt.st_dev == st.st_dev && targetSt.st_ino == st.st_ino) {
            ::close(src);
            ++m_skipped;
            qWarning("Move: %s is the same file as its target - skipped", qPrintable(QFileInfo(item.source).fileName()));
            return;
        }
        if (size < 0 || (item.targetFat && size > FatLimit)) {
            ::close(src);
            ++m_failed;
            qWarning("Move: %s not moved (size %lld)", qPrintable(QFileInfo(item.source).fileName()), (long long)size);
            return;
        }
        // (9) Space is asked before every file, not only at the start
        const qint64 free = freeAt(folder);
        if (free >= 0 && free < size + item.reserve) {
            ::close(src);
            qWarning("Move: not enough space for %s (%lld MB needed, %lld MB free)",
                     qPrintable(QFileInfo(item.target).fileName()), (long long)(size >> 20), (long long)(free >> 20));
            m_stop = MoveSummary::NoSpace;
            ++m_notMoved;
            return;
        }
        const QString part = item.target + QLatin1String(PartSuffix);
        const int dst = ::open(native(part).constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (dst < 0) {
            const int error = errno;
            ::close(src);
            writeFailed(item, error, QString(), "creating the part file");
            return;
        }
        qint64 copied = 0;
        qint64 sinceSync = 0;
        qint64 lastProgress = 0;
        QElapsedTimer progressClock;
        progressClock.start();
        int error = 0;
        const char *failedStep = nullptr;
        bool stopped = false;
        for (;;) {
            if (m_shared->stop.load() != MoveSummary::None) {
                stopped = true;
                break;
            }
            const ssize_t n = readSome(src, buffer, size_t(ChunkBytes));
            if (n < 0) {
                error = errno;
                failedStep = "reading";
                break;
            }
            if (n == 0) {
                break;
            }
            if (!writeAll(dst, buffer, size_t(n))) {
                error = errno;
                failedStep = "writing";
                break;
            }
            copied += n;
            sinceSync += n;
            // (14c f) Little RAM: the pages read and written are not kept
            ::posix_fadvise(src, 0, 0, POSIX_FADV_DONTNEED);
            if (sinceSync >= SyncEvery) {
                if (::fdatasync(dst) != 0 && errno != EINVAL) {
                    error = errno;
                    failedStep = "syncing";
                    break;
                }
                ::posix_fadvise(dst, 0, 0, POSIX_FADV_DONTNEED);
                sinceSync = 0;
            }
            if (progressClock.elapsed() - lastProgress >= 250) {
                lastProgress = progressClock.elapsed();
                progress(index, copied, size);
            }
        }
        ::close(src);
        const qint64 copyMs = clock.restart();
        if (stopped) {
            ::close(dst);
            dropTarget(item, part);
            m_stop = m_shared->stop.load();
            ++m_notMoved;
            return;
        }
        if (!failedStep && ::fsync(dst) != 0 && errno != EINVAL) {
            error = errno;
            failedStep = "fsync";
        }
        // (Opus review) The file at the target has exactly the bytes copied
        struct stat written;
        if (!failedStep && (::fstat(dst, &written) != 0 || qint64(written.st_size) != copied)) {
            failedStep = "size check";
            error = 0;
        }
        const qint64 syncMs = clock.restart();
        // close() reports what fsync did not (vfat "flush" mounts)
        if (::close(dst) != 0 && errno != EINTR && !failedStep) {
            error = errno;
            failedStep = "closing";
        }
        if (failedStep) {
            writeFailed(item, error, part, failedStep);
            return;
        }
        if (copied != size) {
            qWarning("Move: %s changed while it was copied (%lld of %lld bytes)",
                     qPrintable(QFileInfo(item.source).fileName()), (long long)copied, (long long)size);
            dropTarget(item, part);
            ++m_failed;
            return;
        }
        progress(index, copied, size);
        // (4, 14c) A name in use at the target: the episode number; that in
        // use too: skipped. Asked right before the rename (on vfat exists()
        // does not see case).
        QString target = item.target;
        if (exists(target)) {
            target = withEpisodeNumber(item.target, item.episodeId);
            if (exists(target)) {
                qWarning("Move: name already taken at the target: %s", qPrintable(QFileInfo(target).fileName()));
                dropTarget(item, part);
                ++m_failed;
                return;
            }
        }
        // ::rename, never QFile::rename (that copies and removes when it fails)
        if (LocalFolders::sysRename(native(part).constData(), native(target).constData()) != 0) {
            writeFailed(item, errno, part, "renaming");
            return;
        }
        // (14c a) The new name is durable before the database points to it
        const int folderError = syncFolder(folder);
        if (folderError != 0) {
            writeFailed(item, folderError, target, "folder sync");   // the copy goes; EIO ends the job
            return;
        }
        const qint64 renameMs = clock.restart();
        // The card is asked again before the database is changed
        if (!cardThere(item.targetCard, item.targetUuid, item.targetMount)) {
            m_stop = MoveSummary::CardRemoved;
            ++m_notMoved;
            return;
        }
        const int answer = handshake(index, &target);
        if (answer == DownloadMover::Pending) {
            // The app closes before the GUI thread answered: the database still
            // has the source (the decider never ran), so the copy goes
            m_stop = MoveSummary::Exit;
            dropTarget(item, target);
            ++m_notMoved;
            return;
        }
        if (answer != DownloadMover::Accept) {
            dropTarget(item, target);
            if (answer == DownloadMover::Skip) {
                ++m_skipped;
            } else if (answer == DownloadMover::Fail) {
                ++m_failed;
            } else {
                ++m_notMoved;
            }
            return;
        }
        ++m_moved;
        m_bytesMoved += copied;
        // (14c b) The old file goes only while its card is there as the known one
        // (419) keepSource: a copy for the episode, the source stays (gPodder)
        bool removed = false;
        if (!item.keepSource && cardThere(item.sourceCard, item.sourceUuid, item.sourceMount)) {
            removed = LocalFolders::sysUnlink(native(item.source).constData()) == 0 || errno == ENOENT;
        }
        if (item.keepSource) {
            // nothing to remove, no folder to clean up
        } else if (!removed) {
            ++m_oldKept;
            qWarning("Move: the old copy of %s could not be removed (errno %d)",
                     qPrintable(QFileInfo(item.source).fileName()), errno);
        } else if (item.adopt) {
            // (427) never a folder of the other program (gPodder moved by copying)
        } else if (item.sourceCard.isEmpty()) {
            m_phoneFolders.insert(QFileInfo(item.source).absolutePath());
        } else {
            m_cardFolders.insert(QFileInfo(item.source).absolutePath() + QLatin1Char('\t') + item.sourceMount
                                 + QLatin1Char('\t') + item.sourceCard + QLatin1Char('\t') + item.sourceUuid);
        }
        qInfo("Move: %s %s -> %s - copy %lld ms (%lld MB), fsync %lld ms, rename %lld ms",
              qPrintable(QFileInfo(target).fileName()), item.sourceCard.isEmpty() ? "phone" : "card",
              item.targetCard.isEmpty() ? "phone" : "card", (long long)copyMs, (long long)(copied >> 20),
              (long long)syncMs, (long long)renameMs);
        if (m_timing) {
            // (398b, test 4.344 B1) The rate over copy, fsync and rename: the
            // copy alone fills the page cache (137 MB/s), the card writes in
            // the fsync (about 10 MB/s)
            const qint64 allMs = copyMs + syncMs + renameMs;
            qInfo("TIMING move file: %lld ms copy, %lld ms fsync, %lld ms rename, %lld KB/s", (long long)copyMs,
                  (long long)syncMs, (long long)renameMs,
                  (long long)(allMs > 0 ? (copied / 1024) * 1000 / allMs : 0));
        }
    }

    QSharedPointer<DownloadMover::Shared> m_shared;
    QList<MoveItem> m_items;
    bool m_timing = false;
    int m_moved = 0;
    int m_skipped = 0;
    int m_failed = 0;
    int m_notMoved = 0;
    int m_oldKept = 0;
    int m_stop = MoveSummary::None;
    qint64 m_bytesMoved = 0;
    QSet<QString> m_phoneFolders;
    QSet<QString> m_cardFolders;
};

// Empty podcast folders on a card, after the move (the GUI thread does not
// touch a card)
class MoveFolderJob : public QRunnable
{
public:
    explicit MoveFolderJob(const QStringList &folders) : m_folders(folders) {}
    void run() override
    {
        for (int i = 0; i < m_folders.size(); ++i) {
            const QStringList parts = m_folders.at(i).split(QLatin1Char('\t'));
            if (parts.size() < 4 || !isCardCleanupFolder(parts.at(0), parts.at(1))
                    || !cardThere(parts.at(2), parts.at(3), parts.at(1))) {
                continue;
            }
            // (400) The emptied folder, then its parents while they are empty
            // and isCardCleanupFolder allows them
            const QString mount = QDir::cleanPath(parts.at(1));
            QString folder = QDir::cleanPath(parts.at(0));
            while (isCardCleanupFolder(folder, mount)
                   && folderEmpty(folder) && LocalFolders::sysRmdir(native(folder).constData()) == 0) {
                qInfo("Move: removed the empty folder %s on the card", qPrintable(QFileInfo(folder).fileName()));
                folder = QFileInfo(folder).absolutePath();
            }
        }
    }
private:
    QStringList m_folders;
};

DownloadMover::DownloadMover(QObject *parent)
    : QObject(parent)
    , m_shared(new Shared)
{
    m_shared->target = this;
}

DownloadMover::~DownloadMover()
{
    {
        QMutexLocker lock(&m_shared->mutex);
        m_shared->target = nullptr;
        m_shared->stop.store(MoveSummary::Exit);
        m_shared->answered.wakeAll();
    }
    if (m_pool) {
        // A copy stuck on a failing card must not keep the app from closing
        if (m_pool->waitForDone(2000)) {
            delete m_pool;
        } else {
            qWarning("Move: a card does not answer - not waiting for it");
        }
    }
}

bool DownloadMover::start(const QList<MoveItem> &items)
{
    if (m_running || items.isEmpty()) {
        return false;
    }
    m_items = items;
    m_podcasts.clear();
    m_podcastOrder.clear();
    for (int i = 0; i < items.size(); ++i) {
        if (!m_podcasts.contains(items.at(i).podcastId)) {
            m_podcasts.insert(items.at(i).podcastId);
            m_podcastOrder.append(items.at(i).podcastId);
        }
    }
    m_done = 0;
    m_current = 0;
    m_currentBytes = 0;
    m_currentTotal = items.first().bytes;
    m_shared->stop.store(MoveSummary::None);
    m_running = true;
    if (!m_pool) {
        m_pool = new QThreadPool;
        m_pool->setMaxThreadCount(1);
        m_pool->setExpiryTimeout(-1);
    }
    m_pool->start(new MoveJob(m_shared, items, m_timingLog));
    emit progressChanged();
    return true;
}

void DownloadMover::stop(int reason)
{
    if (m_running && m_shared->stop.load() == MoveSummary::None) {
        m_shared->stop.store(reason);
    }
}

bool DownloadMover::usesCard(const QString &cardId) const
{
    return m_running && cards().contains(cardId);
}

QStringList DownloadMover::cards() const
{
    QStringList list;
    for (int i = 0; i < m_items.size(); ++i) {
        if (!m_items.at(i).sourceCard.isEmpty() && !list.contains(m_items.at(i).sourceCard)) {
            list.append(m_items.at(i).sourceCard);
        }
        if (!m_items.at(i).targetCard.isEmpty() && !list.contains(m_items.at(i).targetCard)) {
            list.append(m_items.at(i).targetCard);
        }
    }
    return list;
}

MoveItem DownloadMover::currentItem() const
{
    return m_current >= 0 && m_current < m_items.size() ? m_items.at(m_current) : MoveItem();
}

QSet<QString> DownloadMover::partPaths() const
{
    QSet<QString> set;
    if (!m_running) {
        return set;
    }
    for (int i = 0; i < m_items.size(); ++i) {
        if (!m_items.at(i).rename && !m_items.at(i).cardRename) {
            set.insert(QFileInfo(m_items.at(i).target + QLatin1String(PartSuffix)).absoluteFilePath());
        }
    }
    return set;
}

void DownloadMover::removeEmptyCardFolders(const QStringList &folders)
{
    if (folders.isEmpty()) {
        return;
    }
    if (!m_pool) {
        m_pool = new QThreadPool;
        m_pool->setMaxThreadCount(1);
    }
    m_pool->start(new MoveFolderJob(folders));
}

void DownloadMover::onReady(int index, const QString &target, bool check)
{
    int answer = Reject;
    QString finalTarget = target;
    if (index >= 0 && index < m_items.size() && m_decider) {
        // A stop asked for meanwhile: a copy that is ready is still taken over
        // (it is complete and checked), only an unsubscribe refuses it.
        // (401b) A card rename item that is only checked: a stop ends it here
        // (nothing renamed yet)
        const int stop = m_shared->stop.load();
        if (stop == MoveSummary::Unsubscribed || (check && stop != MoveSummary::None)) {
            answer = Reject;
            // (Opus review) The hold of a refused card rename is released by
            // the worker once the file is back (or gone)
        } else {
            answer = m_decider(m_items.at(index), &finalTarget, check);
        }
    }
    QMutexLocker lock(&m_shared->mutex);
    m_shared->finalTarget = finalTarget;
    m_shared->answer = answer;
    m_shared->answered.wakeAll();
}

void DownloadMover::onReleased(int index)
{
    if (index >= 0 && index < m_items.size()) {
        emit holdReleased(m_items.at(index).episodeId);
    }
}

void DownloadMover::onProgress(int index, qint64 bytes, qint64 total)
{
    m_current = index;
    m_currentBytes = bytes;
    m_currentTotal = total;
    emit progressChanged();
}

void DownloadMover::onItemDone(int index)
{
    m_done = index + 1;
    m_current = index + 1 < m_items.size() ? index + 1 : index;
    m_currentBytes = 0;
    m_currentTotal = m_current < m_items.size() ? m_items.at(m_current).bytes : 0;
    emit progressChanged();
}

void DownloadMover::onFinished(int moved, int skipped, int failed, int notMoved, int oldKept, int stop,
                               qint64 bytesMoved, const QStringList &phoneFolders, const QStringList &cardFolders)
{
    MoveSummary summary;
    summary.total = m_items.size();
    summary.moved = moved;
    summary.skipped = skipped;
    summary.failed = failed;
    summary.notMoved = notMoved;
    summary.oldKept = oldKept;
    summary.stop = stop;
    summary.bytesMoved = bytesMoved;
    summary.podcasts = m_podcastOrder;
    summary.phoneFolders = phoneFolders;
    summary.cardFolders = cardFolders;
    m_running = false;
    m_current = -1;
    m_items.clear();
    m_podcasts.clear();
    m_podcastOrder.clear();
    emit progressChanged();
    emit finished(summary);
}
