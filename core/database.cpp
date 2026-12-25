// SPDX-License-Identifier: GPL-3.0-or-later
#include "database.h"

#include <limits>
#include "localfolders.h"
#include "shownoteschapters.h"
#include "sqltext.h"
#include "transcript.h"
#include "urlmask.h"

#include <QCollator>
#include <QCryptographicHash>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPair>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <algorithm>

namespace {

// Must be raised with every new SchemaV* step (130: was left at 8 in 123 -
// a migrated database was refused as "from a newer Sailcast" on the next
// start; tools/sqlcheck.py checks it now)
const int SchemaVersion = 24;

// Schema version 1. Text columns are NOT NULL with '' as default so that
// the code never has to tell NULL and empty apart (exception: last_error,
// where NULL means "no error").
const char *const SchemaV1[] = {
    "CREATE TABLE podcasts ("
    " id INTEGER PRIMARY KEY,"
    " url TEXT NOT NULL UNIQUE,"
    " title TEXT NOT NULL DEFAULT '',"
    " custom_title TEXT NOT NULL DEFAULT '',"
    " link TEXT NOT NULL DEFAULT '',"
    " description TEXT NOT NULL DEFAULT '',"
    " author TEXT NOT NULL DEFAULT '',"
    " cover_url TEXT NOT NULL DEFAULT '',"
    " section TEXT NOT NULL DEFAULT '',"
    " auth_user TEXT NOT NULL DEFAULT '',"
    " etag TEXT NOT NULL DEFAULT '',"
    " last_modified TEXT NOT NULL DEFAULT '',"
    " last_update INTEGER NOT NULL DEFAULT 0,"
    " last_error TEXT,"
    " paused INTEGER NOT NULL DEFAULT 0,"
    " added INTEGER NOT NULL DEFAULT 0)",

    "CREATE TABLE episodes ("
    " id INTEGER PRIMARY KEY,"
    " podcast_id INTEGER NOT NULL REFERENCES podcasts(id) ON DELETE CASCADE,"
    " guid TEXT NOT NULL,"
    " url TEXT NOT NULL DEFAULT '',"
    " title TEXT NOT NULL DEFAULT '',"
    " description TEXT NOT NULL DEFAULT '',"
    " description_html TEXT NOT NULL DEFAULT '',"
    " link TEXT NOT NULL DEFAULT '',"
    " mime_type TEXT NOT NULL DEFAULT '',"
    " file_size INTEGER NOT NULL DEFAULT 0,"
    " published INTEGER NOT NULL DEFAULT 0,"
    " duration INTEGER NOT NULL DEFAULT 0,"
    " image_url TEXT NOT NULL DEFAULT '',"
    " chapters_url TEXT NOT NULL DEFAULT '',"
    " chapter_count INTEGER NOT NULL DEFAULT 0,"
    " meta_hash TEXT NOT NULL DEFAULT '',"
    " is_new INTEGER NOT NULL DEFAULT 0,"
    " played INTEGER NOT NULL DEFAULT 0,"
    " position INTEGER NOT NULL DEFAULT 0,"
    " position_updated INTEGER NOT NULL DEFAULT 0,"
    " last_played INTEGER NOT NULL DEFAULT 0,"
    " download_state INTEGER NOT NULL DEFAULT 0,"
    " download_path TEXT NOT NULL DEFAULT '',"
    " added INTEGER NOT NULL DEFAULT 0,"
    " UNIQUE(podcast_id, guid))",

    "CREATE INDEX episodes_by_podcast ON episodes(podcast_id, published DESC)",
    "CREATE INDEX episodes_by_date ON episodes(published DESC)",
    "CREATE INDEX episodes_unplayed ON episodes(podcast_id, played)",

    "CREATE TABLE chapters ("
    " episode_id INTEGER NOT NULL REFERENCES episodes(id) ON DELETE CASCADE,"
    " start_ms INTEGER NOT NULL,"
    " title TEXT NOT NULL DEFAULT '',"
    " href TEXT NOT NULL DEFAULT '',"
    " image TEXT NOT NULL DEFAULT '')",

    "CREATE INDEX chapters_by_episode ON chapters(episode_id, start_ms)",
    nullptr
};

// Schema version 2: settings and sync (stage 2)
const char *const SchemaV2[] = {
    "CREATE TABLE settings ("
    " key TEXT PRIMARY KEY,"
    " value TEXT NOT NULL DEFAULT '')",

    // Subscription changes not yet uploaded: one row per feed URL with the
    // latest change ("add" or "remove")
    "CREATE TABLE sync_subscriptions ("
    " url TEXT PRIMARY KEY,"
    " kind TEXT NOT NULL,"
    " created INTEGER NOT NULL DEFAULT 0)",

    // Episode actions not yet uploaded (only the latest per episode is kept)
    "CREATE TABLE sync_outbox ("
    " id INTEGER PRIMARY KEY,"
    " podcast_url TEXT NOT NULL DEFAULT '',"
    " episode_url TEXT NOT NULL DEFAULT '',"
    " guid TEXT NOT NULL DEFAULT '',"
    " action TEXT NOT NULL DEFAULT '',"
    " timestamp INTEGER NOT NULL DEFAULT 0,"
    " started INTEGER NOT NULL DEFAULT -1,"
    " position INTEGER NOT NULL DEFAULT -1,"
    " total INTEGER NOT NULL DEFAULT -1)",

    // Episode actions received from the server that did not match an
    // episode yet (e.g. the feed was not loaded yet)
    "CREATE TABLE sync_pending ("
    " id INTEGER PRIMARY KEY,"
    " podcast_url TEXT NOT NULL DEFAULT '',"
    " episode_url TEXT NOT NULL DEFAULT '',"
    " guid TEXT NOT NULL DEFAULT '',"
    " action TEXT NOT NULL DEFAULT '',"
    " timestamp INTEGER NOT NULL DEFAULT 0,"
    " started INTEGER NOT NULL DEFAULT -1,"
    " position INTEGER NOT NULL DEFAULT -1,"
    " total INTEGER NOT NULL DEFAULT -1,"
    " received INTEGER NOT NULL DEFAULT 0)",

    "CREATE INDEX episodes_by_guid ON episodes(guid)",
    "CREATE INDEX episodes_by_url ON episodes(url)",
    nullptr
};

// Schema version 3: downloads and archive (stage 3). download_state and
// download_path exist since version 1.
const char *const SchemaV3[] = {
    "ALTER TABLE podcasts ADD COLUMN archived INTEGER NOT NULL DEFAULT 0",
    "ALTER TABLE podcasts ADD COLUMN archive_folder TEXT NOT NULL DEFAULT ''",
    "ALTER TABLE episodes ADD COLUMN archive_file TEXT NOT NULL DEFAULT ''",
    "CREATE INDEX episodes_downloaded ON episodes(download_state)",
    nullptr
};

// Schema version 4: playlist (stage 4)
const char *const SchemaV4[] = {
    "CREATE TABLE queue ("
    " episode_id INTEGER PRIMARY KEY REFERENCES episodes(id) ON DELETE CASCADE,"
    " position INTEGER NOT NULL)",
    nullptr
};

// Schema version 5: folders for podcasts (45). One folder per podcast
// (folder_id NULL = none); manual_update leaves all podcasts of the folder
// out of "update all". Local only - the sync has no folders.
const char *const SchemaV5[] = {
    "CREATE TABLE folders ("
    " id INTEGER PRIMARY KEY,"
    " name TEXT NOT NULL DEFAULT '',"
    " sort_order INTEGER NOT NULL DEFAULT 0,"
    " manual_update INTEGER NOT NULL DEFAULT 0)",
    "ALTER TABLE podcasts ADD COLUMN folder_id INTEGER REFERENCES folders(id) ON DELETE SET NULL",
    "CREATE INDEX podcasts_folder ON podcasts(folder_id)",
    nullptr
};

// Schema version 6: bookmarks (47) - places in an episode to come back to,
// with an optional note. Local only (the sync has no bookmarks); deleted
// with their episode.
const char *const SchemaV6[] = {
    "CREATE TABLE bookmarks ("
    " id INTEGER PRIMARY KEY,"
    " episode_id INTEGER NOT NULL REFERENCES episodes(id) ON DELETE CASCADE,"
    " position INTEGER NOT NULL DEFAULT 0,"
    " note TEXT NOT NULL DEFAULT '',"
    " created INTEGER NOT NULL DEFAULT 0)",
    "CREATE INDEX bookmarks_episode ON bookmarks(episode_id, position)",
    nullptr
};

// Schema version 7: a name of its own for a bookmark (50), shown instead of
// "Bookmark"; the note stays separate
const char *const SchemaV7[] = {
    "ALTER TABLE bookmarks ADD COLUMN title TEXT NOT NULL DEFAULT ''",
    nullptr
};

// Schema version 8 (83): season and episode number from the feed
// (itunes:/podcast:season, itunes:/podcast:episode), the podcast's
// podcast:funding links as JSON
const char *const SchemaV8[] = {
    "ALTER TABLE episodes ADD COLUMN season INTEGER NOT NULL DEFAULT 0",
    "ALTER TABLE episodes ADD COLUMN episode_number INTEGER NOT NULL DEFAULT 0",
    "ALTER TABLE podcasts ADD COLUMN funding TEXT NOT NULL DEFAULT ''",
    nullptr
};

// Schema version 9 (123): language and categories of a podcast from its
// feed (for "Discover", v2). The validators are cleared so the next update
// reads every feed in full once (a 304 answer would leave them empty).
const char *const SchemaV9[] = {
    "ALTER TABLE podcasts ADD COLUMN language TEXT NOT NULL DEFAULT ''",
    "ALTER TABLE podcasts ADD COLUMN categories TEXT NOT NULL DEFAULT ''",
    "UPDATE podcasts SET etag = '', last_modified = ''",
    nullptr
};

// Schema version 10 (147): "Anhören ohne Abo" - a provisional podcast is
// stored as any other (so player, episode page and podcast page work) but
// hidden from the lists, counts, sync, updates and the profile until it is
// subscribed; removed after 30 days without use.
const char *const SchemaV10[] = {
    "ALTER TABLE podcasts ADD COLUMN provisional INTEGER NOT NULL DEFAULT 0",
    nullptr
};

// Schema version 11 (193): itunes:episodeType ("trailer", "bonus"; empty =
// a normal episode) - "Neu" in English plays a new show's trailer, then its
// first episode. Filled for episodes written from now on.
const char *const SchemaV11[] = {
    "ALTER TABLE episodes ADD COLUMN episode_type TEXT NOT NULL DEFAULT ''",
    nullptr
};

// Schema version 12 (244): podcast:alternateEnclosure - other versions of an
// episode's media (video, HLS), written with the episode on the next feed
// update; and the listening log - seconds really listened (wall clock, so
// at the speed) per day and episode, kept when the episode or podcast goes
// (title stored) for the statistics of 1.4.
const char *const SchemaV12[] = {
    "CREATE TABLE episode_alternates ("
    " episode_id INTEGER NOT NULL REFERENCES episodes(id) ON DELETE CASCADE,"
    " position INTEGER NOT NULL DEFAULT 0,"
    " url TEXT NOT NULL DEFAULT '',"
    " mime_type TEXT NOT NULL DEFAULT '',"
    " length INTEGER NOT NULL DEFAULT 0,"
    " bitrate INTEGER NOT NULL DEFAULT 0,"
    " height INTEGER NOT NULL DEFAULT 0,"
    " title TEXT NOT NULL DEFAULT '',"
    " lang TEXT NOT NULL DEFAULT '',"
    " rel TEXT NOT NULL DEFAULT '',"
    " is_default INTEGER NOT NULL DEFAULT 0)",
    "CREATE INDEX episode_alternates_episode ON episode_alternates(episode_id)",
    "CREATE TABLE listening_log ("
    " day INTEGER NOT NULL,"
    " episode_id INTEGER NOT NULL,"
    " podcast_id INTEGER NOT NULL DEFAULT 0,"
    " podcast_title TEXT NOT NULL DEFAULT '',"
    " seconds INTEGER NOT NULL DEFAULT 0,"
    " PRIMARY KEY (day, episode_id))",
    nullptr
};

// Schema version 13 (245): the listening log also keeps the episode time
// (position progress, so 1 h of episode at 2x = 1 h) next to the wall
// clock - the statistics page of 1.4 decides how to show them.
const char *const SchemaV13[] = {
    "ALTER TABLE listening_log ADD COLUMN media_seconds INTEGER NOT NULL DEFAULT 0",
    nullptr
};

// Schema version 14 (274): when a download was completed (the Downloads page
// sorts by it; the migration fills it for existing downloads with the file's
// modification time), and the channel's podcast:guid and podcast:medium,
// stored only for now (duplicate detection, podroll, Discover filters). The
// validators are cleared so the next update reads every feed in full once.
const char *const SchemaV14[] = {
    "ALTER TABLE episodes ADD COLUMN downloaded_at INTEGER NOT NULL DEFAULT 0",
    "ALTER TABLE podcasts ADD COLUMN podcast_guid TEXT NOT NULL DEFAULT ''",
    "ALTER TABLE podcasts ADD COLUMN medium TEXT NOT NULL DEFAULT ''",
    "UPDATE podcasts SET etag = '', last_modified = ''",
    nullptr
};

// Schema version 15 (275): playlist pins - an episode the user dragged to a
// place by hand keeps it when the playlist is sorted
const char *const SchemaV15[] = {
    "ALTER TABLE queue ADD COLUMN pinned INTEGER NOT NULL DEFAULT 0",
    nullptr
};

// Schema version 16 (286): the playlist entry knows that Auto-Add put it
// there (symbol at the handle); cleared when the user moves, pins or adds
// the episode again by hand
const char *const SchemaV16[] = {
    "ALTER TABLE queue ADD COLUMN auto_added INTEGER NOT NULL DEFAULT 0",
    nullptr
};

// Schema version 17 (325): since when an episode is in the playlist (Unix
// seconds; 0 = before 325, unknown) - only collected for now, for the
// "fill my time" suggestions after 1.4 ("on the playlist for a long time").
// Set when the episode is added; moving, sorting, pins and adding it again
// while it is in the playlist keep it
const char *const SchemaV17[] = {
    "ALTER TABLE queue ADD COLUMN added_at INTEGER NOT NULL DEFAULT 0",
    nullptr
};

// Schema version 18: chapters from the show notes (1.7). A backup of
// schema 18 cannot be restored by 1.6.
const char *const SchemaV18[] = {
    "ALTER TABLE episodes ADD COLUMN chapters_source INTEGER NOT NULL DEFAULT 0",
    "ALTER TABLE episodes ADD COLUMN notes_checked INTEGER NOT NULL DEFAULT 0",
    nullptr
};

// Schema version 19 (434): favorites - episodes the user marked with a heart.
// Local only (not synced), deleted with their episode. 1.7.3 only filled it
// (import from PodQast); the heart and the list "Saved" come with 1.7.4 (445).
// A backup of schema 19 cannot be restored by 1.7.2 or older.
const char *const SchemaV19[] = {
    "CREATE TABLE favorites ("
    " episode_id INTEGER PRIMARY KEY REFERENCES episodes(id) ON DELETE CASCADE,"
    " added INTEGER NOT NULL DEFAULT 0)",
    nullptr
};

// Schema version 20 (457): folders of the favorites. favorite_folders = folders of the
// favorites alone; a favorite moved by hand has fav_folder_id (own folder) or pod_folder_id
// (a folder of the Podcasts page), never both; both empty = in the folder of its podcast.
// Local only. A backup of schema 20 cannot be restored by 1.7.3 or older.
const char *const SchemaV20[] = {
    "CREATE TABLE favorite_folders ("
    " id INTEGER PRIMARY KEY,"
    " name TEXT NOT NULL DEFAULT '',"
    " sort_order INTEGER NOT NULL DEFAULT 0)",
    "ALTER TABLE favorites ADD COLUMN fav_folder_id INTEGER REFERENCES favorite_folders(id) ON DELETE SET NULL",
    "ALTER TABLE favorites ADD COLUMN pod_folder_id INTEGER REFERENCES folders(id) ON DELETE SET NULL",
    nullptr
};

// Schema version 21 (458): the folder of an episode on the Saved page is one for the
// favorite and the bookmarks of the episode: table episode_folders (the marks of schema 20
// were columns of favorites; they are copied and no longer used - SQLite drops columns only
// from 3.35). Local only. A backup of schema 21 cannot be restored by 1.7.3 or older.
const char *const SchemaV21[] = {
    "CREATE TABLE episode_folders ("
    " episode_id INTEGER PRIMARY KEY REFERENCES episodes(id) ON DELETE CASCADE,"
    " fav_folder_id INTEGER REFERENCES favorite_folders(id) ON DELETE SET NULL,"
    " pod_folder_id INTEGER REFERENCES folders(id) ON DELETE SET NULL)",
    "INSERT INTO episode_folders (episode_id, fav_folder_id, pod_folder_id)"
    " SELECT episode_id, fav_folder_id, pod_folder_id FROM favorites"
    " WHERE (fav_folder_id IS NOT NULL OR pod_folder_id IS NOT NULL)"
    " AND (fav_folder_id IS NULL OR fav_folder_id IN (SELECT id FROM favorite_folders))"
    " AND (pod_folder_id IS NULL OR pod_folder_id IN (SELECT id FROM folders))",
    nullptr
};

// Schema version 22 (467): the transcripts a feed offers for an episode (podcast:transcript),
// as compact JSON [{url, type, language, rel}], empty = none. The transcripts themselves are
// files beside the database (TranscriptStore). The validators are cleared so the next update
// reads every feed in full once. A backup of schema 22 cannot be restored by 1.7.3 or older.
const char *const SchemaV22[] = {
    "ALTER TABLE episodes ADD COLUMN transcripts TEXT NOT NULL DEFAULT ''",
    "UPDATE podcasts SET etag = '', last_modified = ''",
    nullptr
};

// Schema version 23 (474): what is known about the transcript of an episode besides the file
// itself (Database::TranscriptMark): removed by hand, not to be had from the server, gone after a
// while. No row = nothing special. The index holds everything the question "which transcripts are
// offered" needs: without it every episode row with its description would be read.
const char *const SchemaV23[] = {
    "CREATE TABLE transcript_marks ("
    " episode_id INTEGER PRIMARY KEY REFERENCES episodes(id) ON DELETE CASCADE,"
    " state INTEGER NOT NULL,"
    " tries INTEGER NOT NULL DEFAULT 0,"
    " at INTEGER NOT NULL)",
    "CREATE INDEX episodes_transcripts ON episodes(podcast_id, published, guid, transcripts) WHERE transcripts <> ''",
    nullptr
};

// Schema version 24 (475): own lists beside the playlist. An episode is in at most one of them:
// queue.list_id (0 = the playlist) says which. The ids are never reused (AUTOINCREMENT), the
// player remembers the list it ran last. rules: empty = filled by hand only (rules come later).
// A backup of schema 24 cannot be restored by 1.7.3 or older.
const char *const SchemaV24[] = {
    "CREATE TABLE lists ("
    " id INTEGER PRIMARY KEY AUTOINCREMENT,"
    " name TEXT NOT NULL DEFAULT '',"
    " sort_order INTEGER NOT NULL DEFAULT 0,"
    " rules TEXT NOT NULL DEFAULT '')",
    "ALTER TABLE queue ADD COLUMN list_id INTEGER NOT NULL DEFAULT 0",
    "CREATE INDEX queue_list ON queue(list_id, position)",
    nullptr
};

// Same rule as gPodder's is_finished(): within the last 10 seconds or 99 %
bool isFinishedPosition(int position, int total)
{
    return position > 0 && total > 0 && (position + 10 >= total || position >= total * 0.99);
}

// Media URL without query string (tracking parameters often change)
QString withoutQuery(const QString &url)
{
    const int question = url.indexOf(QLatin1Char('?'));
    return question < 0 ? url : url.left(question);
}

// The other scheme of a feed URL (http <-> https), empty if neither
QString otherScheme(const QString &url)
{
    if (url.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        return QStringLiteral("http://") + url.mid(8);
    }
    if (url.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)) {
        return QStringLiteral("https://") + url.mid(7);
    }
    return QString();
}

// podcast:funding links as stored in podcasts.funding (83)
QString fundingJson(const QList<ParsedFunding> &funding)
{
    if (funding.isEmpty()) {
        return QString();
    }
    QJsonArray list;
    for (int i = 0; i < funding.size(); ++i) {
        QJsonObject item;
        item.insert(QStringLiteral("url"), funding.at(i).url);
        item.insert(QStringLiteral("title"), funding.at(i).title);
        list.append(item);
    }
    return QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact));
}

// Fingerprint of everything the feed says about an episode: existing
// episodes are only written again when it changes.
QString metaHash(const ParsedEpisode &e)
{
    QCryptographicHash hash(QCryptographicHash::Md5);
    const QStringList fields = QStringList()
            << e.title << e.description << e.descriptionHtml << e.link << e.url
            << e.mimeType << QString::number(e.fileSize) << QString::number(e.published)
            << QString::number(e.duration) << e.imageUrl << e.chaptersUrl;
    for (int i = 0; i < fields.size(); ++i) {
        hash.addData(fields.at(i).toUtf8());
        hash.addData("\x1f", 1);
    }
    // Only when present (83): episodes without them keep their hash, so the
    // new columns do not rewrite every episode once
    if (e.season > 0 || e.episodeNumber > 0) {
        hash.addData(QStringLiteral("s%1e%2").arg(e.season).arg(e.episodeNumber).toUtf8());
    }
    // (193) Likewise the type: only "trailer" and "bonus" count
    if (!e.type.isEmpty()) {
        hash.addData(QStringLiteral("t%1").arg(e.type).toUtf8());
    }
    // (244) Alternative versions, only when there are any
    for (int i = 0; i < e.alternates.size(); ++i) {
        const ParsedAlternate &a = e.alternates.at(i);
        hash.addData(QStringLiteral("a%1|%2|%3|%4").arg(a.url, a.mimeType).arg(a.height).arg(a.title).toUtf8());
    }
    // (467) Transcripts, only when there are any
    for (int i = 0; i < e.transcripts.size(); ++i) {
        const TranscriptOffer &t = e.transcripts.at(i);
        const QStringList parts = QStringList() << t.url << t.type << t.language << t.rel;
        hash.addData("r", 1);
        hash.addData(parts.join(QLatin1Char('|')).toUtf8());
    }
    for (int i = 0; i < e.chapters.size(); ++i) {
        const ParsedChapter &c = e.chapters.at(i);
        hash.addData(QString::number(c.startMs).toUtf8());
        hash.addData(c.title.toUtf8());
        hash.addData(c.href.toUtf8());
        hash.addData(c.image.toUtf8());
        hash.addData("\x1e", 1);
    }
    return QString::fromLatin1(hash.result().toHex());
}

} // namespace

Database::Database()
    : m_connection(QStringLiteral("sailcast-%1").arg(reinterpret_cast<quintptr>(this)))
{
}

Database::~Database()
{
    close();
}

qint64 Database::now()
{
    return QDateTime::currentMSecsSinceEpoch() / 1000;
}

bool Database::fail(const QString &context, const QString &error) const
{
    m_lastError = context + QStringLiteral(": ") + error;
    qWarning("Sailcast database: %s", qPrintable(m_lastError));
    return false;
}

QSqlDatabase Database::handle() const
{
    return QSqlDatabase::database(m_connection, false);
}

bool Database::isOpen() const
{
    return QSqlDatabase::contains(m_connection) && handle().isOpen();
}

int Database::schemaVersion()
{
    return SchemaVersion;
}

void Database::setReadOnly(bool readOnly)
{
    if (isOpen()) {
        exec(readOnly ? QStringLiteral("PRAGMA query_only=ON") : QStringLiteral("PRAGMA query_only=OFF"));
    }
}

// (472) A copy from before every change of the schema stayed for good: six of them were 700 MB
void Database::removeOldCopies(const QString &path)
{
    const QFileInfo file(path);
    const QRegularExpression name(QLatin1Char('^') + QRegularExpression::escape(file.fileName())
                                  + QStringLiteral("\\.before-v([0-9]{1,4})(\\.gz)?$"));      // (473) also packed
    const QStringList files = file.dir().entryList(QDir::Files);
    QMap<int, QStringList> copies;      // both kinds of one: packing was interrupted
    for (int i = 0; i < files.size(); ++i) {
        const QRegularExpressionMatch match = name.match(files.at(i));
        if (match.hasMatch()) {
            copies[match.captured(1).toInt()].append(file.dir().filePath(files.at(i)));
        }
    }
    while (copies.size() > 1) {
        // An empty one (the phone was full) is no reason to delete the one before it
        bool usable = false;
        foreach (const QString &copy, copies.last()) {
            usable = usable || QFileInfo(copy).size() > 0;
        }
        foreach (const QString &copy, usable ? copies.take(copies.firstKey()) : copies.take(copies.lastKey())) {
            QFile::remove(copy);
        }
    }
}

bool Database::open(const QString &path, bool keepCopies)
{
    close();
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
        db.setDatabaseName(path);
        if (!db.open()) {
            return fail(QStringLiteral("open"), db.lastError().text());
        }
    }
    // WAL: readers do not block the writer, fewer fsyncs on feed updates
    exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    exec(QStringLiteral("PRAGMA foreign_keys=ON"));
    if (!migrate(keepCopies)) {
        close();
        return false;
    }
    if (keepCopies) {
        removeOldCopies(path);
    }
    return true;
}

void Database::close()
{
    m_notesShown.clear();   // (1.7)
    if (QSqlDatabase::contains(m_connection)) {
        {
            QSqlDatabase db = QSqlDatabase::database(m_connection, false);
            if (db.isOpen()) {
                db.close();
            }
        }
        QSqlDatabase::removeDatabase(m_connection);
    }
}

bool Database::exec(const QString &sql)
{
    QSqlQuery q(handle());
    if (!q.exec(sql)) {
        return fail(sql.left(60), q.lastError().text());
    }
    return true;
}

bool Database::migrate(bool keepCopies)
{
    QSqlQuery q(handle());
    if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next()) {
        return fail(QStringLiteral("user_version"), q.lastError().text());
    }
    const int version = q.value(0).toInt();
    m_openedSchema = version;
    q.finish();
    if (version > SchemaVersion) {
        return fail(QStringLiteral("migrate"),
                    QStringLiteral("database is from a newer Sailcast (schema %1)").arg(version));
    }

    QSqlDatabase db = handle();
    // (320, code review) An existing database going to a newer schema gets a
    // copy first (once per old version): a failing step leaves the app
    // unusable otherwise, with only the weekly backup behind it
    if (keepCopies && version >= 1 && version < SchemaVersion) {
        const QString file = db.databaseName();
        const QString copy = file + QStringLiteral(".before-v%1").arg(version);
        if (!file.isEmpty() && !QFile::exists(copy) && !QFile::exists(copy + QStringLiteral(".gz"))) {
            exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
            if (!QFile::copy(file, copy)) {
                qWarning("[Database] No copy before the migration from schema %d", version);
            }
        }
    }
    if (version < 1) {
        db.transaction();
        for (int i = 0; SchemaV1[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV1[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 1"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v1"), db.lastError().text());
        }
    }
    if (version < 2) {
        db.transaction();
        for (int i = 0; SchemaV2[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV2[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 2"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v2"), db.lastError().text());
        }
    }
    if (version < 3) {
        db.transaction();
        for (int i = 0; SchemaV3[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV3[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 3"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v3"), db.lastError().text());
        }
    }
    if (version < 4) {
        db.transaction();
        for (int i = 0; SchemaV4[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV4[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 4"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v4"), db.lastError().text());
        }
    }
    if (version < 5) {
        db.transaction();
        for (int i = 0; SchemaV5[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV5[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 5"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v5"), db.lastError().text());
        }
    }
    if (version < 6) {
        db.transaction();
        for (int i = 0; SchemaV6[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV6[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 6"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v6"), db.lastError().text());
        }
    }
    if (version < 7) {
        db.transaction();
        for (int i = 0; SchemaV7[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV7[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 7"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v7"), db.lastError().text());
        }
    }
    if (version < 8) {
        db.transaction();
        for (int i = 0; SchemaV8[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV8[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 8"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v8"), db.lastError().text());
        }
    }
    if (version < 9) {
        db.transaction();
        for (int i = 0; SchemaV9[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV9[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 9"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v9"), db.lastError().text());
        }
    }
    if (version < 10) {
        db.transaction();
        for (int i = 0; SchemaV10[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV10[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 10"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v10"), db.lastError().text());
        }
    }
    if (version < 11) {
        db.transaction();
        for (int i = 0; SchemaV11[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV11[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 11"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v11"), db.lastError().text());
        }
    }
    if (version < 12) {
        db.transaction();
        for (int i = 0; SchemaV12[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV12[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 12"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v12"), db.lastError().text());
        }
    }
    if (version < 13) {
        db.transaction();
        for (int i = 0; SchemaV13[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV13[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 13"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v13"), db.lastError().text());
        }
    }
    if (version < 14) {
        db.transaction();
        for (int i = 0; SchemaV14[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV14[i]))) {
                db.rollback();
                return false;
            }
        }
        // Existing downloads: the file's modification time
        {
            QSqlQuery files(db);
            files.setForwardOnly(true);
            QList<QPair<qint64, qint64> > times;
            if (files.exec(QStringLiteral("SELECT id, download_path FROM episodes WHERE download_state = 2"
                                          " AND download_path != ''"))) {
                while (files.next()) {
                    const QFileInfo info(files.value(1).toString());
                    times.append(qMakePair(files.value(0).toLongLong(),
                                           info.exists() ? qint64(info.lastModified().toMSecsSinceEpoch() / 1000) : qint64(0)));
                }
            }
            for (int i = 0; i < times.size(); ++i) {
                QSqlQuery set(db);
                set.prepare(QStringLiteral("UPDATE episodes SET downloaded_at = ? WHERE id = ?"));
                set.addBindValue(times.at(i).second);
                set.addBindValue(times.at(i).first);
                set.exec();
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 14"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v14"), db.lastError().text());
        }
    }
    if (version < 15) {
        db.transaction();
        for (int i = 0; SchemaV15[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV15[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 15"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v15"), db.lastError().text());
        }
    }
    if (version < 16) {
        db.transaction();
        for (int i = 0; SchemaV16[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV16[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 16"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v16"), db.lastError().text());
        }
    }
    if (version < 17) {
        db.transaction();
        for (int i = 0; SchemaV17[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV17[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 17"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v17"), db.lastError().text());
        }
    }
    if (version < 18) {
        db.transaction();
        for (int i = 0; SchemaV18[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV18[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 18"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v18"), db.lastError().text());
        }
    }
    if (version < 19) {
        db.transaction();
        for (int i = 0; SchemaV19[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV19[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 19"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v19"), db.lastError().text());
        }
    }
    if (version < 20) {
        db.transaction();
        for (int i = 0; SchemaV20[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV20[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 20"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v20"), db.lastError().text());
        }
    }
    if (version < 21) {
        db.transaction();
        for (int i = 0; SchemaV21[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV21[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 21"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v21"), db.lastError().text());
        }
    }
    if (version < 22) {
        db.transaction();
        for (int i = 0; SchemaV22[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV22[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 22"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v22"), db.lastError().text());
        }
    }
    if (version < 23) {
        db.transaction();
        for (int i = 0; SchemaV23[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV23[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 23"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v23"), db.lastError().text());
        }
    }
    if (version < 24) {
        db.transaction();
        for (int i = 0; SchemaV24[i]; ++i) {
            if (!exec(QString::fromLatin1(SchemaV24[i]))) {
                db.rollback();
                return false;
            }
        }
        exec(QStringLiteral("PRAGMA user_version = 24"));
        if (!db.commit()) {
            return fail(QStringLiteral("migrate v24"), db.lastError().text());
        }
    }
    // Future steps: if (version < 25) { ... PRAGMA user_version = 25 ... }
    return true;
}

