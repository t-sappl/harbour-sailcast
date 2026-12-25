// SPDX-License-Identifier: GPL-3.0-or-later
#include "folderextras.h"
#include "localfolders.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRunnable>
#include <QSaveFile>
#include <QTimer>

#include <algorithm>

#include "database.h"
#include "filenames.h"
#include "netutil.h"
#include "transcriptcopies.h"

namespace {

const char *const Marker = "# Sailcast";
const char *const CoverName = "folder.jpg";

QString coverKey(const QString &folder)
{
    return QStringLiteral("folderCover:") + QDir::cleanPath(folder);
}

QString playlistKey(const QString &folder)
{
    return QStringLiteral("folderPlaylist:") + QDir::cleanPath(folder);
}

QString archiveCoverKey(const QString &folder)
{
    return QStringLiteral("archiveCover:") + QDir::cleanPath(folder);
}

// A cover from the network: more is not a cover (and would be decoded whole)
const qint64 MaxCoverBytes = 15 * 1024 * 1024;

bool inside(const QString &path, const QString &folder)
{
    if (folder.isEmpty()) {
        return false;
    }
    const QString f = QDir::cleanPath(QDir(folder).absolutePath());
    const QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    return p == f || p.startsWith(f + QLatin1Char('/'));
}

// One line of a playlist: no line breaks inside
QString oneLine(const QString &text)
{
    QString result = text;
    result.replace(QLatin1Char('\r'), QLatin1Char(' '));
    result.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return result.simplified();
}

class ScaleJob : public QRunnable
{
public:
    ScaleJob(FolderExtras *target, const FolderExtras::CoverScaler &scaler, qint64 podcastId,
             const QString &folder, const QString &url, const QByteArray &data)
        : m_target(target), m_scaler(scaler), m_podcastId(podcastId), m_folder(folder), m_url(url), m_data(data) {}
    void run() override
    {
        const QByteArray jpeg = m_scaler ? m_scaler(m_data) : QByteArray();
        if (m_target) {
            QMetaObject::invokeMethod(m_target.data(), "onScaled", Qt::QueuedConnection, Q_ARG(int, int(m_podcastId)),
                                      Q_ARG(QString, m_folder), Q_ARG(QString, m_url), Q_ARG(QByteArray, jpeg));
        }
    }
private:
    QPointer<FolderExtras> m_target;
    FolderExtras::CoverScaler m_scaler;
    qint64 m_podcastId;
    QString m_folder;
    QString m_url;
    QByteArray m_data;
};

} // namespace

FolderExtras::FolderExtras(Database *database, QObject *parent)
    : QObject(parent)
    , m_database(database)
    , m_network(new QNetworkAccessManager(this))
{
    NetworkAccess::keepAccessible(m_network);
    m_pool.setMaxThreadCount(1);
}

FolderExtras::~FolderExtras()
{
    m_pool.waitForDone();
}

bool FolderExtras::enabledFor(qint64 podcastId) const
{
    QString value = m_database->setting(QStringLiteral("podcast.%1.playlist").arg(podcastId));
    if (value.isEmpty()) {
        value = m_database->setting(QStringLiteral("folders.playlist"), QStringLiteral("1"));
    }
    return value == QLatin1String("1");
}

bool FolderExtras::isInternal(const QString &folder) const
{
    return inside(folder, m_downloadDirectory) || inside(folder, m_videoRoot);
}

QStringList FolderExtras::externalFolders(qint64 podcastId) const
{
    QStringList result;
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (e.mimeType.startsWith(QLatin1String("video/")) || e.downloadPath.isEmpty()) {
            continue;
        }
        const QString folder = QFileInfo(e.downloadPath).absolutePath();
        if (!result.contains(folder) && !isInternal(folder) && QFileInfo::exists(e.downloadPath)) {
            result.append(folder);
        }
    }
    return result;
}

QStringList FolderExtras::rememberedFolders(qint64 podcastId) const
{
    return m_database->setting(QStringLiteral("podcast.%1.extraFolders").arg(podcastId))
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
}

void FolderExtras::setRememberedFolders(qint64 podcastId, const QStringList &folders)
{
    const QString key = QStringLiteral("podcast.%1.extraFolders").arg(podcastId);
    const QString value = folders.join(QLatin1Char('\n'));
    if (m_database->setting(key) != value) {
        m_database->setSetting(key, value);
    }
}

QString FolderExtras::playlistName(const QString &folder)
{
    return FileNames::indexerSafe(QFileInfo(QDir::cleanPath(folder)).fileName()) + QStringLiteral(".m3u8");
}

