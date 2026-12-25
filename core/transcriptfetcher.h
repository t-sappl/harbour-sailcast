// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPTFETCHER_H
#define TRANSCRIPTFETCHER_H

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>

#include "database.h"

class TranscriptManager;

// (474) Which transcripts are loaded without a tap on "Load transcript", and when.
//
// By itself, by the rule for all podcasts or the one of the podcast:
// - "downloads": after the download of an episode has succeeded, over the connection the download
//   was allowed on.
// - "all": also for new episodes, after an update, over Wi-Fi only, one after the other. New are
//   episodes that came in after the rule was switched on and not with the first update of a
//   subscription. What is still to be loaded is worked out from the database each time, so
//   nothing is lost when the app ends or the Wi-Fi goes.
// - Never: over a stored transcript, one the user deleted, podcasts that ended.
// - One that did not work is tried again after RetrySeconds at the earliest, MaxTries times.
//
// The task "Load missing transcripts": for one podcast or all, among the newest episodes, up to
// MaxAtOnce at the same time, never two from one server. What is there is left out, so after an
// interruption it goes on where it was.
class TranscriptFetcher : public QObject
{
    Q_OBJECT
public:
    static const int MaxAtOnce = 3;
    static const int MaxTries = 3;
    static const int RetrySeconds = 6 * 3600;
    // The task leaves out what the server did not have, for so long
    static const int NotThereSeconds = 7 * 86400;
    // Loaded by themselves for new episodes and not used
    static const int KeepSeconds = 90 * 86400;
    // A server that fails so often in a row is left alone
    static const int MaxServerErrors = 3;

    enum Rule { Never, WithDownloads, AllNew };

    // What only the app knows
    struct Surroundings
    {
        std::function<bool()> wifi;
        std::function<bool()> online;
        std::function<bool()> room;             // enough space on the phone
        std::function<bool()> busy;             // a restore: nothing may be loaded now
        std::function<bool(qint64)> leaving;    // the podcast is being removed
    };

    TranscriptFetcher(Database *database, TranscriptManager *manager, const Surroundings &surroundings, QObject *parent = nullptr);

    // "never", "downloads", "all"; for a podcast also "" = as for all podcasts
    QString globalRule() const;
    QString ownRule(qint64 podcastId) const;
    void setRule(qint64 podcastId, const QString &rule);        // podcast 0 = for all podcasts
    Rule ruleOf(qint64 podcastId) const;

    void downloaded(qint64 episodeId);
    void firstUpdate(qint64 podcastId);     // the episodes that are there now are not new ones
    void lookForNew();                      // after an update, or when the Wi-Fi is back

    struct Missing
    {
        QList<TranscriptWant> list;
        int notThere = 0;       // left out: the server did not have them a short while ago
        int removed = 0;        // left out: deleted by hand
    };
    Missing missing(qint64 podcastId, int newest);

    enum End { Finished, Stopped, NoWifi, NoConnection, NoSpace };
    struct Task
    {
        bool running = false;
        qint64 podcastId = 0;
        int total = 0;
        int done = 0;
        int loaded = 0;
        int notAvailable = 0;
        End end = Finished;     // of the last one
    };
    const Task &task() const { return m_task; }
    // mobile: allowed without Wi-Fi. false = nothing to load, or one is running
    bool startTask(qint64 podcastId, int newest, bool mobile);
    void stopTask() { endTask(Stopped); }

    void stopAll();     // before the database is replaced, or the loaded ones are deleted
    void expire();

signals:
    void taskChanged();
    void taskEnded();

private:
    enum Lane { DownloadLane, NewLane, TaskLane };
    struct Wanted
    {
        qint64 episodeId;
        QString host;
        Lane lane;
    };

    static bool describe(const TranscriptWant &want, Wanted *wanted);
    void pump();
    void onEnded(qint64 episodeId, int outcome);
    void dropServer(const QString &host);
    void endTask(End end);
    typedef QPair<qint64, qint64> Start;        // time, highest episode id: what is later is new
    static Start startOf(const QString &value);
    QString now() const;
    static bool mayTryAgain(const TranscriptWant &want);
    void tryLater(const Wanted &wanted);

    Database *m_database;
    TranscriptManager *m_manager;
    Surroundings m_around;
    QList<Wanted> m_waiting;            // downloads and new episodes, one after the other
    QList<Wanted> m_taskWaiting;
    QHash<qint64, Wanted> m_active;
    QHash<QString, int> m_serverErrors; // in a row
    Task m_task;
    bool m_mobile = false;
    bool m_pumping = false;
    bool m_again = false;
};

#endif // TRANSCRIPTFETCHER_H
