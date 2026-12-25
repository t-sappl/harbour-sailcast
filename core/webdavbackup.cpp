// SPDX-License-Identifier: GPL-3.0-or-later
#include "webdavbackup.h"
#include "backuppack.h"
#include "cardbackups.h"
#include "gzipfile.h"
#include "netutil.h"

#include <QBuffer>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QRunnable>
#include <QStorageInfo>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>

// The first bytes of a file that can be a backup
static const char SqliteHeader[] = "SQLite format 3";

class PackJob : public QRunnable
{
public:
    PackJob(WebDavBackup *target, const QString &source, const QString &file)
        : m_target(target), m_source(source), m_file(file) {}

    // The target waits for it before it goes
    void run() override
    {
        int blocks = 0;
        const int result = GzipFile::pack(m_source, m_file, &m_target->m_cancelPacking, [this, &blocks](qint64 done, qint64 total) {
            if (blocks++ % 16 == 0) {
                QMetaObject::invokeMethod(m_target, "onPackProgress", Qt::QueuedConnection, Q_ARG(qint64, done), Q_ARG(qint64, total));
            }
        }, CardBackups::aboutFile(m_source));
        QMetaObject::invokeMethod(m_target, "onPacked", Qt::QueuedConnection, Q_ARG(int, result));
    }

private:
    WebDavBackup *m_target;
    QString m_source;
    QString m_file;
};

