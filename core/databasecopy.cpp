// SPDX-License-Identifier: GPL-3.0-or-later
#include "databasecopy.h"

#include "backuppack.h"
#include "cardbackups.h"
#include "database.h"
#include "gzipfile.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QRunnable>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStorageInfo>
#include <QUuid>

#include <cerrno>
#include <cstdio>
#include <functional>
#include <unistd.h>

namespace {

// Far above any library (120 MB with 21,000 episodes)
const qint64 MaxDatabaseBytes = qint64(2) * 1024 * 1024 * 1024;

bool stopped(const QAtomicInt *cancel)
{
    return cancel && cancel->load() != 0;
}

bool synced(int handle)
{
    return ::fsync(handle) == 0 || errno == EINVAL || errno == ENOTSUP;
}

// A connection of its own for one piece of work, in the thread that calls
bool withDatabase(const QString &path, const std::function<bool(QSqlDatabase &)> &work)
{
    const QString connection = QStringLiteral("database-copy-") + QUuid::createUuid().toString();
    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(path);
        ok = db.open() && work(db);
        db.close();
    }
    QSqlDatabase::removeDatabase(connection);
    return ok;
}

DatabaseCopy::Error copyBytes(const QString &source, const QString &target, const QAtomicInt *cancel)
{
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        return DatabaseCopy::Unreadable;
    }
    const qint64 size = in.size();
    const QStorageInfo storage(QFileInfo(target).absolutePath());
    if (storage.isValid() && storage.bytesAvailable() >= 0
            && storage.bytesAvailable() < size + 8 * 1024 * 1024) {
        return DatabaseCopy::NoSpace;
    }
    QFile out(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return DatabaseCopy::WriteError;
    }
    QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
    qint64 copied = 0;
    DatabaseCopy::Error error = DatabaseCopy::NoError;
    while (error == DatabaseCopy::NoError) {
        if (stopped(cancel)) {
            error = DatabaseCopy::Stopped;
            break;
        }
        const QByteArray block = in.read(1024 * 1024);
        if (block.isEmpty()) {
            break;
        }
        if (out.write(block) != block.size()) {
            error = DatabaseCopy::WriteError;
        }
        copied += block.size();
    }
    if (error == DatabaseCopy::NoError && copied < size) {
        error = DatabaseCopy::Unreadable;
    }
    if (error == DatabaseCopy::NoError && !(out.flush() && synced(out.handle()))) {
        error = DatabaseCopy::WriteError;
    }
    out.close();
    if (error != DatabaseCopy::NoError) {
        out.remove();
    }
    return error;
}

QByteArray logHeader(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(32) : QByteArray();
}

bool syncFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadWrite) && synced(file.handle());
}

} // namespace

class DatabaseCopyJob : public QRunnable
{
public:
    enum Kind { Backup, Restore, Aside, Pack };
    DatabaseCopyJob(DatabaseCopy *target, Kind kind) : m_target(target), m_kind(kind) {}

    // The target waits for its jobs before it goes
    void run() override
    {
        if (m_kind == Pack) {
            const bool complete = BackupPack::packFolder(m_pack.directory, m_pack.installId, false, &m_target->m_stopPacking)
                    && BackupPack::packSchemaCopies(m_pack.database, &m_target->m_stopPacking);
            QMetaObject::invokeMethod(m_target, "onPackEnded", Qt::QueuedConnection, Q_ARG(bool, complete));
            return;
        }
        if (m_kind == Aside) {
            const QString part = m_restore.undo + QStringLiteral(".part");
            int error = DatabaseCopy::copyRunning(m_restore.database, part, &m_target->m_cancel);
            if (error == DatabaseCopy::NoError) {
                if (DatabaseCopy::replaceFile(part, m_restore.undo)) {
                    QFile::remove(m_restore.undo + QStringLiteral(".gz"));      // the one before, packed
                } else {
                    DatabaseCopy::removeWithJournals(part);
                    error = DatabaseCopy::WriteError;
                }
            }
            QMetaObject::invokeMethod(m_target, "onCopied", Qt::QueuedConnection, Q_ARG(int, error), Q_ARG(QString, m_restore.undo));
            return;
        }
        if (m_kind == Restore) {
            QString detail;
            const int error = DatabaseCopy::prepareNow(m_restore, &detail, &m_target->m_cancel);
            QMetaObject::invokeMethod(m_target, "onPrepared", Qt::QueuedConnection, Q_ARG(int, error), Q_ARG(QString, detail));
            return;
        }
        QString path;
        bool withoutTranscripts = false;
        const int error = DatabaseCopy::backUpNow(m_backup, &path, &withoutTranscripts, &m_target->m_cancel);
        QMetaObject::invokeMethod(m_target, "onBackedUp", Qt::QueuedConnection, Q_ARG(int, error), Q_ARG(QString, path),
                                  Q_ARG(bool, withoutTranscripts));
    }

