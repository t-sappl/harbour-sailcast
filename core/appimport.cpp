// SPDX-License-Identifier: GPL-3.0-or-later
#include "appimport.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QVariant>

#include "database.h"
#include "sqltext.h"

namespace {

const QString SourceConnection = QStringLiteral("sailcast-app-import");

QSet<QString> columnsOf(QSqlDatabase &db, const QString &table)
{
    QSet<QString> columns;
    QSqlQuery q(db);
    if (q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) {
        while (q.next()) {
            columns.insert(q.value(1).toString());
        }
    }
    return columns;
}

// "name" if the column exists, else a NULL placeholder (older versions lack columns)
QString col(const QSet<QString> &columns, const QString &prefix, const QString &name)
{
    return columns.contains(name) ? prefix + name : QStringLiteral("NULL");
}

// "01:23:45", "23:45" or plain seconds -> seconds
int parseDuration(const QString &text)
{
    const QStringList parts = text.trimmed().split(QLatin1Char(':'));
    int seconds = 0;
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const double value = parts.at(i).toDouble(&ok);
        if (!ok || value < 0) {
            return 0;
        }
        seconds = seconds * 60 + int(value);
    }
    return parts.size() > 3 ? 0 : seconds;
}

// 64 hexadecimal digits: PodQast's replacement for a missing guid (a hash of the summary)
bool isHash(const QString &guid)
{
    if (guid.size() != 64) {
        return false;
    }
    for (int i = 0; i < guid.size(); ++i) {
        const QChar c = guid.at(i).toLower();
        if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) {
            return false;
        }
    }
    return true;
}

qint64 fileSize(const QString &path)
{
    const QFileInfo info(path);
    return info.isFile() ? info.size() : -1;
}

// The podcast of Sailcast for a feed address of the other app; added when there is none
qint64 ensurePodcast(Database *database, QSqlQuery &insert, const QString &url, const QString &title,
                     const QString &link, const QString &description, const QString &cover,
                     GpodderImportResult *result, QString *error)
{
    qint64 id = database->findPodcast(url);
    if (id >= 0) {
        ++result->podcastsExisting;
        return id;
    }
    insert.addBindValue(sqlText(url));
    insert.addBindValue(sqlText(title));
    insert.addBindValue(sqlText(link));
    insert.addBindValue(sqlText(description));
    insert.addBindValue(sqlText(cover));
    insert.addBindValue(Database::now());
    if (!insert.exec()) {
        *error = insert.lastError().text();
        return -1;
    }
    ++result->podcastsAdded;
    return insert.lastInsertId().toLongLong();
}

// ---------------------------------------------------------------- Podcatcher

