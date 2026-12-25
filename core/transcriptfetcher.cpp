// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcriptfetcher.h"

#include <QDateTime>
#include <QUrl>

#include "transcript.h"
#include "transcriptmanager.h"

namespace {

const int DaySeconds = 86400;
// An episode can come in some days after its date (the app was closed, a weekly update). A feed
// that gives all its old episodes new ids must not make them new ones
const int LateSeconds = 7 * DaySeconds;

qint64 seconds()
{
    return QDateTime::currentMSecsSinceEpoch() / 1000;
}

QString ruleKey(qint64 podcastId)
{
    return podcastId > 0 ? QStringLiteral("podcast.%1.transcripts").arg(podcastId) : QStringLiteral("transcripts.load");
}

QString sinceKey(qint64 podcastId)
{
    return podcastId > 0 ? QStringLiteral("podcast.%1.transcriptsSince").arg(podcastId) : QStringLiteral("transcripts.since");
}

} // namespace

TranscriptFetcher::TranscriptFetcher(Database *database, TranscriptManager *manager, const Surroundings &surroundings,
                                     QObject *parent)
    : QObject(parent)
    , m_database(database)
    , m_manager(manager)
    , m_around(surroundings)
{
    connect(m_manager, &TranscriptManager::ended, this, &TranscriptFetcher::onEnded);
}

// --- Rules -----------------------------------------------------------------------

QString TranscriptFetcher::globalRule() const
{
    const QString rule = m_database->setting(ruleKey(0));
    return rule == QLatin1String("never") || rule == QLatin1String("all") ? rule : QStringLiteral("downloads");
}

QString TranscriptFetcher::ownRule(qint64 podcastId) const
{
    return m_database->setting(ruleKey(podcastId));
}

TranscriptFetcher::Rule TranscriptFetcher::ruleOf(qint64 podcastId) const
{
    QString rule = ownRule(podcastId);
    if (rule.isEmpty()) {
        rule = globalRule();
    }
    return rule == QLatin1String("never") ? Never : rule == QLatin1String("all") ? AllNew : WithDownloads;
}

QString TranscriptFetcher::now() const
{
    return QString::number(m_database->newestEpisodeId()) + QLatin1Char(' ') + QString::number(seconds());
}

// The time counts: ids of deleted episodes are given out again. The id only tells apart what came
// in the same second
TranscriptFetcher::Start TranscriptFetcher::startOf(const QString &value)
{
    return Start(value.section(QLatin1Char(' '), 1, 1).toLongLong(), value.section(QLatin1Char(' '), 0, 0).toLongLong());
}

void TranscriptFetcher::setRule(qint64 podcastId, const QString &rule)
{
    const QString before = podcastId > 0 ? ownRule(podcastId) : globalRule();
    if (rule == before) {
        return;
    }
    const bool allBefore = podcastId > 0 && ruleOf(podcastId) == AllNew;
    // Only episodes from now on; a podcast that did it before already goes on without a gap
    if (rule == QLatin1String("all")) {
        m_database->setSetting(sinceKey(podcastId), allBefore ? m_database->setting(sinceKey(0)) : now());
    }
    m_database->setSetting(ruleKey(podcastId), rule);
    if (podcastId > 0 && !allBefore && rule.isEmpty()) {
        firstUpdate(podcastId);     // back to "all" for all podcasts: not what came in between
    }
    // What waits for the old rule
    for (int i = m_waiting.size() - 1; i >= 0; --i) {
        const Rule wanted = ruleOf(m_database->episode(m_waiting.at(i).episodeId).podcastId);
        if (wanted == Never || (wanted == WithDownloads && m_waiting.at(i).lane == NewLane)) {
            m_waiting.removeAt(i);
        }
    }
}

void TranscriptFetcher::firstUpdate(qint64 podcastId)
{
    if (ruleOf(podcastId) == AllNew) {
        m_database->setSetting(QStringLiteral("podcast.%1.transcriptsFirst").arg(podcastId), now());
    }
}

// --- By itself -------------------------------------------------------------------

bool TranscriptFetcher::describe(const TranscriptWant &want, Wanted *wanted)
{
    const QList<TranscriptOffer> offers = Transcript::offersFromJson(want.offers);
    const int best = Transcript::bestOffer(offers, want.language);
    if (best < 0) {
        return false;
    }
    wanted->episodeId = want.episodeId;
    wanted->host = QUrl(offers.at(best).url).host().toLower();
    return true;
}

