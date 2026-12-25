// SPDX-License-Identifier: GPL-3.0-or-later
#include "archiver.h"
#include "localfolders.h"

#include <sys/stat.h>

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTimer>

#include <algorithm>

#include "database.h"
#include "downloadmanager.h"
#include "feedupdater.h"
#include "filenames.h"
#include "folderextras.h"
#include "netutil.h"
#include "syncengine.h"
#include "transcript.h"

// (348, code review "Downloads 13") After the database entry was moved to
// the archive copy: the old file is deleted only when it is the same file -
// same name, same size - lies in the app's own download folder (review
// 348: never a "Save in Music" copy or an imported backup) and is not the
// very same file reached by another path (inode)
// (399b, review 2 "Downloads 13") The app's own copy of an episode whose
// entry now points to the copy in the archive folder: removed, else nobody
// sees it again (an orphan of up to 100 MB). Only a file in Sailcast's own
// download folder, never the same file, never when the archive copy is
// smaller (it may be cut off: then keepAppCopy keeps the entry on the app's
// copy). Before 399b only a copy of the same name and size went.
static bool insideDownloads(const QString &path, const QString &downloadDirectory)
{
    const QString base = QFileInfo(downloadDirectory).canonicalFilePath();
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return !base.isEmpty() && !canonical.isEmpty() && canonical.startsWith(base + QLatin1Char('/'));
}

static bool keepAppCopy(const QString &previous, const QString &target, const QString &downloadDirectory)
{
    if (previous.isEmpty() || previous == target || downloadDirectory.isEmpty()) {
        return false;
    }
    const QFileInfo oldInfo(previous);
    const QFileInfo newInfo(target);
    if (!oldInfo.isFile() || !newInfo.isFile() || !insideDownloads(previous, downloadDirectory)) {
        return false;
    }
    if (newInfo.size() < oldInfo.size()) {
        qInfo("Archive: the archive copy of %s is smaller than the app's copy (%lld < %lld bytes) - the app's copy stays the download",
              qPrintable(newInfo.fileName()), (long long)newInfo.size(), (long long)oldInfo.size());
        return true;
    }
    return false;
}

static void removeDuplicate(const QString &previous, const QString &target, const QString &downloadDirectory)
{
    if (previous.isEmpty() || previous == target || downloadDirectory.isEmpty()) {
        return;
    }
    const QFileInfo oldInfo(previous);
    const QFileInfo newInfo(target);
    if (!oldInfo.isFile() || !newInfo.isFile() || newInfo.size() < oldInfo.size()
            || !insideDownloads(previous, downloadDirectory)) {
        return;
    }
    struct stat a;
    struct stat b;
    if (::stat(QFile::encodeName(oldInfo.canonicalFilePath()).constData(), &a) != 0
            || ::stat(QFile::encodeName(newInfo.canonicalFilePath()).constData(), &b) != 0
            || (a.st_dev == b.st_dev && a.st_ino == b.st_ino)) {
        return;
    }
    if (LocalFolders::removeFile(previous)) {
        qInfo() << "Archive: removed the app's copy" << oldInfo.fileName();
    } else {
        qWarning() << "Archive: the app's copy could not be removed" << oldInfo.fileName();
    }
}

namespace {

const char MetadataFile[] = "episodes.json";
const char FeedFile[] = "feed.xml";
const char FormatName[] = "sailcast-archive";
const int FormatVersion = 1;

QString isoTime(qint64 seconds)
{
    return seconds > 0 ? SyncEngine::formatTimestamp(seconds) : QString();
}

// "cover.jpg", "cover.png", ... if present in the folder
QString findCover(const QString &folder)
{
    const QStringList covers = QDir(folder).entryList(QStringList() << QStringLiteral("cover.*"), QDir::Files);
    return covers.isEmpty() ? QString() : covers.first();
}

// "name.mp3" -> "name (2).mp3"
QString numbered(const QString &fileName, int number)
{
    const int dot = fileName.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0) {
        return QStringLiteral("%1 (%2)").arg(fileName).arg(number);
    }
    return QStringLiteral("%1 (%2)%3").arg(fileName.left(dot)).arg(number).arg(fileName.mid(dot));
}

bool moveFile(const QString &from, const QString &to)
{
    if (LocalFolders::isProtected(to)) {
        return false;       // (478) nothing is put into a folder of the user
    }
    if (LocalFolders::renameFile(from, to)) {
        return true;
    }
    // Different file systems (e.g. internal storage -> SD card)
    if (QFile::copy(from, to)) {
        LocalFolders::removeFile(from);
        return true;
    }
    return false;
}

} // namespace

Archiver::Archiver(Database *database, FeedUpdater *updater, DownloadManager *downloads, QObject *parent)
    : QObject(parent)
    , m_database(database)
    , m_updater(updater)
    , m_downloads(downloads)
    , m_network(new QNetworkAccessManager(this))
{
    NetworkAccess::keepAccessible(m_network);
}