// --- Subscriptions ---------------------------------------------------------

QString Database::feedKey(const QString &url)
{
    QString text = url.trimmed();
    if (text.isEmpty()) {
        return QString();
    }
    if (text.startsWith(QLatin1String("feed://"), Qt::CaseInsensitive)) {
        text = text.mid(7);
    } else if (text.startsWith(QLatin1String("feed:"), Qt::CaseInsensitive)) {
        text = text.mid(5);
        const int scheme = text.indexOf(QLatin1String("://"));
        if (scheme > 0) {
            text = text.mid(scheme + 3);
        }
    } else {
        const int scheme = text.indexOf(QLatin1String("://"));
        if (scheme > 0 && scheme < 10) {
            text = text.mid(scheme + 3);
        }
    }
    // Percent codes: characters that mean the same written plainly are decoded,
    // the others (/ ? # & + %) stay, with upper-case hex digits
    QString out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('%') && i + 2 < text.size()) {
            bool ok = false;
            const int value = text.mid(i + 1, 2).toInt(&ok, 16);
            if (ok) {
                const QChar d = QChar(value);
                const bool plain = (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z')
                        || (value >= '0' && value <= '9') || QString::fromLatin1("-._~=:@,;!$'()*").contains(d);
                if (plain) {
                    out += d;
                } else {
                    out += QLatin1Char('%') + text.mid(i + 1, 2).toUpper();
                }
                i += 2;
                continue;
            }
        }
        out += c;
    }
    // A slash at the end of the path (before a query)
    const int query = out.indexOf(QLatin1Char('?'));
    QString path = query >= 0 ? out.left(query) : out;
    const QString tail = query >= 0 ? out.mid(query) : QString();
    while (path.endsWith(QLatin1Char('/')) && path.count(QLatin1Char('/')) > 0 && path.size() > 1) {
        path.chop(1);
    }
    return (path + tail).toLower();
}

qint64 Database::findPodcast(const QString &url) const
{
    const QString trimmed = url.trimmed();
    QSqlQuery q(handle());
    // Case-insensitive: other apps sometimes store the same feed with
    // different case (e.g. ".../Wandertag.rss" and ".../wandertag.rss")
    q.prepare(QStringLiteral("SELECT id FROM podcasts WHERE url = ? COLLATE NOCASE"
                             " OR url = ? COLLATE NOCASE LIMIT 1"));
    q.addBindValue(sqlText(trimmed));
    const QString other = otherScheme(trimmed);
    q.addBindValue(sqlText(other.isEmpty() ? trimmed : other));
    if (q.exec() && q.next()) {
        return q.value(0).toLongLong();
    }
    // (434) Another spelling of the same address (%3D and "=", a slash at the end, feed://)
    const QString key = feedKey(trimmed);
    if (key.isEmpty()) {
        return -1;
    }
    // (434, review) The keys of all podcasts are made once and kept while the list of
    // addresses stays the same (one short query per miss instead of a key per podcast:
    // sync actions, Discover rows and the gPodder search ask thousands of times)
    QSqlQuery all(handle());
    all.setForwardOnly(true);
    if (!all.exec(QStringLiteral("SELECT group_concat(id || ' ' || url, char(10))"
                                 " FROM (SELECT id, url FROM podcasts ORDER BY id)")) || !all.next()) {
        return -1;
    }
    const QString list = all.value(0).toString();
    if (list != m_feedKeyList) {
        m_feedKeyList = list;
        m_feedKeys.clear();
        const QStringList rows = list.split(QLatin1Char('\n'), QString::SkipEmptyParts);
        for (int i = 0; i < rows.size(); ++i) {
            const int space = rows.at(i).indexOf(QLatin1Char(' '));
            if (space <= 0) {
                continue;
            }
            const QString rowKey = feedKey(rows.at(i).mid(space + 1));
            if (!rowKey.isEmpty() && !m_feedKeys.contains(rowKey)) {
                m_feedKeys.insert(rowKey, rows.at(i).left(space).toLongLong());   // the oldest one
            }
        }
    }
    return m_feedKeys.value(key, -1);
}

qint64 Database::addPodcast(const QString &url, const QString &title, bool queueForSync, bool provisional)
{
    const QString trimmed = url.trimmed();
    if (trimmed.isEmpty()) {
        fail(QStringLiteral("addPodcast"), QStringLiteral("empty URL"));
        return -1;
    }
    // (478) A folder comes in only by addLocalBook(): an imported list must not name one
    if (LocalFolders::isLocalUrl(trimmed)) {
        fail(QStringLiteral("addPodcast"), QStringLiteral("a folder is not a feed"));
        return -1;
    }
    const qint64 existing = findPodcast(trimmed);
    if (existing >= 0) {
        // Listened to without subscribing (147): subscribing keeps its
        // episodes and listening state, from now on it is a subscription
        if (!provisional && podcast(existing).provisional) {
            QSqlQuery up(handle());
            up.prepare(QStringLiteral("UPDATE podcasts SET provisional = 0, added = ? WHERE id = ?"));
            up.addBindValue(now());
            up.addBindValue(existing);
            if (!up.exec()) {
                fail(QStringLiteral("addPodcast"), up.lastError().text());
                return -1;
            }
            if (queueForSync) {
                queueSubscription(QStringLiteral("add"), podcast(existing).url);
                // What was heard before subscribing goes to the server too
                QSqlQuery heard(handle());
                heard.prepare(QStringLiteral("SELECT id, position, duration, played, last_played FROM episodes"
                                             " WHERE podcast_id = ? AND (played = 1 OR position > 0)"));
                heard.addBindValue(existing);
                QList<QVariantList> rows;
                if (heard.exec()) {
                    while (heard.next()) {
                        rows.append(QVariantList() << heard.value(0) << heard.value(1) << heard.value(2)
                                                   << heard.value(3) << heard.value(4));
                    }
                }
                for (int i = 0; i < rows.size(); ++i) {
                    const QVariantList &r = rows.at(i);
                    const int total = r.at(2).toInt();
                    const int position = r.at(3).toInt() != 0 && total > 0 ? total : r.at(1).toInt();
                    const qint64 when = r.at(4).toLongLong() > 0 ? r.at(4).toLongLong() : now();
                    queueAction(r.at(0).toLongLong(), QStringLiteral("play"), 0, position, total, when);
                }
            }
        }
        return existing;
    }
    // (320, code review) No id of a removed podcast again (INTEGER PRIMARY KEY
    // without AUTOINCREMENT takes max+1 - the listening log, "hidden" and
    // "mark older" entries of the removed one would belong to the new one).
    // No schema step: the highest id ever given is noted in a setting.
    qint64 highest = setting(QStringLiteral("ids.podcastMax")).toLongLong();
    {
        QSqlQuery m(handle());
        if (m.exec(QStringLiteral("SELECT MAX(id) FROM podcasts")) && m.next()) {
            highest = qMax(highest, m.value(0).toLongLong());
        }
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT INTO podcasts (id, url, title, added, provisional) VALUES (?, ?, ?, ?, ?)"));
    q.addBindValue(highest + 1);
    q.addBindValue(sqlText(trimmed));
    q.addBindValue(sqlText(title));
    q.addBindValue(now());
    q.addBindValue(provisional ? 1 : 0);
    if (!q.exec()) {
        fail(QStringLiteral("addPodcast"), q.lastError().text());
        return -1;
    }
    const qint64 id = highest + 1;
    setSetting(QStringLiteral("ids.podcastMax"), QString::number(id));
    if (queueForSync && !provisional) {
        queueSubscription(QStringLiteral("add"), trimmed);
    }
    return id;
}

qint64 Database::findSubscribed(const QString &url) const
{
    // (385) Only the one column: podcast(id) counts episodes, and the search
    // and Discover lists ask for every row (0.66 s after a subscription)
    const qint64 id = findPodcast(url);
    if (id < 0) {
        return -1;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT provisional FROM podcasts WHERE id = ?"));
    q.addBindValue(id);
    return q.exec() && q.next() && q.value(0).toInt() == 0 ? id : -1;
}

QList<qint64> Database::staleProvisional(int days, qint64 keepEpisodeId) const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral(
            "SELECT p.id FROM podcasts p WHERE p.provisional = 1 AND p.added < ?"
            " AND COALESCE((SELECT MAX(e.last_played) FROM episodes e WHERE e.podcast_id = p.id), 0) < ?"
            " AND NOT EXISTS (SELECT 1 FROM episodes e JOIN queue q ON q.episode_id = e.id WHERE e.podcast_id = p.id)"
            " AND NOT EXISTS (SELECT 1 FROM episodes e WHERE e.podcast_id = p.id AND e.id = ?)"
            // (315) A downloaded episode not heard to the end keeps the
            // podcast (it was removed with its file before)
            " AND NOT EXISTS (SELECT 1 FROM episodes e WHERE e.podcast_id = p.id"
            " AND e.download_state = 2 AND e.played = 0)"
            // (320, code review) Bookmarks are the user's own work
            " AND NOT EXISTS (SELECT 1 FROM episodes e JOIN bookmarks b ON b.episode_id = e.id WHERE e.podcast_id = p.id)"
            // (445, review) A favorite (heart) is the user's choice too
            " AND NOT EXISTS (SELECT 1 FROM episodes e JOIN favorites f ON f.episode_id = e.id WHERE e.podcast_id = p.id)"));
    const qint64 limit = now() - qint64(days) * 86400;
    q.addBindValue(limit);
    q.addBindValue(limit);
    q.addBindValue(keepEpisodeId);
    if (q.exec()) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    } else {
        fail(QStringLiteral("staleProvisional"), q.lastError().text());
    }
    return ids;
}

bool Database::removePodcast(qint64 id, bool queueForSync)
{
    const QString url = podcast(id).url;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM podcasts WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        return fail(QStringLiteral("removePodcast"), q.lastError().text());
    }
    const bool removed = q.numRowsAffected() > 0;
    if (removed) {
        changeListRules([id](ListRules *rules) { return rules->removePodcast(id); });     // (476)
    }
    if (removed && queueForSync && !url.isEmpty()) {
        queueSubscription(QStringLiteral("remove"), url);
    }
    return removed;
}

int Database::removeEpisodeSlice(qint64 podcastId, int limit)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM episodes WHERE id IN "
                             "(SELECT id FROM episodes WHERE podcast_id = ? LIMIT ?)"));
    q.addBindValue(podcastId);
    q.addBindValue(qMax(1, limit));
    if (!q.exec()) {
        fail(QStringLiteral("removeEpisodeSlice"), q.lastError().text());
        return -1;
    }
    return q.numRowsAffected();
}

void Database::queuePodcastRemoval(qint64 podcastId)
{
    const PodcastRow row = podcast(podcastId);
    if (row.id && !row.provisional && !row.url.isEmpty()) {
        queueSubscription(QStringLiteral("remove"), row.url);
    }
}

void Database::queuePodcastRemovalUndo(qint64 podcastId)
{
    const PodcastRow row = podcast(podcastId);
    if (row.id && !row.provisional && !row.url.isEmpty()) {
        queueSubscription(QStringLiteral("add"), row.url);
    }
}

void Database::queueRemovePodcast(qint64 podcastId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM queue WHERE episode_id IN (SELECT id FROM episodes WHERE podcast_id = ?)"));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        fail(QStringLiteral("queueRemovePodcast"), q.lastError().text());
    }
}

QList<QPair<qint64, qint64>> Database::caseDuplicates() const
{
    QList<QPair<qint64, qint64>> pairs;
    const QList<PodcastRow> rows = podcasts();
    QHash<QString, int> seen;     // lower-case URL -> index in rows
    QSet<qint64> used;
    for (int i = 0; i < rows.size(); ++i) {
        if (LocalFolders::isLocalUrl(rows.at(i).url)) {
            continue;       // (478) folder names differ in case
        }
        const QString key = feedKey(rows.at(i).url);    // (434) spelling, not only case
        if (key.isEmpty()) {
            continue;
        }
        if (!seen.contains(key)) {
            seen.insert(key, i);
            continue;
        }
        const PodcastRow &a = rows.at(seen.value(key));
        const PodcastRow &b = rows.at(i);
        if (used.contains(a.id) || used.contains(b.id)) {
            continue;
        }
        const bool keepA = a.listenedSeconds > b.listenedSeconds
                || (a.listenedSeconds == b.listenedSeconds && a.id < b.id);
        pairs.append(keepA ? qMakePair(b.id, a.id) : qMakePair(a.id, b.id));
        used.insert(a.id);
        used.insert(b.id);
    }
    return pairs;
}

bool Database::mergePodcasts(qint64 from, qint64 into)
{
    if (from <= 0 || into <= 0 || from == into) {
        return false;
    }
    const PodcastRow source = podcast(from);
    const PodcastRow target = podcast(into);
    if (!source.id || !target.id) {
        return fail(QStringLiteral("mergePodcasts"), QStringLiteral("podcast not found"));
    }
    QSqlDatabase db = handle();

    struct Ep {
        qint64 id; QString guid; QString url; bool played; int position; qint64 positionUpdated;
        qint64 lastPlayed; bool isNew; int downloadState; QString downloadPath; QString archiveFile; int duration;
    };
    const auto load = [&](qint64 podcastId) {
        QList<Ep> list;
        QSqlQuery q(db);
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT id, guid, url, played, position, position_updated, last_played, is_new,"
                                 " download_state, download_path, archive_file, duration FROM episodes WHERE podcast_id = ?"));
        q.addBindValue(podcastId);
        if (q.exec()) {
            while (q.next()) {
                Ep e;
                e.id = q.value(0).toLongLong();
                e.guid = q.value(1).toString();
                e.url = q.value(2).toString();
                e.played = q.value(3).toInt() != 0;
                e.position = q.value(4).toInt();
                e.positionUpdated = q.value(5).toLongLong();
                e.lastPlayed = q.value(6).toLongLong();
                e.isNew = q.value(7).toInt() != 0;
                e.downloadState = q.value(8).toInt();
                e.downloadPath = q.value(9).toString();
                e.archiveFile = q.value(10).toString();
                e.duration = q.value(11).toInt();
                list.append(e);
            }
        }
        return list;
    };
    const QList<Ep> sourceEps = load(from);
    const QList<Ep> targetEps = load(into);
    QHash<QString, int> byGuid;
    QHash<QString, int> byUrl;
    for (int i = 0; i < targetEps.size(); ++i) {
        byGuid.insert(targetEps.at(i).guid, i);
        byUrl.insert(withoutQuery(targetEps.at(i).url), i);
    }

    QList<qint64> changed;      // target episodes whose listening state changed
    m_lastMergeDownloads.clear();
    m_lastMergeGuids.clear();
    db.transaction();
    const auto run = [&](QSqlQuery &q) {
        if (!q.exec()) {
            fail(QStringLiteral("mergePodcasts"), q.lastError().text());
            return false;
        }
        return true;
    };
    for (int i = 0; i < sourceEps.size(); ++i) {
        const Ep &s = sourceEps.at(i);
        int t = byGuid.value(s.guid, -1);
        if (t < 0) {
            t = byUrl.value(withoutQuery(s.url), -1);
        }
        if (t < 0) {
            // Only in the old subscription: the episode moves over (guid
            // not in the target, so the unique key holds)
            QSqlQuery move(db);
            move.prepare(QStringLiteral("UPDATE episodes SET podcast_id = ? WHERE id = ?"));
            move.addBindValue(into);
            move.addBindValue(s.id);
            if (!run(move)) {
                db.rollback();
                return false;
            }
            continue;
        }
        const Ep &m = targetEps.at(t);
        if (s.guid != m.guid) {
            m_lastMergeGuids.append(qMakePair(s.guid, m.guid));
        }
        // Listening state: played wins; else the newer position
        const bool takePlayed = s.played && !m.played;
        const bool takePosition = !m.played && !s.played && s.positionUpdated > m.positionUpdated;
        if (takePlayed || takePosition) {
            QSqlQuery up(db);
            up.prepare(QStringLiteral("UPDATE episodes SET played = ?, position = ?, position_updated = ?,"
                                      " last_played = MAX(last_played, ?), is_new = 0 WHERE id = ?"));
            up.addBindValue(takePlayed ? 1 : 0);
            up.addBindValue(takePlayed ? 0 : s.position);
            up.addBindValue(qMax(s.positionUpdated, m.positionUpdated));
            up.addBindValue(s.lastPlayed);
            up.addBindValue(m.id);
            if (!run(up)) {
                db.rollback();
                return false;
            }
            changed.append(m.id);
        } else if (!s.isNew && m.isNew) {
            QSqlQuery up(db);
            up.prepare(QStringLiteral("UPDATE episodes SET is_new = 0 WHERE id = ?"));
            up.addBindValue(m.id);
            run(up);
        }
        // Download: taken over when the target has none
        if (s.downloadState == 2 && m.downloadState != 2) {
            QSqlQuery dl(db);
            dl.prepare(QStringLiteral("UPDATE episodes SET download_state = ?, download_path = ?, archive_file = ?"
                                      " WHERE id = ?"));
            dl.addBindValue(s.downloadState);
            dl.addBindValue(sqlText(s.downloadPath));
            dl.addBindValue(sqlText(s.archiveFile));
            dl.addBindValue(m.id);
            if (!run(dl)) {
                db.rollback();
                return false;
            }
            m_lastMergeDownloads.append(qMakePair(s.id, m.id));
        }
        // (444, review 1.7.3) Favorites follow the episode (else the cascade of the delete
        // below removes them); one the target has already stays as it is
        QSqlQuery fav(db);
        fav.prepare(QStringLiteral("UPDATE OR IGNORE favorites SET episode_id = ? WHERE episode_id = ?"));
        fav.addBindValue(m.id);
        fav.addBindValue(s.id);
        run(fav);
        // (458) and its folder; the target keeps its own
        QSqlQuery fol(db);
        fol.prepare(QStringLiteral("UPDATE OR IGNORE episode_folders SET episode_id = ? WHERE episode_id = ?"));
        fol.addBindValue(m.id);
        fol.addBindValue(s.id);
        run(fol);
        // (474) and that its transcript was deleted by hand
        QSqlQuery mark(db);
        mark.prepare(QStringLiteral("UPDATE OR IGNORE transcript_marks SET episode_id = ? WHERE episode_id = ?"));
        mark.addBindValue(m.id);
        mark.addBindValue(s.id);
        run(mark);
        // Bookmarks and the listening log follow the episode
        QSqlQuery bm(db);
        bm.prepare(QStringLiteral("UPDATE bookmarks SET episode_id = ? WHERE episode_id = ?"));
        bm.addBindValue(m.id);
        bm.addBindValue(s.id);
        run(bm);
        QSqlQuery log(db);
        log.prepare(QStringLiteral("SELECT day, seconds, media_seconds FROM listening_log WHERE episode_id = ?"));
        log.addBindValue(s.id);
        if (log.exec()) {
            QList<QVariantList> rows;
            while (log.next()) {
                rows.append(QVariantList() << log.value(0) << log.value(1) << log.value(2));
            }
            for (int r = 0; r < rows.size(); ++r) {
                QSqlQuery add(db);
                add.prepare(QStringLiteral("UPDATE listening_log SET seconds = seconds + ?, media_seconds = media_seconds + ?"
                                           " WHERE day = ? AND episode_id = ?"));
                add.addBindValue(rows.at(r).at(1));
                add.addBindValue(rows.at(r).at(2));
                add.addBindValue(rows.at(r).at(0));
                add.addBindValue(m.id);
                if (add.exec() && add.numRowsAffected() > 0) {
                    QSqlQuery del(db);
                    del.prepare(QStringLiteral("DELETE FROM listening_log WHERE day = ? AND episode_id = ?"));
                    del.addBindValue(rows.at(r).at(0));
                    del.addBindValue(s.id);
                    del.exec();
                } else {
                    QSqlQuery mv(db);
                    mv.prepare(QStringLiteral("UPDATE listening_log SET episode_id = ? WHERE day = ? AND episode_id = ?"));
                    mv.addBindValue(m.id);
                    mv.addBindValue(rows.at(r).at(0));
                    mv.addBindValue(s.id);
                    mv.exec();
                }
            }
        }
        // Playlist place, when the target episode is not queued
        QSqlQuery qu(db);
        qu.prepare(QStringLiteral("UPDATE queue SET episode_id = ? WHERE episode_id = ?"
                                  " AND NOT EXISTS (SELECT 1 FROM queue WHERE episode_id = ?)"));
        qu.addBindValue(m.id);
        qu.addBindValue(s.id);
        qu.addBindValue(m.id);
        run(qu);
    }
    // The listening log keeps the podcast (title for gone podcasts)
    QSqlQuery logPodcast(db);
    logPodcast.prepare(QStringLiteral("UPDATE listening_log SET podcast_id = ?, podcast_title = ? WHERE podcast_id = ?"));
    logPodcast.addBindValue(into);
    logPodcast.addBindValue(sqlText(target.title));
    logPodcast.addBindValue(from);
    run(logPodcast);
    // Podcast: folder, own name, archive folder where the target has none
    QSqlQuery pod(db);
    pod.prepare(QStringLiteral("UPDATE podcasts SET"
                               " folder_id = COALESCE(folder_id, (SELECT folder_id FROM podcasts WHERE id = ?)),"
                               " custom_title = CASE WHEN custom_title = '' THEN (SELECT custom_title FROM podcasts WHERE id = ?) ELSE custom_title END,"
                               " archive_folder = CASE WHEN archive_folder = '' THEN (SELECT archive_folder FROM podcasts WHERE id = ?) ELSE archive_folder END"
                               " WHERE id = ?"));
    pod.addBindValue(from);
    pod.addBindValue(from);
    pod.addBindValue(from);
    pod.addBindValue(into);
    if (!run(pod)) {
        db.rollback();
        return false;
    }
    // Per-podcast settings (podcast.<id>.*) where the target has none
    QSqlQuery sets(db);
    sets.prepare(QStringLiteral("INSERT OR IGNORE INTO settings (key, value)"
                                " SELECT 'podcast.' || ? || substr(key, length('podcast.' || ?) + 1), value"
                                " FROM settings WHERE key LIKE 'podcast.' || ? || '.%'"));
    sets.addBindValue(into);
    sets.addBindValue(from);
    sets.addBindValue(from);
    run(sets);
    QSqlQuery dropSets(db);
    dropSets.prepare(QStringLiteral("DELETE FROM settings WHERE key LIKE 'podcast.' || ? || '.%'"));
    dropSets.addBindValue(from);
    run(dropSets);
    // (476) Before the old subscription goes: that would take it out of the rules
    changeListRules([from, into](ListRules *rules) { return rules->replacePodcast(from, into); });
    if (!db.commit()) {
        db.rollback();
        return fail(QStringLiteral("mergePodcasts"), db.lastError().text());
    }
    m_notesShown.clear();   // (1.7) the settings were copied by SQL, not by setSetting
    // The old subscription goes (episodes left there go with it) and is
    // removed on the sync server
    removePodcast(from, true);
    // The changed states for the sync, under the new address
    const qint64 timestamp = now();
    for (int i = 0; i < changed.size(); ++i) {
        const EpisodeRow e = episode(changed.at(i));
        const int position = e.played ? e.duration : e.position;
        queueAction(e.id, QStringLiteral("play"), 0, qMax(0, position), qMax(0, e.duration), timestamp);
    }
    return true;
}

QStringList Database::podcastUrls() const
{
    QStringList urls;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT url FROM podcasts WHERE provisional = 0 AND url NOT LIKE 'file:%' ORDER BY id"))) {
        while (q.next()) {
            urls.append(q.value(0).toString());
        }
    }
    return urls;
}

static const char *const PodcastColumns =
        "SELECT p.id, p.url, COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url),"
        " p.link, p.description, p.author, p.cover_url, p.last_update, p.last_error, p.auth_user,"
        " COUNT(e.id),"
        " SUM(CASE WHEN e.played = 0 THEN 1 ELSE 0 END),"
        " SUM(CASE WHEN e.played = 0 AND e.is_new = 1 THEN 1 ELSE 0 END),"
        " p.archived, p.archive_folder,"
        " SUM(CASE WHEN e.download_state = 2 THEN 1 ELSE 0 END),"
        " SUM(CASE WHEN e.played = 1 THEN e.duration WHEN e.position > 0 THEN e.position ELSE 0 END),"
        " p.paused, COALESCE(p.folder_id, 0),"
        // New episodes arrived after the podcast page was last opened (50).
        // (253) Only while at least one of them is still new and unplayed:
        // before, the dot stayed after those episodes were heard from the
        // New episodes page (forum: zero unplayed but marked); the setting
        // podcast.ID.newAt is no longer needed for it
        " SUM(CASE WHEN e.played = 0 AND e.is_new = 1 AND e.added >"
        " COALESCE((SELECT CAST(value AS INTEGER) FROM settings WHERE key = 'podcast.' || p.id || '.seenAt'), 0)"
        " THEN 1 ELSE 0 END) > 0,"
        " p.funding, p.title, p.custom_title, p.language, p.categories, p.provisional, MAX(e.published), p.added,"
        // (362) Started but not finished - part of the unplayed ones
        " SUM(CASE WHEN e.played = 0 AND e.position > 0 THEN 1 ELSE 0 END),"
        " SUM(e.duration)"      // (478)
        " FROM podcasts p LEFT JOIN episodes e ON e.podcast_id = p.id";

