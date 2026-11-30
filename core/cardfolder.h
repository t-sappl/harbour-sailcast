// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

// (400, Thomas 27 Nov) The folder of the downloads on a memory card, relative
// to the card's mount point: "Podcasts" (default) or the user's own path of up
// to four folders ("susi/backup/podcast-sammlung"). Kept here once for all
// threads (download, verify, rescan and move jobs read it); AppCore sets it
// from the setting card.folder when the database opens and when it changes.
// Never an absolute path: a new card gets the same folder.
namespace CardFolder {

QString defaultName();
// The current relative path (never empty)
QString relative();
void setRelative(const QString &path);
// <mount>/<relative>, cleaned
QString root(const QString &mountPoint);
// Error code of an input ("" = valid); clean gets the normalized path
// (trimmed, no leading or trailing "/"). Codes: empty, root, tooDeep,
// emptyPart, dot, leadingDot, badChar, trailing, tooLong, system.
QString check(const QString &input, QString *clean);
// (400, review) The card folders used before (relative, newest last, the
// default included): only files below one of them are moved into the
// current folder, and only these folders (and their emptied podcast folders)
// are cleaned up after a move - never other folders of the card
QStringList previous();
void setPrevious(const QStringList &paths);
// <root>/<one folder>/<file> - case ignored (vfat/exFAT)
bool inFolder(const QString &path, const QString &root);
// a == b or a is above b, case ignored
bool sameOrAbove(const QString &a, const QString &b);
// Folder below the mount point (at least one level) and at most this many
// levels deep (four of the path + the podcast folder): what a move may clean up
int maxDepth();

} // namespace CardFolder
