// SPDX-License-Identifier: GPL-3.0-or-later
#include "cardbackups.h"
#include "backuppack.h"
#include "databasecopy.h"
#include "removablemedia.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRunnable>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStorageInfo>
#include <QThreadPool>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <cerrno>
#include <unistd.h>

const char *const CardBackups::NoCard = "noCard";
const char *const CardBackups::NoSpace = "noSpace";
const char *const CardBackups::Unreadable = "unreadable";
const char *const CardBackups::WriteError = "writeError";
const char *const CardBackups::NoAnswer = "noAnswer";

struct CardBackups::Shared
{
    QMutex mutex;
    CardBackups *target = nullptr;
    volatile bool cancel = false;
    QAtomicInt progress;
    // (473) Packing older ones gives way to everything else on the card
    QMutex files;
    QAtomicInt stopPacking;
};

class CardBackupJob : public QRunnable
{
public:
    enum Kind { Copy, List, Fetch, Pack };
    CardBackupJob(const QSharedPointer<CardBackups::Shared> &shared, Kind kind) : m_shared(shared), m_kind(kind) {}

    void run() override
    {
        if (m_shared->cancel) {
            return;
        }
        QString target;
        QString error;
        QVariantList backups;
        if (m_kind == Pack) {
            QMutexLocker files(&m_shared->files);
            for (int i = 0; i < m_mounts.size() && m_shared->stopPacking.load() == 0; ++i) {
                if (RemovableMedia::usableNow(m_ids.at(i), m_uuids.at(i))) {
                    BackupPack::packFolder(m_mounts.at(i) + QLatin1Char('/') + CardBackups::folderName(), m_installId, true,
                                           &m_shared->stopPacking);
                }
            }
            return;
        }
        QMutexLocker files(m_kind == List ? nullptr : &m_shared->files);
        if (m_kind == Copy) {
            if (!RemovableMedia::usableNow(m_cardId, m_cardUuid)) {
                error = QLatin1String(CardBackups::NoCard);
            } else {
                error = CardBackups::copyNow(BackupPack::existing(m_source), m_installId, m_mounts.first() + QLatin1Char('/')
                                             + CardBackups::folderName(), m_keep, &target, &m_shared->cancel, &m_shared->progress);
            }
        } else if (m_kind == List) {
            backups = CardBackups::listNow(m_mounts);
        } else {
            target = m_target;
            error = CardBackups::copyFile(BackupPack::existing(m_source), m_target, &m_shared->cancel, &m_shared->progress);
        }
        QMutexLocker lock(&m_shared->mutex);
        if (!m_shared->target) {
            return;
        }
        if (m_kind == List) {
            QMetaObject::invokeMethod(m_shared->target, "onListed", Qt::QueuedConnection, Q_ARG(QVariantList, backups));
        } else {
            QMetaObject::invokeMethod(m_shared->target, m_kind == Copy ? "onCopied" : "onFetched", Qt::QueuedConnection,
                                      Q_ARG(QString, target), Q_ARG(QString, error));
        }
    }

    QString m_source;
    QString m_target;
    QString m_installId;
    QString m_cardId;
    QString m_cardUuid;
    QStringList m_mounts;
    QStringList m_ids;          // of the cards in m_mounts (Pack)
    QStringList m_uuids;
    int m_keep = 5;

private:
    QSharedPointer<CardBackups::Shared> m_shared;
    Kind m_kind;
};

CardBackups::CardBackups(QObject *parent)
    : QObject(parent)
    , m_shared(new Shared)
    , m_pool(new QThreadPool)
    , m_packPool(new QThreadPool)
{
    m_shared->target = this;
    m_pool->setMaxThreadCount(1);
    m_packPool->setMaxThreadCount(1);
    m_watch.setInterval(10000);
    connect(&m_watch, &QTimer::timeout, this, &CardBackups::onWatch);
}

void CardBackups::leaveBehind()
{
    QMutexLocker lock(&m_shared->mutex);
    m_shared->target = nullptr;
    m_shared->cancel = true;
    m_shared->stopPacking.store(1);
}

void CardBackups::watch()
{
    m_lastProgress = m_shared->progress.load();
    m_quietTicks = 0;
    m_watch.start();
}

