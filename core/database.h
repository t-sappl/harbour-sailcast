// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DATABASE_H
#define DATABASE_H

#include "localbook.h"
#include <functional>

#include <QHash>
#include <QVariantList>
#include <QList>
#include <QPair>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

#include "episodeaction.h"
#include "feedtypes.h"
#include "listrules.h"

#include <QSet>

// One subscription as shown in lists. The counts are computed by the
// query (see podcasts()), not stored.
struct PodcastRow
{
    qint64 id = 0;
    QString url;
    QString title;          // custom title if set, else the feed title
    QString feedTitle;      // title from the feed (112)
    QString customTitle;    // own name set by the user, empty = none (112)
    QString language;       // from the feed, primary subtag ("de"), empty = unknown (123)
    QStringList categories; // itunes:category, "Science" / "Science/Astronomy" (123)
    bool provisional = false; // (147) listened to without subscribing
    qint64 newestPublished = 0; // (158) newest episode, 0 = none
    qint64 added = 0;           // (246) subscribed at (seconds), for sorting
    QString link;
    QString description;
    QString author;
    QString coverUrl;
    QString authUser;       // user name for feeds with login, empty = none
    qint64 lastUpdate = 0;  // seconds since the epoch, 0 = never
    QString lastError;      // empty if the last update worked
    int episodeCount = 0;
    int unplayedCount = 0;      // not finished (started ones included)
    int startedCount = 0;       // (362) of those: started (position > 0)
    int newCount = 0;
    bool archived = false;      // no more feed updates, downloads are kept
    bool manualUpdate = false;  // left out of "update all" (column "paused", 44)
    qint64 folderId = 0;        // 0 = no folder (45)
    bool freshEpisodes = false; // new episodes since the podcast page was last opened (50)
    QString funding;            // podcast:funding as JSON [{url, title}] (83), may be empty
    QString archiveFolder;      // folder name inside the archive root, empty = never archived
    int downloadedCount = 0;
    qint64 totalSeconds = 0;    // (478) length of all episodes known, for books
    // Listening time in seconds: full length of played episodes plus the
    // position of started ones ("mark as played" counts as listened)
    qint64 listenedSeconds = 0;
};

// Episodes of a podcast really played (128, for "Für dich"): played or
// started, with a time of playing, but not part of a mass action - 5 or
// more episodes of the podcast with their time in the same minute ("mark
// all as played", or a listening history taken over from another app)
struct PlayStats
{
    int plays = 0;
    qint64 lastPlayed = 0;  // Unix time of the latest of them
};

// (461) Just what the import of a saved-text file needs to find an episode
struct EpisodeKey
{
    qint64 id = 0;
    qint64 podcastId = 0;
    QString guid;
    QString url;
    QString title;
    qint64 published = 0;
};

// A folder of podcasts (45); id 0 stands for "Other podcasts" (no folder)
struct FolderRow
{
    qint64 id = 0;
    QString name;
    int sortOrder = 0;
    bool manualUpdate = false;  // its podcasts are left out of "update all"
    int podcastCount = 0;
    int unplayedCount = 0;
};

// A bookmark in an episode (47), with what lists need to show it
struct BookmarkRow
{
    qint64 id = 0;
    qint64 episodeId = 0;
    int position = 0;       // seconds
    QString note;
    qint64 created = 0;     // Unix time
    QString episodeTitle;
    QString podcastTitle;
    QString imageUrl;       // episode image, else the cover
    QString title;          // own name (50), empty = "Bookmark"
    qint64 podcastId = 0;   // (456) for the filter of the bookmarks page
};

// One episode as shown in lists
// (306) An unplayed episode of the page New episodes, just enough to choose
// the rows of the grouped view (at most a few per podcast)
struct EpisodeRef
{
    qint64 id = 0;
    qint64 podcastId = 0;
    QString podcastTitle;
};

struct EpisodeRow
{
    qint64 id = 0;
    qint64 podcastId = 0;
    QString podcastTitle;
    QString guid;
    QString url;
    QString title;
    qint64 published = 0;
    int duration = 0;        // seconds, 0 = unknown
    int position = 0;        // seconds
    bool played = false;
    bool isNew = false;
    QString imageUrl;        // the episode's own image, may be empty
    QString displayImageUrl; // episode image, else the podcast cover
    int chapterCount = 0;
    bool chaptersFromNotes = false; // (1.7) the chapters were parsed from the show notes
    qint64 lastPlayed = 0;
    QString mimeType;
    QString link;
    QString chaptersUrl;     // podcast:chapters (JSON), may be empty
    qint64 fileSize = 0;     // as declared in the feed
    qint64 positionUpdated = 0;
    bool downloaded = false;
    QString downloadPath;    // absolute path of the downloaded file
    QString archiveFile;     // file name inside the podcast's archive folder
    qint64 downloadedAt = 0; // (274) when the download was completed, 0 = unknown
    int bookmarkCount = 0;   // (50) star on the image in lists
    QString transcripts;     // (469) what the feed offers (Transcript::offersFromJson), empty = nothing
    bool favorite = false;   // (445) marked with the heart (table favorites)
    QString favoriteFolder;  // (457) key of its folder on the Saved page ("p:<id>", "f:<id>", empty = none); favorites only
    int season = 0;          // (83) from the feed, 0 = none
    int episodeNumber = 0;   // (83) from the feed, 0 = none
    bool provisional = false; // (156) its podcast is not subscribed (147)
    QString type;            // (193) itunes:episodeType "trailer" or "bonus", empty = normal
    QString podcastCoverUrl; // (306) the podcast's cover (group header)