WebDavBackup::WebDavBackup(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
{
    NetworkAccess::keepAccessible(m_network);
    m_pool.setMaxThreadCount(1);
}

WebDavBackup::~WebDavBackup()
{
    m_cancelPacking.store(1);
    m_pool.waitForDone();
    // Replies end with the manager; their answers are not wanted any more
    if (m_uploadReply) {
        m_uploadReply->disconnect(this);
    }
    if (m_fetchReply) {
        m_fetchReply->disconnect(this);
    }
    if (!m_workFile.isEmpty()) {
        QFile::remove(m_workFile);
    }
}

bool WebDavBackup::prepare(Account *account, const QString &server, const QString &user, const QString &password,
                           const QString &folder)
{
    QString base = server.trimmed();
    while (base.endsWith(QLatin1Char('/'))) {
        base.chop(1);
    }
    if (base.isEmpty() || user.trimmed().isEmpty() || password.isEmpty()) {
        return false;
    }
    account->folderUrl = base + QStringLiteral("/remote.php/dav/files/")
            + QString::fromLatin1(QUrl::toPercentEncoding(user.trimmed()))
            + QLatin1Char('/') + QString::fromLatin1(QUrl::toPercentEncoding(folder));
    account->auth = "Basic " + (user.trimmed() + QLatin1Char(':') + password).toUtf8().toBase64();
    return true;
}

QString WebDavBackup::tagOf(const QString &name)
{
    static const QRegularExpression pattern(QStringLiteral("-([0-9a-f]{6})\\.db(\\.gz)?$"));
    return pattern.match(name).captured(1);
}

QString WebDavBackup::uploadName(const QString &localPath, const QString &tag)
{
    const QString base = QFileInfo(BackupPack::stemOf(localPath)).fileName();
    const QString end = QLatin1Char('-') + tag;
    return (base.endsWith(end) ? base : base + end) + QStringLiteral(".db.gz");
}

bool WebDavBackup::isBackupName(const QString &name)
{
    return name.startsWith(QLatin1String("sailcast-"))
            && (name.endsWith(QLatin1String(".db")) || name.endsWith(QLatin1String(".db.gz")));
}

QString WebDavBackup::Account::urlOf(const QString &name) const
{
    return folderUrl + QLatin1Char('/') + QString::fromLatin1(QUrl::toPercentEncoding(name));
}

void WebDavBackup::watch(QNetworkReply *reply)
{
    // (433, review) The restore page waits for the answer of fetch() (no back gesture meanwhile);
    // (472) an upload without an end kept every later copy from starting
    QTimer *stall = new QTimer(reply);
    stall->setSingleShot(true);
    stall->setInterval(m_timeLimit);
    connect(stall, &QTimer::timeout, reply, [reply]() {
        reply->setProperty("stalled", true);
        reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, stall, [stall]() { stall->start(); });
    // Everything handed over: the last part may still be on its way, and the server stores the file
    const int limit = m_timeLimit;
    connect(reply, &QNetworkReply::uploadProgress, stall, [stall, limit](qint64 sent, qint64 total) {
        stall->start(total > 0 && sent >= total ? 5 * limit : limit);
    });
    connect(reply, &QNetworkReply::finished, stall, &QTimer::stop);
    stall->start();
}

void WebDavBackup::upload(const QString &server, const QString &user, const QString &password,
                          const QString &localPath, const QString &workFile, const QString &folder, int keep,
                          const QString &tag, qint64 madeAt)
{
    m_lost = false;
    if (isRunning()) {
        return;
    }
    if (!prepare(&m_uploadAccount, server, user, password, folder)) {
        emit finished(false, QStringLiteral("No Nextcloud account"));
        return;
    }
    m_step = Packing;
    m_stopping = false;
    m_partSent = false;
    m_localPath = localPath;
    m_workFile = workFile;
    m_keep = keep;
    m_tag = tag;
    m_madeAt = madeAt;
    m_confirmed = false;
    m_cancelPacking.store(0);
    m_sendFile = BackupPack::existing(localPath);
    if (GzipFile::isPacked(m_sendFile)) {
        QMetaObject::invokeMethod(this, "onPacked", Qt::QueuedConnection, Q_ARG(int, GzipFile::Ok));
        return;
    }
    m_sendFile = workFile;
    m_pool.start(new PackJob(this, localPath, workFile));
}

void WebDavBackup::onPacked(int result)
{
    if (m_step != Packing || endedByStop()) {
        return;
    }
    if (result == GzipFile::ReadError && QFile::exists(m_localPath + QStringLiteral(".gz"))) {
        m_sendFile = m_localPath + QStringLiteral(".gz");       // (473) packed for the phone just now
        result = GzipFile::Ok;
    }
    if (result != GzipFile::Ok) {
        done(false, result == GzipFile::ReadError ? QStringLiteral("Cannot read %1").arg(m_localPath)
                                                  : result == GzipFile::NoSpace ? QStringLiteral("Not enough space on the phone")
                                                                                : QStringLiteral("Cannot write %1").arg(m_workFile));
        return;
    }
    m_step = Sending;
    emit uploadStep(Sending, 0, QFileInfo(m_sendFile).size());
    makeFolder();
}

void WebDavBackup::stopUpload()
{
    if (m_step == Idle || m_step == Finishing || m_stopping) {
        return;
    }
    m_stopping = true;
    m_cancelPacking.store(1);
    if (m_uploadReply) {
        m_uploadReply->abort();     // its finished() goes on with endedByStop()
    }
}

bool WebDavBackup::endedByStop()
{
    if (!m_stopping) {
        return false;
    }
    removeUnfinished();
    m_stopping = false;
    m_step = Idle;
    QFile::remove(m_workFile);
    emit uploadStopped();
    return true;
}

void WebDavBackup::removeUnfinished()
{
    if (!m_partSent) {
        return;
    }
    m_partSent = false;
    QNetworkReply *remove = send(m_uploadAccount, "DELETE", m_uploadAccount.urlOf(QStringLiteral("upload-%1.tmp").arg(m_tag)));
    connect(remove, &QNetworkReply::finished, remove, &QNetworkReply::deleteLater);
}

QList<WebDavBackup::Entry> WebDavBackup::entriesOf(const QByteArray &listing)
{
    // One <d:response> per file: href, getlastmodified (RFC 1123), getcontentlength
    QList<Entry> entries;
    Entry current;
    QXmlStreamReader xml(listing);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() && !xml.isEndElement()) {
            continue;
        }
        if (xml.namespaceUri() != QLatin1String("DAV:")) {
            continue;
        }
        const QStringRef tag = xml.name();
        if (xml.isStartElement() && tag == QLatin1String("response")) {
            current = Entry();
        } else if (xml.isStartElement() && tag == QLatin1String("href")) {
            const QString href = QUrl::fromPercentEncoding(xml.readElementText().toUtf8());
            current.name = href.section(QLatin1Char('/'), -1);
        } else if (xml.isStartElement() && tag == QLatin1String("getlastmodified")) {
            QString text = xml.readElementText().trimmed();
            // "Thu, 23 Oct 2026 09:21:00 GMT" - Qt's RFC 2822 parser
            // wants the zone as an offset
            text.replace(QLatin1String("GMT"), QLatin1String("+0000"));
            const QDateTime time = QDateTime::fromString(text, Qt::RFC2822Date);
            current.modified = time.isValid() ? time.toMSecsSinceEpoch() : 0;
        } else if (xml.isStartElement() && tag == QLatin1String("getcontentlength")) {
            current.size = xml.readElementText().toLongLong();
        } else if (xml.isEndElement() && tag == QLatin1String("response")) {
            if (isBackupName(current.name)) {
                entries.append(current);
            }
        }
    }
    return entries;
}

