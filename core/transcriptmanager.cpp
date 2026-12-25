// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcriptmanager.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QRunnable>
#include <QSaveFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include <algorithm>

#include "database.h"
#include "netutil.h"

namespace {

// The pool is a member of the manager and waits for its jobs, so the target outlives them
class ReadJob : public QRunnable
{
public:
    ReadJob(QObject *target, int number, const QString &path, const QByteArray &data, Transcript::Format expected)
        : m_target(target), m_number(number), m_path(path), m_data(data), m_expected(expected) {}

    // (474) A loaded one: written here as well (<key>.new), with its file for the search
    void keep(const QString &folder, const QString &key, const TranscriptIndex &index)
    {
        m_folder = folder;
        m_key = key;
        m_index = index;
    }
    static QString newFile(const QString &folder, const QString &key)
    {
        return folder + QLatin1Char('/') + key + QStringLiteral(".new");
    }

    void run() override
    {
        if (!m_path.isEmpty()) {
            QFile file(m_path);
            if (file.open(QIODevice::ReadOnly)) {
                m_data = file.read(Transcript::MaxBytes + 1);
            }
        }
        const TranscriptPtr result(new Transcript::Result(Transcript::parse(m_data, m_expected)));
        if (!m_key.isEmpty() && result->error == Transcript::NoError && QDir().mkpath(m_folder)) {
            // Not written: the main thread tries it and says why
            QSaveFile file(newFile(m_folder, m_key));
            if (file.open(QIODevice::WriteOnly) && file.write(m_data) == m_data.size() && file.commit()) {
                m_index.write(m_key, file.fileName(), *result);
            }
        }
        QMetaObject::invokeMethod(m_target, "onRead", Qt::QueuedConnection, Q_ARG(int, m_number),
                                  Q_ARG(TranscriptPtr, result));
    }

private:
    QObject *m_target;
    int m_number;
    QString m_path;
    QByteArray m_data;
    Transcript::Format m_expected;
    QString m_folder;
    QString m_key;
    TranscriptIndex m_index;
};

// (474) For the quotes of an export
class ParagraphJob : public QRunnable
{
public:
    struct Item
    {
        qint64 episodeId;
        QString path;
        Transcript::Format format;
        QList<int> seconds;
    };
    ParagraphJob(QObject *target, int number, const QList<Item> &items) : m_target(target), m_number(number), m_items(items) {}

    void run() override
    {
        TranscriptParagraphs all;
        for (int i = 0; i < m_items.size(); ++i) {
            const Item &item = m_items.at(i);
            QFile file(item.path);
            if (!file.open(QIODevice::ReadOnly)) {
                continue;
            }
            const Transcript::Result whole = Transcript::parse(file.read(Transcript::MaxBytes + 1), item.format);
            if (whole.error != Transcript::NoError || !whole.timed) {
                continue;
            }
            QList<int> rows;
            for (int j = 0; j < item.seconds.size(); ++j) {
                const int row = Transcript::blockAt(whole, TranscriptManager::spokenAt(item.seconds.at(j)));
                if (row >= 0 && !rows.contains(row)) {
                    rows.append(row);
                }
            }
            std::sort(rows.begin(), rows.end());
            const TranscriptPtr some(new Transcript::Result(whole));
            some->blocks.clear();
            for (int j = 0; j < rows.size(); ++j) {
                some->blocks.append(whole.blocks.at(rows.at(j)));
            }
            all.insert(item.episodeId, some);
        }
        QMetaObject::invokeMethod(m_target, "paragraphsRead", Qt::QueuedConnection, Q_ARG(int, m_number),
                                  Q_ARG(TranscriptParagraphs, all));
    }

private:
    QObject *m_target;
    int m_number;
    QList<Item> m_items;
};

int outcomeOf(int error)
{
    switch (error) {
    case TranscriptLoader::NoError:
    case TranscriptLoader::NotModified: return TranscriptManager::Done;
    case TranscriptLoader::NoConnection: return TranscriptManager::Offline;
    case TranscriptLoader::ServerError:
    case TranscriptLoader::Timeout: return TranscriptManager::NotNow;
    default: return TranscriptManager::NotThere;
    }
}

const int ListDelayMs = 5000;

} // namespace

