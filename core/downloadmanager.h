// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DOWNLOADMANAGER_H
#define DOWNLOADMANAGER_H

#include <functional>
#include "cardwriter.h"
#include "database.h"
#include <QHash>
#include <QSet>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

class Database;
class FeedUpdater;
class QFile;
class QNetworkAccessManager;
class QTimer;
class QNetworkReply;

struct CleanupResult
{
    int files = 0;
    qint64 bytes = 0;
    // (274) Played downloads that stayed, and why (only when asked for by the
    // user, "all"): the podcast is set to "never", the podcast is archived,
    // the file is kept in Music/Videos or the archive
    int keptNever = 0;
    int keptArchived = 0;
    int keptInMusic = 0;
    // (391, 4.336) More reasons, also only when asked for: the memory card is not
    // there (its files are never touched, 377), the episode is in the
    // playlist, the episode is in the player
    int keptCardMissing = 0;
    int keptQueued = 0;
    int keptPlaying = 0;
    int keptFavorite = 0;       // (445) played, but marked with the heart
    // (374) Entries whose file was gone (moved or deleted outside the app)
    // and were removed from the list of downloads
    int cleared = 0;
    // (388, SD step 4) Played downloads on a memory card that is there: never
    // deleted here (GUI thread, and never by itself); counted and listed for
    // the manual "delete played" of the card (deleteCardFiles, a worker).
    // Only filled when the user asked ("all").
    int cardFiles = 0;
    qint64 cardBytes = 0;
    QList<qint64> cardIds;
};

// (398d, Thomas 26 Nov) What the automatic clean-up does with one download -
// filled by cleanup() when the caller asks (items), from the very same
// decisions, nothing is touched then: the page "Automatic clean-up" and the
// line on the episode page show it
struct CleanupItem
{
    enum Reason {
        Delete = 1,         // deleted by the clean-up, at dueAt (now or later)
        MarkedOnly,         // marked as played without playing: only "Delete played" takes it
        Unplayed,           // not played yet
        Kept,               // kept (named in the archive, Music/Videos)
        ArchivedPodcast,    // the podcast is archived
        NeverPodcast,       // the podcast is set to "never"
        CleanupOff,         // the clean-up is off (global)
        Queued,             // in the playlist
        Playing,            // in the player
        Card,               // on a memory card: never deleted by itself
        Favorite            // (445) marked with the heart: the clean-up leaves it alone
    };
    qint64 episodeId = 0;
    int reason = 0;
    qint64 dueAt = 0;       // Delete: when (seconds since 1970)
    qint64 bytes = 0;
};

// Downloads episode files.
//
// - Up to maxParallel() downloads at the same time (default 2).
// - Written to "<target>.part" while loading, renamed when complete.
//   An interrupted download continues where it stopped (HTTP Range), even
//   after a restart of the app.
// - Redirects are followed by hand (max. 10); the feed's login is only sent
//   to the host of the feed URL (premium feeds often protect the files too).
// - Expired links: on 401/403/404/410 the feed is updated once and the
//   download retried with the episode's new URL (signed links, e.g. Patreon).
// - 60 seconds without data abort a download (it can be resumed).
class RemovableMedia;
class QRunnable;
class QThreadPool;

// (388) A download on a memory card, as a worker gets it (a copy: the worker
// never touches the database)
struct CardEntry
{
    qint64 id = 0;
    qint64 podcastId = 0;
    QString path;
    QString cardId;
    QString uuid;       // remembered, empty = none yet
};

// (401e) An episode without a download that "Rescan" looks for on the card: the
// file names the download would give it, in the order they are tried
struct CardCandidate
{
    qint64 id = 0;
    QStringList names;
};

// (401e) What the rescan of a podcast looks for besides the entries without a
// file: files that were put into the podcast folder of the card by hand
struct CardLookFor
{
    QString cardId;             // the card the downloads go to
    QString folderName;         // the podcast's folder below the card folder
    QList<CardCandidate> candidates;
    bool isEmpty() const { return candidates.isEmpty() || cardId.isEmpty() || folderName.isEmpty(); }
};

class DownloadManager : public QObject
{
    Q_OBJECT
public:
    DownloadManager(Database *database, FeedUpdater *updater, QObject *parent = nullptr);
    ~DownloadManager();

    void setMaxParallel(int count);
    // Folder for normal downloads: <directory>/<podcast>/<episode file>
    void setDownloadDirectory(const QString &directory) { m_directory = directory; }
    QString downloadDirectory() const { return m_directory; }
    void setPassword(qint64 podcastId, const QString &password);