static PodcastRow podcastFromQuery(const QSqlQuery &q)
{
    PodcastRow row;
    row.id = q.value(0).toLongLong();
    row.url = q.value(1).toString();
    row.title = q.value(2).toString();
    row.link = q.value(3).toString();
    row.description = q.value(4).toString();
    row.author = q.value(5).toString();
    row.coverUrl = q.value(6).toString();
    row.lastUpdate = q.value(7).toLongLong();
    row.lastError = q.value(8).toString();
    row.authUser = q.value(9).toString();
    row.episodeCount = q.value(10).toInt();
    row.unplayedCount = q.value(11).toInt();   // NULL (no episodes) -> 0
    row.newCount = q.value(12).toInt();
    row.archived = q.value(13).toInt() != 0;
    row.archiveFolder = q.value(14).toString();
    row.downloadedCount = q.value(15).toInt();
    row.listenedSeconds = q.value(16).toLongLong();
    row.manualUpdate = q.value(17).toInt() != 0;
    row.folderId = q.value(18).toLongLong();
    row.freshEpisodes = q.value(19).toInt() != 0;
    row.funding = q.value(20).toString();
    row.feedTitle = q.value(21).toString();
    row.customTitle = q.value(22).toString();
    row.language = q.value(23).toString();
    {
        const QJsonArray categories = QJsonDocument::fromJson(q.value(24).toString().toUtf8()).array();
        for (int i = 0; i < categories.size(); ++i) {
            row.categories.append(categories.at(i).toString());
        }
    }
    row.provisional = q.value(25).toInt() != 0;
    row.newestPublished = q.value(26).toLongLong();
    row.added = q.value(27).toLongLong();
    row.startedCount = q.value(28).toInt();
    row.totalSeconds = q.value(29).toLongLong();
    return row;
}

QHash<qint64, PlayStats> Database::playStats() const
{
    QHash<qint64, PlayStats> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    // Minutes in which 5 or more episodes of a podcast got their time are
    // mass actions (test data of 28 Oct: 525 episodes of a podcast never
    // listened to, marked at once; a whole history from another app with
    // one time) - their episodes do not count
    if (!q.exec(QStringLiteral(
            "SELECT e.podcast_id, COUNT(*), MAX(e.last_played) FROM episodes e"
            " LEFT JOIN (SELECT podcast_id, last_played / 60 AS minute FROM episodes WHERE last_played > 0"
            " GROUP BY podcast_id, last_played / 60 HAVING COUNT(*) >= 5) bulk"
            " ON bulk.podcast_id = e.podcast_id AND bulk.minute = e.last_played / 60"
            " WHERE e.last_played > 0 AND (e.played = 1 OR e.position > 0) AND bulk.podcast_id IS NULL"
            " AND e.podcast_id NOT IN (SELECT id FROM podcasts WHERE provisional = 1)"
            " GROUP BY e.podcast_id"))) {
        fail(QStringLiteral("playStats"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        PlayStats stats;
        stats.plays = q.value(1).toInt();
        stats.lastPlayed = q.value(2).toLongLong();
        result.insert(q.value(0).toLongLong(), stats);
    }
    return result;
}

QList<PodcastRow> Database::podcasts(bool withProvisional) const
{
    QList<PodcastRow> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(QString::fromLatin1(PodcastColumns) + (withProvisional ? QStringLiteral(" GROUP BY p.id")
                                                                  : QStringLiteral(" WHERE p.provisional = 0 GROUP BY p.id")))) {
        fail(QStringLiteral("podcasts"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        result.append(podcastFromQuery(q));
    }
    // Sorted here instead of in SQL: QCollator sorts umlauts correctly
    std::sort(result.begin(), result.end(), [](const PodcastRow &a, const PodcastRow &b) {
        return comparePodcastTitles(a.title, b.title) < 0;
    });
    return result;
}

QList<PodcastRow> Database::podcastsUncounted() const
{
    QList<PodcastRow> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT id, url, COALESCE(NULLIF(custom_title, ''), NULLIF(title, ''), url),"
                               " cover_url, auth_user, COALESCE(folder_id, 0) FROM podcasts WHERE provisional = 0"))) {
        fail(QStringLiteral("podcastsUncounted"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        PodcastRow row;
        row.id = q.value(0).toLongLong();
        row.url = q.value(1).toString();
        row.title = q.value(2).toString();
        row.coverUrl = q.value(3).toString();
        row.authUser = q.value(4).toString();
        row.folderId = q.value(5).toLongLong();
        result.append(row);
    }
    return result;
}

PodcastRow Database::podcast(qint64 id) const
{
    QSqlQuery q(handle());
    q.prepare(QString::fromLatin1(PodcastColumns) + QStringLiteral(" WHERE p.id = ? GROUP BY p.id"));
    q.addBindValue(id);
    if (q.exec() && q.next()) {
        return podcastFromQuery(q);
    }
    return PodcastRow();
}

QList<Database::FailedPodcast> Database::failedPodcasts() const
{
    QList<FailedPodcast> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    // As podcastIdsForUpdate: a paused or archived podcast (or one of a
    // "manual update" folder) keeps an old error that no update clears
    if (q.exec(QStringLiteral("SELECT id, COALESCE(NULLIF(custom_title, ''), NULLIF(title, ''), url), last_error"
                              " FROM podcasts WHERE paused = 0 AND archived = 0 AND provisional = 0 AND url NOT LIKE 'file:%'"
                              " AND last_error IS NOT NULL AND last_error <> ''"
                              " AND (folder_id IS NULL OR folder_id NOT IN"
                              " (SELECT id FROM folders WHERE manual_update = 1))"
                              " ORDER BY COALESCE(NULLIF(custom_title, ''), NULLIF(title, ''), url) COLLATE NOCASE"))) {
        while (q.next()) {
            result << FailedPodcast { q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString() };
        }
    }
    return result;
}

QList<qint64> Database::podcastIdsForUpdate() const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    // Also not the podcasts of a folder set to "manual update" (45)
    if (q.exec(QStringLiteral("SELECT id FROM podcasts WHERE paused = 0 AND archived = 0 AND provisional = 0"
                              " AND url NOT LIKE 'file:%' AND (folder_id IS NULL OR folder_id NOT IN"
                              " (SELECT id FROM folders WHERE manual_update = 1)) ORDER BY id"))) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::changeUrl(qint64 id, const QString &newUrl)
{
    const QString trimmed = newUrl.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    const qint64 other = findPodcast(trimmed);
    if (other >= 0 && other != id) {
        // Another subscription already has this URL - keep both as they are.
        // (245) Logged once per session (a duplicate subscription repeats it
        // on every update)
        static QSet<QString> reported;
        if (reported.contains(trimmed)) {
            return false;
        }
        reported.insert(trimmed);
        return fail(QStringLiteral("changeUrl"),
                    QStringLiteral("%1 is already subscribed (duplicate subscription)").arg(trimmed));
    }
    const QString before = feedState(id).url;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET url = ?, etag = '', last_modified = '' WHERE id = ?"));
    q.addBindValue(sqlText(trimmed));
    q.addBindValue(id);
    if (!q.exec()) {
        return fail(QStringLiteral("changeUrl"), q.lastError().text());
    }
    if (m_urlChanged && before != trimmed) {
        m_urlChanged(id, before, trimmed);
    }
    return true;
}

QStringList Database::episodeGuids(qint64 podcastId) const
{
    QStringList guids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT guid FROM episodes WHERE podcast_id = ?"));
    q.addBindValue(podcastId);
    if (q.exec()) {
        while (q.next()) {
            guids.append(q.value(0).toString());
        }
    }
    return guids;
}

int Database::hasEpisode(const QString &feedUrl, const QString &guid) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM podcasts p JOIN episodes e ON e.podcast_id = p.id"
                             " WHERE p.url = ? AND e.guid = ?"));
    q.addBindValue(sqlText(feedUrl));
    q.addBindValue(sqlText(guid));
    return q.exec() && q.next() ? (q.value(0).toInt() > 0 ? 1 : 0) : -1;
}

bool Database::setAuthUser(qint64 id, const QString &user)
{
    QSqlQuery q(handle());
    // Clearing the validators forces a full download with the new login
    q.prepare(QStringLiteral("UPDATE podcasts SET auth_user = ?, etag = '', last_modified = '' WHERE id = ?"));
    q.addBindValue(sqlText(user.trimmed()));
    q.addBindValue(id);
    if (!q.exec()) {
        return fail(QStringLiteral("setAuthUser"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

// --- Episodes --------------------------------------------------------------

static const char *const EpisodeColumns =
        "SELECT e.id, e.podcast_id, COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url),"
        " e.guid, e.url, e.title, e.published, e.duration, e.position, e.played, e.is_new,"
        " e.image_url, COALESCE(NULLIF(e.image_url, ''), p.cover_url), e.chapter_count, e.last_played,"
        " e.mime_type, e.link, e.chapters_url, e.file_size, e.position_updated, e.download_state,"
        " e.download_path, e.archive_file,"
        " (SELECT COUNT(*) FROM bookmarks b WHERE b.episode_id = e.id),"
        " e.season, e.episode_number, p.provisional, e.episode_type, e.downloaded_at, p.cover_url,"
        " e.chapters_source,"
        " EXISTS(SELECT 1 FROM favorites f WHERE f.episode_id = e.id),"
        // (457, 458) The folder of a favorite on the Saved page: moved by hand, else its podcast's
        " (SELECT CASE WHEN ef.fav_folder_id IS NOT NULL THEN 'f:' || ef.fav_folder_id"
        "  WHEN ef.pod_folder_id IS NOT NULL THEN 'p:' || ef.pod_folder_id"
        "  WHEN p.folder_id IS NOT NULL THEN 'p:' || p.folder_id ELSE '' END"
        "  FROM favorites f LEFT JOIN episode_folders ef ON ef.episode_id = f.episode_id"
        "  WHERE f.episode_id = e.id), e.transcripts"
        " FROM episodes e JOIN podcasts p ON p.id = e.podcast_id";

static EpisodeRow episodeFromQuery(const QSqlQuery &q)
{
    EpisodeRow row;
    row.id = q.value(0).toLongLong();
    row.podcastId = q.value(1).toLongLong();
    row.podcastTitle = q.value(2).toString();
    row.guid = q.value(3).toString();
    row.url = q.value(4).toString();
    row.title = q.value(5).toString();
    row.published = q.value(6).toLongLong();
    row.duration = q.value(7).toInt();
    row.position = q.value(8).toInt();
    row.played = q.value(9).toInt() != 0;
    row.isNew = q.value(10).toInt() != 0;
    row.imageUrl = q.value(11).toString();
    row.displayImageUrl = q.value(12).toString();
    row.chapterCount = q.value(13).toInt();
    row.lastPlayed = q.value(14).toLongLong();
    row.mimeType = q.value(15).toString();
    row.link = q.value(16).toString();
    row.chaptersUrl = q.value(17).toString();
    row.fileSize = q.value(18).toLongLong();
    row.positionUpdated = q.value(19).toLongLong();
    row.downloaded = q.value(20).toInt() == 2;
    row.downloadPath = q.value(21).toString();
    row.archiveFile = q.value(22).toString();
    row.bookmarkCount = q.value(23).toInt();
    row.season = q.value(24).toInt();
    row.episodeNumber = q.value(25).toInt();
    row.provisional = q.value(26).toInt() != 0;
    row.type = q.value(27).toString();
    row.downloadedAt = q.value(28).toLongLong();
    row.podcastCoverUrl = q.value(29).toString();
    row.chaptersFromNotes = q.value(30).toInt() == 1;
    row.favorite = q.value(31).toInt() != 0;     // (445)
    row.favoriteFolder = q.value(32).toString();   // (457)
    row.transcripts = q.value(33).toString();      // (469)
    return row;
}

QHash<qint64, QList<BookmarkRow> > Database::bookmarksByEpisode() const
{
    QHash<qint64, QList<BookmarkRow> > result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT id, episode_id, position, title, note, created FROM bookmarks ORDER BY position, id"))) {
        while (q.next()) {
            BookmarkRow b;
            b.id = q.value(0).toLongLong();
            b.episodeId = q.value(1).toLongLong();
            b.position = q.value(2).toInt();
            b.title = q.value(3).toString();
            b.note = q.value(4).toString();
            b.created = q.value(5).toLongLong();
            result[b.episodeId].append(b);
        }
    }
    return result;
}

QList<EpisodeKey> Database::episodeKeys(qint64 podcastId) const
{
    QList<EpisodeKey> keys;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    QString sql = QStringLiteral("SELECT id, podcast_id, guid, url, title, published FROM episodes");
    if (podcastId > 0) {
        sql += QStringLiteral(" WHERE podcast_id = ?");
    }
    q.prepare(sql);
    if (podcastId > 0) {
        q.addBindValue(podcastId);
    }
    if (q.exec()) {
        while (q.next()) {
            EpisodeKey k;
            k.id = q.value(0).toLongLong();
            k.podcastId = q.value(1).toLongLong();
            k.guid = q.value(2).toString();
            k.url = q.value(3).toString();
            k.title = q.value(4).toString();
            k.published = q.value(5).toLongLong();
            keys.append(k);
        }
    }
    return keys;
}

QList<EpisodeRow> Database::episodes(qint64 podcastId, int limit, EpisodeFilter filter,
                                     bool oldestFirst, const QString &search, int sortMode,
                                     qint64 listId) const
{
    QList<EpisodeRow> result;
    QString sql = QString::fromLatin1(EpisodeColumns);
    QStringList where;
    // (275) The Downloads page shows the archived downloads in a section of their own
    const bool downloadedAny = filter == Downloaded || filter == DownloadedActive || filter == DownloadedArchived;
    if (podcastId >= 0) {
        where << QStringLiteral("e.podcast_id = ?");
    } else if (filter != Queue && filter != Favorites && !downloadedAny) {
        // All podcasts (147): not the ones listened to without subscribing -
        // the playlist and the downloads show what the user put there
        where << QStringLiteral("p.provisional = 0");
    }
    if (filter == Unplayed) {
        where << QStringLiteral("e.played = 0");
    } else if (filter == InProgress) {
        where << QStringLiteral("e.played = 0 AND e.position > 0");
    } else if (downloadedAny) {
        where << QStringLiteral("e.download_state = 2");
        if (filter == DownloadedActive) {
            where << QStringLiteral("p.archived = 0 AND e.archive_file = ''");
        } else if (filter == DownloadedArchived) {
            where << QStringLiteral("(p.archived = 1 OR e.archive_file != '')");
        }
    } else if (filter == HomeUnplayed || filter == HomeNew) {
        // (302) Without the podcasts hidden on this page
        where << QStringLiteral("e.played = 0");
        if (filter == HomeNew) {
            where << QStringLiteral("e.is_new = 1");
        }
        const QString loaded = homeDownloadCondition();     // (335)
        if (!loaded.isEmpty()) {
            where << loaded;
        }
        const QList<qint64> hidden = homeHiddenIds();    // (398e) empty while "Show hidden episodes" is on
        if (!hidden.isEmpty()) {
            QStringList ids;
            for (qint64 id : hidden) {
                ids << QString::number(id);
            }
            where << QStringLiteral("e.podcast_id NOT IN (") + ids.join(QLatin1Char(',')) + QLatin1Char(')');
        }
    } else if (filter == NewEpisodes) {
        where << QStringLiteral("e.played = 0 AND e.is_new = 1");
    } else if (filter == Queue) {
        sql += QStringLiteral(" JOIN queue q ON q.episode_id = e.id");
        where << QStringLiteral("q.list_id = ") + QString::number(listId);     // (475)
    } else if (filter == Favorites) {
        sql += QStringLiteral(" JOIN favorites fav ON fav.episode_id = e.id");
    }
    // Search in the titles (53) - SQLite LIKE ignores case only for ASCII,
    // so the term is also tried in lower case, upper case and with a capital
    // first letter (101: "öffentlich" finds "Öffentlich", "MÜNCHEN" "München")
    const QString needle = search.trimmed();
    QStringList variants;
    QStringList compactVariants;
    // (274) The Downloads page filters by the podcast's title too
    const bool withPodcast = downloadedAny;
    if (!needle.isEmpty()) {
        const QString lower = needle.toLower();
        variants << needle << lower << needle.toUpper()
                 << (lower.left(1).toUpper() + lower.mid(1));
        variants.removeDuplicates();
        const QString compact = compactForSearch(needle);
        if (compact.length() >= 2) {
            const QString compactLower = compact.toLower();
            compactVariants << compactLower << compact.toUpper()
                            << (compactLower.left(1).toUpper() + compactLower.mid(1));
            compactVariants.removeDuplicates();
        }
        QStringList likes;
        for (int i = 0; i < variants.size(); ++i) {
            likes << QStringLiteral("e.title LIKE ? ESCAPE '\\'");
            if (withPodcast) {
                likes << QStringLiteral("COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url) LIKE ? ESCAPE '\\'");
            }
        }
        // (348) The title without spaces, hyphens, dots and apostrophes
        for (int i = 0; i < compactVariants.size(); ++i) {
            likes << QStringLiteral("REPLACE(REPLACE(REPLACE(REPLACE(REPLACE(REPLACE(REPLACE(e.title, ' ', ''), '-', ''), '.', ''), '''', ''),"
                                    " char(8217), ''), char(8211), ''), char(160), '')"
                                    " LIKE ? ESCAPE '\\'");
        }
        where << QStringLiteral("(") + likes.join(QStringLiteral(" OR ")) + QStringLiteral(")");
    }
    if (!where.isEmpty()) {
        sql += QStringLiteral(" WHERE ") + where.join(QStringLiteral(" AND "));
    }
    // Episodes in progress: the most recently played first
    // The playlist in its own order
    if (filter == InProgress) {
        sql += QStringLiteral(" ORDER BY e.position_updated DESC, e.id DESC LIMIT ?");
    } else if (filter == Queue) {
        sql += QStringLiteral(" ORDER BY q.position, q.episode_id LIMIT ?");
    } else if (filter == Favorites) {
        sql += QStringLiteral(" ORDER BY fav.added DESC, e.id DESC LIMIT ?");
    } else if (downloadedAny && sortMode == 0) {
        sql += QStringLiteral(" ORDER BY e.downloaded_at DESC, e.id DESC LIMIT ?");
    } else if (downloadedAny && sortMode == 2) {
        sql += QStringLiteral(" ORDER BY e.published ASC, e.id ASC LIMIT ?");
    } else if (downloadedAny && sortMode == 3) {
        sql += QStringLiteral(" ORDER BY COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url) COLLATE NOCASE,"
                              " e.published ASC, e.id ASC LIMIT ?");
    } else if (sortMode == 4) {
        // (293) New episodes grouped by podcast: newest of the podcast first
        sql += QStringLiteral(" ORDER BY COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url) COLLATE NOCASE,"
                              " e.published DESC, e.id DESC LIMIT ?");
    } else {
        sql += oldestFirst ? QStringLiteral(" ORDER BY e.published ASC, e.id ASC LIMIT ?")
                           : QStringLiteral(" ORDER BY e.published DESC, e.id DESC LIMIT ?");
    }

    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(sql);
    if (podcastId >= 0) {
        q.addBindValue(podcastId);
    }
    for (int i = 0; i < variants.size(); ++i) {
        QString pattern = variants.at(i);
        pattern.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        pattern.replace(QLatin1Char('%'), QStringLiteral("\\%"));
        pattern.replace(QLatin1Char('_'), QStringLiteral("\\_"));
        q.addBindValue(QLatin1Char('%') + pattern + QLatin1Char('%'));
        if (withPodcast) {
            q.addBindValue(QLatin1Char('%') + pattern + QLatin1Char('%'));
        }
    }
    for (int i = 0; i < compactVariants.size(); ++i) {
        QString pattern = compactVariants.at(i);
        pattern.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        pattern.replace(QLatin1Char('%'), QStringLiteral("\\%"));
        pattern.replace(QLatin1Char('_'), QStringLiteral("\\_"));
        q.addBindValue(QLatin1Char('%') + pattern + QLatin1Char('%'));
    }
    q.addBindValue(limit < 0 ? -1 : limit);
    if (!q.exec()) {
        fail(QStringLiteral("episodes"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        EpisodeRow row = episodeFromQuery(q);
        applyNotesVisibility(row);
        result.append(row);
    }
    return result;
}

// (236) Search in the descriptions, the same case variants as the title
// search (53/101); hits in the title are left out (they are listed already)
QList<QPair<EpisodeRow, QString>> Database::searchDescriptions(const QString &search, int limit) const
{
    QList<QPair<EpisodeRow, QString>> result;
    const QString needle = search.trimmed();
    if (needle.isEmpty()) {
        return result;
    }
    const QString lower = needle.toLower();
    QStringList variants;
    variants << needle << lower << needle.toUpper() << (lower.left(1).toUpper() + lower.mid(1));
    variants.removeDuplicates();
    QStringList inDescription;
    QStringList inTitle;
    for (int i = 0; i < variants.size(); ++i) {
        inDescription << QStringLiteral("e.description LIKE ? ESCAPE '\\'");
        inTitle << QStringLiteral("e.title LIKE ? ESCAPE '\\'");
    }
    QString sql = QString::fromLatin1(EpisodeColumns);
    sql.replace(QStringLiteral(" FROM episodes e"), QStringLiteral(", e.description FROM episodes e"));
    sql += QStringLiteral(" WHERE p.provisional = 0 AND (") + inDescription.join(QStringLiteral(" OR "))
            + QStringLiteral(") AND NOT (") + inTitle.join(QStringLiteral(" OR "))
            + QStringLiteral(") ORDER BY e.published DESC, e.id DESC LIMIT ?");
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(sql);
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < variants.size(); ++i) {
            QString pattern = variants.at(i);
            pattern.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
            pattern.replace(QLatin1Char('%'), QStringLiteral("\\%"));
            pattern.replace(QLatin1Char('_'), QStringLiteral("\\_"));
            q.addBindValue(QLatin1Char('%') + pattern + QLatin1Char('%'));
        }
    }
    q.addBindValue(limit < 0 ? -1 : limit);
    if (!q.exec()) {
        fail(QStringLiteral("searchDescriptions"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        EpisodeRow row = episodeFromQuery(q);
        applyNotesVisibility(row);
        result.append(qMakePair(row, q.value(q.record().count() - 1).toString()));
    }
    return result;
}

int Database::seasonCount(qint64 podcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COUNT(DISTINCT season) FROM episodes WHERE podcast_id = ? AND season > 0"));
    q.addBindValue(podcastId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int Database::episodeCount(qint64 podcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM episodes WHERE podcast_id = ?"));
    q.addBindValue(podcastId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

QList<qint64> Database::chaptersWanted(qint64 podcastId, int newest, int *amongNewest) const
{
    QList<qint64> result;
    *amongNewest = 0;
    // As in episodes(): chapters of show notes that are switched off count as none
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND chapters_url <> ''"
                             " AND (chapter_count <= 0")
              + (notesChaptersShown(podcastId) ? QString() : QStringLiteral(" OR chapters_source = 1"))
              + QStringLiteral(") ORDER BY published DESC, id DESC"));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        fail(QStringLiteral("chaptersWanted"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        result.append(q.value(0).toLongLong());
    }
    if (result.isEmpty()) {
        return result;
    }
    QSqlQuery top(handle());
    top.setForwardOnly(true);
    top.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? ORDER BY published DESC, id DESC LIMIT ?"));
    top.addBindValue(podcastId);
    top.addBindValue(newest);
    if (!top.exec()) {
        fail(QStringLiteral("chaptersWanted"), top.lastError().text());
        return result;
    }
    while (top.next()) {
        *amongNewest += result.contains(top.value(0).toLongLong()) ? 1 : 0;
    }
    return result;
}

EpisodeRow Database::episode(qint64 id) const
{
    QSqlQuery q(handle());
    q.prepare(QString::fromLatin1(EpisodeColumns) + QStringLiteral(" WHERE e.id = ?"));
    q.addBindValue(id);
    if (q.exec() && q.next()) {
        EpisodeRow row = episodeFromQuery(q);
        applyNotesVisibility(row);
        return row;
    }
    return EpisodeRow();
}

bool Database::notesChaptersShown(qint64 podcastId) const
{
    const QHash<qint64, bool>::const_iterator cached = m_notesShown.constFind(podcastId);
    if (cached != m_notesShown.constEnd()) {
        return cached.value();
    }
    const QString own = setting(QStringLiteral("podcast.%1.notesChapters").arg(podcastId));
    const bool shown = own == QLatin1String("on") ? true
            : own == QLatin1String("off") ? false
            : setting(QStringLiteral("playback.notesChapters"), QStringLiteral("1")) != QLatin1String("0");
    m_notesShown.insert(podcastId, shown);
    return shown;
}

// (1.7) Chapters from the show notes of a podcast that has them switched off
// are not shown: no count in the lists, no chapters, no "parsed" note
void Database::applyNotesVisibility(EpisodeRow &row) const
{
    if (row.chaptersFromNotes && !notesChaptersShown(row.podcastId)) {
        row.chapterCount = 0;
        row.chaptersFromNotes = false;
    }
}

QList<ParsedChapter> Database::chapters(qint64 episodeId) const
{
    QList<ParsedChapter> result;
    {
        QSqlQuery source(handle());
        source.prepare(QStringLiteral("SELECT podcast_id, chapters_source FROM episodes WHERE id = ?"));
        source.addBindValue(episodeId);
        if (source.exec() && source.next() && source.value(1).toInt() == 1
                && !notesChaptersShown(source.value(0).toLongLong())) {
            return result;
        }
    }
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT start_ms, title, href, image FROM chapters"
                             " WHERE episode_id = ? ORDER BY start_ms"));
    q.addBindValue(episodeId);
    if (q.exec()) {
        while (q.next()) {
            ParsedChapter c;
            c.startMs = q.value(0).toLongLong();
            c.title = q.value(1).toString();
            c.href = q.value(2).toString();
            c.image = q.value(3).toString();
            result.append(c);
        }
    }
    return result;
}

QList<ParsedAlternate> Database::alternates(qint64 episodeId) const
{
    QList<ParsedAlternate> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT url, mime_type, length, bitrate, height, title, lang, rel, is_default"
                             " FROM episode_alternates WHERE episode_id = ? ORDER BY position"));
    q.addBindValue(episodeId);
    if (q.exec()) {
        while (q.next()) {
            ParsedAlternate a;
            a.url = q.value(0).toString();
            a.mimeType = q.value(1).toString();
            a.length = q.value(2).toLongLong();
            a.bitrate = q.value(3).toInt();
            a.height = q.value(4).toInt();
            a.title = q.value(5).toString();
            a.lang = q.value(6).toString();
            a.rel = q.value(7).toString();
            a.isDefault = q.value(8).toInt() != 0;
            result.append(a);
        }
    }
    return result;
}

bool Database::isVideoPodcast(qint64 podcastId) const
{
    if (hasVideoAlternates(podcastId)) {
        return true;
    }
    // Most of the newest 10 episodes are video files
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COUNT(*), SUM(CASE WHEN mime_type LIKE 'video/%' THEN 1 ELSE 0 END) FROM"
                             " (SELECT mime_type FROM episodes WHERE podcast_id = ? ORDER BY published DESC LIMIT 10)"));
    q.addBindValue(podcastId);
    if (q.exec() && q.next()) {
        const int all = q.value(0).toInt();
        return all > 0 && q.value(1).toInt() * 2 > all;
    }
    return false;
}

QSet<qint64> Database::videoPodcasts() const
{
    QSet<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral(
            "SELECT podcast_id FROM episodes GROUP BY podcast_id"
            " HAVING SUM(CASE WHEN mime_type LIKE 'video/%' THEN 1 ELSE 0 END) * 2 > COUNT(*)"
            " UNION SELECT e.podcast_id FROM episode_alternates a JOIN episodes e ON e.id = a.episode_id"
            " WHERE a.mime_type LIKE 'video/%' OR a.mime_type LIKE '%mpegurl%'"))) {
        while (q.next()) {
            ids.insert(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::hasVideoAlternates(qint64 podcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT 1 FROM episode_alternates a JOIN episodes e ON e.id = a.episode_id"
                             " WHERE e.podcast_id = ? AND (a.mime_type LIKE 'video/%'"
                             " OR a.mime_type LIKE '%mpegurl%') LIMIT 1"));
    q.addBindValue(podcastId);
    return q.exec() && q.next();
}

bool Database::addListening(qint64 episodeId, int seconds, int mediaSeconds)
{
    if (episodeId <= 0 || (seconds <= 0 && mediaSeconds <= 0)) {
        return true;
    }
    seconds = qMax(0, seconds);
    mediaSeconds = qMax(0, mediaSeconds);
    const int day = QDate::currentDate().toString(QStringLiteral("yyyyMMdd")).toInt();
    QSqlQuery up(handle());
    up.prepare(QStringLiteral("UPDATE listening_log SET seconds = seconds + ?, media_seconds = media_seconds + ?"
                              " WHERE day = ? AND episode_id = ?"));
    up.addBindValue(seconds);
    up.addBindValue(mediaSeconds);
    up.addBindValue(day);
    up.addBindValue(episodeId);
    if (!up.exec()) {
        return fail(QStringLiteral("addListening"), up.lastError().text());
    }
    if (up.numRowsAffected() > 0) {
        return true;
    }
    const EpisodeRow e = episode(episodeId);
    QSqlQuery in(handle());
    in.prepare(QStringLiteral("INSERT INTO listening_log (day, episode_id, podcast_id, podcast_title, seconds,"
                              " media_seconds) VALUES (?, ?, ?, ?, ?, ?)"));
    in.addBindValue(day);
    in.addBindValue(episodeId);
    in.addBindValue(e.podcastId);
    in.addBindValue(sqlText(e.podcastTitle));
    in.addBindValue(seconds);
    in.addBindValue(mediaSeconds);
    if (!in.exec()) {
        return fail(QStringLiteral("addListening"), in.lastError().text());
    }
    return true;
}

QSet<qint64> Database::videoAlternateEpisodes() const
{
    QSet<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT DISTINCT episode_id FROM episode_alternates"
                              " WHERE mime_type LIKE 'video/%' OR mime_type LIKE '%mpegurl%'"))) {
        while (q.next()) {
            ids.insert(q.value(0).toLongLong());
        }
    }
    return ids;
}