QString Archiver::folderFor(qint64 podcastId) const
{
    const PodcastRow podcast = m_database->podcast(podcastId);
    if (!podcast.id || podcast.archiveFolder.isEmpty() || m_root.isEmpty()) {
        return QString();
    }
    return QDir(m_root).absoluteFilePath(podcast.archiveFolder);
}

// --- Archive ----------------------------------------------------------------

// The folder name is chosen once and kept, even if the title changes
// (416) `root`: where the folder will be (the archive or the Music root)
QString Archiver::chooseFolderName(const PodcastRow &podcast, const QString &root) const
{
    QString folderName = FileNames::safe(podcast.title, 80);
    if (m_database->isArchiveFolderUsed(folderName, podcast.id)) {
        folderName += QStringLiteral(" (%1)").arg(podcast.id);
    }
    // (210) Music is shared: a folder of that name from another app (no
    // episodes.json of Sailcast's archive in it) is not used
    if (foreignFolder(root, folderName)) {
        folderName += QStringLiteral(" (Sailcast)");
    }
    return folderName;
}

bool Archiver::foreignFolder(const QString &root, const QString &name)
{
    if (root.isEmpty() || name.isEmpty()) {
        return false;
    }
    const QString existing = QDir(root).absoluteFilePath(name);
    return QDir(existing).exists() && !QFile::exists(existing + QLatin1Char('/') + QLatin1String(MetadataFile));
}

bool Archiver::separateRoots() const
{
    return !m_musicRoot.isEmpty() && !m_root.isEmpty()
            && QDir::cleanPath(m_musicRoot) != QDir::cleanPath(m_root);
}

QString Archiver::folderNameFor(const PodcastRow &podcast) const
{
    // (416) With an own archive folder: the name of the Music folder (only
    // looked at). (416b) The name once used stays first (the folder that made
    // the choice may be gone later, e.g. removed when empty); else the archive
    // name, unless a folder of that name in the Music root is not Sailcast's
    // (then chosen there, as a first download would)
    if (separateRoots()) {
        const QString stored = m_database->setting(QStringLiteral("podcast.%1.musicFolder").arg(podcast.id));
        if (!stored.isEmpty()) {
            return stored;
        }
        if (!podcast.archiveFolder.isEmpty()) {
            return foreignFolder(musicRoot(), podcast.archiveFolder)
                    ? chooseFolderName(podcast, musicRoot()) : podcast.archiveFolder;
        }
        return chooseFolderName(podcast, musicRoot());
    }
    return cardFolderNameFor(podcast);
}

QString Archiver::archiveFolderNameFor(const PodcastRow &podcast) const
{
    if (!podcast.archiveFolder.isEmpty()) {
        return podcast.archiveFolder;
    }
    const QString kept = m_database->setting(QStringLiteral("podcast.%1.musicFolder").arg(podcast.id));
    return kept.isEmpty() ? chooseFolderName(podcast, m_root) : kept;
}

QString Archiver::cardFolderNameFor(const PodcastRow &podcast) const
{
    if (!podcast.archiveFolder.isEmpty()) {
        return podcast.archiveFolder;
    }
    const QString stored = m_database->setting(QStringLiteral("podcast.%1.musicFolder").arg(podcast.id));
    return stored.isEmpty() ? chooseFolderName(podcast, separateRoots() ? musicRoot() : m_root) : stored;
}

QString Archiver::ensureFolderName(const PodcastRow &podcast)
{
    QString folderName = podcast.archiveFolder;
    if (folderName.isEmpty()) {
        // (289) The name a "Download in Music" already uses stays
        // (416, review) also with an own archive folder: the archive name
        // is the name of the folder on the memory card
        folderName = m_database->setting(QStringLiteral("podcast.%1.musicFolder").arg(podcast.id));
        if (folderName.isEmpty()) {
            folderName = chooseFolderName(podcast, m_root);
        }
        m_database->setArchiveFolder(podcast.id, folderName);
    }
    return folderName;
}

// (289) The folder of "Downloads in Music": the name is kept in a setting of
// its own - the podcast is not an archive then (no episodes.json, no "Archive
// folder" line, not offered for import)
// (416, Thomas 5 Dec; review) With an own archive folder the Music folder is
// apart: the same name as before (archive name, else the kept one), only a
// folder of another app in the Music root makes it choose there
QString Archiver::musicFolderName(const PodcastRow &podcast)
{
    if (!separateRoots()) {
        return cardFolderName(podcast);
    }
    // (416b, device test 5 Dec) Saved at the first use, as the card folder is:
    // the name does not change with the folders around it. The card name is
    // not touched (archive name first, see cardFolderName)
    const QString key = QStringLiteral("podcast.%1.musicFolder").arg(podcast.id);
    QString folderName = m_database->setting(key);
    if (folderName.isEmpty()) {
        folderName = folderNameFor(podcast);
        m_database->setSetting(key, folderName);
    }
    return folderName;
}