    // Seconds still to listen to; -1 if the duration is unknown
    int remaining() const
    {
        if (played) {
            return 0;
        }
        if (duration <= 0) {
            return -1;
        }
        return position < duration ? duration - position : 0;
    }
    bool inProgress() const { return !played && position > 0; }
};

// (474) A transcript a feed offers, with what decides whether it is loaded
struct TranscriptWant
{
    qint64 episodeId = 0;
    qint64 podcastId = 0;
    qint64 published = 0;
    qint64 added = 0;       // when it came to the phone; seconds since the epoch
    QString guid;
    QString offers;         // Transcript::offersFromJson
    QString feedUrl;
    QString language;       // of the podcast
    bool ended = false;     // the podcast is not updated any more
    qint64 subscribed = 0;  // seconds since the epoch
    int mark = 0;           // Database::TranscriptMark
    int tries = 0;
    qint64 markedAt = 0;
};

// Result of applying actions received from the sync server
struct ApplyResult
{
    int applied = 0;    // changed an episode
    int older = 0;      // the episode's own state was newer - ignored
    int pending = 0;    // no matching episode (yet) - kept for later
};

struct SyncCounts
{
    int outboxSubscriptions = 0;
    int outboxActions = 0;
    int pendingActions = 0;
};

// (294) Totals of the listening log for the statistics of the HTML export
struct ListeningSummary
{
    qint64 seconds = 0;         // wall clock
    qint64 mediaSeconds = 0;    // episode time (more at higher speed)
    int episodes = 0;           // episodes with at least 60 s
    int days = 0;               // days with listening
    int longestStreak = 0;      // consecutive days
    int firstDay = 0;           // yyyyMMdd, 0 = no log
    QList<QPair<QString, qint64>> top;  // podcast title, seconds (most first, up to 5)
    qint64 weekdays[7] = {0, 0, 0, 0, 0, 0, 0};    // Monday first
};

// (296) One row of the listening log (day yyyyMMdd, one row per day and episode)
struct ListeningEntry
{
    int day = 0;
    qint64 episodeId = 0;
    qint64 podcastId = 0;
    QString podcastTitle;
    int seconds = 0;
    int mediaSeconds = 0;
};

// (297) Listening statistics page: numbers of one period (fromDay yyyyMMdd, 0 = all)
struct ListeningTotals
{
    qint64 seconds = 0;         // wall clock
    qint64 mediaSeconds = 0;    // episode time
    qint64 savedSeconds = 0;    // sum of max(0, media - real) per row
    int episodes = 0;           // episodes with at least 60 s in the period
};

struct ListeningRank
{
    qint64 podcastId = 0;
    QString title;              // from the log (kept for podcasts that are gone)
    qint64 seconds = 0;
};

struct DatabaseStats
{
    int podcasts = 0;
    int episodes = 0;
    int played = 0;
    int unplayed = 0;
    int inProgress = 0;
};

// The app's SQLite database (QtSql). Owns one named connection; all access
// happens in the thread that opened it (the main thread).
//
// Schema changes go through migrate(): PRAGMA user_version holds the
// schema version, every step upgrades by one version.
class Database
{
public:
    Database();
    ~Database();

    // (472) keepCopies: for the database in use. A migration then lays a copy beside it first
    // ("<file>.before-v<old schema>"), and only the newest of these copies stays
    bool open(const QString &path, bool keepCopies = true);
    void close();
    // (472) While a backup is being restored: reading works, every change is refused
    void setReadOnly(bool readOnly);
    static int schemaVersion();
    // (487) The schema the file had when it was opened, before the migration; 0 = a new database
    int openedSchema() const { return m_openedSchema; }
    bool isOpen() const;
    QString lastError() const { return m_lastError; }
    QSqlDatabase handle() const;

    // --- Subscriptions ---
    // Finds a podcast by feed URL; http and https count as the same feed.
    // Returns -1 if there is none.
    qint64 findPodcast(const QString &url) const;
    // (434) The key two spellings of one feed address share: no scheme (http and
    // https), no "feed:", lower case, no trailing slash, and the percent
    // codes of harmless characters (%3D = "=", %3A, %40, %2C and letters) decoded -
    // "…/feed%3Dpodcast.xml" and "…/feed=podcast.xml" are one feed. Empty for an empty URL.
    static QString feedKey(const QString &url);
    // Adds a podcast (returns the existing id if already subscribed), -1 on
    // error. With queueForSync and a configured sync account, the change is
    // also put into the sync outbox (not when the sync itself adds it).
    // Since 147 a provisional podcast ("Anhören ohne Abo") is turned into a
    // subscription here (and queued for sync); with provisional a new
    // podcast is added hidden (never queued) - an existing one stays as it is.
    qint64 addPodcast(const QString &url, const QString &title = QString(),
                      bool queueForSync = true, bool provisional = false);
    // (147) The id if the URL is subscribed (not provisional), else -1
    qint64 findSubscribed(const QString &url) const;
    // (147) Provisional podcasts not touched for the given days (added and
    // last played before), except those with an episode in the playlist or
    // the given one (the player's)
    QList<qint64> staleProvisional(int days, qint64 keepEpisodeId) const;
    bool removePodcast(qint64 id, bool queueForSync = true);
    // (391) Unsubscribe in slices: delete up to `limit` episodes of the podcast
    // (bookmarks, chapters, queue entries go with each episode); returns the
    // number deleted, -1 on error. The podcast row goes last (removePodcast).
    int removeEpisodeSlice(qint64 podcastId, int limit);
    // (391) The sync removal first (an outbox entry only), before any slice;
    // nothing for a podcast that was never subscribed
    void queuePodcastRemoval(qint64 podcastId);
    // (391, review) A removal that failed: the queued "remove" is replaced by "add" (latest change wins)
    void queuePodcastRemovalUndo(qint64 podcastId);
    // (391, review) The playlist entries of a podcast (before its episodes go in slices)
    void queueRemovePodcast(qint64 podcastId);
    QStringList podcastUrls() const;
    QList<PodcastRow> podcasts(bool withProvisional = false) const;   // (461) true: also the ones only listened to
    PodcastRow podcast(qint64 id) const;    // id 0 if not found
    QList<qint64> podcastIdsForUpdate() const;
    bool changeUrl(qint64 id, const QString &newUrl);
    // (468) Called after a podcast got a new address (feed, sync): what is kept by address follows
    typedef std::function<void(qint64 id, const QString &oldUrl, const QString &newUrl)> UrlChanged;
    void setUrlChanged(const UrlChanged &handler) { m_urlChanged = handler; }
    // (470) Called after an update gave imported episodes the guid of the feed
    typedef std::function<void(qint64 podcastId, const QString &oldGuid, const QString &newGuid)> GuidChanged;
    void setGuidChanged(const GuidChanged &handler) { m_guidChanged = handler; }
    // (468) The guids of all episodes of a podcast
    QStringList episodeGuids(qint64 podcastId) const;
    // (468) 1 = there is such an episode, 0 = none, -1 = the query failed
    int hasEpisode(const QString &feedUrl, const QString &guid) const;
    // User name for a feed with login (HTTP Basic Auth). The password is
    // never stored in this database - see FeedUpdater::setPassword().
    bool setAuthUser(qint64 id, const QString &user);

