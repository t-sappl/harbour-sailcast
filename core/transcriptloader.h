// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPTLOADER_H
#define TRANSCRIPTLOADER_H

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

// (468) Loads one transcript a feed offers. One object per request; it stores nothing.
//
// - A feed with https never makes us load over plain http: an http address is tried with
//   https instead, a redirect to http ends it (Insecure). Own test servers on this device
//   are left out of that rule. A feed with http may offer http.
// - The feed's login is only sent to the host of the feed, never in clear text for an https feed.
// - No cookies, at most MaxRedirects redirects and Transcript::MaxBytes.
class TranscriptLoader : public QObject
{
    Q_OBJECT
public:
    enum Error {
        NoError,
        NotModified,    // 304: the stored one is still the newest
        BadAddress,
        Insecure,
        NotFound,       // 404, 410
        Denied,         // 401, 403
        ServerError,
        NoConnection,
        Timeout,
        TooLarge,
        TooManyRedirects
    };

    struct Request
    {
        QString url;
        QString feedUrl;
        QString user;           // login of the feed
        QString password;
        QString etag;           // of the stored transcript, empty = load in any case
        QString lastModified;
    };

    struct Answer
    {
        QByteArray data;
        QString etag;
        QString lastModified;
        int status = 0;         // HTTP
    };

    TranscriptLoader(QNetworkAccessManager *network, const Request &request, QObject *parent = nullptr);
    ~TranscriptLoader();

    void start();       // finished() follows, never from within start()
    void cancel();      // no finished() any more

    const Request &request() const { return m_request; }

    // The address to ask first; invalid = not to be loaded. (for tests)
    static QUrl firstAddress(const QString &url, const QString &feedUrl);
    static bool mayFollow(const QUrl &target, const QString &feedUrl);
    static bool mayLogIn(const QUrl &target, const QString &feedUrl);

signals:
    void progress(qint64 received, qint64 total);
    void finished(int error, const TranscriptLoader::Answer &answer);

private:
    void send();
    void onFinished();
    void end(Error error);

    QNetworkAccessManager *m_network;
    Request m_request;
    Answer m_answer;
    QUrl m_url;
    QPointer<QNetworkReply> m_reply;
    int m_redirects = 0;
    bool m_upgraded = false;    // the offer says http, asked with https
    bool m_tooLarge = false;
    bool m_timeout = false;
};

#endif // TRANSCRIPTLOADER_H
