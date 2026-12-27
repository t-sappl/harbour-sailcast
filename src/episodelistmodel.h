// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef EPISODELISTMODEL_H
#define EPISODELISTMODEL_H

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QString>
#include <QVariantList>

#include "database.h"
#include "rowlistmodel.h"

// Episodes for the lists, loaded from SQL with a filter instead of keeping
// everything in memory. Roles cover the layout wishes: remaining time and
// progress, number of chapters, episode image (else the podcast cover),
// and - in PodcastListModel - the number of unplayed episodes.
//
// Reloads only apply the differences (see RowListModel), so delegates and
// their images stay while the data changes.
//
// filter Home: the newest unplayed episodes of all podcasts (started ones
// included, they show their progress).
// filter Single: just the episode "episodeId" (the playlist's "Now
// playing").
// excludeEpisodeId: left out of the list (the playlist shows the current
// episode once, at the top).
class EpisodeListModel : public RowListModel<EpisodeRow>
{
    Q_OBJECT
    Q_PROPERTY(int podcastId READ podcastId WRITE setPodcastId NOTIFY podcastIdChanged)
    Q_PROPERTY(Filter filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY limitChanged)
    Q_PROPERTY(int episodeId READ episodeId WRITE setEpisodeId NOTIFY episodeIdChanged)
    Q_PROPERTY(int excludeEpisodeId READ excludeEpisodeId WRITE setExcludeEpisodeId NOTIFY excludeEpisodeIdChanged)
    // (475) filter Queue: which list (0 = the playlist)
    Q_PROPERTY(int listId READ listId WRITE setListId NOTIFY listIdChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Oldest first (53, per-podcast setting for serials) and a title search
    Q_PROPERTY(bool oldestFirst READ oldestFirst WRITE setOldestFirst NOTIFY oldestFirstChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
    // (274) Downloads page: 0 last downloaded, 1 newest, 2 oldest, 3 by podcast
    Q_PROPERTY(int sortMode READ sortMode WRITE setSortMode NOTIFY sortModeChanged)
    // (393) Counts up after each reload (section headers by location read it)
    Q_PROPERTY(int placeRevision READ placeRevision NOTIFY placeRevisionChanged)
    // (293) New episodes list: group by podcast (sections = podcast title)
    Q_PROPERTY(bool groupByPodcast READ groupByPodcast WRITE setGroupByPodcast NOTIFY groupByPodcastChanged)
    Q_PROPERTY(QString downloadFilter READ downloadFilter WRITE setDownloadFilter NOTIFY downloadFilterChanged)
    // (457) Favorites: only one folder (key "p:<id>", "f:<id>" or "none"); empty = all, in
    // sections by folder as soon as the favorites lie in two or more
    Q_PROPERTY(QString folderKey READ folderKey WRITE setFolderKey NOTIFY folderKeyChanged)
    // (302) New episodes page: an episode that was in the list and drops out
    // because the user dealt with it (flag gone, marked played) stays until
    // clearKept(): no jumping rows, the change is visible, a wrong tap can be
    // undone
    Q_PROPERTY(bool keepVanished READ keepVanished WRITE setKeepVanished NOTIFY keepVanishedChanged)
    // (158) Long lists of a podcast: a section per season (when the feed has
    // two or more) or per month (this year) / year (before) - role "section"
    Q_PROPERTY(bool sections READ sections WRITE setSections NOTIFY sectionsChanged)
    // (158) With a limit: there are more episodes than shown
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY countChanged)
    // (397) Filter DownloadsPage: the active downloads first, then the kept and
    // archived ones (section "archived"); their numbers apart
    Q_PROPERTY(int activeCount READ activeCount NOTIFY countChanged)
    Q_PROPERTY(int archivedCount READ archivedCount NOTIFY countChanged)

public:
    // (188) Recent: the episodes heard to the end or skipped in the player,
    // newest first (setting "player.recent")
    // (302) HomeNew: the "New" view of the page New episodes (flag set, not
    // played); Home stays the view "All unplayed"
    enum Filter { All, Unplayed, InProgress, Downloaded, NewEpisodes, Queue, Home, Single, Recent,
                  DownloadedActive, DownloadedArchived, HomeNew,
                  // (397) The Downloads page: active downloads, then the kept and
                  // archived ones as real rows of the same list (no footer)
                  DownloadsPage,
                  // (445) The favorites (hearts), the latest mark first
                  Favorites };
    Q_ENUM(Filter)

    enum Roles {
        EpisodeIdRole = Qt::UserRole + 1,
        PodcastIdRole,
        TitleRole,
        PodcastTitleRole,
        ImageUrlRole,
        PublishedRole,
        DurationRole,
        PositionRole,
        RemainingRole,
        ProgressRole,
        PlayedRole,
        IsNewRole,
        InProgressRole,
        ChapterCountRole,
        DownloadedRole,
        DownloadingRole,
        DownloadProgressRole,
        QueuedRole,
        ListNameRole,        // (475) name of the own list the episode is in, else empty
        PinnedRole,
        AutoAddedRole,       // (286)
        BookmarkCountRole,
        SeasonRole,          // (83) 0 = none
        EpisodeNumberRole,   // (83) 0 = none
        KeptRole,            // (120) the downloaded file is in the archive folder
        ProvisionalRole,     // (156) its podcast is not subscribed
        SectionRole,         // (158) see sections
        SectionStartRole,    // (161) the first row of its section
        VideoRole,           // (245) a video episode or one with a video version
        VideoFileRole,       // (245) the episode's own file is a video
        FileBytesRole,       // (303) size of the downloaded file on disk, 0 = none
        LocalRole,           // (478) a file in a folder of the user
        BookRole,            // ... of a book (an order, no date)
        CardMissingRole,     // (391) the file lies on a memory card that is not there
        PodcastCoverRole,    // (306) the podcast's cover (group header)
        GroupCountRole,      // (306) episodes of this podcast in the view (header)
        GroupMoreRole,       // (306) last row of a shortened group: episodes not shown
        GroupExpandedRole,   // (306) last row of an unfolded group
        GroupCollapsedRole,  // (307) the group is folded: the row only carries its header
        StorageRole,         // (393) "card", "music" or "phone" (the downloaded file's place), else empty
        StorageMixedRole,    // (393) the episode's podcast has downloads in more than one place
        LeftFilterRole,      // (345) New episodes: downloaded under "only not downloaded" (or the reverse) - kept until the page is left
        InHiddenPodcastRole, // (398e) New episodes with "Show hidden episodes": the row is from a hidden podcast
        ArchivedRowRole,     // (397) filter DownloadsPage: the row is in the kept and archived part
        FavoriteRole,        // (445) marked with the heart
        FavoriteFolderRole,  // (457) the folder key of a favorite (see Database::SavedFolder)
        FavoriteFolderNameRole, // (457) its name ("" = no folder)
        TranscriptRole       // (469) there is a transcript: the feed offers one, or an own file (470)
    };

    explicit EpisodeListModel(QObject *parent = nullptr);

    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int podcastId() const { return m_podcastId; }
    void setPodcastId(int id);
    Filter filter() const { return m_filter; }
    void setFilter(Filter filter);
    int limit() const { return m_limit; }
    void setLimit(int limit);
    bool oldestFirst() const { return m_oldestFirst; }
    void setOldestFirst(bool oldestFirst);
    QString search() const { return m_search; }
    int sortMode() const { return m_sortMode; }
    int placeRevision() const { return m_placeRevision; }
    bool groupByPodcast() const { return m_groupByPodcast; }
    QString folderKey() const { return m_folderKey; }
    void setFolderKey(const QString &key);
    QString downloadFilter() const { return m_downloadFilter; }
    void setDownloadFilter(const QString &filter);
    void setGroupByPodcast(bool on);
    void setSortMode(int mode);
    void setSearch(const QString &search);
    bool sections() const { return m_sections; }
    void setSections(bool on);
    bool hasMore() const { return m_hasMore; }
    bool keepVanished() const { return m_keepVanished; }
    void setKeepVanished(bool on);
    int episodeId() const { return m_episodeId; }
    void setEpisodeId(int id);
    int excludeEpisodeId() const { return m_excludeEpisodeId; }
    int listId() const { return m_listId; }
    void setListId(int id);
    void setExcludeEpisodeId(int id);
    int count() const { return m_rows.size(); }
    int activeCount() const { return m_activeCount; }
    int archivedCount() const { return m_archivedIds.size(); }
    // (397) Row of the first kept/archived episode, -1 = none
    Q_INVOKABLE int firstArchivedIndex() const { return m_archivedIds.isEmpty() ? -1 : activeCount(); }
    Q_INVOKABLE QVariantList archivedEpisodeIds() const;
    // (393) Sort mode 6 (by location): number and bytes of the shown rows per place
    Q_INVOKABLE int placeCount(const QString &place) const { return m_placeCount.value(place); }
    Q_INVOKABLE double placeBytes(const QString &place) const { return double(m_placeBytes.value(place)); }

    Q_INVOKABLE void reload();
    // (412, code review) A drag that ends without a new order (removed): the
    // reloads held back during the drag run again
    Q_INVOKABLE void endDrag();
    // (302) Lets go of the kept rows (chip changed, page left, list emptied)
    Q_INVOKABLE void clearKept();
    // (306) Grouped "All unplayed": a group shows its newest GroupRows
    // episodes; unfolded up to GroupRowsOpen (beyond that the podcast page)
    Q_INVOKABLE void unfoldGroup(int podcastId, bool open);
    // (307) Folded groups (header only), remembered per podcast in the
    // setting "home.collapsedPodcasts"; folding drops an unfolded state
    Q_INVOKABLE void setGroupCollapsed(int podcastId, bool collapsed);
    Q_INVOKABLE void setAllGroupsCollapsed(bool collapsed);
    Q_INVOKABLE bool anyGroupOpen() const;
    Q_INVOKABLE int episodeIdAt(int row) const;
    // (313) Selection mode (Downloads): helpers on episode ids
    // (397) They leave the kept and archived rows out (not selectable)
    Q_INVOKABLE int rowOfEpisode(int episodeId) const;
    Q_INVOKABLE QVariantList allEpisodeIds() const;
    // (490) Page "Saved": the favorites that are not in a folded folder ("none" = no folder)
    Q_INVOKABLE QVariantList unfoldedEpisodeIds(const QVariantList &closedFolders) const;
    Q_INVOKABLE QVariantList episodeIdsBetween(int idA, int idB, bool archived = false) const;
    Q_INVOKABLE QVariantList episodeIdsNotQueued() const;
    Q_INVOKABLE QVariantList episodeIdsOfPodcast(int podcastId) const;
    Q_INVOKABLE double bytesOf(const QVariantList &ids) const;
    // Drag and drop: moves a row in the list only ...
    Q_INVOKABLE void move(int from, int to);
    // ... and stores the shown order as the playlist order (filter Queue)
    // (275) movedId: the dragged episode (pinned at its new place)
    Q_INVOKABLE void commitQueueOrder(int movedId = -1);

signals:
    void listIdChanged();
    void podcastIdChanged();
    void filterChanged();
    void limitChanged();
    void oldestFirstChanged();
    void searchChanged();
    void sortModeChanged();
    void placeRevisionChanged();
    void groupByPodcastChanged();
    void folderKeyChanged();
    void downloadFilterChanged();
    void sectionsChanged();
    void keepVanishedChanged();
    void episodeIdChanged();
    void excludeEpisodeIdChanged();
    void countChanged();

private:
    // (245) Episodes with a video version, read with every reload
    QSet<qint64> m_videoIds;
    void keepVanishedRows(Database *db, QList<EpisodeRow> &rows);
    QList<EpisodeRow> groupedHomeRows(Database *db);
    // (322) "New" by podcast shortens its groups as "All unplayed" does
    bool shortensGroups() const { return (m_filter == Home || m_filter == HomeNew) && m_groupByPodcast; }
    QHash<qint64, int> m_groupLimit;   // (306) unfolded podcasts: rows to show
    QHash<qint64, int> m_groupTotal;   // (306) episodes per podcast in the view
    QHash<qint64, int> m_groupShown;   // (306) of them in the list
    QSet<qint64> collapsedPodcasts() const;
    QSet<qint64> m_hiddenShown;        // (398e) hidden podcasts shown at the last reload
    QSet<qint64> m_folded;             // (307) folded groups of the last reload
    void storeCollapsed(const QSet<qint64> &ids);
    void refreshEpisode(int episodeId);
    void refreshDownload(int episodeId);
    void scheduleReload();

    int m_podcastId = -1;
    Filter m_filter = All;
    int m_limit = -1;
    bool m_oldestFirst = false;
    QString m_search;
    int m_sortMode = 0;
    // (393) By location: per place the rows shown (set on reload)
    int m_placeRevision = 0;
    // (393) The place of each row, worked out once per reload (no query per call)
    mutable QHash<qint64, QString> m_places;
    QString placeOf(const EpisodeRow &e) const;
    QHash<QString, int> m_placeCount;
    QHash<QString, qint64> m_placeBytes;
    // (393) Per podcast the places its downloads lie in, read once per reload
    mutable QHash<qint64, int> m_placeMasks;
    mutable bool m_placeMasksLoaded = false;
    bool m_groupByPodcast = false;
    // (457) Favorites by folder
    QString m_folderKey;
    bool m_favGrouped = false;                  // sections by folder (set on reload)
    QHash<QString, QString> m_favNames;         // folder key -> name (set on reload)
    void arrangeFavorites(Database *db, QList<EpisodeRow> &rows);
    QString m_downloadFilter;   // (335) only to reload; the database reads the setting
    int m_episodeId = -1;
    int m_excludeEpisodeId = -1;
    int m_listId = 0;
    bool m_reloadPending = false;
    qint64 m_lastReloadMs = 0;           // (385) cost of the last reload
    QElapsedTimer m_lastReloadEnd;
    bool m_keepVanished = false;
    // (303) Sizes of the downloaded files (read from disk once per reload)
    mutable QHash<qint64, qint64> m_bytes;
    qint64 fileBytes(const EpisodeRow &e) const;
    QSet<qint64> m_kept;        // (302) ids of the rows kept in the list
    bool m_skipKeepOnce = false; // the next reload does not keep what dropped out
    bool m_sections = false;
    // (397) Filter DownloadsPage: ids of the kept and archived rows (the last ones)
    QSet<qint64> m_archivedIds;
    int m_activeCount = 0;
    bool isArchivedRow(const EpisodeRow &e) const { return m_archivedIds.contains(e.id); }
    bool m_bySeason = false;    // sections by season (else by time)
    bool m_hasMore = false;
    int m_appliedSectionMode = -1;  // sections shown last time (0 none, 1 time, 2 season)
    QString sectionOf(const EpisodeRow &e) const;
    // While a drag is not committed, reloads would undo the shown order
    bool m_dragging = false;

public:
    // (159) The section of an episode: its season, or month (this year) / year
    static QString sectionLabel(const EpisodeRow &e, bool bySeason);
};

#endif // EPISODELISTMODEL_H