// (380, 416 review) The folder name on the memory card: exactly the rule
// before 416 (archive name, else kept, else chosen and kept) - the card
// folder of a podcast never changes with the archive setting
QString Archiver::cardFolderName(const PodcastRow &podcast)
{
    if (!podcast.archiveFolder.isEmpty()) {
        return podcast.archiveFolder;
    }
    const QString key = QStringLiteral("podcast.%1.musicFolder").arg(podcast.id);
    QString folderName = m_database->setting(key);
    if (folderName.isEmpty()) {
        folderName = chooseFolderName(podcast, separateRoots() ? musicRoot() : m_root);
        m_database->setSetting(key, folderName);
    }
    return folderName;
}

bool Archiver::makeFolder(const QString &folder, QString *error) const
{
    // (380) Through the download manager: on a memory card only when it is
    // there; without one (CLI import) as before
    if (m_downloads) {
        return m_downloads->makeFolder(folder, error);
    }
    if (QDir().mkpath(folder)) {
        return true;
    }
    if (error) {
        *error = QStringLiteral("Cannot create the folder %1").arg(folder);
    }
    return false;
}

QString Archiver::rootFor(const EpisodeRow &e) const
{
    return !m_videoRoot.isEmpty() && e.mimeType.startsWith(QLatin1String("video/")) ? m_videoRoot : m_root;
}

QString Archiver::musicRootFor(const EpisodeRow &e) const
{
    return !m_videoRoot.isEmpty() && e.mimeType.startsWith(QLatin1String("video/")) ? m_videoRoot : musicRoot();
}

QString Archiver::musicTarget(qint64 episodeId)
{
    if (musicRoot().isEmpty()) {
        return QString();
    }
    const EpisodeRow e = m_database->episode(episodeId);
    const PodcastRow podcast = m_database->podcast(e.podcastId);
    if (!e.id || !podcast.id) {
        return QString();
    }
    const QString folder = QDir(musicRootFor(e)).absoluteFilePath(musicFolderName(podcast));     // (416)
    const QString target = folder + QLatin1Char('/') + FileNames::forEpisode(e);
    return QFile::exists(target) ? QString() : target;
}

QString Archiver::musicPath(qint64 episodeId)
{
    if (musicRoot().isEmpty()) {
        return QString();
    }
    const EpisodeRow e = m_database->episode(episodeId);
    const PodcastRow podcast = m_database->podcast(e.podcastId);
    if (!e.id || !podcast.id) {
        return QString();
    }
    return QDir(musicRootFor(e)).absoluteFilePath(musicFolderName(podcast)) + QLatin1Char('/') + FileNames::forEpisode(e);     // (416)
}

bool Archiver::relocate(qint64 episodeId, const QString &target)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !e.downloaded || target.isEmpty() || QFile::exists(target)
            || !QFile::exists(e.downloadPath)) {
        return false;
    }
    const QFileInfo info(target);
    // (380) On a memory card only when it is there (DownloadManager::makeFolder)
    if (!makeFolder(info.absolutePath()) || !moveFile(e.downloadPath, target)) {
        return false;
    }
    m_database->setDownloaded(e.id, info.absoluteFilePath());
    // The podcast's old folder, when nothing is left in it
    LocalFolders::removeDir(QFileInfo(e.downloadPath).absolutePath());
    return true;
}

QString Archiver::keepEpisode(qint64 episodeId, QString *error)
{
    const auto failWith = [error](const QString &text) {
        if (error) {
            *error = text;
        }
        return QString();
    };
    if (m_root.isEmpty()) {
        return failWith(QStringLiteral("No archive folder set"));
    }
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !e.downloaded || !QFile::exists(e.downloadPath)) {
        return failWith(QStringLiteral("The episode is not downloaded"));
    }
    const PodcastRow podcast = m_database->podcast(e.podcastId);
    if (!podcast.id) {
        return failWith(QStringLiteral("Podcast not found"));
    }
    const QString folder = QDir(rootFor(e)).absoluteFilePath(ensureFolderName(podcast));
    QString folderError;
    if (!makeFolder(folder, &folderError)) {    // (380)
        return failWith(folderError);
    }
    QString name = e.archiveFile;
    if (name.isEmpty()) {
        // A name not used by another episode of this podcast or a file there
        QSet<QString> used;
        const QList<EpisodeRow> episodes = m_database->episodes(e.podcastId);
        for (int i = 0; i < episodes.size(); ++i) {
            if (!episodes.at(i).archiveFile.isEmpty()) {
                used.insert(episodes.at(i).archiveFile.toLower());
            }
        }
        const QString base = FileNames::forEpisode(e);
        name = base;
        for (int n = 2; used.contains(name.toLower())
                        || QFile::exists(folder + QLatin1Char('/') + name); ++n) {
            name = numbered(base, n);
        }
        m_database->setArchiveFile(e.id, name);
    }
    const QString target = folder + QLatin1Char('/') + name;
    if (QFileInfo(target).absoluteFilePath() != QFileInfo(e.downloadPath).absoluteFilePath()) {
        // An older or broken copy of the same episode is replaced - but only
        // when the new one arrived (320, code review: before it was deleted
        // first; a failing move left neither)
        const QString old = target + QStringLiteral(".old");
        const bool hadOld = QFile::exists(target);
        if (hadOld) {
            LocalFolders::removeFile(old);
            LocalFolders::renameFile(target, old);
        }
        if (!moveFile(e.downloadPath, target)) {
            if (hadOld) {
                LocalFolders::removeFile(target);
                LocalFolders::renameFile(old, target);
            }
            return failWith(QStringLiteral("Cannot move the file to %1").arg(target));
        }
        if (hadOld) {
            LocalFolders::removeFile(old);
        }
    }
    m_database->setDownloaded(e.id, target);
    writeMetadata(e.podcastId);
    return target;
}