void WebDavBackup::list(const QString &server, const QString &user, const QString &password,
                        const QString &folder)
{
    m_lost = false;
    if (!prepare(&m_account, server, user, password, folder)) {
        emit listed(false, QList<Entry>(), QStringLiteral("No Nextcloud account"));
        return;
    }
    const QByteArray body =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<d:propfind xmlns:d=\"DAV:\"><d:prop><d:getlastmodified/><d:getcontentlength/></d:prop></d:propfind>";
    QNetworkReply *reply = send(m_account, "PROPFIND", m_account.folderUrl + QLatin1Char('/'), body, true);
    watch(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404) {
            // No backup folder yet: no backups
            emit listed(true, QList<Entry>(), QString());
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit listed(false, QList<Entry>(), errorText(reply));
            return;
        }
        QList<Entry> entries = entriesOf(reply->readAll());
        // Newest first; (471) the names of two phones differ after the date
        std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
            return a.modified != b.modified ? a.modified > b.modified : a.name > b.name;
        });
        emit listed(true, entries, QString());
    });
}

void WebDavBackup::fetch(const QString &server, const QString &user, const QString &password,
                         const QString &folder, const QString &name, const QString &localPath)
{
    if (m_fetching) {
        return;
    }
    if (!prepare(&m_account, server, user, password, folder)) {
        emit fetched(false, localPath, QStringLiteral("No Nextcloud account"));
        return;
    }
    // (472) Into a file as it comes: 120 MB were kept in memory before
    QFile *file = new QFile(localPath + QStringLiteral(".part"));
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        delete file;
        emit fetched(false, localPath, QStringLiteral("Cannot write %1").arg(localPath));
        return;
    }
    m_fetching = true;
    m_fetchStopping = false;
    m_fetchError.clear();
    m_fetchPath = localPath;
    QNetworkReply *reply = send(m_account, "GET", m_account.urlOf(name));
    file->setParent(reply);
    m_fetchReply = reply;
    watch(reply);
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (m_fetching) {
            emit fetchStep(received, total);
        }
    });
    connect(reply, &QNetworkReply::readyRead, this, [this, reply, file]() { readFetched(reply, file); });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file]() {
        reply->deleteLater();
        if (m_fetchError.isEmpty() && reply->error() == QNetworkReply::NoError) {
            readFetched(reply, file);
        }
        file->close();
        if (m_fetchStopping) {
            file->remove();
            m_fetching = false;
            emit fetchStopped();
            return;
        }
        if (m_fetchError.isEmpty() && reply->error() != QNetworkReply::NoError) {
            m_fetchError = errorText(reply);
        }
        const qint64 announced = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        if (m_fetchError.isEmpty() && announced > 0 && file->size() < announced) {
            m_fetchError = QStringLiteral("The connection was interrupted");
        }
        // A SQLite database starts with this header, a packed one is checked when it is unpacked
        if (m_fetchError.isEmpty() && !GzipFile::isPacked(file->fileName())) {
            QFile head(file->fileName());
            if (!head.open(QIODevice::ReadOnly) || !head.read(16).startsWith(SqliteHeader)) {
                m_fetchError = QStringLiteral("Not a Sailcast database");
            }
        }
        if (m_fetchError.isEmpty()) {
            QFile::remove(m_fetchPath);
            if (!QFile::rename(file->fileName(), m_fetchPath)) {
                m_fetchError = QStringLiteral("Cannot write %1").arg(m_fetchPath);
            }
        }
        if (!m_fetchError.isEmpty()) {
            file->remove();
        }
        m_fetching = false;
        emit fetched(m_fetchError.isEmpty(), m_fetchPath, m_fetchError);
    });
}

