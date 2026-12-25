// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef AUDIOTAGS_H
#define AUDIOTAGS_H

#include <QByteArray>
#include <QList>
#include <QString>

struct AudioChapter
{
    qint64 startMs;
    QString title;
};

// (477) What an audio file says about itself: MP3, M4A/M4B, Ogg Vorbis, Opus, FLAC, WAV. For
// local folders (audiobooks, lectures). Reads only, never writes. A few milliseconds per file, more
// from a memory card: call it in a worker.
struct AudioTags
{
    bool readable = false;      // an audio file (its tags may be empty)
    QString title;
    QString album;
    QString artist;
    int track = 0;              // 0 = not given
    int disc = 0;
    QString date;               // as written: "2024", "2024-05-03", "2024-05-03T10:00:00"
    qint64 durationMs = 0;
    QByteArray cover;           // JPEG, PNG … as in the file: the front cover, else the first picture
    QList<AudioChapter> chapters;   // by their start

    // A damaged file gives what could be read, or readable = false; never throws
    static AudioTags read(const QString &path, bool withCover = true);

    // Texts of old Windows programs: declared as Latin-1, meant as Windows-1252 („ “ – …)
    static QString fromWindows(const QString &latin1);
};

#endif // AUDIOTAGS_H
