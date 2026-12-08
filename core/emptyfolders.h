// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef EMPTYFOLDERS_H
#define EMPTYFOLDERS_H

#include <QString>
#include <QStringList>

#include <atomic>

// (422) Podcast folders without any episode file: the daily clean-up and the
// list on "Where are my podcasts?". Pure file system work (no database), so
// it runs in a worker thread; whether a folder.jpg or a playlist is
// Sailcast's own is for the caller to decide (it needs the database).
namespace EmptyFolders {

enum Kind {
    Content,        // audio/video files, subfolders or unreadable: never touched
    Empty,          // nothing in it
    OwnOnly,        // only files named like Sailcast's own folder.jpg / playlist
    ArchiveOnly,    // episodes.json (an archive entry) and maybe own files, no episode files
    OtherFiles      // no episode files, but foreign files (feed.xml, cover.jpg, notes ...)
};

Kind classify(const QString &folder);

struct Scan
{
    QStringList empty;          // completely empty
    QStringList ownOnly;        // only own-looking extras (the caller verifies, then removes)
    QStringList archiveOnly;    // archive entries without files
    QStringList otherFiles;     // no episode files, but other files: stay
    int removedEmpty = 0;       // folders removed during the scan (removeEmpty = true)
};

// Looks at the folders directly below each root (the roots themselves are
// never touched). removeEmpty: completely empty folders are removed right
// away (for a memory card: the caller must not do that in the GUI thread).
// Stops early when *cancel becomes true.
Scan scan(const QStringList &roots, bool removeEmpty, const std::atomic<bool> *cancel);

} // namespace EmptyFolders

#endif
