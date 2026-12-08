// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef GPODDERFILES_H
#define GPODDERFILES_H

#include <atomic>

#include <QList>
#include <QSet>
#include <QStringList>
#include <QString>

class Database;

// (419) The downloaded files of gpodder-sailfish: which of its episodes
// (state 1 = downloaded) have a file in a folder the user chose, and which
// episode of Sailcast each belongs to. Nothing is copied or changed here;
// only the gPodder database (read-only), the folder (stat) and Sailcast's
// database (read) are looked at.
//
// The folder of a podcast is PodcastChannel.download_folder, the file
// PodcastEpisode.download_filename: "<base>/<folder>/<file>", else (the user
// copied the files flat) "<base>/<file>". No guessing by title or size.
struct GpodderFileEntry
{
    enum Status {
        Found,          // the file is there with the size gPodder knew (or none known)
        SizeDiffers,    // there, but another size than gPodder noted: still usable
        Missing,        // no file (or an empty one) at either place
        UnknownEpisode, // the episode is not in Sailcast (podcast not imported / not subscribed)
        AlreadyHere     // the episode has a download in Sailcast already
    };
    int status = Missing;
    qint64 episodeId = 0;
    qint64 podcastId = 0;
    QString title;
    QString folder;         // gPodder's folder name of the podcast
    QString fileName;       // gPodder's file name
    QString source;         // the file found
    qint64 size = 0;        // its size
    qint64 expected = 0;    // gPodder's file_size (0 = unknown)
    bool archive = false;   // "keep" in gPodder
};

struct GpodderFilesReport
{
    bool ok = false;
    QString error;
    QList<GpodderFileEntry> entries;
    int total = 0;          // episodes gPodder lists as downloaded
    int found = 0;
    int sizeDiffers = 0;
    int missing = 0;
    int unknown = 0;
    int alreadyHere = 0;
    qint64 usableBytes = 0; // of Found + SizeDiffers
    QString suggestedBase;  // no hit in the folder, but one below it
    int usable() const { return found + sizeDiffers; }
};

namespace GpodderFiles {

// suggest = false (421, the search): no "folder below" walk
GpodderFilesReport scan(Database *database, const QString &gpodderDb, const QString &baseFolder,
                        bool suggest = true);

// (421) The podcast folder names of the downloaded episodes in the gPodder
// database (only safe names); empty with *error set when it cannot be read
QSet<QString> downloadFolders(const QString &gpodderDb, QString *error);

// (421) Where gPodder's files may lie: below each root (Downloads, Music,
// Videos, cards), down to maxDepth levels, every folder that holds at least
// one of these podcast folders - most hits first. Pure file system work (no
// database), runs in a worker thread. Hidden folders and symbolic links to
// folders are not entered; at most maxDirs folders are listed.
// Each root has its own budget (a full Downloads never hides the card);
// cancel (may be null) is polled per folder.
QStringList findBases(const QStringList &roots, const QSet<QString> &folders, int maxDepth = 3,
                      int maxDirs = 20000, const std::atomic<bool> *cancel = nullptr);

// A name from the gPodder database that may be joined to a path: not empty,
// no "/" and no "..", not hidden-parent tricks
bool safeName(const QString &name);

} // namespace GpodderFiles

#endif // GPODDERFILES_H
