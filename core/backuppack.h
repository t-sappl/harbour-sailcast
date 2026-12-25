// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef BACKUPPACK_H
#define BACKUPPACK_H

#include <QAtomicInt>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include "gzipfile.h"

// (473) Backups as files: "sailcast-<day>.db", packed "sailcast-<day>.db.gz". A new one is packed
// (DatabaseCopy::backUpNow), older ones once, one after the other. The unpacked file goes only when
// the packed one is complete, on the disk and was compared with it. Blocking, for a worker thread.
namespace BackupPack {

enum Result { Packed, NotOurs, Stopped, NoSpace, Failed };

// The dated backups in a folder, both kinds
QStringList patterns();
// The path without ".db" or ".db.gz"
QString stemOf(const QString &path);
// The path, or the packed file if it has taken the place of this one meanwhile
QString existing(const QString &path);
// `stem`, "<stem>-2" ...: the first of which no file belongs to another phone or to nobody known
QString freeStem(const QString &stem, const QString &installId);
// The other kind of the same name (".db" beside ".db.gz")
void removeOther(const QString &path);
// Of the backups of this phone in a folder the newest `keep` stay, `newest` always
void prune(const QString &folder, const QString &installId, int keep, const QString &newest);

// A list of {path, owner, modified ...} read at the moment when both kinds of one backup are there
QVariantList withoutDoubles(const QVariantList &backups);

// `source` into `target`, compared, with the time of the source; the source stays
Result packTo(const QString &source, const QString &target, const GzipFile::About &about, const QAtomicInt *cancel);
// One file: packed beside itself, then removed with what SQLite laid beside it. A backup of another
// phone and one with a log that is not empty stay as they are. anyOwner: a copy the app made itself
Result packOne(const QString &path, const QString &installId, bool anyOwner, const QAtomicInt *cancel);
// The dated ones in a folder and, not on a card, "before-restore.db" and "before-merge.db"; on a card
// only those with the id of this phone. False = stopped
bool packFolder(const QString &folder, const QString &installId, bool onCard, const QAtomicInt *cancel);
// The copies made before a change of the schema: "<database>.before-v<number>", nothing else
bool packSchemaCopies(const QString &database, const QAtomicInt *cancel);

} // namespace BackupPack

#endif // BACKUPPACK_H
