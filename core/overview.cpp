// SPDX-License-Identifier: GPL-3.0-or-later
#include "overview.h"

#include <QSet>

#include <algorithm>

#include "htmlexport.h"

namespace Overview {

namespace {

const char *const DayFormat = "yyyyMMdd";

QDate dateOf(int day)
{
    return QDate::fromString(QString::number(day), QLatin1String(DayFormat));
}

QString escape(const QString &text)
{
    return HtmlExport::escape(text);
}

bool safeLink(const QString &url)
{
    return url.startsWith(QLatin1String("http://")) || url.startsWith(QLatin1String("https://"));
}

QString percent(double share, double least)
{
    return QString::number(qRound(qBound(least, share, 1.0) * 100));
}

QString image(const Item &item)
{
    return item.cover.isEmpty()
            ? QStringLiteral("<b class=\"in\" aria-hidden=\"true\">%1</b>").arg(escape(item.title.trimmed().left(1).toUpper()))
            : QStringLiteral("<img alt=\"\" src=\"data:image/jpeg;base64,%1\">").arg(QString::fromLatin1(item.cover.toBase64()));
}

// A cover that grows and shows its name; the name leads to the web page of the podcast
QString cover(const Item &item, const QString &cssClass)
{
    const bool link = safeLink(item.link);
    return QStringLiteral("<%1 class=\"cvw %2\" title=\"%3\"%4>%5<span class=\"go\">%6</span></%1>")
            .arg(link ? QStringLiteral("a") : QStringLiteral("span"), cssClass, escape(item.title),
                 link ? QStringLiteral(" target=\"_blank\" rel=\"noopener\" href=\"%1\"").arg(escape(item.link)) : QString(),
                 image(item), escape(item.title) + (link ? QStringLiteral(" \u203a") : QString()));
}

QString buttons(const Item &item, const Sheet &sheet)
{
    QString html;
    if (safeLink(item.feedUrl)) {
        html += QStringLiteral("<a class=\"pl\" data-cp=\"%1\" data-ok=\"%2\" href=\"%1\">%3</a>")
                .arg(escape(item.feedUrl), escape(sheet.copied), escape(sheet.subscribe));
    }
    if (safeLink(item.link)) {
        html += QStringLiteral("<a class=\"pl\" target=\"_blank\" rel=\"noopener\" href=\"%1\">%2</a>")
                .arg(escape(item.link), escape(sheet.website));
    }
    return html.isEmpty() ? html : QStringLiteral("<div class=\"pls\">%1</div>").arg(html);
}

const char *const Style =
    ":root{color-scheme:light dark;--a:#ffdfe8;--b:#fff4ea;--c:#dff1f5;--tx:#2a1512;--mu:#7a5a52;--ac:#b8391f;--bx:#ffffffb0;--ln:#0000001f}"
    "@media(prefers-color-scheme:dark){:root{--a:#541c3a;--b:#2b120b;--c:#0f2a33;--tx:#fff;--mu:#e6c3b9;--ac:#ffb4a0;--bx:#ffffff1f;--ln:#ffffff26}}"
    "*{box-sizing:border-box}html{background:var(--b)}body{margin:0;min-height:100vh;color:var(--tx);font:16px/1.45 system-ui,sans-serif;"
    "background:linear-gradient(135deg,var(--a),var(--b) 50%,var(--c)) no-repeat}"
    "main{max-width:640px;margin:0 auto;padding:0 22px 34px}"
    ".wall{display:grid;grid-template-columns:repeat(8,1fr);gap:3px;margin:0 -22px 24px}"
    ".cvw{position:relative;display:block;aspect-ratio:1;color:inherit;text-decoration:none;transition:transform .15s;border-radius:6px}"
    ".cvw img,.cvw .in{display:flex;align-items:center;justify-content:center;width:100%;height:100%;object-fit:cover;border-radius:inherit;background:var(--bx);font-size:22px}"
    ".go{display:none;position:absolute;left:0;right:0;bottom:0;padding:2px 3px;background:#000c;color:#fff;font-size:8px;line-height:1.25;text-align:center;border-radius:0 0 6px 6px;overflow-wrap:anywhere}"
    ".cvw:hover,.cvw:focus,.cvw.on{transform:scale(1.9);z-index:5}.cvw:hover .go,.cvw:focus .go,.cvw.on .go{display:block}"
    ".wall .cvw:nth-child(8n+1){transform-origin:left center}.wall .cvw:nth-child(8n){transform-origin:right center}"
    ".wall .cvw:nth-child(-n+8){transform-origin:center top}.wall .cvw:first-child{transform-origin:left top}.wall .cvw:nth-child(8){transform-origin:right top}"
    "h1{font-size:30px;line-height:1.2;margin:0;padding-top:4px}.nw h1{padding-top:34px}.pe{color:var(--ac);font-size:18px}"
    ".nu{font-size:92px;font-weight:800;line-height:1.05;color:var(--ac)}.nu span{font-size:30px;font-weight:400;color:var(--tx);margin-left:12px}"
    ".co{color:var(--mu);font-size:18px}.g{display:grid;grid-template-columns:1fr 1fr;gap:14px;margin:20px 0}"
    ".bx{background:var(--bx);border-radius:14px;padding:12px;text-align:center}.bx b{display:block;font-size:28px;color:var(--ac)}.bx span{color:var(--mu);font-size:14px}"
    "h2{font-size:20px;color:var(--ac);margin:24px 0 10px}"
    ".one{display:flex;gap:18px;align-items:center}.one .cvw{width:132px;flex:none;border-radius:14px}.one .cvw:hover,.one .cvw:focus,.one .cvw.on{transform:scale(1.25);transform-origin:left center}.one .go{font-size:12px;border-radius:0 0 14px 14px}"
    ".tx{min-width:0;flex:1}.tx b{display:block;font-size:22px;line-height:1.25;overflow-wrap:anywhere}.tx i{font-style:normal;color:var(--mu)}"
    ".bar{height:9px;border-radius:5px;background:var(--ac);margin-top:8px}"
    ".row{display:flex;gap:12px;align-items:center;margin-top:12px}.row .cvw{width:46px;flex:none}.row .tx b{font-size:16px;font-weight:600}.row .bar{height:6px;margin-top:4px}"
    ".row .cvw:hover,.row .cvw:focus,.row .cvw.on{transform:scale(2.4);transform-origin:left center}.row .go{font-size:6px}.row .va{color:var(--ac);white-space:nowrap}"
    ".c0{background:#6a9a3f}.c1{background:#b8762c}.c2{background:#c23a3a}.c3{background:#2f9393}"
    ".pls{margin-top:6px}.pl{display:inline-block;margin:2px 8px 2px 0;padding:2px 12px;border:1px solid var(--ln);border-radius:14px;color:var(--ac);text-decoration:none;font-size:13px}"
    ".mo{display:flex;gap:4px;align-items:flex-end;height:84px}.mo i{flex:1;background:var(--ac);opacity:.85;border-radius:4px 4px 0 0}"
    ".ml{display:flex;justify-content:space-between;color:var(--mu);font-size:13px;margin-top:4px}"
    ".cl{text-align:center;margin-top:24px}.sv{text-align:center;margin-top:16px}"
    ".mw{display:flex;align-items:center;justify-content:center;gap:9px;margin-top:22px;font-size:14px;color:var(--mu)}.mw a{color:inherit}.mw img{width:24px;height:24px;display:block}";

} // namespace

Numbers numbers(const QList<ListeningEntry> &entries, const QDate &from, const QDate &to)
{
    Numbers n;
    const int first = from.isValid() ? from.toString(QLatin1String(DayFormat)).toInt() : 0;
    const int last = to.isValid() ? to.toString(QLatin1String(DayFormat)).toInt() : 99999999;
    QHash<qint64, qint64> byEpisode;
    QHash<qint64, qint64> byPodcast;
    QHash<qint64, int> firstHeard;      // of the whole log
    int logStart = 0;
    for (const ListeningEntry &e : entries) {
        if (e.seconds <= 0 || !dateOf(e.day).isValid()) {
            continue;
        }
        logStart = logStart == 0 ? e.day : qMin(logStart, e.day);
        if (!firstHeard.contains(e.podcastId) || e.day < firstHeard.value(e.podcastId)) {
            firstHeard.insert(e.podcastId, e.day);
        }
        if (e.day < first || e.day > last) {
            continue;
        }
        n.seconds += e.seconds;
        n.perDay[e.day] += e.seconds;
        byEpisode[e.episodeId] += e.seconds;
        byPodcast[e.podcastId] += e.seconds;
    }
    for (QHash<qint64, qint64>::const_iterator it = byEpisode.constBegin(); it != byEpisode.constEnd(); ++it) {
        n.episodes += it.value() >= 60 ? 1 : 0;
    }
    for (QHash<qint64, qint64>::const_iterator it = byPodcast.constBegin(); it != byPodcast.constEnd(); ++it) {
        n.podcasts += it.value() >= 60 ? 1 : 0;
        n.ranking.append(qMakePair(it.key(), it.value()));
    }
    std::sort(n.ranking.begin(), n.ranking.end(), [](const QPair<qint64, qint64> &a, const QPair<qint64, qint64> &b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });

    QList<int> days = n.perDay.keys();
    std::sort(days.begin(), days.end());
    qint64 weekdays[8] = { 0 };
    QDate previous;
    int streak = 0;
    for (int day : days) {
        const QDate date = dateOf(day);
        if (!n.first.isValid()) {
            n.first = date;
        }
        streak = previous.isValid() && previous.daysTo(date) == 1 ? streak + 1 : 1;
        n.longestStreak = qMax(n.longestStreak, streak);
        previous = date;
        weekdays[date.dayOfWeek()] += n.perDay.value(day);
    }
    for (int i = 1; i <= 7; ++i) {
        if (weekdays[i] > weekdays[n.bestWeekday]) {
            n.bestWeekday = i;
        }
    }

    if (logStart > 0 && from.isValid()) {
        const int known = dateOf(logStart).addDays(28).toString(QLatin1String(DayFormat)).toInt();
        for (int i = 0; i < n.ranking.size() && n.discovery == 0; ++i) {
            const int heard = firstHeard.value(n.ranking.at(i).first);
            if (heard >= first && heard >= known && n.ranking.at(i).second >= 1800) {
                n.discovery = n.ranking.at(i).first;
            }
        }
    }
    return n;
}

QString html(const Sheet &s)
{
    QString html = QStringLiteral("<!DOCTYPE html>\n<html lang=\"%1\"><head><meta charset=\"utf-8\">"
                                  "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                                  "<title>%2</title><style>%3</style></head><body><main%4>\n")
            .arg(escape(s.lang), escape(s.title), QString::fromLatin1(Style),
                 s.wall.isEmpty() ? QStringLiteral(" class=\"nw\"") : QString());
    if (!s.wall.isEmpty()) {
        html += QStringLiteral("<div class=\"wall\">");
        for (const Item &item : s.wall) {
            html += cover(item, QString());
        }
        html += QStringLiteral("</div>\n");
    }
    html += QStringLiteral("<h1>%1</h1><div class=\"pe\">%2</div><div class=\"nu\">%3<span>%4</span></div>")
            .arg(escape(s.title), escape(s.period), escape(s.number), escape(s.unit));
    if (!s.comparison.isEmpty()) {
        html += QStringLiteral("<div class=\"co\">%1</div>").arg(escape(s.comparison));
    }
    html += QStringLiteral("<div class=\"g\"><div class=\"bx\"><b>%1</b><span>%2</span></div>"
                           "<div class=\"bx\"><b>%3</b><span>%4</span></div></div>\n")
            .arg(escape(s.episodes), escape(s.episodesLabel), escape(s.podcasts), escape(s.podcastsLabel));
    for (int i = 0; i < s.top.size(); ++i) {
        const Item &item = s.top.at(i);
        if (i == 0) {
            html += QStringLiteral("<h2>%1</h2><div class=\"one\">%2<div class=\"tx\"><b>%3</b><i>%4</i><div class=\"bar\"></div>%5</div></div>\n")
                    .arg(escape(s.topTitle), cover(item, QString()), escape(item.title), escape(item.value), buttons(item, s));
        } else {
            html += QStringLiteral("<div class=\"row\">%1<div class=\"tx\"><b>%2</b><div class=\"bar c%3\" style=\"width:%4%\"></div>%5</div><span class=\"va\">%6</span></div>\n")
                    .arg(cover(item, QString()), escape(item.title), QString::number((i - 1) % 4), percent(item.share, 0.02),
                         buttons(item, s), escape(item.value));
        }
    }
    if (!s.discovery.isEmpty()) {
        const Item &item = s.discovery.first();
        html += QStringLiteral("<h2>%1</h2><div class=\"row\">%2<div class=\"tx\"><b>%3</b>%4</div><span class=\"va\">%5</span></div>\n")
                .arg(escape(s.discoveryTitle), cover(item, QString()), escape(item.title), buttons(item, s), escape(item.value));
    }
    if (s.bars.size() > 1) {
        html += QStringLiteral("<h2>%1</h2><div class=\"mo\">").arg(escape(s.barsTitle));
        for (const Bar &bar : s.bars) {
            html += QStringLiteral("<i title=\"%1\" style=\"height:%2%\"></i>").arg(escape(bar.label), percent(bar.share, 0.03));
        }
        html += QStringLiteral("</div><div class=\"ml\"><span>%1</span><span>%2</span></div>\n")
                .arg(escape(s.bars.first().label), escape(s.bars.last().label));
    }
    if (!s.closing.isEmpty()) {
        html += QStringLiteral("<div class=\"cl\">%1</div>\n").arg(escape(s.closing));
    }
    // The podcasts named here, as a list for any podcast app
    HtmlExport::Folder list;
    QSet<qint64> seen;
    for (const Item &item : s.top + s.discovery + s.wall) {
        if (safeLink(item.feedUrl) && !seen.contains(item.podcastId)) {
            seen.insert(item.podcastId);
            HtmlExport::Podcast p;
            p.title = item.title;
            p.feedUrl = item.feedUrl;
            p.link = item.link;
            list.podcasts.append(p);
        }
    }
    if (!list.podcasts.isEmpty()) {
        html += QStringLiteral("<div class=\"sv\"><a class=\"pl\" download=\"sailcast-overview.opml\" href=\"data:text/x-opml;base64,%1\">%2</a></div>\n")
                .arg(QString::fromLatin1(HtmlExport::opmlOf(QList<HtmlExport::Folder>() << list).toUtf8().toBase64()), escape(s.saveList));
    }
    html += QStringLiteral("<div class=\"mw\">%1<a target=\"_blank\" rel=\"noopener\" href=\"https://github.com/t-sappl/harbour-sailcast\">%2</a></div>\n")
            .arg(s.icon.isEmpty() ? QString()
                                  : QStringLiteral("<img alt=\"\" src=\"data:image/png;base64,%1\">").arg(QString::fromLatin1(s.icon.toBase64())),
                 escape(s.madeWith));
    return html + HtmlExport::commonScript() + QStringLiteral("</main></body></html>\n");
}

} // namespace Overview