    // Queues an episode. Empty targetPath: the default file in the download
    // directory. Ignored if the episode is already queued or loading.
    // (448) keepArchiveName: the archive run loads the missing files of a copy
    // under the names it set (archive_file stays); every other download is a
    // plain one and clears an old name when it is finished
    void download(qint64 episodeId, const QString &targetPath = QString(), bool keepArchiveName = false);
    bool isBusy() const { return !m_queue.isEmpty() || !m_active.isEmpty(); }
    // (478) As isBusy(), without the downloads that only wait for Wi-Fi
    bool isWorking() const;
    void dropWaiting();     // cancels those (their half files stay): the database is replaced
    QString defaultTarget(qint64 episodeId) const;

    // Stops a running or queued download and deletes its .part file;
    // failed() follows with CancelledError (the archive counts it as a
    // failure). Returns false if the episode is not being downloaded.
    bool cancel(qint64 episodeId);
    static QString cancelledError() { return QStringLiteral("Cancelled"); }
    // (289) Storage protection: a download only starts when this much stays
    // free afterwards (room for the database and the system); a full storage
    // ends a running one with noSpaceError() and its .part is deleted
    static qint64 reserveBytes() { return 500LL * 1024 * 1024; }
    static QString noSpaceError() { return QStringLiteral("No space left"); }
    // Free space in the download folder (-1 = unknown)
    qint64 freeBytes() const;
    // True when `bytes` (0 = unknown size) fit and the reserve stays
    bool fitsInStorage(qint64 bytes) const;
    // (380, SD step 3) The same for the place a file goes to: a path on a
    // memory card asks that card (0 when it is not there as the known card),
    // every other path the download folder as before
    qint64 freeBytesAt(const QString &path) const;
    bool fitsAt(const QString &path, qint64 bytes) const;
    // (380) Reserve kept free: 500 MB on the phone (system, database),
    // 100 MB on a memory card
    qint64 reserveFor(const QString &path) const;
    // (380) Creates a folder for a file. On a memory card only when the card
    // is there as the known one and writable, and never the card's own
    // folder: the folders below it are made one at a time (mkdir, not
    // mkpath), so a card that went in between makes it fail instead of
    // creating /run/media/<user>/<volume> on the phone. error: one of the
    // card errors below or a text for the log
    bool makeFolder(const QString &folder, QString *error = nullptr) const;
    // (380) Errors of downloads to a memory card (AppCore shows its own texts)
    static QString cardMissingError() { return QStringLiteral("Memory card not available"); }
    static QString cardReadOnlyError() { return QStringLiteral("Memory card is read-only"); }
    static QString cardNoSpaceError() { return QStringLiteral("No space left on the memory card"); }
    static QString fatLimitError() { return QStringLiteral("File too big for FAT32 (4 GB)"); }
    // (380) Largest file on a FAT32 card: 4 GiB - 1 byte
    static qint64 fatFileLimit() { return 4294967295LL; }
    // (398) Podcasts whose downloads are being moved and the ".part" files of
    // that job: no reconcile, card scan or rescan touches them meanwhile
    void setMoveState(const QSet<qint64> &podcasts, const QSet<QString> &parts);
    bool isMoving(qint64 podcastId) const { return m_movingPodcasts.contains(podcastId); }
    // (398) A file moved to a card: its size, so no list asks the card
    void noteCardSize(qint64 episodeId, qint64 bytes) { m_cardSizes.insert(episodeId, bytes); }
    // "<name> (<id>).<suffix>" (a file of that name is not the episode's own)
    static QString withEpisodeNumber(const QString &target, qint64 episodeId);
    // (380) "TIMING" log lines for downloads to a card (setting debug.timing)
    void setTimingLog(bool on) { m_timingLog = on; }
    // Running downloads first, then the waiting ones (in their order)
    QList<qint64> pendingIds() const;
    bool isActive(qint64 episodeId) const { return m_active.contains(episodeId); }
    // (478) "Only on Wi-Fi" without Wi-Fi: running downloads stop (the part
    // stays) and wait with the queued ones until the hold ends. Those the user
    // allowed over mobile data go on
    void setHold(bool hold);
    bool isHeld() const { return m_hold; }
    bool waitsForHold(qint64 episodeId) const { return m_hold && !m_mobileAllowed.contains(episodeId); }
    // "Only on Wi-Fi" is set: a network error may be the Wi-Fi going away before setHold() says so
    void setWifiOnly(bool on) { m_wifiOnly = on; }
    void allowMobile(qint64 episodeId) { m_mobileAllowed.insert(episodeId); }
    // The copy to the archive folder asked on its own page
    void setArchiveAllowedOnMobile(bool allowed) { m_archiveOnMobile = allowed; }