TranscriptManager::TranscriptManager(Database *database, const QString &folder, const PasswordOf &passwordOf, QObject *parent,
                                     const QString &indexFolder)
    : QObject(parent)
    , m_database(database)
    , m_network(new QNetworkAccessManager(this))
    , m_passwordOf(passwordOf)
    , m_store(folder)
    , m_index(indexFolder)
    , m_searcher(m_index)
    , m_listTimer(new QTimer(this))
{
    qRegisterMetaType<TranscriptPtr>("TranscriptPtr");
    qRegisterMetaType<TranscriptParagraphs>("TranscriptParagraphs");
    NetworkAccess::keepAccessible(m_network);
    m_pool.setMaxThreadCount(1);
    m_listTimer->setSingleShot(true);
    m_listTimer->setInterval(ListDelayMs);
    connect(m_listTimer, &QTimer::timeout, this, [this]() { m_store.endBatch(); });
}

TranscriptManager::~TranscriptManager()
{
    const QList<qint64> ids = m_jobs.keys();
    for (int i = 0; i < ids.size(); ++i) {
        dropJob(ids.at(i));
    }
    m_pool.clear();
    m_pool.waitForDone();
    if (m_store.inBatch()) {
        m_store.endBatch();
    }
}

// Opened with the first use
TranscriptStore &TranscriptManager::store()
{
    if (!m_opened) {
        m_opened = true;
        if (!m_store.open()) {
            qWarning("Transcripts: the list of the files could not be read; they are found by their names");
        }
        adoptStrays();
    }
    return m_store;
}

void TranscriptManager::adoptStrays()
{
    const QSet<QString> strays = m_store.strays().toSet();
    if (strays.isEmpty()) {
        return;
    }
    const bool batch = m_store.inBatch();
    m_store.beginBatch();
    QSqlQuery q(m_database->handle());
    q.setForwardOnly(true);
    q.exec(QStringLiteral("SELECT p.url, e.guid FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"));
    while (q.next()) {
        if (strays.contains(TranscriptStore::key(q.value(0).toString(), q.value(1).toString()))) {
            m_store.adopt(q.value(0).toString(), q.value(1).toString());
        }
    }
    if (!batch) {
        m_store.endBatch();
    }
    m_searchItemsKnown = false;
}

TranscriptManager::Info TranscriptManager::info(qint64 episodeId)
{
    Info info;
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id) {
        return info;
    }
    const PodcastRow p = m_database->podcast(e.podcastId);
    const QList<TranscriptOffer> offers = m_database->transcriptOffers(episodeId);
    const int best = Transcript::bestOffer(offers, p.language);
    if (best >= 0) {
        info.offered = true;
        info.state = Offered;
        info.format = Transcript::formatOf(offers.at(best).type, offers.at(best).url);
        info.language = offers.at(best).language;
        info.host = QUrl(offers.at(best).url).host();
    }
    const TranscriptStore::Entry entry = store().entry(p.url, e.guid);
    if (entry.isValid()) {
        info.stored = true;
        info.state = Stored;
        info.own = entry.source == TranscriptStore::Manual;
        info.format = entry.format;
        info.language = entry.language;
        if (!info.own && !entry.url.isEmpty()) {
            info.host = QUrl(entry.url).host();
        }
    }
    if (m_jobs.contains(episodeId)) {
        info.state = Loading;
    }
    return info;
}

TranscriptManager::State TranscriptManager::state(qint64 episodeId, const QString &feedUrl, const QString &guid)
{
    if (m_jobs.contains(episodeId)) {
        return Loading;
    }
    if (store().contains(feedUrl, guid)) {
        return Stored;
    }
    return Transcript::bestOffer(m_database->transcriptOffers(episodeId), QString()) >= 0 ? Offered : None;
}

void TranscriptManager::load(qint64 episodeId)
{
    const QHash<qint64, Job>::iterator job = m_jobs.find(episodeId);
    if (job != m_jobs.end()) {
        job.value().quiet = false;      // (474) now somebody waits for it
        job.value().entry.byItself = false;
        return;
    }
    begin(episodeId, false, false);
}

bool TranscriptManager::loadQuietly(qint64 episodeId, bool byItself)
{
    if (m_jobs.contains(episodeId)) {
        return false;
    }
    const EpisodeRow e = m_database->episode(episodeId);
    return e.id && !store().contains(m_database->podcast(e.podcastId).url, e.guid) && begin(episodeId, true, byItself);
}

