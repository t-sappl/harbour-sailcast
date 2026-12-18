// SPDX-License-Identifier: GPL-3.0-or-later
#include "gpodderfiles.h"

#include <algorithm>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QPair>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include "database.h"

namespace {

const QString SourceConnection = QStringLiteral("sailcast-gpodder-files");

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

QString col(const QSet<QString> &columns, const QString &prefix, const QString &name)
{
    return columns.contains(name) ? prefix + name : QStringLiteral("NULL");
}

// A file with content (a symbolic link to a file counts, a folder does not)
qint64 fileSize(const QString &path)
{
    const QFileInfo info(path);
    return info.isFile() ? info.size() : -1;
}

// Below the folder the user chose: the folder that holds the most podcast
// folders (or, for flat copies, files) of the list - for "wrong folder?"
QString suggestBase(const QString &base, const QSet<QString> &folders, const QSet<QString> &files)
{
    QString best;
    int bestHits = 0;
    const auto consider = [&](const QString &dir) {
        const QDir d(dir);
        int hits = 0;
        const QStringList sub = d.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (int i = 0; i < sub.size(); ++i) {
            if (folders.contains(sub.at(i))) {
                ++hits;
            }
        }
        if (hits == 0) {
            const QStringList names = d.entryList(QDir::Files);
            for (int i = 0; i < names.size(); ++i) {
                if (files.contains(names.at(i))) {
                    ++hits;
                }
            }
        }
        if (hits > bestHits) {
            bestHits = hits;
            best = dir;
        }
    };
    const QStringList level1 = QDir(base).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (int i = 0; i < level1.size(); ++i) {
        const QString one = QDir(base).filePath(level1.at(i));
        consider(one);
        const QStringList level2 = QDir(one).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (int k = 0; k < level2.size(); ++k) {
            consider(QDir(one).filePath(level2.at(k)));
        }
    }
    return best;
}

} // namespace

namespace GpodderFiles {

bool safeName(const QString &name)
{
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..")) {
        return false;
    }
    return !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\')) && !name.contains(QChar(0));
}

GpodderFilesReport scan(Database *database, const QString &gpodderDb, const QString &baseFolder, bool suggest)
{
    GpodderFilesReport report;
    if (!database || !database->isOpen()) {
        report.error = QStringLiteral("Sailcast database is not open");
        return report;
    }
    if (!QFileInfo(gpodderDb).isFile()) {
        report.error = QStringLiteral("File not found: %1").arg(gpodderDb);
        return report;
    }
    if (!QFileInfo(baseFolder).isDir()) {
        report.error = QStringLiteral("Folder not found: %1").arg(baseFolder);
        return report;
    }
    QSet<QString> folderNames;
    QSet<QString> fileNames;
    {
        QSqlDatabase source = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), SourceConnection);
        source.setDatabaseName(gpodderDb);
        source.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!source.open()) {
            report.error = source.lastError().text();
        } else {
            const QSet<QString> channel = columnsOf(source, QStringLiteral("PodcastChannel"));
            const QSet<QString> episode = columnsOf(source, QStringLiteral("PodcastEpisode"));
            if (!channel.contains(QStringLiteral("url")) || !episode.contains(QStringLiteral("guid"))
                    || !episode.contains(QStringLiteral("download_filename")) || !episode.contains(QStringLiteral("state"))) {
                report.error = QStringLiteral("Not a gPodder 4 database with downloads (columns missing)");
            } else {
                QSqlQuery q(source);
                q.setForwardOnly(true);
                const QString sql = QStringLiteral(
                        "SELECT p.url, %1, e.guid, e.url, e.title, e.download_filename, %2, %3"
                        " FROM PodcastEpisode e JOIN PodcastChannel p ON p.id = e.podcast_id WHERE e.state = 1")
                        .arg(col(channel, QStringLiteral("p."), QStringLiteral("download_folder")),
                             col(episode, QStringLiteral("e."), QStringLiteral("file_size")),
                             col(episode, QStringLiteral("e."), QStringLiteral("archive")));
                if (!q.exec(sql)) {
                    report.error = q.lastError().text();
                } else {
                    while (q.next()) {
                        const QString fileName = q.value(5).toString();
                        if (fileName.isEmpty()) {
                            continue;
                        }
                        GpodderFileEntry entry;
                        entry.folder = q.value(1).toString();
                        entry.fileName = fileName;
                        entry.title = q.value(4).toString();
                        entry.expected = q.value(6).toLongLong();
                        entry.archive = q.value(7).toInt() != 0;
                        QString guid = q.value(2).toString();
                        if (guid.isEmpty()) {
                            guid = q.value(3).toString();
                        }
                        const qint64 podcastId = database->findPodcast(q.value(0).toString().trimmed());
                        const qint64 episodeId = podcastId >= 0 && !guid.isEmpty()
                                ? database->findEpisodeByGuid(podcastId, guid) : -1;
                        ++report.total;
                        if (safeName(entry.folder)) {
                            folderNames.insert(entry.folder);
                        }
                        fileNames.insert(entry.fileName);
                        if (episodeId <= 0) {
                            entry.status = GpodderFileEntry::UnknownEpisode;
                            ++report.unknown;
                            report.entries.append(entry);
                            continue;
                        }
                        entry.podcastId = podcastId;
                        entry.episodeId = episodeId;
                        const EpisodeRow row = database->episode(episodeId);
                        qint64 size = -1;
                        if (safeName(entry.fileName)) {
                            if (safeName(entry.folder)) {
                                entry.source = QDir(baseFolder).filePath(entry.folder + QLatin1Char('/') + entry.fileName);
                                size = fileSize(entry.source);
                            }
                            if (size <= 0) {
                                entry.source = QDir(baseFolder).filePath(entry.fileName);
                                size = fileSize(entry.source);
                            }
                        }
                        if (row.id && row.downloaded) {
                            // (434) The original too, if it is still here: "exists twice"
                            entry.status = GpodderFileEntry::AlreadyHere;
                            entry.source = size > 0 ? entry.source : QString();
                            entry.size = size > 0 ? size : 0;
                            ++report.alreadyHere;
                            report.entries.append(entry);
                            continue;
                        }
                        if (size <= 0) {
                            entry.source.clear();
                            entry.status = GpodderFileEntry::Missing;
                            ++report.missing;
                        } else {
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
                    report.ok = true;
                }
            }
            source.close();
        }
    }
    QSqlDatabase::removeDatabase(SourceConnection);
    if (suggest && report.ok && report.usable() == 0 && report.alreadyHere == 0 && report.missing > 0) {
        report.suggestedBase = suggestBase(baseFolder, folderNames, fileNames);
    }
    return report;
}