void TranscriptFetcher::downloaded(qint64 episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || ruleOf(e.podcastId) == Never || m_database->podcast(e.podcastId).archived) {
        return;
    }
    if (m_database->transcriptMark(episodeId) == Database::TranscriptRemoved) {
        return;
    }
    const PodcastRow p = m_database->podcast(e.podcastId);
    TranscriptWant want;
    want.episodeId = episodeId;
    want.offers = e.transcripts;
    want.language = p.language;
    Wanted wanted;
    if (m_manager->isStored(p.url, e.guid) || !describe(want, &wanted)) {
        return;
    }
    wanted.lane = DownloadLane;
    m_serverErrors.remove(wanted.host);
    // Before the new episodes that wait
    int at = 0;
    while (at < m_waiting.size() && m_waiting.at(at).lane == DownloadLane) {
        ++at;
    }
    m_waiting.insert(at, wanted);
    pump();
}

bool TranscriptFetcher::mayTryAgain(const TranscriptWant &w)
{
    return (w.mark == Database::TranscriptNotThere || w.mark == Database::TranscriptNotNow) && w.tries < MaxTries
            && seconds() - w.markedAt >= RetrySeconds;
}

void TranscriptFetcher::lookForNew()
{
    const QHash<qint64, QString> own = m_database->podcastSettings(QStringLiteral("transcripts"));
    const bool all = globalRule() == QLatin1String("all");
    if (m_around.busy() || !m_around.wifi()) {
        return;
    }
    QSet<qint64> waiting;
    for (int i = 0; i < m_waiting.size(); ++i) {
        waiting.insert(m_waiting.at(i).episodeId);
    }
    for (int i = 0; i < m_taskWaiting.size(); ++i) {
        waiting.insert(m_taskWaiting.at(i).episodeId);
    }
    m_serverErrors.clear();
    Wanted wanted;
    // Those that did not work with their download
    const QList<TranscriptWant> failed = m_database->failedTranscripts();
    for (int i = 0; i < failed.size(); ++i) {
        const TranscriptWant &w = failed.at(i);
        if (!w.ended && ruleOf(w.podcastId) != Never && mayTryAgain(w) && !waiting.contains(w.episodeId)
                && !m_active.contains(w.episodeId) && !m_manager->isStored(w.feedUrl, w.guid) && describe(w, &wanted)) {
            wanted.lane = DownloadLane;
            m_waiting.append(wanted);
            waiting.insert(w.episodeId);
        }
    }
    const QHash<qint64, QString> ownSince = m_database->podcastSettings(QStringLiteral("transcriptsSince"));
    const QHash<qint64, QString> first = m_database->podcastSettings(QStringLiteral("transcriptsFirst"));
    const QString globalSince = m_database->setting(sinceKey(0));
    // The first start: nothing older has to be read
    qint64 oldest = all ? startOf(globalSince).first : -1;
    for (QHash<qint64, QString>::const_iterator it = own.constBegin(); it != own.constEnd(); ++it) {
        if (it.value() == QLatin1String("all")) {
            const qint64 time = startOf(ownSince.value(it.key())).first;
            oldest = oldest < 0 ? time : qMin(oldest, time);
        }
    }
    const QList<TranscriptWant> offered = oldest < 0 ? QList<TranscriptWant>() : m_database->offeredTranscripts(0, 0, oldest);
    for (int i = 0; i < offered.size(); ++i) {
        const TranscriptWant &w = offered.at(i);
        const QString rule = own.value(w.podcastId);
        if ((rule.isEmpty() ? !all : rule != QLatin1String("all")) || w.ended || waiting.contains(w.episodeId)
                || m_active.contains(w.episodeId)) {
            continue;
        }
        const Start start = qMax(startOf(rule.isEmpty() ? globalSince : ownSince.value(w.podcastId)),
                                 startOf(first.value(w.podcastId)));
        // Older than the subscription: from a look at the podcast before it
        if (Start(w.added, w.episodeId) <= start || w.added < w.subscribed
                || (w.published > 0 && w.published < qMax(start.first, w.subscribed) - LateSeconds)) {
            continue;
        }
        if (w.mark != Database::NoTranscriptMark && !mayTryAgain(w)) {
            continue;
        }
        if (m_manager->isStored(w.feedUrl, w.guid) || m_database->episode(w.episodeId).played || !describe(w, &wanted)) {
            continue;
        }
        wanted.lane = NewLane;
        m_waiting.append(wanted);
    }
    pump();
}