bool TranscriptManager::begin(qint64 episodeId, bool quiet, bool byItself)
{
    const EpisodeRow e = m_database->episode(episodeId);
    const PodcastRow p = m_database->podcast(e.podcastId);
    const QList<TranscriptOffer> offers = m_database->transcriptOffers(episodeId);
    const int best = Transcript::bestOffer(offers, p.language);
    if (!e.id || best < 0) {
        if (!quiet) {
            emit failed(episodeId, LoadFailure, TranscriptLoader::BadAddress, 0);
        }
        return false;
    }
    const TranscriptStore::Entry known = store().entry(p.url, e.guid);
    if (known.isValid() && known.source == TranscriptStore::Manual) {
        return false;     // never replaced by one of the feed
    }
    TranscriptLoader::Request request;
    request.url = offers.at(best).url;
    request.feedUrl = p.url;
    request.user = p.authUser;
    if (!p.authUser.isEmpty() && m_passwordOf) {
        request.password = m_passwordOf(p.id);
    }
    // Only for an intact file: with a damaged one "not modified" would be no help
    if (known.isValid() && known.url == request.url && !known.sha256.isEmpty()
            && known.sha256 == QString::fromLatin1(QCryptographicHash::hash(store().data(p.url, e.guid),
                                                                            QCryptographicHash::Sha256).toHex())) {
        request.etag = known.etag;
        request.lastModified = known.lastModified;
    }

    Job job;
    job.quiet = quiet;
    job.entry.byItself = byItself;
    job.entry.feedUrl = p.url;
    job.entry.guid = e.guid;
    job.entry.source = TranscriptStore::Feed;
    job.entry.format = Transcript::formatOf(offers.at(best).type, offers.at(best).url);
    job.entry.url = request.url;
    job.entry.language = offers.at(best).language;
    job.loader = new TranscriptLoader(m_network, request, this);
    m_jobs.insert(episodeId, job);
    connect(job.loader.data(), &TranscriptLoader::progress, this, [this, episodeId](qint64 received, qint64 total) {
        emit progress(episodeId, received, total);
    });
    connect(job.loader.data(), &TranscriptLoader::finished, this,
            [this, episodeId](int error, const TranscriptLoader::Answer &answer) { onLoaded(episodeId, error, answer); });
    job.loader->start();
    emit changed(episodeId);
    return true;
}

void TranscriptManager::onLoaded(qint64 episodeId, int error, const TranscriptLoader::Answer &answer)
{
    if (!m_jobs.contains(episodeId)) {
        return;
    }
    if (error != TranscriptLoader::NoError) {
        const int status = answer.status;       // answer belongs to the loader, which goes now
        if (error != TranscriptLoader::NotModified) {
            qWarning("Transcripts: episode %lld not loaded, reason %d, HTTP %d", (long long)episodeId, error, status);
        }
        const Job job = m_jobs.value(episodeId);
        dropJob(episodeId);
        if (error == TranscriptLoader::NotModified) {
            store().setByItself(job.entry.feedUrl, job.entry.guid, false);      // (474) asked for by hand
        }
        emit changed(episodeId);
        if (!job.quiet && error == TranscriptLoader::NotModified) {
            emit unchanged(episodeId);
        } else if (!job.quiet) {
            emit failed(episodeId, LoadFailure, error, status);
        }
        emit ended(episodeId, outcomeOf(error));
        return;
    }
    Job &job = m_jobs[episodeId];
    job.data = answer.data;
    job.entry.etag = answer.etag;
    job.entry.lastModified = answer.lastModified;
    job.number = ++m_number;
    if (job.loader) {
        job.loader->deleteLater();
        job.loader = nullptr;
    }
    ReadJob *read = new ReadJob(this, job.number, QString(), job.data, job.entry.format);
    read->keep(store().folder(), TranscriptStore::key(job.entry.feedUrl, job.entry.guid), m_index);
    m_pool.start(read);
}