GpodderImportResult importPodcatcher(QSqlDatabase &source, Database *database)
{
    GpodderImportResult result;
    QSqlDatabase target = database->handle();
    const QSet<QString> channelColumns = columnsOf(source, QStringLiteral("channels"));
    const QSet<QString> episodeColumns = columnsOf(source, QStringLiteral("episodes"));
    if (!channelColumns.contains(QStringLiteral("rssurl")) || !episodeColumns.contains(QStringLiteral("downloadLink"))) {
        result.error = QStringLiteral("Not a Podcatcher database (tables channels/episodes missing)");
        return result;
    }
    if (!target.transaction()) {
        result.error = target.lastError().text();
        return result;
    }

    // --- Subscriptions ---
    QHash<qint64, qint64> podcastIds;   // Podcatcher id -> Sailcast id
    {
        QSqlQuery q(source);
        q.setForwardOnly(true);
        if (!q.exec(QStringLiteral("SELECT id, rssurl, %1, %2, %3 FROM channels")
                    .arg(col(channelColumns, QString(), QStringLiteral("title")),
                         col(channelColumns, QString(), QStringLiteral("description")),
                         col(channelColumns, QString(), QStringLiteral("archived"))))) {
            result.error = q.lastError().text();
            target.rollback();
            return result;
        }
        QSqlQuery insert(target);
        insert.prepare(QStringLiteral("INSERT INTO podcasts (url, title, link, description, cover_url, added)"
                                      " VALUES (?, ?, ?, ?, ?, ?)"));
        while (q.next()) {
            const QString url = q.value(1).toString().trimmed();
            if (url.isEmpty()) {
                continue;
            }
            if (q.value(4).toInt() != 0) {      // an archived channel (later versions)
                ++result.notImported;
                continue;
            }
            QString error;
            const qint64 id = ensurePodcast(database, insert, url, q.value(2).toString(), QString(),
                                            q.value(3).toString(), QString(), &result, &error);
            if (id < 0) {
                result.error = error;
                target.rollback();
                return result;
            }
            podcastIds.insert(q.value(0).toLongLong(), id);
        }
    }

    // --- Episodes ---
    QSqlQuery q(source);
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT channelid, downloadLink, title, description, published, duration,"
                               " downloadSize, finished, lastPlayed, playLocation FROM episodes"
                               " WHERE channelid > 0"))) {
        result.error = q.lastError().text();
        target.rollback();
        return result;
    }
    QSqlQuery merge(target);
    merge.prepare(QStringLiteral("UPDATE episodes SET played = MAX(played, ?), is_new = CASE WHEN ? THEN 0 ELSE is_new END,"
                                 " last_played = MAX(last_played, ?) WHERE id = ?"));
    QSqlQuery insert(target);
    insert.prepare(QStringLiteral(
            "INSERT INTO episodes (podcast_id, guid, url, title, description, published, duration, file_size,"
            " is_new, played, last_played, added) VALUES (?, ?, ?, ?, ?, ?, ?, ?, 0, ?, ?, ?)"));
    while (q.next()) {
        const qint64 podcastId = podcastIds.value(q.value(0).toLongLong(), -1);
        const QString url = q.value(1).toString().trimmed();
        if (podcastId < 0 || url.isEmpty()) {
            continue;       // an episode of a channel that is not there (Podcatcher keeps such rows)
        }
        const bool finished = q.value(7).toInt() != 0;
        const qint64 lastPlayed = q.value(8).toLongLong();
        const QString guid = QStringLiteral("import:") + url;
        // (435) also without the query and by title + date (the address may be a redirect's)
        const qint64 episodeId = database->findEpisodeMatch(podcastId, url, q.value(2).toString(),
                                                            q.value(4).toLongLong());
        if (episodeId >= 0) {
            merge.addBindValue(finished ? 1 : 0);
            merge.addBindValue(finished ? 1 : 0);
            merge.addBindValue(lastPlayed);
            merge.addBindValue(episodeId);
            if (!merge.exec()) {
                result.error = merge.lastError().text();
                target.rollback();
                return result;
            }
            ++result.episodesMerged;
        } else {
            qint64 published = q.value(4).toLongLong();
            if (published <= 0) {
                published = Database::now();
            }
            insert.addBindValue(podcastId);
            insert.addBindValue(sqlText(guid));
            insert.addBindValue(sqlText(url));
            insert.addBindValue(sqlText(q.value(2).toString()));
            insert.addBindValue(sqlText(q.value(3).toString()));
            insert.addBindValue(published);
            insert.addBindValue(parseDuration(q.value(5).toString()));
            insert.addBindValue(q.value(6).toLongLong());
            insert.addBindValue(finished ? 1 : 0);
            insert.addBindValue(lastPlayed);
            insert.addBindValue(Database::now());
            if (!insert.exec()) {
                result.error = insert.lastError().text();
                target.rollback();
                return result;
            }
            ++result.episodesAdded;
        }
        if (finished) {
            ++result.played;
        } else if (lastPlayed > 0 && !q.value(9).toString().isEmpty()) {
            ++result.inProgress;    // begun (the position is not in the database): counted, not set
        }
    }
    if (!target.commit()) {
        result.error = target.lastError().text();
        target.rollback();
        return result;
    }
    result.ok = true;
    return result;
}

// ------------------------------------------------------------------- PodQast

