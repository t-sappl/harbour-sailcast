// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPTCOPIES_H
#define TRANSCRIPTCOPIES_H

#include <QByteArray>
#include <QString>

class Database;

// (478) The transcript of a kept episode beside its audio file in the archive folder, in its own
// format: "2026-01-02 - Title.mp3" -> "2026-01-02 - Title.vtt", for other apps and for later.
//
// Never touches a file Sailcast did not write: what it wrote is recorded with its SHA-256
// ("transcriptCopy:<path>" = "<sha256>\t<audio file>"). A file without a record, or changed since,
// is neither replaced nor removed. The copy follows its audio file: when that was moved or
// deleted, the copy at the old place goes (sweep()) and a new one is written at the new place.
namespace TranscriptCopies {

QString pathFor(const QString &audioFile, const QString &suffix);

enum Result { Written, Present, Foreign, Failed };
// source: the stored transcript; sha256: of it
Result write(Database *database, const QString &audioFile, const QString &source, const QString &sha256,
             const QString &suffix);

// Removes the copies whose audio file is gone; returns how many. A folder that is not there now
// (memory card taken out) is left alone
int sweep(Database *database);

// (479) The episode is no longer kept: its copies go (only what Sailcast wrote, unchanged)
void removeFor(Database *database, const QString &audioFile);

// Written by Sailcast, unchanged since, and its audio file is gone: may go with the folder
bool isLeftOver(const Database *database, const QString &path);
// Removes such a file with its record; false: it is still there. Any other file stays (true)
bool removeLeftOver(Database *database, const QString &path);

// A database from another phone: the files here were put there by the user, none is Sailcast's
void forgetAll(Database *database);

} // namespace TranscriptCopies

#endif // TRANSCRIPTCOPIES_H