qint64 Database::listenedSeconds(qint64 podcastId, qint64 *mediaSeconds) const
{
    QSqlQuery q(handle());
    if (podcastId > 0) {
        q.prepare(QStringLiteral("SELECT COALESCE(SUM(seconds), 0), COALESCE(SUM(media_seconds), 0)"
                                 " FROM listening_log WHERE podcast_id = ?"));
        q.addBindValue(podcastId);
    } else {
        q.prepare(QStringLiteral("SELECT COALESCE(SUM(seconds), 0), COALESCE(SUM(media_seconds), 0) FROM listening_log WHERE ")
                  + statsShownFilter());
    }
    if (q.exec() && q.next()) {
        if (mediaSeconds) {
            *mediaSeconds = q.value(1).toLongLong();
        }
        return q.value(0).toLongLong();
    }
    return 0;
}

ListeningSummary Database::listeningSummary() const
{
    ListeningSummary r;
    QSqlQuery q(handle());
    const QString shown = statsShownFilter();   // (334) without podcasts hidden from the statistics
    if (q.exec(QStringLiteral("SELECT COALESCE(SUM(seconds), 0), COALESCE(SUM(media_seconds), 0) FROM listening_log WHERE ") + shown) && q.next()) {
        r.seconds = q.value(0).toLongLong();
        r.mediaSeconds = q.value(1).toLongLong();
    }
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM (SELECT episode_id FROM listening_log WHERE ") + shown
               + QStringLiteral(" GROUP BY episode_id HAVING SUM(seconds) >= 60)")) && q.next()) {
        r.episodes = q.value(0).toInt();
    }
    if (q.exec(QStringLiteral("SELECT day, SUM(seconds) FROM listening_log WHERE ") + shown
               + QStringLiteral(" GROUP BY day HAVING SUM(seconds) > 0 ORDER BY day"))) {
        QDate previous;
        int streak = 0;
        while (q.next()) {
            const QDate date = QDate::fromString(QString::number(q.value(0).toInt()), QStringLiteral("yyyyMMdd"));
            if (!date.isValid()) {
                continue;
            }
            if (r.firstDay == 0) {
                r.firstDay = q.value(0).toInt();
            }
            ++r.days;
            streak = (previous.isValid() && previous.daysTo(date) == 1) ? streak + 1 : 1;
            r.longestStreak = qMax(r.longestStreak, streak);
            previous = date;
            r.weekdays[date.dayOfWeek() - 1] += q.value(1).toLongLong();
        }
    }
    if (q.exec(QStringLiteral("SELECT MAX(podcast_title), SUM(seconds) FROM listening_log WHERE ") + shown
               + QStringLiteral(" GROUP BY podcast_id HAVING SUM(seconds) > 0 ORDER BY 2 DESC LIMIT 5"))) {
        while (q.next()) {
            r.top.append(qMakePair(q.value(0).toString(), q.value(1).toLongLong()));
        }
    }
    return r;
}

ListeningTotals Database::listeningTotals(int fromDay) const
{
    ListeningTotals r;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COALESCE(SUM(seconds), 0), COALESCE(SUM(media_seconds), 0),"
                             " COALESCE(SUM(MAX(0, media_seconds - seconds)), 0) FROM listening_log WHERE day >= ? AND ")
              + statsShownFilter());
    q.addBindValue(fromDay);
    if (q.exec() && q.next()) {
        r.seconds = q.value(0).toLongLong();
        r.mediaSeconds = q.value(1).toLongLong();
        r.savedSeconds = q.value(2).toLongLong();
    }
    QSqlQuery e(handle());
    e.prepare(QStringLiteral("SELECT COUNT(*) FROM (SELECT episode_id FROM listening_log WHERE day >= ? AND ")
              + statsShownFilter() + QStringLiteral(" GROUP BY episode_id HAVING SUM(seconds) >= 60)"));
    e.addBindValue(fromDay);
    if (e.exec() && e.next()) {
        r.episodes = e.value(0).toInt();
    }
    return r;
}

QList<QPair<int, qint64>> Database::listeningPerDay(int fromDay) const
{
    QList<QPair<int, qint64>> r;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT day, SUM(seconds) FROM listening_log WHERE day >= ? AND ")
              + statsShownFilter() + QStringLiteral(" GROUP BY day HAVING SUM(seconds) > 0 ORDER BY day"));
    q.addBindValue(fromDay);
    if (q.exec()) {
        while (q.next()) {
            r.append(qMakePair(q.value(0).toInt(), q.value(1).toLongLong()));
        }
    }
    return r;
}

QList<ListeningRank> Database::listeningRanking(int fromDay, int limit) const
{
    QList<ListeningRank> r;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT podcast_id, MAX(podcast_title), SUM(seconds) FROM listening_log WHERE day >= ? AND ")
              + statsShownFilter() + QStringLiteral(" GROUP BY podcast_id HAVING SUM(seconds) > 0 ORDER BY 3 DESC LIMIT ?"));
    q.addBindValue(fromDay);
    q.addBindValue(limit);
    if (q.exec()) {
        while (q.next()) {
            ListeningRank rank;
            rank.podcastId = q.value(0).toLongLong();
            rank.title = q.value(1).toString();
            rank.seconds = q.value(2).toLongLong();
            r.append(rank);
        }
    }
    return r;
}

QList<ListeningEntry> Database::listeningEntries() const
{
    QList<ListeningEntry> entries;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT day, episode_id, podcast_id, seconds FROM listening_log WHERE seconds > 0 AND ")
                + statsShownFilter())) {
        return entries;
    }
    while (q.next()) {
        ListeningEntry e;
        e.day = q.value(0).toInt();
        e.episodeId = q.value(1).toLongLong();
        e.podcastId = q.value(2).toLongLong();
        e.seconds = q.value(3).toInt();
        entries.append(e);
    }
    return entries;
}

qint64 Database::listeningTopEpisode(int fromDay, qint64 *seconds) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT episode_id, SUM(seconds) FROM listening_log WHERE day >= ? AND ")
              + statsShownFilter() + QStringLiteral(" GROUP BY episode_id HAVING SUM(seconds) > 0 ORDER BY 2 DESC LIMIT 1"));
    q.addBindValue(fromDay);
    if (q.exec() && q.next()) {
        if (seconds) {
            *seconds = q.value(1).toLongLong();
        }
        return q.value(0).toLongLong();
    }
    return 0;
}

int Database::listenedWithoutTime() const
{
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM episodes WHERE played = 1"
                              " AND id NOT IN (SELECT episode_id FROM listening_log WHERE seconds > 0)"
                              " AND podcast_id NOT IN (SELECT id FROM podcasts WHERE provisional = 1) AND ")
               + statsShownFilter()) && q.next()) {
        return q.value(0).toInt();
    }
    return 0;
}

bool Database::deleteListeningOfPodcast(qint64 podcastId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM listening_log WHERE podcast_id = ?"));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("deleteListeningOfPodcast"), q.lastError().text());
    }
    return true;
}

QHash<qint64, qint64> Database::listeningByPodcast() const
{
    QHash<qint64, qint64> r;
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT podcast_id, SUM(seconds) FROM listening_log WHERE ") + statsShownFilter()
               + QStringLiteral(" GROUP BY podcast_id"))) {
        while (q.next()) {
            r.insert(q.value(0).toLongLong(), q.value(1).toLongLong());
        }
    }
    return r;
}

bool Database::replaceListeningLog(const QList<ListeningEntry> &entries)
{
    QSqlDatabase db = handle();
    if (!db.transaction()) {
        return fail(QStringLiteral("replaceListeningLog"), db.lastError().text());
    }
    QSqlQuery del(db);
    if (!del.exec(QStringLiteral("DELETE FROM listening_log"))) {
        db.rollback();
        return fail(QStringLiteral("replaceListeningLog"), del.lastError().text());
    }
    QSqlQuery in(db);
    in.prepare(QStringLiteral("INSERT INTO listening_log (day, episode_id, podcast_id, podcast_title, seconds,"
                              " media_seconds) VALUES (?, ?, ?, ?, ?, ?)"));
    for (const ListeningEntry &e : entries) {
        in.addBindValue(e.day);
        in.addBindValue(e.episodeId);
        in.addBindValue(e.podcastId);
        in.addBindValue(sqlText(e.podcastTitle));
        in.addBindValue(e.seconds);
        in.addBindValue(e.mediaSeconds);
        if (!in.exec()) {
            db.rollback();
            return fail(QStringLiteral("replaceListeningLog"), in.lastError().text());
        }
    }
    if (!db.commit()) {
        db.rollback();
        return fail(QStringLiteral("replaceListeningLog"), db.lastError().text());
    }
    return true;
}

bool Database::checkpointForCopy()
{
    return exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
}

DatabaseStats Database::stats() const
{
    DatabaseStats s;
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT (SELECT COUNT(*) FROM podcasts WHERE provisional = 0), COUNT(*),"
                              " SUM(played), SUM(CASE WHEN played = 0 THEN 1 ELSE 0 END),"
                              " SUM(CASE WHEN played = 0 AND position > 0 THEN 1 ELSE 0 END)"
                              " FROM episodes WHERE podcast_id NOT IN (SELECT id FROM podcasts WHERE provisional = 1)"))
            && q.next()) {
        s.podcasts = q.value(0).toInt();
        s.episodes = q.value(1).toInt();
        s.played = q.value(2).toInt();
        s.unplayed = q.value(3).toInt();
        s.inProgress = q.value(4).toInt();
    }
    return s;
}

// --- Feed updates ----------------------------------------------------------

Database::FeedState Database::feedState(qint64 podcastId) const
{
    FeedState state;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT url, etag, last_modified, last_update, auth_user FROM podcasts WHERE id = ?"));
    q.addBindValue(podcastId);
    if (q.exec() && q.next()) {
        state.url = q.value(0).toString();
        state.etag = q.value(1).toString();
        state.lastModified = q.value(2).toString();
        state.neverUpdated = q.value(3).toLongLong() == 0;
        state.authUser = q.value(4).toString();
    }
    return state;
}

void Database::markNotModified(qint64 podcastId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET last_update = ?, last_error = NULL WHERE id = ?"));
    q.addBindValue(now());
    q.addBindValue(podcastId);
    q.exec();
}

void Database::setUpdateError(qint64 podcastId, const QString &error)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET last_error = ? WHERE id = ?"));
    // Shown in the app: no tokens from the feed address (Qt's messages
    // often contain the whole URL)
    q.addBindValue(UrlMask::maskText(error));
    q.addBindValue(podcastId);
    q.exec();
}

void Database::clearConnectionErrors()
{
    exec(QStringLiteral("UPDATE podcasts SET last_error = '' WHERE last_error LIKE 'Network session error%'"
                        " OR last_error LIKE 'Temporary network failure%'"
                        " OR last_error LIKE 'Unknown network error%'"));
}

int Database::applyFeed(qint64 podcastId, const ParsedFeed &feed,
                        const QString &etag, const QString &lastModified)
{
    QSqlDatabase db = handle();
    const FeedState state = feedState(podcastId);
    if (LocalFolders::isLocalUrl(state.url)) {
        return 0;       // (478)
    }
    const qint64 timestamp = now();

    // On the very first update only the newest episode counts as "new" -
    // otherwise subscribing would flood the new-episodes list with the
    // whole back catalog. (Unplayed are they all, of course.)
    qint64 newestPublished = 0;
    if (state.neverUpdated) {
        for (int i = 0; i < feed.episodes.size(); ++i) {
            newestPublished = qMax(newestPublished, feed.episodes.at(i).published);
        }
    }
    // (434) Later updates: an episode that comes in much older than the newest one
    // already stored is a back catalog the feed added afterwards (a feed that was
    // cut short before), not a new episode: unplayed, but not "new"
    qint64 newestStored = 0;
    if (!state.neverUpdated) {
        QSqlQuery newest(db);
        newest.prepare(QStringLiteral("SELECT COALESCE(MAX(published), 0) FROM episodes WHERE podcast_id = ?"));
        newest.addBindValue(podcastId);
        if (newest.exec() && newest.next()) {
            newestStored = qMin<qint64>(newest.value(0).toLongLong(), timestamp);
        }
    }
    const qint64 backCatalogBefore = newestStored > 0 ? newestStored - qint64(30) * 86400 : 0;

    if (!db.transaction()) {
        fail(QStringLiteral("applyFeed"), db.lastError().text());
        return -1;
    }

    QSqlQuery meta(db);
    meta.prepare(QStringLiteral(
            "UPDATE podcasts SET title = COALESCE(NULLIF(?, ''), title), link = ?, description = ?,"
            " author = ?, cover_url = COALESCE(NULLIF(?, ''), cover_url), etag = ?, last_modified = ?,"
            " last_update = ?, last_error = NULL, funding = ?,"
            " language = COALESCE(NULLIF(?, ''), language), categories = COALESCE(NULLIF(?, ''), categories),"
            " podcast_guid = ?, medium = ?"
            " WHERE id = ?"));
    meta.addBindValue(sqlText(feed.title));
    meta.addBindValue(sqlText(feed.link));
    meta.addBindValue(sqlText(feed.description));
    meta.addBindValue(sqlText(feed.author));
    meta.addBindValue(sqlText(feed.coverUrl));
    meta.addBindValue(sqlText(etag));
    meta.addBindValue(sqlText(lastModified));
    meta.addBindValue(timestamp);
    meta.addBindValue(sqlText(fundingJson(feed.funding)));
    meta.addBindValue(sqlText(feed.language));
    meta.addBindValue(sqlText(feed.categories.isEmpty() ? QString()
                              : QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(feed.categories))
                                                  .toJson(QJsonDocument::Compact))));
    meta.addBindValue(sqlText(feed.podcastGuid));
    meta.addBindValue(sqlText(feed.medium));
    meta.addBindValue(podcastId);
    if (!meta.exec()) {
        fail(QStringLiteral("applyFeed podcast"), meta.lastError().text());
        db.rollback();
        return -1;
    }

    // guid -> (id, meta_hash) of the episodes already stored
    QHash<QString, QPair<qint64, QString> > existing;
    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT guid, id, meta_hash FROM episodes WHERE podcast_id = ?"));
        q.addBindValue(podcastId);
        if (q.exec()) {
            while (q.next()) {
                existing.insert(q.value(0).toString(),
                                qMakePair(q.value(1).toLongLong(), q.value(2).toString()));
            }
        }
    }

    // (434) Episodes imported from an app without the feed's guid (Podcatcher,
    // PodQast's hash): guid "import:<media address>". The feed's episode with
    // that address takes the row over (its guid replaces the placeholder).
    // (434, review) Matched without the query too: tracking parameters (?aid=…) change
    // (435, device test) or by title and date: Podcatcher stores the address a redirect led
    // to (acast: stitcher2…?aid=<guid> instead of sphinx…/e/<guid>/media.mp3)
    QHash<QString, qint64> imported;
    QHash<QString, qint64> importedBare;
    QMultiHash<QString, QPair<qint64, qint64>> importedTitles;     // lower title -> (id, published)
    QHash<qint64, QString> placeholderGuids;        // (470)
    {
        QSqlQuery placeholders(db);
        placeholders.prepare(QStringLiteral("SELECT id, guid, title, published FROM episodes"
                                            " WHERE podcast_id = ? AND guid LIKE 'import:%'"));
        placeholders.addBindValue(podcastId);
        if (placeholders.exec()) {
            while (placeholders.next()) {
                const qint64 id = placeholders.value(0).toLongLong();
                const QString address = placeholders.value(1).toString().mid(7);
                placeholderGuids.insert(id, placeholders.value(1).toString());
                imported.insert(address, id);
                importedBare.insert(withoutQuery(address), id);
                const QString title = placeholders.value(2).toString().trimmed().toLower();
                if (!title.isEmpty() && placeholders.value(3).toLongLong() > 0) {
                    importedTitles.insert(title, qMakePair(id, placeholders.value(3).toLongLong()));
                }
            }
        }
    }
    QSet<qint64> adopted;
    QSqlQuery adopt(db);
    adopt.prepare(QStringLiteral("UPDATE episodes SET guid = ? WHERE id = ?"));
    QList<QPair<QString, QString>> newGuids;        // (470) old -> new, told after the commit

    // (1.7) Episodes whose chapters come from the show notes: a podcast:chapters
    // URL that appears later replaces them (the file is loaded afterwards)
    QSet<qint64> notesSourced;
    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND chapters_source = 1"));
        q.addBindValue(podcastId);
        if (q.exec()) {
            while (q.next()) {
                notesSourced.insert(q.value(0).toLongLong());
            }
        }
    }

    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
            "INSERT INTO episodes (podcast_id, guid, url, title, description, description_html, link,"
            " mime_type, file_size, published, duration, image_url, chapters_url, chapter_count,"
            " meta_hash, is_new, added, season, episode_number, episode_type,"
            " chapters_source, notes_checked, transcripts)"
            " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    QSqlQuery update(db);
    update.prepare(QStringLiteral(
            "UPDATE episodes SET url = ?, title = ?, description = ?, description_html = ?, link = ?,"
            " mime_type = ?, file_size = ?, published = ?,"
            " duration = CASE WHEN ? > 0 THEN ? ELSE duration END,"
            " image_url = ?, chapters_url = ?, chapter_count = CASE WHEN ? THEN chapter_count ELSE ? END,"
            " chapters_source = CASE WHEN ? THEN chapters_source ELSE ? END,"
            " notes_checked = CASE WHEN ? THEN notes_checked ELSE ? END,"
            " meta_hash = ?, season = ?, episode_number = ?, episode_type = ?, transcripts = ? WHERE id = ?"));
    QSqlQuery deleteChapters(db);
    deleteChapters.prepare(QStringLiteral("DELETE FROM chapters WHERE episode_id = ?"));
    QSqlQuery insertChapter(db);
    insertChapter.prepare(QStringLiteral(
            "INSERT INTO chapters (episode_id, start_ms, title, href, image) VALUES (?, ?, ?, ?, ?)"));
    QSqlQuery deleteAlternates(db);
    deleteAlternates.prepare(QStringLiteral("DELETE FROM episode_alternates WHERE episode_id = ?"));
    QSqlQuery insertAlternate(db);
    insertAlternate.prepare(QStringLiteral(
            "INSERT INTO episode_alternates (episode_id, position, url, mime_type, length, bitrate, height,"
            " title, lang, rel, is_default) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));

    int newEpisodes = 0;
    QSet<QString> seen;
    for (int i = 0; i < feed.episodes.size(); ++i) {
        const ParsedEpisode &e = feed.episodes.at(i);
        if (seen.contains(e.guid)) {
            continue;   // duplicate guid inside one feed: first one wins
        }
        seen.insert(e.guid);
        const QString hash = metaHash(e);
        qint64 episodeId = -1;
        bool writeChapters = false;
        // (1.7) Own chapters of the feed win; else the ones from the show
        // notes (only when the parse worker looked at this episode)
        const bool fromNotes = e.chapters.isEmpty() && e.notesParsed;
        const QList<ParsedChapter> &chaptersToStore = fromNotes ? e.notesChapters : e.chapters;
        const int sourceToStore = (fromNotes && !chaptersToStore.isEmpty()) ? 1 : 0;
        const int checkedToStore = e.notesParsed ? int(ShownotesChapters::RulesVersion) : 0;

        qint64 importedId = -1;
        if (!existing.contains(e.guid) && !importedBare.isEmpty() && !e.url.isEmpty() && !e.guid.isEmpty()) {
            importedId = imported.value(e.url, importedBare.value(withoutQuery(e.url), -1));
            if (importedId < 0 && e.published > 0) {
                // (435) Same title, at most two days apart
                const QList<QPair<qint64, qint64>> same = importedTitles.values(e.title.trimmed().toLower());
                qint64 best = 2 * 86400 + 1;
                for (int k = 0; k < same.size(); ++k) {
                    const qint64 apart = qAbs(same.at(k).second - e.published);
                    if (apart < best && !adopted.contains(same.at(k).first)) {
                        best = apart;
                        importedId = same.at(k).first;
                    }
                }
            }
            if (adopted.contains(importedId)) {
                importedId = -1;        // taken by an earlier episode of this feed
            }
        }
        if (importedId > 0) {
            adopted.insert(importedId);
            adopt.addBindValue(sqlText(e.guid));
            adopt.addBindValue(importedId);
            if (adopt.exec()) {
                newGuids.append(qMakePair(placeholderGuids.value(importedId), e.guid));
                existing.insert(e.guid, qMakePair(importedId, QString()));     // updated below (hash differs)
            }
        }
        if (existing.contains(e.guid)) {
            const QPair<qint64, QString> stored = existing.value(e.guid);
            if (stored.second == hash) {
                continue;   // unchanged - the common case
            }
            episodeId = stored.first;
            update.addBindValue(sqlText(e.url));
            update.addBindValue(sqlText(e.title));
            update.addBindValue(sqlText(e.description));
            update.addBindValue(sqlText(e.descriptionHtml));
            update.addBindValue(sqlText(e.link));
            update.addBindValue(sqlText(e.mimeType));
            update.addBindValue(e.fileSize);
            update.addBindValue(e.published > 0 ? e.published : timestamp);
            update.addBindValue(e.duration);
            update.addBindValue(e.duration);
            update.addBindValue(sqlText(e.imageUrl));
            update.addBindValue(sqlText(e.chaptersUrl));
            // Chapters loaded from podcast:chapters (JSON) are kept as long
            // as the feed only names the JSON file and has no own chapters
            const bool keepChapters = e.chapters.isEmpty() && !e.chaptersUrl.isEmpty()
                    && !notesSourced.contains(episodeId);
            update.addBindValue(keepChapters ? 1 : 0);
            update.addBindValue(chaptersToStore.size());
            update.addBindValue(keepChapters ? 1 : 0);
            update.addBindValue(sourceToStore);
            update.addBindValue(keepChapters ? 1 : 0);
            update.addBindValue(checkedToStore);
            update.addBindValue(sqlText(hash));
            update.addBindValue(e.season);
            update.addBindValue(e.episodeNumber);
            update.addBindValue(sqlText(e.type));
            update.addBindValue(sqlText(Transcript::offersToJson(e.transcripts)));
            update.addBindValue(episodeId);
            if (!update.exec()) {
                fail(QStringLiteral("applyFeed update"), update.lastError().text());
                db.rollback();
                return -1;
            }
            writeChapters = !keepChapters;
        } else {
            const bool isNew = state.neverUpdated
                    ? ((e.published == newestPublished && e.published > 0) || (newestPublished == 0 && i == 0))
                    : (e.published <= 0 || e.published >= backCatalogBefore);
            insert.addBindValue(podcastId);
            insert.addBindValue(sqlText(e.guid));
            insert.addBindValue(sqlText(e.url));
            insert.addBindValue(sqlText(e.title));
            insert.addBindValue(sqlText(e.description));
            insert.addBindValue(sqlText(e.descriptionHtml));
            insert.addBindValue(sqlText(e.link));
            insert.addBindValue(sqlText(e.mimeType));
            insert.addBindValue(e.fileSize);
            insert.addBindValue(e.published > 0 ? e.published : timestamp);
            insert.addBindValue(e.duration);
            insert.addBindValue(sqlText(e.imageUrl));
            insert.addBindValue(sqlText(e.chaptersUrl));
            insert.addBindValue(chaptersToStore.size());
            insert.addBindValue(sqlText(hash));
            insert.addBindValue(isNew ? 1 : 0);
            insert.addBindValue(timestamp);
            insert.addBindValue(e.season);
            insert.addBindValue(e.episodeNumber);
            insert.addBindValue(sqlText(e.type));
            insert.addBindValue(sourceToStore);
            insert.addBindValue(checkedToStore);
            insert.addBindValue(sqlText(Transcript::offersToJson(e.transcripts)));
            if (!insert.exec()) {
                fail(QStringLiteral("applyFeed insert"), insert.lastError().text());
                db.rollback();
                return -1;
            }
            episodeId = insert.lastInsertId().toLongLong();
            writeChapters = !chaptersToStore.isEmpty();
            ++newEpisodes;
        }

        // (244) Alternative versions: written whenever the episode was
        // written (its hash covers them - only when there are any, so
        // episodes with alternatives are written once after the update)
        deleteAlternates.addBindValue(episodeId);
        deleteAlternates.exec();
        for (int a = 0; a < e.alternates.size(); ++a) {
            const ParsedAlternate &alt = e.alternates.at(a);
            insertAlternate.addBindValue(episodeId);
            insertAlternate.addBindValue(a);
            insertAlternate.addBindValue(sqlText(alt.url));
            insertAlternate.addBindValue(sqlText(alt.mimeType));
            insertAlternate.addBindValue(alt.length);
            insertAlternate.addBindValue(alt.bitrate);
            insertAlternate.addBindValue(alt.height);
            insertAlternate.addBindValue(sqlText(alt.title));
            insertAlternate.addBindValue(sqlText(alt.lang));
            insertAlternate.addBindValue(sqlText(alt.rel));
            insertAlternate.addBindValue(alt.isDefault ? 1 : 0);
            insertAlternate.exec();
        }

        if (writeChapters) {
            deleteChapters.addBindValue(episodeId);
            deleteChapters.exec();
            for (int c = 0; c < chaptersToStore.size(); ++c) {
                const ParsedChapter &chapter = chaptersToStore.at(c);
                insertChapter.addBindValue(episodeId);
                insertChapter.addBindValue(chapter.startMs);
                insertChapter.addBindValue(sqlText(chapter.title));
                insertChapter.addBindValue(sqlText(chapter.href));
                insertChapter.addBindValue(sqlText(chapter.image));
                insertChapter.exec();
            }
        }
    }

    if (!db.commit()) {
        fail(QStringLiteral("applyFeed commit"), db.lastError().text());
        db.rollback();
        return -1;
    }
    for (int i = 0; m_guidChanged && i < newGuids.size(); ++i) {
        m_guidChanged(podcastId, newGuids.at(i).first, newGuids.at(i).second);
    }
    return newEpisodes;
}

// --- Local playback state ---------------------------------------------------

QList<TranscriptOffer> Database::transcriptOffers(qint64 episodeId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT transcripts FROM episodes WHERE id = ?"));
    q.addBindValue(episodeId);
    return q.exec() && q.next() ? Transcript::offersFromJson(q.value(0).toString()) : QList<TranscriptOffer>();
}

QList<TranscriptWant> Database::transcriptWants(const QString &where, qint64 value) const
{
    QList<TranscriptWant> list;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT e.id, e.podcast_id, e.published, e.guid, e.transcripts, p.url, p.language, p.archived, p.added,"
                             " COALESCE(m.state, 0), COALESCE(m.tries, 0), COALESCE(m.at, 0), e.added"
                             " FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                             " LEFT JOIN transcript_marks m ON m.episode_id = e.id"
                             " WHERE e.transcripts <> '' AND ") + where
              + QStringLiteral(" ORDER BY e.published DESC, e.id DESC"));
    q.addBindValue(value);
    if (!q.exec()) {
        fail(QStringLiteral("transcriptWants"), q.lastError().text());
        return list;
    }
    while (q.next()) {
        TranscriptWant w;
        w.episodeId = q.value(0).toLongLong();
        w.podcastId = q.value(1).toLongLong();
        w.published = q.value(2).toLongLong();
        w.guid = q.value(3).toString();
        w.offers = q.value(4).toString();
        w.feedUrl = q.value(5).toString();
        w.language = q.value(6).toString();
        w.ended = q.value(7).toInt() != 0;
        w.subscribed = q.value(8).toLongLong();
        w.mark = q.value(9).toInt();
        w.tries = q.value(10).toInt();
        w.markedAt = q.value(11).toLongLong();
        w.added = q.value(12).toLongLong();
        list.append(w);
    }
    return list;
}

QList<TranscriptWant> Database::failedTranscripts() const
{
    return transcriptWants(QStringLiteral("p.provisional = 0 AND e.download_state = 2 AND m.state IN (%1, %2) AND ? = 0")
                           .arg(int(TranscriptNotThere)).arg(int(TranscriptNotNow)), 0);
}

QList<TranscriptWant> Database::offeredTranscripts(qint64 podcastId, int newest, qint64 addedSince) const
{
    const QList<TranscriptWant> list = podcastId > 0
            ? transcriptWants(QStringLiteral("e.podcast_id = ?"), podcastId)
            : transcriptWants(QStringLiteral("p.provisional = 0 AND e.added >= ?"), addedSince);
    if (newest <= 0) {
        return list;
    }
    // Only those among the newest episodes of their podcast
    QHash<qint64, QSet<qint64> > among;
    QList<TranscriptWant> kept;
    for (int i = 0; i < list.size(); ++i) {
        const qint64 id = list.at(i).podcastId;
        if (!among.contains(id)) {
            QSet<qint64> &ids = among[id];
            QSqlQuery n(handle());
            n.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? ORDER BY published DESC, id DESC LIMIT ?"));
            n.addBindValue(id);
            n.addBindValue(newest);
            for (bool ok = n.exec(); ok && n.next();) {
                ids.insert(n.value(0).toLongLong());
            }
        }
        if (among.value(id).contains(list.at(i).episodeId)) {
            kept.append(list.at(i));
        }
    }
    return kept;
}

