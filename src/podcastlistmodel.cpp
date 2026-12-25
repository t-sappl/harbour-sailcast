// SPDX-License-Identifier: GPL-3.0-or-later
#include "podcastlistmodel.h"

#include <algorithm>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTimer>

#include "appcore.h"
#include "../core/localfolders.h"

PodcastListModel::PodcastListModel(QObject *parent)
    : RowListModel<PodcastRow>(parent)
{
    if (AppCore *core = AppCore::instance()) {
        connect(core, &AppCore::dataChanged, this, &PodcastListModel::scheduleReload);
        // (246) the sort order is a setting
        connect(core, &AppCore::settingsChanged, this, &PodcastListModel::scheduleReload);
    }
    reload();
}

// Several changes in a row (e.g. an update of all feeds) are applied once,
// and never in the middle of the QML code that triggered them
void PodcastListModel::scheduleReload()
{
    if (!m_reloadPending) {
        m_reloadPending = true;
        QTimer::singleShot(AppCore::reloadDelay(m_lastReloadMs, m_lastReloadEnd), this, &PodcastListModel::reload);
    }
}

bool PodcastListModel::rowUnchanged(const PodcastRow &a, const PodcastRow &b) const
{
    // Every field of PodcastRow: a field missing here would keep an old value on screen
    return a.id == b.id && a.url == b.url && a.title == b.title && a.feedTitle == b.feedTitle
            && a.customTitle == b.customTitle && a.language == b.language && a.categories == b.categories
            && a.provisional == b.provisional && a.newestPublished == b.newestPublished && a.added == b.added
            && a.link == b.link && a.description == b.description && a.author == b.author
            && a.coverUrl == b.coverUrl && a.authUser == b.authUser && a.lastUpdate == b.lastUpdate
            && a.lastError == b.lastError && a.episodeCount == b.episodeCount
            && a.unplayedCount == b.unplayedCount && a.startedCount == b.startedCount
            && a.newCount == b.newCount && a.archived == b.archived && a.manualUpdate == b.manualUpdate
            && a.folderId == b.folderId && a.freshEpisodes == b.freshEpisodes && a.funding == b.funding
            && a.archiveFolder == b.archiveFolder && a.downloadedCount == b.downloadedCount
            && a.listenedSeconds == b.listenedSeconds && a.totalSeconds == b.totalSeconds;
}