void Archiver::archive(qint64 podcastId)
{
    if (isRunning()) {
        emit failed(QStringLiteral("An archive is already running"));
        return;
    }
    if (m_root.isEmpty()) {
        emit failed(QStringLiteral("No archive folder set"));
        return;
    }
    const PodcastRow podcast = m_database->podcast(podcastId);
    if (!podcast.id) {
        emit failed(QStringLiteral("No podcast with id %1").arg(podcastId));
        return;
    }

    const QString folderName = ensureFolderName(podcast);

    m_podcastId = podcastId;
    m_result = ArchiveResult();
    m_step = 1;
    m_total = 0;
    m_failedCount = 0;
    m_pending.clear();
    m_result.folder = QDir(m_root).absoluteFilePath(folderName);
    QString folderError;
    if (!makeFolder(m_result.folder, &folderError)) {     // (380)
        const QString error = folderError;
        m_podcastId = 0;
        emit failed(error);
        return;
    }

    if (!m_updater) {
        saveCover();
        return;
    }
    emit progress(QStringLiteral("Updating the feed"));
    emit advanced();
    m_connections << connect(m_updater, &FeedUpdater::feedData, this,
                             [this](qint64 id, const QByteArray &xml) {
        if (id != m_podcastId) {
            return;
        }
        QSaveFile file(m_result.folder + QLatin1Char('/') + QLatin1String(FeedFile));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(xml);
            m_result.feedSaved = file.commit();
        }
    });
    const auto feedDone = [this](qint64 id) {
        if (id != m_podcastId) {
            return;
        }
        for (int i = 0; i < m_connections.size(); ++i) {
            disconnect(m_connections.at(i));
        }
        m_connections.clear();
        saveCover();
    };
    m_connections << connect(m_updater, &FeedUpdater::podcastUpdated, this,
                             [feedDone](qint64 id, int) { feedDone(id); });
    m_connections << connect(m_updater, &FeedUpdater::podcastFailed, this,
                             [feedDone](qint64 id, const QString &) { feedDone(id); });
    m_updater->updatePodcast(podcastId, true);
}

void Archiver::saveCover()
{
    const PodcastRow podcast = m_database->podcast(m_podcastId);
    if (podcast.coverUrl.isEmpty()) {
        archiveEpisodes();
        return;
    }
    m_step = 2;
    emit progress(QStringLiteral("Saving the cover"));
    emit advanced();
    QNetworkRequest request{QUrl(podcast.coverUrl)};
    request.setRawHeader("User-Agent", NetworkAccess::userAgent());
    request.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
    QNetworkReply *reply = m_network->get(request);
    QTimer::singleShot(60000, reply, SLOT(abort()));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        if (reply->error() == QNetworkReply::NoError && !data.isEmpty()) {
            const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
            QString suffix = QStringLiteral("jpg");
            if (type.contains(QLatin1String("png"))) {
                suffix = QStringLiteral("png");
            } else if (type.contains(QLatin1String("webp"))) {
                suffix = QStringLiteral("webp");
            }
            // (375) Only Sailcast's own archive cover is replaced (SHA-256
            // recorded when it was written); a cover of the user - also one
            // from before 375, when nothing was recorded - stays
            const QString recordKey = QStringLiteral("archiveCover:") + QDir::cleanPath(m_result.folder);
            const QString record = m_database->setting(recordKey);
            const QString old = findCover(m_result.folder);
            const QString oldPath = m_result.folder + QLatin1Char('/') + old;
            const QByteArray oldSha = old.isEmpty() ? QByteArray() : FolderExtras::fileSha256Hex(oldPath);
            const bool oldOwn = !old.isEmpty() && !record.isEmpty() && !oldSha.isEmpty()
                    && record == QString::fromLatin1(oldSha);
            const QStringList others = FolderExtras::coverFiles(m_result.folder);
            bool foreign = !old.isEmpty() && !oldOwn;
            for (int i = 0; i < others.size() && !foreign; ++i) {
                if (others.at(i) != old && !(others.at(i) == QLatin1String("folder.jpg")
                                             && FolderExtras::isOwnCover(m_database, m_result.folder))) {
                    foreign = true;
                }
            }
            if (!foreign) {
                // Written first, the old own one removed only afterwards (a
                // failed write leaves the folder with its cover)
                const QString newName = QStringLiteral("cover.") + suffix;
                if (m_database->setSetting(recordKey, QString::fromLatin1(FolderExtras::sha256Hex(data)))) {
                    QSaveFile file(m_result.folder + QLatin1Char('/') + newName);
                    if (file.open(QIODevice::WriteOnly)) {
                        file.write(data);
                        m_result.coverSaved = file.commit();
                    }
                    if (!m_result.coverSaved) {
                        m_database->setSetting(recordKey, record);
                    } else if (oldOwn && old != newName) {
                        LocalFolders::removeFile(oldPath);
                    }
                }
            } else {
                qInfo("Archive: the folder has a cover of its own - kept");
            }
        }
        archiveEpisodes();
    });
}