bool Database::hasTranscriptOffers(qint64 podcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT 1 FROM episodes WHERE transcripts <> '' AND podcast_id = ? LIMIT 1"));
    q.addBindValue(podcastId);
    return q.exec() && q.next();
}

void Database::setTranscriptMark(qint64 episodeId, TranscriptMark mark)
{
    QSqlQuery q(handle());
    if (mark == NoTranscriptMark) {
        q.prepare(QStringLiteral("DELETE FROM transcript_marks WHERE episode_id = ?"));
        q.addBindValue(episodeId);
    } else {
        // Counts the tries that did not work; nothing for an episode that is gone
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO transcript_marks (episode_id, state, tries, at)"
                                 " SELECT id, ?, COALESCE((SELECT tries FROM transcript_marks WHERE episode_id = ?), 0) + ?, ?"
                                 " FROM episodes WHERE id = ?"));
        q.addBindValue(int(mark));
        q.addBindValue(episodeId);
        q.addBindValue(mark == TranscriptNotThere || mark == TranscriptNotNow ? 1 : 0);
        q.addBindValue(QDateTime::currentMSecsSinceEpoch() / 1000);
        q.addBindValue(episodeId);
    }
    if (!q.exec()) {
        fail(QStringLiteral("setTranscriptMark"), q.lastError().text());
    }
}

Database::TranscriptMark Database::transcriptMark(qint64 episodeId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT state FROM transcript_marks WHERE episode_id = ?"));
    q.addBindValue(episodeId);
    return q.exec() && q.next() ? TranscriptMark(q.value(0).toInt()) : NoTranscriptMark;
}

qint64 Database::newestEpisodeId() const
{
    QSqlQuery q(handle());
    return q.exec(QStringLiteral("SELECT COALESCE(MAX(id), 0) FROM episodes")) && q.next() ? q.value(0).toLongLong() : 0;
}

QList<qint64> Database::episodeIds(const QList<QPair<QString, QString> > &feedsAndGuids, QHash<qint64, qint64> *published) const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT e.id, e.published FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                             " WHERE e.guid = ? AND p.url = ?"));
    for (int i = 0; i < feedsAndGuids.size(); ++i) {
        q.bindValue(0, sqlText(feedsAndGuids.at(i).second));
        q.bindValue(1, sqlText(feedsAndGuids.at(i).first));
        ids.append(q.exec() && q.next() ? q.value(0).toLongLong() : 0);
        if (published && ids.last() > 0) {
            published->insert(ids.last(), q.value(1).toLongLong());
        }
    }
    return ids;
}

bool Database::recordPlayback(qint64 episodeId, int started, int position, int total)
{
    const qint64 timestamp = now();
    const bool finished = isFinishedPosition(position, total);
    QSqlQuery q(handle());
    q.prepare(QStringLiteral(
            "UPDATE episodes SET played = ?, position = ?, position_updated = ?, last_played = ?,"
            " is_new = 0, duration = CASE WHEN duration > 0 THEN duration ELSE ? END WHERE id = ?"));
    q.addBindValue(finished ? 1 : 0);
    q.addBindValue(finished ? 0 : qMax(0, position));
    q.addBindValue(timestamp);
    q.addBindValue(timestamp);
    q.addBindValue(qMax(0, total));
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("recordPlayback"), q.lastError().text());
    }
    if (q.numRowsAffected() == 0) {
        return fail(QStringLiteral("recordPlayback"), QStringLiteral("no episode with id %1").arg(episodeId));
    }
    queueAction(episodeId, QStringLiteral("play"), qMax(0, started), qMax(0, position), qMax(0, total), timestamp);
    return true;
}

// (1.7) Called only with a length the player has confirmed (never with the
// feed's length or a made-up one, see AppCore::confirmedLength): chapters
// from the show notes behind it were wrong (a time that is no time stamp of the episode) and go.
// Fewer than 3 left = the notes held no chapters after all. One cheap SELECT
// for the usual episode (no chapters from the notes).
bool Database::trimNotesChapters(qint64 episodeId, int totalSeconds)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT chapters_source, chapter_count FROM episodes WHERE id = ?"));
    q.addBindValue(episodeId);
    if (!q.exec() || !q.next() || q.value(0).toInt() != 1 || q.value(1).toInt() <= 0) {
        return false;
    }
    const int stored = q.value(1).toInt();
    q.finish();
    const qint64 endMs = qint64(totalSeconds) * 1000;
    QSqlQuery count(handle());
    count.prepare(QStringLiteral("SELECT COUNT(*) FROM chapters WHERE episode_id = ? AND start_ms < ?"));
    count.addBindValue(episodeId);
    count.addBindValue(endMs);
    if (!count.exec() || !count.next()) {
        return false;
    }
    const int inside = count.value(0).toInt();
    count.finish();
    if (inside >= stored) {
        return false;
    }
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery remove(db);
    if (inside >= 3) {
        remove.prepare(QStringLiteral("DELETE FROM chapters WHERE episode_id = ? AND start_ms >= ?"));
        remove.addBindValue(episodeId);
        remove.addBindValue(endMs);
    } else {
        remove.prepare(QStringLiteral("DELETE FROM chapters WHERE episode_id = ?"));
        remove.addBindValue(episodeId);
    }
    remove.exec();
    QSqlQuery update(db);
    update.prepare(QStringLiteral("UPDATE episodes SET chapter_count = ?, chapters_source = ? WHERE id = ?"));
    update.addBindValue(inside >= 3 ? inside : 0);
    update.addBindValue(inside >= 3 ? 1 : 0);
    update.addBindValue(episodeId);
    update.exec();
    if (!db.commit()) {
        db.rollback();
        fail(QStringLiteral("trimNotesChapters"), db.lastError().text());
        return false;
    }
    return true;
}

bool Database::markPlayed(qint64 episodeId)
{
    int duration = 0;
    {
        QSqlQuery q(handle());
        q.prepare(QStringLiteral("SELECT duration FROM episodes WHERE id = ?"));
        q.addBindValue(episodeId);
        if (!q.exec() || !q.next()) {
            return fail(QStringLiteral("markPlayed"), QStringLiteral("no episode with id %1").arg(episodeId));
        }
        duration = q.value(0).toInt();
    }
    // Played = position at the end; with unknown duration 1 of 1 second
    const int total = duration > 0 ? duration : 1;
    const bool ok = recordPlayback(episodeId, 0, total, total);
    if (ok && duration <= 0) {
        // (289) The made-up second must not become the episode's length
        QSqlQuery reset(handle());
        reset.prepare(QStringLiteral("UPDATE episodes SET duration = 0 WHERE id = ? AND duration = 1"));
        reset.addBindValue(episodeId);
        reset.exec();
    }
    return ok;
}

bool Database::markUnplayed(qint64 episodeId)
{
    const qint64 timestamp = now();
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET played = 0, position = 0, position_updated = ?"
                             " WHERE id = ?"));
    q.addBindValue(timestamp);
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("markUnplayed"), q.lastError().text());
    }
    if (q.numRowsAffected() == 0) {
        return fail(QStringLiteral("markUnplayed"), QStringLiteral("no episode with id %1").arg(episodeId));
    }
    queueAction(episodeId, QStringLiteral("new"), -1, -1, -1, timestamp);
    return true;
}

// (253) "Remove from New episodes": only the "new" flag, the listening
// state stays as it is (unplayed, its position). Local only - the sync
// services know no "new" flag, so nothing is queued.
bool Database::clearNew(qint64 episodeId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET is_new = 0 WHERE id = ?"));
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("clearNew"), q.lastError().text());
    }
    return true;
}

// (302) The flag again (undo of "to the playlist" on the New episodes page)
bool Database::setNew(qint64 episodeId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET is_new = 1 WHERE id = ? AND played = 0 AND position = 0"
                             " AND NOT EXISTS (SELECT 1 FROM podcasts p WHERE p.id = podcast_id AND ")
              + isBookSql(QStringLiteral("p")) + QLatin1Char(')'));
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("setNew"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

// (302) A podcast shown on the page again: its old flags would flood "New"
bool Database::clearNewOfPodcast(qint64 podcastId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET is_new = 0 WHERE podcast_id = ? AND is_new = 1"));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("clearNewOfPodcast"), q.lastError().text());
    }
    return true;
}

// (302) Setting "home.hiddenPodcasts": podcast ids, comma separated. Local
// view of this phone (kept in the database copy, not synchronized)
QList<qint64> Database::hiddenFromNew() const
{
    QList<qint64> ids;
    const QStringList parts = setting(QStringLiteral("home.hiddenPodcasts")).split(QLatin1Char(','), QString::SkipEmptyParts);
    for (const QString &part : parts) {
        bool ok = false;
        const qint64 id = part.trimmed().toLongLong(&ok);
        if (ok && id > 0 && !ids.contains(id)) {
            ids.append(id);
        }
    }
    return ids;
}

// (334) Setting "stats.hiddenPodcasts": podcast ids, comma separated, like
// "home.hiddenPodcasts". Their listening time stays in the log but counts
// nowhere (statistics page, listening line, shared web page) until shown
// again. Local, part of the database copy, not synchronized.
QList<qint64> Database::statsHidden() const
{
    QList<qint64> ids;
    const QStringList parts = setting(QStringLiteral("stats.hiddenPodcasts")).split(QLatin1Char(','), QString::SkipEmptyParts);
    for (const QString &part : parts) {
        bool ok = false;
        const qint64 id = part.trimmed().toLongLong(&ok);
        if (ok && id > 0 && !ids.contains(id)) {
            ids.append(id);
        }
    }
    return ids;
}

bool Database::setStatsHidden(const QList<qint64> &ids)
{
    QStringList parts;
    for (qint64 id : ids) {
        parts << QString::number(id);
    }
    return setSetting(QStringLiteral("stats.hiddenPodcasts"), parts.join(QLatin1Char(',')));
}

// SQL condition on the column podcast_id: true for podcasts not hidden.
// Only numbers from statsHidden() go into the text.
QString Database::statsShownFilter() const
{
    const QList<qint64> ids = statsHidden();
    if (ids.isEmpty()) {
        return QStringLiteral("1 = 1");
    }
    QStringList parts;
    for (qint64 id : ids) {
        parts << QString::number(id);
    }
    return QStringLiteral("podcast_id NOT IN (") + parts.join(QLatin1Char(',')) + QLatin1Char(')');
}

QString Database::listeningTitle(qint64 podcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT MAX(podcast_title) FROM listening_log WHERE podcast_id = ?"));
    q.addBindValue(podcastId);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

// (335) Setting "home.downloadFilter" of the page New episodes: "" all,
// "downloaded", "notDownloaded". A running download counts as not
// downloaded, an archived copy as downloaded (download_state 2).
QString Database::homeDownloadFilter() const
{
    const QString f = setting(QStringLiteral("home.downloadFilter"));
    return f == QLatin1String("downloaded") || f == QLatin1String("notDownloaded") ? f : QString();
}

// SQL condition on episodes e for that filter; empty without a filter
QString Database::homeDownloadCondition() const
{
    const QString f = homeDownloadFilter();
    if (f == QLatin1String("downloaded")) {
        return QStringLiteral("e.download_state = 2");
    }
    if (f == QLatin1String("notDownloaded")) {
        return QStringLiteral("e.download_state != 2");
    }
    return QString();
}

bool Database::setHiddenFromNew(const QList<qint64> &ids)
{
    QStringList parts;
    for (qint64 id : ids) {
        parts << QString::number(id);
    }
    return setSetting(QStringLiteral("home.hiddenPodcasts"), parts.join(QLatin1Char(',')));
}

// (293) "Remove all" in the New episodes list: the flag of all episodes
static QString podcastSortKey(const QString &title)
{
    int i = 0;
    while (i < title.size() && !title.at(i).isLetterOrNumber()) {
        ++i;
    }
    return i < title.size() ? title.mid(i) : title;
}

QString Database::compactForSearch(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch.isSpace() || ch == QLatin1Char('-') || ch == QLatin1Char('.') || ch == QLatin1Char('\'')
                || ch == QChar(0x2019) || ch == QChar(0x2013)) {
            continue;
        }
        result += ch;
    }
    return result;
}

bool Database::containsLoosely(const QString &text, const QString &needle)
{
    if (text.contains(needle, Qt::CaseInsensitive)) {
        return true;
    }
    const QString compact = compactForSearch(needle);
    return compact.length() >= 2 && compactForSearch(text).contains(compact, Qt::CaseInsensitive);
}

QString Database::foldForSearch(const QString &text)
{
    // (review 353) Decomposed umlauts (u + U+0308) as the composed ones
    const QString source = text.normalized(QString::NormalizationForm_C);
    QString result;
    result.reserve(source.size() + 4);
    for (int i = 0; i < source.size(); ++i) {
        const QChar ch = source.at(i);
        if (ch.isSpace() || ch == QLatin1Char('-') || ch == QLatin1Char('.') || ch == QLatin1Char('\'')
                || ch == QChar(0x2019) || ch == QChar(0x2013)) {
            continue;
        }
        const QChar lower = ch.toLower();
        switch (lower.unicode()) {
        case 0x00E4: result += QStringLiteral("ae"); break;
        case 0x00F6: result += QStringLiteral("oe"); break;
        case 0x00FC: result += QStringLiteral("ue"); break;
        case 0x00DF: result += QStringLiteral("ss"); break;
        default: result += lower; break;
        }
    }
    return result;
}

Database::SearchTerm Database::prepareSearch(const QString &needle)
{
    SearchTerm term;
    term.raw = needle.trimmed();
    term.folded = foldForSearch(term.raw);
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const QStringList parts = term.raw.split(space, QString::SkipEmptyParts);
    if (parts.size() >= 2) {
        for (int i = 0; i < parts.size(); ++i) {
            // (review 353) "ct 4": single characters would match nearly anything
            const QString word = foldForSearch(parts.at(i));
            if (word.length() >= 2) {
                term.words << word;
            }
        }
        if (term.words.size() < 2) {
            term.words.clear();
        }
    }
    return term;
}

bool Database::matchesSearch(const QStringList &fields, const QString &needle)
{
    return matchesSearch(fields, prepareSearch(needle));
}

bool Database::matchesSearch(const QStringList &fields, const SearchTerm &term, int titleField)
{
    if (term.folded.length() < 2) {
        return false;
    }
    QStringList folded;
    for (int i = 0; i < fields.size(); ++i) {
        folded << foldForSearch(fields.at(i));
        if ((titleField < 0 || i == titleField)
                && (fields.at(i).contains(term.raw, Qt::CaseInsensitive) || folded.last().contains(term.folded))) {
            return true;
        }
    }
    if (term.words.isEmpty()) {
        return false;
    }
    bool inTitle = titleField < 0;
    for (int w = 0; w < term.words.size(); ++w) {
        bool hit = false;
        for (int i = 0; i < folded.size(); ++i) {
            if (folded.at(i).contains(term.words.at(w))) {
                hit = true;
                if (i == titleField) {
                    inTitle = true;
                }
            }
        }
        if (!hit) {
            return false;
        }
    }
    return inTitle;
}

QList<EpisodeRow> Database::searchEpisodes(const QString &needle, int limit) const
{
    QList<EpisodeRow> result;
    const SearchTerm term = prepareSearch(needle);
    if (term.folded.length() < 2) {
        return result;
    }
    // Titles only (small): matched here, then the rows of the hits. The
    // podcast name is folded once per podcast (review 353)
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT e.id, e.title, e.podcast_id, COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url)"
                               " FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                               " WHERE p.provisional = 0 ORDER BY e.published DESC, e.id DESC"))) {
        fail(QStringLiteral("searchEpisodes"), q.lastError().text());
        return result;
    }
    QHash<qint64, QString> podcastFolded;
    QList<qint64> ids;
    while (q.next() && (limit < 0 || ids.size() < limit)) {
        const QString title = q.value(1).toString();
        const QString foldedTitle = foldForSearch(title);
        // The whole term in the title: the quick case
        if (title.contains(term.raw, Qt::CaseInsensitive) || foldedTitle.contains(term.folded)) {
            ids << q.value(0).toLongLong();
            continue;
        }
        if (term.words.isEmpty()) {
            continue;
        }
        const qint64 podcastId = q.value(2).toLongLong();
        if (!podcastFolded.contains(podcastId)) {
            podcastFolded.insert(podcastId, foldForSearch(q.value(3).toString()));
        }
        const QString &foldedPodcast = podcastFolded[podcastId];
        bool inTitle = false;
        bool all = true;
        for (int w = 0; w < term.words.size() && all; ++w) {
            const bool t = foldedTitle.contains(term.words.at(w));
            inTitle = inTitle || t;
            all = t || foldedPodcast.contains(term.words.at(w));
        }
        if (all && inTitle) {
            ids << q.value(0).toLongLong();
        }
    }
    q.finish();
    for (int i = 0; i < ids.size(); ++i) {
        const EpisodeRow row = episode(ids.at(i));
        if (row.id != 0) {
            result << row;
        }
    }
    return result;
}

int Database::comparePodcastTitles(const QString &a, const QString &b)
{
    static QCollator collator;
    static bool ready = false;
    if (!ready) {
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        collator.setNumericMode(true);
        ready = true;
    }
    return collator.compare(podcastSortKey(a), podcastSortKey(b));
}

QList<qint64> Database::homeHiddenIds() const
{
    QList<qint64> ids = m_showHiddenOnHome ? QList<qint64>() : hiddenFromNew();
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    // By range: uses the index of the address
    // (478) Books; a folder of podcast episodes is shown as any podcast
    if (q.exec(QStringLiteral("SELECT p.id FROM podcasts p WHERE p.url >= 'file:' AND p.url < 'file;' AND ")
               + isBookSql(QStringLiteral("p")))) {
        while (q.next()) {
            const qint64 id = q.value(0).toLongLong();
            if (!ids.contains(id)) {
                ids.append(id);
            }
        }
    }
    return ids;
}