QString FolderExtras::legacyPlaylistName(const QString &folder)
{
    return QFileInfo(QDir::cleanPath(folder)).fileName() + QStringLiteral(".m3u8");
}

bool FolderExtras::isOwnPlaylist(const Database *database, const QString &folder)
{
    return isOwnPlaylistNamed(database, folder, playlistName(folder));
}

bool FolderExtras::isOwnPlaylistNamed(const Database *database, const QString &folder, const QString &fileName)
{
    const QString path = QDir(folder).filePath(fileName);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    // Exactly our header (a BOM, another first line = not ours) ...
    if (file.readLine(64).trimmed() != "#EXTM3U" || file.readLine(64).trimmed() != Marker) {
        return false;
    }
    // ... and exactly what we wrote: edited by the user = theirs now
    file.seek(0);
    const QString sha = database->setting(playlistKey(folder));
    return !sha.isEmpty() && sha256Hex(file.readAll()) == sha.toLatin1();
}

QStringList FolderExtras::coverFiles(const QString &folder)
{
    // Name filters of QDir ignore the case (no QDir::CaseSensitive)
    const QStringList names = QDir(folder).entryList(QStringList() << QStringLiteral("folder.*")
                                                     << QStringLiteral("cover.*") << QStringLiteral("front.*")
                                                     << QStringLiteral("albumart*.*"), QDir::Files);
    static const QStringList images = QStringList() << QStringLiteral("jpg") << QStringLiteral("jpeg")
                                                    << QStringLiteral("png") << QStringLiteral("webp")
                                                    << QStringLiteral("gif") << QStringLiteral("bmp");
    QStringList result;
    for (int i = 0; i < names.size(); ++i) {
        if (images.contains(QFileInfo(names.at(i)).suffix().toLower())) {
            result.append(names.at(i));
        }
    }
    return result;
}

QByteArray FolderExtras::sha256Hex(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

QByteArray FolderExtras::fileSha256Hex(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        return QByteArray();
    }
    return hash.result().toHex();
}

bool FolderExtras::isOwnCover(const Database *database, const QString &folder)
{
    const QString path = QDir(folder).filePath(QLatin1String(CoverName));
    const QString sha = database->setting(coverKey(folder)).section(QLatin1Char('\t'), 0, 0);
    return !sha.isEmpty() && QFileInfo::exists(path) && fileSha256Hex(path) == sha.toLatin1();
}

bool FolderExtras::hasForeignCover(const Database *database, const QString &folder)
{
    const QStringList covers = coverFiles(folder);
    const bool archive = QFileInfo::exists(QDir(folder).filePath(QStringLiteral("episodes.json")));
    for (int i = 0; i < covers.size(); ++i) {
        const QString &name = covers.at(i);
        if (name == QLatin1String(CoverName) && isOwnCover(database, folder)) {
            continue;
        }
        // The archive's own cover (full size, for reading the folder in
        // again) - folder.jpg comes next to it (Thomas 20 Nov): its SHA-256
        // is recorded; without a record (archive from before 375) a cover.*
        // next to Sailcast's episodes.json counts as the archive's
        if (name.startsWith(QLatin1String("cover."), Qt::CaseSensitive)) {
            const QString record = database->setting(archiveCoverKey(folder));
            if (record.isEmpty() ? archive
                                 : fileSha256Hex(QDir(folder).filePath(name)) == record.toLatin1()) {
                continue;
            }
        }
        return true;
    }
    return false;
}

bool FolderExtras::isOwnExtra(const QString &folder, const QString &fileName) const
{
    if (fileName == playlistName(folder)) {
        return isOwnPlaylist(m_database, folder);
    }
    // (398e) A list of Sailcast with the name from before (# ' % & in it)
    if (fileName == legacyPlaylistName(folder)) {
        return isOwnPlaylistNamed(m_database, folder, fileName);
    }
    if (fileName == QLatin1String(CoverName)) {
        return isOwnCover(m_database, folder);
    }
    return TranscriptCopies::isLeftOver(m_database, QDir(folder).filePath(fileName));      // (478)
}

bool FolderExtras::removeOwnPlaylist(const QString &folder)
{
    // (398e) Also the list with the name from before, if it is ours
    const QString legacy = legacyPlaylistName(folder);
    bool legacyRemoved = false;
    if (legacy != playlistName(folder)) {
        const QString legacyPath = QDir(folder).filePath(legacy);
        if (QFileInfo::exists(legacyPath) && isOwnPlaylistNamed(m_database, folder, legacy)) {
            if (!LocalFolders::removeFile(legacyPath)) {
                return false;
            }
            legacyRemoved = true;
        }
    }
    const QString path = QDir(folder).filePath(playlistName(folder));
    if (!QFileInfo::exists(path) || !isOwnPlaylist(m_database, folder)) {
        if (legacyRemoved) {
            m_database->setSetting(playlistKey(folder), QString());     // the record went with the list
        }
        return true;
    }
    if (!LocalFolders::removeFile(path)) {
        return false;
    }
    m_database->setSetting(playlistKey(folder), QString());
    qInfo("Folders: playlist removed in \"%s\"", qPrintable(QFileInfo(folder).fileName()));
    return true;
}

