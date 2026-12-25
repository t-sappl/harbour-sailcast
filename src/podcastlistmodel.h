// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef PODCASTLISTMODEL_H
#define PODCASTLISTMODEL_H

#include <QElapsedTimer>
#include <QList>
#include <QSet>
#include <QVariantList>

#include "database.h"
#include "rowlistmodel.h"

// All subscriptions, alphabetically, for the podcast grid/list. Reloads
// itself when AppCore reports changed data (only the changed rows, see
// RowListModel).
class PodcastListModel : public RowListModel<PodcastRow>
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Podcasts with new episodes since last opened (70, marker on the
    // folder header)
    Q_PROPERTY(int freshCount READ freshCount NOTIFY freshCountChanged)
    // (355) Podcasts whose last update failed ("!" on the folder header)
    Q_PROPERTY(int failedCount READ failedCount NOTIFY failedCountChanged)
    // Only the podcasts of one folder (45): -1 all (default), 0 those
    // without a folder, N folder N
    Q_PROPERTY(int folderId READ folderId WRITE setFolderId NOTIFY folderIdChanged)
    // The podcasts of this folder first, then the rest - both alphabetical
    // (57, choosing the podcasts of a folder): -1 off (default), 0 those
    // without a folder, N folder N
    Q_PROPERTY(int firstFolderId READ firstFolderId WRITE setFirstFolderId NOTIFY firstFolderIdChanged)
    // These podcasts first, then the rest - both alphabetical (213, "never
    // delete" list: those in the Music folder on top); role "first"
    Q_PROPERTY(QVariantList firstIds READ firstIds WRITE setFirstIds NOTIFY firstIdsChanged)
    // (246) Sorted as set on the Podcasts page ("podcasts.sort"); off for
    // choice lists, which stay alphabetical
    Q_PROPERTY(bool sorted READ sorted WRITE setSorted NOTIFY sortedChanged)
    // (482) Choice lists where a folder of the user would do nothing: without
    // audiobooks, or without all local folders
    Q_PROPERTY(bool noBooks READ noBooks WRITE setNoBooks NOTIFY leaveOutChanged)
    Q_PROPERTY(bool noLocal READ noLocal WRITE setNoLocal NOTIFY leaveOutChanged)

public:
    enum Roles {
        PodcastIdRole = Qt::UserRole + 1,
        TitleRole,
        AuthorRole,
        CoverUrlRole,
        EpisodeCountRole,
        UnplayedRole,
        NewCountRole,
        DownloadedRole,
        ArchivedRole,
        LastErrorRole,
        ListenedSecondsRole,
        ManualUpdateRole,
        FolderIdRole,
        FreshRole,
        FirstRole,
        VideoRole,          // (247) video podcast
        StartedRole,        // (362) unplayed but started
        LocalRole,          // (478) a folder of the user (audiobook or podcast)
        BookRole,           // ... with the files of a book
        AwayRole,           // ... that is not there now
        TotalSecondsRole
    };

    explicit PodcastListModel(QObject *parent = nullptr);

    // (386) Rows that did not change are not reported to the views
    bool rowUnchanged(const PodcastRow &a, const PodcastRow &b) const override;

    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return m_rows.size(); }
    int freshCount() const { return m_freshCount; }
    int failedCount() const { return m_failedCount; }
    int folderId() const { return m_folderId; }
    void setFolderId(int folderId);
    int firstFolderId() const { return m_firstFolderId; }
    void setFirstFolderId(int folderId);
    QVariantList firstIds() const;
    bool sorted() const { return m_sorted; }
    void setSorted(bool sorted)
    {
        if (m_sorted != sorted) {
            m_sorted = sorted;
            emit sortedChanged();
            scheduleReload();
        }
    }
    void setFirstIds(const QVariantList &ids);
    bool noBooks() const { return m_noBooks; }
    bool noLocal() const { return m_noLocal; }
    void setNoBooks(bool on)
    {
        if (m_noBooks != on) {
            m_noBooks = on;
            emit leaveOutChanged();
            scheduleReload();
        }
    }
    void setNoLocal(bool on)
    {
        if (m_noLocal != on) {
            m_noLocal = on;
            emit leaveOutChanged();
            scheduleReload();
        }
    }

    Q_INVOKABLE void reload();
    Q_INVOKABLE int indexOf(int podcastId) const { return rowOf(podcastId); }
    // (246) Ids of all rows, in order (chips "All" / "None" of choice lists)
    Q_INVOKABLE QVariantList ids() const
    {
        QVariantList list;
        for (int i = 0; i < m_rows.size(); ++i) {
            list.append(int(m_rows.at(i).id));
        }
        return list;
    }

signals:
    void countChanged();
    void folderIdChanged();
    void firstFolderIdChanged();
    void firstIdsChanged();
    void sortedChanged();
    void leaveOutChanged();
    void freshCountChanged();
    void failedCountChanged();

private:
    void scheduleReload();
    bool m_reloadPending = false;
    qint64 m_lastReloadMs = 0;           // (385) cost of the last reload
    QElapsedTimer m_lastReloadEnd;
    int m_folderId = -1;
    int m_firstFolderId = -1;
    QSet<qint64> m_firstIds;
    bool m_sorted = false;
    bool m_noBooks = false;
    bool m_noLocal = false;
    QSet<qint64> m_videoIds;    // (247) video podcasts, read with every reload
    QSet<qint64> m_awayIds;     // (478) folders of the user that are not there
    QSet<qint64> m_bookIds;     // ... that are a book
    int m_freshCount = 0;
    int m_failedCount = 0;
};

// The folders for the Podcasts page (45), by their order; the last row is
// "Other podcasts" (id 0, podcasts without a folder) when there are folders
// and such podcasts. Without any folder: just that one row (the page then
// shows no folder headers).
class FolderListModel : public RowListModel<FolderRow>
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Real folders (without "Other podcasts")
    Q_PROPERTY(int folderCount READ folderCount NOTIFY countChanged)

public:
    enum Roles {
        FolderIdRole = Qt::UserRole + 1,
        NameRole,
        ManualUpdateRole,
        PodcastCountRole,
        UnplayedRole
    };

    explicit FolderListModel(QObject *parent = nullptr);

    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return m_rows.size(); }
    int folderCount() const { return m_folderCount; }

    Q_INVOKABLE void reload();

signals:
    void countChanged();

private:
    void scheduleReload();
    bool m_reloadPending = false;
    qint64 m_lastReloadMs = 0;           // (385) cost of the last reload
    QElapsedTimer m_lastReloadEnd;
    int m_folderCount = 0;
};

#endif // PODCASTLISTMODEL_H