void TranscriptManager::onRead(int number, const TranscriptPtr &transcript)
{
    qint64 episodeId = 0;
    for (QHash<qint64, Job>::const_iterator it = m_jobs.constBegin(); it != m_jobs.constEnd(); ++it) {
        if (it.value().number == number) {
            episodeId = it.key();
        }
    }
    if (!episodeId && number == m_fileNumber) {
        m_fileTranscript = transcript;
        emit fileRead(number, transcript);
        return;
    }
    if (!episodeId) {
        emit opened(number, transcript);    // a stored one, or a load that was cancelled (nobody waits)
        return;
    }
    Job job = m_jobs.value(episodeId);
    dropJob(episodeId);
    if (transcript->error != Transcript::NoError) {
        qWarning("Transcripts: the file for episode %lld is no transcript, reason %d", (long long)episodeId, int(transcript->error));
        emit changed(episodeId);
        if (!job.quiet) {
            emit failed(episodeId, FileFailure, int(transcript->error), 0);
        }
        emit ended(episodeId, NotThere);
        return;
    }
    // The podcast may have gone or moved to another address meanwhile
    const EpisodeRow e = m_database->episode(episodeId);
    const QString ready = ReadJob::newFile(store().folder(), TranscriptStore::key(job.entry.feedUrl, job.entry.guid));
    if (!e.id || e.guid != job.entry.guid) {
        QFile::remove(ready);
        emit changed(episodeId);
        emit ended(episodeId, Dropped);
        return;
    }
    job.entry.feedUrl = m_database->podcast(e.podcastId).url;
    job.entry.format = transcript->format;      // the content decides
    QString error;
    if (job.quiet) {
        writeListLater();       // (474) not the whole list for each of hundreds
    }
    const bool ok = store().save(job.entry, job.data, &error, QFile::exists(ready) ? ready : QString());
    m_searchItemsKnown = false;
    if (!ok) {
        QFile::remove(ready);
        qWarning("Transcripts: episode %lld not stored: %s", (long long)episodeId, qPrintable(error));
    }
    emit changed(episodeId);
    if (ok) {
        m_database->setTranscriptMark(episodeId, Database::NoTranscriptMark);
        emit stored(episodeId);
    } else if (!job.quiet) {
        emit storeFailed(episodeId, error);
    }
    emit ended(episodeId, ok ? Done : NoRoom);
}

// (474) The files are found by their names if the app ends before the list is written
void TranscriptManager::writeListLater()
{
    store().beginBatch();
    if (!m_listTimer->isActive()) {
        m_listTimer->start();
    }
}

QSet<QString> TranscriptManager::busyHosts() const
{
    QSet<QString> hosts;
    for (QHash<qint64, Job>::const_iterator it = m_jobs.constBegin(); it != m_jobs.constEnd(); ++it) {
        hosts.insert(QUrl(it.value().entry.url).host().toLower());
    }
    return hosts;
}

void TranscriptManager::dropJob(qint64 episodeId)
{
    const Job job = m_jobs.take(episodeId);
    if (job.loader) {
        job.loader->disconnect(this);
        job.loader->cancel();
        job.loader->deleteLater();
    }
}

void TranscriptManager::cancel(qint64 episodeId)
{
    if (m_jobs.contains(episodeId)) {
        // (474) One that was begun without a tap does not begin again by itself
        const bool quiet = m_jobs.value(episodeId).quiet;
        dropJob(episodeId);
        if (quiet) {
            m_database->setTranscriptMark(episodeId, Database::TranscriptCleared);
        }
        emit changed(episodeId);
        emit ended(episodeId, Dropped);
    }
}

void TranscriptManager::giveUp(qint64 episodeId)
{
    if (m_jobs.contains(episodeId) && m_jobs.value(episodeId).quiet) {
        dropJob(episodeId);
        emit changed(episodeId);
    }
}

bool TranscriptManager::remove(qint64 episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id) {
        return false;
    }
    const bool loading = m_jobs.contains(episodeId);
    dropJob(episodeId);
    const bool ok = store().remove(m_database->podcast(e.podcastId).url, e.guid);
    if (ok) {
        m_database->setTranscriptMark(episodeId, Database::TranscriptRemoved);
    }
    m_searchItemsKnown = false;
    emit changed(episodeId);
    if (loading) {
        emit ended(episodeId, Dropped);
    }
    return ok;
}

int TranscriptManager::removeLoaded()
{
    const QList<TranscriptStore::Entry> loaded = store().loaded();
    QList<QPair<QString, QString> > keys;
    for (int i = 0; i < loaded.size(); ++i) {
        keys.append(qMakePair(loaded.at(i).feedUrl, loaded.at(i).guid));
    }
    const QList<qint64> ids = m_database->episodeIds(keys);
    int removed = 0;
    QList<qint64> gone;
    store().beginBatch();
    m_database->handle().transaction();
    for (int i = 0; i < loaded.size(); ++i) {
        if (store().remove(loaded.at(i).feedUrl, loaded.at(i).guid)) {
            ++removed;
            if (ids.at(i) > 0) {
                m_database->setTranscriptMark(ids.at(i), Database::TranscriptCleared);
                gone.append(ids.at(i));
            }
        }
    }
    m_database->handle().commit();
    store().endBatch();
    m_searchItemsKnown = false;
    tidyIndex();
    for (int i = 0; i < gone.size(); ++i) {
        emit changed(gone.at(i));
    }
    return removed;
}