GpodderImportResult importPodqast(QSqlDatabase &source, Database *database)
{
    GpodderImportResult result;
    QSqlDatabase target = database->handle();
    const QSet<QString> podcastColumns = columnsOf(source, QStringLiteral("podcast"));
    const QSet<QString> postColumns = columnsOf(source, QStringLiteral("podpost"));
    if (!podcastColumns.contains(QStringLiteral("url")) || !postColumns.contains(QStringLiteral("guid"))
            || !postColumns.contains(QStringLiteral("href"))) {
        result.error = QStringLiteral("Not a PodQast database (tables podcast/podpost missing)");
        return result;
    }
    if (!target.transaction()) {
        result.error = target.lastError().text();
        return result;
    }

    // --- Subscriptions ---
    QHash<qint64, qint64> podcastIds;   // PodQast id -> Sailcast id
    {
        QSqlQuery q(source);
        q.setForwardOnly(true);
        if (!q.exec(QStringLiteral("SELECT id, url, %1, %2, %3, %4, %5 FROM podcast")
                    .arg(col(podcastColumns, QString(), QStringLiteral("title")),
                         col(podcastColumns, QString(), QStringLiteral("link")),
                         col(podcastColumns, QString(), QStringLiteral("description")),
                         col(podcastColumns, QString(), QStringLiteral("logo_url")),
                         col(podcastColumns, QString(), QStringLiteral("subscribed"))))) {
            result.error = q.lastError().text();
            target.rollback();
            return result;
        }
        QSqlQuery insert(target);
        insert.prepare(QStringLiteral("INSERT INTO podcasts (url, title, link, description, cover_url, added)"
                                      " VALUES (?, ?, ?, ?, ?, ?)"));
        while (q.next()) {
            const QString url = q.value(1).toString().trimmed();
            if (url.isEmpty()) {
                continue;
            }
            if (!q.value(6).isNull() && q.value(6).toInt() == 0) {      // listened to, not subscribed
                ++result.notImported;
                continue;
            }
            QString error;
            const qint64 id = ensurePodcast(database, insert, url, q.value(2).toString(), q.value(3).toString(),
                                            q.value(4).toString(), q.value(5).toString(), &result, &error);
            if (id < 0) {
                result.error = error;
                target.rollback();
                return result;
            }
            podcastIds.insert(q.value(0).toLongLong(), id);
        }
    }

    // --- Episodes ---
    QSqlQuery q(source);
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT p.id, p.podcast_id, p.guid, p.href, p.title, %1, %2, p.published, p.duration,"
                               " p.position, p.listened, p.favorite, p.file_path, p.percentage"
                               " FROM podpost p WHERE p.podcast_id IS NOT NULL AND coalesce(p.isaudio, 0) = 0")
                .arg(col(postColumns, QStringLiteral("p."), QStringLiteral("plainpart")),
                     col(postColumns, QStringLiteral("p."), QStringLiteral("length"))))) {
        result.error = q.lastError().text();
        target.rollback();
        return result;
    }
    QSqlQuery find(target);
    find.prepare(QStringLiteral("SELECT id FROM episodes WHERE podcast_id = ? AND (guid = ? OR url = ?) LIMIT 1"));
    QSqlQuery merge(target);
    merge.prepare(QStringLiteral(
            "UPDATE episodes SET played = MAX(played, ?), is_new = CASE WHEN ? THEN 0 ELSE is_new END,"
            // (434, review) PodQast keeps no time for its position: taken only when
            // Sailcast has none, so a repeated import never moves a newer one back
            " position = CASE WHEN position_updated = 0 AND ? > 0 THEN ? ELSE position END,"
            " position_updated = CASE WHEN position_updated = 0 THEN ? ELSE position_updated END WHERE id = ?"));
    QSqlQuery insert(target);
    insert.prepare(QStringLiteral(
            "INSERT INTO episodes (podcast_id, guid, url, title, description, file_size, published, duration,"
            " is_new, played, position, position_updated, last_played, added)"
            " VALUES (?, ?, ?, ?, ?, ?, ?, ?, 0, ?, ?, ?, ?, ?)"));
    QSqlQuery insertChapter(target);
    insertChapter.prepare(QStringLiteral(
            "INSERT INTO chapters (episode_id, start_ms, title, href, image) VALUES (?, ?, ?, ?, ?)"));
    QSqlQuery chapters(source);
    chapters.prepare(QStringLiteral("SELECT start_millis, title FROM podpostchapter WHERE podpost_id = ?"
                                    " ORDER BY start_millis"));
    const bool hasChapters = !columnsOf(source, QStringLiteral("podpostchapter")).isEmpty();
    QSqlQuery favoriteInsert(target);
    favoriteInsert.prepare(QStringLiteral("INSERT OR IGNORE INTO favorites (episode_id, added) VALUES (?, ?)"));
    QHash<qint64, qint64> episodeIds;   // PodQast podpost id -> Sailcast episode id (for the queue)
    const qint64 now = Database::now();
    while (q.next()) {
        const qint64 podcastId = podcastIds.value(q.value(1).toLongLong(), -1);
        const QString url = q.value(3).toString().trimmed();
        QString guid = q.value(2).toString();
        if (podcastId < 0 || url.isEmpty()) {
            continue;
        }
        if (guid.isEmpty() || isHash(guid)) {
            guid = QStringLiteral("import:") + url;     // the feed's own guid replaces it at the first update
        }
        const qint64 durationMs = q.value(8).toLongLong();
        const qint64 positionMs = q.value(9).toLongLong();
        const bool listened = q.value(10).toInt() != 0
                || (durationMs > 0 && positionMs > 0 && durationMs - positionMs <= 30000);
        const int position = listened ? 0 : int(positionMs / 1000);
        const bool favorite = q.value(11).toInt() != 0;
        const bool hasFile = !q.value(12).toString().isEmpty() && q.value(13).toDouble() >= 100.0;
        if (favorite) {
            ++result.favorites;
            if (!hasFile) {
                ++result.favoritesNoFile;
            }
        }
        find.addBindValue(podcastId);
        find.addBindValue(sqlText(guid));
        find.addBindValue(sqlText(url));
        qint64 episodeId = -1;
        if (find.exec() && find.next()) {
            episodeId = find.value(0).toLongLong();
        }
        find.finish();
        if (episodeId < 0) {
            // (435) without the query, or by title + date
            episodeId = database->findEpisodeMatch(podcastId, url, q.value(4).toString(), q.value(7).toLongLong());
        }
        if (episodeId >= 0) {
            merge.addBindValue(listened ? 1 : 0);
            merge.addBindValue(listened ? 1 : 0);
            merge.addBindValue(position > 0 ? now : 0);
            merge.addBindValue(position);
            merge.addBindValue(position > 0 ? now : 0);
            merge.addBindValue(episodeId);
            if (!merge.exec()) {
                result.error = merge.lastError().text();
                target.rollback();
                return result;
            }
            ++result.episodesMerged;
        } else {
            qint64 published = q.value(7).toLongLong();
            if (published <= 0) {
                published = now;
            }
            insert.addBindValue(podcastId);
            insert.addBindValue(sqlText(guid));
            insert.addBindValue(sqlText(url));
            insert.addBindValue(sqlText(q.value(4).toString()));
            insert.addBindValue(sqlText(q.value(5).toString()));
            insert.addBindValue(q.value(6).toLongLong());
            insert.addBindValue(published);
            insert.addBindValue(int(durationMs / 1000));
            insert.addBindValue(listened ? 1 : 0);
            insert.addBindValue(position);
            insert.addBindValue(position > 0 ? now : 0);
            insert.addBindValue(position > 0 || listened ? now : 0);
            insert.addBindValue(now);
            if (!insert.exec()) {
                result.error = insert.lastError().text();
                target.rollback();
                return result;
            }
            episodeId = insert.lastInsertId().toLongLong();
            ++result.episodesAdded;
            if (hasChapters) {
                chapters.addBindValue(q.value(0).toLongLong());
                if (chapters.exec()) {
                    int count = 0;
                    while (chapters.next()) {
                        const QString title = chapters.value(1).toString();
                        if (title.isEmpty()) {
                            continue;
                        }
                        insertChapter.addBindValue(episodeId);
                        insertChapter.addBindValue(chapters.value(0).toLongLong());
                        insertChapter.addBindValue(sqlText(title));
                        insertChapter.addBindValue(QString());
                        insertChapter.addBindValue(QString());
                        insertChapter.exec();
                        ++count;
                    }
                    if (count > 0) {
                        QSqlQuery update(target);
                        update.prepare(QStringLiteral("UPDATE episodes SET chapter_count = ? WHERE id = ?"));
                        update.addBindValue(count);
                        update.addBindValue(episodeId);
                        update.exec();
                    }
                }
                chapters.finish();
            }
        }
        episodeIds.insert(q.value(0).toLongLong(), episodeId);
        if (favorite) {
            // (434) kept in the database (table favorites); the hearts show from 445
            favoriteInsert.addBindValue(episodeId);
            favoriteInsert.addBindValue(now);
            favoriteInsert.exec();
        }
        if (listened) {
            ++result.played;
        } else if (position > 0) {
            ++result.inProgress;
        }
    }
    if (!target.commit()) {
        result.error = target.lastError().text();
        target.rollback();
        return result;
    }

    // --- The queue becomes the playlist (the unplayed episodes, in PodQast's order) ---
    QSqlQuery queue(source);
    if (queue.exec(QStringLiteral("SELECT queue_as_json FROM queuedata LIMIT 1")) && queue.next()) {
        const QJsonArray ids = QJsonDocument::fromJson(queue.value(0).toString().toUtf8()).array();
        // (434, review) Already in the playlist: left where the user put it
        const QList<qint64> inQueue = database->queuedIds();
        const QSet<qint64> queued = QSet<qint64>::fromList(inQueue);
        for (int i = 0; i < ids.size(); ++i) {
            const qint64 episodeId = episodeIds.value(qint64(ids.at(i).toDouble()), -1);
            if (episodeId > 0 && !queued.contains(episodeId) && !database->episode(episodeId).played
                    && database->queueAdd(episodeId, false)) {
                ++result.queued;
            }
        }
    }
    result.ok = true;
    return result;
}