QSet<QString> downloadFolders(const QString &gpodderDb, QString *error)
{
    QSet<QString> folders;
    if (!QFileInfo(gpodderDb).isFile()) {
        if (error) {
            *error = QStringLiteral("File not found: %1").arg(gpodderDb);
        }
        return folders;
    }
    const QString connection = QStringLiteral("sailcast-gpodder-folders");
    {
        QSqlDatabase source = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        source.setDatabaseName(gpodderDb);
        source.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!source.open()) {
            if (error) {
                *error = source.lastError().text();
            }
        } else {
            const QSet<QString> channel = columnsOf(source, QStringLiteral("PodcastChannel"));
            const QSet<QString> episode = columnsOf(source, QStringLiteral("PodcastEpisode"));
            if (!channel.contains(QStringLiteral("download_folder")) || !episode.contains(QStringLiteral("state"))) {
                if (error) {
                    *error = QStringLiteral("Not a gPodder 4 database with downloads (columns missing)");
                }
            } else {
                QSqlQuery q(source);
                q.setForwardOnly(true);
                if (!q.exec(QStringLiteral("SELECT DISTINCT p.download_folder FROM PodcastEpisode e"
                                           " JOIN PodcastChannel p ON p.id = e.podcast_id WHERE e.state = 1"))) {
                    if (error) {
                        *error = q.lastError().text();
                    }
                } else {
                    while (q.next()) {
                        const QString name = q.value(0).toString();
                        if (safeName(name)) {
                            folders.insert(name);
                        }
                    }
                }
            }
            source.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return folders;
}

QStringList findBases(const QStringList &roots, const QSet<QString> &folders, int maxDepth, int maxDirs,
                      const std::atomic<bool> *cancel)
{
    struct Hit { QString path; int hits; };
    QList<Hit> hits;
    QSet<QString> hitPaths;     // a folder found from two roots: once
    QSet<QString> rootsDone;
    for (int r = 0; r < roots.size() && !folders.isEmpty(); ++r) {
        // Each root walked on its own (a root inside another, e.g. a folder
        // chosen by hand below Downloads, gets its full depth), once
        const QString rootCanonical = QFileInfo(roots.at(r)).canonicalFilePath();
        if (rootCanonical.isEmpty() || rootsDone.contains(rootCanonical)) {
            continue;
        }
        rootsDone.insert(rootCanonical);
        QSet<QString> seen;
        int listed = 0;
        QList<QPair<QString, int> > queue;
        queue.append(qMakePair(roots.at(r), 0));
        while (!queue.isEmpty() && listed < maxDirs) {
            if (cancel && cancel->load()) {
                return QStringList();
            }
            const QPair<QString, int> next = queue.takeFirst();
            const QString canonical = QFileInfo(next.first).canonicalFilePath();
            if (canonical.isEmpty() || seen.contains(canonical)) {
                continue;       // gone, or reached twice
            }
            seen.insert(canonical);
            ++listed;
            const QFileInfoList children = QDir(next.first).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot,
                                                                          QDir::Name);
            int count = 0;
            for (int i = 0; i < children.size(); ++i) {
                const QFileInfo &child = children.at(i);
                if (folders.contains(child.fileName())) {
                    ++count;        // a podcast folder: not entered
                } else if (next.second < maxDepth && !child.isSymLink()) {
                    queue.append(qMakePair(child.filePath(), next.second + 1));
                }
            }
            if (count > 0 && !hitPaths.contains(canonical)) {
                hitPaths.insert(canonical);
                hits.append(Hit{ QDir::cleanPath(next.first), count });
            }
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) { return a.hits > b.hits; });
    QStringList result;
    for (int i = 0; i < hits.size(); ++i) {
        result.append(hits.at(i).path);
    }
    return result;
}

} // namespace GpodderFiles