// The next search would do it, too, but the space is to be free now
void TranscriptManager::tidyIndex()
{
    const QList<TranscriptStore::Entry> all = store().entries();
    QSet<QString> keys;
    for (int i = 0; i < all.size(); ++i) {
        keys.insert(TranscriptStore::key(all.at(i).feedUrl, all.at(i).guid));
    }
    m_index.removeOthers(keys);
}

int TranscriptManager::expire(qint64 before)
{
    QList<TranscriptStore::Entry> old;
    QList<QPair<QString, QString> > keys;
    const QList<TranscriptStore::Entry> loaded = store().loaded();
    for (int i = 0; i < loaded.size(); ++i) {
        if (loaded.at(i).byItself && loaded.at(i).added > 0 && loaded.at(i).added < before) {
            old.append(loaded.at(i));
            keys.append(qMakePair(loaded.at(i).feedUrl, loaded.at(i).guid));
        }
    }
    const QList<qint64> ids = m_database->episodeIds(keys);
    int removed = 0;
    for (int i = 0; i < old.size(); ++i) {
        const EpisodeRow e = ids.at(i) > 0 ? m_database->episode(ids.at(i)) : EpisodeRow();
        if (!e.id || e.downloaded || e.favorite || e.bookmarkCount > 0 || e.played || e.position > 0 || e.lastPlayed > 0) {
            continue;
        }
        if (store().remove(old.at(i).feedUrl, old.at(i).guid)) {
            ++removed;
            m_database->setTranscriptMark(e.id, Database::TranscriptCleared);
            emit changed(e.id);
        }
    }
    if (removed > 0) {
        m_searchItemsKnown = false;
        tidyIndex();
        qInfo("Transcripts: removed %d that were loaded by themselves and not used", removed);
    }
    return removed;
}

int TranscriptManager::countOf(qint64 podcastId)
{
    const QString feedUrl = m_database->feedState(podcastId).url;
    const QList<TranscriptStore::Entry> all = store().entries();
    int count = 0;
    for (int i = 0; i < all.size(); ++i) {
        count += all.at(i).feedUrl == feedUrl ? 1 : 0;
    }
    return count;
}

const QList<TranscriptSearcher::Item> &TranscriptManager::searchItems()
{
    if (m_searchItemsKnown) {
        return m_searchItems;
    }
    const QList<TranscriptStore::Entry> all = store().entries();
    QList<QPair<QString, QString> > keys;
    for (int i = 0; i < all.size(); ++i) {
        keys.append(qMakePair(all.at(i).feedUrl, all.at(i).guid));
    }
    QHash<qint64, qint64> published;
    const QList<qint64> ids = m_database->episodeIds(keys, &published);
    m_searchItems.clear();
    for (int i = 0; i < all.size(); ++i) {
        if (ids.at(i) > 0) {
            TranscriptSearcher::Item item;
            item.episodeId = ids.at(i);
            item.key = TranscriptStore::key(all.at(i).feedUrl, all.at(i).guid);
            item.path = store().filePath(all.at(i).feedUrl, all.at(i).guid);
            item.format = all.at(i).format;
            m_searchItems.append(item);
        }
    }
    std::sort(m_searchItems.begin(), m_searchItems.end(),
              [&published](const TranscriptSearcher::Item &a, const TranscriptSearcher::Item &b) {
        const qint64 pa = published.value(a.episodeId);
        const qint64 pb = published.value(b.episodeId);
        return pa != pb ? pa > pb : a.episodeId > b.episodeId;
    });
    m_searchItemsKnown = true;
    return m_searchItems;
}

TranscriptPtr TranscriptManager::readNow(qint64 episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    const QString feedUrl = m_database->podcast(e.podcastId).url;
    const TranscriptStore::Entry entry = e.id ? store().entry(feedUrl, e.guid) : TranscriptStore::Entry();
    if (!entry.isValid()) {
        return TranscriptPtr();
    }
    const TranscriptPtr transcript(new Transcript::Result(Transcript::parse(store().data(feedUrl, e.guid), entry.format)));
    return transcript->error == Transcript::NoError ? transcript : TranscriptPtr();
}