// ------------------------------------------------------------------ the files

struct FileRow
{
    QString feedUrl;
    QString guid;           // PodQast only
    QString url;            // media address
    QString title;
    qint64 published = 0;   // (435) for the match by title + date
    QString path;           // as the database names it
    qint64 expected = 0;
    bool favorite = false;
};

// The file of a row: the base folder first (when chosen), then where the database says. A symbolic
// link (PodQast's favorites) is followed to the file itself. Empty if there is none.
QString locate(const QString &recorded, const QString &baseFolder, qint64 *size)
{
    QStringList candidates;
    const QString name = QFileInfo(recorded).fileName();
    if (!baseFolder.isEmpty() && !name.isEmpty()) {
        candidates << QDir(baseFolder).filePath(name);
    }
    if (!recorded.isEmpty()) {
        candidates << recorded;
    }
    for (int i = 0; i < candidates.size(); ++i) {
        const QFileInfo info(candidates.at(i));
        if (!info.exists()) {
            continue;
        }
        const QString real = info.canonicalFilePath();      // follows a link
        const qint64 bytes = real.isEmpty() ? -1 : fileSize(real);
        if (bytes > 0) {
            *size = bytes;
            return real;
        }
    }
    *size = -1;
    return QString();
}

GpodderFilesReport filesReport(AppImport::App app, QSqlDatabase &source, Database *database, const QString &baseFolder)
{
    GpodderFilesReport report;
    QList<FileRow> rows;
    QSqlQuery q(source);
    q.setForwardOnly(true);
    if (app == AppImport::Podcatcher) {
        if (!q.exec(QStringLiteral("SELECT c.rssurl, e.downloadLink, e.title, e.playLocation, e.downloadSize, e.published"
                                   " FROM episodes e JOIN channels c ON c.id = e.channelid"
                                   " WHERE coalesce(e.playLocation, '') <> ''"))) {
            report.error = q.lastError().text();
            return report;
        }
        while (q.next()) {
            FileRow row;
            row.feedUrl = q.value(0).toString().trimmed();
            row.url = q.value(1).toString().trimmed();
            row.title = q.value(2).toString();
            row.path = q.value(3).toString();
            row.expected = q.value(4).toLongLong();
            row.published = q.value(5).toLongLong();
            rows.append(row);
        }
    } else {
        if (!q.exec(QStringLiteral("SELECT c.url, p.guid, p.href, p.title, p.file_path, p.length, p.favorite, p.published"
                                   " FROM podpost p JOIN podcast c ON c.id = p.podcast_id"
                                   " WHERE coalesce(p.file_path, '') <> '' AND p.percentage >= 100"
                                   " AND coalesce(p.isaudio, 0) = 0"))) {
            report.error = q.lastError().text();
            return report;
        }
        while (q.next()) {
            FileRow row;
            row.feedUrl = q.value(0).toString().trimmed();
            row.guid = q.value(1).toString();
            row.url = q.value(2).toString().trimmed();
            row.title = q.value(3).toString();
            row.path = q.value(4).toString();
            row.expected = q.value(5).toLongLong();
            row.favorite = q.value(6).toInt() != 0;
            row.published = q.value(7).toLongLong();
            rows.append(row);
        }
    }
    QSet<QString> seen;     // a favorite appears once as a file and once as its link: one entry
    for (int i = 0; i < rows.size(); ++i) {
        const FileRow &row = rows.at(i);
        GpodderFileEntry entry;
        entry.title = row.title;
        entry.fileName = QFileInfo(row.path).fileName();
        entry.expected = row.expected;
        entry.archive = row.favorite;
        const qint64 podcastId = database->findPodcast(row.feedUrl);
        qint64 episodeId = -1;
        if (podcastId >= 0) {
            if (!row.guid.isEmpty()) {
                episodeId = database->findEpisodeByGuid(podcastId, row.guid);
            }
            if (episodeId <= 0) {
                episodeId = database->findEpisodeMatch(podcastId, row.url, row.title, row.published);   // (435)
            }
        }
        if (episodeId <= 0) {
            entry.status = GpodderFileEntry::UnknownEpisode;
            ++report.unknown;
            report.entries.append(entry);
            continue;
        }
        entry.podcastId = podcastId;
        entry.episodeId = episodeId;
        qint64 size = -1;
        const QString real = locate(row.path, baseFolder, &size);
        const EpisodeRow episode = database->episode(episodeId);
        if (episode.id && episode.downloaded) {
            entry.status = GpodderFileEntry::AlreadyHere;
            entry.source = real;
            entry.size = size > 0 ? size : 0;
            ++report.alreadyHere;
            report.entries.append(entry);
            continue;
        }
        if (real.isEmpty() || seen.contains(real)) {
            if (!real.isEmpty()) {
                continue;       // the same file again (a link to it): not counted
            }
            entry.status = GpodderFileEntry::Missing;
            ++report.missing;
        } else {
            seen.insert(real);
            entry.source = real;
            entry.size = size;
            if (entry.expected > 0 && entry.expected != size) {
                entry.status = GpodderFileEntry::SizeDiffers;
                ++report.sizeDiffers;
            } else {
                entry.status = GpodderFileEntry::Found;
                ++report.found;
            }
            report.usableBytes += size;
        }
        report.entries.append(entry);
    }
    report.total = report.entries.size();   // (434, review) a link to a file already seen is not counted
    report.ok = true;
    return report;
}