void Archiver::archiveEpisodes()
{
    QList<EpisodeRow> episodes = m_database->episodes(m_podcastId);
    std::reverse(episodes.begin(), episodes.end());     // oldest first
    m_result.episodes = episodes.size();

    // File names already taken in this folder (lower case: case-insensitive
    // file systems)
    QSet<QString> used;
    for (int i = 0; i < episodes.size(); ++i) {
        if (!episodes.at(i).archiveFile.isEmpty()) {
            used.insert(episodes.at(i).archiveFile.toLower());
        }
    }

    QList<qint64> toDownload;
    QList<QString> targets;
    m_step = 3;
    m_total = 0;
    for (int i = 0; i < episodes.size(); ++i) {
        if (!episodes.at(i).url.isEmpty()) {
            ++m_total;
        }
    }
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        if (e.url.isEmpty()) {
            continue;
        }
        QString name = e.archiveFile;
        if (name.isEmpty()) {
            const QString base = FileNames::forEpisode(e);
            name = base;
            for (int n = 2; used.contains(name.toLower()); ++n) {
                name = numbered(base, n);
            }
            used.insert(name.toLower());
            m_database->setArchiveFile(e.id, name);
        }
        // (289) A video lies in the Videos folder, not in Music; the episode
        // playing stays where it is (its file is in use)
        const QString target = QDir(rootFor(e)).absoluteFilePath(QFileInfo(m_result.folder).fileName())
                + QLatin1Char('/') + name;
        const QFileInfo info(target);
        if (e.id == m_currentEpisode && e.downloaded && e.downloadPath != target) {
            ++m_result.present;
            continue;
        }

        if (info.exists() && info.size() > 0 && !QFile::exists(target + QStringLiteral(".part"))) {
            if (!e.downloaded || e.downloadPath != target) {
                const QString previous = e.downloaded ? e.downloadPath : QString();
                if (keepAppCopy(previous, target, m_downloadDirectory)) {
                    ++m_result.present;
                    continue;
                }
                m_database->setDownloaded(e.id, target);
                // (348, review "Downloads 13") The app's copy is the same
                // file: gone, instead of an orphan nobody sees
                removeDuplicate(previous, target, m_downloadDirectory);
            }
            ++m_result.present;
        } else if (e.downloaded && e.downloadPath != target && QFile::exists(e.downloadPath)
                   // (333, code review) the Videos folder of the podcast may not exist yet
                   && makeFolder(info.absolutePath())     // (380)
                   && moveFile(e.downloadPath, target)) {
            m_database->setDownloaded(e.id, target);
            ++m_result.moved;
        } else {
            toDownload.append(e.id);
            targets.append(target);
        }
    }

    if (toDownload.isEmpty() || !m_downloads) {
        finish();
        return;
    }

    emit progress(QStringLiteral("Downloading %1 episodes").arg(toDownload.size()));
    emit advanced();
    const auto checkDone = [this]() {
        if (m_pending.isEmpty()) {
            for (int i = 0; i < m_connections.size(); ++i) {
                disconnect(m_connections.at(i));
            }
            m_connections.clear();
            finish();
        }
    };
    m_connections << connect(m_downloads, &DownloadManager::downloaded, this,
                             [this, checkDone](qint64 id, const QString &) {
        if (m_pending.remove(id)) {
            ++m_result.downloaded;
            emit advanced();
            checkDone();
        }
    });
    m_connections << connect(m_downloads, &DownloadManager::failed, this,
                             [this, checkDone](qint64 id, const QString &error) {
        if (m_pending.remove(id)) {
            const EpisodeRow e = m_database->episode(id);
            m_result.failures.append(QStringLiteral("%1: %2").arg(e.title, error));
            ++m_failedCount;
            emit advanced();
            checkDone();
        }
    });
    for (int i = 0; i < toDownload.size(); ++i) {
        m_pending.insert(toDownload.at(i));
        m_downloads->download(toDownload.at(i), targets.at(i), true);     // (448) the name set above stays
    }
}

void Archiver::finish()
{
    m_step = 4;
    emit advanced();
    emit progress(QStringLiteral("Writing %1").arg(QLatin1String(MetadataFile)));
    QString error;
    if (!writeMetadata(m_podcastId, &error)) {
        m_result.failures.append(error);
    }
    m_podcastId = 0;
    emit finished(m_result);
}

// --- Metadata ---------------------------------------------------------------