int TranscriptManager::readParagraphs(const QHash<qint64, QList<int> > &seconds)
{
    QList<ParagraphJob::Item> items;
    for (QHash<qint64, QList<int> >::const_iterator it = seconds.constBegin(); it != seconds.constEnd(); ++it) {
        const EpisodeRow e = m_database->episode(it.key());
        const QString feedUrl = e.id ? m_database->podcast(e.podcastId).url : QString();
        const TranscriptStore::Entry entry = e.id ? store().entry(feedUrl, e.guid) : TranscriptStore::Entry();
        if (entry.isValid()) {
            ParagraphJob::Item item;
            item.episodeId = it.key();
            item.path = store().filePath(feedUrl, e.guid);
            item.format = entry.format;
            item.seconds = it.value();
            items.append(item);
        }
    }
    const int number = ++m_number;
    m_pool.start(new ParagraphJob(this, number, items));
    return number;
}

int TranscriptManager::open(qint64 episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    const QString feedUrl = m_database->podcast(e.podcastId).url;
    const QString path = e.id ? store().filePath(feedUrl, e.guid) : QString();
    if (path.isEmpty()) {
        return 0;
    }
    const int number = ++m_number;
    m_pool.start(new ReadJob(this, number, path, QByteArray(), store().entry(feedUrl, e.guid).format));
    return number;
}

QString TranscriptManager::filePath(qint64 episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    return e.id ? store().filePath(m_database->podcast(e.podcastId).url, e.guid) : QString();
}

int TranscriptManager::readFile(const QString &path)
{
    dropFile(m_fileNumber);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("Transcripts: the chosen file cannot be opened: %s", qPrintable(file.errorString()));
        return 0;
    }
    m_fileData = file.read(Transcript::MaxBytes + 1);
    m_fileNumber = ++m_number;
    m_pool.start(new ReadJob(this, m_fileNumber, QString(), m_fileData, Transcript::formatOf(QString(), path)));
    return m_fileNumber;
}

void TranscriptManager::dropFile(int number)
{
    if (number > 0 && number == m_fileNumber) {
        m_fileNumber = 0;
        m_fileData.clear();
        m_fileTranscript.clear();
    }
}

bool TranscriptManager::useFile(int number, qint64 episodeId, QString *error)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || number <= 0 || number != m_fileNumber || !m_fileTranscript
            || m_fileTranscript->error != Transcript::NoError) {
        *error = QStringLiteral("nothing to store");
        return false;
    }
    const bool loading = m_jobs.contains(episodeId);
    dropJob(episodeId);     // one of the feed is not wanted any more
    TranscriptStore::Entry entry;
    entry.feedUrl = m_database->podcast(e.podcastId).url;
    entry.guid = e.guid;
    entry.source = TranscriptStore::Manual;
    entry.format = m_fileTranscript->format;
    const bool ok = store().save(entry, m_fileData, error);
    m_searchItemsKnown = false;
    if (ok) {
        dropFile(number);
        m_database->setTranscriptMark(episodeId, Database::NoTranscriptMark);
    } else {
        qWarning("Transcripts: the own file for episode %lld not stored: %s", (long long)episodeId, qPrintable(*error));
    }
    emit changed(episodeId);
    if (ok) {
        emit stored(episodeId);
    }
    if (loading) {
        emit ended(episodeId, Dropped);
    }
    return ok;
}

bool TranscriptManager::hasOwn(qint64 podcastId, const QString &guid)
{
    // Asks the database only for the few that can be one
    return store().mayBeOwn(guid) && store().entry(m_database->feedState(podcastId).url, guid).source == TranscriptStore::Manual;
}

int TranscriptManager::ownCount()
{
    int count = store().ownStrays().size();
    const QList<TranscriptStore::Entry> all = store().entries();
    for (int i = 0; i < all.size(); ++i) {
        count += all.at(i).source == TranscriptStore::Manual ? 1 : 0;
    }
    return count;
}

