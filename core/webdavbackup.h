// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WEBDAVBACKUP_H
#define WEBDAVBACKUP_H

#include <QAtomicInt>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// Copies a database backup into the user's Nextcloud (83) - the same
// account as the sync (Nextcloud GPodder Sync), over WebDAV:
//   MKCOL  <server>/remote.php/dav/files/<user>/<folder>   (201, or 405 = exists)
//   PUT    .../<folder>/upload-<tag>.tmp, then MOVE to <file>: (472) a backup that is there is only
//          replaced by a complete one
//   PROPFIND (Depth 1) .../<folder>, DELETE the oldest sailcast-*.db and *.db.gz
//          beyond "keep"
// (472) Packed (gzip) on the server, sailcast-<date>-<tag>.db.gz. (473) So are the backups on the
// phone: the same file is sent. Versions before 472 do not see these files. Reading knows both kinds.
// (471) Two phones with one account: the name on the server gets a tag of the phone at its end
// (sailcast-2026-12-22-1a2b3c.db); only files with the own tag are replaced and deleted.
// The login (app password) is only sent to the server of the account.
// One upload at a time; finished() reports the result.
// Restore (93): list() reads the backups of the folder (name, time, size;
// listed()), fetch() downloads one into a local file (fetched()), packed as it is on the server.
// (472) Both ways can be stopped, and end after a minute without data.
class WebDavBackup : public QObject
{
    Q_OBJECT
public:
    explicit WebDavBackup(QObject *parent = nullptr);

    ~WebDavBackup() override;

    bool isRunning() const { return m_step != Idle; }
    bool isUploading() const { return m_step != Idle; }
    bool isFetching() const { return m_fetching; }
    // The tag in a file name, "" = none (before 471)
    static QString tagOf(const QString &name);
    static QString uploadName(const QString &localPath, const QString &tag);   // on the server (473)
    static bool isBackupName(const QString &name);
    static bool isPackedName(const QString &name) { return name.endsWith(QLatin1String(".gz")); }

    enum Step { Idle, Packing, Sending, Finishing };
    // workFile: where the packed copy lies until it is sent, for a backup that is not packed yet (473).
    // keep: that many of this phone stay, 0 = nothing is removed (473). madeAt: seconds, 0 = unknown; the
    // server shows it as the time of the file
    void upload(const QString &server, const QString &user, const QString &password,
                const QString &localPath, const QString &workFile, const QString &folder, int keep,
                const QString &tag, qint64 madeAt = 0);
    void list(const QString &server, const QString &user, const QString &password, const QString &folder);
    void fetch(const QString &server, const QString &user, const QString &password, const QString &folder,
               const QString &name, const QString &localPath);
    // (473) After finished(true): the server lists the file with the size that was sent
    bool uploadConfirmed() const { return m_confirmed; }
    // (475) The failure just reported came from the network session ending (Wi-Fi off)
    bool connectionLost() const { return m_lost; }
    // (473) Deletes one -> removed(); one that is not there is no error
    void remove(const QString &server, const QString &user, const QString &password, const QString &folder,
                const QString &name);
    // -> uploadStopped() / fetchStopped(), maybe a moment later. Not any more while Finishing
    void stopUpload();
    void stopFetch();
    void setTimeLimit(int ms) { m_timeLimit = ms; }     // without data (tests)

    struct Entry
    {
        QString name;
        qint64 modified = 0;    // ms since the epoch, 0 = unknown
        qint64 size = 0;
    };

signals:
    void uploadStep(int step, qint64 done, qint64 total);
    void uploadStopped();
    void seen(const QList<WebDavBackup::Entry> &entries);       // (473) what is there after an upload
    void removed(bool ok, const QString &error);
    void fetchStep(qint64 done, qint64 total);
    void fetchStopped();
    void finished(bool ok, const QString &error);
    void listed(bool ok, const QList<WebDavBackup::Entry> &entries, const QString &error);
    void fetched(bool ok, const QString &localPath, const QString &error);

private:
    friend class PackJob;
    Q_INVOKABLE void onPacked(int result);
    Q_INVOKABLE void onPackProgress(qint64 done, qint64 total)
    {
        if (m_step == Packing) {
            emit uploadStep(Packing, done, total);
        }
    }
    // (472) One each for the upload and for list/download: a wrong password typed for the list must
    // not end an upload that runs
    struct Account
    {
        QString folderUrl;      // .../remote.php/dav/files/<user>/<folder>
        QByteArray auth;
        QString urlOf(const QString &name) const;
    };
    QNetworkReply *send(const Account &account, const QByteArray &verb, const QString &url, const QByteArray &body = QByteArray(),
                        bool depthOne = false, const QString &destination = QString());
    // Ends a request without data for a minute
    void watch(QNetworkReply *reply);
    void makeFolder();
    void put();
    void moveInPlace();
    void listAndPrune();
    void removeUnfinished();
    void done(bool ok, const QString &error = QString());
    // Stopped by the user: true, everything is told
    bool endedByStop();
    static bool prepare(Account *account, const QString &server, const QString &user, const QString &password, const QString &folder);
    static QList<Entry> entriesOf(const QByteArray &listing);
    QString errorText(QNetworkReply *reply) const;
    mutable bool m_lost = false;
    void readFetched(QNetworkReply *reply, QFile *file);

    QNetworkAccessManager *m_network;
    Step m_step = Idle;
    bool m_stopping = false;
    bool m_partSent = false;        // something of the temporary file may be on the server
    QAtomicInt m_cancelPacking;
    QPointer<QNetworkReply> m_uploadReply;
    Account m_uploadAccount;
    Account m_account;
    QString m_localPath;
    QString m_workFile;
    QString m_sendFile;             // the packed backup itself or the work file
    qint64 m_sentSize = 0;
    bool m_confirmed = false;
    QString m_tag;
    int m_keep = 5;
    qint64 m_madeAt = 0;
    int m_timeLimit = 60000;
    bool m_fetching = false;
    bool m_fetchStopping = false;
    QString m_fetchError;
    QString m_fetchPath;
    QPointer<QNetworkReply> m_fetchReply;
    QThreadPool m_pool;
};

#endif // WEBDAVBACKUP_H