void CardBackups::onWatch()
{
    if (!m_copying && !m_fetching) {
        m_watch.stop();
        return;
    }
    const int progress = m_shared->progress.load();
    if (progress != m_lastProgress) {
        m_lastProgress = progress;
        m_quietTicks = 0;
        return;
    }
    if (++m_quietTicks < 6) {
        return;
    }
    // The thread hangs in the system: left behind with its pool, a late result is not heard
    m_watch.stop();
    leaveBehind();
    m_pool->clear();
    m_shared = QSharedPointer<Shared>(new Shared);
    m_shared->target = this;
    m_pool = new QThreadPool;
    m_pool->setMaxThreadCount(1);
    if (m_copying) {
        onCopied(QString(), QLatin1String(NoAnswer));
    }
    if (m_fetching) {
        onFetched(m_fetchTarget, QLatin1String(NoAnswer));
    }
}

CardBackups::~CardBackups()
{
    leaveBehind();
    // A hanging card must not hold the end of the app: the pool is left behind then
    m_pool->clear();
    if (m_pool->waitForDone(3000)) {
        delete m_pool;
    }
    m_packPool->clear();
    if (m_packPool->waitForDone(3000)) {
        delete m_packPool;
    }
}

QString CardBackups::folderName()
{
    return QStringLiteral("Sailcast-Backups");
}

GzipFile::About CardBackups::aboutFile(const QString &path)
{
    if (GzipFile::isPacked(path)) {
        return GzipFile::about(path);       // (473)
    }
    GzipFile::About about;
    // A name of its own: the GUI thread and the worker may ask at the same time
    const QString connection = QStringLiteral("backup-owner-") + QUuid::createUuid().toString();
    {
        QSqlDatabase file = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        // immutable: a copy says "write-ahead log" in its header, SQLite would lay files beside it
        file.setDatabaseName(QString::fromLatin1(QUrl::fromLocalFile(path).toEncoded()) + QStringLiteral("?immutable=1"));
        file.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
        if (file.open()) {
            QSqlQuery q(file);
            const auto value = [&q](const char *key) {
                q.prepare(QStringLiteral("SELECT value FROM settings WHERE key = ?"));
                q.addBindValue(QString::fromLatin1(key));
                const QString found = q.exec() && q.next() ? q.value(0).toString() : QString();
                q.finish();
                return found;
            };
            about.owner = value("backup.installId");
            about.madeAt = value("backup.madeAt").toLongLong();
            about.schema = q.exec(QStringLiteral("PRAGMA user_version")) && q.next() ? q.value(0).toInt() : 0;
            about.known = about.schema > 0;
            about.size = QFileInfo(path).size();
            q.finish();
            file.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return about;
}

QString CardBackups::ownerOf(const QString &path)
{
    return aboutFile(path).owner;
}

QVariantMap CardBackups::describe(const QFileInfo &file)
{
    const GzipFile::About about = aboutFile(file.absoluteFilePath());
    bool dayOnly = false;
    const qint64 made = DatabaseCopy::madeAt(file.fileName(), about.madeAt, file.lastModified().toMSecsSinceEpoch(), &dayOnly);
    QVariantMap map;
    map.insert(QStringLiteral("owner"), about.owner);
    map.insert(QStringLiteral("modified"), double(made));
    map.insert(QStringLiteral("dayOnly"), dayOnly);
    return map;
}

// Some file systems do not know it, that is no error (as in DownloadMover)
static bool synced(int handle)
{
    return ::fsync(handle) == 0 || errno == EINVAL || errno == ENOTSUP;
}

QString CardBackups::copyFile(const QString &source, const QString &target, const volatile bool *cancel, QAtomicInt *progress)
{
    QFile in(source);
    const QByteArray start = in.open(QIODevice::ReadOnly) ? in.read(15) : QByteArray();
    if ((start != "SQLite format 3" && !start.startsWith("\x1f\x8b")) || !in.seek(0)) {
        return QLatin1String(Unreadable);
    }
    const QString part = target + QStringLiteral(".part");
    QFile::remove(part);
    // The part file and what is there already: both have to fit at the same time
    const QStorageInfo storage(QFileInfo(target).absolutePath());
    if (storage.isValid() && storage.bytesAvailable() >= 0 && storage.bytesAvailable() < in.size() + 4 * 1024 * 1024) {
        return QLatin1String(NoSpace);
    }
    QFile out(part);
    if (!out.open(QIODevice::WriteOnly)) {
        return QLatin1String(WriteError);
    }
    qint64 copied = 0;
    bool ok = true;
    const char *error = WriteError;
    while (ok) {
        if (cancel && *cancel) {
            ok = false;
            break;
        }
        const QByteArray block = in.read(1024 * 1024);
        if (block.isEmpty()) {
            break;
        }
        ok = out.write(block) == block.size();
        copied += block.size();
        // To the card in pieces: the last fsync does not have to write all of it at once
        if (ok && copied % (16 * 1024 * 1024) == 0) {
            ok = out.flush() && synced(out.handle());
        }
        if (progress) {
            progress->ref();
        }
    }
    if (ok && copied != in.size()) {
        ok = false;         // read error (card pulled)
        error = Unreadable;
    }
    ok = ok && out.flush() && synced(out.handle());
    out.close();
    if (!ok || out.error() != QFile::NoError) {
        QFile::remove(part);
        return QLatin1String(error);
    }
    if (QFile::exists(target) && !QFile::remove(target)) {
        QFile::remove(part);
        return QLatin1String(WriteError);
    }
    if (!QFile::rename(part, target)) {
        return QLatin1String(WriteError);
    }
    return QString();
}

QString CardBackups::copyNow(const QString &localPath, const QString &installId, const QString &folder, int keep,
                             QString *target, const volatile bool *cancel, QAtomicInt *progress)
{
    // The mount point itself must be there: never a folder in its place
    if (!QFileInfo(QFileInfo(folder).absolutePath()).isDir() || !QDir().mkpath(folder)) {
        return QLatin1String(NoCard);
    }
    // (473) Packed as it is on the phone; both kinds of a name count as taken
    const QString path = BackupPack::freeStem(folder + QLatin1Char('/') + QFileInfo(BackupPack::stemOf(localPath)).fileName(), installId)
            + (GzipFile::isPacked(localPath) ? QStringLiteral(".db.gz") : QStringLiteral(".db"));
    const QString error = copyFile(localPath, path, cancel, progress);
    if (!error.isEmpty()) {
        return error;
    }
    if (target) {
        *target = path;
    }
    BackupPack::removeOther(path);
    BackupPack::prune(folder, installId, keep, path);
    return QString();
}

QVariantList CardBackups::listNow(const QStringList &mountPoints)
{
    QList<QFileInfo> files;
    for (int i = 0; i < mountPoints.size(); ++i) {
        files += QDir(mountPoints.at(i) + QLatin1Char('/') + folderName())
                .entryInfoList(BackupPack::patterns(), QDir::Files);
    }
    QVariantList list;
    for (int i = 0; i < files.size(); ++i) {
        QVariantMap map = describe(files.at(i));
        map.insert(QStringLiteral("path"), files.at(i).absoluteFilePath());
        map.insert(QStringLiteral("name"), files.at(i).fileName());
        map.insert(QStringLiteral("size"), double(files.at(i).size()));
        list.append(map);
    }
    list = BackupPack::withoutDoubles(list);
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("modified")).toDouble() > b.toMap().value(QStringLiteral("modified")).toDouble();
    });
    return list;
}