QList<TranscriptManager::BackupItem> TranscriptManager::backupItems(bool loadedToo)
{
    QList<TranscriptStore::Entry> wanted;
    const QList<TranscriptStore::Entry> all = store().entries();
    for (int i = 0; i < all.size(); ++i) {
        if (loadedToo || all.at(i).source == TranscriptStore::Manual) {
            wanted.append(all.at(i));
        }
    }
    // Own files without an entry: which episode they belong to is found by the key
    const QStringList strays = store().ownStrays();
    if (!strays.isEmpty()) {
        QSqlQuery q(m_database->handle());
        q.setForwardOnly(true);
        q.exec(QStringLiteral("SELECT p.url, e.guid FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"));
        while (q.next()) {
            if (strays.contains(TranscriptStore::key(q.value(0).toString(), q.value(1).toString()))) {
                const TranscriptStore::Entry e = store().entry(q.value(0).toString(), q.value(1).toString());
                for (int i = wanted.size() - 1; i >= 0; --i) {
                    if (wanted.at(i).feedUrl == e.feedUrl && wanted.at(i).guid == e.guid) {
                        wanted.removeAt(i);     // a loaded one of the same episode
                    }
                }
                wanted.append(e);
            }
        }
    }
    QList<BackupItem> items;
    for (int i = 0; i < wanted.size(); ++i) {
        BackupItem item;
        item.entry = wanted.at(i);
        item.path = store().filePath(item.entry.feedUrl, item.entry.guid);
        items.append(item);
    }
    return items;
}

bool TranscriptManager::writeToBackup(const QString &databaseFile, const QList<BackupItem> &items)
{
    if (items.isEmpty()) {
        return true;
    }
    // A name of its own: two threads may do this at the same time
    const QString connection = QStringLiteral("transcripts-backup-") + QUuid::createUuid().toString();
    bool ok = false;
    {
        QSqlDatabase file = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        file.setDatabaseName(databaseFile);
        if (file.open()) {
            QSqlQuery q(file);
            // No files beside the copy: it is renamed afterwards
            ok = q.exec(QStringLiteral("PRAGMA journal_mode=DELETE"));
            q.finish();
            ok = ok && file.transaction();
            ok = ok && q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS backup_transcripts (feed TEXT NOT NULL,"
                                             " guid TEXT NOT NULL, own INTEGER NOT NULL, format TEXT NOT NULL,"
                                             " url TEXT NOT NULL, language TEXT NOT NULL, added INTEGER NOT NULL,"
                                             " sha256 TEXT NOT NULL, data BLOB NOT NULL, PRIMARY KEY (feed, guid))"));
            for (int i = 0; ok && i < items.size(); ++i) {
                const TranscriptStore::Entry &e = items.at(i).entry;
                QFile text(items.at(i).path);
                const QByteArray data = text.open(QIODevice::ReadOnly) ? text.read(Transcript::MaxBytes + 1) : QByteArray();
                if (data.isEmpty()) {
                    continue;       // the file is gone: no reason to have no backup
                }
                q.prepare(QStringLiteral("INSERT OR REPLACE INTO backup_transcripts"
                                         " (feed, guid, own, format, url, language, added, sha256, data)"
                                         " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
                // "" and not NULL for empty texts
                q.addBindValue(QLatin1String("") + e.feedUrl);
                q.addBindValue(QLatin1String("") + e.guid);
                q.addBindValue(e.source == TranscriptStore::Manual ? 1 : 0);
                q.addBindValue(Transcript::suffixOf(e.format));
                q.addBindValue(QLatin1String("") + e.url);
                q.addBindValue(QLatin1String("") + e.language);
                q.addBindValue(e.added);
                q.addBindValue(QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex()));
                q.addBindValue(qCompress(data, 3));
                ok = q.exec();
            }
            if (!ok) {
                qWarning("Transcripts: not in the backup: %s", qPrintable(q.lastError().text()));
            }
            q.finish();
            if (ok) {
                ok = file.commit();
            }
            if (!ok) {
                file.rollback();
            }
            file.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return ok;
}

int TranscriptManager::takeFromBackup()
{
    m_searchItemsKnown = false;     // (474) other episodes now
    if (m_opened) {
        adoptStrays();      // (470) other episodes now
    }
    QSqlQuery q(m_database->handle());
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'backup_transcripts'")) || !q.next()) {
        return 0;
    }
    q.finish();
    if (!q.exec(QStringLiteral("SELECT feed, guid, own, format, url, language, added, sha256, data FROM backup_transcripts"))) {
        return 0;
    }
    int taken = 0;
    bool ok = true;
    store().beginBatch();
    while (ok && q.next()) {
        TranscriptStore::Entry e;
        e.feedUrl = q.value(0).toString();
        e.guid = q.value(1).toString();
        e.source = q.value(2).toInt() == 1 ? TranscriptStore::Manual : TranscriptStore::Feed;
        e.format = Transcript::formatOf(QString(), QStringLiteral("t.") + q.value(3).toString());
        e.url = q.value(4).toString();
        e.language = q.value(5).toString();
        e.added = q.value(6).toLongLong();
        const TranscriptStore::Entry there = store().entry(e.feedUrl, e.guid);
        if (there.isValid() && (there.source == TranscriptStore::Manual || e.source == TranscriptStore::Feed)) {
            continue;
        }
        // The first four bytes say how long the text is: never unpack more than a transcript can be
        const QByteArray packed = q.value(8).toByteArray();
        const uchar *head = reinterpret_cast<const uchar *>(packed.constData());
        const quint32 size = packed.size() < 5 ? 0 : (quint32(head[0]) << 24 | quint32(head[1]) << 16 | quint32(head[2]) << 8 | head[3]);
        const QByteArray data = size > 0 && size <= quint32(Transcript::MaxBytes) ? qUncompress(packed) : QByteArray();
        if (data.isEmpty() || e.format == Transcript::Unknown || e.format == Transcript::Unsupported
                || QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex()) != q.value(7).toString()) {
            qWarning("Transcripts: one in the backup is damaged and was left out");
            continue;
        }
        QString error;
        ok = store().save(e, data, &error);
        if (ok) {
            ++taken;
        } else {
            qWarning("Transcripts: not taken from the backup: %s", qPrintable(error));
        }
    }
    if (ok && q.lastError().isValid()) {
        qWarning("Transcripts: the backup could not be read to the end: %s", qPrintable(q.lastError().text()));
        ok = false;
    }
    q.finish();
    ok = store().endBatch() && ok;
    // No space left: the table stays, the next start tries again
    if (ok && !q.exec(QStringLiteral("DROP TABLE backup_transcripts"))) {
        qWarning("Transcripts: the table of the backup stays: %s", qPrintable(q.lastError().text()));
        ok = false;
    }
    // The space goes back too, else every later backup would be as large
    if (ok && q.exec(QStringLiteral("PRAGMA freelist_count")) && q.next() && q.value(0).toInt() > 250) {
        q.finish();
        if (!q.exec(QStringLiteral("VACUUM"))) {
            qWarning("Transcripts: the database keeps its size: %s", qPrintable(q.lastError().text()));
        }
    }
    if (taken > 0) {
        qInfo("Transcripts: %d taken from the backup", taken);
    }
    return taken;
}