QList<EpisodeRef> Database::homeUnplayedRefs(bool onlyNew) const
{
    QList<EpisodeRef> result;
    QString sql = QStringLiteral("SELECT e.id, e.podcast_id, COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url)"
                                 " FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                                 " WHERE p.provisional = 0 AND e.played = 0");
    if (onlyNew) {
        sql += QStringLiteral(" AND e.is_new = 1");     // (322) "New" by podcast
    }
    const QString loaded = homeDownloadCondition();     // (335)
    if (!loaded.isEmpty()) {
        sql += QStringLiteral(" AND ") + loaded;
    }
    const QList<qint64> hidden = homeHiddenIds();    // (398e) empty while "Show hidden episodes" is on
    if (!hidden.isEmpty()) {
        QStringList ids;
        for (qint64 id : hidden) {
            ids << QString::number(id);
        }
        sql += QStringLiteral(" AND e.podcast_id NOT IN (") + ids.join(QLatin1Char(',')) + QLatin1Char(')');
    }
    sql += QStringLiteral(" ORDER BY e.published DESC, e.id DESC");
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(sql)) {
        fail(QStringLiteral("homeUnplayedRefs"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        EpisodeRef r;
        r.id = q.value(0).toLongLong();
        r.podcastId = q.value(1).toLongLong();
        r.podcastTitle = q.value(2).toString();
        result.append(r);
    }
    return result;
}

int Database::homeNewCount() const
{
    return homeCount(true, true);
}

// (335) Rows of the page: "New" (onlyNew) or "All unplayed", with or without
// the download filter - for the chip and "4 of 12"
int Database::homeCount(bool onlyNew, bool filtered) const
{
    // Same rows as episodes(..., HomeNew/HomeUnplayed): subscribed, unplayed,
    // (flag set,) not hidden - without the limit of the list
    QString sql = QStringLiteral("SELECT COUNT(*) FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                                 " WHERE p.provisional = 0 AND e.played = 0");
    if (onlyNew) {
        sql += QStringLiteral(" AND e.is_new = 1");
    }
    const QString loaded = filtered ? homeDownloadCondition() : QString();
    if (!loaded.isEmpty()) {
        sql += QStringLiteral(" AND ") + loaded;
    }
    const QList<qint64> hidden = homeHiddenIds();    // (398e) empty while "Show hidden episodes" is on
    if (!hidden.isEmpty()) {
        QStringList ids;
        for (qint64 id : hidden) {
            ids << QString::number(id);
        }
        sql += QStringLiteral(" AND e.podcast_id NOT IN (") + ids.join(QLatin1Char(',')) + QLatin1Char(')');
    }
    QSqlQuery q(handle());
    if (!q.exec(sql) || !q.next()) {
        return 0;
    }
    return q.value(0).toInt();
}

// (340) Unplayed (onlyNew: flagged new) episodes in the podcasts hidden
// from New episodes, without the download filter - for the line
// "3 podcasts hidden · 5 new episodes in them" (Thomas 17 Nov)
int Database::homeHiddenCount(bool onlyNew) const
{
    const QList<qint64> hidden = hiddenFromNew();
    if (hidden.isEmpty()) {
        return 0;
    }
    QStringList ids;
    for (qint64 id : hidden) {
        ids << QString::number(id);
    }
    QString sql = QStringLiteral("SELECT COUNT(*) FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                                 " WHERE p.provisional = 0 AND e.played = 0");
    if (onlyNew) {
        sql += QStringLiteral(" AND e.is_new = 1");
    }
    sql += QStringLiteral(" AND e.podcast_id IN (") + ids.join(QLatin1Char(',')) + QLatin1Char(')');
    QSqlQuery q(handle());
    if (!q.exec(sql) || !q.next()) {
        return 0;
    }
    return q.value(0).toInt();
}

// (340) Hidden podcasts still subscribed (the list can keep ids of removed ones)
int Database::hiddenFromNewCount() const
{
    const QList<qint64> hidden = hiddenFromNew();
    if (hidden.isEmpty()) {
        return 0;
    }
    QStringList ids;
    for (qint64 id : hidden) {
        ids << QString::number(id);
    }
    QSqlQuery q(handle());
    if (!q.exec(QStringLiteral("SELECT COUNT(*) FROM podcasts WHERE provisional = 0 AND id IN (")
                + ids.join(QLatin1Char(',')) + QLatin1Char(')')) || !q.next()) {
        return 0;
    }
    return q.value(0).toInt();
}

// (340) The same per podcast (all subscribed podcasts), for the choice page
QHash<qint64, int> Database::homeCountsByPodcast(bool onlyNew) const
{
    QHash<qint64, int> result;
    QString sql = QStringLiteral("SELECT e.podcast_id, COUNT(*) FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                                 " WHERE p.provisional = 0 AND e.played = 0");
    if (onlyNew) {
        sql += QStringLiteral(" AND e.is_new = 1");
    }
    sql += QStringLiteral(" GROUP BY e.podcast_id");
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(sql)) {
        fail(QStringLiteral("homeCountsByPodcast"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        result.insert(q.value(0).toLongLong(), q.value(1).toInt());
    }
    return result;
}

QVariantList Database::homeEpisodesOfPodcast(qint64 podcastId, bool onlyNew, int limit) const
{
    QVariantList list;
    QString sql = QStringLiteral("SELECT id, title, published FROM episodes WHERE podcast_id = ? AND played = 0");
    if (onlyNew) {
        sql += QStringLiteral(" AND is_new = 1");
    }
    sql += QStringLiteral(" ORDER BY published DESC, id DESC LIMIT ?");
    QSqlQuery q(handle());
    q.prepare(sql);
    q.addBindValue(podcastId);
    q.addBindValue(limit);
    if (!q.exec()) {
        fail(QStringLiteral("homeEpisodesOfPodcast"), q.lastError().text());
        return list;
    }
    while (q.next()) {
        QVariantMap map;
        map.insert(QStringLiteral("episodeId"), double(q.value(0).toLongLong()));
        map.insert(QStringLiteral("title"), q.value(1).toString());
        map.insert(QStringLiteral("published"), double(q.value(2).toLongLong()) * 1000.0);
        list.append(map);
    }
    return list;
}

bool Database::clearAllNew(qint64 upToEpisodeId)
{
    QSqlQuery q(handle());
    if (upToEpisodeId >= 0) {
        // (322) Episodes that came in while the countdown ran stay "new"
        // (340) Hidden podcasts keep theirs (the page did not show them)
        QString sql = QStringLiteral("UPDATE episodes SET is_new = 0 WHERE is_new = 1 AND id <= ?");
        const QList<qint64> hidden = homeHiddenIds();    // (398e) empty while "Show hidden episodes" is on
        if (!hidden.isEmpty()) {
            QStringList ids;
            for (qint64 id : hidden) {
                ids << QString::number(id);
            }
            sql += QStringLiteral(" AND podcast_id NOT IN (") + ids.join(QLatin1Char(',')) + QLatin1Char(')');
        }
        q.prepare(sql);
        q.addBindValue(upToEpisodeId);
        if (!q.exec()) {
            return fail(QStringLiteral("clearAllNew"), q.lastError().text());
        }
        return true;
    }
    if (!q.exec(QStringLiteral("UPDATE episodes SET is_new = 0 WHERE is_new = 1"))) {
        return fail(QStringLiteral("clearAllNew"), q.lastError().text());
    }
    return true;
}

// (335) "Clear %n shown": only the episodes the filtered page shows -
// subscribed, unplayed, not hidden, matching the download filter; up to the
// snapshot of the tap (322)
bool Database::clearShownNew(qint64 upToEpisodeId, const QString &filter)
{
    // (336) The filter given (the one of the tap); only the two known values
    const QString loaded = filter == QLatin1String("downloaded") ? QStringLiteral("e.download_state = 2")
                         : filter == QLatin1String("notDownloaded") ? QStringLiteral("e.download_state != 2")
                         : QString();
    if (loaded.isEmpty()) {
        return clearAllNew(upToEpisodeId);
    }
    QString sql = QStringLiteral("UPDATE episodes SET is_new = 0 WHERE id IN (SELECT e.id FROM episodes e"
                                 " JOIN podcasts p ON p.id = e.podcast_id WHERE p.provisional = 0"
                                 " AND e.played = 0 AND e.is_new = 1 AND e.id <= ? AND ") + loaded;
    const QList<qint64> hidden = homeHiddenIds();    // (398e) empty while "Show hidden episodes" is on
    if (!hidden.isEmpty()) {
        QStringList ids;
        for (qint64 id : hidden) {
            ids << QString::number(id);
        }
        sql += QStringLiteral(" AND e.podcast_id NOT IN (") + ids.join(QLatin1Char(',')) + QLatin1Char(')');
    }
    sql += QLatin1Char(')');
    QSqlQuery q(handle());
    q.prepare(sql);
    q.addBindValue(upToEpisodeId >= 0 ? upToEpisodeId : std::numeric_limits<qint64>::max());
    if (!q.exec()) {
        return fail(QStringLiteral("clearShownNew"), q.lastError().text());
    }
    return true;
}

qint64 Database::maxNewEpisodeId() const
{
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT COALESCE(MAX(id), 0) FROM episodes WHERE is_new = 1")) && q.next()) {
        return q.value(0).toLongLong();
    }
    return 0;
}

// --- Settings ---------------------------------------------------------------

QHash<QString, QString> Database::settingsWithPrefix(const QString &prefix) const
{
    QHash<QString, QString> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    // substr instead of LIKE: no wildcards in the prefix
    q.prepare(QStringLiteral("SELECT key, value FROM settings WHERE substr(key, 1, length(?)) = ? AND value <> ''"));
    q.addBindValue(sqlText(prefix));
    q.addBindValue(sqlText(prefix));
    if (!q.exec()) {
        fail(QStringLiteral("settingsWithPrefix"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        result.insert(q.value(0).toString().mid(prefix.length()), q.value(1).toString());
    }
    return result;
}

QHash<qint64, QString> Database::podcastSettings(const QString &name) const
{
    QHash<qint64, QString> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT key, value FROM settings WHERE key LIKE 'podcast.%' AND value <> ''"
                             " AND substr(key, -length(?)) = ?"));
    const QString suffix = QLatin1Char('.') + name;
    q.addBindValue(sqlText(suffix));
    q.addBindValue(sqlText(suffix));
    if (!q.exec()) {
        fail(QStringLiteral("podcastSettings"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        const QString key = q.value(0).toString();
        // podcast.<id>.<name>
        const QString middle = key.mid(8, key.length() - 8 - suffix.length());
        bool ok = false;
        const qint64 id = middle.toLongLong(&ok);
        if (ok) {
            result.insert(id, q.value(1).toString());
        }
    }
    return result;
}

QString Database::setting(const QString &key, const QString &defaultValue) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT value FROM settings WHERE key = ?"));
    q.addBindValue(sqlText(key));
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return defaultValue;
}

bool Database::setSetting(const QString &key, const QString &value)
{
    if (key.endsWith(QLatin1String("notesChapters"))) {
        m_notesShown.clear();   // (1.7)
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO settings (key, value) VALUES (?, ?)"));
    q.addBindValue(sqlText(key));
    q.addBindValue(sqlText(value));
    if (!q.exec()) {
        return fail(QStringLiteral("setSetting"), q.lastError().text());
    }
    return true;
}

bool Database::removeSettings(const QString &prefix)
{
    m_notesShown.clear();   // (1.7)
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM settings WHERE substr(key, 1, length(?)) = ?"));
    q.addBindValue(sqlText(prefix));
    q.addBindValue(sqlText(prefix));
    if (!q.exec()) {
        return fail(QStringLiteral("removeSettings"), q.lastError().text());
    }
    return true;
}

bool Database::isSyncConfigured() const
{
    return !setting(QStringLiteral("sync.backend")).isEmpty()
            && !setting(QStringLiteral("sync.server")).isEmpty();
}

// --- Sync -------------------------------------------------------------------

void Database::queueSubscription(const QString &kind, const QString &url)
{
    if (!isSyncConfigured() || LocalFolders::isLocalUrl(url)) {     // (478) folders stay here
        return;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO sync_subscriptions (url, kind, created) VALUES (?, ?, ?)"));
    q.addBindValue(sqlText(url));
    q.addBindValue(sqlText(kind));
    q.addBindValue(now());
    if (!q.exec()) {
        fail(QStringLiteral("queueSubscription"), q.lastError().text());
    }
}

bool Database::queueAction(qint64 episodeId, const QString &action, int started, int position,
                           int total, qint64 timestamp)
{
    if (!isSyncConfigured()) {
        return true;
    }
    QSqlQuery find(handle());
    find.prepare(QStringLiteral("SELECT p.url, e.url, e.guid, p.provisional FROM episodes e"
                                " JOIN podcasts p ON p.id = e.podcast_id WHERE e.id = ?"));
    find.addBindValue(episodeId);
    if (!find.exec() || !find.next()) {
        return false;
    }
    // Not subscribed (147): nothing for the sync server; nor of a folder of the user (478)
    if (find.value(3).toInt() != 0 || LocalFolders::isLocalUrl(find.value(0).toString())) {
        return true;
    }
    const QString podcastUrl = find.value(0).toString();
    const QString episodeUrl = find.value(1).toString();
    const QString guid = find.value(2).toString();
    find.finish();

    // Only the latest action per episode matters (newest timestamp wins)
    QSqlQuery remove(handle());
    remove.prepare(QStringLiteral("DELETE FROM sync_outbox WHERE podcast_url = ? AND episode_url = ?"));
    remove.addBindValue(sqlText(podcastUrl));
    remove.addBindValue(sqlText(episodeUrl));
    remove.exec();

    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT INTO sync_outbox (podcast_url, episode_url, guid, action, timestamp,"
                             " started, position, total) VALUES (?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(sqlText(podcastUrl));
    q.addBindValue(sqlText(episodeUrl));
    q.addBindValue(sqlText(guid));
    q.addBindValue(sqlText(action));
    q.addBindValue(timestamp);
    q.addBindValue(started);
    q.addBindValue(position);
    q.addBindValue(total);
    if (!q.exec()) {
        return fail(QStringLiteral("queueAction"), q.lastError().text());
    }
    return true;
}

QStringList Database::outboxSubscriptions(const QString &kind) const
{
    QStringList urls;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT url FROM sync_subscriptions WHERE kind = ? ORDER BY created"));
    q.addBindValue(sqlText(kind));
    if (q.exec()) {
        while (q.next()) {
            urls.append(q.value(0).toString());
        }
    }
    return urls;
}

void Database::removeOutboxSubscriptions(const QStringList &urls)
{
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM sync_subscriptions WHERE url = ?"));
    for (int i = 0; i < urls.size(); ++i) {
        q.addBindValue(sqlText(urls.at(i)));
        q.exec();
    }
    db.commit();
}

static EpisodeAction actionFromQuery(const QSqlQuery &q)
{
    // Columns: id, podcast_url, episode_url, guid, action, timestamp, started, position, total
    EpisodeAction a;
    a.id = q.value(0).toLongLong();
    a.podcastUrl = q.value(1).toString();
    a.episodeUrl = q.value(2).toString();
    a.guid = q.value(3).toString();
    a.action = q.value(4).toString();
    a.timestamp = q.value(5).toLongLong();
    a.started = q.value(6).toInt();
    a.position = q.value(7).toInt();
    a.total = q.value(8).toInt();
    return a;
}

QList<EpisodeAction> Database::outboxActions(int limit) const
{
    QList<EpisodeAction> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT id, podcast_url, episode_url, guid, action, timestamp, started,"
                             " position, total FROM sync_outbox ORDER BY id LIMIT ?"));
    q.addBindValue(limit);
    if (q.exec()) {
        while (q.next()) {
            result.append(actionFromQuery(q));
        }
    }
    return result;
}

void Database::removeOutboxActions(const QList<qint64> &ids)
{
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM sync_outbox WHERE id = ?"));
    for (int i = 0; i < ids.size(); ++i) {
        q.addBindValue(ids.at(i));
        q.exec();
    }
    db.commit();
}

void Database::addPendingActions(const QList<EpisodeAction> &actions)
{
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT INTO sync_pending (podcast_url, episode_url, guid, action, timestamp,"
                             " started, position, total, received) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    const qint64 timestamp = now();
    for (int i = 0; i < actions.size(); ++i) {
        const EpisodeAction &a = actions.at(i);
        q.addBindValue(sqlText(a.podcastUrl));
        q.addBindValue(sqlText(a.episodeUrl));
        q.addBindValue(sqlText(a.guid));
        q.addBindValue(sqlText(a.action));
        q.addBindValue(a.timestamp);
        q.addBindValue(a.started);
        q.addBindValue(a.position);
        q.addBindValue(a.total);
        q.addBindValue(timestamp);
        if (!q.exec()) {
            fail(QStringLiteral("addPendingActions"), q.lastError().text());
        }
    }
    db.commit();
}

qint64 Database::findEpisodeForAction(const EpisodeAction &action) const
{
    QSqlQuery q(handle());
    const qint64 podcastId = action.podcastUrl.isEmpty() ? -1 : findPodcast(action.podcastUrl);

    if (podcastId >= 0) {
        if (!action.guid.isEmpty()) {
            q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND guid = ? LIMIT 1"));
            q.addBindValue(podcastId);
            q.addBindValue(sqlText(action.guid));
            if (q.exec() && q.next()) {
                return q.value(0).toLongLong();
            }
        }
        if (!action.episodeUrl.isEmpty()) {
            q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND url = ? LIMIT 1"));
            q.addBindValue(podcastId);
            q.addBindValue(sqlText(action.episodeUrl));
            if (q.exec() && q.next()) {
                return q.value(0).toLongLong();
            }
            // Same file, different tracking parameters
            const QString base = withoutQuery(action.episodeUrl);
            q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ?"
                                     " AND (url = ? OR substr(url, 1, ?) = ?) LIMIT 1"));
            q.addBindValue(podcastId);
            q.addBindValue(sqlText(base));
            q.addBindValue(base.size() + 1);
            q.addBindValue(sqlText(base + QLatin1Char('?')));
            if (q.exec() && q.next()) {
                return q.value(0).toLongLong();
            }
        }
    }

    // Podcast not found (e.g. a slightly different feed URL on another
    // device): accept a unique match by GUID or media URL across all podcasts
    if (!action.guid.isEmpty()) {
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE guid = ? LIMIT 2"));
        q.addBindValue(sqlText(action.guid));
        if (q.exec() && q.next()) {
            const qint64 id = q.value(0).toLongLong();
            if (!q.next()) {
                return id;
            }
        }
    }
    if (!action.episodeUrl.isEmpty()) {
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE url = ? LIMIT 2"));
        q.addBindValue(sqlText(action.episodeUrl));
        if (q.exec() && q.next()) {
            const qint64 id = q.value(0).toLongLong();
            if (!q.next()) {
                return id;
            }
        }
    }
    return -1;
}

ApplyResult Database::applyPendingActions()
{
    ApplyResult result;
    QList<EpisodeAction> actions;
    {
        QSqlQuery q(handle());
        q.setForwardOnly(true);
        // Oldest first, so the newest action of an episode is applied last
        if (q.exec(QStringLiteral("SELECT id, podcast_url, episode_url, guid, action, timestamp, started,"
                                  " position, total FROM sync_pending ORDER BY timestamp, id"))) {
            while (q.next()) {
                actions.append(actionFromQuery(q));
            }
        }
    }
    if (actions.isEmpty()) {
        return result;
    }

    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery state(db);
    state.prepare(QStringLiteral("SELECT position_updated, duration FROM episodes WHERE id = ?"));
    QSqlQuery play(db);
    play.prepare(QStringLiteral(
            "UPDATE episodes SET played = ?, position = ?, position_updated = ?, is_new = 0,"
            " last_played = MAX(last_played, ?),"
            " duration = CASE WHEN duration > 0 THEN duration ELSE ? END WHERE id = ?"));
    QSqlQuery markNew(db);
    // (302) "new" from another device = unplayed only: the flag is a local work
    // area (as the local "Mark as unplayed", which does not set it either)
    markNew.prepare(QStringLiteral("UPDATE episodes SET played = 0, position = 0,"
                                   " position_updated = ? WHERE id = ?"));
    QSqlQuery done(db);
    done.prepare(QStringLiteral("DELETE FROM sync_pending WHERE id = ?"));
    // (289) A newer state from the other device was applied: an older change
    // of this phone still waiting to be sent must not be sent after it
    QSqlQuery dropStale(db);
    dropStale.prepare(QStringLiteral("DELETE FROM sync_outbox WHERE podcast_url = ? AND episode_url = ?"
                                     " AND timestamp < ?"));

    for (int i = 0; i < actions.size(); ++i) {
        const EpisodeAction &a = actions.at(i);
        const qint64 episodeId = findEpisodeForAction(a);
        if (episodeId < 0) {
            ++result.pending;
            continue;
        }
        state.addBindValue(episodeId);
        qint64 updated = 0;
        int duration = 0;
        if (state.exec() && state.next()) {
            updated = state.value(0).toLongLong();
            duration = state.value(1).toInt();
        }
        state.finish();

        const QString action = a.action.toLower();
        if (a.timestamp <= updated) {
            ++result.older;
        } else if (action == QLatin1String("play") && a.position >= 0) {
            const int total = a.total > 0 ? a.total : duration;
            const bool finished = isFinishedPosition(a.position, total);
            play.addBindValue(finished ? 1 : 0);
            play.addBindValue(finished ? 0 : a.position);
            play.addBindValue(a.timestamp);
            play.addBindValue(a.timestamp);
            play.addBindValue(qMax(0, a.total));
            play.addBindValue(episodeId);
            play.exec();
            dropStale.addBindValue(a.podcastUrl);
            dropStale.addBindValue(a.episodeUrl);
            dropStale.addBindValue(a.timestamp);
            dropStale.exec();
            ++result.applied;
        } else if (action == QLatin1String("new")) {
            markNew.addBindValue(a.timestamp);
            markNew.addBindValue(episodeId);
            markNew.exec();
            dropStale.addBindValue(a.podcastUrl);
            dropStale.addBindValue(a.episodeUrl);
            dropStale.addBindValue(a.timestamp);
            dropStale.exec();
            ++result.applied;
        } else {
            ++result.older;     // download / delete: nothing to change here
        }
        done.addBindValue(a.id);
        done.exec();
    }
    if (!db.commit()) {
        fail(QStringLiteral("applyPendingActions"), db.lastError().text());
        db.rollback();
    }
    return result;
}

void Database::resetSyncState()
{
    exec(QStringLiteral("DELETE FROM sync_subscriptions"));
    exec(QStringLiteral("DELETE FROM sync_outbox"));
    exec(QStringLiteral("DELETE FROM sync_pending"));
    exec(QStringLiteral("DELETE FROM settings WHERE key IN"
                        " ('sync.subs_since', 'sync.actions_since', 'sync.last_sync')"));
}

SyncCounts Database::syncCounts() const
{
    SyncCounts c;
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT (SELECT COUNT(*) FROM sync_subscriptions),"
                              " (SELECT COUNT(*) FROM sync_outbox), (SELECT COUNT(*) FROM sync_pending)"))
            && q.next()) {
        c.outboxSubscriptions = q.value(0).toInt();
        c.outboxActions = q.value(1).toInt();
        c.pendingActions = q.value(2).toInt();
    }
    return c;
}

// --- Downloads and archive ---------------------------------------------------

bool Database::setArchived(qint64 podcastId, bool archived)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET archived = ? WHERE id = ?"));
    q.addBindValue(archived ? 1 : 0);
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("setArchived"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

int Database::prunePendingActions(int maxAgeDays)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM sync_pending WHERE received > 0 AND received < ?"));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch() / 1000 - qint64(maxAgeDays) * 24 * 3600);
    if (!q.exec()) {
        fail(QStringLiteral("prunePendingActions"), q.lastError().text());
        return 0;
    }
    return q.numRowsAffected();
}

// --- Bookmarks (47) -----------------------------------------------------------

static BookmarkRow bookmarkFromQuery(const QSqlQuery &q)
{
    BookmarkRow row;
    row.id = q.value(0).toLongLong();
    row.episodeId = q.value(1).toLongLong();
    row.position = q.value(2).toInt();
    row.note = q.value(3).toString();
    row.created = q.value(4).toLongLong();
    row.episodeTitle = q.value(5).toString();
    row.podcastTitle = q.value(6).toString();
    row.imageUrl = q.value(7).toString();
    row.title = q.value(8).toString();
    row.podcastId = q.value(9).toLongLong();
    return row;
}

// (412) The note as the lists need it: the first 300 characters (a note may
// be long - an own transcript, a pasted text); the whole one for editing,
// the archive, exports and the search
static QString bookmarkSelect(bool fullNotes)
{
    const QString note = fullNotes
            ? QStringLiteral("b.note")
            : QStringLiteral("CASE WHEN length(b.note) > 300 THEN substr(b.note, 1, 300) || '\u2026' ELSE b.note END");
    return QStringLiteral("SELECT b.id, b.episode_id, b.position, ") + note + QStringLiteral(", b.created, e.title,"
            " COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url),"
            " COALESCE(NULLIF(e.image_url, ''), p.cover_url), b.title, p.id"
            " FROM bookmarks b JOIN episodes e ON e.id = b.episode_id JOIN podcasts p ON p.id = e.podcast_id");
}

QString Database::bookmarkNote(qint64 bookmarkId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT note FROM bookmarks WHERE id = ?"));
    q.addBindValue(bookmarkId);
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return QString();
}

QList<BookmarkRow> Database::bookmarks(qint64 episodeId, bool fullNotes) const
{
    QList<BookmarkRow> result;
    QSqlQuery q(handle());
    if (episodeId > 0) {
        q.prepare(bookmarkSelect(fullNotes) + QStringLiteral(" WHERE b.episode_id = ? ORDER BY b.position, b.id"));
        q.addBindValue(episodeId);
    } else {
        q.prepare(bookmarkSelect(fullNotes) + QStringLiteral(" ORDER BY b.created DESC, b.id DESC"));
    }
    if (!q.exec()) {
        fail(QStringLiteral("bookmarks"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        result.append(bookmarkFromQuery(q));
    }
    return result;
}

int Database::bookmarkCount() const
{
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM bookmarks")) && q.next()) {
        return q.value(0).toInt();
    }
    return 0;
}

int Database::bookmarkCountOf(qint64 podcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM bookmarks b JOIN episodes e ON e.id = b.episode_id "
                             "WHERE e.podcast_id = ?"));
    q.addBindValue(podcastId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int Database::downloadedCount() const
{
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM episodes WHERE download_state = 2")) && q.next()) {
        return q.value(0).toInt();
    }
    return 0;
}

qint64 Database::addBookmark(qint64 episodeId, int position, qint64 created)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT INTO bookmarks (episode_id, position, created) VALUES (?, ?, ?)"));
    q.addBindValue(episodeId);
    q.addBindValue(qMax(0, position));
    q.addBindValue(created > 0 ? created : QDateTime::currentMSecsSinceEpoch() / 1000);
    if (!q.exec()) {
        fail(QStringLiteral("addBookmark"), q.lastError().text());
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool Database::setBookmarkNote(qint64 bookmarkId, const QString &note)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE bookmarks SET note = ? WHERE id = ?"));
    q.addBindValue(sqlText(note.trimmed()));
    q.addBindValue(bookmarkId);
    if (!q.exec()) {
        return fail(QStringLiteral("setBookmarkNote"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::setBookmarkTitle(qint64 bookmarkId, const QString &title)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE bookmarks SET title = ? WHERE id = ?"));
    q.addBindValue(sqlText(title.trimmed()));
    q.addBindValue(bookmarkId);
    if (!q.exec()) {
        return fail(QStringLiteral("setBookmarkTitle"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

static void pruneEpisodeFolder(QSqlDatabase db, qint64 episodeId);

qint64 Database::removeBookmark(qint64 bookmarkId)
{
    qint64 episodeId = 0;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT episode_id FROM bookmarks WHERE id = ?"));
    q.addBindValue(bookmarkId);
    if (q.exec() && q.next()) {
        episodeId = q.value(0).toLongLong();
    }
    q.prepare(QStringLiteral("DELETE FROM bookmarks WHERE id = ?"));
    q.addBindValue(bookmarkId);
    if (!q.exec()) {
        fail(QStringLiteral("removeBookmark"), q.lastError().text());
        return 0;
    }
    if (episodeId > 0) {
        pruneEpisodeFolder(handle(), episodeId);
    }
    return episodeId;
}

// --- Favorites (445) ----------------------------------------------------------

bool Database::isFavorite(qint64 episodeId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT 1 FROM favorites WHERE episode_id = ?"));
    q.addBindValue(episodeId);
    return q.exec() && q.next();
}

bool Database::beginBatch()
{
    m_lastError.clear();        // an error shown afterwards is one of this batch
    return handle().transaction();
}

bool Database::commitBatch()
{
    if (!handle().commit()) {
        return fail(QStringLiteral("commitBatch"), handle().lastError().text());
    }
    return true;
}

void Database::rollbackBatch()
{
    handle().rollback();
}

bool Database::setFavorite(qint64 episodeId, bool on, qint64 added)
{
    QSqlQuery q(handle());
    if (on) {
        // INSERT OR IGNORE: an episode already marked keeps its time; a foreign key
        // error (no such episode) is a failure, not a mark
        q.prepare(QStringLiteral("INSERT OR IGNORE INTO favorites (episode_id, added)"
                                 " SELECT id, ? FROM episodes WHERE id = ?"));
        q.addBindValue(added > 0 ? added : now());
        q.addBindValue(episodeId);
    } else {
        q.prepare(QStringLiteral("DELETE FROM favorites WHERE episode_id = ?"));
        q.addBindValue(episodeId);
    }
    if (!q.exec()) {
        fail(QStringLiteral("setFavorite"), q.lastError().text());
        return false;
    }
    const bool changed = q.numRowsAffected() > 0;
    if (!on && changed) {
        pruneEpisodeFolder(handle(), episodeId);
    }
    return changed;
}

int Database::favoriteCount() const
{
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM favorites")) && q.next()) {
        return q.value(0).toInt();
    }
    return 0;
}

QList<qint64> Database::favoriteIds() const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT episode_id FROM favorites ORDER BY added DESC, episode_id DESC"))) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

QHash<qint64, qint64> Database::favoriteTimes() const
{
    QHash<qint64, qint64> times;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT episode_id, added FROM favorites"))) {
        while (q.next()) {
            times.insert(q.value(0).toLongLong(), q.value(1).toLongLong());
        }
    }
    return times;
}

// --- Folders of the saved episodes (457, 458) ---------------------------------

namespace {
// The folder an episode is shown in on the Saved page, as a key (see Database::SavedFolder);
// needs "episodes e", "podcasts p" and "LEFT JOIN episode_folders ef ON ef.episode_id = e.id"
const char *const SavedKeySql =
        "CASE WHEN ef.fav_folder_id IS NOT NULL THEN 'f:' || ef.fav_folder_id"
        " WHEN ef.pod_folder_id IS NOT NULL THEN 'p:' || ef.pod_folder_id"
        " WHEN p.folder_id IS NOT NULL THEN 'p:' || p.folder_id ELSE '' END";

// The episodes of a scope: 0 favorites, 1 with bookmarks, 2 both (a UNION counts them once)
QString savedEpisodesSql(int scope)
{
    switch (scope) {
    case 1: return QStringLiteral("SELECT DISTINCT episode_id FROM bookmarks");
    case 2: return QStringLiteral("SELECT episode_id FROM favorites UNION SELECT episode_id FROM bookmarks");
    default: return QStringLiteral("SELECT episode_id FROM favorites");
    }
}
}

QList<Database::SavedFolder> Database::savedFolders(bool all, int scope) const
{
    QHash<QString, int> counts;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT ") + QString::fromLatin1(SavedKeySql) + QStringLiteral(", COUNT(*)"
               " FROM (") + savedEpisodesSql(scope) + QStringLiteral(") s JOIN episodes e ON e.id = s.episode_id"
               " JOIN podcasts p ON p.id = e.podcast_id"
               " LEFT JOIN episode_folders ef ON ef.episode_id = e.id GROUP BY 1"))) {
        while (q.next()) {
            counts.insert(q.value(0).toString(), q.value(1).toInt());
        }
    }
    QList<SavedFolder> result;
    const QList<FolderRow> podcastFolders = folders();
    for (const FolderRow &f : podcastFolders) {
        SavedFolder row;
        row.key = QStringLiteral("p:") + QString::number(f.id);
        row.name = f.name;
        row.count = counts.value(row.key);
        if (all || row.count > 0) {
            result.append(row);
        }
    }
    QSqlQuery o(handle());
    o.setForwardOnly(true);
    if (o.exec(QStringLiteral("SELECT id, name FROM favorite_folders ORDER BY sort_order, id"))) {
        while (o.next()) {
            SavedFolder row;
            row.key = QStringLiteral("f:") + o.value(0).toString();
            row.name = o.value(1).toString();
            row.own = true;
            row.count = counts.value(row.key);
            result.append(row);
        }
    }
    if (!all && counts.value(QString()) > 0) {
        SavedFolder none;
        none.count = counts.value(QString());
        result.append(none);
    }
    return result;
}

QHash<qint64, QString> Database::savedFolderKeys() const
{
    QHash<qint64, QString> keys;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT e.id, ") + QString::fromLatin1(SavedKeySql)
               + QStringLiteral(" FROM (") + savedEpisodesSql(2) + QStringLiteral(") s JOIN episodes e ON e.id = s.episode_id"
                                " JOIN podcasts p ON p.id = e.podcast_id"
                                " LEFT JOIN episode_folders ef ON ef.episode_id = e.id"))) {
        while (q.next()) {
            keys.insert(q.value(0).toLongLong(), q.value(1).toString());
        }
    }
    return keys;
}

QString Database::savedFolderKey(qint64 episodeId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT ") + QString::fromLatin1(SavedKeySql)
              + QStringLiteral(" FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                               " LEFT JOIN episode_folders ef ON ef.episode_id = e.id WHERE e.id = ?"));
    q.addBindValue(episodeId);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

bool Database::savedFolderOverridden(qint64 episodeId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT 1 FROM episode_folders WHERE episode_id = ?"
                             " AND (fav_folder_id IS NOT NULL OR pod_folder_id IS NOT NULL)"));
    q.addBindValue(episodeId);
    return q.exec() && q.next();
}

QSet<qint64> Database::savedFolderOverriddenIds() const
{
    QSet<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT episode_id FROM episode_folders"
                              " WHERE fav_folder_id IS NOT NULL OR pod_folder_id IS NOT NULL"))) {
        while (q.next()) {
            ids.insert(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::moveSaved(qint64 episodeId, const QString &key)
{
    // Only what is on the Saved page (no stray rows for episodes that are neither)
    QSqlQuery s(handle());
    s.prepare(QStringLiteral("SELECT 1 FROM favorites WHERE episode_id = ?"
                             " UNION SELECT 1 FROM bookmarks WHERE episode_id = ?"));
    s.addBindValue(episodeId);
    s.addBindValue(episodeId);
    if (!(s.exec() && s.next())) {
        return false;
    }
    QVariant own = QVariant(QVariant::LongLong);
    QVariant pod = QVariant(QVariant::LongLong);
    bool ok = false;
    if (key == QLatin1String("default")) {
        ok = true;
    } else if (key.startsWith(QLatin1String("f:")) || key.startsWith(QLatin1String("p:"))) {
        const qint64 id = key.mid(2).toLongLong(&ok);
        ok = ok && id > 0;
        if (ok) {
            // The folder must exist (the foreign key would refuse it as well)
            QSqlQuery c(handle());
            c.prepare(key.startsWith(QLatin1String("f:"))
                      ? QStringLiteral("SELECT 1 FROM favorite_folders WHERE id = ?")
                      : QStringLiteral("SELECT 1 FROM folders WHERE id = ?"));
            c.addBindValue(id);
            ok = c.exec() && c.next();
        }
        if (ok) {
            if (key.startsWith(QLatin1String("f:"))) {
                own = id;
            } else {
                // The folder of its own podcast is the default: no mark by hand
                QSqlQuery d(handle());
                d.prepare(QStringLiteral("SELECT p.folder_id FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                                         " WHERE e.id = ?"));
                d.addBindValue(episodeId);
                if (!(d.exec() && d.next() && d.value(0).toLongLong() == id)) {
                    pod = id;
                }
            }
        }
    }
    if (!ok) {
        return false;
    }
    QSqlQuery q(handle());
    if (own.isNull() && pod.isNull()) {
        q.prepare(QStringLiteral("DELETE FROM episode_folders WHERE episode_id = ?"));
        q.addBindValue(episodeId);
    } else {
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO episode_folders (episode_id, fav_folder_id, pod_folder_id)"
                                 " VALUES (?, ?, ?)"));
        q.addBindValue(episodeId);
        q.addBindValue(own);
        q.addBindValue(pod);
    }
    if (!q.exec()) {
        return fail(QStringLiteral("moveSaved"), q.lastError().text());
    }
    return true;
}

// The mark by hand goes with the last of the favorite and the bookmarks (a new mark starts at
// the folder of the podcast again)
static void pruneEpisodeFolder(QSqlDatabase db, qint64 episodeId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM episode_folders WHERE episode_id = ?"
                             " AND NOT EXISTS (SELECT 1 FROM favorites WHERE episode_id = ?)"
                             " AND NOT EXISTS (SELECT 1 FROM bookmarks WHERE episode_id = ?)"));
    q.addBindValue(episodeId);
    q.addBindValue(episodeId);
    q.addBindValue(episodeId);
    q.exec();
}

int Database::favoriteFolderNameProblem(const QString &name, qint64 exceptOwnId) const
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return 1;
    }
    if (folderByName(trimmed) > 0) {
        return 2;
    }
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT id, name FROM favorite_folders"))) {
        while (q.next()) {
            // Case-insensitive like the folders of the Podcasts page
            if (q.value(0).toLongLong() != exceptOwnId
                    && q.value(1).toString().compare(trimmed, Qt::CaseInsensitive) == 0) {
                return 2;
            }
        }
    }
    return 0;
}