    // --- Episodes ---
    enum EpisodeFilter { AllEpisodes, Unplayed, InProgress, Downloaded, NewEpisodes, Queue,
                         // (275) Downloads page: the downloads of podcasts that
                         // are not archived / the archived ones (podcast
                         // ended-and-archived, or the file kept in Music)
                         DownloadedActive, DownloadedArchived,
                         // (302) The page "New episodes": unplayed episodes /
                         // those with the "new" flag, without the podcasts hidden
                         // there (setting "home.hiddenPodcasts")
                         HomeUnplayed, HomeNew,
                         // (445) The marked episodes (heart), the latest mark first
                         Favorites };
    // podcastId < 0: all podcasts. limit < 0: no limit. Newest first
    // (InProgress: most recently played first).
    // oldestFirst (53): oldest first for serials; search (53): words in the title
    // sortMode (274, only for Downloaded): 0 last downloaded first, 1 newest
    // published, 2 oldest published, 3 by podcast (then oldest first); the
    // search then also finds the podcast's title
    QList<EpisodeRow> episodes(qint64 podcastId, int limit = -1, EpisodeFilter filter = AllEpisodes,
                               bool oldestFirst = false, const QString &search = QString(),
                               int sortMode = 0, qint64 listId = 0) const;     // listId: for Queue (475)
    EpisodeRow episode(qint64 id) const;    // id 0 if not found
    // (461) The keys of the episodes of one podcast (0 = all podcasts), without descriptions
    QList<EpisodeKey> episodeKeys(qint64 podcastId = 0) const;
    // (236) Episodes whose description (plain text) contains the term but
    // whose title does not - newest first; second: the description
    QList<QPair<EpisodeRow, QString>> searchDescriptions(const QString &search, int limit) const;
    // (158) Number of different seasons (> 0) of a podcast's episodes
    int seasonCount(qint64 podcastId) const;
    int episodeCount(qint64 podcastId) const;
    // (481) The subscriptions without their episode counts, unsorted: only id, url, title,
    // coverUrl, authUser, folderId (to count what a shared page would hold)
    QList<PodcastRow> podcastsUncounted() const;
    // (481) The episodes whose chapters would still be loaded from podcast:chapters, newest
    // first; amongNewest: how many of them are among the newest `newest`. Loads no episodes
    QList<qint64> chaptersWanted(qint64 podcastId, int newest, int *amongNewest) const;
    QList<ParsedChapter> chapters(qint64 episodeId) const;
    // (467) The transcripts the feed offers for the episode, in the order of the feed
    QList<TranscriptOffer> transcriptOffers(qint64 episodeId) const;
    // (474) All that are offered, newest episode first: of one podcast (0 = of all subscribed ones),
    // only among its newest episodes (0 = all); of all podcasts: only episodes that came to the
    // phone at that time or later
    QList<TranscriptWant> offeredTranscripts(qint64 podcastId, int newest = 0, qint64 addedSince = 0) const;
    QList<TranscriptWant> failedTranscripts() const;    // of downloaded episodes: tried before, not there
    bool hasTranscriptOffers(qint64 podcastId) const;
    enum TranscriptMark {
        NoTranscriptMark,
        TranscriptRemoved,      // by hand: only comes back by hand
        TranscriptNotThere,     // the server does not have it, or it is none
        TranscriptNotNow,       // the server did not answer
        TranscriptCleared       // by the clean-up, or all at once: not again by itself
    };
    void setTranscriptMark(qint64 episodeId, TranscriptMark mark);
    TranscriptMark transcriptMark(qint64 episodeId) const;
    qint64 newestEpisodeId() const;     // the highest id
    // Ids for pairs of feed address and guid, 0 = there is none
    QList<qint64> episodeIds(const QList<QPair<QString, QString> > &feedsAndGuids, QHash<qint64, qint64> *published = nullptr) const;
    // (244) podcast:alternateEnclosure versions of an episode, in feed order
    QList<ParsedAlternate> alternates(qint64 episodeId) const;
    // (244) Some episode of the podcast has a video version (video/* or HLS)
    bool hasVideoAlternates(qint64 podcastId) const;
    // (245) "Video podcast": a video version, or most newest files are video
    bool isVideoPodcast(qint64 podcastId) const;
    // (247) All video podcasts at once (Podcasts page): a video version, or
    // most of the episodes are video files
    QSet<qint64> videoPodcasts() const;
    // (244) Listening log: seconds really listened (wall clock) added to
    // today's entry of the episode; (245) mediaSeconds: the episode time
    // (position progress) listened in the same stretch
    bool addListening(qint64 episodeId, int seconds, int mediaSeconds);
    // Total wall-clock seconds in the log, the episode time in mediaSeconds (CLI check)
    ListeningSummary listeningSummary() const;
    // (297) Statistics page
    ListeningTotals listeningTotals(int fromDay) const;
    QList<QPair<int, qint64>> listeningPerDay(int fromDay) const;     // day, seconds, oldest first
    QList<ListeningRank> listeningRanking(int fromDay, int limit = 50) const;
    QList<ListeningEntry> listeningEntries() const;     // (479) the whole log, without the hidden podcasts
    qint64 listeningTopEpisode(int fromDay, qint64 *seconds) const;   // episode id, 0 = none
    int listenedWithoutTime() const;    // played episodes without any row in the log
    bool deleteListeningOfPodcast(qint64 podcastId);
    // (296) Seconds listened per podcast (podcast id -> seconds), from the log
    QHash<qint64, qint64> listeningByPodcast() const;
    // (296) Replaces the whole listening log (empty list = clear it), in one transaction
    bool replaceListeningLog(const QList<ListeningEntry> &entries);
    // (296) Writes the WAL into the main file so that the file can be copied
    bool checkpointForCopy();
    qint64 listenedSeconds(qint64 podcastId = -1, qint64 *mediaSeconds = nullptr) const;
    // (245) Episodes with a video or HLS version (camera symbol in lists)
    QSet<qint64> videoAlternateEpisodes() const;
    DatabaseStats stats() const;