bool FolderExtras::removeOwnCover(const QString &folder)
{
    const QString path = QDir(folder).filePath(QLatin1String(CoverName));
    if (QFileInfo::exists(path) && isOwnExtra(folder, QLatin1String(CoverName))) {
        if (!LocalFolders::removeFile(path)) {
            return false;
        }
        qInfo("Folders: cover removed in \"%s\"", qPrintable(QFileInfo(folder).fileName()));
    }
    // The record goes with it (or was stale: the file is not ours any more)
    if (!m_database->setting(coverKey(folder)).isEmpty()) {
        m_database->setSetting(coverKey(folder), QString());
    }
    return true;
}

bool FolderExtras::removeOwnExtras(const QString &folder)
{
    const bool playlist = removeOwnPlaylist(folder);
    const bool cover = removeOwnCover(folder);
    // (478) Transcripts beside audio files that are gone
    bool copies = true;
    const QStringList names = QDir(folder).entryList(QDir::Files | QDir::Hidden);
    for (int i = 0; i < names.size(); ++i) {
        const QString path = QDir(folder).filePath(names.at(i));
        if (!TranscriptCopies::removeLeftOver(m_database, path)) {
            copies = false;
        }
    }
    return playlist && cover && copies;
}

QList<qint64> FolderExtras::podcastIdsForUpdateAll() const
{
    // Only podcasts with downloads or with folders written to before (one
    // query each, not the podcast list with its sums)
    QSet<qint64> ids;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        ids.insert(downloads.at(i).podcastId);
    }
    const QHash<qint64, QString> remembered = m_database->podcastSettings(QStringLiteral("extraFolders"));
    for (QHash<qint64, QString>::const_iterator it = remembered.constBegin(); it != remembered.constEnd(); ++it) {
        if (!it.value().isEmpty()) {
            ids.insert(it.key());
        }
    }
    return ids.toList();
}

void FolderExtras::updateAll()
{
    const QList<qint64> ids = podcastIdsForUpdateAll();
    for (int i = 0; i < ids.size(); ++i) {
        update(ids.at(i));
    }
}

QSet<qint64> FolderExtras::otherPodcastsFolders(qint64 podcastId, const QString &folder) const
{
    QSet<qint64> result;
    const QHash<qint64, QString> remembered = m_database->podcastSettings(QStringLiteral("extraFolders"));
    for (QHash<qint64, QString>::const_iterator it = remembered.constBegin(); it != remembered.constEnd(); ++it) {
        if (it.key() != podcastId && it.value().split(QLatin1Char('\n')).contains(folder)) {
            result.insert(it.key());
        }
    }
    return result;
}

void FolderExtras::update(qint64 podcastId)
{
    if (beginUpdate(podcastId)) {
        while (updateStep()) {
        }
    }
}

void FolderExtras::finishUpdate()
{
    while (m_job.active) {
        updateStep();
    }
}

bool FolderExtras::beginUpdate(qint64 podcastId)
{
    // (408) Where the time goes (setting debug.timing): database, the files
    // of the episodes (one stat each - on a card), writing
    finishUpdate();
    QElapsedTimer clock;
    clock.start();
    const PodcastRow podcast = m_database->podcast(podcastId);
    if (!podcast.id) {
        return false;
    }
    Job job;
    job.podcastId = podcastId;
    job.enabled = enabledFor(podcastId);
    // The entries per folder, from the files that are there
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    job.episodes = int(downloads.size());
    job.dbMs = clock.restart();
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (e.mimeType.startsWith(QLatin1String("video/")) || e.downloadPath.isEmpty()) {
            continue;
        }
        const QFileInfo info(e.downloadPath);
        const QString folder = info.absolutePath();
        if (isInternal(folder) || !info.exists()) {
            continue;
        }
        Entry entry;
        entry.published = e.published;
        entry.id = e.id;
        entry.duration = e.duration;
        entry.title = e.title;
        entry.fileName = info.fileName();
        job.byFolder[folder].append(entry);
    }
    job.statMs = clock.restart();
    job.folders = rememberedFolders(podcastId);
    for (QHash<QString, QList<Entry> >::const_iterator it = job.byFolder.constBegin(); it != job.byFolder.constEnd();
         ++it) {
        if (!job.folders.contains(it.key())) {
            job.folders.append(it.key());
        }
    }
    job.active = true;
    m_job = job;
    return true;
}