// --- The task --------------------------------------------------------------------

TranscriptFetcher::Missing TranscriptFetcher::missing(qint64 podcastId, int newest)
{
    Missing result;
    const QList<TranscriptWant> offered = m_database->offeredTranscripts(podcastId, newest);
    Wanted wanted;
    for (int i = 0; i < offered.size(); ++i) {
        const TranscriptWant &w = offered.at(i);
        if (m_manager->isStored(w.feedUrl, w.guid) || !describe(w, &wanted) || m_around.leaving(w.podcastId)) {
            continue;
        }
        if (w.mark == Database::TranscriptRemoved) {
            ++result.removed;
        } else if (w.mark == Database::TranscriptNotThere && seconds() - w.markedAt < NotThereSeconds) {
            ++result.notThere;
        } else {
            result.list.append(w);
        }
    }
    return result;
}

bool TranscriptFetcher::startTask(qint64 podcastId, int newest, bool mobile)
{
    if (m_task.running || m_around.busy()) {
        return false;
    }
    const QList<TranscriptWant> list = missing(podcastId, newest).list;
    m_taskWaiting.clear();
    for (int i = 0; i < list.size(); ++i) {
        Wanted wanted;
        if (!m_active.contains(list.at(i).episodeId) && describe(list.at(i), &wanted)) {
            wanted.lane = TaskLane;
            m_taskWaiting.append(wanted);
        }
    }
    if (m_taskWaiting.isEmpty()) {
        return false;
    }
    m_serverErrors.clear();
    m_mobile = mobile;
    m_task = Task();
    m_task.running = true;
    m_task.podcastId = podcastId;
    m_task.total = m_taskWaiting.size();
    qInfo("Transcripts: loading %d missing ones", m_task.total);
    emit taskChanged();
    pump();
    return true;
}

void TranscriptFetcher::endTask(End end)
{
    if (!m_task.running) {
        return;
    }
    m_task.running = false;
    m_task.end = end;
    m_taskWaiting.clear();
    const QList<qint64> active = m_active.keys();
    for (int i = 0; i < active.size(); ++i) {
        if (m_active.value(active.at(i)).lane == TaskLane) {
            m_active.remove(active.at(i));
            m_manager->giveUp(active.at(i));
        }
    }
    qInfo("Transcripts: %d loaded, %d not available, %d of %d looked at, end %d", m_task.loaded, m_task.notAvailable,
          m_task.done, m_task.total, int(end));
    emit taskChanged();
    emit taskEnded();
    pump();
}

void TranscriptFetcher::stopAll()
{
    m_waiting.clear();
    const QList<qint64> active = m_active.keys();
    for (int i = 0; i < active.size(); ++i) {
        if (m_active.value(active.at(i)).lane != TaskLane) {
            m_active.remove(active.at(i));
            m_manager->giveUp(active.at(i));
        }
    }
    endTask(Stopped);
}

void TranscriptFetcher::expire()
{
    m_manager->expire(seconds() - KeepSeconds);
}

// --- One after the other ---------------------------------------------------------