qint64 Database::createFavoriteFolder(const QString &name)
{
    if (favoriteFolderNameProblem(name) != 0) {
        return 0;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT INTO favorite_folders (name, sort_order)"
                             " VALUES (?, (SELECT COALESCE(MAX(sort_order), 0) + 1 FROM favorite_folders))"));
    q.addBindValue(sqlText(name.trimmed()));
    if (!q.exec()) {
        fail(QStringLiteral("createFavoriteFolder"), q.lastError().text());
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool Database::renameFavoriteFolder(qint64 id, const QString &name)
{
    if (favoriteFolderNameProblem(name, id) != 0) {
        return false;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE favorite_folders SET name = ? WHERE id = ?"));
    q.addBindValue(sqlText(name.trimmed()));
    q.addBindValue(id);
    if (!q.exec()) {
        return fail(QStringLiteral("renameFavoriteFolder"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::moveFavoriteFolder(qint64 id, int step)
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT id FROM favorite_folders ORDER BY sort_order, id"))) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    const int index = ids.indexOf(id);
    const int target = index + (step < 0 ? -1 : 1);
    if (index < 0 || target < 0 || target >= ids.size()) {
        return false;
    }
    ids.swap(index, target);
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery u(db);
    u.prepare(QStringLiteral("UPDATE favorite_folders SET sort_order = ? WHERE id = ?"));
    for (int i = 0; i < ids.size(); ++i) {
        u.addBindValue(i + 1);
        u.addBindValue(ids.at(i));
        if (!u.exec()) {
            db.rollback();
            return fail(QStringLiteral("moveFavoriteFolder"), u.lastError().text());
        }
    }
    return db.commit();
}

bool Database::deleteFavoriteFolder(qint64 id)
{
    QSqlQuery q(handle());
    // Explicitly, in case foreign keys are off for this connection: the favorites fall
    // back to the folder of their podcast
    q.prepare(QStringLiteral("UPDATE episode_folders SET fav_folder_id = NULL WHERE fav_folder_id = ?"));
    q.addBindValue(id);
    q.exec();
    q.prepare(QStringLiteral("DELETE FROM favorite_folders WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        return fail(QStringLiteral("deleteFavoriteFolder"), q.lastError().text());
    }
    return true;
}

// --- Folders (45) -----------------------------------------------------------

QList<FolderRow> Database::folders() const
{
    QList<FolderRow> result;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral(
            "SELECT f.id, f.name, f.sort_order, f.manual_update,"
            " (SELECT COUNT(*) FROM podcasts p WHERE p.folder_id = f.id),"
            " (SELECT COUNT(*) FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
            "  WHERE p.folder_id = f.id AND e.played = 0 AND NOT ") + isBookSql(QStringLiteral("p")) + QStringLiteral(")"     // (478) books have no number
            " FROM folders f ORDER BY f.sort_order, f.id"))) {
        fail(QStringLiteral("folders"), q.lastError().text());
        return result;
    }
    while (q.next()) {
        FolderRow row;
        row.id = q.value(0).toLongLong();
        row.name = q.value(1).toString();
        row.sortOrder = q.value(2).toInt();
        row.manualUpdate = q.value(3).toInt() != 0;
        row.podcastCount = q.value(4).toInt();
        row.unplayedCount = q.value(5).toInt();
        result.append(row);
    }
    return result;
}

FolderRow Database::unfiledFolder() const
{
    FolderRow row;
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral(
            "SELECT (SELECT COUNT(*) FROM podcasts WHERE folder_id IS NULL AND provisional = 0),"
            " (SELECT COUNT(*) FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
            "  WHERE p.folder_id IS NULL AND p.provisional = 0 AND e.played = 0 AND NOT ") + isBookSql(QStringLiteral("p")) + QLatin1Char(')')) && q.next()) {
        row.podcastCount = q.value(0).toInt();
        row.unplayedCount = q.value(1).toInt();
    }
    return row;
}

qint64 Database::folderByName(const QString &name) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT id FROM folders WHERE lower(name) = lower(?)"));
    q.addBindValue(sqlText(name.trimmed()));
    if (q.exec() && q.next()) {
        return q.value(0).toLongLong();
    }
    return 0;
}

qint64 Database::createFolder(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return 0;
    }
    const qint64 existing = folderByName(trimmed);
    if (existing > 0) {
        return existing;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT INTO folders (name, sort_order)"
                             " VALUES (?, (SELECT COALESCE(MAX(sort_order), 0) + 1 FROM folders))"));
    q.addBindValue(sqlText(trimmed));
    if (!q.exec()) {
        fail(QStringLiteral("createFolder"), q.lastError().text());
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool Database::renameFolder(qint64 folderId, const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE folders SET name = ? WHERE id = ?"));
    q.addBindValue(sqlText(trimmed));
    q.addBindValue(folderId);
    if (!q.exec()) {
        return fail(QStringLiteral("renameFolder"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::moveFolder(qint64 folderId, int step)
{
    QList<FolderRow> list = folders();
    int index = -1;
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).id == folderId) {
            index = i;
        }
    }
    const int target = index + (step < 0 ? -1 : 1);
    if (index < 0 || target < 0 || target >= list.size()) {
        return false;
    }
#if QT_VERSION < QT_VERSION_CHECK(5, 13, 0)
    list.swap(index, target);
#else
    list.swapItemsAt(index, target);
#endif
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE folders SET sort_order = ? WHERE id = ?"));
    for (int i = 0; i < list.size(); ++i) {
        q.addBindValue(i + 1);
        q.addBindValue(list.at(i).id);
        if (!q.exec()) {
            db.rollback();
            return fail(QStringLiteral("moveFolder"), q.lastError().text());
        }
    }
    return db.commit();
}

bool Database::setFolderManualUpdate(qint64 folderId, bool manual)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE folders SET manual_update = ? WHERE id = ?"));
    q.addBindValue(manual ? 1 : 0);
    q.addBindValue(folderId);
    if (!q.exec()) {
        return fail(QStringLiteral("setFolderManualUpdate"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::deleteFolder(qint64 folderId)
{
    QSqlQuery q(handle());
    // Explicitly, in case foreign keys are off for this connection
    q.prepare(QStringLiteral("UPDATE podcasts SET folder_id = NULL WHERE folder_id = ?"));
    q.addBindValue(folderId);
    q.exec();
    // (457, 458) An episode moved by hand into this folder goes back to its podcast's folder
    q.prepare(QStringLiteral("UPDATE episode_folders SET pod_folder_id = NULL WHERE pod_folder_id = ?"));
    q.addBindValue(folderId);
    q.exec();
    q.prepare(QStringLiteral("DELETE FROM folders WHERE id = ?"));
    q.addBindValue(folderId);
    if (!q.exec()) {
        return fail(QStringLiteral("deleteFolder"), q.lastError().text());
    }
    // (476) Its id can be given again
    changeListRules([folderId](ListRules *rules) { return rules->removeFolder(folderId); });
    return true;
}

bool Database::setPodcastFolder(qint64 podcastId, qint64 folderId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET folder_id = ? WHERE id = ?"));
    q.addBindValue(folderId > 0 ? QVariant(folderId) : QVariant(QVariant::LongLong));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("setPodcastFolder"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

QList<qint64> Database::podcastIdsInFolder(qint64 folderId) const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT id FROM podcasts WHERE folder_id = ?"));
    q.addBindValue(folderId);
    if (q.exec()) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::setManualUpdate(qint64 podcastId, bool manual)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET paused = ? WHERE id = ?"));
    q.addBindValue(manual ? 1 : 0);
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("setManualUpdate"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::setCustomTitle(qint64 podcastId, const QString &title)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET custom_title = ? WHERE id = ?"));
    q.addBindValue(sqlText(title.simplified()));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("setCustomTitle"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::setArchiveFolder(qint64 podcastId, const QString &folder)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET archive_folder = ? WHERE id = ?"));
    q.addBindValue(sqlText(folder));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("setArchiveFolder"), q.lastError().text());
    }
    return true;
}

bool Database::isArchiveFolderUsed(const QString &folder, qint64 exceptPodcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM podcasts WHERE archive_folder = ? COLLATE NOCASE AND id <> ?"));
    q.addBindValue(sqlText(folder));
    q.addBindValue(exceptPodcastId);
    return q.exec() && q.next() && q.value(0).toInt() > 0;
}

bool Database::setDownloaded(qint64 episodeId, const QString &path)
{
    // (478) Never a file of a folder of the user: "downloaded" files may be moved and deleted
    QSqlQuery local(handle());
    local.prepare(QStringLiteral("SELECT url FROM episodes WHERE id = ?"));
    local.addBindValue(episodeId);
    if ((local.exec() && local.next() && LocalFolders::isLocalUrl(local.value(0).toString()))
            || LocalFolders::isProtected(path)) {
        return fail(QStringLiteral("setDownloaded"), QStringLiteral("a file of a local folder"));
    }
    local.finish();
    QSqlQuery q(handle());
    // (274) The time stays when a finished download is only moved (Music,
    // archive); a new download gets the time now
    q.prepare(QStringLiteral("UPDATE episodes SET downloaded_at = CASE WHEN download_state = 2 AND downloaded_at > 0"
                             " THEN downloaded_at ELSE ? END, download_state = 2, download_path = ? WHERE id = ?"));
    q.addBindValue(now());
    q.addBindValue(sqlText(path));
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("setDownloaded"), q.lastError().text());
    }
    return true;
}

bool Database::setDownloadedAt(qint64 episodeId, qint64 when)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET downloaded_at = ? WHERE id = ? AND download_state = 2"));
    q.addBindValue(when);
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("setDownloadedAt"), q.lastError().text());
    }
    return true;
}

// --- (478) Folders of the user as podcasts ------------------------------------

QString Database::isBookSql(const QString &alias)
{
    return QStringLiteral("(%1.url LIKE 'file:%' AND NOT EXISTS (SELECT 1 FROM settings ls"
                          " WHERE ls.key = 'podcast.' || %1.id || '.localKind' AND ls.value = 'podcast'))").replace(QLatin1String("%1"), alias);
}

bool Database::isLocalShow(qint64 podcastId) const
{
    return setting(QStringLiteral("podcast.%1.localKind").arg(podcastId)) == QLatin1String("podcast");
}

QSet<qint64> Database::localShows() const
{
    QSet<qint64> ids;
    const QHash<qint64, QString> kinds = podcastSettings(QStringLiteral("localKind"));
    for (QHash<qint64, QString>::const_iterator it = kinds.constBegin(); it != kinds.constEnd(); ++it) {
        if (it.value() == QLatin1String("podcast")) {
            ids.insert(it.key());
        }
    }
    return ids;
}

// The dates at once, from what is known of the files. The order of a book comes with the next look
// into the folder
bool Database::setLocalShow(qint64 podcastId, bool show)
{
    setSetting(QStringLiteral("podcast.%1.localKind").arg(podcastId), show ? QStringLiteral("podcast") : QString());
    setSetting(QStringLiteral("podcast.%1.oldestFirst").arg(podcastId), show ? QStringLiteral("0") : QStringLiteral("1"));
    if (!show) {
        return clearNewOfPodcast(podcastId);
    }
    QList<QPair<qint64, qint64> > dates;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT id, meta_hash FROM episodes WHERE podcast_id = ? AND url LIKE 'file:%'"));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("setLocalShow"), q.lastError().text());
    }
    while (q.next()) {
        const QStringList meta = q.value(1).toString().split(QLatin1Char(':'));
        const qint64 date = meta.value(3).toLongLong() > 0 ? meta.value(3).toLongLong() : meta.value(0).toLongLong();
        if (date > 0) {
            dates.append(qMakePair(q.value(0).toLongLong(), date));
        }
    }
    q.finish();
    for (const QPair<qint64, qint64> &entry : dates) {
        QSqlQuery update(handle());
        update.prepare(QStringLiteral("UPDATE episodes SET published = ? WHERE id = ?"));
        update.addBindValue(entry.second);
        update.addBindValue(entry.first);
        if (!update.exec()) {
            return fail(QStringLiteral("setLocalShow"), update.lastError().text());
        }
    }
    return true;
}

qint64 Database::addLocalBook(const QString &path, const QString &title, qint64 folderId, bool asShow)
{
    const QString url = LocalFolders::toUrl(path);
    QSqlQuery find(handle());
    find.prepare(QStringLiteral("SELECT id FROM podcasts WHERE url = ?"));
    find.addBindValue(sqlText(url));
    if (find.exec() && find.next()) {
        return find.value(0).toLongLong();
    }
    find.finish();
    qint64 highest = setting(QStringLiteral("ids.podcastMax")).toLongLong();    // (320) as addPodcast
    QSqlQuery m(handle());
    if (m.exec(QStringLiteral("SELECT MAX(id) FROM podcasts")) && m.next()) {
        highest = qMax(highest, m.value(0).toLongLong());
    }
    m.finish();
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT INTO podcasts (id, url, title, added, folder_id) VALUES (?, ?, ?, ?, ?)"));
    q.addBindValue(highest + 1);
    q.addBindValue(sqlText(url));
    q.addBindValue(sqlText(title));
    q.addBindValue(now());
    q.addBindValue(folderId > 0 ? QVariant(folderId) : QVariant(QVariant::LongLong));
    if (!q.exec()) {
        fail(QStringLiteral("addLocalBook"), q.lastError().text());
        return -1;
    }
    setSetting(QStringLiteral("ids.podcastMax"), QString::number(highest + 1));
    // Files of a book are heard in their order, the first one first
    setLocalShow(highest + 1, asShow);
    return highest + 1;
}

QList<Database::LocalPodcast> Database::localBooks(bool *ok) const
{
    QList<LocalPodcast> list;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    const bool read = q.exec(QStringLiteral("SELECT id, url, COALESCE(folder_id, 0) FROM podcasts WHERE url LIKE 'file:%' ORDER BY id"));
    if (ok) {
        *ok = read;
    }
    if (read) {
        while (q.next()) {
            list.append(LocalPodcast { q.value(0).toLongLong(), LocalFolders::toPath(q.value(1).toString()),
                                       q.value(2).toLongLong() });
        }
    }
    return list;
}

bool Database::replaceLocalFolder(const QString &oldFolder, const QString &newFolder)
{
    const char *const tables[] = { "podcasts", "episodes" };
    for (const char *table : tables) {
        QList<QPair<qint64, QString> > changed;
        QSqlQuery q(handle());
        q.setForwardOnly(true);
        if (!q.exec(QStringLiteral("SELECT id, url FROM %1 WHERE url LIKE 'file:%'").arg(QLatin1String(table)))) {
            return fail(QStringLiteral("replaceLocalFolder"), q.lastError().text());
        }
        while (q.next()) {
            const QString path = LocalFolders::toPath(q.value(1).toString());
            if (path.startsWith(oldFolder + QLatin1Char('/'))) {
                changed.append(qMakePair(q.value(0).toLongLong(), LocalFolders::toUrl(newFolder + path.mid(oldFolder.size()))));
            }
        }
        q.finish();
        for (const QPair<qint64, QString> &row : changed) {
            QSqlQuery update(handle());
            update.prepare(QStringLiteral("UPDATE %1 SET url = ? WHERE id = ?").arg(QLatin1String(table)));
            update.addBindValue(row.second);
            update.addBindValue(row.first);
            if (!update.exec()) {
                return fail(QStringLiteral("replaceLocalFolder"), update.lastError().text());
            }
        }
    }
    return true;
}

QHash<QString, LocalKnown> Database::knownFiles(qint64 podcastId) const
{
    QHash<QString, LocalKnown> known;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT guid, file_size, meta_hash, duration, title FROM episodes WHERE podcast_id = ?"));
    q.addBindValue(podcastId);
    if (q.exec()) {
        while (q.next()) {
            const QStringList meta = q.value(2).toString().split(QLatin1Char(':'));
            if (meta.size() < 3) {
                continue;       // gone meanwhile: read again when it is back
            }
            LocalKnown file;
            file.size = q.value(1).toLongLong();
            file.mtime = meta.at(0).toLongLong();
            file.disc = meta.at(1).toInt();
            file.track = meta.at(2).toInt();
            file.date = meta.value(3).toLongLong();
            file.durationMs = q.value(3).toLongLong() * 1000;
            file.title = q.value(4).toString();
            known.insert(q.value(0).toString(), file);
        }
    }
    return known;
}

Database::LocalSync Database::syncLocalBook(qint64 podcastId, const LocalBook &book, const QString &coverUrl)
{
    LocalSync result;
    QSqlDatabase db = handle();
    struct Row { qint64 id; QString guid; qint64 size; int duration; bool used; QString title; QString meta; qint64 published; QString url; bool isNew; };
    QList<Row> rows;
    QString coverBefore;
    bool hadError = false;
    const bool show = isLocalShow(podcastId);
    qint64 base = 0;
    {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("SELECT added, cover_url, last_error FROM podcasts WHERE id = ? AND url LIKE 'file:%'"));
        q.addBindValue(podcastId);
        if (!q.exec() || !q.next() || book.files.isEmpty()) {
            return result;
        }
        base = q.value(0).toLongLong();
        coverBefore = q.value(1).toString();
        hadError = !q.value(2).toString().isEmpty();
        q.prepare(QStringLiteral("SELECT id, guid, file_size, duration, title, meta_hash, published, url, is_new FROM episodes WHERE podcast_id = ?"));
        q.addBindValue(podcastId);
        if (!q.exec()) {
            fail(QStringLiteral("syncLocalBook"), q.lastError().text());
            return result;
        }
        while (q.next()) {
            rows.append(Row { q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toLongLong(),
                              q.value(3).toInt(), false, q.value(4).toString(), q.value(5).toString(),
                              q.value(6).toLongLong(), q.value(7).toString(), q.value(8).toBool() });
        }
    }
    QHash<QString, int> byGuid;
    for (int i = 0; i < rows.size(); ++i) {
        byGuid.insert(rows.at(i).guid, i);
    }
    QVector<int> match(book.files.size(), -1);
    for (int i = 0; i < book.files.size(); ++i) {
        const int at = byGuid.value(book.files.at(i).rel, -1);
        if (at >= 0) {
            match[i] = at;
            rows[at].used = true;
        }
    }
    // Renamed: the same size and length, and only one of that kind
    for (int i = 0; i < book.files.size(); ++i) {
        if (match.at(i) >= 0) {
            continue;
        }
        const LocalFile &file = book.files.at(i);
        int found = -1;
        int candidates = 0;
        for (int r = 0; r < rows.size(); ++r) {
            if (!rows.at(r).used && rows.at(r).size == file.size
                    && qAbs(rows.at(r).duration - int(file.durationMs / 1000)) <= 1) {
                found = r;
                ++candidates;
            }
        }
        if (candidates == 1) {
            match[i] = found;
            rows[found].used = true;
            ++result.renamed;
        }
    }
    if (!db.transaction()) {
        fail(QStringLiteral("syncLocalBook"), db.lastError().text());
        return result;
    }
    const auto giveUp = [&](const QString &error) {
        db.rollback();
        fail(QStringLiteral("syncLocalBook"), error);
        return LocalSync();
    };
    bool dirty = false;
    // Gone files first: their names may be taken by others now
    for (int r = 0; r < rows.size(); ++r) {
        if (rows.at(r).used) {
            continue;
        }
        dirty = true;
        QSqlQuery q(db);
        q.prepare(QStringLiteral("DELETE FROM episodes WHERE id = ? AND position = 0 AND played = 0"
                                 " AND id NOT IN (SELECT episode_id FROM bookmarks)"
                                 " AND id NOT IN (SELECT episode_id FROM favorites)"
                                 " AND id NOT IN (SELECT episode_id FROM queue)"));
        q.addBindValue(rows.at(r).id);
        if (!q.exec()) {
            return giveUp(q.lastError().text());
        }
        if (q.numRowsAffected() > 0) {
            ++result.removed;
        } else if (rows.at(r).meta != QLatin1String("gone")) {
            QSqlQuery mark(db);
            mark.prepare(QStringLiteral("UPDATE episodes SET meta_hash = 'gone' WHERE id = ?"));
            mark.addBindValue(rows.at(r).id);
            if (!mark.exec()) {
                return giveUp(mark.lastError().text());
            }
            ++result.missing;
        }
    }
    // Two steps: names that change places would collide
    for (int i = 0; i < book.files.size(); ++i) {
        if (match.at(i) < 0 || rows.at(match.at(i)).guid == book.files.at(i).rel) {
            continue;
        }
        QSqlQuery q(db);
        q.prepare(QStringLiteral("UPDATE episodes SET guid = ? WHERE id = ?"));
        q.addBindValue(QStringLiteral("moving:%1").arg(rows.at(match.at(i)).id));
        q.addBindValue(rows.at(match.at(i)).id);
        if (!q.exec()) {
            return giveUp(q.lastError().text());
        }
    }
    QList<QPair<qint64, int> > withChapters;       // episode, file
    for (int i = 0; i < book.files.size(); ++i) {
        const LocalFile &file = book.files.at(i);
        const QString url = LocalFolders::toUrl(book.folder + QLatin1Char('/') + file.rel);
        const QString meta = QStringLiteral("%1:%2:%3:%4").arg(file.mtime).arg(file.disc).arg(file.track).arg(file.date);
        // A book: its place in the order. A podcast: the date of the episode
        const qint64 published = !show ? base + i : file.date > 0 ? file.date : file.mtime;
        const int duration = int(file.durationMs / 1000);
        if (match.at(i) >= 0) {
            if (file.fresh) {
                withChapters.append(qMakePair(rows.at(match.at(i)).id, i));
            }
            // Mostly nothing changed since the last look: nothing is written then
            const Row &row = rows.at(match.at(i));
            if (row.guid == file.rel && row.url == url && row.title == file.title && row.size == file.size
                    && (duration <= 0 || row.duration == duration) && row.meta == meta
                    && row.published == published && (show || !row.isNew)) {
                continue;
            }
        }
        dirty = true;
        QSqlQuery q(db);
        if (match.at(i) >= 0) {
            q.prepare(QStringLiteral("UPDATE episodes SET guid = ?, url = ?, title = ?, mime_type = ?, file_size = ?,"
                                     " duration = CASE WHEN ? > 0 THEN ? ELSE duration END, published = ?,"
                                     " meta_hash = ?, is_new = CASE WHEN ? THEN is_new ELSE 0 END WHERE id = ?"));
        } else {
            q.prepare(QStringLiteral("INSERT INTO episodes (guid, url, title, mime_type, file_size, duration, published,"
                                     " meta_hash, podcast_id, added, is_new) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
            ++result.added;
        }
        q.addBindValue(sqlText(file.rel));
        q.addBindValue(sqlText(url));
        q.addBindValue(sqlText(file.title));
        q.addBindValue(sqlText(file.mimeType));
        q.addBindValue(file.size);
        q.addBindValue(duration);
        if (match.at(i) >= 0) {
            q.addBindValue(duration);
        }
        q.addBindValue(published);
        q.addBindValue(meta);
        if (match.at(i) >= 0) {
            q.addBindValue(show ? 1 : 0);
            q.addBindValue(rows.at(match.at(i)).id);
        } else {
            q.addBindValue(podcastId);
            q.addBindValue(now());
            q.addBindValue(show && !rows.isEmpty() ? 1 : 0);        // found later, not when it was added
        }
        if (!q.exec()) {
            return giveUp(q.lastError().text());
        }
        if (match.at(i) < 0 && !file.chapters.isEmpty()) {
            withChapters.append(qMakePair(q.lastInsertId().toLongLong(), i));
        }
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE podcasts SET cover_url = ?, last_update = ?, last_error = NULL WHERE id = ?"));
    q.addBindValue(sqlText(coverUrl));
    q.addBindValue(now());
    q.addBindValue(podcastId);
    if (((dirty || coverBefore != coverUrl || hadError) && !q.exec()) || !db.commit()) {
        return giveUp(q.lastError().text());
    }
    for (const QPair<qint64, int> &entry : withChapters) {
        setChapters(entry.first, book.files.at(entry.second).chapters);
    }
    result.ok = true;
    return result;
}

QSet<qint64> Database::goneFiles(qint64 podcastId) const
{
    QSet<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND meta_hash = 'gone'"));
    q.addBindValue(podcastId);
    if (q.exec()) {
        while (q.next()) {
            ids.insert(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::changeLocalBookFolder(qint64 podcastId, const QString &path, const QString &title)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET url = ?, title = ? WHERE id = ? AND url LIKE 'file:%'"));
    q.addBindValue(sqlText(LocalFolders::toUrl(path)));
    q.addBindValue(sqlText(title));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("changeLocalBookFolder"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

int Database::subscribedPodcastCount() const
{
    QSqlQuery q(handle());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM podcasts WHERE provisional = 0")) && q.next()) {
        return q.value(0).toInt();
    }
    return 0;
}

QHash<QString, qint64> Database::downloadPathOwners() const
{
    QHash<QString, qint64> owners;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT id, download_path FROM episodes WHERE download_state = 2"))) {
        qWarning("Database: downloadPathOwners failed: %s", qPrintable(q.lastError().text()));
        return owners;
    }
    while (q.next()) {
        owners.insert(q.value(1).toString(), q.value(0).toLongLong());
    }
    return owners;
}

bool Database::replaceDownloadFolder(const QString &oldFolder, const QString &newFolder)
{
    const QString before = oldFolder + QLatin1Char('/');
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET download_path = ? || substr(download_path, length(?) + 1)"
                             " WHERE substr(download_path, 1, length(?)) = ?"));
    q.addBindValue(sqlText(newFolder + QLatin1Char('/')));
    q.addBindValue(sqlText(before));
    q.addBindValue(sqlText(before));
    q.addBindValue(sqlText(before));
    if (!q.exec()) {
        return fail(QStringLiteral("replaceDownloadFolder"), q.lastError().text());
    }
    return true;
}

bool Database::clearDownload(qint64 episodeId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET download_state = 0, download_path = '' WHERE id = ?"));
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("clearDownload"), q.lastError().text());
    }
    return true;
}

bool Database::setArchiveFile(qint64 episodeId, const QString &fileName)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE episodes SET archive_file = ? WHERE id = ?"));
    q.addBindValue(sqlText(fileName));
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("setArchiveFile"), q.lastError().text());
    }
    return true;
}

QString Database::episodeDescription(qint64 episodeId, bool html) const
{
    QSqlQuery q(handle());
    q.prepare(html ? QStringLiteral("SELECT description_html FROM episodes WHERE id = ?")
                   : QStringLiteral("SELECT description FROM episodes WHERE id = ?"));
    q.addBindValue(episodeId);
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return QString();
}

QString Database::podcastCoverUrl(qint64 podcastId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT cover_url FROM podcasts WHERE id = ?"));
    q.addBindValue(podcastId);
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return QString();
}

bool Database::setChapters(qint64 episodeId, const QList<ParsedChapter> &chapters)
{
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery remove(db);
    remove.prepare(QStringLiteral("DELETE FROM chapters WHERE episode_id = ?"));
    remove.addBindValue(episodeId);
    remove.exec();
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
            "INSERT INTO chapters (episode_id, start_ms, title, href, image) VALUES (?, ?, ?, ?, ?)"));
    for (int i = 0; i < chapters.size(); ++i) {
        insert.addBindValue(episodeId);
        insert.addBindValue(chapters.at(i).startMs);
        insert.addBindValue(sqlText(chapters.at(i).title));
        insert.addBindValue(sqlText(chapters.at(i).href));
        insert.addBindValue(sqlText(chapters.at(i).image));
        insert.exec();
    }
    QSqlQuery count(db);
    // (1.7) chapters set here come from the feed side (podcast:chapters)
    count.prepare(QStringLiteral("UPDATE episodes SET chapter_count = ?, chapters_source = 0 WHERE id = ?"));
    count.addBindValue(chapters.size());
    count.addBindValue(episodeId);
    count.exec();
    if (!db.commit()) {
        db.rollback();
        return fail(QStringLiteral("setChapters"), db.lastError().text());
    }
    return true;
}

QString Database::episodeHash(const ParsedEpisode &e)
{
    return metaHash(e);
}

QHash<QString, QString> Database::episodeHashes(qint64 podcastId) const
{
    QHash<QString, QString> hashes;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT guid, meta_hash FROM episodes WHERE podcast_id = ?"));
    q.addBindValue(podcastId);
    if (q.exec()) {
        while (q.next()) {
            hashes.insert(q.value(0).toString(), q.value(1).toString());
        }
    }
    return hashes;
}

QList<Database::NotesScanRow> Database::episodesForNotesScan(qint64 afterId, int limit, bool *ok) const
{
    if (ok) {
        *ok = false;
    }
    QList<NotesScanRow> rows;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral(
            "SELECT id, description, description_html, duration FROM episodes"
            " WHERE id > ? AND notes_checked < ? AND chapters_url = ''"
            " AND (chapter_count = 0 OR chapters_source = 1)"
            " ORDER BY id LIMIT ?"));
    q.addBindValue(afterId);
    q.addBindValue(int(ShownotesChapters::RulesVersion));
    q.addBindValue(limit);
    if (q.exec()) {
        if (ok) {
            *ok = true;
        }
        while (q.next()) {
            NotesScanRow row;
            row.id = q.value(0).toLongLong();
            row.description = q.value(1).toString();
            row.descriptionHtml = q.value(2).toString();
            row.duration = q.value(3).toInt();
            rows.append(row);
        }
    }
    return rows;
}

int Database::applyNotesChapters(const QList<NotesScanResult> &results)
{
    if (results.isEmpty()) {
        return 0;
    }
    QSqlDatabase db = handle();
    db.transaction();
    // The guard keeps chapters of the feed / podcast:chapters that arrived
    // since the rows were read (a feed update between two slices)
    QSqlQuery mark(db);
    mark.prepare(QStringLiteral(
            "UPDATE episodes SET chapter_count = ?, chapters_source = ?, notes_checked = ?"
            " WHERE id = ? AND chapters_url = '' AND (chapter_count = 0 OR chapters_source = 1)"));
    QSqlQuery remove(db);
    remove.prepare(QStringLiteral("DELETE FROM chapters WHERE episode_id = ?"));
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
            "INSERT INTO chapters (episode_id, start_ms, title, href, image) VALUES (?, ?, ?, ?, ?)"));
    int withChapters = 0;
    for (int i = 0; i < results.size(); ++i) {
        const NotesScanResult &r = results.at(i);
        mark.addBindValue(r.chapters.size());
        mark.addBindValue(r.chapters.isEmpty() ? 0 : 1);
        mark.addBindValue(int(ShownotesChapters::RulesVersion));
        mark.addBindValue(r.episodeId);
        if (!mark.exec() || mark.numRowsAffected() == 0) {
            continue;
        }
        remove.addBindValue(r.episodeId);
        remove.exec();
        for (int c = 0; c < r.chapters.size(); ++c) {
            const ParsedChapter &chapter = r.chapters.at(c);
            insert.addBindValue(r.episodeId);
            insert.addBindValue(chapter.startMs);
            insert.addBindValue(sqlText(chapter.title));
            insert.addBindValue(sqlText(chapter.href));
            insert.addBindValue(sqlText(chapter.image));
            insert.exec();
        }
        if (!r.chapters.isEmpty()) {
            ++withChapters;
        }
    }
    if (!db.commit()) {
        db.rollback();
        fail(QStringLiteral("applyNotesChapters"), db.lastError().text());
        return 0;
    }
    return withChapters;
}