    // --- Local playback state (each change is queued for the sync) ---
    // Position reached while playing, in seconds. An episode counts as
    // played when the position is within the last 10 seconds or 99 %.
    bool recordPlayback(qint64 episodeId, int started, int position, int total);
    // (1.7) Drops chapters from the show notes that lie behind the real length
    // Only with a length the player confirmed; true if chapters were removed
    bool trimNotesChapters(qint64 episodeId, int totalSeconds);
    // (1.7) Are chapters from the show notes shown for this podcast? Setting
    // podcast.<id>.notesChapters ("on" / "off", else as the global one),
    // global playback.notesChapters ("1" = on, the default). Switched off =
    // stored but hidden: chapters(), the chapter count and chaptersFromNotes
    // of the episode rows say "none".
    bool notesChaptersShown(qint64 podcastId) const;
    void applyNotesVisibility(EpisodeRow &row) const;
    bool markPlayed(qint64 episodeId);
    bool markUnplayed(qint64 episodeId);
    // (253) Out of "New episodes" without counting as played (is_new only)
    bool clearNew(qint64 episodeId);
    bool clearAllNew(qint64 upToEpisodeId = -1);
    qint64 maxNewEpisodeId() const;
    // (304) Episodes in the view "New" of New episodes (the chip counter)
    int homeNewCount() const;
    int homeCount(bool onlyNew, bool filtered) const;   // (335)
    int homeHiddenCount(bool onlyNew) const;             // (340)
    int hiddenFromNewCount() const;                      // (340) still subscribed
    QHash<qint64, int> homeCountsByPodcast(bool onlyNew) const;
    // (459) The episodes counted there for one podcast, newest first: {episodeId, title, published (ms)}
    QVariantList homeEpisodesOfPodcast(qint64 podcastId, bool onlyNew, int limit) const;   // (340)
    bool clearShownNew(qint64 upToEpisodeId, const QString &filter);   // (335, 336)
    QString homeDownloadFilter() const;                  // (335) "", downloaded, notDownloaded
    QString homeDownloadCondition() const;
    // (306) Unplayed episodes of the view "All unplayed" (subscribed, not
    // hidden), newest first - the grouped view picks a few per podcast
    QList<EpisodeRef> homeUnplayedRefs(bool onlyNew = false) const;
    // (306) Podcast order everywhere: leading quotes and other marks do not
    // count ("\"Literatur wird Oper\"" under L), umlauts and numbers right
    static int comparePodcastTitles(const QString &a, const QString &b);
    // (348) Search without spaces, hyphens, dots and apostrophes:
    // "Sud Stream" finds "Sudstream" and back (forum 17 Nov)
    static QString compactForSearch(const QString &text);
    static bool containsLoosely(const QString &text, const QString &needle);
    // (353) Even looser (Thomas 18 Nov): lower case, umlauts as ae/oe/ue/ss,
    // without spaces, hyphens, dots and apostrophes
    static QString foldForSearch(const QString &text);
    // (353) The term loosely in one field, or every word of it in one of
    // the fields ("ct4004 iphone": podcast name + episode title)
    static bool matchesSearch(const QStringList &fields, const QString &needle);
    // (review 353) Prepared once per search, not per row
    struct SearchTerm {
        QString raw;            // trimmed
        QString folded;         // foldForSearch(raw)
        QStringList words;      // folded words of 2+ characters
    };
    static SearchTerm prepareSearch(const QString &needle);
    // titleField >= 0: the whole term counts only in that field, and in the
    // word mode at least one word must be in it (an episode is not found by
    // its podcast's name alone - the podcast has its own section)
    static bool matchesSearch(const QStringList &fields, const SearchTerm &term, int titleField = -1);
    // (353) Episodes of subscribed podcasts by matchesSearch over title and
    // podcast name, newest first
    QList<EpisodeRow> searchEpisodes(const QString &needle, int limit) const;
    // (355, review) Podcasts of "Update" whose last update failed: a small
    // query (podcasts() sums over all episodes). Each entry: id, name, error
    struct FailedPodcast { qint64 id; QString name; QString error; };
    QList<FailedPodcast> failedPodcasts() const;
    // (302) Sets the flag again (undo of "to the playlist"), and clears it for
    // a whole podcast (shown again after it was hidden on the page)
    bool setNew(qint64 episodeId);
    bool clearNewOfPodcast(qint64 podcastId);
    // (302) Podcast ids hidden on the page "New episodes"
    QList<qint64> hiddenFromNew() const;
    // (398e) "Show hidden episodes" on New episodes: kept in memory only (off
    // at every start). The pages of New episodes (list, counts, "Clear New")
    // read homeHiddenIds() - empty while it is on; the line "n podcasts
    // hidden" and the choice page keep reading hiddenFromNew().
    bool showHiddenOnHome() const { return m_showHiddenOnHome; }
    void setShowHiddenOnHome(bool on) { m_showHiddenOnHome = on; }
    // (478) Plus the folders of the user, always: a book is never "new"
    QList<qint64> homeHiddenIds() const;
    // (334) Podcasts hidden from the statistics (setting stats.hiddenPodcasts)
    QList<qint64> statsHidden() const;
    bool setStatsHidden(const QList<qint64> &ids);
    QString statsShownFilter() const;
    QString listeningTitle(qint64 podcastId) const;
    bool setHiddenFromNew(const QList<qint64> &ids);