bool FolderExtras::updateStep()
{
    if (!m_job.active) {
        return false;
    }
    QElapsedTimer clock;
    clock.start();
    if (m_job.next < m_job.folders.size()) {
        const QString folder = m_job.folders.at(m_job.next++);
        do {
            if (!QFileInfo(folder).isDir()) {
                // Gone, or on a card that is out: remembered, so that the
                // playlist is brought up to date when the card is back
                m_job.keep.append(folder);
                break;
            }
            // (review 375) A folder another podcast writes to (same folder name):
            // the first one keeps it, no playlists overwriting each other
            if (!otherPodcastsFolders(m_job.podcastId, folder).isEmpty()) {
                break;
            }
            QList<Entry> entries = m_job.byFolder.value(folder);
            std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
                return a.published != b.published ? a.published < b.published : a.id < b.id;
            });
            updateFolder(m_job.podcastId, folder, entries, m_job.enabled);
            if (m_job.enabled && !entries.isEmpty()) {
                m_job.keep.append(folder);
            }
        } while (false);
        m_job.writeMs += clock.elapsed();
        if (m_timingLog) {
            qWarning("TIMING folders: podcast %lld: folder %d of %d %lld ms", (long long)m_job.podcastId, m_job.next,
                     int(m_job.folders.size()), (long long)clock.elapsed());
        }
    }
    if (m_job.next < m_job.folders.size()) {
        return true;
    }
    // The last step: what is remembered (not for a podcast deleted meanwhile)
    if (m_database->podcast(m_job.podcastId).id) {
        setRememberedFolders(m_job.podcastId, m_job.keep);
    }
    if (m_timingLog) {
        qWarning("TIMING folders: podcast %lld: database %lld ms, files %lld ms (%d episodes), writing %lld ms "
                 "(%d folders)",
                 (long long)m_job.podcastId, (long long)m_job.dbMs, (long long)m_job.statMs, m_job.episodes,
                 (long long)m_job.writeMs, int(m_job.folders.size()));
    }
    m_job = Job();
    return false;
}

void FolderExtras::updateFolder(qint64 podcastId, const QString &folder, const QList<Entry> &entries, bool enabled)
{
    if (LocalFolders::isProtected(folder)) {
        return;     // (478) a folder of the user: nothing is written there
    }
    if (!enabled || entries.isEmpty()) {
        removeOwnExtras(folder);
        return;
    }
    writePlaylist(folder, entries, m_database->podcast(podcastId).title);
    updateCover(podcastId, folder);
}

bool FolderExtras::writePlaylist(const QString &folder, const QList<Entry> &entries, const QString &podcastTitle)
{
    const QString path = QDir(folder).filePath(playlistName(folder));
    // A file of this name that is not ours (also another case of the name
    // on FAT: exists() asks the file system) stays - nothing is written
    if (QFileInfo::exists(path) && !isOwnPlaylist(m_database, folder)) {
        return false;
    }
    // (398e) A list of ours with the name from before is replaced by this one:
    // decided now, while the record still belongs to the old content
    const QString legacy = legacyPlaylistName(folder);
    const QString legacyPath = QDir(folder).filePath(legacy);
    const bool legacyOurs = legacy != playlistName(folder) && QFileInfo::exists(legacyPath)
                            && isOwnPlaylistNamed(m_database, folder, legacy);
    QByteArray text;
    text += "#EXTM3U\n";
    text += Marker;
    text += "\n";
    for (int i = 0; i < entries.size(); ++i) {
        const Entry &e = entries.at(i);
        text += "#EXTINF:" + QByteArray::number(e.duration > 0 ? e.duration : -1) + ","
                + oneLine(e.title).toUtf8() + "\n";
        // A line starting with '#' would be a comment: "./" keeps it a path
        QString name = e.fileName;
        if (name.startsWith(QLatin1Char('#'))) {
            name.prepend(QStringLiteral("./"));
        }
        text += name.toUtf8() + "\n";
    }
    QFile current(path);
    if (current.open(QIODevice::ReadOnly)) {
        const bool same = current.readAll() == text;
        current.close();
        if (same) {
            if (legacyOurs) {
                LocalFolders::removeFile(legacyPath);
            }
            if (m_timingLog) {
                qInfo("Folders: playlist for \"%s\" unchanged (%d episodes)", qPrintable(podcastTitle),
                      entries.size());
            }
            return true;
        }
    }
    // The record first: a record without the file is harmless (the file is
    // checked), a file without the record would be "foreign" for ever
    const QString before = m_database->setting(playlistKey(folder));
    if (!m_database->setSetting(playlistKey(folder), QString::fromLatin1(sha256Hex(text)))) {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        qWarning("Folders: playlist for \"%s\" not written: %s", qPrintable(podcastTitle),
                 qPrintable(file.errorString()));
        m_database->setSetting(playlistKey(folder), before);
        return false;
    }
    if (legacyOurs) {
        if (LocalFolders::removeFile(legacyPath)) {
            qInfo("Folders: playlist with the old name removed in \"%s\"", qPrintable(QFileInfo(folder).fileName()));
        } else {
            qWarning("Folders: playlist with the old name not removed in \"%s\"", qPrintable(QFileInfo(folder).fileName()));
        }
    }
    qInfo("Folders: playlist for \"%s\" written (%d episodes)", qPrintable(podcastTitle), entries.size());
    return true;
}