QList<qint64> Database::episodesMissingChapters(qint64 podcastId) const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (podcastId >= 0) {
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE chapters_url <> '' AND chapter_count = 0"
                                 " AND podcast_id = ? ORDER BY published DESC"));
        q.addBindValue(podcastId);
    } else {
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE chapters_url <> '' AND chapter_count = 0"
                                 " ORDER BY published DESC"));
    }
    if (q.exec()) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::mergeListeningState(qint64 episodeId, bool played, int position, qint64 timestamp,
                                   qint64 lastPlayed)
{
    // Same rule as for synced actions: only a newer state is taken over
    QSqlQuery q(handle());
    q.prepare(QStringLiteral(
            "UPDATE episodes SET played = ?, position = ?, position_updated = ?,"
            " last_played = MAX(last_played, ?), is_new = CASE WHEN ? THEN 0 ELSE is_new END"
            " WHERE id = ? AND position_updated < ?"));
    q.addBindValue(played ? 1 : 0);
    q.addBindValue(played ? 0 : qMax(0, position));
    q.addBindValue(timestamp);
    q.addBindValue(lastPlayed);
    q.addBindValue(played || position > 0 ? 1 : 0);
    q.addBindValue(episodeId);
    q.addBindValue(timestamp);
    if (!q.exec()) {
        return fail(QStringLiteral("mergeListeningState"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

qint64 Database::findEpisodeByGuid(qint64 podcastId, const QString &guid) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND guid = ? LIMIT 1"));
    q.addBindValue(podcastId);
    q.addBindValue(sqlText(guid));
    if (q.exec() && q.next()) {
        return q.value(0).toLongLong();
    }
    return -1;
}

// (435, device test) An episode of another app: by its media address, the address
// without the query, then by title within two days (Podcatcher stores the address a
// redirect led to, e.g. acast's stitcher2…?aid=<guid> for sphinx…/e/<guid>/media.mp3)
qint64 Database::findEpisodeMatch(qint64 podcastId, const QString &url, const QString &title,
                                  qint64 published) const
{
    if (!url.isEmpty()) {
        QSqlQuery q(handle());
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND (url = ? OR guid = ?"
                                 " OR (instr(url, '?') > 0 AND substr(url, 1, instr(url, '?') - 1) = ?)"
                                 " OR (instr(guid, '?') > 0 AND guid LIKE 'import:%'"
                                 " AND substr(guid, 8, instr(guid, '?') - 8) = ?))"
                                 " ORDER BY url = ? DESC LIMIT 1"));
        const QString bare = withoutQuery(url);
        q.addBindValue(podcastId);
        q.addBindValue(sqlText(url));
        q.addBindValue(sqlText(QStringLiteral("import:") + url));
        q.addBindValue(sqlText(bare));
        q.addBindValue(sqlText(bare));
        q.addBindValue(sqlText(url));
        if (q.exec() && q.next()) {
            return q.value(0).toLongLong();
        }
    }
    const QString trimmed = title.trimmed();
    if (trimmed.isEmpty() || published <= 0) {
        return -1;
    }
    QSqlQuery t(handle());
    t.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND trim(title) = ? COLLATE NOCASE"
                             " AND abs(published - ?) <= 172800 ORDER BY abs(published - ?) LIMIT 1"));
    t.addBindValue(podcastId);
    t.addBindValue(sqlText(trimmed));
    t.addBindValue(published);
    t.addBindValue(published);
    if (t.exec() && t.next()) {
        return t.value(0).toLongLong();
    }
    return -1;
}

qint64 Database::findEpisodeByUrl(qint64 podcastId, const QString &url) const
{
    if (url.isEmpty()) {
        return -1;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND url = ? LIMIT 1"));
    q.addBindValue(podcastId);
    q.addBindValue(sqlText(url));
    if (q.exec() && q.next()) {
        return q.value(0).toLongLong();
    }
    return -1;
}

bool Database::setPodcastMetadata(qint64 podcastId, const QString &title, const QString &link,
                                  const QString &description, const QString &author,
                                  const QString &coverUrl)
{
    // Only fills fields that are still empty (e.g. after importing an archive)
    QSqlQuery q(handle());
    q.prepare(QStringLiteral(
            "UPDATE podcasts SET title = CASE WHEN title = '' THEN ? ELSE title END,"
            " link = CASE WHEN link = '' THEN ? ELSE link END,"
            " description = CASE WHEN description = '' THEN ? ELSE description END,"
            " author = CASE WHEN author = '' THEN ? ELSE author END,"
            " cover_url = CASE WHEN cover_url = '' THEN ? ELSE cover_url END WHERE id = ?"));
    q.addBindValue(sqlText(title));
    q.addBindValue(sqlText(link));
    q.addBindValue(sqlText(description));
    q.addBindValue(sqlText(author));
    q.addBindValue(sqlText(coverUrl));
    q.addBindValue(podcastId);
    if (!q.exec()) {
        return fail(QStringLiteral("setPodcastMetadata"), q.lastError().text());
    }
    return true;
}

// --- Playlist ----------------------------------------------------------------

bool Database::queueAdd(qint64 episodeId, bool atFront, qint64 listId)
{
    QSqlQuery q(handle());
    // Already in the playlist or a list: moved (to the front or to the end of `listId`)
    // (325) added_at: now, or kept when the episode is queued already
    // (475) The positions are compared within one list only
    q.prepare(atFront
              ? QStringLiteral("INSERT OR REPLACE INTO queue (episode_id, list_id, position, added_at)"
                               " VALUES (?, ?, (SELECT COALESCE(MIN(position), 0) - 1 FROM queue WHERE list_id = ?),"
                               " COALESCE((SELECT added_at FROM queue WHERE episode_id = ?), ?))")
              : QStringLiteral("INSERT OR REPLACE INTO queue (episode_id, list_id, position, added_at)"
                               " VALUES (?, ?, (SELECT COALESCE(MAX(position), 0) + 1 FROM queue WHERE list_id = ?),"
                               " COALESCE((SELECT added_at FROM queue WHERE episode_id = ?), ?))"));
    q.addBindValue(episodeId);
    q.addBindValue(listId);
    q.addBindValue(listId);
    q.addBindValue(episodeId);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch() / 1000);
    if (!q.exec()) {
        return fail(QStringLiteral("queueAdd"), q.lastError().text());
    }
    return true;
}

// (475) A queued episode goes to the end of another list: added_at stays, the pin and the
// Auto-Add mark go (it was moved by hand). Not queueRemove: the download goes on.
bool Database::queueSetList(qint64 episodeId, qint64 listId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE queue SET position = (SELECT COALESCE(MAX(position), 0) + 1 FROM queue WHERE list_id = ?),"
                             " list_id = ?, pinned = 0, auto_added = 0 WHERE episode_id = ?"));
    q.addBindValue(listId);
    q.addBindValue(listId);
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("queueSetList"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

qint64 Database::queueListOf(qint64 episodeId) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT list_id FROM queue WHERE episode_id = ?"));
    q.addBindValue(episodeId);
    return q.exec() && q.next() ? q.value(0).toLongLong() : -1;
}

bool Database::queueRemove(qint64 episodeId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM queue WHERE episode_id = ?"));
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("queueRemove"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::queueMove(qint64 episodeId, int newIndex)
{
    const qint64 listId = queueListOf(episodeId);
    if (listId < 0) {
        return false;
    }
    QList<qint64> ids = queueIds(listId);
    const int from = ids.indexOf(episodeId);
    if (from < 0) {
        return false;
    }
    ids.removeAt(from);
    ids.insert(qBound(0, newIndex, ids.size()), episodeId);
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE queue SET position = ? WHERE episode_id = ?"));
    for (int i = 0; i < ids.size(); ++i) {
        q.addBindValue(i);
        q.addBindValue(ids.at(i));
        q.exec();
    }
    return db.commit();
}

bool Database::queueSetOrder(const QList<qint64> &episodeIds, qint64 listId)
{
    const QList<qint64> current = queueIds(listId);
    QList<qint64> ids;
    for (int i = 0; i < episodeIds.size(); ++i) {
        if (current.contains(episodeIds.at(i)) && !ids.contains(episodeIds.at(i))) {
            ids.append(episodeIds.at(i));
        }
    }
    for (int i = 0; i < current.size(); ++i) {
        if (!ids.contains(current.at(i))) {
            ids.append(current.at(i));
        }
    }
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE queue SET position = ? WHERE episode_id = ?"));
    for (int i = 0; i < ids.size(); ++i) {
        q.addBindValue(i);
        q.addBindValue(ids.at(i));
        q.exec();
    }
    return db.commit();
}

QList<qint64> Database::queuePinnedIds() const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT episode_id FROM queue WHERE pinned = 1 ORDER BY position"))) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::queueSetPinned(qint64 episodeId, bool pinned)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE queue SET pinned = ? WHERE episode_id = ?"));
    q.addBindValue(pinned ? 1 : 0);
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("queueSetPinned"), q.lastError().text());
    }
    return true;
}

QList<qint64> Database::queueAutoIds() const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT episode_id FROM queue WHERE auto_added = 1 ORDER BY position"))) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

bool Database::queueSetAuto(qint64 episodeId, bool autoAdded)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE queue SET auto_added = ? WHERE episode_id = ?"));
    q.addBindValue(autoAdded ? 1 : 0);
    q.addBindValue(episodeId);
    if (!q.exec()) {
        return fail(QStringLiteral("queueSetAuto"), q.lastError().text());
    }
    return true;
}

void Database::queueClearPins(qint64 listId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE queue SET pinned = 0 WHERE list_id = ?"));
    q.addBindValue(listId);
    if (!q.exec()) {
        fail(QStringLiteral("queueClearPins"), q.lastError().text());
    }
}

void Database::queueClear(qint64 listId)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("DELETE FROM queue WHERE list_id = ?"));
    q.addBindValue(listId);
    if (!q.exec()) {
        fail(QStringLiteral("queueClear"), q.lastError().text());
    }
}

QList<qint64> Database::queueIds(qint64 listId) const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT episode_id FROM queue WHERE list_id = ? ORDER BY position, episode_id"));
    q.addBindValue(listId);
    if (q.exec()) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

QList<qint64> Database::queuedIds() const
{
    QList<qint64> ids;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT episode_id FROM queue ORDER BY list_id, position, episode_id"))) {
        while (q.next()) {
            ids.append(q.value(0).toLongLong());
        }
    }
    return ids;
}

// --- (475) Own lists -----------------------------------------------------------

QList<Database::ListRow> Database::lists() const
{
    QList<ListRow> rows;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT l.id, l.name, (SELECT COUNT(*) FROM queue WHERE list_id = l.id), l.rules <> ''"
                              " FROM lists l ORDER BY l.sort_order, l.id"))) {
        while (q.next()) {
            ListRow row;
            row.id = q.value(0).toLongLong();
            row.name = q.value(1).toString();
            row.count = q.value(2).toInt();
            row.hasRule = q.value(3).toInt() != 0;
            rows.append(row);
        }
    }
    return rows;
}

int Database::listCount() const
{
    QSqlQuery q(handle());
    return q.exec(QStringLiteral("SELECT COUNT(*) FROM lists")) && q.next() ? q.value(0).toInt() : 0;
}

QString Database::listName(qint64 id) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT name FROM lists WHERE id = ?"));
    q.addBindValue(id);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

int Database::listNameProblem(const QString &name, qint64 exceptId) const
{
    const QString wanted = name.trimmed();
    if (wanted.isEmpty()) {
        return 1;
    }
    const QList<ListRow> rows = lists();
    for (const ListRow &row : rows) {
        if (row.id != exceptId && QString::compare(row.name, wanted, Qt::CaseInsensitive) == 0) {
            return 2;
        }
    }
    return 0;
}

qint64 Database::createList(const QString &name)
{
    if (listNameProblem(name, 0) != 0) {
        return 0;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("INSERT INTO lists (name, sort_order)"
                             " VALUES (?, (SELECT COALESCE(MAX(sort_order), 0) + 1 FROM lists))"));
    q.addBindValue(name.trimmed());
    if (!q.exec()) {
        fail(QStringLiteral("createList"), q.lastError().text());
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool Database::renameList(qint64 id, const QString &name)
{
    if (listNameProblem(name, id) != 0) {
        return false;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE lists SET name = ? WHERE id = ?"));
    q.addBindValue(name.trimmed());
    q.addBindValue(id);
    if (!q.exec()) {
        return fail(QStringLiteral("renameList"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::moveList(qint64 id, int step)
{
    QList<ListRow> rows = lists();
    int from = -1;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).id == id) {
            from = i;
        }
    }
    const int to = from + step;
    if (from < 0 || to < 0 || to >= rows.size() || to == from) {
        return false;
    }
    rows.move(from, to);
    QSqlDatabase db = handle();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE lists SET sort_order = ? WHERE id = ?"));
    for (int i = 0; i < rows.size(); ++i) {
        q.addBindValue(i + 1);
        q.addBindValue(rows.at(i).id);
        q.exec();
    }
    return db.commit();
}

bool Database::deleteList(qint64 id, bool toPlaylist)
{
    if (id <= 0) {
        return false;
    }
    const QList<qint64> episodes = queueIds(id);
    QSqlDatabase db = handle();
    db.transaction();
    bool ok = true;
    if (toPlaylist) {
        // In their order, behind what the playlist has
        for (int i = 0; ok && i < episodes.size(); ++i) {
            ok = queueSetList(episodes.at(i), 0);
        }
    } else {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("DELETE FROM queue WHERE list_id = ?"));
        q.addBindValue(id);
        ok = q.exec();
    }
    if (ok) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("DELETE FROM lists WHERE id = ?"));
        q.addBindValue(id);
        ok = q.exec() && q.numRowsAffected() > 0;
    }
    if (!ok) {
        db.rollback();
        return false;
    }
    return db.commit();
}

// --- (476) Rules of the lists ---------------------------------------------------

ListRules Database::listRules(qint64 id) const
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT rules FROM lists WHERE id = ?"));
    q.addBindValue(id);
    return q.exec() && q.next() ? ListRules::fromJson(q.value(0).toString()) : ListRules();
}

bool Database::setListRules(qint64 id, const ListRules &rules)
{
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("UPDATE lists SET rules = ? WHERE id = ?"));
    q.addBindValue(sqlText(rules.toJson()));
    q.addBindValue(id);
    if (!q.exec()) {
        return fail(QStringLiteral("setListRules"), q.lastError().text());
    }
    return q.numRowsAffected() > 0;
}

bool Database::dropListRules(qint64 id)
{
    QSqlDatabase db = handle();
    if (id <= 0 || !db.transaction()) {
        return false;
    }
    QSqlQuery rule(db);
    rule.prepare(QStringLiteral("UPDATE lists SET rules = '' WHERE id = ? AND rules <> ''"));
    rule.addBindValue(id);
    QSqlQuery episodes(db);
    episodes.prepare(QStringLiteral("UPDATE queue SET auto_added = 0 WHERE list_id = ?"));
    episodes.addBindValue(id);
    // (487) Asked before the next statement: SQLite only knows the number of the last one
    bool ok = rule.exec();
    const bool dropped = ok && rule.numRowsAffected() > 0;
    ok = ok && episodes.exec();
    if (!ok) {
        fail(QStringLiteral("dropListRules"), rule.lastError().text() + episodes.lastError().text());
        db.rollback();
        return false;
    }
    if (!dropped) {
        db.rollback();
        return false;
    }
    if (!db.commit()) {
        fail(QStringLiteral("dropListRules"), db.lastError().text());
        db.rollback();
        return false;
    }
    return true;
}

QList<QPair<qint64, ListRules> > Database::allListRules() const
{
    QList<QPair<qint64, ListRules> > all;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT id, rules FROM lists WHERE rules <> '' ORDER BY sort_order, id"))) {
        while (q.next()) {
            all.append(qMakePair(q.value(0).toLongLong(), ListRules::fromJson(q.value(1).toString())));
        }
    }
    return all;
}

void Database::changeListRules(const std::function<bool(ListRules *)> &change)
{
    QList<QPair<qint64, ListRules> > all = allListRules();
    for (int i = 0; i < all.size(); ++i) {
        if (change(&all[i].second)) {
            setListRules(all.at(i).first, all.at(i).second);
        }
    }
}

QList<Database::RuleEpisode> Database::updateRows(qint64 podcastId, int newEpisodes, bool withDescription) const
{
    QList<RuleEpisode> rows;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(withDescription
              ? QStringLiteral("SELECT id, title, COALESCE(NULLIF(description_html, ''), description), published, duration FROM (SELECT * FROM episodes WHERE podcast_id = ?"
                               " ORDER BY id DESC LIMIT ?) WHERE is_new = 1 AND played = 0"
                               " AND id NOT IN (SELECT episode_id FROM queue) ORDER BY published, id")
              : QStringLiteral("SELECT id, title, '', published, duration FROM (SELECT id, title, published, duration, is_new, played FROM episodes"
                               " WHERE podcast_id = ? ORDER BY id DESC LIMIT ?) WHERE is_new = 1 AND played = 0"
                               " AND id NOT IN (SELECT episode_id FROM queue) ORDER BY published, id"));
    q.addBindValue(podcastId);
    q.addBindValue(newEpisodes);
    if (!q.exec()) {
        fail(QStringLiteral("updateRows"), q.lastError().text());
        return rows;
    }
    while (q.next()) {
        RuleEpisode row;
        row.id = q.value(0).toLongLong();
        row.title = q.value(1).toString();
        row.description = q.value(2).toString();
        row.published = q.value(3).toLongLong();
        row.duration = q.value(4).toInt();
        rows.append(row);
    }
    return rows;
}

QList<qint64> Database::queueAddAll(const QList<qint64> &episodeIds, qint64 listId, bool autoAdded)
{
    QList<qint64> added;
    QSqlDatabase db = handle();
    if (episodeIds.isEmpty() || !db.transaction()) {
        return added;
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO queue (episode_id, list_id, position, added_at, auto_added)"
                             " SELECT e.id, ?, (SELECT COALESCE(MAX(position), 0) + 1 FROM queue WHERE list_id = ?), ?, ?"
                             " FROM episodes e WHERE e.id = ? AND e.played = 0"));
    for (int i = 0; i < episodeIds.size(); ++i) {
        q.addBindValue(listId);
        q.addBindValue(listId);
        q.addBindValue(now());
        q.addBindValue(autoAdded ? 1 : 0);
        q.addBindValue(episodeIds.at(i));
        if (!q.exec()) {
            fail(QStringLiteral("queueAddAll"), q.lastError().text());
            db.rollback();
            return QList<qint64>();
        }
        if (q.numRowsAffected() > 0) {
            added.append(episodeIds.at(i));
        }
    }
    if (!db.commit()) {
        fail(QStringLiteral("queueAddAll"), db.lastError().text());
        db.rollback();
        return QList<qint64>();
    }
    return added;
}

QList<ListEntry> Database::listEntries(qint64 listId, qint64 podcastId, qint64 playing) const
{
    QList<ListEntry> entries;
    QSqlQuery q(handle());
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT e.id, e.podcast_id, e.published, q.auto_added = 0 OR e.position > 0 OR e.played <> 0"
                             " FROM queue q JOIN episodes e ON e.id = q.episode_id"
                             " WHERE q.list_id = ? AND (? = 0 OR e.podcast_id = ?) ORDER BY q.position"));
    q.addBindValue(listId);
    q.addBindValue(podcastId);
    q.addBindValue(podcastId);
    if (!q.exec()) {
        fail(QStringLiteral("listEntries"), q.lastError().text());
        return entries;
    }
    while (q.next()) {
        ListEntry entry;
        entry.id = q.value(0).toLongLong();
        entry.podcastId = q.value(1).toLongLong();
        entry.published = q.value(2).toLongLong();
        entry.fixed = q.value(3).toBool() || entry.id == playing;
        entries.append(entry);
    }
    return entries;
}

QList<qint64> Database::queueRemoveAuto(const QList<qint64> &episodeIds, qint64 listId)
{
    QList<qint64> removed;
    QSqlDatabase db = handle();
    if (episodeIds.isEmpty() || !db.transaction()) {
        return removed;
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM queue WHERE episode_id = ? AND list_id = ? AND auto_added = 1"
                             " AND NOT EXISTS (SELECT 1 FROM episodes e WHERE e.id = queue.episode_id AND e.position > 0)"));
    for (int i = 0; i < episodeIds.size(); ++i) {
        q.addBindValue(episodeIds.at(i));
        q.addBindValue(listId);
        if (!q.exec()) {
            fail(QStringLiteral("queueRemoveAuto"), q.lastError().text());
            db.rollback();
            return QList<qint64>();
        }
        if (q.numRowsAffected() > 0) {
            removed.append(episodeIds.at(i));
        }
    }
    if (!db.commit()) {
        fail(QStringLiteral("queueRemoveAuto"), db.lastError().text());
        db.rollback();
        return QList<qint64>();
    }
    return removed;
}

QList<qint64> Database::queueTakeFromPlaylist(const QList<qint64> &episodeIds, qint64 listId)
{
    QList<qint64> moved;
    QSqlDatabase db = handle();
    if (episodeIds.isEmpty() || listId <= 0 || !db.transaction()) {
        return moved;
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE queue SET position = (SELECT COALESCE(MAX(position), 0) + 1 FROM queue WHERE list_id = ?),"
                             " list_id = ? WHERE episode_id = ? AND list_id = 0 AND pinned = 0"
                             " AND EXISTS (SELECT 1 FROM episodes e WHERE e.id = queue.episode_id AND e.position <= 0 AND e.played = 0)"));
    for (int i = 0; i < episodeIds.size(); ++i) {
        q.addBindValue(listId);
        q.addBindValue(listId);
        q.addBindValue(episodeIds.at(i));
        if (!q.exec()) {
            fail(QStringLiteral("queueTakeFromPlaylist"), q.lastError().text());
            db.rollback();
            return QList<qint64>();
        }
        if (q.numRowsAffected() > 0) {
            moved.append(episodeIds.at(i));
        }
    }
    if (!db.commit()) {
        fail(QStringLiteral("queueTakeFromPlaylist"), db.lastError().text());
        db.rollback();
        return QList<qint64>();
    }
    return moved;
}

void Database::dropMissingSources(ListRules *rules) const
{
    const auto exists = [this](const QString &sql, qint64 id) {
        QSqlQuery q(handle());
        q.prepare(sql);
        q.addBindValue(id);
        return !q.exec() || q.next();       // an error is no reason to change the rule
    };
    const QList<qint64> podcasts = rules->podcasts;
    for (qint64 id : podcasts) {
        if (!exists(QStringLiteral("SELECT 1 FROM podcasts WHERE id = ?"), id)) {
            rules->removePodcast(id);
        }
    }
    const QList<qint64> folders = rules->folders;
    for (qint64 id : folders) {
        if (id > 0 && !exists(QStringLiteral("SELECT 1 FROM folders WHERE id = ?"), id)) {
            rules->removeFolder(id);
        }
    }
}

QStringList Database::sourceNames(const ListRules &rules) const
{
    QStringList names;
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT name FROM folders WHERE id = ?"));
    for (int i = 0; i < rules.folders.size(); ++i) {
        if (rules.folders.at(i) == 0) {
            names << QString();
            continue;
        }
        q.addBindValue(rules.folders.at(i));
        if (q.exec() && q.next()) {
            names << q.value(0).toString();
        }
    }
    q.prepare(QStringLiteral("SELECT COALESCE(NULLIF(custom_title, ''), NULLIF(title, ''), url) FROM podcasts WHERE id = ?"));
    for (int i = 0; i < rules.podcasts.size(); ++i) {
        q.addBindValue(rules.podcasts.at(i));
        if (q.exec() && q.next()) {
            names << q.value(0).toString();
        }
    }
    return names;
}

int Database::markOlderPlayed(qint64 episodeId)
{
    // The older unplayed episodes of the same podcast (53), one by one like
    // markAllPlayed (sync)
    const EpisodeRow e = episode(episodeId);
    if (!e.id) {
        return 0;
    }
    QList<qint64> ids;
    {
        QSqlQuery q(handle());
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND played = 0"
                                 " AND (published < ? OR (published = ? AND id < ?))"));
        q.addBindValue(e.podcastId);
        q.addBindValue(e.published);
        q.addBindValue(e.published);
        q.addBindValue(e.id);
        if (q.exec()) {
            while (q.next()) {
                ids.append(q.value(0).toLongLong());
            }
        }
    }
    QSqlDatabase db = handle();
    db.transaction();
    int count = 0;
    for (int i = 0; i < ids.size(); ++i) {
        if (markPlayed(ids.at(i))) {
            ++count;
        }
    }
    db.commit();
    return count;
}

int Database::markOlderPlayedCount(qint64 episodeId) const
{
    const EpisodeRow e = episode(episodeId);
    if (!e.id) {
        return 0;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM episodes WHERE podcast_id = ? AND played = 0"
                             " AND (published < ? OR (published = ? AND id < ?))"));
    q.addBindValue(e.podcastId);
    q.addBindValue(e.published);
    q.addBindValue(e.published);
    q.addBindValue(e.id);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int Database::markAllButNewestPlayed(qint64 podcastId)
{
    QList<qint64> ids;
    {
        QSqlQuery q(handle());
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND played = 0 AND position = 0"
                                 " AND id <> (SELECT id FROM episodes WHERE podcast_id = ?"
                                 " ORDER BY published DESC, id DESC LIMIT 1)"));
        q.addBindValue(podcastId);
        q.addBindValue(podcastId);
        if (q.exec()) {
            while (q.next()) {
                ids.append(q.value(0).toLongLong());
            }
        }
    }
    QSqlDatabase db = handle();
    db.transaction();
    int count = 0;
    for (int i = 0; i < ids.size(); ++i) {
        if (markPlayed(ids.at(i))) {
            ++count;
        }
    }
    db.commit();
    return count;
}

int Database::markOlderPlayedLocal(qint64 podcastId, int keepNewest)
{
    if (keepNewest < 0) {
        return 0;
    }
    QSqlQuery q(handle());
    q.prepare(QStringLiteral(
        "UPDATE episodes SET played = 1 WHERE podcast_id = ? AND played = 0 AND position = 0"
        " AND position_updated = 0 AND id NOT IN"
        " (SELECT id FROM episodes WHERE podcast_id = ? ORDER BY published DESC, id DESC LIMIT ?)"));
    q.addBindValue(podcastId);
    q.addBindValue(podcastId);
    q.addBindValue(keepNewest);
    if (!q.exec()) {
        return 0;
    }
    return q.numRowsAffected();
}

int Database::markAllPlayedCount(qint64 podcastId, bool keepNewest) const
{
    QSqlQuery q(handle());
    q.prepare(keepNewest
              ? QStringLiteral("SELECT COUNT(*) FROM episodes WHERE podcast_id = ? AND played = 0 AND id <>"
                               " (SELECT id FROM episodes WHERE podcast_id = ? ORDER BY published DESC, id DESC LIMIT 1)")
              : QStringLiteral("SELECT COUNT(*) FROM episodes WHERE podcast_id = ? AND played = 0"));
    q.addBindValue(podcastId);
    if (keepNewest) {
        q.addBindValue(podcastId);
    }
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int Database::markAllPlayed(qint64 podcastId, bool keepNewest)
{
    // Marked like markPlayed() one by one, so the sync gets every change;
    // (246) keepNewest: the newest episode of the podcast stays unplayed
    QList<qint64> ids;
    {
        QSqlQuery q(handle());
        q.setForwardOnly(true);
        q.prepare(keepNewest
                  ? QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND played = 0 AND id <>"
                                   " (SELECT id FROM episodes WHERE podcast_id = ? ORDER BY published DESC, id DESC LIMIT 1)")
                  : QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND played = 0"));
        q.addBindValue(podcastId);
        if (keepNewest) {
            q.addBindValue(podcastId);
        }
        if (q.exec()) {
            while (q.next()) {
                ids.append(q.value(0).toLongLong());
            }
        }
    }
    QSqlDatabase db = handle();
    db.transaction();
    int count = 0;
    for (int i = 0; i < ids.size(); ++i) {
        if (markPlayed(ids.at(i))) {
            ++count;
        }
    }
    db.commit();
    return count;
}