    // --- Downloads and archive (stage 3) ---
    bool setArchived(qint64 podcastId, bool archived);
    // Left out of the automatic update ("update all"); updating the podcast
    // itself still works (column "paused", since schema v1, UI since 44)
    bool setManualUpdate(qint64 podcastId, bool manual);
    // Own name of a podcast (column "custom_title", since schema v1, UI
    // since 112); empty = the feed's title again
    bool setCustomTitle(qint64 podcastId, const QString &title);

    // Received sync actions that never found their episode (e.g. episodes
    // no longer in the feed) are dropped after maxAgeDays (49); returns the
    // number removed
    int prunePendingActions(int maxAgeDays = 90);

    // --- Bookmarks (47), local only ---
    // Of one episode (by position), or with episodeId 0 all (newest first)
    // (412) fullNotes false (lists): a note is cut after 300 characters and
    // ends in "…"; the whole text only where it is needed (editing, archive,
    // export, search): fullNotes true or bookmarkNote()
    QList<BookmarkRow> bookmarks(qint64 episodeId = 0, bool fullNotes = false) const;
    QString bookmarkNote(qint64 bookmarkId) const;
    int bookmarkCount() const;
    int bookmarkCountOf(qint64 podcastId) const;    // (466)
    // (218) Downloaded episodes (download_state 2), all podcasts
    int downloadedCount() const;
    // created: Unix time (0 = now; an archive import keeps the original)
    qint64 addBookmark(qint64 episodeId, int position, qint64 created = 0);  // id, 0 on error
    bool setBookmarkNote(qint64 bookmarkId, const QString &note);
    bool setBookmarkTitle(qint64 bookmarkId, const QString &title);
    qint64 removeBookmark(qint64 bookmarkId);           // episode id of it, 0 if none

    // --- Favorites (445), local only: whole episodes marked with a heart ---
    bool isFavorite(qint64 episodeId) const;
    bool setFavorite(qint64 episodeId, bool on, qint64 added = 0);   // true when something changed; added = time of the mark (461, import), 0 = now
    // (461) One transaction around several calls below (the import of a saved text); the calls
    // inside must not start one themselves (none of the bookmark, favorite and folder calls does)
    bool beginBatch();
    bool commitBatch();
    void rollbackBatch();
    int favoriteCount() const;
    // Episode ids of all favorites, the latest mark first
    QList<qint64> favoriteIds() const;
    // (461) Episode id -> Unix time of the heart (the export keeps the order of the Saved page)
    QHash<qint64, qint64> favoriteTimes() const;

    // --- Folders of the saved episodes (457, 458) ---
    // An episode that is a favorite or has bookmarks sits in one folder of the Saved page. Two
    // kinds: the folders of the Podcasts page (key "p:<id>", the default: the folder of its
    // podcast) and folders for saved items alone (key "f:<id>", table favorite_folders). An
    // episode moved by hand has a row in episode_folders (458; in 457 the marks were columns of
    // favorites).
    struct SavedFolder {
        QString key;          // "p:<id>", "f:<id>", empty = no folder
        QString name;
        bool own = false;     // a folder for saved items alone
        int count = 0;        // episodes in it (scope)
    };
    // In display order: the folders of the Podcasts page, then the own ones, last "no folder".
    // scope: 0 = favorites, 1 = episodes with bookmarks, 2 = both (episodes counted once).
    // all = false: only the folders that hold something in the scope (and every own folder);
    // true: all folders (to choose from)
    QList<SavedFolder> savedFolders(bool all, int scope = 0) const;
    // Folder key of every episode that is a favorite or has bookmarks
    QHash<qint64, QString> savedFolderKeys() const;
    QString savedFolderKey(qint64 episodeId) const;         // the shown folder ("" = none)
    bool savedFolderOverridden(qint64 episodeId) const;     // moved by hand
    QSet<qint64> savedFolderOverriddenIds() const;          // (461) all of them at once (export)
    // (461) All bookmarks at once, lean (id, episodeId, position, title, note, created), by episode (import)
    QHash<qint64, QList<BookmarkRow> > bookmarksByEpisode() const;
    // key: "p:<id>", "f:<id>" or "default" (back to the folder of the podcast); only for an
    // episode that is a favorite or has bookmarks
    bool moveSaved(qint64 episodeId, const QString &key);
    // 0 = ok, 1 = empty, 2 = a folder of this name exists (podcast or own)
    int favoriteFolderNameProblem(const QString &name, qint64 exceptOwnId = 0) const;
    qint64 createFavoriteFolder(const QString &name);       // 0 on error or problem
    bool renameFavoriteFolder(qint64 id, const QString &name);
    bool moveFavoriteFolder(qint64 id, int step);           // -1 up, +1 down
    bool deleteFavoriteFolder(qint64 id);