void TranscriptFetcher::pump()
{
    // Starting one can end it at once and come back here
    if (m_pumping) {
        m_again = true;
        return;
    }
    m_pumping = true;
    do {
        m_again = false;
        if (m_around.busy()) {
            break;
        }
        QSet<QString> hosts = m_manager->busyHosts();
        bool own = false;       // one that comes by itself is on its way
        int task = 0;
        for (QHash<qint64, Wanted>::const_iterator it = m_active.constBegin(); it != m_active.constEnd(); ++it) {
            own = own || it.value().lane != TaskLane;
            task += it.value().lane == TaskLane ? 1 : 0;
        }
        while (!own && !m_waiting.isEmpty()) {
            if (m_waiting.first().lane == NewLane && !m_around.wifi()) {
                m_waiting.clear();      // lookForNew() finds them again
                break;
            }
            if (hosts.contains(m_waiting.first().host)) {
                break;                  // goes on when that one has ended
            }
            const Wanted next = m_waiting.takeFirst();
            if (!m_around.room()) {
                tryLater(next);
                continue;
            }
            m_active.insert(next.episodeId, next);
            own = m_manager->loadQuietly(next.episodeId, next.lane == NewLane);
            if (own) {
                hosts.insert(next.host);
            } else {
                m_active.remove(next.episodeId);
            }
        }
        if (!m_task.running) {
            continue;
        }
        if (!m_taskWaiting.isEmpty() && !m_mobile && !m_around.wifi()) {
            m_pumping = false;
            endTask(NoWifi);
            return;
        }
        if (!m_taskWaiting.isEmpty() && !m_around.room()) {
            m_pumping = false;
            endTask(NoSpace);
            return;
        }
        for (int i = 0; i < m_taskWaiting.size() && task < MaxAtOnce;) {
            if (hosts.contains(m_taskWaiting.at(i).host)) {
                ++i;
                continue;
            }
            const Wanted next = m_taskWaiting.takeAt(i);
            m_active.insert(next.episodeId, next);
            if (m_manager->loadQuietly(next.episodeId, false)) {
                hosts.insert(next.host);
                ++task;
            } else {
                m_active.remove(next.episodeId);    // there meanwhile, or its podcast is gone
                ++m_task.done;
            }
        }
        if (task == 0 && m_taskWaiting.isEmpty()) {
            m_pumping = false;
            endTask(Finished);
            return;
        }
    } while (m_again);
    m_pumping = false;
}

// With a download: lookForNew() finds it by its mark. New episodes are found without one
void TranscriptFetcher::tryLater(const Wanted &wanted)
{
    if (wanted.lane == DownloadLane) {
        m_database->setTranscriptMark(wanted.episodeId, Database::TranscriptNotNow);
    }
}

void TranscriptFetcher::dropServer(const QString &host)
{
    for (int i = m_waiting.size() - 1; i >= 0; --i) {
        if (m_waiting.at(i).host == host) {
            tryLater(m_waiting.at(i));
            m_waiting.removeAt(i);
        }
    }
    int dropped = 0;
    for (int i = m_taskWaiting.size() - 1; i >= 0; --i) {
        if (m_taskWaiting.at(i).host == host) {
            m_taskWaiting.removeAt(i);
            ++dropped;
        }
    }
    m_task.done += dropped;
    m_task.notAvailable += dropped;
    qWarning("Transcripts: a server failed %d times in a row, %d more from it left out", MaxServerErrors, dropped);
}

void TranscriptFetcher::onEnded(qint64 episodeId, int outcome)
{
    if (!m_active.contains(episodeId)) {
        pump();     // one begun by hand: its server is free again
        return;
    }
    const Wanted ended = m_active.take(episodeId);
    const bool ofTask = ended.lane == TaskLane && m_task.running;
    if (ofTask) {
        ++m_task.done;
    }
    if (outcome == TranscriptManager::Done || outcome == TranscriptManager::NotThere) {
        m_serverErrors.remove(ended.host);      // it answers
    }
    if (outcome == TranscriptManager::Offline && !m_around.online()) {
        // Not the fault of the server
        tryLater(ended);
        for (int i = m_waiting.size() - 1; i >= 0; --i) {
            if (m_waiting.at(i).lane == NewLane) {
                m_waiting.removeAt(i);
            }
        }
        if (ofTask) {
            --m_task.done;
            endTask(NoConnection);
            return;
        }
    } else if (outcome == TranscriptManager::NoRoom) {
        tryLater(ended);
        if (ofTask) {
            --m_task.done;
            endTask(NoSpace);
            return;
        }
    } else if (outcome == TranscriptManager::Done) {
        m_task.loaded += ofTask ? 1 : 0;
    } else if (outcome != TranscriptManager::Dropped) {
        m_task.notAvailable += ofTask ? 1 : 0;
        const bool notThere = outcome == TranscriptManager::NotThere;
        m_database->setTranscriptMark(episodeId, notThere ? Database::TranscriptNotThere : Database::TranscriptNotNow);
        if (!notThere && ++m_serverErrors[ended.host] >= MaxServerErrors) {
            m_serverErrors.remove(ended.host);
            dropServer(ended.host);
        }
    }
    if (ofTask) {
        emit taskChanged();
    }
    pump();
}