// Opens the file read-only and calls the function; the connection is removed afterwards
template <typename Result, typename Function>
Result withSource(const QString &path, Function function, const QString &notFound)
{
    Result result;
    if (!QFileInfo(path).isFile()) {
        result.error = QStringLiteral("File not found: %1").arg(path);
        return result;
    }
    (void)notFound;
    {
        QSqlDatabase source = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), SourceConnection);
        source.setDatabaseName(path);
        source.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!source.open()) {
            result.error = source.lastError().text();
        } else {
            result = function(source);
            source.close();
        }
    }
    QSqlDatabase::removeDatabase(SourceConnection);
    return result;
}

} // namespace

namespace AppImport {

App detect(const QString &path)
{
    App app = Unknown;
    if (!QFileInfo(path).isFile() || QFileInfo(path).size() == 0) {
        return app;
    }
    {
        QSqlDatabase source = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), SourceConnection);
        source.setDatabaseName(path);
        source.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (source.open()) {
            const QSet<QString> channels = columnsOf(source, QStringLiteral("channels"));
            const QSet<QString> episodes = columnsOf(source, QStringLiteral("episodes"));
            const QSet<QString> podcast = columnsOf(source, QStringLiteral("podcast"));
            const QSet<QString> podpost = columnsOf(source, QStringLiteral("podpost"));
            if (channels.contains(QStringLiteral("rssurl")) && episodes.contains(QStringLiteral("downloadLink"))) {
                app = Podcatcher;
            } else if (podcast.contains(QStringLiteral("url")) && podpost.contains(QStringLiteral("href"))) {
                app = Podqast;
            }
            source.close();
        }
    }
    QSqlDatabase::removeDatabase(SourceConnection);
    return app;
}

GpodderImportResult run(App app, Database *database, const QString &path)
{
    GpodderImportResult empty;
    if (app != Podcatcher && app != Podqast) {
        empty.error = QStringLiteral("Unknown app");
        return empty;
    }
    if (!database || !database->isOpen()) {
        empty.error = QStringLiteral("Sailcast database is not open");
        return empty;
    }
    return withSource<GpodderImportResult>(path, [app, database](QSqlDatabase &source) {
        return app == Podcatcher ? importPodcatcher(source, database) : importPodqast(source, database);
    }, QString());
}

GpodderFilesReport files(App app, Database *database, const QString &path, const QString &baseFolder)
{
    GpodderFilesReport empty;
    if (app != Podcatcher && app != Podqast) {
        empty.error = QStringLiteral("Unknown app");
        return empty;
    }
    if (!database || !database->isOpen()) {
        empty.error = QStringLiteral("Sailcast database is not open");
        return empty;
    }
    return withSource<GpodderFilesReport>(path, [app, database, baseFolder](QSqlDatabase &source) {
        return filesReport(app, source, database, baseFolder);
    }, QString());
}

} // namespace AppImport
