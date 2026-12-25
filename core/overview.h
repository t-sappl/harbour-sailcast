// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef OVERVIEW_H
#define OVERVIEW_H

#include <QByteArray>
#include <QDate>
#include <QHash>
#include <QList>
#include <QString>

#include "database.h"

// (479) The quick overview of the listening, to share: the numbers of a period, one web page that
// needs nothing else (html()), and the sheet a picture is painted from (src/overviewimage.h).
// Only QtCore here. Texts and dates are filled in by the caller, in the chosen language.
namespace Overview {

struct Numbers
{
    qint64 seconds = 0;             // time actually listened in the period
    int episodes = 0;               // listened to for at least one minute
    int podcasts = 0;               // the same
    int longestStreak = 0;          // days in a row within the period
    int bestWeekday = 0;            // 1 = Monday, 0 = none
    QDate first;                    // first day of the period with listening
    QList<QPair<qint64, qint64> > ranking;      // podcast id, seconds: the most first
    QHash<int, qint64> perDay;      // yyyyMMdd
    // Heard for the first time in the period (and not in the first four weeks of the log, where
    // everything is new), the most heard of them; 0 = none
    qint64 discovery = 0;
};

// entries: the whole log; from/to invalid = no limit
Numbers numbers(const QList<ListeningEntry> &entries, const QDate &from, const QDate &to);

struct Item
{
    qint64 podcastId = 0;
    QString title;
    QString value;          // "24 h · 11 %"
    double share = 0;       // 0..1 of the first
    QString link;           // web page, empty = none
    QString feedUrl;        // public feeds only
    QByteArray cover;       // JPEG, empty = its first letter
};

struct Bar
{
    QString label;
    double share = 0;       // 0..1 of the highest
};

struct Sheet
{
    QString lang, title, period;
    QString number, unit, comparison;
    QString episodes, episodesLabel, podcasts, podcastsLabel;
    QString topTitle;
    QList<Item> top;
    QString discoveryTitle;
    QList<Item> discovery;          // none or one
    QString barsTitle;
    QList<Bar> bars;
    QString closing;                // "Favorite weekday: Saturday · longest streak: 41 days"
    QString madeWith;
    QByteArray icon;                // PNG
    QList<Item> wall;               // 8 or 16, else empty
    // Buttons of the web page
    QString subscribe, copied, website, saveList;
};

// The whole page (UTF-8, <!DOCTYPE html>), light or dark as the browser
QString html(const Sheet &sheet);

} // namespace Overview

#endif // OVERVIEW_H