void FolderExtras::updateCover(qint64 podcastId, const QString &folder)
{
    if (!m_scaler) {
        return;     // CLI: no QtGui to scale with
    }
    const QString url = m_database->podcast(podcastId).coverUrl;
    const QString record = m_database->setting(coverKey(folder));
    const bool own = isOwnCover(m_database, folder);
    if (hasForeignCover(m_database, folder)) {
        // The user's own cover: never ours next to it
        if (own) {
            removeOwnCover(folder);
        }
        return;
    }
    if (url.isEmpty()) {
        return;
    }
    if (own && record.section(QLatin1Char('\t'), 1) == url) {
        return;     // ours and up to date
    }
    fetchCover(podcastId, folder, url);
}

void FolderExtras::fetchCover(qint64 podcastId, const QString &folder, const QString &url)
{
    if (m_coverBusy.contains(folder) || m_coverFailed.contains(url)) {
        return;
    }
    m_coverBusy.insert(folder);
    QNetworkRequest request{QUrl(url)};
    request.setRawHeader("User-Agent", NetworkAccess::userAgent());
    request.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
    QNetworkReply *reply = m_network->get(request);
    QTimer::singleShot(60000, reply, SLOT(abort()));
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > MaxCoverBytes) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, folder, url, podcastId]() {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        if (reply->error() != QNetworkReply::NoError || data.isEmpty()) {
            // Silent; tried again in the next session (not on every change)
            qInfo("Folders: cover of \"%s\" not loaded: %s", qPrintable(m_database->podcast(podcastId).title),
                  qPrintable(reply->errorString()));
            m_coverBusy.remove(folder);
            m_coverFailed.insert(url);
            return;
        }
        m_pool.start(new ScaleJob(this, m_scaler, podcastId, folder, url, data));
    });
}

void FolderExtras::onScaled(int podcastId, const QString &folder, const QString &url, const QByteArray &jpeg)
{
    m_coverBusy.remove(folder);
    if (jpeg.isEmpty()) {
        qInfo("Folders: cover for \"%s\" could not be read", qPrintable(QFileInfo(folder).fileName()));
        m_coverFailed.insert(url);
        return;
    }
    // Checked again (the fetch took a while): switched off, last file gone,
    // podcast removed, another cover of the user in the meantime
    if (LocalFolders::isProtected(folder) || !QFileInfo(folder).isDir()
            || !m_database->podcast(podcastId).id || !enabledFor(podcastId)
            || !rememberedFolders(podcastId).contains(folder) || hasForeignCover(m_database, folder)) {
        return;
    }
    const QString path = QDir(folder).filePath(QLatin1String(CoverName));
    const QString record = QString::fromLatin1(sha256Hex(jpeg)) + QLatin1Char('\t') + url;
    if (QFileInfo::exists(path) && fileSha256Hex(path) == sha256Hex(jpeg)) {
        m_database->setSetting(coverKey(folder), record);
        return;
    }
    // The record first (see writePlaylist)
    const QString before = m_database->setting(coverKey(folder));
    if (!m_database->setSetting(coverKey(folder), record)) {
        return;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(jpeg) != jpeg.size() || !file.commit()) {
        qWarning("Folders: cover in \"%s\" not written: %s", qPrintable(QFileInfo(folder).fileName()),
                 qPrintable(file.errorString()));
        m_database->setSetting(coverKey(folder), before);
        return;
    }
    qInfo("Folders: cover written in \"%s\" (%d KB)", qPrintable(QFileInfo(folder).fileName()),
          int(jpeg.size() / 1024));
}