void TranscriptManager::feedMoved(qint64 podcastId, const QString &oldUrl, const QString &newUrl)
{
    m_searchItemsKnown = false;
    if (!store().feedMoved(oldUrl, newUrl, m_database->episodeGuids(podcastId))) {
        qWarning("Transcripts: not all files could follow the new address of podcast %lld", (long long)podcastId);
    }
}

void TranscriptManager::guidChanged(qint64 podcastId, const QString &oldGuid, const QString &newGuid)
{
    m_searchItemsKnown = false;
    // One loaded from the feed can be loaded again
    if (store().mayBeOwn(oldGuid) && !store().guidChanged(m_database->feedState(podcastId).url, oldGuid, newGuid)) {
        qWarning("Transcripts: the file of an episode of podcast %lld could not follow its new id", (long long)podcastId);
    }
}

int TranscriptManager::cleanUp()
{
    m_searchItemsKnown = false;     // (474) called when episodes are gone
    const QList<TranscriptStore::Entry> loaded = store().loaded();
    QSet<QString> used;
    for (int i = 0; i < loaded.size(); ++i) {
        const int known = m_database->hasEpisode(loaded.at(i).feedUrl, loaded.at(i).guid);
        if (known < 0) {
            return 0;       // the database could not be asked: nothing is removed
        }
        if (known > 0) {
            used.insert(TranscriptStore::key(loaded.at(i).feedUrl, loaded.at(i).guid));
        }
    }
    const int removed = loaded.isEmpty() ? 0 : store().removeUnused(used);
    if (removed > 0) {
        tidyIndex();
        qInfo("Transcripts: removed %d loaded transcripts of episodes that are gone", removed);
    }
    return removed;
}
