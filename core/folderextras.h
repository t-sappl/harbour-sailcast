// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FOLDEREXTRAS_H
#define FOLDEREXTRAS_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include <functional>

class Database;
class QNetworkAccessManager;
class QNetworkReply;

// (375, 1.6 part 1) Files for OTHER players in the podcast folders that lie
// outside the app's own download folder (Music folder, archive folder;
// later the SD card):
//
//   <folder>/<folder name>.m3u8   playlist: UTF-8, "#EXTM3U", "# Sailcast"
//                                 (marker), per episode "#EXTINF:<s>,<title>"
//                                 + the file name; oldest first, only audio
//                                 files that are there
//   <folder>/folder.jpg           cover: the feed's cover, at most 800 px,
//                                 baseline JPEG, quality 85
//
// Never touches a file Sailcast did not write: a playlist is Sailcast's
// only with the header "#EXTM3U" + "# Sailcast" AND its SHA-256 recorded
// ("folderPlaylist:<folder>"; edited by the user = not ours any more);
// anything else stays as it is (nothing written then); a cover is Sailcast's only
// if its SHA-256 is recorded for this folder (setting "folderCover:<folder>"
// = "<sha256>\t<source url>"). Any other cover in the folder (folder.*,
// cover.*, front.*, albumart.* in any case; except the archive's own
// cover.* in a Sailcast archive folder) means: no folder.jpg - and an own
// folder.jpg is removed then (the user put theirs). Copied to another
// device, the record is missing: the cover counts as foreign (safe side).
//
// Written only when the content changed (QSaveFile). The folders come from
// the files, not from settings; folders written to once are remembered
// ("podcast.<id>.extraFolders") so that the playlist goes when the last
// file goes. Switch: "folders.playlist" (default "1") and per podcast
// "podcast.<id>.playlist" ("", "1", "0").
class FolderExtras : public QObject
{
    Q_OBJECT
public:
    // Scales encoded image data to a JPEG for folder.jpg; empty = cannot.
    // Runs in a worker thread. Without one (CLI: no QtGui) no folder.jpg.
    typedef std::function<QByteArray(const QByteArray &)> CoverScaler;

    explicit FolderExtras(Database *database, QObject *parent = nullptr);
    ~FolderExtras();

    void setDownloadDirectory(const QString &dir) { m_downloadDirectory = dir; }
    void setVideoRoot(const QString &root) { m_videoRoot = root; }
    void setCoverScaler(const CoverScaler &scaler) { m_scaler = scaler; }

    bool enabledFor(qint64 podcastId) const;
    // Folders outside the download folder that hold audio files of the podcast
    QStringList externalFolders(qint64 podcastId) const;
    // Writes, renews or removes the playlists and covers of one podcast
    // (all in one go: finishes a started job first)
    void update(qint64 podcastId);
    // (410) The same in small steps, one folder per step (a card needs
    // 100-350 ms per folder for the fsync): beginUpdate() reads the
    // database and the files, every updateStep() writes one folder (the
    // last one also keeps the remembered folders); true = more to do
    bool beginUpdate(qint64 podcastId);
    bool updateStep();
    bool updateBusy() const { return m_job.active; }
    void finishUpdate();
    // (410, review) Drops a started job (a move began: its file list is out of date)
    void abortUpdate() { m_job = Job(); }
    qint64 updatePodcastId() const { return m_job.podcastId; }
    // All podcasts with external files or remembered folders
    void updateAll();
    // (408) The podcasts updateAll() goes through (for doing them in steps)
    QList<qint64> podcastIdsForUpdateAll() const;
    // (382) Setting debug.timing: also the playlists left as they were
    void setTimingLog(bool on) { m_timingLog = on; }

    // For removing empty folders: true if the file is Sailcast's own
    // playlist or cover (then it may go with the folder)
    bool isOwnExtra(const QString &folder, const QString &fileName) const;
    // Removes Sailcast's own playlist and cover of a folder; false if one of
    // them could not be removed
    bool removeOwnExtras(const QString &folder);

    // folder.jpg in the folder is Sailcast's (SHA-256 recorded for it)
    static bool isOwnCover(const Database *database, const QString &folder);
    // A cover in the folder that Sailcast did not write (the archive's own
    // cover.* in a Sailcast archive folder does not count)
    static bool hasForeignCover(const Database *database, const QString &folder);
    // (398e) "<folder name>.m3u8" with # ' % & replaced (FileNames::indexerSafe)
    static QString playlistName(const QString &folder);
    // The name before 398e (the folder name as it is); equal to playlistName
    // when the folder name has none of the characters
    static QString legacyPlaylistName(const QString &folder);
    static bool isOwnPlaylist(const Database *database, const QString &folder);
    // The same for a list of this file name (the record is the folder's)
    static bool isOwnPlaylistNamed(const Database *database, const QString &folder, const QString &fileName);
    // All cover-like image files in the folder (folder.*, cover.*, front.*,
    // albumart.* - case does not matter)
    static QStringList coverFiles(const QString &folder);
    static QByteArray sha256Hex(const QByteArray &data);
    static QByteArray fileSha256Hex(const QString &path);

private:
    bool m_timingLog = false;
    struct Entry
    {
        qint64 published;
        qint64 id;
        int duration;
        QString title;
        QString fileName;
    };
    // (410) A podcast being done in steps
    struct Job
    {
        bool active = false;
        qint64 podcastId = 0;
        bool enabled = false;
        QStringList folders;
        QHash<QString, QList<Entry> > byFolder;
        QStringList keep;
        int next = 0;
        int episodes = 0;
        qint64 dbMs = 0;
        qint64 statMs = 0;
        qint64 writeMs = 0;
    };
    Job m_job;
    void updateFolder(qint64 podcastId, const QString &folder, const QList<Entry> &entries, bool enabled);
    bool writePlaylist(const QString &folder, const QList<Entry> &entries, const QString &podcastTitle);
    bool removeOwnPlaylist(const QString &folder);
    bool removeOwnCover(const QString &folder);
    void updateCover(qint64 podcastId, const QString &folder);
    void fetchCover(qint64 podcastId, const QString &folder, const QString &url);
    bool isInternal(const QString &folder) const;
    QStringList rememberedFolders(qint64 podcastId) const;
    void setRememberedFolders(qint64 podcastId, const QStringList &folders);
    Q_INVOKABLE void onScaled(int podcastId, const QString &folder, const QString &url, const QByteArray &jpeg);
    QSet<qint64> otherPodcastsFolders(qint64 podcastId, const QString &folder) const;

    Database *m_database;
    QNetworkAccessManager *m_network;
    QThreadPool m_pool;
    CoverScaler m_scaler;
    QString m_downloadDirectory;
    QString m_videoRoot;
    QSet<QString> m_coverBusy;      // folders whose cover is being fetched
    QSet<QString> m_coverFailed;    // URLs that failed in this session (no retry loop)
};

#endif // FOLDEREXTRAS_H
