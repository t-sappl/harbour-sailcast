// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcriptloader.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include "netutil.h"
#include "transcript.h"

namespace {

const int StallTimeoutMs = 30000;
const int MaxRedirects = 5;

bool isHttps(const QUrl &url)
{
    return url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0;
}

bool isHttp(const QUrl &url)
{
    return url.scheme().compare(QLatin1String("http"), Qt::CaseInsensitive) == 0;
}

bool isThisDevice(const QUrl &url)
{
    const QString host = url.host().toLower();
    return host == QLatin1String("localhost") || host == QLatin1String("127.0.0.1") || host == QLatin1String("::1");
}

} // namespace

TranscriptLoader::TranscriptLoader(QNetworkAccessManager *network, const Request &request, QObject *parent)
    : QObject(parent)
    , m_network(network)
    , m_request(request)
{
}

TranscriptLoader::~TranscriptLoader()
{
    cancel();
}

QUrl TranscriptLoader::firstAddress(const QString &url, const QString &feedUrl)
{
    QUrl address(url.trimmed());
    if (!address.isValid() || address.host().isEmpty() || !(isHttp(address) || isHttps(address))) {
        return QUrl();
    }
    if (!mayFollow(address, feedUrl)) {
        address.setScheme(QStringLiteral("https"));
        if (address.port() == 80) {
            address.setPort(-1);
        }
    }
    return address;
}

bool TranscriptLoader::mayFollow(const QUrl &target, const QString &feedUrl)
{
    return isHttps(target) || (isHttp(target) && (isThisDevice(target) || !isHttps(QUrl(feedUrl))));
}

bool TranscriptLoader::mayLogIn(const QUrl &target, const QString &feedUrl)
{
    const QUrl feed(feedUrl);
    return !feed.host().isEmpty() && target.host().compare(feed.host(), Qt::CaseInsensitive) == 0
            && (isHttps(target) || !isHttps(feed));
}

void TranscriptLoader::start()
{
    m_url = firstAddress(m_request.url, m_request.feedUrl);
    if (!m_url.isValid() || m_url.isEmpty()) {
        QTimer::singleShot(0, this, [this]() { end(BadAddress); });
        return;
    }
    m_upgraded = isHttps(m_url) && isHttp(QUrl(m_request.url.trimmed()));
    send();
}

void TranscriptLoader::cancel()
{
    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void TranscriptLoader::send()
{
    QNetworkRequest request(m_url);
    request.setRawHeader("User-Agent", NetworkAccess::userAgent());
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    if (!m_request.etag.isEmpty()) {
        request.setRawHeader("If-None-Match", m_request.etag.toUtf8());
    }
    if (!m_request.lastModified.isEmpty()) {
        request.setRawHeader("If-Modified-Since", m_request.lastModified.toUtf8());
    }
    if (!m_request.user.isEmpty() && !m_request.password.isEmpty() && mayLogIn(m_url, m_request.feedUrl)) {
        const QByteArray credentials = (m_request.user + QLatin1Char(':') + m_request.password).toUtf8();
        request.setRawHeader("Authorization", "Basic " + credentials.toBase64());
    }
    QNetworkReply *reply = m_network->get(request);
    m_reply = reply;

    QTimer *stall = new QTimer(reply);
    stall->setSingleShot(true);
    stall->setInterval(StallTimeoutMs);
    connect(stall, &QTimer::timeout, this, [this, reply]() {
        m_timeout = true;
        reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, reply, stall](qint64 received, qint64 total) {
        stall->start();
        if (received > Transcript::MaxBytes || total > Transcript::MaxBytes) {
            m_tooLarge = true;
            reply->abort();
            return;
        }
        emit progress(received, total);
    });
    connect(reply, &QNetworkReply::finished, this, &TranscriptLoader::onFinished);
    stall->start();
}

void TranscriptLoader::onFinished()
{
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if (!reply) {
        return;
    }
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    m_answer.status = status;
    if (m_tooLarge || m_timeout) {
        end(m_tooLarge ? TooLarge : Timeout);
        return;
    }
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        const QUrl target = reply->url().resolved(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
        if (!target.isValid() || target.host().isEmpty() || ++m_redirects > MaxRedirects) {
            end(TooManyRedirects);
        } else if (!mayFollow(target, m_request.feedUrl)) {
            end(Insecure);
        } else {
            m_url = target;
            send();
        }
        return;
    }
    if (status == 304) {
        end(NotModified);
    } else if (status == 404 || status == 410) {
        end(NotFound);
    } else if (status == 401 || status == 403) {
        end(Denied);
    } else if (status >= 400) {
        end(ServerError);
    } else if (reply->error() != QNetworkReply::NoError) {
        // An address offered with http whose server has no https at all
        const bool noHttps = m_upgraded && m_redirects == 0 && status == 0
                && (reply->error() == QNetworkReply::ConnectionRefusedError
                    || reply->error() == QNetworkReply::SslHandshakeFailedError);
        end(noHttps ? Insecure : NoConnection);
    } else {
        m_answer.data = reply->readAll();
        m_answer.etag = QString::fromLatin1(reply->rawHeader("ETag"));
        m_answer.lastModified = QString::fromLatin1(reply->rawHeader("Last-Modified"));
        end(m_answer.data.size() > Transcript::MaxBytes ? TooLarge : NoError);
    }
}

void TranscriptLoader::end(Error error)
{
    if (error != NoError) {
        m_answer.data.clear();
    }
    emit finished(int(error), m_answer);
}
