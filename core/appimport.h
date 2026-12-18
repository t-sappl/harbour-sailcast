// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef APPIMPORT_H
#define APPIMPORT_H

#include <QString>

#include "gpodderfiles.h"
#include "gpodderimport.h"

class Database;

// (434) One-off import from the database of two more podcast apps:
//
//  - Podcatcher (harbour-podcatcher, SQLite "podcatcher.sql": tables channels and
//    episodes). No GUIDs: episodes are matched by their media address
//    (downloadLink). Takes over subscriptions, "finished" (a finished episode has
//    no file: Podcatcher deletes it) and the downloaded files named in
//    playLocation. The play position is not in the database.
//  - PodQast (harbour-podqast, SQLite "podqast.sqlite", peewee: podcast, podpost,
//    podpostchapter, queuedata). Takes over subscriptions, listened, position (ms),
//    chapters, the queue (into the playlist), favorites and the downloaded files
//    (podpost.file_path, a name like <sha256>.mp3; a favorite's symbolic link is
//    resolved to the file).
//
// The file is opened read-only. Under Sailjail the app cannot read the data
// folder of the other app: the database (and, for files, their folder) is copied
// to a readable place first.
//
// An episode imported without a real GUID gets "import:<media address>"; the first
// feed update replaces it by the GUID of the feed (Database::applyFeed), keeping
// everything else.
namespace AppImport {

enum App { Unknown = 0, Podcatcher = 1, Podqast = 2 };

// Which app wrote this database (by its tables); Unknown if none of the two
App detect(const QString &path);

GpodderImportResult run(App app, Database *database, const QString &path);

// The downloaded files of the app as the report of the gPodder files (the same
// planning and taking over). The file is where the database says, else (the
// folder of the other app is not readable) with the same name in baseFolder.
// preferBase: look in baseFolder first.
GpodderFilesReport files(App app, Database *database, const QString &path, const QString &baseFolder = QString());

} // namespace AppImport

#endif // APPIMPORT_H
