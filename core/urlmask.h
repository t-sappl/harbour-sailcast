// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef URLMASK_H
#define URLMASK_H

#include <QRegularExpression>
#include <QString>
#include <QUrl>

// Hides secrets in feed and media addresses shown to the user (error
// messages, podcast errors, logs): values of query parameters that usually
// carry a token (Patreon "?auth=…", "token", "key", "sig", …) and a user
// name/password in the address. Works on any text, so a whole error
// message can be passed in. The full address stays where it is needed
// (database, sync, OPML export, the "Add podcast" field).
namespace UrlMask {

inline QString maskText(const QString &text)
{
    static const QRegularExpression query(QStringLiteral(
        "([?&;](?:auth|token|access_token|key|apikey|api_key|secret|sig|signature|password|pass|pw|hash|session|sid)=)"
        "[^&#\\s\"'<>]+"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression userInfo(QStringLiteral("(://)[^/@\\s\"'<>]+@"));
    QString result = text;
    result.replace(query, QStringLiteral("\\1…"));
    result.replace(userInfo, QStringLiteral("\\1…@"));
    return result;
}

// (413, code review) Does the address look personal: a login in it, a known
// token parameter, any parameter with a long value, or a long token in the
// path (32+ characters with letters and digits), or a folder "private" in the
// path (482: ".../private/<id>.rss" of paid feeds)? Used where an address leaves
// the phone (shared page, OPML, fyyd): such feeds stay out. Public feeds with
// ids of 24 characters (a hex id) or a UUID pass.
inline bool looksPrivate(const QString &url) {
    if (maskText(url) != url) return true;
    // (413, code review) a secret looks like a long mixed string of letters and digits:
    // in a query value, or as a path segment (not the host, not a dashed UUID or slug)
    static const QRegularExpression longParam(QStringLiteral("[?&;][^=&#]*=(?=[^&#]*[0-9])(?=[^&#]*[A-Za-z])[^&#]{24,}"));
    static const QRegularExpression longToken(QStringLiteral("(?:^|/)(?=[A-Za-z0-9_]*[0-9])(?=[A-Za-z0-9_]*[A-Za-z])[A-Za-z0-9_]{32,}(?:[/.]|$)"));
    const int q = url.indexOf(QLatin1Char('?'));
    const QString path = QUrl(q >= 0 ? url.left(q) : url).path();
    static const QRegularExpression privatePart(QStringLiteral("(?:^|/)private(?:/|$)"),
                                                QRegularExpression::CaseInsensitiveOption);
    return url.contains(longParam) || path.contains(longToken) || path.contains(privatePart);
}

} // namespace UrlMask

#endif // URLMASK_H