bool Archiver::writeMetadata(qint64 podcastId, QString *error)
{
    const PodcastRow podcast = m_database->podcast(podcastId);
    const QString folder = folderFor(podcastId);
    // (378) Also when the folder is not there (card or drive out): the same
    // message, so the app logs it once and writes it again later; checked
    // before the episodes are read (a large archive on the UI thread)
    if (folder.isEmpty() || !QFileInfo(folder).isDir()) {
        if (error) {
            *error = QStringLiteral("The podcast has no archive folder");
        }
        return false;
    }

    QJsonObject p;
    p.insert(QStringLiteral("title"), podcast.title);
    p.insert(QStringLiteral("url"), podcast.url);
    p.insert(QStringLiteral("link"), podcast.link);
    p.insert(QStringLiteral("author"), podcast.author);
    p.insert(QStringLiteral("description"), podcast.description);
    p.insert(QStringLiteral("cover_url"), podcast.coverUrl);
    p.insert(QStringLiteral("cover"), findCover(folder));
    p.insert(QStringLiteral("archived"), podcast.archived);

    QJsonArray list;
    const QString videoFolder = m_videoRoot.isEmpty() ? QString()
            : m_videoRoot + QLatin1Char('/') + QFileInfo(folder).fileName();
    QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    std::reverse(episodes.begin(), episodes.end());
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        QJsonObject o;
        o.insert(QStringLiteral("guid"), e.guid);
        o.insert(QStringLiteral("title"), e.title);
        o.insert(QStringLiteral("published"), isoTime(e.published));
        o.insert(QStringLiteral("duration"), e.duration);
        o.insert(QStringLiteral("url"), e.url);
        o.insert(QStringLiteral("mime_type"), e.mimeType);
        o.insert(QStringLiteral("file_size"), static_cast<double>(e.fileSize));
        // (334, code review Downloads 10) Videos lie in the same folder name
        // under the Videos root (rootFor): look there, too
        const bool present = !e.archiveFile.isEmpty()
                && (QFile::exists(folder + QLatin1Char('/') + e.archiveFile)
                    || (!videoFolder.isEmpty() && QFile::exists(videoFolder + QLatin1Char('/') + e.archiveFile)));
        o.insert(QStringLiteral("file"), present ? e.archiveFile : QString());
        o.insert(QStringLiteral("link"), e.link);
        o.insert(QStringLiteral("image_url"), e.imageUrl);
        o.insert(QStringLiteral("chapters_url"), e.chaptersUrl);
        const QList<TranscriptOffer> transcripts = m_database->transcriptOffers(e.id);      // (467)
        if (!transcripts.isEmpty()) {
            o.insert(QStringLiteral("transcripts"), Transcript::offersToArray(transcripts));
        }
        o.insert(QStringLiteral("description"), m_database->episodeDescription(e.id, false));
        o.insert(QStringLiteral("description_html"), m_database->episodeDescription(e.id, true));
        // (1.7) Chapters from the show notes are not exported: a restored library parses them again
        if (e.chapterCount > 0 && !e.chaptersFromNotes) {
            QJsonArray chapters;
            const QList<ParsedChapter> list = m_database->chapters(e.id);
            for (int c = 0; c < list.size(); ++c) {
                QJsonObject chapter;
                chapter.insert(QStringLiteral("start"), list.at(c).startMs / 1000.0);
                chapter.insert(QStringLiteral("title"), list.at(c).title);
                if (!list.at(c).href.isEmpty()) {
                    chapter.insert(QStringLiteral("href"), list.at(c).href);
                }
                if (!list.at(c).image.isEmpty()) {
                    chapter.insert(QStringLiteral("image"), list.at(c).image);
                }
                chapters.append(chapter);
            }
            o.insert(QStringLiteral("chapters"), chapters);
        }
        o.insert(QStringLiteral("played"), e.played);
        o.insert(QStringLiteral("position"), e.position);
        o.insert(QStringLiteral("position_updated"), static_cast<double>(e.positionUpdated));
        o.insert(QStringLiteral("last_played"), static_cast<double>(e.lastPlayed));
        // Bookmarks (49): position, note, created - only if there are any
        const QList<BookmarkRow> bookmarks = m_database->bookmarks(e.id, true);    // (412) whole notes
        if (!bookmarks.isEmpty()) {
            QJsonArray marks;
            for (int b = 0; b < bookmarks.size(); ++b) {
                QJsonObject mark;
                mark.insert(QStringLiteral("position"), bookmarks.at(b).position);
                mark.insert(QStringLiteral("note"), bookmarks.at(b).note);
                mark.insert(QStringLiteral("title"), bookmarks.at(b).title);
                mark.insert(QStringLiteral("created"), static_cast<double>(bookmarks.at(b).created));
                marks.append(mark);
            }
            o.insert(QStringLiteral("bookmarks"), marks);
        }
        list.append(o);
    }

    QJsonObject root;
    root.insert(QStringLiteral("format"), QLatin1String(FormatName));
    root.insert(QStringLiteral("version"), FormatVersion);
    root.insert(QStringLiteral("written"), isoTime(Database::now()));
    root.insert(QStringLiteral("podcast"), p);
    root.insert(QStringLiteral("episodes"), list);

    QSaveFile file(folder + QLatin1Char('/') + QLatin1String(MetadataFile));
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