void PodcastListModel::reload()
{
    m_reloadPending = false;
    AppCore *core = AppCore::instance();
    if (!core) {
        return;
    }
    QElapsedTimer reloadClock;
    reloadClock.start();
    QSet<qint64> sharedVideoIds;
    QList<PodcastRow> rows = core->podcastRowsShared(&sharedVideoIds);   // (385) one query for all lists
    const qint64 queryMs = reloadClock.elapsed();
    if (m_folderId >= 0) {
        QList<PodcastRow> filtered;
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).folderId == m_folderId) {
                filtered.append(rows.at(i));
            }
        }
        rows = filtered;
    }
    if (m_noBooks || m_noLocal) {       // (482)
        QList<PodcastRow> filtered;
        for (int i = 0; i < rows.size(); ++i) {
            const bool local = LocalFolders::isLocalUrl(rows.at(i).url);
            if (!local || (!m_noLocal && core->isLocalShow(rows.at(i).id))) {
                filtered.append(rows.at(i));
            }
        }
        rows = filtered;
    }
    // (246) Order of the Podcasts page ("podcasts.sort"): alphabetical (as
    // the database returns them), newest episode, last subscribed, most
    // unplayed episodes (as AntennaPod) - stable, so equal ones stay
    // alphabetical. Lists with an own order (first ids/folder) keep theirs.
    if (m_sorted) {
        const QString order = core->database()->setting(QStringLiteral("podcasts.sort"));
        if (order == QLatin1String("newest")) {
            std::stable_sort(rows.begin(), rows.end(), [](const PodcastRow &a, const PodcastRow &b) {
                return a.newestPublished > b.newestPublished;
            });
        } else if (order == QLatin1String("added")) {
            std::stable_sort(rows.begin(), rows.end(), [](const PodcastRow &a, const PodcastRow &b) {
                return a.added > b.added;
            });
        } else if (order == QLatin1String("unplayed")) {
            std::stable_sort(rows.begin(), rows.end(), [](const PodcastRow &a, const PodcastRow &b) {
                return a.unplayedCount > b.unplayedCount;
            });
        }
    }
    if (m_firstFolderId >= 0) {
        // Stable: both groups stay alphabetical
        std::stable_partition(rows.begin(), rows.end(), [this](const PodcastRow &row) {
            return row.folderId == m_firstFolderId;
        });
    }
    if (!m_firstIds.isEmpty()) {
        std::stable_partition(rows.begin(), rows.end(), [this](const PodcastRow &row) {
            return m_firstIds.contains(row.id);
        });
    }
    // The video mark is not part of the row: a change is reported for its role
    const bool videoChanged = m_videoIds != sharedVideoIds;
    m_videoIds = sharedVideoIds;
    // (478) Neither is what a folder of the user is, and whether it is there
    QSet<qint64> away;
    QSet<qint64> books;
    for (const PodcastRow &row : rows) {
        if (LocalFolders::isLocalUrl(row.url)) {
            if (AppCore::localAway(row.url)) {
                away.insert(row.id);
            }
            if (!core->isLocalShow(row.id)) {
                books.insert(row.id);
            }
        }
    }
    const bool localChanged = m_awayIds != away || m_bookIds != books;
    m_awayIds = away;
    m_bookIds = books;
    int fresh = 0;
    int failed = 0;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).freshEpisodes) {
            ++fresh;
        }
        // (review 355) Not podcasts left out of "Update": their old error
        // would stay (the folder header shows a manual folder with ⏸ anyway)
        if (!rows.at(i).lastError.isEmpty() && !rows.at(i).manualUpdate && !rows.at(i).archived) {
            ++failed;
        }
    }
    if (applyRows(rows)) {
        emit countChanged();
    }
    if (localChanged && !m_rows.isEmpty()) {
        emit dataChanged(index(0, 0), index(m_rows.size() - 1, 0), QVector<int>() << BookRole << AwayRole);
    }
    if (videoChanged && !m_rows.isEmpty()) {
        emit dataChanged(index(0, 0), index(m_rows.size() - 1, 0), QVector<int>() << VideoRole);
    }
    if (fresh != m_freshCount) {
        m_freshCount = fresh;
        emit freshCountChanged();
    }
    if (failed != m_failedCount) {
        m_failedCount = failed;
        emit failedCountChanged();
    }
    m_lastReloadMs = reloadClock.elapsed();
    m_lastReloadEnd.start();
    core->noteReload("PodcastList", m_lastReloadMs, int(m_rows.size()));
    if (core->timingOn() && m_lastReloadMs >= 50) {
        qWarning("TIMING podcast list reload: folder %d, %d rows, query %lld ms, rest %lld ms",
                 m_folderId, int(m_rows.size()), (long long)queryMs, (long long)(m_lastReloadMs - queryMs));
    }
}

void PodcastListModel::setFolderId(int folderId)
{
    if (m_folderId != folderId) {
        m_folderId = folderId;
        emit folderIdChanged();
        reload();
    }
}

void PodcastListModel::setFirstFolderId(int folderId)
{
    if (m_firstFolderId != folderId) {
        m_firstFolderId = folderId;
        emit firstFolderIdChanged();
        reload();
    }
}

QVariantList PodcastListModel::firstIds() const
{
    QVariantList list;
    for (QSet<qint64>::const_iterator it = m_firstIds.constBegin(); it != m_firstIds.constEnd(); ++it) {
        list.append(int(*it));
    }
    return list;
}

void PodcastListModel::setFirstIds(const QVariantList &ids)
{
    QSet<qint64> set;
    for (int i = 0; i < ids.size(); ++i) {
        set.insert(ids.at(i).toLongLong());
    }
    if (set == m_firstIds) {
        return;
    }
    m_firstIds = set;
    emit firstIdsChanged();
    reload();
    // The rows may be the same, only their "first" role changed
    if (!m_rows.isEmpty()) {
        emit dataChanged(index(0, 0), index(m_rows.size() - 1, 0), QVector<int>() << FirstRole);
    }
}

