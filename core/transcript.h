// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPT_H
#define TRANSCRIPT_H

#include <QByteArray>
#include <QJsonArray>
#include <QList>
#include <QString>

#include "feedtypes.h"

// (467) A piece of a transcript as it is shown: one or a few sentences of one speaker
struct TranscriptBlock
{
    qint64 startMs = -1;    // -1 = the transcript has no times
    qint64 endMs = -1;
    QString speaker;        // empty = not known
    QString text;           // plain text, never HTML
};

// (467) Reads transcripts of podcast episodes: SRT, WebVTT, JSON (Podcasting 2.0, a bare list
// of segments, whisper and whisper.cpp), HTML and plain text. Pure functions without network,
// database or files, so they can run in a worker thread.
namespace Transcript {

enum Format { Unknown, Vtt, Srt, Json, Html, Text, Unsupported };

enum Error {
    NoError,
    Empty,          // nothing in the file
    TooLarge,       // more than MaxBytes
    NotText,        // PDF or other binary data
    WebPage,        // a web page (a login, an error) where a transcript with times was expected
    Unreadable      // broken: no usable text or most of the times wrong
};

const int MaxBytes = 5 * 1024 * 1024;

struct Result
{
    Error error = NoError;
    Format format = Unknown;
    bool timed = false;                 // blocks have times and are sorted by them
    QList<TranscriptBlock> blocks;
};

// The content decides about the format; expected (from the feed or the file name) only tells
// a web page or a broken file from plain text.
Result parse(const QByteArray &data, Format expected = Unknown);

// Format by MIME type, else by the ending of the address or file name
Format formatOf(const QString &type, const QString &address);
QString suffixOf(Format format);        // "vtt", "srt", "json", "html", "txt"

// The offer to load: the podcast's language (e.g. "de") first, then VTT, SRT, JSON, HTML, text;
// -1 = none that can be read
int bestOffer(const QList<TranscriptOffer> &offers, const QString &podcastLanguage);

// The block that is spoken at the position; -1 = none (before the first one, or no times)
int blockAt(const Result &transcript, qint64 positionMs);

// (470) Does a transcript go with an episode of that length? The end of its last block against
// the duration; an outro without words and a changed advertisement are nothing unusual
enum Fit { FitUnknown, Fits, TooShort, TooLong };
Fit fitOf(qint64 lastMs, qint64 durationMs);

// How offers are stored (episodes.transcripts, archive)
QJsonArray offersToArray(const QList<TranscriptOffer> &offers);
QList<TranscriptOffer> offersFromArray(const QJsonArray &array);
QString offersToJson(const QList<TranscriptOffer> &offers);     // "" = none
QList<TranscriptOffer> offersFromJson(const QString &json);

// Bytes to text: UTF-8, UTF-16 (with or without a byte order mark), else Windows-1252.
// ok = false: binary data
QString decode(const QByteArray &data, bool *ok);

} // namespace Transcript

#endif // TRANSCRIPT_H
