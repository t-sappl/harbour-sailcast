// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef AUDIOFOLDER_H
#define AUDIOFOLDER_H

#include <QList>
#include <QString>
#include <QStringList>

struct AudioTags;

// (477) A folder with audio files as one book or series: which files, in which order, and which
// picture stands for it. Reads only.
class AudioFolder
{
public:
    struct Item
    {
        QString file;       // name in the folder
        QString title;      // from the playlist (#EXTINF), for a file without a title of its own
    };

    // Audio by its name (not hidden files, not what a download has not finished)
    static bool isAudio(const QString &fileName);
    // The audio files directly in the folder, by name
    static QStringList audioFiles(const QString &folder);

    // "2 Sea" before "10 Harbor", case does not matter
    static bool nameLess(const QString &a, const QString &b);

    // The order of the playlist in the folder (.m3u, .m3u8), files it does not name behind it.
    // Without one: by disc and track if every file has its own, else by name. tags: of the files,
    // by their index (missing ones count as without a track)
    static QList<Item> ordered(const QString &folder, const QStringList &files, const QList<AudioTags> &tags);

    // The playlist with the name of the folder, else the first by name that names one of the files
    static QList<Item> playlist(const QString &folder, const QStringList &files);

    // cover.*, folder.*, front.* – else the large one of Windows – else the only picture of the
    // folder; the path, or empty: then the picture in the first file counts
    static QString picture(const QString &folder);
};

#endif // AUDIOFOLDER_H