ArchiveImportResult Archiver::importFolder(const QString &folder)
{
    ArchiveImportResult result;
    const QString dir = QDir(folder).absolutePath();
    QFile file(dir + QLatin1Char('/') + QLatin1String(MetadataFile));
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("No %1 in %2").arg(QLatin1String(MetadataFile), dir);
        return result;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(QStringLiteral("format")).toString() != QLatin1String(FormatName)) {
        result.error = QStringLiteral("%1 is not a Sailcast archive").arg(file.fileName());
        return result;
    }
    if (root.value(QStringLiteral("version")).toInt() > FormatVersion) {
        result.error = QStringLiteral("The archive is from a newer Sailcast (format %1)")
                .arg(root.value(QStringLiteral("version")).toInt());
        return result;
    }
    const QJsonObject p = root.value(QStringLiteral("podcast")).toObject();
    const QString url = p.value(QStringLiteral("url")).toString();
    if (url.isEmpty()) {
        result.error = QStringLiteral("The archive has no feed URL");
        return result;
    }

    // A provisional one (147) becomes a subscription in addPodcast
    qint64 podcastId = m_database->findSubscribed(url);
    if (podcastId < 0) {
        podcastId = m_database->addPodcast(url, p.value(QStringLiteral("title")).toString());
        if (podcastId < 0) {
            result.error = m_database->lastError();
            return result;
        }
        result.podcastAdded = true;
    }
    result.podcastId = podcastId;
    m_database->setPodcastMetadata(podcastId, p.value(QStringLiteral("title")).toString(),
                                   p.value(QStringLiteral("link")).toString(),
                                   p.value(QStringLiteral("description")).toString(),
                                   p.value(QStringLiteral("author")).toString(),
                                   p.value(QStringLiteral("cover_url")).toString());
    m_database->setArchiveFolder(podcastId, QDir(dir).dirName());
    if (p.value(QStringLiteral("archived")).toBool()) {
        m_database->setArchived(podcastId, true);
    }

    // The episodes go through the same code as a feed update
    ParsedFeed feed;
    feed.title = p.value(QStringLiteral("title")).toString();
    feed.link = p.value(QStringLiteral("link")).toString();
    feed.description = p.value(QStringLiteral("description")).toString();
    feed.author = p.value(QStringLiteral("author")).toString();
    feed.coverUrl = p.value(QStringLiteral("cover_url")).toString();
    const QJsonArray list = root.value(QStringLiteral("episodes")).toArray();
    for (int i = 0; i < list.size(); ++i) {
        const QJsonObject o = list.at(i).toObject();
        ParsedEpisode e;
        e.guid = o.value(QStringLiteral("guid")).toString();
        e.url = o.value(QStringLiteral("url")).toString();
        if (e.guid.isEmpty()) {
            e.guid = e.url;
        }
        if (e.guid.isEmpty()) {
            continue;
        }
        e.title = o.value(QStringLiteral("title")).toString();
        e.description = o.value(QStringLiteral("description")).toString();
        e.descriptionHtml = o.value(QStringLiteral("description_html")).toString();
        e.link = o.value(QStringLiteral("link")).toString();
        e.mimeType = o.value(QStringLiteral("mime_type")).toString();
        e.fileSize = static_cast<qint64>(o.value(QStringLiteral("file_size")).toDouble());
        e.published = SyncEngine::parseTimestamp(o.value(QStringLiteral("published")).toString());
        e.duration = o.value(QStringLiteral("duration")).toInt();
        e.imageUrl = o.value(QStringLiteral("image_url")).toString();
        e.chaptersUrl = o.value(QStringLiteral("chapters_url")).toString();
        e.transcripts = Transcript::offersFromArray(o.value(QStringLiteral("transcripts")).toArray());  // (467)
        const QJsonArray chapters = o.value(QStringLiteral("chapters")).toArray();
        for (int c = 0; c < chapters.size(); ++c) {
            const QJsonObject chapter = chapters.at(c).toObject();
            ParsedChapter pc;
            pc.startMs = static_cast<qint64>(chapter.value(QStringLiteral("start")).toDouble() * 1000.0 + 0.5);
            pc.title = chapter.value(QStringLiteral("title")).toString();
            pc.href = chapter.value(QStringLiteral("href")).toString();
            pc.image = chapter.value(QStringLiteral("image")).toString();
            e.chapters.append(pc);
        }
        feed.episodes.append(e);
    }
    const int added = m_database->applyFeed(podcastId, feed, QString(), QString());
    if (added < 0) {
        result.error = m_database->lastError();
        return result;
    }
    result.episodesAdded = added;

    // Files and listening states
    for (int i = 0; i < list.size(); ++i) {
        const QJsonObject o = list.at(i).toObject();
        QString guid = o.value(QStringLiteral("guid")).toString();
        if (guid.isEmpty()) {
            guid = o.value(QStringLiteral("url")).toString();
        }
        const qint64 episodeId = m_database->findEpisodeByGuid(podcastId, guid);
        if (episodeId < 0) {
            continue;
        }
        QString fileName = o.value(QStringLiteral("file")).toString();
        // (413, code review) A plain file name only: an episodes.json from
        // somewhere else must not point the episode at files outside the folder
        if (fileName.contains(QLatin1Char('/')) || fileName.contains(QLatin1Char('\\')) || fileName == QLatin1String("..")
                || fileName == QLatin1String(".")) {
            fileName.clear();
        }
        // (334) A video may lie in the folder of the same name under the Videos root
        QString fileDir = dir;
        if (!fileName.isEmpty() && !QFile::exists(dir + QLatin1Char('/') + fileName) && !m_videoRoot.isEmpty()) {
            fileDir = m_videoRoot + QLatin1Char('/') + QFileInfo(dir).fileName();
        }
        if (!fileName.isEmpty() && QFile::exists(fileDir + QLatin1Char('/') + fileName)) {
            const EpisodeRow before = m_database->episode(episodeId);
            const QString target = fileDir + QLatin1Char('/') + fileName;
            m_database->setArchiveFile(episodeId, fileName);
            // (399b) The episode playing keeps its file (in use); a smaller
            // archive copy does not replace the app's copy
            const bool keepOld = before.downloaded && QFile::exists(before.downloadPath)
                    && (episodeId == m_currentEpisode || keepAppCopy(before.downloadPath, target, m_downloadDirectory));
            if (!keepOld) {
                m_database->setDownloaded(episodeId, target);
                // (348, review "Downloads 13")
                if (before.downloaded) {
                    removeDuplicate(before.downloadPath, target, m_downloadDirectory);
                }
            }
            ++result.filesFound;
        }
        const qint64 updated = static_cast<qint64>(o.value(QStringLiteral("position_updated")).toDouble());
        if (updated > 0 && m_database->mergeListeningState(
                    episodeId, o.value(QStringLiteral("played")).toBool(),
                    o.value(QStringLiteral("position")).toInt(), updated,
                    static_cast<qint64>(o.value(QStringLiteral("last_played")).toDouble()))) {
            ++result.statesTaken;
        }
        // Bookmarks (49): added unless there is one at the same position
        const QJsonArray marks = o.value(QStringLiteral("bookmarks")).toArray();
        if (!marks.isEmpty()) {
            const QList<BookmarkRow> existing = m_database->bookmarks(episodeId);
            for (int b = 0; b < marks.size(); ++b) {
                const QJsonObject mark = marks.at(b).toObject();
                const int position = mark.value(QStringLiteral("position")).toInt();
                bool known = false;
                for (int k = 0; k < existing.size(); ++k) {
                    if (existing.at(k).position == position) {
                        known = true;
                    }
                }
                if (!known) {
                    const qint64 id = m_database->addBookmark(episodeId, position,
                            static_cast<qint64>(mark.value(QStringLiteral("created")).toDouble()));
                    const QString note = mark.value(QStringLiteral("note")).toString();
                    if (id > 0 && !note.isEmpty()) {
                        m_database->setBookmarkNote(id, note);
                    }
                    const QString title = mark.value(QStringLiteral("title")).toString();
                    if (id > 0 && !title.isEmpty()) {
                        m_database->setBookmarkTitle(id, title);
                    }
                }
            }
        }
    }
    result.ok = true;
    return result;
}

