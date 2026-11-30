// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FILENAMES_H
#define FILENAMES_H

#include <QString>

struct EpisodeRow;

// Readable, portable file and folder names for downloads and the archive.
// The names have to work on FAT/exFAT (SD cards), NTFS and in cloud storage
// (rclone), so the characters forbidden there are replaced.
namespace FileNames {

// Replaces / \ : * ? " < > | and control characters with "-", collapses
// white space, removes leading/trailing dots and spaces and cuts to
// maxLength characters. Never returns an empty string.
QString safe(const QString &name, int maxLength = 120);

// (398e, Thomas 26 Nov) For files that Sailcast writes anew and owns (the
// playlist "<folder>.m3u8"): the indexer did not recognise some lists whose
// name had "#" or an apostrophe - also # ' % & become "_". Download and
// folder names stay as safe() makes them (their paths are stored; a change
// would split a podcast into two folders).
QString indexerSafe(const QString &name);

// File extension (without dot) for a media file, from the URL path or the
// MIME type; "mp3" if neither tells
QString extension(const QString &url, const QString &mimeType);

// "2021-06-19 S01E01 - Auf dem Rummel.mp3" (date of publication in UTC)
QString forEpisode(const EpisodeRow &episode);

// (380) Cuts a file or folder name so its UTF-8 form has at most maxBytes
// bytes (vfat and most Linux file systems: 255 bytes per name; umlauts take
// two, CJK three). The extension (after the last dot, up to 8 characters)
// is kept; never cuts inside a character (surrogate pairs stay whole).
QString fitBytes(const QString &name, int maxBytes);

} // namespace FileNames

#endif // FILENAMES_H