    // Deletes the downloads of played episodes last played more than `days`
    // days ago (-1 = never) - never in archived podcasts, never files inside
    // `archiveRoot` and never the file of `keepEpisodeId` (the episode in
    // the player). `podcastDays` (117): a podcast's own choice instead of
    // `days` (-1 never, 0 right after listening, N days). `all`: the user
    // asked to delete all played downloads - every podcast as `days`,
    // except those set to "never".
    // (209) Removes ".part" files left by failed downloads that were never
    // tried again: older than `days`, not of a running download - in the
    // download folder and below `archiveRoot`; returns how many
    // (416) musicNames: also the folders named "podcast.<id>.musicFolder"
    // (the Music root apart from an own archive folder)
    int removeStaleParts(const QString &archiveRoot, int days = 7, bool musicNames = false);
    // (245) A second root whose kept files (archive name) stay, as in the
    // archive root: ~/Videos/Podcasts for video files
    void setVideoRoot(const QString &root) { m_videoRoot = root; }
    // (374) True when the file lies on storage that is not there: a removable
    // volume that is not mounted (SD card out: /run/media/<user>/<volume>,
    // /media/sdcard/<volume>, /media/<volume>, /mnt/<volume> - the folder is
    // gone or an empty mount point of the parent file system), or a home
    // folder that does not exist (/home/<user>). Such a download stays noted -
    // the file is back with the card. Anywhere else a missing file was moved
    // or deleted outside the app.
    // (377, step 2) With the memory card class (setRemovableMedia): a path on
    // a card is missing unless the card is there, judged from the last scan
    // (nothing is read from the card); every other path as before.
    bool storageMissing(const QString &path) const;
    // The old rules by path alone (no card class: the CLI)
    static bool storageMissingByPath(const QString &path);
    // (377) The card class; without it all paths are judged by their name
    void setRemovableMedia(RemovableMedia *cards);
    // (377) The path lies on a memory card or USB drive (below /run/media/<user>
    // or /media/sdcard): never touched in the GUI thread, never removed there
    bool isCardPath(const QString &path) const;
    // (377) Looks, in a worker, which downloads on a card that is there have no
    // file any more, and removes those entries - after asking the card again
    // (usableNow) before and after; never for a card that is read-only, out,
    // unknown or has another UUID. Rate-limited by the callers.
    // (388) `force`: a mount event or the user asked (at most every 5 s);
    // otherwise (playing, reconcile) at most once a minute: one directory
    // listing per podcast folder is cheap, but thousands of files on a slow
    // card are not worth a look at every play
    void verifyCardEntries(bool force = false);
    // (464) The same at once (no rate limit); true: a worker looks, cardsVerified() follows
    bool verifyCardsNow();
    bool isRescanning() const { return m_rescanning; }
    // (464) The database was replaced (restore, import): notices and sizes belong to ids of the
    // old one, and the result of a worker that still looks is dropped
    void databaseReplaced();
    // (388, SD step 4) Podcasts whose files on the card are not (all) there
    // and that were not cleared silently (see cardSilentLimit): list of maps
    // podcastId, title, missing, total, folderMissing. The entries stay until
    // the user chooses "Rescan" or "Remove entries".
    QVariantList cardNotices() const;
    int cardNoticeCount() const { return m_cardNotices.size(); }
    // (392) Entries of phone / Music folder downloads that were removed
    // because their files are gone, when it was more than a few (see
    // cardSilentLimit) - a notice with "Rescan folder" (podcastId, title,
    // removed). Kept in memory until dismissed or a rescan of the podcast.
    QVariantList vanishedNotices() const;
    void dismissVanished(qint64 podcastId);
    // (392) The card notices of these podcasts go (their entries were removed)
    void forgetCardNotices(const QSet<qint64> &podcastIds);
    // The most files of a podcast that are cleared without asking (and at
    // most half of its downloads on the card)
    static int cardSilentLimit() { return 5; }
    // Looks again for the missing files of the podcast (<= 0: all) in the
    // podcast folders of the card (worker): by file name only, case and
    // Unicode form ignored (a PC renamed it); unique matches are linked
    // again. (401e) With lookFor also the files of the candidates (episodes
    // without a download) in the podcast folder: linked when exactly one file
    // has the name and it is not empty. rescanFinished() follows.
    void rescanCardEntries(qint64 podcastId, const CardLookFor &lookFor = CardLookFor());
    // Removes the entries (not files) the notice lists; returns how many
    int removeMissingCardEntries(qint64 podcastId);
    // Size of a file on the card as the worker saw it last (-1 = not seen
    // yet): the Downloads page never asks the card
    qint64 cardFileSize(qint64 episodeId) const { return m_cardSizes.value(episodeId, -1); }
    // (390, review) The entry is in a card notice: its file was not found on the card
    bool cardEntryMissing(qint64 episodeId) const;
    // (415) Why "Delete played" on the card kept files or did nothing (the
    // reason of the first file that was kept); 0 = nothing was kept
    enum CardDeleteReason {
        CardDeleteOk = 0,
        CardDeleteNotReady,         // the card is not there (any more) or does not answer
        CardDeleteNotRecognized,    // no UUID remembered or readable: could be another card
        CardDeleteOtherCard,        // another card under the same folder name
        CardDeleteReadOnly,         // mounted read-only
        CardDeleteWriteError,       // the file could not be removed (I/O error, no permission)
        CardDeleteRunning,          // the last run is not finished
        CardDeleteNoFile            // none of the files lies on a card
    };
    static QString cardDeleteReasonName(int reason);    // English, for the log
    // Deletes these files on the card in a worker and removes the empty
    // podcast folders below <card>/Podcasts (never anything else); the
    // entries go after the worker is done. cardFilesDeleted() follows.
    void deleteCardFiles(const QList<qint64> &episodeIds);
    // (389) The files of a podcast that is unsubscribed: removed by a worker
    // (the GUI thread does not touch a card). Call before the episodes go.
    // prepareCardRemoval reads the entries (before the episodes go),
    // removeCardFilesInBackground starts the worker (after they went).
    QList<CardEntry> prepareCardRemoval(const QList<qint64> &episodeIds) const;
    void removeCardFilesInBackground(const QList<CardEntry> &entries);
    // (374) Removes the entries of downloads whose file is gone (not those on
    // a missing volume, not running downloads) - of one podcast, or of all
    // (podcastId <= 0). Returns how many; writes one log line per podcast and
    // sends entriesCleared() with the episodes. Without `force` a podcast is
    // looked at once in 5 seconds at most (callers in bindings).
    int reconcile(qint64 podcastId = 0, bool force = false);
    // (448) The one rule "this download is never deleted automatically"
    // (AppCore::isKept: kept by hand, archive copy, kept in place, marked on
    // the card). Without it: any name in archive_file protects (tests).
    void setProtectionCheck(const std::function<bool(const EpisodeRow &)> &check) { m_isProtected = check; }
    // (473) The podcast folders below the card folder (their names) -> ids of the podcasts. Without it
    // no ".part" is looked for on a card
    void setCardFolders(const std::function<QHash<QString, QList<qint64> >()> &folders) { m_podcastsOfCardFolders = folders; }
    CleanupResult cleanup(int days, const QString &archiveRoot, qint64 keepEpisodeId = 0,
                          const QHash<qint64, int> &podcastDays = QHash<qint64, int>(),
                          bool all = false, bool dryRun = false,
                          QList<CleanupItem> *items = nullptr, qint64 onlyEpisode = 0);

signals:
    // (374) Entries removed because their files are gone (reconcile, cleanup)
    void entriesCleared(const QList<qint64> &episodeIds);
    // (388) The list of podcasts with missing card files changed
    void cardNoticesChanged();
    void cardsVerified();           // (464) a look at the card entries is done and taken over
    void vanishedChanged();         // (392) the list of vanishedNotices() changed
    void cardSizesChanged();        // (389) the scan saw other sizes than the lists show
    // (389) A notice is new or has more missing files than before: how many
    // podcasts, and the first one (the text names it when it is the only one)
    void cardNoticeAppeared(int podcasts, const QString &title, int missing, bool folderGone);
    // (388) "Rescan" is done: files linked again, files still missing;
    // (401e) and the files of episodes without a download that were linked
    void rescanFinished(qint64 podcastId, int found, int stillMissing, int linked);
    // (388) "Delete played" on the card is done; (415) reason: CardDeleteReason
    // of the first file that was kept (CardDeleteOk when none was)
    void cardFilesDeleted(int deleted, int failed, qint64 bytes, int reason);
    void progress(qint64 episodeId, qint64 received, qint64 total);
    // An interrupted download continues at `offset` bytes (server sent 206)
    void resumed(qint64 episodeId, qint64 offset);
    void downloaded(qint64 episodeId, const QString &path);
    void failed(qint64 episodeId, const QString &error);
    void finished();

private slots:
    void pump();
    // The worker of verifyCardEntries is done: the entries to remove
    void onCardsVerified(int generation, const QList<qint64> &missingIds, const QStringList &missingPaths,
                         const QList<qint64> &foundIds, const QList<qint64> &foundSizes,
                         const QList<qint64> &gonePodcasts, const QList<qint64> &scannedPodcasts);
    void onCardsRescanned(int generation, const QList<qint64> &ids, const QStringList &newPaths,
                          const QList<qint64> &linkIds, const QStringList &linkPaths);
    void onCardFilesDeleted(int generation, const QList<qint64> &ids, const QStringList &paths,
                            int failed, qint64 bytes, int reason);
    // (389) A worker closed the file of a card download and put it in place
    void onCardPartEnded(qint64 episodeId);                             // (473)
    // (489) From the thread that writes to the card
    void onPartOpened(qint64 token, qint64 episodeId, bool ok, qint64 size, int error, int problems);
    void onPartWritten(qint64 token, qint64 episodeId);
    void onPartWriteFailed(qint64 token, qint64 episodeId, int problems);
    void onPartFinished(qint64 token, qint64 episodeId, bool ok, int fd, int problems);
    void onCardPartsFound(int generation, const QStringList &paths);
    void onCardPartsRemoved();
    void onCardFinished(qint64 episodeId, int result, const QString &target, qint64 closeMs, qint64 renameMs);

private:
    QString m_videoRoot;
    QHash<qint64, qint64> m_lastReconcile;    // (374) podcast id (0 = all) -> msecs
    RemovableMedia *m_cards = nullptr;        // (377)
    bool m_timingLog = false;                 // (380)
    struct VerifyShared;
    friend class CardVerifyJob;
    friend class CardRescanJob;
    friend class CardDeleteJob;
    friend class CardFinishJob;
    friend class CardRemoveJob;
    friend class CardPartsJob;
    QSharedPointer<VerifyShared> m_verifyShared;
    QThreadPool *m_verifyPool = nullptr;
    QTimer *m_cardScanTimer = nullptr;        // (389) a look 3 s after every change of the card list
    QThreadPool *m_finishPool = nullptr;      // (389) closing finished card downloads
    qint64 m_lastVerify = 0;
    bool m_verifying = false;
    bool m_verifyAgain = false;
    // (388, SD step 4) Cards: a result of a worker that started before the
    // card list changed (pulled, other card, mounted again) is thrown away
    int m_cardGeneration = 0;
    bool m_partsDue = false;        // a card came: look for old ".part" leftovers once
    bool m_partsRunning = false;    // (473) looking for them or removing them
    bool m_partsRemoving = false;
    std::function<QHash<QString, QList<qint64> >()> m_podcastsOfCardFolders;
    void lookForCardParts();
    static QStringList oldCardParts(const QString &mount, const QStringList &podcastFolders);
    QStringList ownCardParts(const QStringList &paths) const;
    void startOnVerifyPool(QRunnable *job);
    // (473) Downloads to a card whose ".part" is being closed or removed: episode id -> target
    QHash<qint64, QString> m_ending;
    CardWriter *m_writer = nullptr;       // (489)
    QList<CardEntry> m_removeAfterEnd;
    bool m_rescanning = false;
    qint64 m_rescanPodcast = 0;     // the podcast of the running rescan (<= 0: all)
    bool m_cardDeleting = false;
    struct CardNotice
    {
        QList<qint64> ids;
        QStringList paths;
        int total = 0;
        bool folderGone = false;
    };
    QHash<qint64, CardNotice> m_cardNotices;     // podcast id -> what is missing
    QHash<qint64, int> m_vanished;               // (392) podcast id -> entries removed (files gone)
    QHash<qint64, qint64> m_cardSizes;           // episode id -> bytes, from the worker
    std::function<bool(const EpisodeRow &)> m_isProtected;   // (448)
    struct Job
    {
        qint64 episodeId = 0;
        qint64 podcastId = 0;
        QUrl url;
        QString target;
        bool keepArchiveName = false;   // (448)
        QString authUser;
        QString authHost;
        bool authSecure = false;  // (333) the address with the login was https
        int redirects = 0;
        bool refreshed = false;     // feed already updated for this job
        bool restarted = false;     // already restarted without Range (416)
        bool waitingForFeed = false;
        bool cancelled = false;
        bool retried = false;       // (478) tried once more after a network error
        bool held = false;          // (478) stopped for the hold, back into the queue
        bool noSpace = false;       // (289) writing failed because the storage is full
        // (380) A download to a memory card
        bool onCard = false;
        QString cardId;
        QString cardRoot;           // mount folder of the card
        qint64 fatLimit = 0;        // > 0: FAT32 card, no file above this size
        bool tooBig = false;        // stopped at the FAT32 limit
        bool cardLost = false;      // writing failed, the card is gone
        bool cardReadOnly = false;  // writing failed, the card turned read-only
        qint64 fileBytes = 0;       // (review 380) bytes in the .part (no size() call per chunk)
        qint64 startedAt = 0;       // (380, timing) msecs since epoch
        qint64 slowestWriteMs = 0;
        bool slowLogged = false;    // (473)
        // (389) A finished card download: close() of the file can take
        // seconds on a card (vfat "flush"), so a worker does it
        bool finishing = false;
        bool cancelRequested = false;   // cancel() came while finishing: the finished file goes
        qint64 flushMs = 0;                 // waiting until all was written
        qint64 startedFlushAt = 0;
        qint64 closeMs = 0;
        qint64 renameMs = 0;
        qint64 lastProgressMs = 0;  // (389) progress signals at most 4 per second
        int writes = 0;
        qint64 resumeFrom = 0;
        qint64 total = 0;
        int status = 0;
        QFile *file = nullptr;              // on the phone
        CardWriter::FilePtr card;           // (489) on a memory card: written by m_writer
        bool opening = false;               // (489) waiting for the writer to open it
        bool paused = false;                // (489) the card is slow: nothing is taken from the network
        bool writeError = false;            // (489) writing to the card failed
        QPointer<QTimer> stall;
        QNetworkReply *reply = nullptr;
    };
    typedef QSharedPointer<Job> JobPtr;