void WebDavBackup::readFetched(QNetworkReply *reply, QFile *file)
{
    if (!m_fetchError.isEmpty() || m_fetchStopping
            || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
        return;         // not the page of an error
    }
    if (file->pos() == 0) {
        const qint64 size = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        const QStorageInfo storage(QFileInfo(file->fileName()).absolutePath());
        if (storage.isValid() && storage.bytesAvailable() >= 0 && storage.bytesAvailable() - size < GzipFile::SpaceReserve) {
            m_fetchError = QStringLiteral("Not enough space on the phone");
        }
    }
    const QByteArray data = reply->readAll();
    if (m_fetchError.isEmpty() && file->write(data) != data.size()) {
        m_fetchError = QStringLiteral("Cannot write %1").arg(m_fetchPath);
    }
    if (!m_fetchError.isEmpty() && reply->isRunning()) {
        reply->abort();
    }
}

void WebDavBackup::stopFetch()
{
    if (!m_fetching || m_fetchStopping) {
        return;
    }
    m_fetchStopping = true;
    if (m_fetchReply) {
        m_fetchReply->abort();
    }
}

QNetworkReply *WebDavBackup::send(const Account &account, const QByteArray &verb, const QString &url, const QByteArray &body,
                                  bool depthOne, const QString &destination)
{
    QNetworkRequest request{QUrl(url)};
    request.setRawHeader("User-Agent", NetworkAccess::userAgent());
    request.setRawHeader("Authorization", account.auth);
    if (depthOne) {
        request.setRawHeader("Depth", "1");
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/xml; charset=utf-8"));
    }
    if (verb == "GET") {
        request.setRawHeader("Accept-Encoding", "identity");    // (472) the file as it is, also a packed one
    }
    if (!destination.isEmpty()) {
        request.setRawHeader("Destination", QUrl(destination).toEncoded());
        request.setRawHeader("Overwrite", "T");
    }
    // Qt 5.6 has no sendCustomRequest with a QByteArray (5.8): a buffer
    // that lives as long as the reply
    QBuffer *buffer = new QBuffer;
    buffer->setData(body);
    buffer->open(QIODevice::ReadOnly);
    QNetworkReply *reply = m_network->sendCustomRequest(request, verb, buffer);
    buffer->setParent(reply);
    return reply;
}

QString WebDavBackup::errorText(QNetworkReply *reply) const
{
    m_lost = reply->error() == QNetworkReply::NetworkSessionFailedError
             || reply->error() == QNetworkReply::TemporaryNetworkFailureError;
    if (reply->property("stalled").toBool()) {
        return QStringLiteral("No answer from the server for 60 s");
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401 || status == 403) {
        return QStringLiteral("Login failed (HTTP %1)").arg(status);
    }
    if (status > 0) {
        return QStringLiteral("HTTP %1").arg(status);
    }
    return reply->errorString();
}

void WebDavBackup::makeFolder()
{
    QNetworkReply *reply = send(m_uploadAccount, "MKCOL", m_uploadAccount.folderUrl);
    m_uploadReply = reply;
    watch(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (endedByStop()) {
            return;
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // 405: the folder exists already
        if (status == 201 || status == 405) {
            put();
        } else {
            done(false, errorText(reply));
        }
    });
}

