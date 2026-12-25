// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FEEDTYPES_H
#define FEEDTYPES_H

#include <QList>
#include <QString>
#include <QStringList>

// Plain data structures shared by the feed parser, the database and the
// importers. No Qt object model, so they can be copied between threads.

struct ParsedChapter
{
    qint64 startMs = 0;
    QString title;
    QString href;
    QString image;
};

// (244) podcast:alternateEnclosure: another version of the episode's media
// (video, other bitrate, HLS stream); the first http(s) podcast:source
struct ParsedAlternate
{
    QString url;
    QString mimeType;
    qint64 length = 0;
    int bitrate = 0;
    int height = 0;
    QString title;
    QString lang;
    QString rel;
    bool isDefault = false;
};

// (467) podcast:transcript: a transcript the feed offers (loaded only on demand)
struct TranscriptOffer
{
    QString url;
    QString type;       // MIME type as in the feed
    QString language;   // as in the feed, may be empty
    QString rel;        // "captions" or empty
};

struct ParsedEpisode
{
    QString guid;           // falls back to the media URL if the feed has none
    QString title;
    QString description;    // plain description / summary
    QString descriptionHtml; // content:encoded or Atom content, if present
    QString link;
    QString url;            // media URL (enclosure)
    QString mimeType;
    qint64 fileSize = 0;
    qint64 published = 0;   // seconds since the epoch, 0 = unknown
    int duration = 0;       // seconds, 0 = unknown
    QString imageUrl;       // episode image (itunes:image), may be empty
    QString chaptersUrl;    // podcast:chapters (JSON), loaded later
    QList<ParsedChapter> chapters; // Podlove Simple Chapters in the feed
    // (1.7) Chapters from the show notes, filled by the parse worker when the
    // feed has none of its own and names no podcast:chapters file. Not part
    // of the episode hash. notesParsed = the parser looked (the result may be
    // empty); false for feeds that did not go through the worker.
    QList<ParsedChapter> notesChapters;
    bool notesParsed = false;
    int season = 0;         // itunes:season / podcast:season, 0 = none (83)
    int episodeNumber = 0;  // itunes:episode / podcast:episode, 0 = none (83)
    QString type;           // itunes:episodeType "trailer" or "bonus"; empty = "full" (193)
    QList<ParsedAlternate> alternates; // podcast:alternateEnclosure with a source (244)
    QList<TranscriptOffer> transcripts; // podcast:transcript (467)
};

// podcast:funding (83): a link to support the podcast
struct ParsedFunding
{
    QString url;
    QString title;
};

struct ParsedFeed
{
    QString title;
    QString link;
    QString description;
    QString author;
    QString coverUrl;
    QString newUrl;         // itunes:new-feed-url
    QList<ParsedFunding> funding; // podcast:funding (83)
    QString language;       // <language>, primary subtag in lower case ("de" for "de-AT") (123)
    // itunes:category, "Category" and "Category/Subcategory" (English names
    // of the Apple list, as in the feed), at most 10 (123)
    QStringList categories;
    QString podcastGuid;    // channel podcast:guid, as in the feed (274)
    QString medium;         // channel podcast:medium in lower case ("podcast", "video", ...) (274)
    QList<ParsedEpisode> episodes;
    bool repaired = false;  // broken XML was repaired completely (see FeedParser)

    bool isEmpty() const { return title.isEmpty() && episodes.isEmpty(); }
};

#endif // FEEDTYPES_H