    // --- Folders (45): one folder per podcast, local only ---
    QList<FolderRow> folders() const;           // by sort order
    FolderRow unfiledFolder() const;            // counts of the podcasts without a folder
    qint64 folderByName(const QString &name) const;     // 0 if none (case-insensitive)
    qint64 createFolder(const QString &name);   // existing id if the name exists, 0 on error
    bool renameFolder(qint64 folderId, const QString &name);
    bool moveFolder(qint64 folderId, int step); // -1 up, +1 down
    bool setFolderManualUpdate(qint64 folderId, bool manual);
    bool deleteFolder(qint64 folderId);         // its podcasts get no folder
    bool setPodcastFolder(qint64 podcastId, qint64 folderId);   // 0 = none
    QList<qint64> podcastIdsInFolder(qint64 folderId) const;
    bool setArchiveFolder(qint64 podcastId, const QString &folder);
    // (452) The time a download counts from for the clean-up (a move keeps it)
    bool setDownloadedAt(qint64 episodeId, qint64 when);
    bool isArchiveFolderUsed(const QString &folder, qint64 exceptPodcastId) const;
    // Refused for the files of a local folder, which are never "downloaded" (478)
    bool setDownloaded(qint64 episodeId, const QString &path);

    // (478) Folders of the user as podcasts. Their address is "file:…"; nothing of them goes to
    // the sync server, an export or a download
    // asShow: its files are episodes of a podcast (by date, newest first), else those of a book
    qint64 addLocalBook(const QString &path, const QString &title, qint64 folderId, bool asShow = false);
    bool isLocalShow(qint64 podcastId) const;
    QSet<qint64> localShows() const;
    bool setLocalShow(qint64 podcastId, bool show);
    // SQL: the podcast (alias) is a book: no news, no count of unplayed ones
    static QString isBookSql(const QString &alias);
    struct LocalPodcast { qint64 id; QString path; qint64 folderId; };
    QList<LocalPodcast> localBooks(bool *ok = nullptr) const;
    // A restored backup of another phone: the user folder has another name there
    bool replaceLocalFolder(const QString &oldFolder, const QString &newFolder);
    QHash<QString, LocalKnown> knownFiles(qint64 podcastId) const;
    struct LocalSync { bool ok = false; int added = 0; int removed = 0; int renamed = 0; int missing = 0; };
    // The files of the book into the episodes of the podcast: same name = same episode, else same
    // size and length = renamed. A file that is gone takes its entry only if nothing of the user
    // hangs on it (heard, started, bookmark, favorite, in a list)
    LocalSync syncLocalBook(qint64 podcastId, const LocalBook &book, const QString &coverUrl);
    QSet<qint64> goneFiles(qint64 podcastId) const;     // kept for their progress, the file is not there
    bool changeLocalBookFolder(qint64 podcastId, const QString &path, const QString &title);
    // (390) Path -> episode id of every finished download (two columns only)
    QHash<QString, qint64> downloadPathOwners() const;
    // (464) A backup of another phone: "<oldFolder>/..." becomes "<newFolder>/..." in the
    // paths of all downloads (folders without a slash at the end)
    bool replaceDownloadFolder(const QString &oldFolder, const QString &newFolder);
    // (390b) Subscribed podcasts (as stats().podcasts, without the episode scan)
    int subscribedPodcastCount() const;
    bool clearDownload(qint64 episodeId);
    bool setArchiveFile(qint64 episodeId, const QString &fileName);
    QString episodeDescription(qint64 episodeId, bool html) const;
    QString podcastCoverUrl(qint64 podcastId) const;
    // Replaces the chapters of an episode (e.g. loaded from podcast:chapters)
    bool setChapters(qint64 episodeId, const QList<ParsedChapter> &chapters);
    // Episodes with a podcast:chapters URL whose chapters are not loaded yet
    QList<qint64> episodesMissingChapters(qint64 podcastId = -1) const;