void CardBackups::copyTo(const QString &localPath, const QString &installId, const QString &cardId,
                         const QString &cardUuid, const QString &mountPoint, int keep)
{
    CardBackupJob *job = new CardBackupJob(m_shared, CardBackupJob::Copy);
    job->m_source = localPath;
    job->m_installId = installId;
    job->m_cardId = cardId;
    job->m_cardUuid = cardUuid;
    job->m_mounts = QStringList() << mountPoint;
    job->m_keep = keep;
    m_shared->stopPacking.store(1);
    m_copying = true;
    watch();
    m_pool->start(job);
}

void CardBackups::list(const QStringList &mountPoints)
{
    CardBackupJob *job = new CardBackupJob(m_shared, CardBackupJob::List);
    job->m_mounts = mountPoints;
    m_pool->start(job);
}

void CardBackups::fetch(const QString &path, const QString &localPath)
{
    CardBackupJob *job = new CardBackupJob(m_shared, CardBackupJob::Fetch);
    job->m_source = path;
    job->m_target = localPath;
    m_shared->stopPacking.store(1);
    m_fetching = true;
    m_fetchTarget = localPath;
    watch();
    m_pool->start(job);
}

void CardBackups::packOlder(const QStringList &mountPoints, const QStringList &cardIds, const QStringList &cardUuids,
                            const QString &installId)
{
    if (m_copying || m_fetching || mountPoints.isEmpty()) {
        return;
    }
    CardBackupJob *job = new CardBackupJob(m_shared, CardBackupJob::Pack);
    job->m_mounts = mountPoints;
    job->m_ids = cardIds;
    job->m_uuids = cardUuids;
    job->m_installId = installId;
    m_shared->stopPacking.store(0);
    m_packPool->start(job);
}