    struct Queued
    {
        qint64 episodeId;
        QString target;
        bool keepArchiveName = false;   // (448)
        bool started = false;           // (478) was running: there is a ".part"
        bool retried = false;           // (478) see Job::retried
        qint64 notBefore = 0;           // (478) msecs since epoch
    };

    // (388) Entries (episode ids; with `expectedPaths` only those still at that
    // path) that lie on a card that is there, for a worker
    QList<CardEntry> cardEntriesOf(const QList<qint64> &episodeIds, const QStringList *expectedPaths) const;
    void start(const Queued &queued);
    void putBack(const JobPtr &job, qint64 notBefore = 0);                                            // (478)
    void send(const JobPtr &job);
    // (489) "all": the reply is done, everything is taken
    void onReadyRead(const JobPtr &job, bool all = false);
    // (489) The job of this file, when it is still the current one
    JobPtr cardJob(qint64 token, qint64 episodeId) const;
    void onFinished(const JobPtr &job);
    void onFeedUpdated(qint64 podcastId);
    void succeed(const JobPtr &job);
    void fail(const JobPtr &job, const QString &error);
    void closeFile(const JobPtr &job);
    void endPart(qint64 episodeId, const QString &target, const QString &path);
    void endCardPart(const JobPtr &job, const QString &path, bool remove);      // (473)
    void done(const JobPtr &job);
    // (380) The checks of start() for a target on a memory card
    bool prepareCardTarget(const JobPtr &job, qint64 fileSize, QString *error);
    void logCardTiming(const JobPtr &job, const char *result) const;
    void logCardStats(const JobPtr &job) const;     // (489) from the writer into the job
    // (review 380) The path is on a memory card by its name alone (also
    // without the card class: the CLI)
    static bool onCardByName(const QString &path);
    // (review 380) Another running download writes to this file
    bool targetInUse(const JobPtr &job) const;

    QSet<qint64> m_movingPodcasts;     // (398)
    QSet<QString> m_moveParts;         // (398)

    Database *m_database;
    FeedUpdater *m_updater;
    QNetworkAccessManager *m_network;
    QString m_directory;
    QList<Queued> m_queue;
    QHash<qint64, JobPtr> m_active;     // by episode id
    QHash<qint64, QString> m_passwords;
    int m_maxParallel = 2;
    bool m_wifiOnly = false;
    bool m_hold = false;                // (478)
    bool m_archiveOnMobile = false;
    QSet<qint64> m_mobileAllowed;
    bool m_running = false;
};

#endif // DOWNLOADMANAGER_H