void WebDavBackup::put()
{
    QFile *file = new QFile(m_sendFile);
    if (!file->open(QIODevice::ReadOnly)) {
        delete file;
        done(false, QStringLiteral("Cannot read %1").arg(m_sendFile));
        return;
    }
    m_sentSize = file->size();
    // Not ".part": a Nextcloud refuses that ending
    QNetworkRequest request{QUrl(m_uploadAccount.urlOf(QStringLiteral("upload-%1.tmp").arg(m_tag)))};
    request.setRawHeader("User-Agent", NetworkAccess::userAgent());
    request.setRawHeader("Authorization", m_uploadAccount.auth);
    if (m_madeAt > 0) {
        request.setRawHeader("X-OC-Mtime", QByteArray::number(m_madeAt));
    }
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    request.setHeader(QNetworkRequest::ContentLengthHeader, file->size());
    QNetworkReply *reply = m_network->put(request, file);
    file->setParent(reply);
    m_uploadReply = reply;
    m_partSent = true;
    watch(reply);
    connect(reply, &QNetworkReply::uploadProgress, this, [this](qint64 sent, qint64 total) {
        if (m_step == Sending && !m_stopping && total > 0) {
            emit uploadStep(Sending, sent, total);
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (endedByStop()) {
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(false, errorText(reply));
            return;
        }
        moveInPlace();
    });
}

void WebDavBackup::moveInPlace()
{
    m_step = Finishing;
    emit uploadStep(Finishing, 0, 0);
    const QString name = uploadName(m_localPath, m_tag);
    QNetworkReply *reply = send(m_uploadAccount, "MOVE", m_uploadAccount.urlOf(QStringLiteral("upload-%1.tmp").arg(m_tag)), QByteArray(), false, m_uploadAccount.urlOf(name));
    m_uploadReply = reply;
    watch(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done(false, errorText(reply));
            return;
        }
        m_partSent = false;
        listAndPrune();
    });
}

void WebDavBackup::listAndPrune()
{
    const QByteArray body =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<d:propfind xmlns:d=\"DAV:\"><d:prop><d:getlastmodified/><d:getcontentlength/></d:prop></d:propfind>";
    QNetworkReply *reply = send(m_uploadAccount, "PROPFIND", m_uploadAccount.folderUrl + QLatin1Char('/'), body, true);
    m_uploadReply = reply;
    watch(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            // The backup is there; only the clean-up failed
            done(true);
            return;
        }
        QList<Entry> entries = entriesOf(reply->readAll());
        const QString sent = uploadName(m_localPath, m_tag);
        QStringList names;
        for (int i = 0; i < entries.size(); ++i) {
            if (entries.at(i).name == sent && entries.at(i).size == m_sentSize) {
                m_confirmed = true;
            }
            if (tagOf(entries.at(i).name) == m_tag) {     // (471) only of this phone
                names.append(entries.at(i).name);
            }
        }
        std::sort(names.begin(), names.end());
        // (473) Counted by backup: an unpacked and a packed file of the same one are not two
        QStringList stems;
        for (int i = 0; i < names.size(); ++i) {
            if (!stems.contains(BackupPack::stemOf(names.at(i)))) {
                stems.append(BackupPack::stemOf(names.at(i)));
            }
        }
        for (int i = 0; m_keep > 0 && i < names.size(); ++i) {
            if (stems.indexOf(BackupPack::stemOf(names.at(i))) + m_keep >= stems.size()) {
                continue;
            }
            QNetworkReply *remove = send(m_uploadAccount, "DELETE", m_uploadAccount.urlOf(names.at(i)));
            connect(remove, &QNetworkReply::finished, remove, &QNetworkReply::deleteLater);
            for (int k = entries.size() - 1; k >= 0; --k) {
                if (entries.at(k).name == names.at(i)) {
                    entries.removeAt(k);
                }
            }
        }
        emit seen(entries);
        done(true);
    });
}

void WebDavBackup::remove(const QString &server, const QString &user, const QString &password, const QString &folder,
                          const QString &name)
{
    m_lost = false;
    Account account;
    if (!isBackupName(name) || name.contains(QLatin1Char('/')) || !prepare(&account, server, user, password, folder)) {
        emit removed(false, QStringLiteral("No Nextcloud account"));
        return;
    }
    QNetworkReply *reply = send(account, "DELETE", account.urlOf(name));
    watch(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = reply->error() == QNetworkReply::NoError || status == 404;
        emit removed(ok, ok ? QString() : errorText(reply));
    });
}

void WebDavBackup::done(bool ok, const QString &error)
{
    removeUnfinished();
    QFile::remove(m_workFile);
    m_step = Idle;
    emit finished(ok, error);
}
