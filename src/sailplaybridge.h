// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SAILPLAYBRIDGE_H
#define SAILPLAYBRIDGE_H

#include <QHash>
#include <functional>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

class Database;
class SailplayProvider;
struct EpisodeRow;
struct PodcastRow;

// Sailcast in the car with Sailplay (wireless CarPlay / Android Auto, see
// sailplay-sdk/README.md). Sailplay's car screen shows the player through
// MPRIS as for any music app; with the SDK it can also browse Sailcast's
// episodes (Continue listening, New episodes, Playlist, Podcasts, Search)
// and start one.
//
// The bridge exports the SDK objects on the session bus under Sailcast's
// existing D-Bus name (harbour-sailcast.harbour-sailcast, declared with
// X-Sailplay-Service in the .desktop file). It only reads the database;
// playing is left to the QML player: playRequested() -> PlayerController.
//
// The car asks for one page at a time (content.browse / content.search,
// at most 50 rows); the lists are read fresh for every request. The
// catalog version changes with the lists (dataChanged, queueChanged), not
// with the listening position, so the car's list stays in place while an
// episode plays.
//
// Presentation hints (optional, Sailplay's Content1 "presentation", read
// only by a car screen that knows them): the root page is a tab bar, the
// Podcasts tab is split (podcasts with their covers on the left, the
// chosen podcast's episodes on the right), and every episode row carries
// its image and its playback status (unplayed, started, playing,
// finished). An older car screen ignores them and shows the plain lists.
class SailplayBridge : public QObject
{
    Q_OBJECT

public:
    explicit SailplayBridge(Database *database, QObject *parent = nullptr);
    ~SailplayBridge() override;

    // Exports the SDK objects. Call before the D-Bus name is registered,
    // so that a car starting Sailcast over D-Bus finds them at once.
    bool start();
    bool active() const { return m_provider != nullptr; }

    // The QML player tells what is playing (the SDK state "media")
    Q_INVOKABLE void setPlayback(int episodeId, bool playing);

    // The QML side could not start the episode of a play request (called
    // while playRequested is handled): the car is told with this text
    Q_INVOKABLE void refusePlay(const QString &message);

    // Tells whether an episode's file lies on a memory card that is not
    // there (the row then says so); without it no row is marked
    void setCardMissingCheck(std::function<bool(const EpisodeRow &)> check) { m_cardMissing = check; }

    // Catalog version, for tests
    qulonglong catalogVersion() const { return m_version; }

    // The pages as the car gets them, for tests (no D-Bus)
    QVariantMap root() const;
    QVariantMap rootPresentation() const;
    // presentation: the hints of the returned page (may be null)
    QVariantMap query(const QVariantMap &parameters, bool search, QString *error = nullptr,
                      QVariantMap *presentation = nullptr) const;

public slots:
    // A list may have changed: new catalog version (coalesced)
    void catalogChanged();

signals:
    // The car chose an episode. fromPlaylist: chosen in the playlist, so
    // the player continues with the playlist afterwards.
    void playRequested(int episodeId, bool fromPlaylist);

private:
    // Row hints, keyed by row id: {image, playback}
    typedef QHash<QString, QVariantMap> Hints;
    QVariantMap episodeItem(const EpisodeRow &e, bool fromPlaylist, bool showPodcast, Hints *hints) const;
    QVariantMap podcastItem(const PodcastRow &p, const QString &subtitle, Hints *hints) const;
    // want: how many rows the page asked for need to be read at most
    QVariantList folderItems(const QString &id, int want, QString *title, QString *message, bool *found,
                             QString *layout, Hints *hints) const;
    QVariantList searchItems(const QString &query, int want, Hints *hints) const;
    QString playbackOf(const EpisodeRow &e) const;
    static QString imageFor(const QString &remote);
    QVariantMap state() const;
    void publish();

    Database *m_database;
    SailplayProvider *m_provider = nullptr;
    QTimer m_changeTimer;
    qulonglong m_version = 1;
    int m_episodeId = -1;
    bool m_playing = false;
    std::function<bool(const EpisodeRow &)> m_cardMissing;
    QString m_refusal;
};

#endif // SAILPLAYBRIDGE_H