    DatabaseCopy::Backup m_backup;
    DatabaseCopy::Restore m_restore;    // Aside: database and undo
    DatabaseCopy::Pack m_pack;

private:
    DatabaseCopy *m_target;
    Kind m_kind;
};

DatabaseCopy::DatabaseCopy(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
}

DatabaseCopy::~DatabaseCopy()
{
    m_cancel.store(1);
    stopPacking();
    m_pool.clear();
    m_pool.waitForDone();
}

void DatabaseCopy::backUp(const Backup &backup)
{
    stopPacking();
    DatabaseCopyJob *job = new DatabaseCopyJob(this, DatabaseCopyJob::Backup);
    job->m_backup = backup;
    m_pool.start(job);
}

void DatabaseCopy::prepareRestore(const Restore &restore)
{
    stopPacking();
    DatabaseCopyJob *job = new DatabaseCopyJob(this, DatabaseCopyJob::Restore);
    job->m_restore = restore;
    m_pool.start(job);
}

void DatabaseCopy::copyAside(const QString &database, const QString &target)
{
    stopPacking();
    DatabaseCopyJob *job = new DatabaseCopyJob(this, DatabaseCopyJob::Aside);
    job->m_restore.database = database;
    job->m_restore.undo = target;
    m_pool.start(job);
}

void DatabaseCopy::pack(const Pack &pack)
{
    if (m_packing) {
        return;
    }
    m_packing = true;
    m_stopPacking.store(0);
    DatabaseCopyJob *job = new DatabaseCopyJob(this, DatabaseCopyJob::Pack);
    job->m_pack = pack;
    m_pool.start(job);
}

bool DatabaseCopy::removeWithJournals(const QString &path)
{
    const char *const ends[] = { "", "-journal", "-wal", "-shm" };
    bool ok = true;
    for (int i = 0; i < 4; ++i) {
        const QString file = path + QLatin1String(ends[i]);
        ok = (!QFile::exists(file) || QFile::remove(file)) && ok;
    }
    return ok;
}

bool DatabaseCopy::replaceFile(const QString &source, const QString &target)
{
    // QFile::rename() does not replace a file that is there
    return std::rename(QFile::encodeName(source).constData(), QFile::encodeName(target).constData()) == 0;
}