// --- Playback sources -------------------------------------------------------

QList<PlaybackSource> Archiver::playbackSources(Database *database, qint64 episodeId,
                                               const std::function<int(const EpisodeRow &)> &localFile)
{
    QList<PlaybackSource> sources;
    const EpisodeRow e = database->episode(episodeId);
    if (!e.id) {
        return sources;
    }
    const int fileState = (e.downloaded && localFile) ? localFile(e) : -1;
    if (e.downloaded && (fileState == 1 || (fileState < 0 && QFile::exists(e.downloadPath)))) {
        PlaybackSource local;
        local.kind = PlaybackSource::LocalFile;
        local.url = QUrl::fromLocalFile(e.downloadPath);
        sources.append(local);
    }
    if (!e.url.isEmpty()) {
        PlaybackSource original;
        original.kind = PlaybackSource::Original;
        original.url = QUrl(e.url);
        sources.append(original);
    }
    QString base = database->setting(QStringLiteral("archive.url")).trimmed();
    const PodcastRow podcast = database->podcast(e.podcastId);
    if (!base.isEmpty() && !podcast.archiveFolder.isEmpty() && !e.archiveFile.isEmpty()) {
        if (!base.endsWith(QLatin1Char('/'))) {
            base += QLatin1Char('/');
        }
        PlaybackSource archive;
        archive.kind = PlaybackSource::CloudArchive;
        archive.url = QUrl::fromEncoded(base.toUtf8()
                                        + QUrl::toPercentEncoding(podcast.archiveFolder) + '/'
                                        + QUrl::toPercentEncoding(e.archiveFile));
        sources.append(archive);
    }
    return sources;
}
