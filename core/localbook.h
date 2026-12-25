// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LOCALBOOK_H
#define LOCALBOOK_H

#include <QByteArray>
#include <QList>
#include <QString>

#include "feedtypes.h"

// (478) What the scan of a folder of the user finds and what the database keeps of it

struct LocalFile
{
    QString rel;            // path below the book folder, the identity of the file
    qint64 size = 0;
    qint64 mtime = 0;       // seconds
    QString title;
    qint64 durationMs = 0;
    int disc = 0;
    int track = 0;
    qint64 date = 0;        // from its tags (seconds), 0 = none: the date of the file counts then
    QString mimeType;
    bool fresh = false;             // read just now: the chapters below are the file's
    QList<ParsedChapter> chapters;
};

// What is stored of a file, to know it again without reading it
struct LocalKnown
{
    qint64 size = 0;
    qint64 mtime = 0;
    qint64 durationMs = 0;
    int disc = 0;
    int track = 0;
    qint64 date = 0;
    QString title;
};

struct LocalBook
{
    QString folder;                 // absolute path
    QString title;                  // the name of the folder
    bool directFilesOnly = false;   // files directly in the chosen folder: its subfolders are books
    QList<LocalFile> files;         // in the order they are to be heard
    QString picture;                // cover file in the folder, empty = none
    QByteArray embeddedCover;       // of the first file that has one, only when there is no picture
};

#endif // LOCALBOOK_H