DatabaseCopy::Error DatabaseCopy::copyRunning(const QString &database, const QString &target, const QAtomicInt *cancel,
                                              bool unreadableToo)
{
    // (469) With the journal of an interrupted backup SQLite would "repair" the new copy with
    // pages of the old one
    if (!removeWithJournals(target)) {
        return WriteError;
    }
    // The app goes on writing: into the write-ahead log, which at some time is written back into the
    // database. While this connection reads, only pages that are also in the log are written back. So
    // the database first and the log after it are one state (a last change that is only half in the
    // log is left out by SQLite). One exception: a log that was written back completely is begun
    // anew by the next change. A copy of it with an old start and a new end would bring back old
    // pages, so its header must be the same before and after
    Error error = NoError;
    const bool read = withDatabase(database, [&](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral("BEGIN")) || !q.exec(QStringLiteral("SELECT COUNT(*) FROM sqlite_master")) || !q.next()) {
            return false;
        }
        q.finish();
        error = copyBytes(database, target, cancel);
        const QString log = database + QStringLiteral("-wal");
        const QString logCopy = target + QStringLiteral("-wal");
        for (int i = 0; error == NoError && QFileInfo(log).size() > 0; ++i) {
            error = copyBytes(log, logCopy, cancel);
            if (error != NoError || logHeader(log) == logHeader(logCopy)) {
                break;
            }
            error = i < 20 ? NoError : Unreadable;
        }
        q.exec(QStringLiteral("ROLLBACK"));
        return true;
    });
    if (!read && !unreadableToo) {
        return Unreadable;      // must not take the place of a good backup
    }
    if (!read) {
        // A database SQLite cannot read: its bytes as they are, the restore that replaces it must work
        error = copyBytes(database, target, cancel);
        if (error != NoError) {
            removeWithJournals(target);
        }
        return error;
    }
    if (error == NoError) {
        const bool written = withDatabase(target, [](QSqlDatabase &db) {
            QSqlQuery q(db);
            // One file, nothing beside it: it is renamed and copied afterwards
            const bool single = q.exec(QStringLiteral("PRAGMA journal_mode=DELETE")) && q.next()
                    && q.value(0).toString() == QLatin1String("delete");
            q.finish();
            // Not "backup.last": that is written after the backup and says in it when the one before was made
            q.prepare(QStringLiteral("INSERT OR REPLACE INTO settings (key, value) VALUES ('backup.madeAt', ?)"));
            q.addBindValue(QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
            q.exec();       // a database without settings is no reason to have no copy
            return single;
        });
        if (!written || QFile::exists(target + QStringLiteral("-wal")) || !syncFile(target)) {
            error = WriteError;
        }
    }
    if (error != NoError) {
        removeWithJournals(target);
    }
    return error;
}

QStringList DatabaseCopy::ownBackups(const QString &directory, const QString &installId)
{
    QStringList own;
    const QFileInfoList files = QDir(directory).entryInfoList(BackupPack::patterns(), QDir::Files, QDir::Name | QDir::Reversed);
    for (int i = 0; i < files.size(); ++i) {
        if (CardBackups::ownerOf(files.at(i).absoluteFilePath()) == installId) {
            own.append(files.at(i).absoluteFilePath());
        }
    }
    return own;
}

DatabaseCopy::Error DatabaseCopy::backUpNow(const Backup &backup, QString *path, bool *withoutTranscripts, const QAtomicInt *cancel)
{
    // Only this phone's own copy of today is replaced (467): "-2" beside one of another phone
    const QString stem = BackupPack::freeStem(backup.directory + QStringLiteral("/sailcast-") + backup.day, backup.installId);
    *path = stem + QStringLiteral(".db");
    const QString part = *path + QStringLiteral(".part");
    Error error = copyRunning(backup.database, part, cancel);
    if (error != NoError) {
        return error;
    }
    if (!TranscriptManager::writeToBackup(part, backup.transcripts)) {
        // The data itself is more important: a fresh copy without them
        *withoutTranscripts = true;
        error = copyRunning(backup.database, part, cancel);
        if (error != NoError) {
            return error;
        }
    }
    if (!syncFile(part)) {
        removeWithJournals(part);
        return WriteError;
    }
    // (473) Packed and compared; the one of today that is there is replaced in one step. If that does
    // not work (no space, the app is being closed) the copy stays unpacked: better than none
    const QString packed = *path + QStringLiteral(".gz");
    GzipFile::About about = CardBackups::aboutFile(part);
    about.known = true;
    if (BackupPack::packTo(part, packed, about, cancel) == BackupPack::Packed) {
        *path = packed;
        removeWithJournals(part);
    } else if (!replaceFile(part, *path)) {
        removeWithJournals(part);
        return WriteError;
    }
    BackupPack::removeOther(*path);
    BackupPack::prune(backup.directory, backup.installId, backup.keep, *path);
    return NoError;
}

