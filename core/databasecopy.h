// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DATABASECOPY_H
#define DATABASECOPY_H

#include <QAtomicInt>
#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include "transcriptmanager.h"

// (472) The copies of the database that take long with a large library (120 MB: seconds), in a
// worker thread: a backup of the running database, and what a restore needs before the database is
// replaced. The replacing itself is a rename and stays with AppCore.
class DatabaseCopy : public QObject
{
    Q_OBJECT
public:
    enum Error { NoError, Stopped, Unreadable, NotSailcast, Damaged, TooNew, NoSpace, WriteError, UndoFailed };

    explicit DatabaseCopy(QObject *parent = nullptr);
    ~DatabaseCopy() override;       // waits for the block or the check in work

    struct Backup
    {
        QString database;           // the running one
        QString directory;
        QString day;                // "2026-12-22": sailcast-<day>.db.gz, "-2" beside one of another phone
        QString installId;
        QList<TranscriptManager::BackupItem> transcripts;
        int keep = 5;
    };
    // -> backedUp(), in the order of the calls
    void backUp(const Backup &backup);

    struct Restore
    {
        QString source;             // .db, or packed (.db.gz)
        QString database;           // the running one: only read here
        QString part;               // the new one, complete and checked when restorePrepared(NoError) comes
        QString undo;               // copy of the running one; may be the source itself
    };
    // -> restorePrepared(). Nobody may change the running database meanwhile (Database::setReadOnly)
    void prepareRestore(const Restore &restore);

    // (473) A copy "before ..." of the running database, unpacked so that nothing waits longer than it
    // must; it takes its name when it is complete -> copied()
    void copyAside(const QString &database, const QString &target);

    struct Pack
    {
        QString directory;          // the backups
        QString installId;
        QString database;           // its copies from before a change of the schema
    };
    // (473) Packs what is not packed yet, one after the other -> packEnded(). A backup, a restore or a
    // copy stops it at once and does not wait; the next call goes on
    void pack(const Pack &pack);
    bool isPacking() const { return m_packing; }
    void stopPacking() { m_stopPacking.store(1); }

    // The parts (any thread). A copy of a database in use, as it is at one moment: a file of its own
    // without a journal beside it. "backup.madeAt" in it says when it was made
    static Error copyRunning(const QString &database, const QString &target, const QAtomicInt *cancel = nullptr,
                             bool unreadableToo = false);
    static Error backUpNow(const Backup &backup, QString *path, bool *withoutTranscripts, const QAtomicInt *cancel = nullptr);
    static Error prepareNow(const Restore &restore, QString *detail, const QAtomicInt *cancel = nullptr);
    // The backups of this phone in a folder, the newest first; (473) both kinds
    static QStringList ownBackups(const QString &directory, const QString &installId);
    // A file and what SQLite may have laid beside it; false = one could not be removed
    static bool removeWithJournals(const QString &path);
    // Replaces the target in one step: it is always the old or the new file, never none or half
    static bool replaceFile(const QString &source, const QString &target);

    // When a backup was made: as it says itself (madeAt, seconds, 0 = before 472), else the time of
    // the file. Only the day when the file is of another day than its name: it was copied later
    static qint64 madeAt(const QString &name, qint64 madeAt, qint64 fileTimeMs, bool *dayOnly);

signals:
    void backedUp(int error, const QString &path, bool withoutTranscripts);
    void restorePrepared(int error, const QString &detail);
    void copied(int error, const QString &path);
    void packEnded(bool complete);

private:
    friend class DatabaseCopyJob;
    Q_INVOKABLE void onCopied(int error, const QString &path) { emit copied(error, path); }
    Q_INVOKABLE void onPackEnded(bool complete)
    {
        m_packing = false;
        emit packEnded(complete);
    }
    Q_INVOKABLE void onBackedUp(int error, const QString &path, bool withoutTranscripts)
    {
        emit backedUp(error, path, withoutTranscripts);
    }
    Q_INVOKABLE void onPrepared(int error, const QString &detail) { emit restorePrepared(error, detail); }

    QAtomicInt m_cancel;
    QAtomicInt m_stopPacking;
    bool m_packing = false;
    QThreadPool m_pool;
};

#endif // DATABASECOPY_H
