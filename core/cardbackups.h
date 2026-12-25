// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CARDBACKUPS_H
#define CARDBACKUPS_H

#include <QAtomicInt>
#include <QFileInfo>
#include <QList>
#include <QObject>
#include <QPair>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "gzipfile.h"

class QThreadPool;

// (471) Backups of the database on a memory card, in the folder "Sailcast-Backups" at its root:
// written for the move to a new phone, listed and brought to the phone for a restore. All file
// access in a worker thread: a card can take seconds or hang (see RemovableMedia).
class CardBackups : public QObject
{
    Q_OBJECT
public:
    // Error codes, translated by AppCore
    static const char *const NoCard;        // not there any more, another one, or read-only
    static const char *const NoSpace;
    static const char *const Unreadable;
    static const char *const WriteError;
    static const char *const NoAnswer;      // the card hangs

    explicit CardBackups(QObject *parent = nullptr);
    ~CardBackups() override;

    static QString folderName();
    // The install id in a backup file, "" = none (before 464) or not readable. Any thread
    static QString ownerOf(const QString &path);
    // (473) What a backup says about itself, packed (from its head) or not
    static GzipFile::About aboutFile(const QString &path);
    // (472) {owner, modified (ms, when it was made), dayOnly}
    static QVariantMap describe(const QFileInfo &file);

    // Copies a backup of the phone to the card, under its name; one of another phone with this name
    // stays (then "-2" ...). The newest `keep` of this phone (installId) stay. -> copied()
    void copyTo(const QString &localPath, const QString &installId, const QString &cardId,
                const QString &cardUuid, const QString &mountPoint, int keep);
    // The backups on these cards, newest first -> listed([{path, name, modified, dayOnly, size, owner}])
    void list(const QStringList &mountPoints);
    // Brings one to the phone -> fetched()
    void fetch(const QString &path, const QString &localPath);

    // (473) Packs the older ones of this phone on these cards, one after the other; any other work on
    // a card stops it, the next call goes on
    void packOlder(const QStringList &mountPoints, const QStringList &cardIds, const QStringList &cardUuids,
                   const QString &installId);

    // The blocking parts (worker thread, tests)
    static QString copyNow(const QString &localPath, const QString &installId, const QString &folder, int keep,
                           QString *target, const volatile bool *cancel = nullptr, QAtomicInt *progress = nullptr);
    static QVariantList listNow(const QStringList &mountPoints);
    static QString copyFile(const QString &source, const QString &target, const volatile bool *cancel = nullptr,
                            QAtomicInt *progress = nullptr);

signals:
    void copied(bool ok, const QString &path, const QString &error);
    void listed(const QVariantList &backups);
    void fetched(bool ok, const QString &localPath, const QString &error);

private:
    struct Shared;
    friend class CardBackupJob;
    Q_INVOKABLE void onCopied(const QString &path, const QString &error)
    {
        m_copying = false;
        emit copied(error.isEmpty(), path, error);
    }
    Q_INVOKABLE void onListed(const QVariantList &backups) { emit listed(backups); }
    Q_INVOKABLE void onFetched(const QString &path, const QString &error)
    {
        m_fetching = false;
        emit fetched(error.isEmpty(), path, error);
    }
    void watch();
    void onWatch();
    void leaveBehind();

    QSharedPointer<Shared> m_shared;
    QThreadPool *m_pool = nullptr;
    QThreadPool *m_packPool = nullptr;      // (473) apart: a list must not wait for it
    // No progress for a minute: the job is given up, a new thread takes the next one
    QTimer m_watch;
    int m_lastProgress = 0;
    int m_quietTicks = 0;
    bool m_copying = false;
    bool m_fetching = false;
    QString m_fetchTarget;
};

#endif // CARDBACKUPS_H