    // (1.7) Chapters from the show notes (schema 18). chapters_source 1 =
    // parsed from the show notes, 0 = from the feed / podcast:chapters;
    // notes_checked = ShownotesChapters::RulesVersion at the time the show
    // notes were parsed (0 = never).
    struct NotesScanRow
    {
        qint64 id = 0;
        QString description;
        QString descriptionHtml;
        int duration = 0;
    };
    struct NotesScanResult
    {
        qint64 episodeId = 0;
        QList<ParsedChapter> chapters;   // empty = the show notes have none
    };
    // Up to `limit` episodes after `afterId` (by id) that wait for the
    // parser: no chapters of their own, no podcast:chapters file, not parsed
    // with the current rules yet
    // *ok = false when the query failed (an empty list is then no "done")
    QList<NotesScanRow> episodesForNotesScan(qint64 afterId, int limit, bool *ok = nullptr) const;
    // The hash of an episode as stored in meta_hash, and the stored hashes of a
    // podcast (guid -> hash): the feed worker skips the show notes of episodes
    // that applyFeed will not write
    static QString episodeHash(const ParsedEpisode &e);
    QHash<QString, QString> episodeHashes(qint64 podcastId) const;
    // One transaction: stores the results, marks the episodes as parsed.
    // An episode that got chapters of its own meanwhile is left alone.
    // Returns the number of episodes that now have chapters from the notes.
    int applyNotesChapters(const QList<NotesScanResult> &results);
    // Takes over a listening state if it is newer than the stored one
    // (archive import); returns true if it changed the episode
    bool mergeListeningState(qint64 episodeId, bool played, int position, qint64 timestamp,
                             qint64 lastPlayed);
    qint64 findEpisodeByGuid(qint64 podcastId, const QString &guid) const;
    // (434) The episode of a podcast with this media address (imports of apps without a guid)
    qint64 findEpisodeByUrl(qint64 podcastId, const QString &url) const;
    // (435) media address, address without query, then title within two days
    qint64 findEpisodeMatch(qint64 podcastId, const QString &url, const QString &title, qint64 published) const;
    bool setPodcastMetadata(qint64 podcastId, const QString &title, const QString &link,
                            const QString &description, const QString &author,
                            const QString &coverUrl);

    // --- Playlist (manual queue, stage 4) ---
    // (475) listId: 0 = the playlist, else an own list; an episode is in at most one
    bool queueAdd(qint64 episodeId, bool atFront, qint64 listId = 0);   // also moves a queued episode
    bool queueSetList(qint64 episodeId, qint64 listId);     // a queued one: to the end of that list
    qint64 queueListOf(qint64 episodeId) const;             // -1 = not queued
    bool queueRemove(qint64 episodeId);
    bool queueMove(qint64 episodeId, int newIndex);
    // New order: the given ids first (ids not in the playlist are ignored),
    // then the remaining playlist episodes in their previous order
    bool queueSetOrder(const QList<qint64> &episodeIds, qint64 listId = 0);
    void queueClear(qint64 listId = 0);
    QList<qint64> queueIds(qint64 listId = 0) const;    // one list, in its order
    QList<qint64> queuedIds() const;                    // playlist and all lists
    // (275) Pins: episodes the user dragged to a place by hand; sorting
    // leaves them where they are
    QList<qint64> queuePinnedIds() const;
    bool queueSetPinned(qint64 episodeId, bool pinned);
    // (286) Entries that Auto-Add put into the playlist
    QList<qint64> queueAutoIds() const;
    bool queueSetAuto(qint64 episodeId, bool autoAdded);
    void queueClearPins(qint64 listId = 0);
    // --- Own lists (475) ---
    struct ListRow {
        qint64 id = 0;
        QString name;
        int count = 0;
        bool hasRule = false;           // (476) one is stored (also a resting one)
    };
    QList<ListRow> lists() const;       // in their order
    int listCount() const;
    QString listName(qint64 id) const;  // empty = no such list
    // 0 the name is fine, 1 empty, 2 taken by another list
    int listNameProblem(const QString &name, qint64 exceptId) const;
    qint64 createList(const QString &name);     // 0 = not created
    bool renameList(qint64 id, const QString &name);
    bool moveList(qint64 id, int step);
    // Its episodes go to the end of the playlist or leave it; downloads stay
    bool deleteList(qint64 id, bool toPlaylist);
    // (476) The rule that fills a list. Deleted podcasts and folders leave the rules, a merged
    // podcast is replaced (removePodcast, deleteFolder, mergePodcasts)
    ListRules listRules(qint64 id) const;
    bool setListRules(qint64 id, const ListRules &rules);
    // (485) No rule any more; what it had put into the list counts as added by hand from now on. False
    // when there was none
    bool dropListRules(qint64 id);
    QList<QPair<qint64, ListRules> > allListRules() const;     // lists with a rule, in their order
    // The rows the last update inserted (the highest ids) that are new, unplayed and in no list,
    // oldest first
    struct RuleEpisode {
        qint64 id = 0;
        QString title;
        QString description;            // only when asked for; the text the episode page shows (HTML)
        qint64 published = 0;           // (477)
        int duration = 0;               // (484) seconds, 0 = unknown
    };
    QList<RuleEpisode> updateRows(qint64 podcastId, int newEpisodes, bool withDescription) const;
    // Behind what the list has, in one transaction; leaves out what is queued anywhere, played
    // or gone. Returns the ones added
    QList<qint64> queueAddAll(const QList<qint64> &episodeIds, qint64 listId, bool autoAdded);
    // (477) What a list holds of a podcast (0 = of all). playing: an episode that counts as fixed
    QList<ListEntry> listEntries(qint64 listId, qint64 podcastId, qint64 playing) const;
    // (477) Taken out by the rule, in one transaction: only what it put there and nobody has
    // started. Returns the ones removed
    QList<qint64> queueRemoveAuto(const QList<qint64> &episodeIds, qint64 listId);
    // (484) Out of the playlist to the end of a list, in this order and one transaction: only what
    // waits there now, not started and not pinned. Added by hand or by itself stays as it was, so
    // the rule never takes out what the user chose. Returns the ones moved
    QList<qint64> queueTakeFromPlaylist(const QList<qint64> &episodeIds, qint64 listId);
    // Podcasts and folders deleted while the rule was being edited
    void dropMissingSources(ListRules *rules) const;
    QStringList sourceNames(const ListRules &rules) const;     // folders (0: empty), then podcasts
    // Marks all unplayed episodes of a podcast as played; returns the number
    int markAllPlayed(qint64 podcastId, bool keepNewest = false);
    // (385, Abo-Umbau) At subscribing: all but the newest `keepNewest` episodes
    // count as listened - on this phone only: no sync action, no listening
    // log, not in "Recently finished" (position_updated stays 0, last_played
    // too); only episodes not played and not started. Returns how many.
    int markOlderPlayedLocal(qint64 podcastId, int keepNewest);
    // (248) How many markAllPlayed would mark
    int markAllPlayedCount(qint64 podcastId, bool keepNewest) const;
    // (168) After an import: all but the newest episode as played; episodes
    // with a position (e.g. from the sync) are left alone
    int markAllButNewestPlayed(qint64 podcastId);
    // The unplayed episodes of the same podcast older than this one (53)
    int markOlderPlayed(qint64 episodeId);
    int markOlderPlayedCount(qint64 episodeId) const;       // (482)

