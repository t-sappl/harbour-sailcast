// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef APPCORE_H
#define APPCORE_H

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QSharedPointer>
#include <QString>
#include <atomic>
#include <QThreadPool>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include "downloadmanager.h"
#include "downloadmover.h"
#include "fyyd.h"
#include "podnews.h"
#include "feedtypes.h"
#include "htmlexport.h"
#ifndef SAILCAST_STORE
#include "updatechecker.h"
#endif

struct ForYouProfile;
struct EpisodeRow;
class FeedProbe;
class PodcastIndex;
class ForYou;
class Fyyd;
struct ForYouItem;
struct FyydPodcast;
class NextcloudLogin;
struct GpodderFilesReport;
class GpodderDevices;
class WebDavBackup;
struct PodcastSearchResult;
struct FeedProbeResult;
class QNetworkConfigurationManager;
class QTimer;
struct ArchiveResult;
class Archiver;
class FolderExtras;
class NotesScan;
class RemovableMedia;
class ChaptersLoader;
struct PodcastRow;
class Database;
class DownloadManager;
class FeedUpdater;
class SyncEngine;

// The core of the app as seen from QML (context property "core"). Owns the
// database and the workers of the core library and offers what the pages
// need: updates, sync, downloads, listening state, playlist, settings.
//
// QML uses int for ids (episode and podcast ids stay far below 2^31).
//
// Change notification: dataChanged() after anything that can change lists
// (update, sync, marking, import); episodeChanged() for a single episode
// (listening position, download finished); queueChanged() for the playlist.
// The list models (PodcastListModel, EpisodeListModel) listen to these.
class AppCore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool updating READ updating NOTIFY updatingChanged)
    // (391) A podcast is being removed (in slices): the window shows "Removing …"
    Q_PROPERTY(bool removing READ removing NOTIFY removingChanged)
    Q_PROPERTY(QString removingTitle READ removingTitle NOTIFY removingChanged)
    // (372) "Keep a log" (About, Log page): off deletes the log
    Q_PROPERTY(bool logEnabled READ logEnabled WRITE setLogEnabled NOTIFY logEnabledChanged)
    // (398e) New episodes: also list the episodes of the hidden podcasts (memory only, off at start)
    Q_PROPERTY(bool showHiddenEpisodes READ showHiddenEpisodes WRITE setShowHiddenEpisodes NOTIFY showHiddenEpisodesChanged)
    Q_PROPERTY(qreal updateProgress READ updateProgress NOTIFY updatingChanged)
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncingChanged)
    // Number of bookmarks in all episodes (47)
    Q_PROPERTY(int bookmarkCount READ bookmarkCount NOTIFY bookmarksChanged)
    // Nextcloud login in the browser (Login Flow v2) running (44)
    Q_PROPERTY(bool browserLoginActive READ browserLoginActive NOTIFY browserLoginActiveChanged)
    Q_PROPERTY(bool syncConfigured READ syncConfigured NOTIFY settingsChanged)
    Q_PROPERTY(QString syncAccount READ syncAccount NOTIFY settingsChanged)
    Q_PROPERTY(int podcastCount READ podcastCount NOTIFY dataChanged)
    Q_PROPERTY(int queueCount READ queueCount NOTIFY queueChanged)
    Q_PROPERTY(int downloadCount READ downloadCount NOTIFY downloadsChanged)
    Q_PROPERTY(int archivingPodcastId READ archivingPodcastId NOTIFY archivingChanged)
    Q_PROPERTY(QVariantMap moveStatus READ moveStatus NOTIFY moveStatusChanged)    // (398)
    Q_PROPERTY(QVariantMap gpodderSearch READ gpodderSearch NOTIFY gpodderSearchChanged)   // (421)
    Q_PROPERTY(QVariantMap emptyFolders READ emptyFolders NOTIFY emptyFoldersChanged)       // (422)
    Q_PROPERTY(bool searchAvailable READ searchAvailable CONSTANT)
    // Counts the changes of "Meine Interessen" (140): Discover computes
    // "Für dich" again when it is shown and the number changed
    Q_PROPERTY(int interestsRevision READ interestsRevision NOTIFY interestsChanged)
    Q_PROPERTY(QString databaseError READ databaseError CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    // (350) Update of the GitHub build: the Jolla Store build has none
    // (appUpdateSupported false). State: idle, uptodate, available,
    // downloading, ready. Error: kind "check", "download", "space",
    // "install" or "" - set by a user action, cleared by the next one.
    Q_PROPERTY(bool appUpdateSupported READ appUpdateSupported CONSTANT)
    Q_PROPERTY(bool appUpdateEnabled READ appUpdateEnabled NOTIFY appUpdateChanged)
    Q_PROPERTY(QString appUpdateState READ appUpdateState NOTIFY appUpdateChanged)
    Q_PROPERTY(bool appUpdateChecking READ appUpdateChecking NOTIFY appUpdateChanged)
    Q_PROPERTY(QString appUpdateVersion READ appUpdateVersion NOTIFY appUpdateChanged)
    Q_PROPERTY(QString appUpdateNotes READ appUpdateNotes NOTIFY appUpdateChanged)
    Q_PROPERTY(double appUpdateSize READ appUpdateSize NOTIFY appUpdateChanged)
    Q_PROPERTY(double appUpdateReceived READ appUpdateReceived NOTIFY appUpdateProgressChanged)
    Q_PROPERTY(QString appUpdateErrorKind READ appUpdateErrorKind NOTIFY appUpdateChanged)
    Q_PROPERTY(double appUpdateChecked READ appUpdateChecked NOTIFY appUpdateChanged)
    // The hint line on the Podcasts page: a new version that was not dismissed
    Q_PROPERTY(bool appUpdateHint READ appUpdateHint NOTIFY appUpdateChanged)

public:
    bool timingOn() const { return m_timing; }   // (384) debug.timing
    // (385) List models: a reload that follows a costly one within a second
    // waits a little (a burst of changes is one reload instead of many); and
    // with debug.timing a line per 2 s says how often each model reloaded
    static int reloadDelay(qint64 lastMs, const QElapsedTimer &lastEnd);
    // (385, Thomas 22 Nov 19:24: 8 podcast lists, one per folder, each asked all
    // 88 podcasts with their counts (45 ms) and the video podcasts: 0.9 s after a
    // subscription) One answer for all lists of the same change; valid until the
    // next dataChanged/settingsChanged and for one second at most
    const QList<PodcastRow> &podcastRowsShared(QSet<qint64> *videoIds);
    void noteReload(const char *model, qint64 totalMs, int rows);
    // (385) The player's state for the "ui blocked" lines (debug.timing)
    Q_INVOKABLE void setTimingContext(const QString &text);
    // (391) Page changes etc. for the "ui blocked" line (only with debug.timing)
    Q_INVOKABLE void noteUi(const QString &what);
    explicit AppCore(QObject *parent = nullptr);
    ~AppCore();

    // The one instance (created in main); the list models use it
    static AppCore *instance();
    Database *database() const { return m_database; }

    bool updating() const;
    qreal updateProgress() const;
    bool syncing() const;
    bool syncConfigured() const;
    QString syncAccount() const;
    int podcastCount() const;
    int queueCount() const;
    // (190) Tiles on the playlist page: count, seconds left, downloaded
    // (246) Without the episode `excludeId` (the one playing, counted live by the page)
    Q_INVOKABLE QVariantMap queueStats(int excludeId = -1) const;
    int downloadCount() const;
    int archivingPodcastId() const { return m_archivingId; }
    QString databaseError() const { return m_databaseError; }
    QString version() const;
    // (351) The same, before an AppCore exists (the log header in main)
    static QString versionText();

    // --- App update (350) ---
    bool appUpdateSupported() const;
    bool appUpdateEnabled() const;
    QString appUpdateState() const { return m_updState; }
    bool appUpdateChecking() const { return m_updChecking; }
    QString appUpdateVersion() const { return m_updVersion; }
    QString appUpdateNotes() const { return m_updNotes; }
    double appUpdateSize() const { return double(m_updSize); }
    double appUpdateReceived() const { return double(m_updReceived); }
    QString appUpdateErrorKind() const { return m_updErrorKind; }
    double appUpdateChecked() const;
    bool appUpdateHint() const;
    // manual: user asked - ignores the once-a-day limit and reports failures
    Q_INVOKABLE void checkAppUpdate(bool manual);
    Q_INVOKABLE void setAppUpdateEnabled(bool enabled);
    Q_INVOKABLE void downloadAppUpdate();
    Q_INVOKABLE void cancelAppUpdate();
    // Opens the package installer and quits Sailcast
    Q_INVOKABLE void installAppUpdate();
    // The hint line on the Podcasts page stays away until the next version
    Q_INVOKABLE void dismissAppUpdate();
    // (347) The installed CHANGELOG.md by version, newest first, up to the
    // running version: {version, dateText, text, current} (also Store build)
    Q_INVOKABLE QVariantList changelog() const;
    // (354) Log page: the header with the player settings + the last lines
    // of the log; and the (possibly edited) text into the Downloads folder
    Q_INVOKABLE QString logText() const;
    Q_INVOKABLE QString saveLogText(const QString &text) const;
    // (371) "Replace names" on the log page: titles, folders and addresses of
    // podcasts and episodes -> "Podcast #12" / "Episode #345"; returns
    // {text, podcasts, episodes} (counts of what was replaced)
    Q_INVOKABLE QVariantMap anonymizedLog(const QString &text) const;
    bool logEnabled() const;
    void setLogEnabled(bool on);
    // (355) Podcasts of "Update" whose last update failed: [{podcastId, title, error}]
    Q_INVOKABLE QVariantList failedPodcasts() const;

    // --- Feeds ---
    Q_INVOKABLE void updateAll();
    Q_INVOKABLE void updatePodcast(int podcastId);
    // folderId (45): put the new podcast into this folder (0 = none)
    // (385) keepNewest >= 0: after the first update all but the newest n
    // episodes count as listened (on this phone only); -1 keeps all
    // (398b) location: "phone", "music", "card" or "" (as set globally)
    Q_INVOKABLE void subscribe(const QString &url, int folderId = 0, bool hiddenFromNew = false, int keepNewest = -1,
                               const QString &location = QString());
    // (156) Subscribes a podcast listened to without subscribing (147)
    Q_INVOKABLE void subscribePodcast(int podcastId);
    // (158) Category names as shown: "Society & Culture/Documentary" ->
    // "Gesellschaft & Kultur / Dokumentation" (fyyd's German names), a top
    // category left out when one of its sub-categories is there
    Q_INVOKABLE QStringList categoryLabels(const QStringList &categories) const;
    // (158) "de" -> "Deutsch" (the own names of "Meine Interessen")
    Q_INVOKABLE QString languageName(const QString &code) const;
    // "Anhören ohne Abo" (147): the podcast is stored provisionally (hidden,
    // see Database) and updated; previewReady(podcastId, episodeId) follows -
    // episodeId of the episode with this guid, -1 without guid (the podcast
    // page) or if it is not found; previewFailed(error) if the feed fails.
    // A subscribed podcast is answered at once.
    Q_INVOKABLE void listenWithoutSubscribing(const QString &url, const QString &title, const QString &guid);
    Q_INVOKABLE void unsubscribe(int podcastId);
    bool removing() const { return m_removal.active; }       // (391)
    QString removingTitle() const { return m_removal.title; }
    // (391) The network is up (any active connection); true while unknown
    Q_INVOKABLE bool hasNetwork() const;
    // Checks an address before subscribing (no subscription, no database);
    // feedChecked() follows with {requested, ok, needsLogin, url, title,
    // author, coverUrl, episodes, subscribed, error}
    Q_INVOKABLE void checkFeed(const QString &url);
    Q_INVOKABLE bool isSubscribed(const QString &url) const;
    // Id of the podcast with this feed address (http = https), -1 = none (99)
    Q_INVOKABLE int podcastIdForUrl(const QString &url) const;
    // Podcast search in the Podcast Index directory (key built in, see
    // podcastindex.pri.example); searchFinished() with [{title, author, url,
    // imageUrl, description, language, episodes, subscribed}] or searchFailed()
    bool searchAvailable() const;
    Q_INVOKABLE void searchPodcasts(const QString &term);
    // Discover (137, the search page with an empty field): "Für dich"
    // (forYouReady), Podcast Index trending (trendingReady) and fyyd's most
    // active podcasts (activeReady) in the first language of the profile;
    // rows as searchFinished plus reason (Für dich), all without spam and
    // without podcasts with a "Nie" keyword
    Q_INVOKABLE void discover();
    // "Kein Interesse": never suggested again (suggestionHidden)
    Q_INVOKABLE void hideSuggestion(const QString &url, const QString &title, const QString &author);
    // "Im Trend" (139: Podcast Index trending and fyyd's most active
    // podcasts in one list) for another language
    Q_INVOKABLE void discoverTrending(const QString &language);
    // A category to browse (150): "History" or "Leisure/Automotive" (Apple
    // names as in interests()). Podcast Index trending of that category per
    // language of the user, and fyyd's active podcasts of it, taking turns,
    // each podcast once; spam, "Nie", "Kein Interesse" and podcasts without an
    // episode for 24 months left out -> categoryReady(category, items)
    Q_INVOKABLE void discoverCategory(const QString &category);
    // "Für dich" again (after a change in "Meine Interessen")
    Q_INVOKABLE void refreshForYou();
    // "Meine Interessen" (139): {languages: [code], languagesChosen, languageNames: {code: name},
    //  available: [{code, name}], categories: [{name, label, parent, share, listened, level}] (fyyd's
    //  tree, top categories followed by their sub-categories; share relative to the strongest, 0..1),
    //  more / never: [{word, forms: [...]}], fromSubscriptions}
    Q_INVOKABLE QVariantMap interests() const;
    Q_INVOKABLE void setInterest(const QString &category, int level);  // ForYou::Interest
    Q_INVOKABLE void setDiscoverLanguages(const QStringList &languages); // empty = from the subscriptions
    Q_INVOKABLE QStringList translateKeyword(const QString &word) const;
    // kind: 1 = "Mehr davon", 3 = "Nie"; oldWord: replaced (editing), may be empty
    Q_INVOKABLE void setKeyword(int kind, const QString &word, const QStringList &forms, const QString &oldWord);
    Q_INVOKABLE void removeKeyword(int kind, const QString &word);
    Q_INVOKABLE void setRecommendFromSubscriptions(bool on);
    // "Ähnliche Podcasts" (141): fyyd's similar podcasts of one podcast (only
    // its address is sent; title and author find it when fyyd has another
    // address) - similarReady(feedUrl, items, known) / similarFailed
    // website (157): the podcast's web page - fyyd's entry is also found by it
    Q_INVOKABLE void similarPodcasts(const QString &feedUrl, const QString &title, const QString &author,
                                     const QString &website = QString());
    // "Neu" (149): the first episodes of podcasts new on fyyd (Hörsuppe's
    // curation "Nullnummern") - newReady(language, items) with {key (the
    // fyyd id), episodeTitle, guid, imageUrl, published, duration, added,
    // description}, newest added first, episodes with a "Nie" keyword left
    // out; newFailed(language, error).
    // language "en" (193): Podnews' "New Podcasts" instead - the trailers of
    // new shows, {key (the show's feed), title, author, imageUrl, published,
    // duration (of the trailer), added, description, trailer: true}
    Q_INVOKABLE void discoverNew(const QString &language = QString());
    // The podcast of such an episode (the curation names only its id;
    // Podnews only the feed, looked up in Podcast Index):
    // newPodcastReady(key, {title, author, url, imageUrl, wanted, match,
    // subscribed}) - wanted false for hidden, "Nie" or spam, match the
    // category of the user's interests it fits ("" = none); {} = unknown
    // (fyyd only - a Podnews show not in Podcast Index keeps Podnews' data)
    Q_INVOKABLE void newPodcastInfo(const QString &key);
    // (193) After "Anhören ohne Abo" of a Podnews show: its trailer (type
    // "trailer", else a title with "Trailer", else the length Podnews names)
    // and its first full episode - {trailer, first}, -1 = none
    Q_INVOKABLE QVariantMap trailerAndFirst(int podcastId, int trailerSeconds) const;
    int interestsRevision() const { return m_interestsRevision; }
    // Feed with login (HTTP Basic Auth): the user name goes into the
    // database, the password only into memory - QML keeps it in Sailfish
    // Secrets ("feed-<id>") and hands it over on every start with
    // setFeedPassword(). An empty user removes the login.
    Q_INVOKABLE void setFeedLogin(int podcastId, const QString &user, const QString &password);
    Q_INVOKABLE void setFeedPassword(int podcastId, const QString &password);
    // Ids of the podcasts with a login (their passwords are loaded at start)
    Q_INVOKABLE QVariantList feedsWithLogin() const;

    // --- Sync (password from Sailfish Secrets, see harbour-sailcast.qml) ---
    Q_INVOKABLE void sync(const QString &password);
    // Nextcloud Login Flow v2: opens the browser, waits for the app password
    // (browserLoginFinished / browserLoginFailed)
    Q_INVOKABLE void startBrowserLogin(const QString &server);
    Q_INVOKABLE void cancelBrowserLogin();
    // gpodder.net API devices (51): list the account's devices
    // (devicesListed [{id, caption, type, subscriptions, group}] / devicesFailed;
    // group: index of the sync group on the server, -1 = none - 83),
    // choose one (existing = do not register it again; another device
    // starts over with a first sync) and put devices into one sync group
    Q_INVOKABLE void listDevices(const QString &server, const QString &user, const QString &password);
    Q_INVOKABLE void chooseDevice(const QString &deviceId, bool existing);
    // newDevice: a device that is not on the server yet - registered first (77)
    // stopIds (83): devices taken out of their sync group
    Q_INVOKABLE void synchronizeDevices(const QStringList &deviceIds, const QString &newDevice = QString(),
                                        const QStringList &stopIds = QStringList());
    bool browserLoginActive() const;
    // Sets the account ("nextcloud" / "gpodder"); another account than
    // before starts over with a first sync. Returns false if the values
    // are not usable.
    Q_INVOKABLE bool setSyncAccount(const QString &backend, const QString &server, const QString &user);
    Q_INVOKABLE void removeSyncAccount();

    // --- Episodes ---
    // Everything the episode page and the player need, incl. "sources"
    // (URLs in the order to try) and "chapters" ([{start: ms, title}]).
    // Images: "imageUrl" (episode image, else the podcast cover),
    // "episodeImageUrl" (own image only) and "coverUrl" (podcast cover).
    Q_INVOKABLE QVariantMap episode(int episodeId) const;
    // (348) What the episode menu needs, without the description: episodeId,
    // podcastId, podcastTitle, played, inProgress, isNew, downloaded,
    // downloading, queued, pinned, provisional (search results, EpisodeMenu)
    Q_INVOKABLE QVariantMap episodeStatus(int episodeId) const;
    Q_INVOKABLE QVariantMap podcast(int podcastId) const;
    // (162) Statistics of a podcast for "Über diesen Podcast": listened
    // (seconds), started (episodes played or begun), downloads (count, bytes
    // on the phone), rhythm (text, "" = too few episodes), next (estimated
    // next episode, ms, 0 = none - only with a regular rhythm and not overdue)
    Q_INVOKABLE QVariantMap podcastStats(int podcastId) const;
    // (297) Statistics page: days 7 / 30 / 0 = all; see the map in appcore.cpp
    Q_INVOKABLE QVariantMap listeningStatistics(int days) const;
    // (329) The line of the Podcasts page: seconds of the last 7 days (as the
    // chip "7 days"), of the whole log, current days in a row; cheap
    Q_INVOKABLE QVariantMap listeningOverview() const;
    Q_INVOKABLE void resetListeningStatistics();
    Q_INVOKABLE void resetListeningOf(int podcastId);
    // (163) Publishing rhythm from episode dates (Unix seconds, any order):
    // {rhythm, next (ms)} - see podcastStats; also for "Add podcast"
    static QVariantMap rhythmOf(QList<qint64> dates);
    Q_INVOKABLE void markPlayed(int episodeId);
    Q_INVOKABLE void markUnplayed(int episodeId);
    // (253) Out of "New episodes", stays unplayed
    Q_INVOKABLE void removeFromNew(int episodeId);
    // (293) All of them (New episodes list, pulley)
    // (322) upToEpisodeId: only what was there when "Clear New" was tapped (newEpisodesSnapshot)
    Q_INVOKABLE void removeAllFromNew(int upToEpisodeId = -1);
    Q_INVOKABLE int newEpisodesSnapshot() const;
    // (304) Real number for the chip "New (n)" (the list stops at 100)
    Q_INVOKABLE int homeNewCount() const;
    Q_INVOKABLE int homeCount(bool onlyNew, bool filtered) const;   // (335)
    Q_INVOKABLE void removeShownFromNew(int upToEpisodeId, const QString &filter);   // (335, 336)
    // (302) Undo of "Set aside": the flag goes back
    Q_INVOKABLE void restoreNew(int episodeId);
    // (302) The user took the episode up (download started by hand): the
    // "new" flag goes; to the playlist it goes in queueAddDefault/Placed
    Q_INVOKABLE void noteDownloadByUser(int episodeId);
    // (415b) The user asked for a download: the episode leaves "New" only when the
    // download starts (or runs already); a card that is not there leaves it where it was
    Q_INVOKABLE void downloadByUser(int episodeId);
    // (309) Episode put into the playlist by hand: loaded too (setting
    // "playlist.download", default on; Wi-Fi rule, no video without Wi-Fi)
    void replayIfPlayed(int episodeId);   // (334)
    void downloadForPlaylist(int episodeId, bool always = false);   // (334) always: also with the setting off
    // (309) After an update with Wi-Fi: playlist episodes not loaded yet
    void downloadPlaylistCatchUp();
    // (374) True when the episode counts as downloaded and its file is there;
    // a missing file (not on a card that is out) removes the entry and says so
    bool verifyDownload(int episodeId);
    // (310) Added by hand but not loaded then (no Wi-Fi): setting
    // "playlist.pendingDownload", only these are caught up
    QSet<int> pendingPlaylistDownloads() const;
    void storePendingPlaylistDownloads(const QSet<int> &ids);
    QSet<int> pendingAlwaysDownloads() const;                 // (336)
    void storePendingAlwaysDownloads(const QSet<int> &ids);   // (336)
    // (302) Podcasts not shown on the page "New episodes" (both views)
    Q_INVOKABLE bool hiddenFromNew(int podcastId) const;
    Q_INVOKABLE void setHiddenFromNew(int podcastId, bool hidden);
    // (340) Line "n podcasts hidden" on New episodes and its choice page
    bool showHiddenEpisodes() const;
    void setShowHiddenEpisodes(bool on);
    Q_INVOKABLE int hiddenFromNewCount() const;
    Q_INVOKABLE int homeHiddenCount(bool onlyNew) const;
    Q_INVOKABLE QVariantList newChoicePodcasts(bool onlyNew) const;
    Q_INVOKABLE void setAllHiddenFromNew(bool hidden);
    // (334) Hidden from the statistics
    Q_INVOKABLE bool hiddenFromStats(int podcastId) const;
    Q_INVOKABLE void setHiddenFromStats(int podcastId, bool hidden);
    Q_INVOKABLE QVariantList statsHiddenPodcasts() const;
    Q_INVOKABLE void markAllPlayed(int podcastId);
    // (246) Settings: every podcast (archived ones too, not provisional),
    // optionally all but the newest episode of each; one message
    Q_INVOKABLE void markEverythingPlayed(bool keepNewest, const QVariantList &podcastIds = QVariantList());
    // (248) For the dialog: podcasts with something to mark - podcastId,
    // title, count (what markEverythingPlayed would mark), archived
    Q_INVOKABLE QVariantList markablePodcasts(bool keepNewest) const;
    // (274) For "Download unplayed episodes": per podcast (ended and
    // listened-to-only ones left out) the newest `newest` unplayed episodes
    // not downloaded yet (0 = all) - podcastId, title, count, bytes (as
    // declared in the feed, often incomplete), ids
    Q_INVOKABLE QVariantList unplayedToDownload(int newest) const;
    // Called by the player on pause, stop, seek and every 30 s
    Q_INVOKABLE void recordPlayback(int episodeId, int started, int position, int total);
    // (1.7) The player knows the real length of the episode: chapters from the
    // show notes behind it are dropped (never call with the feed's length)
    Q_INVOKABLE void confirmedLength(int episodeId, int seconds);
    // (1.7) Chapters from the show notes: podcastId 0 = the global switch
    // (value "1" / "0"), else the podcast's choice ("" = as the global one,
    // "on", "off"). Switched off = hidden, not deleted.
    Q_INVOKABLE void setNotesChapters(int podcastId, const QString &value);
    // (244) Listening log: seconds really listened (wall clock) since the
    // last call - from the player while it plays
    Q_INVOKABLE void logListening(int episodeId, int seconds, int mediaSeconds);
    // (244) The podcast's feed offers a video version (podcast:alternateEnclosure)
    Q_INVOKABLE bool podcastHasVideoVersion(int podcastId) const;
    // The episode in the player (its file is never cleaned up)
    Q_INVOKABLE void setCurrentEpisode(int episodeId);
    // (188) An episode heard to the end or skipped in the player: first in
    // "Recently heard" (playlist page; at most 30 kept)
    Q_INVOKABLE void noteHeard(int episodeId);
    // (189) Position of an episode skipped with "next" (it is marked played):
    // offered again when it is played or marked unplayed
    Q_INVOKABLE void noteSkipped(int episodeId, int seconds);
    int skippedAt(int episodeId) const;
    void clearSkipped(int episodeId);
    Q_INVOKABLE void loadChapters(int episodeId);
    // Playback of a remote source failed: update the podcast's feed (signed
    // or rotating media links expire); podcastRefreshed() follows
    Q_INVOKABLE void refreshPodcast(int podcastId);

    // --- Downloads ---
    // Starts the download without asking - QML asks first when
    // downloadAllowed() is false (setting "only on Wi-Fi")
    Q_INVOKABLE void download(int episodeId);
    Q_INVOKABLE void cancelDownload(int episodeId);
    // (384) The user's cancel (✕ in the row, menu): says that an episode of the
    // playlist stays in it
    Q_INVOKABLE void userCancelDownload(int episodeId);
    Q_INVOKABLE void cancelAllDownloads();
    // Files inside the archive folder are not deleted here
    Q_INVOKABLE void deleteDownload(int episodeId);
    // (313) Several at once (selection mode): one message at the end
    // about the ones that stay; returns the number deleted
    Q_INVOKABLE int deleteDownloads(const QVariantList &episodeIds);
    // (323) All downloads of a podcast that can go at once: {count, bytes};
    // not the archive, not the episode in the player, not running ones
    Q_INVOKABLE QVariantMap deletableDownloads(int podcastId) const;
    // (366) An episode of this podcast is loaded in the player (no unsubscribe)
    Q_INVOKABLE bool podcastInPlayer(int podcastId) const;
    Q_INVOKABLE int deletePodcastDownloads(int podcastId);
    // Moves a downloaded episode into the archive folder in Music (120)
    Q_INVOKABLE void keepEpisode(int episodeId);
    // All downloads of a podcast into its archive folder (121); returns the number
    Q_INVOKABLE int keepPodcastDownloads(int podcastId);
    // (398b, Thomas 25 Nov) "Stop keeping": only downloads kept with "Keep"
    // (memory card list, Music/Videos list "kept.byHand"), never archive
    // copies or podcasts with an archive folder; the files stay where they are
    Q_INVOKABLE bool canStopKeeping(int episodeId) const;
    Q_INVOKABLE void stopKeeping(int episodeId);
    Q_INVOKABLE int stopKeepingPodcast(int podcastId);
    // For the confirmations: keep {count, move (phone files that go to the
    // Music folder)}; stop {count, played, cleanup (on for this podcast)};
    // episodeId 0 = all downloads of the podcast
    Q_INVOKABLE QVariantMap keepInfo(int podcastId, int episodeId, bool stop) const;
    // (217) Downloads not in the place their podcast's download location
    // asks for (after changing it): per podcast {podcastId, title, count,
    // bytes, toMusic}; podcastId > 0 = only that podcast. Kept files,
    // archived podcasts, running downloads and the episode in the player
    // are left out
    // (398) Also the memory card as source and target (copied in a worker,
    // see DownloadMover); more fields: target ("phone", "music", "card"),
    // sources, copyBytes, total, videosLeft, missingCard, tooBig, playing,
    // blocked ("", "moving", "otherMove", "downloading", "cardMissing",
    // "cardReadOnly", "cardOther"), free, reserve, enough, cardName
    Q_INVOKABLE QVariantList misplacedDownloads(int podcastId = 0);
    // (398) The same for one podcast (empty map: nothing to say)
    Q_INVOKABLE QVariantMap moveInfo(int podcastId);
    // (398) Free bytes on the phone (cheap, for the storage page)
    Q_INVOKABLE double phoneFreeBytes() const;
    // (398) Starts one job for these podcasts (one after the other); false
    // when another runs or nothing can be moved
    Q_INVOKABLE bool startMove(const QVariantList &podcastIds);
    Q_INVOKABLE void stopMove();
    Q_INVOKABLE bool podcastMoving(int podcastId) const;
    // (398) {running, podcasts, podcastId, podcastIndex, podcastCount, done, total, title, percent}
    QVariantMap moveStatus() const;
    // (398) A move of this podcast (<= 0: any) runs: says so, true
    bool moveBlocks(int podcastId);
    // (401b, reviews) The episode's file is being renamed on the card right
    // now (its path in the database is the old one): not playable for a moment
    Q_INVOKABLE bool moveHolds(int episodeId) const;
    // (374) The folder a podcast's downloads lie in (of its newest file that
    // is there), else the one new downloads go to - shown in the podcast's
    // settings, tapping copies it
    Q_INVOKABLE QString podcastFolderPath(int podcastId) const;
    // (401b) All folders a podcast's downloads lie in, newest file first:
    // [{path, count, earlier (in an earlier card folder)}]
    Q_INVOKABLE QVariantList podcastFolders(int podcastId) const;
    // (375) Playlist and cover for other players: written again now (the
    // switch was changed; podcastId <= 0 = all podcasts)
    Q_INVOKABLE void refreshFolderExtras(int podcastId);
    // (375) The podcast has or can have files outside the app's own folder
    // (Music folder, archive folder): the per-podcast switch is shown then
    Q_INVOKABLE bool podcastHasExternalFiles(int podcastId) const;
    // (376) Memory cards (and USB drives) of the last scan: [{id, name,
    // mountPoint, kind ("card", "usb", "other"), fileSystem, uuid, bytesTotal,
    // bytesFree, mounted (false: folder there, mount not visible in the
    // sandbox), readOnly, ready}]
    Q_INVOKABLE QVariantList removableCards() const;
    // (376) Scans again in the background (the settings page opens);
    // removableCardsChanged afterwards
    Q_INVOKABLE void checkRemovableCards();
    // (388, SD step 4) Podcasts whose files on the card are not (all) there:
    // list of maps (podcastId, title, missing, total, folderMissing); the
    // entries stay until the user chooses. Rescan looks for the files again
    // by name, Remove deletes the entries (never files). podcastId <= 0: all.
    Q_INVOKABLE QVariantList cardNotices() const;
    Q_INVOKABLE QVariantMap cardNoticeFor(int podcastId) const;
    // (389) For lists: a file on a memory card is never looked at by the GUI
    // thread. Returns false for a path that is not on a card; bytes is -1
    // when no scan has seen the file yet.
    bool cardFileBytes(const QString &path, qint64 episodeId, qint64 *bytes) const;
    // (391) A downloaded episode whose file lies on a memory card that is not there
    bool cardPathMissing(const EpisodeRow &e) const;
    // (393) "card", "music" or "phone" by the path alone (no stat); empty = no download
    QString storageOf(const EpisodeRow &e) const;
    // (393) The same, with the roots read once (a batch of rows: no query per row)
    QString storageOf(const EpisodeRow &e, const QString &archive, const QString &video) const;
    void placeRoots(QString *archive, QString *video) const;
    // (393) Per podcast the places its downloads lie in (bits: 1 phone, 2 music, 4 card)
    QHash<qint64, int> podcastPlaceMasks() const;
    // (393) More than one memory card known (then the name is shown)
    Q_INVOKABLE bool severalCards() const;
    // (391) How many downloads lie on a card that is not there (Downloads page notice)
    Q_INVOKABLE int episodesOnMissingCard() const;
    // (393) Of one podcast: downloads on a card that is not there
    Q_INVOKABLE int missingCardEpisodes(int podcastId) const;
    Q_INVOKABLE void verifyCardNow();
    // (392, SD step 6) The memory card of the downloads, for the pages:
    // {used, state ("none", "ok", "readOnly", "notReady", "missing", "other"),
    // id, name, bytesFree, bytesTotal, entries (downloads noted on the card),
    // newId, newName, newBytes (state "other": a different card is inserted,
    // card downloads are paused until decideNewCard)}
    Q_INVOKABLE QVariantMap cardChoice() const;
    // Dialog "Different memory card": the card inserted is used from now on;
    // removeOld also clears the download entries of the old card (files stay)
    Q_INVOKABLE void decideNewCard(bool removeOld);
    // (400) The folder of the downloads on the memory card, relative to the
    // card ("Podcasts" or the user's path of up to four folders)
    Q_INVOKABLE QString cardFolder() const;
    // Why it cannot be changed now ("" = it can): busyMove, busyDownloads,
    // cardMissing, cardOther, cardReadOnly, cardNotReady, cardNone
    Q_INVOKABLE QString cardFolderBlocked() const;
    // (407) The first inserted medium that is not recognized as a memory card
    // (kind "other"): {kind, device}, empty map when there is none
    Q_INVOKABLE QVariantMap unrecognizedMedium() const;
    // An input for it: {ok, error (empty, root, tooDeep, emptyPart, dot,
    // leadingDot, badChar, trailing, tooLong, unchanged, caseOnly, archive),
    // clean, path (full path on the chosen card, "" without it)}
    Q_INVOKABLE QVariantMap checkCardFolder(const QString &input) const;
    // Sets it when the input is valid and nothing blocks; false otherwise
    Q_INVOKABLE bool setCardFolder(const QString &input);
    // The relative path of a folder the picker chose, "" when it is not
    // below the chosen card (or is the card itself)
    Q_INVOKABLE QString cardRelativePath(const QString &folder) const;
    // (401b) The row "Folder on the memory card" is shown: from the settings
    // only (card as location globally or for a podcast, a card chosen), never
    // from the card's state
    Q_INVOKABLE bool cardFolderShown() const;
    // (392) Where the downloads lie: {summary: {phone|music|card: {count,
    // bytes}}, rows: [{podcastId, title, phoneCount, phoneBytes, musicCount,
    // musicBytes, cardCount, cardBytes}], kept (files marked as kept, not
    // listed), estimated (a card file without a measured size)}
    Q_INVOKABLE QVariantMap storageData();
    // (392) The same for one podcast, plus cardMissing / cardReadOnly
    Q_INVOKABLE QVariantMap podcastStorage(int podcastId);
    // (405) The file name "Rescan folder" looks for, as Sailcast would give it to
    // the newest episode ("2021-06-19 Title.mp3", date in UTC); empty without episodes
    Q_INVOKABLE QString exampleFileName(int podcastId);
    // (392) Location of a podcast: "phone", "music" or "card" (own, else global)
    Q_INVOKABLE QString locationOf(int podcastId) const;
    Q_INVOKABLE void setPodcastLocation(int podcastId, const QString &value);   // "" = as global
    Q_INVOKABLE void setDownloadLocation(const QString &value);                  // global
    // (392) "Rescan folder": files of the podcast's folders that match an
    // episode without a download are linked, entries without a file go
    Q_INVOKABLE void rescanFolder(int podcastId);
    // (392) Entries removed because the files are gone (phone, Music folder)
    Q_INVOKABLE QVariantList vanishedNotices() const;
    Q_INVOKABLE QVariantMap vanishedFor(int podcastId) const;
    Q_INVOKABLE void dismissVanished(int podcastId);    // <= 0: all
    // (392) The episode in the player is a file on a memory card
    Q_INVOKABLE bool cardEpisodeInPlayer() const;
    Q_INVOKABLE bool episodeOnCard(int episodeId) const;
    // (392) A different card is inserted and waits for the user's decision (cheap)
    Q_INVOKABLE bool cardDecisionPending() const;
    Q_INVOKABLE void rescanCardEntries(int podcastId);
    Q_INVOKABLE void removeMissingCardEntries(int podcastId);
    // (401g, Thomas 29 Nov) Downloads on a memory card that is neither inserted
    // nor the card downloads go to - a card that broke, was formatted or was
    // replaced with "Use this card from now on". Nothing else can remove them
    // ("Memory card not available - the download stays"). Only the entries,
    // never files; only when the user asks.
    Q_INVOKABLE int formerCardEntries() const;
    Q_INVOKABLE void removeFormerCardEntries();
    QList<EpisodeRow> formerCardRows() const;
    // (388) The played downloads on the card (the number is in downloadStats:
    // cardPlayed, cardPlayedBytes); a worker deletes them, then the empty
    // podcast folders below <card>/Podcasts. Only when the user asks.
    Q_INVOKABLE void deleteCardPlayed();
    // (376) Writes, syncs and removes a small test file on the card in a
    // worker thread; the answer comes as cardWriteTested
    Q_INVOKABLE void testCardWrite(const QString &cardId);
    // Moves them for these podcasts (398: = startMove, 1 when it started)
    Q_INVOKABLE int moveDownloads(const QVariantList &podcastIds);
    // (143) "Alle Folgen herunterladen": what is not downloaded yet -
    // {all, allBytes, allUnknown, unplayed, unplayedBytes, unplayedUnknown}
    // (bytes as declared in the feed; *Unknown = episodes without a size)
    Q_INVOKABLE QVariantMap downloadAllInfo(int podcastId) const;
    // Starts those downloads, newest first; returns how many
    Q_INVOKABLE int downloadAll(int podcastId, bool unplayedOnly);
    // (159) Episodes to choose from on "Folgen herunterladen": not downloaded,
    // not loading, in the podcast's order - {id, title, published (ms),
    // duration, size, played, section (season, else month/year)}
    Q_INVOKABLE QVariantList downloadCandidates(int podcastId) const;
    // Starts the downloads of these episodes; returns how many
    Q_INVOKABLE int downloadEpisodes(const QVariantList &episodeIds);
    // (167) "Mark as played …": the unplayed episodes of a podcast with
    // their group (as downloadCandidates), and marking a choice of them
    // (170) played: the played ones instead, for "mark as unplayed"
    Q_INVOKABLE QVariantList unplayedCandidates(int podcastId, bool played = false) const;
    Q_INVOKABLE int markEpisodesPlayed(const QVariantList &episodeIds);
    Q_INVOKABLE int markEpisodesUnplayed(const QVariantList &episodeIds);
    // (159) A group of a long podcast list (section as EpisodeListModel shows
    // it - season or month/year), also the episodes not loaded yet:
    // download what is not downloaded, add the unplayed to the end of the
    // playlist (in the podcast's order), mark all as played; how many
    Q_INVOKABLE int downloadSection(int podcastId, const QString &section);
    Q_INVOKABLE int queueSection(int podcastId, const QString &section);
    // (165) All unplayed episodes of a podcast to the end of the playlist,
    // oldest first (a short, finished series heard at once)
    Q_INVOKABLE int queuePodcast(int podcastId);
    // (248) How many queuePodcast / queueDownloaded would add (pulley text)
    Q_INVOKABLE int queuePodcastCount(int podcastId) const;
    Q_INVOKABLE int queueDownloadedCount() const;
    Q_INVOKABLE int markSectionPlayed(int podcastId, const QString &section);
    // Unplayed downloaded episodes not in the playlist to its end, oldest
    // first (121); returns the number
    Q_INVOKABLE int queueDownloaded();
    // Path of the downloaded file, empty if none (120: share the file)
    Q_INVOKABLE QString downloadPath(int episodeId);
    // (374) Removes the entries of downloads whose files are gone (moved or
    // deleted outside the app); the Downloads page calls it when it opens
    Q_INVOKABLE int reconcileDownloads();
    Q_INVOKABLE QString mimeType(int episodeId) const;
    Q_INVOKABLE bool isDownloading(int episodeId) const;
    Q_INVOKABLE qreal downloadProgress(int episodeId) const;
    // Running and waiting downloads: [{episodeId, title, podcastTitle,
    // imageUrl, progress, running}]
    Q_INVOKABLE QVariantList activeDownloads() const;
    // {count, bytes} of the downloaded files
    Q_INVOKABLE QVariantMap downloadStats() const;
    // (218) Number of downloaded episodes (playlist pulley)
    Q_INVOKABLE int downloadedCount() const;
    // Deletes the downloads of played episodes (days: last played more than
    // N days ago, -1: the setting "cleanup.days"); returns the number
    Q_INVOKABLE int cleanupDownloads(int days);
    // (398d) What the automatic clean-up does with the downloads right now
    // (page "Automatic clean-up") and with one download (episode page); the
    // same decisions as cleanup(), nothing is touched
    Q_INVOKABLE QVariantMap cleanupOverview() const;
    Q_INVOKABLE QVariantMap deletionInfo(int episodeId) const;
    // Connected through Wi-Fi (or Ethernet)? Unknown counts as "no".
    Q_INVOKABLE bool onWifi() const;
    // (390, SD step 5) The episode's download is on a memory card that is not
    // there (cardMissingFor), or a playback error of it may come from the card
    // (cardTrouble: the same, asked right at a playback error)
    Q_INVOKABLE bool cardMissingFor(int episodeId) const;
    // (1.6.1) The same judgement as the "cardMissing" of episode() for a row
    // already read (no database access; the car lists ask it per row)
    bool cardMissingForRow(const EpisodeRow &e) const;
    Q_INVOKABLE bool cardTrouble(int episodeId) const;
    // (390) "Save in Music" would move the file (else it is only marked)
    Q_INVOKABLE bool keepMovesFile(int episodeId) const;
    // (390, review) While the player closes for an action (Save in Music):
    // "delete right after listening" waits until the action ran
    Q_INVOKABLE void holdCleanup(bool hold);
    // False if the setting "downloads.wifiOnly" is on and there is no Wi-Fi
    Q_INVOKABLE bool downloadAllowed() const;

    // --- Playlist ---
    Q_INVOKABLE void queueAdd(int episodeId, bool next);
    // (277) Context menu "Play next" / "Add to end": explicit place; pinned
    // there with "Sorted: keep"
    Q_INVOKABLE void queueAddPlaced(int episodeId, bool next);
    // (277) Releases the pin of one episode (re-sorts with "Sorted: keep")
    Q_INVOKABLE void queueUnpin(int episodeId);
    Q_INVOKABLE void queueRemove(int episodeId);
    Q_INVOKABLE void queueMove(int episodeId, int newIndex);
    // Drag and drop: the shown order of the playlist (ids); episodes left out
    // (the one playing) stay in front
    // (275) movedId: the episode the user dragged - it becomes pinned
    Q_INVOKABLE void queueSetOrder(const QVariantList &episodeIds, int movedId = -1);
    // (275) Sorts the playlist once: "oldest", "newest", "shortest",
    // "lastDownloaded", "byPodcast" or "smartShuffle" (podcasts in turn,
    // the order within a podcast as set for it). The episode playing and
    // pinned episodes stay at their place. With keep, new episodes added
    // to the end later are put in the matching place (the choice is stored).
    Q_INVOKABLE void queueSort(const QString &mode, bool keep);
    // (276) The playlist button of the rows: to the end of the playlist or
    // next after the episode playing, as set in Settings → Playback
    // ("playlist.addTo": "end" = default, "next"). With "Sorted: keep" on the
    // sorting decides the place (the explicit "Play next" of the context
    // menu stays explicit).
    Q_INVOKABLE void queueAddDefault(int episodeId);
    Q_INVOKABLE void queueAddDefaultOtherDownload(int episodeId);   // (334)
    Q_INVOKABLE bool isPinned(int episodeId) const;
    // (286) Put into the playlist by Auto-Add (symbol at the handle)
    Q_INVOKABLE bool isAutoAdded(int episodeId) const;
    Q_INVOKABLE int pinnedCount() const;
    Q_INVOKABLE void queueClearPins();
    Q_INVOKABLE void queueClear();
    Q_INVOKABLE bool isQueued(int episodeId) const;
    // Removes the finished episode from the playlist and returns the next
    // one, -1 if the playlist is empty
    Q_INVOKABLE int queueNext(int finishedEpisodeId);
    // "Next" on the cover and the lock screen after the last chapter: the
    // first playlist episode other than the current one, else the most
    // recently played episode in progress; -1 if there is none
    Q_INVOKABLE int nextEpisode(int currentEpisodeId) const;
    // (167) The next playlist episodes after the current one (at most
    // count) - "Up next" in the expanded player bar
    Q_INVOKABLE QVariantList upNext(int currentEpisodeId, int count) const;
    // (275) "After an episode outside the playlist: play the next episode of
    // this podcast": the next unplayed episode after the finished one in the
    // podcast's own order (oldest or newest first, as set for it); -1 if
    // there is none
    Q_INVOKABLE int nextEpisodeOfPodcast(int finishedEpisodeId) const;
    // Number of episodes in progress, without the given one (the current)
    Q_INVOKABLE int inProgressCount(int excludeEpisodeId) const;

    // --- Archive ---
    // Archives all episodes of the podcast (see Archiver); one at a time
    Q_INVOKABLE void archivePodcast(int podcastId);
    Q_INVOKABLE void cancelArchive();
    // (431) Progress of the running archive copy: step (1 feed, 2 cover,
    // 3 episodes, 4 episodes.json; 0 = none), total, done, failed
    Q_INVOKABLE QVariantMap archiveProgress() const;
    // "Archived": no more feed updates
    Q_INVOKABLE void setArchived(int podcastId, bool archived);
    // Leave a podcast out of "update all" (manual update only, 44)
    Q_INVOKABLE void setManualUpdate(int podcastId, bool manual);
    // Own name of a podcast, empty = the feed's title (112)
    Q_INVOKABLE void setPodcastTitle(int podcastId, const QString &title);
    // The podcast page was opened: its "new episodes since you last looked"
    // marker goes away (50)
    Q_INVOKABLE void markPodcastSeen(int podcastId);
    // Cover addresses of all podcasts - fetched into the image cache in the
    // background after the start-up update (51)
    Q_INVOKABLE QStringList coverUrls() const;
    // Forgets which first-use hints were shown (settings "hint.*", 52)
    Q_INVOKABLE void resetHints();

    // --- Bookmarks (47): places in an episode, optional note, local only ---
    // [{bookmarkId, episodeId, position, note, created, episodeTitle,
    // podcastTitle, imageUrl}] - of one episode by position, with 0 all
    // (newest first)
    Q_INVOKABLE QVariantList bookmarks(int episodeId = 0) const;
    // (412) The whole note of a bookmark (lists have the first 300 characters)
    Q_INVOKABLE QString bookmarkNote(int bookmarkId) const;
    // Global search (85) on "Search / add podcast", in the own data:
    // {podcasts: [{podcastId, title, author, coverUrl}] (title/author),
    //  episodes: [{episodeId, title, podcastTitle, imageUrl, published,
    //  duration, played, position}] (titles, newest first),
    //  bookmarks: [as bookmarks()] (name, note, episode title)} -
    // at most 5 / 20 / 5, show notes are not searched
    // (236) inDescriptions: also episodes whose description contains the
    // term ("described", each with an "excerpt" around it)
    Q_INVOKABLE QVariantMap searchLocal(const QString &term, bool inDescriptions = false) const;
    Q_INVOKABLE int addBookmark(int episodeId, int seconds);
    Q_INVOKABLE void setBookmarkNote(int bookmarkId, const QString &note);
    // Name and note at once (50)
    Q_INVOKABLE void editBookmark(int bookmarkId, const QString &title, const QString &note);
    Q_INVOKABLE void removeBookmark(int bookmarkId);
    int bookmarkCount() const;

    // --- Folders (45): one folder per podcast, local only (the sync has no
    // folders) ---
    // [{folderId, name, manualUpdate, podcastCount}] by order
    Q_INVOKABLE QVariantList folders() const;
    // (435) The copy of another app's database is still there (the file search needs it)
    Q_INVOKABLE bool importDbPresent(const QString &path) const;
    Q_INVOKABLE int createFolder(const QString &name);    // existing id for an existing name
    Q_INVOKABLE void renameFolder(int folderId, const QString &name);
    Q_INVOKABLE void moveFolder(int folderId, int step);
    Q_INVOKABLE void setFolderManualUpdate(int folderId, bool manual);
    Q_INVOKABLE bool folderManualUpdate(int folderId) const;
    // Deletes the folder; its podcasts go to "Other podcasts". To delete
    // them too, QML unsubscribes podcastIdsInFolder() first (feed secrets)
    Q_INVOKABLE void deleteFolder(int folderId);
    Q_INVOKABLE QVariantList podcastIdsInFolder(int folderId) const;
    // (212) Per-podcast choice "podcast.<id>.<name>" on the settings page:
    // {on, total} - subscribed podcasts whose own value is onValue, or
    // empty while the global choice is on
    Q_INVOKABLE QVariantMap podcastChoice(const QString &name, const QString &onValue, bool globalOn) const;
    // (213) The ids of those podcasts (e.g. the ones downloading into Music)
    Q_INVOKABLE QVariantList podcastIdsWithChoice(const QString &name, const QString &onValue, bool globalOn) const;
    Q_INVOKABLE void setPodcastFolder(int podcastId, int folderId);
    Q_INVOKABLE void markFolderPlayed(int folderId);
    // The older unplayed episodes of the episode's podcast (53)
    Q_INVOKABLE void markOlderPlayed(int episodeId);
    QString otherFolderName() const;
    // The archive folder in use and the default (~/Music/Podcasts)
    Q_INVOKABLE QString archiveDirectory() const;
    Q_INVOKABLE QString defaultArchiveDirectory() const;
    // (416) The archive folder is not the Music folder of the downloads
    Q_INVOKABLE bool archiveSeparate() const;
    // (416) The archive folder lies on a memory card
    Q_INVOKABLE bool archiveOnCard() const;
    // (416) Where "Music folder" downloads of the podcast go, short
    // ("Music/Podcasts/<folder>"); the name is only looked at, never saved
    Q_INVOKABLE QString musicFolderOf(int podcastId) const;
    // Empty: back to the default. Returns false (and shows a message) if
    // the folder cannot be created or written.
    Q_INVOKABLE bool setArchiveDirectory(const QString &path);
    // Podcast folders in the archive folder (with episodes.json):
    // [{path, title, episodes, subscribed}]
    Q_INVOKABLE QVariantList archiveFolders() const;
    Q_INVOKABLE void importArchiveFolder(const QString &path);

    // --- Settings ---
    Q_INVOKABLE QString setting(const QString &key, const QString &defaultValue = QString()) const;
    Q_INVOKABLE void setSetting(const QString &key, const QString &value);
    // Address or message with tokens hidden (UrlMask) - for display
    Q_INVOKABLE QString maskUrl(const QString &text) const;
    // Link to share an episode (83): {url, title} - the episode's web page,
    // else the podcast's website, else the media address if it carries no
    // token; empty url if there is nothing that can be shared. seconds > 0
    // adds the position as "#t=h:mm:ss" (Podlove/media fragment) and to
    // the title.
    Q_INVOKABLE QVariantMap shareLink(int episodeId, int seconds = 0) const;

    // --- Import and export ---
    // folderId (45): folder for the podcasts that the file puts in no
    // folder (0 = "Other podcasts"); folders named in the file are used
    // (168) markOlder: after the first update of the added podcasts all but
    // the newest episode of each is marked as played (setting
    // "import.markOlder" holds the podcasts still waiting for their episodes)
    Q_INVOKABLE void importOpml(const QString &path, int folderId = 0, bool markOlder = false);
    // (440) An OPML file opened from outside (file manager, sharing menu): what is in it,
    // for the question before the import. {ok, name, error, total, added, folders}
    Q_INVOKABLE QVariantMap opmlInfo(const QString &path) const;
    // Database of gpodder-sailfish (copied to a readable place first)
    Q_INVOKABLE bool importGpodder(const QString &path);   // (422) true = imported
    // (419) The downloaded files of gPodder: what the folder holds (nothing is
    // changed), and the copy (or, on the same file system, the move) of them
    // to the places of the podcasts. gpodderDb: the copied database again
    Q_INVOKABLE QVariantMap gpodderFilesReport(const QString &gpodderDb, const QString &baseFolder);
    Q_INVOKABLE bool gpodderFilesStart(const QString &gpodderDb, const QString &baseFolder, const QString &mode,
                                       const QVariantList &podcastIds = QVariantList());
    // (434) Import from another app: "gpodder", "podcatcher" or "podqast". The database file
    // is checked by its content first (the wrong app's file: a clear message). Result:
    // ok, error, app (the app the file belongs to)
    Q_INVOKABLE QVariantMap importApp(const QString &app, const QString &path);
    Q_INVOKABLE QVariantMap appImportInfo(const QString &app) const;
    // (434) The downloads of Podcatcher / PodQast: where their database says, else in
    // baseFolder (copied there: Sailjail). The map as gpodderFilesReport, plus podcasts,
    // leave*, duplicates*
    // podcastIds: the figures for these only (the list "podcasts" always has all)
    Q_INVOKABLE QVariantMap appFilesReport(const QString &app, const QString &baseFolder,
                                           const QVariantList &podcastIds = QVariantList());
    // mode "leave", "copy" or "move"; podcastIds: only these (empty = all)
    Q_INVOKABLE bool appFilesStart(const QString &app, const QString &baseFolder, const QString &mode,
                                   const QVariantList &podcastIds = QVariantList());
    // (434) Originals of files that are in Sailcast already, with the same size: deleted
    // (never the file Sailcast uses). Returns how many went.
    Q_INVOKABLE int appFilesDeleteOriginals(const QString &app, const QString &baseFolder);
    // (421) Looks for gPodder's files in Downloads, Music, Videos, on the
    // cards and in extraFolder (chosen by hand; may be empty): in a worker,
    // then one report per place (gpodderSearch.locations)
    Q_INVOKABLE void gpodderFilesSearch(const QString &gpodderDb, const QString &extraFolder);
    QVariantMap gpodderSearch() const { return m_gpodderSearch; }
    Q_INVOKABLE void onGpodderBasesFound(int serial, const QStringList &bases);
    void gpodderSearchStep(int serial);     // (431) one place per pass of the event loop
    void gpodderSearchFinish();
    // (422) Podcast folders without episode files. scanEmptyFolders() looks
    // at the first level of Sailcast's download folder, Music/Podcasts,
    // Videos/Podcasts, the archive folder (when it is the default one or
    // named "Podcasts") and the podcasts folder on the card, in a worker;
    // clean = true also removes the completely empty ones (and, on the
    // phone, those with only Sailcast's own playlist/cover). The result
    // (emptyFolders): done, archiveEntries (names of folders with only
    // episodes.json), otherFolders (no files, but other files: they stay),
    // removed. Not while a move or a download runs.
    Q_INVOKABLE void scanEmptyFolders(bool clean);
    QVariantMap emptyFolders() const { return m_emptyFolders; }
    // Removes the archive entries without files (after the countdown);
    // returns how many folders went
    Q_INVOKABLE int deleteArchiveEntries();
    Q_INVOKABLE void onEmptyFoldersScanned(int serial, const QVariantMap &result);
    // (422) The same once a day (after the start and then every 24 hours)
    void dailyEmptyFolders();
    // (422) gPodder import: the result of the last one (podcasts, episodes,
    // played, inProgress, at = seconds since the epoch; empty = never)
    Q_INVOKABLE QVariantMap gpodderImportInfo() const;
    // Replaces the app database with a copy (e.g. a backup, or the
    // desktop tool's database)
    // keepFolders (93): a backup of this phone - its archive and download
    // folders stay valid (a database from another device resets them)
    Q_INVOKABLE void importDatabase(const QString &path, bool keepFolders = false);
    // Write to Downloads; return the path, empty on error (with a message)
    // folderIds (45): only these folders (0 = "Other podcasts"); empty = all
    Q_INVOKABLE QString exportOpml(const QVariantList &folderIds = QVariantList());
    // (294) One web page of the subscriptions (folders, covers, last episodes
    // with chapters and bookmarks, links, OPML inside); to Downloads.
    // Feeds with a login or a key in the address are left out. With chapters
    // the missing ones are loaded first (progress, cancel = write what is
    // there). options: descriptions, episodes, chapters, bookmarks, statistics
    // (348) excluded: podcast ids left out of the page (setting htmlExport.excluded)
    Q_INVOKABLE QVariantMap htmlExportPreview(const QVariantList &folderIds = QVariantList(),
                                              const QVariantList &excluded = QVariantList()) const;
    // (348) The podcasts of the chosen folders that can go into the page
    // (not private, not provisional): {podcastId, title, coverUrl}
    Q_INVOKABLE QVariantList htmlExportPodcasts(const QVariantList &folderIds) const;
    Q_INVOKABLE void startHtmlExport(const QVariantList &folderIds, const QVariantMap &options);
    Q_INVOKABLE void cancelHtmlExport();
    // (434) "Share …" of one podcast: its own web page / OPML file in Downloads (name with the
    // podcast); the page is built like the big one (htmlExportFinished says when). false: not
    // possible (a feed with a login or a key, or not subscribed)
    // (436) replace: an existing file of the same name is overwritten, else
    // the new file gets "-2", "-3" … (exportFileInfo says whether it exists)
    Q_INVOKABLE bool startHtmlExportPodcast(int podcastId, bool replace = false);
    Q_INVOKABLE QString exportPodcastOpml(int podcastId, bool replace = false);
    Q_INVOKABLE bool podcastIsPrivate(int podcastId) const;   // login or personal link
    // (436) "Share …" of a folder: its web page (only this folder, open) and
    // an OPML file of its podcasts; feeds with a login or a key stay out.
    // folderShareInfo: {name, podcasts, private}
    Q_INVOKABLE QVariantMap folderShareInfo(int folderId) const;
    Q_INVOKABLE bool startHtmlExportFolder(int folderId, bool replace = false);
    Q_INVOKABLE QString exportFolderOpml(int folderId, bool replace = false);
    // (436) The file an export writes, before it starts: kind "html" (Share
    // my podcasts), "podcastHtml", "podcastOpml", "folderHtml", "folderOpml";
    // {name, exists, newName} (newName: the name with "-2", "-3" …)
    Q_INVOKABLE QVariantMap exportFileInfo(const QString &kind, int id) const;
    // (436) Sharing bookmarks as text: {subject, text}; the link only where
    // shareLink gives one (never a private feed's address)
    Q_INVOKABLE QVariantMap bookmarkShareText(int bookmarkId) const;
    Q_INVOKABLE QVariantMap episodeBookmarksShareText(int episodeId) const;
    Q_INVOKABLE QString exportDatabase();

    // --- Automatic database backup (83) ---
    // Setting "backup.days": 0 = off, 1 = daily, 7 = weekly (default).
    // Copies go to Downloads/Sailcast-Backups (Sailjail allows writing
    // there), named sailcast-YYYY-MM-DD.db; the newest 5 are kept.
    Q_INVOKABLE QString backupDirectory() const;
    // Backs up now; returns the path, empty on error (with a message).
    // With a Nextcloud sync account and "backup.nextcloud" (default on) the
    // copy also goes to the Nextcloud folder "Sailcast-Backups" (WebDAV,
    // newest 5 kept); password: the sync password (else the one of the
    // last sync). Manual backups report the upload with a message.
    Q_INVOKABLE QString backupNow(const QString &password = QString());
    // Time of the last local / Nextcloud backup (ms, 0 = never)
    Q_INVOKABLE double lastBackup() const;
    Q_INVOKABLE double lastNextcloudBackup() const;
    Q_INVOKABLE bool nextcloudBackupPossible() const;

    // --- Restore (93) ---
    // Local backups, newest first: [{path, name, modified (ms), size}];
    // the copy made before the last restore is {undo: true}
    Q_INVOKABLE QVariantList localBackups() const;
    // Nextcloud backups -> nextcloudBackupsListed(ok, [{name, modified, size}], error)
    Q_INVOKABLE void listNextcloudBackups(const QString &password = QString());
    // Downloads one into the backup folder -> nextcloudBackupFetched(ok, path, error)
    Q_INVOKABLE void fetchNextcloudBackup(const QString &name, const QString &password = QString());
    // Replaces the database with a backup; the current state is copied to
    // "before-restore.db" first (offered as "before the last restore")
    Q_INVOKABLE bool restoreBackup(const QString &path);

signals:
    // (385) A subscription is in (its first update is done): title for the message "<title> subscribed · Open"
    void subscribedMessage(int podcastId, const QString &title);
    void failedPodcastsChanged();   // (355)
    void removableCardsChanged();   // (376) a card was mounted or unmounted
    void cardNoticesChanged();      // (388) files missing on the card: the list changed
    void vanishedChanged();         // (392) entries removed because files are gone: the list changed
    // (392) A different memory card was inserted and card downloads are paused
    void newCardInserted(const QString &oldName, const QString &newName);
    // (392) A card download was asked for while the new card is undecided
    void cardDecisionNeeded();
    // (389) New notice(s): the window shows a banner that opens the Downloads page
    void cardNoticeAppeared(int podcasts, const QString &title, int missing, bool folderGone);
    // (376) result: ok, missing, readOnly, noSpace, notRemoved, failed
    void cardWriteTested(const QString &cardId, const QString &result);
    void logEnabledChanged();       // (372)
    void htmlExportProgress(int done, int total);
    // building the page after the chapters (slices, no cancel)
    void htmlExportBuilding(int done, int total);
    // path empty = failed; cancelled = written with what was loaded
    void htmlExportFinished(const QString &path, bool cancelled);
    void updatingChanged();
    void removingChanged();         // (391)
    void podcastRemoved(int podcastId);    // (391) the podcast is really gone (secrets of its feed can go)
    void syncingChanged();
    void settingsChanged();
    void appUpdateChanged();
    void appUpdateProgressChanged();
    void dataChanged();
    void showHiddenEpisodesChanged();
    // (390b) dataChanged, merged: once at most 150 ms after the first change
    // of a burst - for the pages' own counts (the list models keep dataChanged)
    void dataSettled();
    void episodeChanged(int episodeId);
    // (320) Marked as played / states from the sync: the player checks its episode
    void listenStateChanged();
    void queueChanged();
    // The running/waiting downloads changed (started, finished, cancelled)
    void downloadsChanged();
    void archivingChanged();
    void archiveProgressChanged();     // (431) step or counts of the archive copy
    void downloadProgressChanged(int episodeId, qreal progress);
    void downloadFinished(int episodeId, bool ok);
    // A feed update of this podcast is done (ok = false: it failed)
    void podcastRefreshed(int podcastId, bool ok);
    void searchFinished(const QString &term, const QVariantList &results);
    void searchFailed(const QString &term, const QString &error);
    void forYouReady(const QVariantList &items);
    void forYouStarted();
    void trendingReady(const QString &language, const QVariantList &items);
    void categoryReady(const QString &category, const QVariantList &items);
    void interestsChanged();
    void suggestionHidden(const QString &url);
    // known: fyyd knows the podcast (else items is empty for that reason)
    void similarReady(const QString &feedUrl, const QVariantList &items, bool known);
    void similarFailed(const QString &error);
    // (147) see listenWithoutSubscribing
    void previewReady(int podcastId, int episodeId);
    void newReady(const QString &language, const QVariantList &items);
    void newFailed(const QString &language, const QString &error);
    void newPodcastReady(const QString &key, const QVariantMap &podcast);
    void previewFailed(const QString &error);
    // Result of checkFeed()
    void feedChecked(const QVariantMap &result);
    // Short text for the message banner
    void message(const QString &text);
    // (398) "Move downloads": progress, and the end (banner text, first podcast)
    void moveStatusChanged();
    void gpodderSearchChanged();
    void emptyFoldersChanged();     // (422)
    void moveFinished(const QString &text, int podcastId);
    // (320) A podcast went by the sync: its login password in the secret store goes with it
    void podcastForgotten(int podcastId);
    void browserLoginActiveChanged();
    void devicesListed(const QVariantList &devices);
    void devicesFailed(const QString &error);
    void devicesSynchronized();
    void nextcloudBackupsListed(bool ok, const QVariantList &backups, const QString &error);
    void nextcloudBackupFetched(bool ok, const QString &path, const QString &error);
    // Bookmarks of an episode changed (47); 0 = several
    void bookmarksChanged(int episodeId);
    void browserLoginUrl(const QString &url);
    void browserLoginFinished(const QString &server, const QString &user, const QString &appPassword);
    void browserLoginFailed(const QString &error);

private slots:
    // (377) The first scan is done or a card appeared: remember UUIDs, look at files
    void onCardsReady();
    // (388) The card is back: what was due anyway is done once
    void cardCatchUp();
    void catchUpNextPodcast();
    // (398c) Archive copy or kept by hand? Looked up once in a worker
    void startKeepMigration();
    void onKeepMigrated(const QVariantList &results);

private:
    QString logHeader() const;     // (354)
    void emitMessage(const QString &text);
    void bookmarkArchiveChanged(qint64 episodeId);
    QVariantList bookmarkMaps(int episodeId, bool fullNotes) const;
    void openDatabase();
    QString databasePath() const;
    QString archiveRoot() const;
    // (416, Thomas 5 Dec) ~/Music/Podcasts: the download location "Music
    // folder", always (the archive folder holds the permanent copies only)
    QString musicRoot() const { return m_musicRootPath; }
    // (245) ~/Videos/Podcasts: video files of "Downloads in Music" / "Save in Music"
    QString videoRoot() const;
    // The folder "Keep" puts a file in (archive root; Videos for videos)
    QString mediaRootFor(const EpisodeRow &e) const;
    // (416) The folder "Music folder" downloads go to (Music root; Videos for videos)
    QString musicMediaRootFor(const EpisodeRow &e) const;
    // (416) Music root, archive root on the phone or Videos: the place "music"
    bool inMusicPlace(const QString &path, const QString &archive) const;
    // (248) Duplicate subscriptions
    void mergeDuplicate(qint64 from, qint64 into);
    void mergeCaseDuplicates();
    bool ensureMergeBackup();
    bool isKept(const EpisodeRow &e) const;
    void forgetPendingPlaylistDownload(int episodeId);
    QStringList oldArchiveRoots() const;
    // (366, forum 19 Nov) After deleting downloads: the folders they were in
    // go when they are empty now - never a root folder (downloads, archive,
    // Videos) and nothing outside them; QDir::rmdir only removes empty ones
    void removeEmptyFolders(const QSet<QString> &folders);
    void emitUpdateSummary();
    bool storageAllows(qint64 bytes, bool quiet);
    // (380, SD step 3) The same for the place `path` is on (empty: the phone);
    // a memory card gets its own message
    bool storageAllowsAt(qint64 bytes, bool quiet, const QString &path);
    // (380) Room for all these episodes at once, by where each podcast loads to
    bool storageAllowsFor(const QList<EpisodeRow> &episodes, bool quiet);
    void saveResumable();
    void forgetResumable(int episodeId);
    void resumeDownloads();
    QList<EpisodeRow> updateEpisodes(qint64 podcastId, int newEpisodes) const;
    // (244) The video version of an episode to play: its podcast prefers
    // video ("podcast.<id>.version" = "video") and the feed offers one
    ParsedAlternate videoAlternate(const EpisodeRow &e) const;
    bool podcastInMusic(qint64 podcastId) const;
    // (380, SD step 3) Where a podcast's downloads go: "phone", "music" or
    // "card" - setting podcast.<id>.location, else podcast.<id>.inMusic, else
    // downloads.location, else downloads.inMusic (hidden settings until the
    // choice comes to the settings page, step 6)
    QString podcastLocation(qint64 podcastId) const;
    // (380) The memory card downloads go to: setting downloads.cardId, else the
    // only memory card there now (then remembered), else the only one known;
    // empty with a message text in `error`
    QString downloadCardId(QString *error);
    // (392) The card id the entries lie on when downloads.cardId is not set
    // yet (the card with most entries); sets it and its label
    QString migrateCardId();
    // (392) Another memory card is inserted while the chosen one is not
    bool newCardPending() const;
    void cardMessage(const QString &error);     // (392) emitMessage, or the new-card dialog
    // (392, review) Episodes kept on the memory card ("cards.kept")
    const QSet<qint64> &cardKept() const;
    void setCardKept(qint64 episodeId, bool kept);
    // (398b) Downloads in the Music/Videos folder kept with "Keep"
    const QSet<qint64> &keptByHand() const;
    void setKeptByHand(qint64 episodeId, bool kept, bool save = true);
    void saveKeptByHand();
    const QSet<qint64> &keptInPlace() const;            // (434)
    void setKeptInPlace(qint64 episodeId, bool kept, bool save = true);
    void saveKeptInPlace();
    mutable QSet<qint64> m_keptInPlaceIds;     // (434) files of another app left where they lie
    mutable bool m_keptInPlaceLoaded = false;
    bool m_keptInPlaceDirty = false;
    mutable QSet<qint64> m_keptByHandIds;
    mutable bool m_keptByHandLoaded = false;
    bool m_keptByHandDirty = false;
    bool canStopKeepingRow(const EpisodeRow &e) const;
    bool stopKeepingRow(const EpisodeRow &e);
    // (398c) 0 = not kept, 1 = kept by hand, 2 = archive copy, 3 = not
    // checked yet (the migration waits for a memory card)
    enum KeptKind { NotKept = 0, KeptByHandKind = 1, ArchiveCopyKind = 2, UncheckedKind = 3 };
    int keptKind(const EpisodeRow &e) const;
    bool keepMigrated() const;
    void markArchiveCopy(qint64 podcastId);
    QThreadPool m_keepPool;
    bool m_keepMigrating = false;
    void markCardKept(const EpisodeRow &e);
    mutable QSet<qint64> m_cardKeptIds;
    mutable bool m_cardKeptLoaded = false;
    QString m_announcedCard;
    // (392) "phone", "music", "videos" or "card" - by the path alone
    QString storagePlace(const QString &path) const;
    QVariantMap cardStateMap() const;        // (393) state of the chosen card, scan only
    QString chosenCardMount() const;         // (400) mount of the chosen card when usable
    // (380) The mount folder of that card when it is there as the known card
    // and writable, else empty with a message text in `error`
    QString downloadCardRoot(QString *error);
    // (380) The file of an episode on the memory card, or empty + error
    QString cardTarget(const EpisodeRow &episode, QString *error);
    // (380) download() that tells whether the download started
    bool startDownload(int episodeId);
    // (384) The card for a whole batch: one message and no loop when it is missing
    bool cardReadyForBatch(qint64 podcastId);
    void finishBatchStart();
    // (385) Many ends at once (cancel all): one save and one signal after them
    void scheduleResumableSave();
    void scheduleDownloadsChanged();
    bool m_resumableSavePending = false;
    bool m_resumableMerged = false;     // (431) the stored list was taken into m_resumable
    bool m_downloadsChangedPending = false;
    bool m_cleanupHeld = false;              // (390) holdCleanup
    bool m_cleanupDue = false;
    QTimer *m_holdTimer = nullptr;           // (391) safety: a hold never lasts longer than 10 minutes

    // (391) Unsubscribe in slices (BACKGROUND-WORK-DESIGN section 6)
    struct RemovalJob {
        bool active = false;
        int podcastId = 0;
        QString title;
        QList<CardEntry> cardEntries;
        int slices = 0;
        int episodes = 0;
        int limit = 40;
        qint64 totalMs = 0;
        qint64 maxMs = 0;
        bool resumed = false;
        QElapsedTimer wall;
    };
    RemovalJob m_removal;
    QList<int> m_removalWaiting;             // unsubscribes asked for while one runs
    int m_removalStarting = 0;               // (415) waiting unsubscribes that start in 50 ms (taken from the list already)
    QTimer *m_removalTimer = nullptr;
    void startRemoval(int podcastId, bool resumed);
    void removalSlice();
    void finishRemoval();
    void resumeRemoval();
    void startNextWaiting();
    // (415) A restore (import, backup) works on ids of the old database: not
    // while an unsubscribe runs or waits (also the 50 ms between two), nor
    // while a move or its after-work (playlist/cover per podcast) is pending
    bool removalOrMoveBusy() const;
    void abortRemoval(const QString &error);
    void queueBatchStart(const QList<int> &ids, bool spaceChecked);
    void startBatchRound();
    // (398) "Move downloads": the plan per podcast (see movePlans)
    struct MovePlan {
        qint64 podcastId = 0;
        QString title;
        QString target;             // "phone", "music", "card"
        QList<MoveItem> items;
        int count = 0;              // files to move (also when blocked)
        qint64 bytes = 0;
        qint64 copyBytes = 0;       // the part that is copied (needs room at the target)
        int total = 0;              // downloads of the podcast that are not kept
        int videos = 0;             // video files not moved (to or from the card)
        int videoCount = 0;         // video files among those moved (Videos folder)
        int missingCard = 0;        // on a card that is not there: skipped
        int tooBig = 0;             // over 4 GB for a FAT32 card: they stay
        int playing = 0;            // in the player or downloading: they stay
        QString playingTitle;       // (401c) the episode in the player, for the dialogs and the banner
        int kept = 0;               // (398b) kept ones not at the target: they stay (never moved)
        int cardRenames = 0;        // (401b) of count: renamed within the card (earlier card folder)
        bool sourceReadOnly = false;
        bool musicCardMissing = false;   // the Music folder is on a card that is not usable
        QStringList sources;        // "phone", "music", "card"
        QString blocked;            // "", "moving", "otherMove", "downloading", "cardMissing", "cardReadOnly", "cardOther"
        qint64 free = -1;           // at the target
        qint64 reserve = 0;
        QString cardName;
    };
    QList<MovePlan> movePlans(qint64 podcastId);
    QVariantMap planMap(const MovePlan &plan) const;
    int decideMove(const MoveItem &item, QString *finalTarget, bool check);
    // (419) gPodder files: the items of the mover for the files found
    struct GpodderFilesPlan {
        QList<MoveItem> items;
        QList<qint64> keep;         // episodes gPodder had marked "keep"
        QList<qint64> played;       // (424) the other played ones: kept too when "Keep played ones" is on
        QSet<qint64> podcasts;
        qint64 bytes = 0;           // of the items
        bool canMove = true;        // (434) there is something to move (per file since 434)
        int copiedInstead = 0;      // (434) of a move: files copied (a link, cut off, read-only card)
        int notFit = 0;             // left out: no room at the target
        qint64 notFitBytes = 0;     // (434) their size
        int cardUnavailable = 0;    // left out: a card is not there / not usable
        int tooBig = 0;             // left out: 4 GB or more for a FAT32 card
        int skipped = 0;            // left out: videos for a card, no target, onto itself
        qint64 freePhone = -1;
        qint64 freeCard = -1;
    };
    GpodderFilesPlan gpodderFilesPlan(const GpodderFilesReport &report, bool move);
    QVariantMap gpodderReportMap(const GpodderFilesReport &report);
    // (434) Shared by the three imports: the files of some podcasts only (empty = all), the
    // report of an app, "Leave where they are", the start of a copy or move
    static GpodderFilesReport onlyPodcasts(const GpodderFilesReport &report, const QVariantList &podcastIds);
    GpodderFilesReport filesReportOf(const QString &app, const QString &base);
    int leaveInPlace(const GpodderFilesReport &report, int *failed);
    bool startTakeOver(const GpodderFilesReport &report, bool move, const QString &app);
    QString gpodderPlaceName(const QString &folder) const;
    void keepImported();
    void onMoveFinished(const MoveSummary &summary);
    void onMoveTail();
    void flushMoveTail();
    // (408) Playlists and covers of the podcasts the folder timer found: one
    // podcast per step, the page stays usable in between
    void queueExtras(const QList<qint64> &ids);
    void onExtrasStep();
    void flushExtrasSteps();
    // (401b) Where a card file lies: "current" (the card folder), "earlier"
    // (an earlier card folder), "other" (elsewhere on a card), "" (not on a card)
    QString cardFolderOf(const QString &path) const;
    // (401b) The episode of a card rename between check and commit (its file
    // has the new name, the database the old one): not deleted meanwhile
    qint64 m_moveHeld = 0;
    // (401b) Folder timer during a move: run once the move is over
    bool m_foldersAfterMove = false;
    // (401c) The work after a move in steps (onMoveTail)
    QTimer *m_moveTailTimer = nullptr;
    QList<qint64> m_tailPodcasts;
    QSet<QString> m_tailPhoneFolders;
    QStringList m_tailCardFolders;
    qint64 m_tailMs = 0;
    int m_tailCount = 0;
    int m_rescanPhoneChanged = 0;       // (401e) what the phone/Music part of "Rescan folder" changed (for the card's message)
    DownloadMover *m_mover = nullptr;
    QStringList m_moveTargets;
    int m_moveSkippedAtStart = 0;
    bool m_moveImport = false;          // (419) the running job takes over gPodder files
    QVariantMap m_gpodderSearch;        // (421) running, error, locations, notFound ...
    int m_gpodderSearchSerial = 0;
    QString m_gpodderSearchDb;
    QString m_gpodderSearchExtra;
    QStringList m_gpodderSearchRoots;
    QStringList m_gpodderSearchMounts;
    std::atomic<bool> m_gpodderCancel{false};   // (421) set when closing
    std::atomic<bool> m_emptyCancel{false};     // (431) the same for the job that looks into the empty folders
    QThreadPool m_gpodderPool;
    struct GpodderScanState;
    QSharedPointer<GpodderScanState> m_gpodderScan;     // (431) the places of a search in progress
    QVariantMap m_emptyFolders;         // (422) done, archiveEntries, otherFolders, removed
    int m_emptyScanSerial = 0;
    bool m_emptyScanRunning = false;
    bool m_emptyScanClean = false;
    bool m_emptyJobClean = false;
    QStringList m_emptyArchivePhone;    // (422) archive entries without files
    QStringList m_emptyArchiveCard;
    QThreadPool m_folderPool;
    QList<qint64> m_importKeep;         // (419) "keep" of gPodder, done after the job
    bool m_quietMessages = false;
    int m_importKeepFailed = 0;         // (419) kept files that could not be kept
    QString m_moveSkippedTitle;     // (401c) the one in the player, named in the banner
    QList<EpisodeRow> deletableDownloadRows(int podcastId) const;
    QStringList categoryLabelsIn(const QStringList &categories, const QList<FyydCategory> &tree) const;
    void reloadQueue();
    void autoDownload(qint64 podcastId, int newEpisodes);
    void onArchiveFinished(const ArchiveResult &result);
    // episodes.json of archived podcasts is written again some time after
    // their listening state changed (and when the app closes)
    void archiveStateChanged(int episodeId);
    void flushArchiveMetadata(qint64 podcastId);
    void writeArchiveMetadata();
    // (378) Measurement: the UI-thread watchdog and the timing lines
    void startTiming();
    // (378) true: "no archive folder" (logged once per podcast and run)
    bool logMetadataError(qint64 podcastId, const QString &error);
    void timing(const QString &what, qint64 msecs) const;
    // (375) The files of a podcast's external folders changed: playlist and
    // cover follow with the episodes.json timer (podcastId <= 0 = all)
    void markFoldersChanged(qint64 podcastId);
    void cleanupOnStart();
    // Per-podcast "delete played downloads" (117): id -> days (-1 never)
    QHash<qint64, int> podcastCleanupDays() const;
    // A backup when the last one is older than "backup.days" (83); the
    // Nextcloud copy separately (it needs the sync password - also checked
    // after every sync)
    void backupIfDue();
    QString makeBackup();
    void uploadBackup(const QString &path, const QString &password, bool manual);
    // Database (after a WAL checkpoint) copied to path
    bool copyDatabaseTo(const QString &path);
    void onFeedChecked(const FeedProbeResult &result);
    // After episodes became played: out of the playlist (24) and, with
    // "cleanup.days" = 0, their downloads deleted right away
    void afterPlayed();
    void afterMarkedPlayed();
    void cleanupRightAfterListening();
    void markImportedOlder();

    Database *m_database;
    FeedUpdater *m_updater;
    SyncEngine *m_sync;
    DownloadManager *m_downloads;
    // (350) App update (not in the Jolla Store build)
    void setupAppUpdate();
    QString m_updState = QStringLiteral("idle");
    QString m_updVersion;
    QString m_updNotes;
    QString m_updErrorKind;
    qint64 m_updSize = 0;
    qint64 m_updReceived = 0;
    bool m_updChecking = false;
    bool m_updManual = false;
#ifndef SAILCAST_STORE
    void applyRelease(const QByteArray &json);
    void setUpdateState(const QString &state);
    QString updateDirectory() const;
    UpdateChecker *m_updateChecker = nullptr;
    UpdateInfo m_updInfo;
    qint64 m_updEmitted = 0;
#endif
    Archiver *m_archiver;
    ChaptersLoader *m_chapters;
    // (294) HTML export: plan (which podcasts), build one podcast, work in slices
    struct HtmlExportJob;
    void deleteHtmlJob();
    void planHtmlExport(const QVariantList &folderIds, const QVariantList &excluded, HtmlExportJob *job) const;
    HtmlExport::Podcast buildHtmlPodcast(const PodcastRow &podcast, const QVariantMap &options) const;
    void stepHtmlExport();
    void writeHtmlExport();
    // (436) Downloads/<name without extension> of an export (kind as in
    // exportFileInfo; empty = unknown) and the path it writes to
    QString exportStem(const QString &kind, int id) const;
    QString exportPath(const QString &kind, int id, bool replace) const;
    QString bookmarkLine(int position, const QString &title, const QString &note) const;
    HtmlExportJob *m_htmlJob = nullptr;
    void finishHtmlExport(bool cancelled);
    void fillHtmlStatistics(HtmlExport::Statistics *st, int level, const QHash<qint64, PodcastRow> &shared) const;
    // (294) HTML export in progress
    ChaptersLoader *m_htmlChapters = nullptr;
    QVariantList m_htmlFolders;
    QVariantMap m_htmlOptions;
    int m_htmlTotal = 0;
    int m_htmlDone = 0;
    FeedProbe *m_probe;
    PodcastIndex *m_index;
    // Discover (137): own instances - ForYou counts the answers of its own
    ForYou *m_forYou;
    Fyyd *m_discoverFyyd;
    PodcastIndex *m_discoverIndex;
    // (150) Browsing a category: its sources per language ("pi:de", "fy:de")
    PodcastIndex *m_catIndex;
    Fyyd *m_catFyyd;
    QString m_catName;
    QStringList m_catParts;
    QHash<QString, QVariantList> m_catResults;
    void categoryPartReady(const QString &part, const QVariantList &items);
    bool categoryWanted(const QVariantMap &map, qint64 newest) const;
    // Podcast Index's name for an Apple category ("Society & Culture" ->
    // "Society,Culture", "Leisure/Automotive" -> "Automotive")
    static QString indexCategory(const QString &category);
    Fyyd *m_similarFyyd;
    Fyyd *m_newFyyd;        // (149) the curation
    Fyyd *m_newInfoFyyd;    // (149) its podcasts, cached 7 days
    Podnews *m_podnews;     // (193) "Neu" in English
    PodcastIndex *m_newIndex;   // (193) its shows by feed address
    QHash<QString, PodnewsTrailer> m_newTrailers;   // feed address -> show
    QVariantMap newPodcastMap(const FyydPodcast &p) const;
    QVariantMap newPodcastMap(const PodnewsTrailer &t, const PodcastSearchResult &r) const;
    void markNew(QVariantMap &map, const QStringList &names, const QStringList &labels, const QString &title,
                 const QString &description, const QString &language) const;
    // (197) Apple names ("History", "Leisure/Automotive") and labels (German
    // with a German phone) of a podcast's categories - from fyyd ids, or
    // from Podcast Index's words ("Society", "Culture"); the first one is
    // the main category (a top category when there is one)
    void categoriesOf(const QList<int> &fyydIds, QStringList *names, QStringList *labels) const;
    void categoriesOf(const QStringList &words, QStringList *names, QStringList *labels) const;
    // A category of the list set to "never" (or its top category)
    static bool neverCategory(const QStringList &names, const QStringList &never);
    // fyyd's category tree, read once from its cache (197: the rows of Im
    // Trend ask it per podcast); cleared when a new tree arrives
    void loadCategoryTree() const;
    mutable QList<FyydCategory> m_tree;
    mutable QHash<int, FyydCategory> m_treeById;
    // (197) Im Trend: without "never" categories, with the main category
    // ("category" label) - false = left out
    bool trendingRow(QVariantMap &map, const QStringList &names, const QStringList &labels,
                     const QStringList &never) const;
    // The profile for those rows, computed once per list (not per row)
    mutable QSharedPointer<ForYouProfile> m_newProfile;
    QVariantMap podcastMap(const PodcastSearchResult &r) const;
    QVariantMap podcastMap(const FyydPodcast &p) const;
    QVariantMap suggestionMap(const ForYouItem &item) const;
    void trendingPartReady(const QString &language, bool fromFyyd, const QVariantList &items);
    // "Im Trend": both parts of a language, merged once both are there
    QHash<QString, QVariantList> m_trendIndex;
    QHash<QString, QVariantList> m_trendFyyd;
    QSet<QString> m_trendIndexDone;
    QSet<QString> m_trendFyydDone;
    bool m_forYouAgain = false;
    int m_interestsRevision = 0;
    void interestsEdited() { ++m_interestsRevision; m_newProfile.reset(); emit interestsChanged(); }
    NextcloudLogin *m_browserLogin;
    GpodderDevices *m_devices;
    WebDavBackup *m_webdav;
    bool m_webdavManual = false;
    QNetworkConfigurationManager *m_networkConfig = nullptr;
    bool m_updateSummaryPending = false;           // (289) update ended while the sync ran
    QSet<int> m_resumable;                          // (289) downloads to continue after a restart
    bool m_closing = false;
    // (385) Many downloads at once start in rounds of 25 between event loop
    // turns: the page stays usable (81 episodes on the card blocked it 0.9 s,
    // ~11 ms each; 1924 would be ~20 s)
    QSet<int> m_subscribedNow;   // (385) subscribed in this run, first update not done yet
    QList<int> m_startQueue;
    int m_startStarted = 0;
    int m_startTotal = 0;
    bool m_startRunning = false;
    bool m_startSpaceChecked = false;   // the whole batch was checked: no check per episode
    QElapsedTimer m_startClock;
    QList<PodcastRow> m_podcastCache;
    QSet<qint64> m_podcastCacheVideo;
    bool m_podcastCacheValid = false;
    QElapsedTimer m_podcastCacheAge;
    QString m_timingContext = QStringLiteral("no player");
    QElapsedTimer m_reloadWindow;
    QHash<QString, QPair<int, qint64> > m_reloadCounts;
    bool m_batchStart = false;    // (384) many downloads at once: saved/announced once at the end
    // (388, SD step 4) Auto-download that was skipped because the card was not
    // there: podcast id -> new episodes of that update. Not stored (no queue);
    // done once when the card comes back.
    QHash<qint64, int> m_autoWaitingCard;
    QList<qint64> m_catchUp;
    bool m_lowSpaceTold = false;                    // (289) storage message already shown
    bool m_networkReady = false;                    // (289) connection list complete
    QList<QPair<qint64, int> > m_autoDeferred;      // (289) automatic downloads waiting for it
    QTimer *m_metadataTimer;
    QTimer *m_settleTimer = nullptr;      // (390b)
    int m_settleMerged = 0;
    QSet<qint64> m_metadataDirty;   // podcasts whose episodes.json is outdated
    // (378) Podcasts whose "no archive folder" was logged already this run
    QSet<qint64> m_noFolderLogged;
    // (378) Measurement aid, on only with setting debug.timing (see startTiming)
    QTimer *m_uiWatch = nullptr;
    QElapsedTimer m_uiWatchClock;
    // (391) The last few things the user did (page changes, app state), with the
    // time: a block of the UI thread is logged with what came just before it
    QElapsedTimer m_uiTrailClock;
    QList<QPair<qint64, QString>> m_uiTrail;
    bool m_timing = false;
    QElapsedTimer m_timingUpdateClock;   // (378) since the app started (the feed log lines say so)
    FolderExtras *m_folderExtras;
    NotesScan *m_notesScan = nullptr;         // (1.7) chapters from the show notes for the library
    RemovableMedia *m_cards;        // (376) memory cards
    QSet<qint64> m_extrasDirty;     // (375) podcasts whose playlist/cover may be outdated
    bool m_extrasAll = false;
    QTimer *m_extrasStepTimer = nullptr;    // (408)
    QList<qint64> m_extrasQueue;
    qint64 m_extrasStepMs = 0;
    int m_extrasStepCount = 0;
    QSet<int> m_cancelled;          // downloads cancelled here: no error message
    int m_archivingId = 0;
    QElapsedTimer m_archiveProgressClock;   // (431) the bar follows the running downloads, about once a second
    int m_currentEpisode = 0;
    bool m_archiveCancelled = false;
    QString m_databaseError;
    QString m_musicRootPath;        // (416) ~/Music/Podcasts
    int m_updateDone = 0;
    int m_updateTotal = 0;
    int m_updateNew = 0;
    int m_updateNewHidden = 0;      // (340) of those in podcasts hidden from New
    int m_updateFailed = 0;
    QStringList m_updateFailedNames;   // (355) for the message
    // (147) Podcasts loaded for "Anhören ohne Abo": id -> guid of the
    // episode to play ("" = the podcast page)
    QHash<qint64, QString> m_previews;
    // An update of a subscription took part (the summary message is only
    // for those, not for a preview alone)
    bool m_updateRegular = false;
    void removeProvisional(qint64 podcastId);
    QList<EpisodeRow> sectionEpisodes(int podcastId, const QString &section) const;
    // Seconds of a time in a shared link ("#t=1:02:03", "t=754", "t=12m30s"), 0 if none (148)
    static int linkSeconds(const QString &url);
    QHash<int, qreal> m_downloadProgress;
    QSet<int> m_queue;      // cached ids of the playlist
    QSet<int> m_pinned;     // (275) pinned ones among them
    QSet<int> m_autoAdded;  // (286) put there by Auto-Add (never together with a pin)
    // (302) Episodes whose "new" flag went when the user put them into the playlist
    // (this session): taking them out again brings the flag back
    QSet<int> m_triageByPlaylist;
    QSet<int> m_downloadByPlaylist;   // (309) started by "to the playlist"
    void triageByUser(int episodeId, bool viaPlaylist);
    // (275) Puts an episode just added to the end where "Sorted: keep" wants it
    void placeSorted(int episodeId);
    bool keepSorted() const;
    void queueAddImpl(int episodeId, bool next, bool sortIn, bool pin, bool autoAdded = false);
    // (275) Auto-Add per podcast after a feed update
    void autoAddToPlaylist(qint64 podcastId, int newEpisodes);
};

#endif // APPCORE_H
