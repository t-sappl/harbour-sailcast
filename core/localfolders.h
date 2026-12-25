// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LOCALFOLDERS_H
#define LOCALFOLDERS_H

#include <QString>
#include <QStringList>

// (478) Folders of the user that are shown as podcasts (audiobooks, lectures). THE rule: Sailcast
// never changes, moves or deletes anything in them. Such a podcast has a "file:" address and so do
// its episodes; they are never "downloaded". On top of that every place that deletes or moves files
// asks isProtected() first, so a wrong database entry cannot reach the user's files either.
// The list of protected folders is kept here for all threads (set by the app from the database).
namespace LocalFolders {

// A podcast or episode address of a folder or file of the user
bool isLocalUrl(const QString &url);
QString toUrl(const QString &path);
QString toPath(const QString &url);     // empty if not a "file:" address

// The protected folders (absolute paths). Replaces the list
void setRoots(const QStringList &roots);
QStringList roots();

// The path is one of the folders or lies in one. Also through symbolic links
bool isProtected(const QString &path);
// Deleting or moving the folder would reach into one of the folders: it lies in one, or one lies in it
bool overlaps(const QString &folder);

// `path` is `folder` or lies in it (by name; on a memory card case does not matter)
bool isInside(const QString &path, const QString &folder);

// Why the folder cannot be added: empty = it can. ownFolders: where Sailcast itself writes
// (downloads, Music/Podcasts, the archive …), which may neither contain it nor lie in it
enum Refusal { Ok, Missing, TooLarge, OwnFolder };
Refusal refusal(const QString &folder, const QStringList &ownFolders);

// The only way the parts of the app that move or delete files do it: refused for a protected path
// (a rename from it or into it too). Same results as the functions of Qt and of the system
bool removeFile(const QString &path);
bool renameFile(const QString &from, const QString &to);
bool removeDir(const QString &path);        // only if empty
int sysUnlink(const char *path);            // -1 and errno as the system call
int sysRename(const char *from, const char *to);
int sysRmdir(const char *path);

} // namespace LocalFolders

#endif // LOCALFOLDERS_H