    // --- Settings (key/value, e.g. the sync account) ---
    QString setting(const QString &key, const QString &defaultValue = QString()) const;
    // All per-podcast settings "podcast.<id>.<name>" with a value: id -> value (117)
    QHash<qint64, QString> podcastSettings(const QString &name) const;
    // All settings whose key starts with prefix, by the rest of the key (133)
    QHash<QString, QString> settingsWithPrefix(const QString &prefix) const;
    // Per podcast id: episodes really played (see PlayStats)
    QHash<qint64, PlayStats> playStats() const;
    bool setSetting(const QString &key, const QString &value);
    // Removes all settings whose key starts with prefix (per-podcast settings)
    bool removeSettings(const QString &prefix);

    // (248) Duplicate subscriptions: `from` merged into `into` - episodes
    // paired by guid (else the URL without query), per episode the newer
    // listening state, download, bookmarks, playlist place and listening
    // log moved; folder, own name, archive folder and per-podcast settings
    // taken over where `into` has none; then `from` removed (and removed on
    // the sync server). Changed states are queued for the sync. Returns
    // false on a database error (nothing changed then).
    bool mergePodcasts(qint64 from, qint64 into);
    // (444) After mergePodcasts: episodes of the old subscription whose download went to an
    // episode of the remaining one (old id -> new id); marks kept by id follow them
    QList<QPair<qint64, qint64> > lastMergeDownloads() const { return m_lastMergeDownloads; }
    // (470) After mergePodcasts: the same episode under another guid (old -> remaining one)
    QList<QPair<QString, QString> > lastMergeGuids() const { return m_lastMergeGuids; }
    // (248, 434) Pairs of subscriptions whose addresses differ only in case or spelling (feedKey):
    // (from, into) - into = the one with more listened time (else the older)
    QList<QPair<qint64, qint64>> caseDuplicates() const;
    bool isSyncConfigured() const;

    // --- Sync (used by SyncEngine) ---
    // Outbox: local changes not yet uploaded
    QStringList outboxSubscriptions(const QString &kind) const;   // "add" / "remove"
    void removeOutboxSubscriptions(const QStringList &urls);
    QList<EpisodeAction> outboxActions(int limit) const;
    void removeOutboxActions(const QList<qint64> &ids);
    // Actions received from the server: stored first, then applied; the
    // ones without matching episode stay pending and are tried again after
    // the next sync or feed update.
    void addPendingActions(const QList<EpisodeAction> &actions);
    ApplyResult applyPendingActions();
    // Forget everything sync-related except the account (new account/server)
    void resetSyncState();
    SyncCounts syncCounts() const;

    // --- Feed updates (used by FeedUpdater) ---
    struct FeedState
    {
        QString url;
        QString etag;
        QString lastModified;
        QString authUser;
        bool neverUpdated = true;
    };
    FeedState feedState(qint64 podcastId) const;
    // Stores a parsed feed; returns the number of new episodes, -1 on error
    int applyFeed(qint64 podcastId, const ParsedFeed &feed,
                  const QString &etag, const QString &lastModified);
    void markNotModified(qint64 podcastId);
    void setUpdateError(qint64 podcastId, const QString &error);
    // Removes stored connection errors ("Network session error" etc., see
    // FeedUpdater) - they were no problems of the feeds
    void clearConnectionErrors();

    static qint64 now();

private:
    void changeListRules(const std::function<bool(ListRules *)> &change);   // (476) true = store it
    QList<TranscriptWant> transcriptWants(const QString &where, qint64 value) const;
    bool exec(const QString &sql);
    bool queueAction(qint64 episodeId, const QString &action, int started, int position,
                     int total, qint64 timestamp);
    void queueSubscription(const QString &kind, const QString &url);
    qint64 findEpisodeForAction(const EpisodeAction &action) const;
    bool migrate(bool keepCopies);
    static void removeOldCopies(const QString &path);
    bool fail(const QString &context, const QString &error) const;

    QString m_connection;
    int m_openedSchema = 0;     // (487)
    mutable QHash<qint64, bool> m_notesShown;   // (1.7) podcast id -> chapters from the show notes shown?
    bool m_showHiddenOnHome = false;    // (398e) not stored
    mutable QString m_lastError;
    QList<QPair<qint64, qint64> > m_lastMergeDownloads;   // (444) see lastMergeDownloads()
    QList<QPair<QString, QString> > m_lastMergeGuids;     // (470)
    mutable QString m_feedKeyList;              // (434) "id url" lines the keys below were made from
    UrlChanged m_urlChanged;    // (468)
    GuidChanged m_guidChanged;  // (470)
    mutable QHash<QString, qint64> m_feedKeys;  // (434) feedKey -> podcast id (findPodcast)
};

#endif // DATABASE_H