QVariant PodcastListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
        return QVariant();
    }
    const PodcastRow &p = m_rows.at(index.row());
    switch (role) {
    case PodcastIdRole: return int(p.id);
    case TitleRole: return p.title;
    case AuthorRole: return p.author;
    case CoverUrlRole: return p.coverUrl;
    case EpisodeCountRole: return p.episodeCount;
    case UnplayedRole: return p.unplayedCount;
    case NewCountRole: return p.newCount;
    case DownloadedRole: return p.downloadedCount;
    case ArchivedRole: return p.archived;
    case LastErrorRole: return p.lastError;
    case ListenedSecondsRole: return double(p.listenedSeconds);
    case ManualUpdateRole: return p.manualUpdate;
    case FolderIdRole: return int(p.folderId);
    case FreshRole: return p.freshEpisodes;
    case FirstRole: return m_firstIds.contains(p.id);
    case VideoRole: return m_videoIds.contains(p.id);
    case StartedRole: return p.startedCount;
    case LocalRole: return LocalFolders::isLocalUrl(p.url);
    case BookRole: return m_bookIds.contains(p.id);
    case AwayRole: return m_awayIds.contains(p.id);
    case TotalSecondsRole: return double(p.totalSeconds);
    default: return QVariant();
    }
}

QHash<int, QByteArray> PodcastListModel::roleNames() const
{
    QHash<int, QByteArray> names;
    names.insert(PodcastIdRole, "podcastId");
    names.insert(TitleRole, "title");
    names.insert(AuthorRole, "author");
    names.insert(CoverUrlRole, "coverUrl");
    names.insert(EpisodeCountRole, "episodeCount");
    names.insert(UnplayedRole, "unplayed");
    names.insert(StartedRole, "started");
    names.insert(NewCountRole, "newCount");
    names.insert(DownloadedRole, "downloadedCount");
    names.insert(ArchivedRole, "archived");
    names.insert(LastErrorRole, "lastError");
    names.insert(ListenedSecondsRole, "listenedSeconds");
    names.insert(ManualUpdateRole, "manualUpdate");
    names.insert(FolderIdRole, "folderId");
    names.insert(FreshRole, "fresh");
    names.insert(FirstRole, "first");
    names.insert(VideoRole, "video");
    names.insert(LocalRole, "local");
    names.insert(BookRole, "book");
    names.insert(AwayRole, "away");
    names.insert(TotalSecondsRole, "totalSeconds");
    return names;
}

// --- FolderListModel (45) ---------------------------------------------------

FolderListModel::FolderListModel(QObject *parent)
    : RowListModel<FolderRow>(parent)
{
    if (AppCore *core = AppCore::instance()) {
        connect(core, &AppCore::dataChanged, this, &FolderListModel::scheduleReload);
    }
    reload();
}

void FolderListModel::scheduleReload()
{
    if (!m_reloadPending) {
        m_reloadPending = true;
        QTimer::singleShot(AppCore::reloadDelay(m_lastReloadMs, m_lastReloadEnd), this, &FolderListModel::reload);
    }
}

void FolderListModel::reload()
{
    m_reloadPending = false;
    AppCore *core = AppCore::instance();
    if (!core) {
        return;
    }
    QList<FolderRow> rows = core->database()->folders();
    const int folders = rows.size();
    FolderRow other = core->database()->unfiledFolder();
    other.id = 0;
    other.name = core->otherFolderName();
    if (folders == 0 || other.podcastCount > 0) {
        rows.append(other);
    }
    QElapsedTimer reloadClock;
    reloadClock.start();
    const bool changed = applyRows(rows) || folders != m_folderCount;
    m_folderCount = folders;
    if (changed) {
        emit countChanged();
    }
    m_lastReloadMs = reloadClock.elapsed();
    m_lastReloadEnd.start();
    core->noteReload("FolderList", m_lastReloadMs, int(m_rows.size()));
}

QVariant FolderListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
        return QVariant();
    }
    const FolderRow &f = m_rows.at(index.row());
    switch (role) {
    case FolderIdRole: return int(f.id);
    case NameRole: return f.name;
    case ManualUpdateRole: return f.manualUpdate;
    case PodcastCountRole: return f.podcastCount;
    case UnplayedRole: return f.unplayedCount;
    default: return QVariant();
    }
}

QHash<int, QByteArray> FolderListModel::roleNames() const
{
    QHash<int, QByteArray> names;
    names.insert(FolderIdRole, "folderId");
    names.insert(NameRole, "name");
    names.insert(ManualUpdateRole, "manualUpdate");
    names.insert(PodcastCountRole, "podcastCount");
    names.insert(UnplayedRole, "unplayed");
    return names;
}