DatabaseCopy::Error DatabaseCopy::prepareNow(const Restore &restore, QString *detail, const QAtomicInt *cancel)
{
    const auto fail = [&restore](Error error) {
        removeWithJournals(restore.part);
        return error;
    };
    if (!removeWithJournals(restore.part)) {
        return WriteError;
    }
    // 1. The new one beside the old one. (473) It may have been packed since the list was made
    const QString source = BackupPack::existing(restore.source);
    if (GzipFile::isPacked(source)) {
        if (GzipFile::about(source).schema > Database::schemaVersion()) {
            return fail(TooNew);
        }
        switch (GzipFile::unpack(source, restore.part, MaxDatabaseBytes, cancel)) {
        case GzipFile::Ok: break;
        case GzipFile::Stopped: return fail(Stopped);
        case GzipFile::ReadError: return fail(Unreadable);
        case GzipFile::NoSpace: return fail(NoSpace);
        case GzipFile::WriteError: return fail(WriteError);
        default: return fail(Damaged);
        }
        QFile::setPermissions(restore.part, QFile::ReadOwner | QFile::WriteOwner);
    } else {
        const Error error = copyBytes(source, restore.part, cancel);
        if (error != NoError) {
            return fail(error);
        }
    }
    {
        QFile file(restore.part);
        if (!file.open(QIODevice::ReadOnly) || file.read(16) != QByteArray("SQLite format 3\0", 16)) {
            return fail(NotSailcast);
        }
    }
    // 2. Whole, and one of Sailcast; a random database would become an empty library
    int version = 0;
    bool whole = false;
    bool ours = false;
    withDatabase(restore.part, [&](QSqlDatabase &db) {
        QSqlQuery q(db);
        ours = q.exec(QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table'"
                                     " AND name IN ('podcasts', 'episodes', 'settings')"))
                && q.next() && q.value(0).toInt() == 3;
        version = q.exec(QStringLiteral("PRAGMA user_version")) && q.next() ? q.value(0).toInt() : 0;
        whole = q.exec(QStringLiteral("PRAGMA quick_check(1)")) && q.next() && q.value(0).toString() == QLatin1String("ok");
        return true;
    });
    if (stopped(cancel)) {
        return fail(Stopped);
    }
    if (!whole) {
        return fail(Damaged);
    }
    if (!ours || version < 1) {
        return fail(NotSailcast);
    }
    if (version > Database::schemaVersion()) {
        return fail(TooNew);
    }
    // 3. The changes of the schema since then, here and not when the app opens it
    {
        Database database;
        if (!database.open(restore.part, false)) {
            *detail = database.lastError();
            return fail(Damaged);
        }
        // Closed before the folders of another phone are written anew: the next start does it
        if (!database.setSetting(QStringLiteral("restore.adopt"), QStringLiteral("1"))
                || !database.setSetting(QStringLiteral("restore.undo"), QStringLiteral("1"))) {
            *detail = database.lastError();
            return fail(WriteError);
        }
    }
    if (QFileInfo(restore.part + QStringLiteral("-wal")).size() > 0 || !syncFile(restore.part)) {
        return fail(WriteError);
    }
    QFile::remove(restore.part + QStringLiteral("-wal"));
    QFile::remove(restore.part + QStringLiteral("-shm"));
    // 4. The way back, beside the one of the restore before. It takes its name when the new database is
    // in use ("restore.undo"): until then "before the last restore" may be the only copy of the source
    if (QFile::exists(restore.database)) {
        const QString undoPart = restore.undo + QStringLiteral(".part");
        const Error error = copyRunning(restore.database, undoPart, cancel, true);
        if (error != NoError) {
            return fail(error == WriteError || error == Unreadable ? UndoFailed : error);
        }
    }
    return NoError;
}

qint64 DatabaseCopy::madeAt(const QString &name, qint64 madeAt, qint64 fileTimeMs, bool *dayOnly)
{
    *dayOnly = false;
    if (madeAt > 0) {
        return madeAt * 1000;
    }
    static const QRegularExpression pattern(QStringLiteral("^sailcast-([0-9]{4}-[0-9]{2}-[0-9]{2})"));
    const QDate day = QDate::fromString(pattern.match(name).captured(1), Qt::ISODate);
    if (!day.isValid() || (fileTimeMs > 0 && QDateTime::fromMSecsSinceEpoch(fileTimeMs).date() == day)) {
        return fileTimeMs;
    }
    *dayOnly = true;
    return QDateTime(day, QTime(12, 0)).toMSecsSinceEpoch();
}
