// SPDX-License-Identifier: GPL-3.0-or-later
#include "appcore.h"
#include "../core/localfolders.h"
#include "slowcall.h"
#include "cardfolder.h"
#include "applog.h"

#include <algorithm>
#include <memory>
#include <cmath>
#include <functional>

#include <QCollator>
#include <QHash>
#include <QSet>
#include "urlmask.h"
#include "logscrub.h"
#include "filenames.h"
#include "nextcloudlogin.h"
#include "gpodderdevices.h"
#include "webdavbackup.h"
#include "databasecopy.h"
#include "backuppack.h"
#include "cardbackups.h"

#include <QDate>
#include <QDateTime>
#include <QBuffer>
#include <QElapsedTimer>
#include <QImage>
#include <QImageReader>
#include <QScopedPointer>
#include <QImageWriter>
#include <QPainter>
#include <QPair>
#include <QPointer>
#include <QRunnable>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QSqlDatabase>
#include <QSqlError>
#include <QStandardPaths>
#include <QDebug>
#include <QTimer>
#include <QUrl>
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
#include <QNetworkConfiguration>
#include <QNetworkConfigurationManager>
#endif

#include "archiver.h"
#include "folderextras.h"
#include "notesscan.h"
#include "removablemedia.h"
#include "chaptersloader.h"
#include "transcriptfetcher.h"
#include "transcriptmanager.h"
#include "transcriptcopies.h"
#include "database.h"
#include "downloadmanager.h"
#include "downloadmover.h"
#include "emptyfolders.h"
#include "sqltext.h"

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include "feedprobe.h"
#include "feedupdater.h"
#include "foryou.h"
#include "episodelistmodel.h"
#include "topicwords.h"
#include "fyyd.h"
#include "appimport.h"
#include "gpodderfiles.h"
#include "gpodderimport.h"
#include "opml.h"
#include "htmlexport.h"
#include "savedtext.h"
#include "imagecache.h"
#include "overview.h"
#include "overviewimage.h"
#include <QBuffer>
#include <QImage>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QUuid>
#include "podcastindex.h"
#include "syncengine.h"
#include "releasenotes.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QProcess>

namespace {

AppCore *s_instance = nullptr;

// (382, 4.325 (d)) The messages about the memory card also in the log, in
// English (the screen shows the translated text); a burst of equal ones
// (all downloads of a podcast) is one line, as on the screen
QString s_cardReason;
void noteCard(const QString &english)
{
    static QString last;
    static QElapsedTimer since;
    s_cardReason = english;
    if (english == last && since.isValid() && since.elapsed() < 10000) {
        return;
    }
    last = english;
    since.start();
    qInfo("Memory card: %s", qPrintable(english));
}

// (478) Nothing to load: no media address, or a file in a folder of the user
bool noDownload(const QString &url)
{
    return url.isEmpty() || LocalFolders::isLocalUrl(url);
}

// Automatic downloads: at most this many new episodes per podcast and update
const int AutoDownloadLimit = 3;
// episodes.json of an archived podcast is written this long after the last
// change of its listening state
const int MetadataDelayMs = 60000;

bool isInside(const QString &path, const QString &folder)
{
    if (folder.isEmpty()) {
        return false;
    }
    return QFileInfo(path).absoluteFilePath().startsWith(QDir(folder).absolutePath() + QLatin1Char('/'));
}

// (375) folder.jpg for other players: the feed's cover at most 800 px,
// baseline JPEG at quality 85 (car stereos and DLNA servers choke on
// 3000 px or progressive files; no webp). Runs in a worker thread.
QByteArray scaleFolderCover(const QByteArray &data)
{
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const int MaxSide = 800;
    const QSize size = reader.size();
    // (review 375) Qt 5.6 has no limit for decoding: a giant PNG is refused
    if (size.isValid() && qint64(size.width()) * size.height() > 40000000) {
        return QByteArray();
    }
    if (size.isValid() && (size.width() > MaxSide || size.height() > MaxSide)) {
        reader.setScaledSize(size.scaled(MaxSide, MaxSide, Qt::KeepAspectRatio));
    }
    QImage image = reader.read();
    if (image.isNull()) {
        return QByteArray();
    }
    if (image.width() > MaxSide || image.height() > MaxSide) {
        image = image.scaled(MaxSide, MaxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    // Always RGB (grayscale/indexed JPEGs trouble some car stereos);
    // transparent PNGs on white, not on black
    {
        QImage flat(image.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter painter(&flat);
        painter.drawImage(0, 0, image);
        painter.end();
        image = flat;
    }
    QByteArray out;
    QBuffer target(&out);
    target.open(QIODevice::WriteOnly);
    QImageWriter writer(&target, "jpeg");
    writer.setQuality(85);
    if (!writer.write(image)) {
        return QByteArray();
    }
    return out;
}

QString today()
{
    return QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
}

// Show notes may contain images and scripts - QML's StyledText would load
// remote images while scrolling. Keep text and links only.
QString cleanDescription(const QString &html)
{
    QString text = html;
    // (398g, "Klassik fuer Taktlose") Feeds that encode the HTML twice show
    // "&lt;p&gt;" as visible text. Only tags with a known name are turned
    // back; "a &lt; b" stays text.
    static const QRegularExpression escapedTag(
        QStringLiteral("&lt;(/?)(p|br|strong|b|em|i|u|a|ul|ol|li|div|span|h[1-6]|blockquote)((?:\\s[^<>]{0,300}?)?)(/?)&gt;"),
        QRegularExpression::CaseInsensitiveOption);
    if (text.contains(escapedTag)) {
        text.replace(escapedTag, QStringLiteral("<\\1\\2\\3\\4>"));
        // inside a restored tag (a href="...") the quotes may be encoded too
        static const QRegularExpression quotedAttr(QStringLiteral("(<a\\s[^<>]*?)&quot;([^<>]*?)&quot;([^<>]*>)"),
                                                   QRegularExpression::CaseInsensitiveOption);
        for (int i = 0; i < 4 && text.contains(quotedAttr); ++i) {
            text.replace(quotedAttr, QStringLiteral("\\1\"\\2\"\\3"));
        }
    }
    text.remove(QRegularExpression(QStringLiteral("<(script|style)[^>]*>.*?</\\1>"),
                                   QRegularExpression::CaseInsensitiveOption
                                   | QRegularExpression::DotMatchesEverythingOption));
    text.remove(QRegularExpression(QStringLiteral("<img[^>]*>"), QRegularExpression::CaseInsensitiveOption));
    return text.trimmed();
}

} // namespace

// (392) The card shown to the user: its volume name, else the folder name
static QString cardFolderDisplayName(const QString &folderName)
{
    // (418) A card without a volume name is mounted under its UUID (encrypted
    // cards): "f2abfa4f-…" is shown as "f2abfa4f", like "6B0C-17BB" of a short one
    static const QRegularExpression uuid(QStringLiteral("^([0-9a-fA-F]{8})-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    const QRegularExpressionMatch match = uuid.match(folderName);
    return match.hasMatch() ? match.captured(1) : folderName;
}

static QString cardDisplayName(const RemovableMedia::Card &card)
{
    if (!card.label.isEmpty()) {
        return card.label;
    }
    return cardFolderDisplayName(card.id.startsWith(QLatin1String("card:")) ? card.id.mid(5) : card.id);
}


AppCore::AppCore(QObject *parent)
    : QObject(parent)
    , m_database(new Database)
{
    s_instance = this;
    // (385) The shared answer of the podcast lists ends with every change (this
    // connection is made before any model's: it runs first)
    connect(this, &AppCore::dataChanged, this, [this]() { m_podcastCacheValid = false; });
    connect(this, &AppCore::settingsChanged, this, [this]() { m_podcastCacheValid = false; });
    removeLeftovers();      // (472)
    openDatabase();
    if (m_database->isOpen()) {
        rememberVersion(m_database->openedSchema());
    }
    // (478)
    m_localScanner = new LocalScanner(this);
    connect(m_localScanner, &LocalScanner::finished, this, &AppCore::onLocalScan);
    finishUndo();
    // Left over from builds before 16 (see FeedUpdater)
    m_database->clearConnectionErrors();

    m_updater = new FeedUpdater(m_database, this);
    setupTranscripts();     // (468)
    m_downloads = new DownloadManager(m_database, m_updater, this);
    // (448) One rule for "never deleted automatically"
    m_downloads->setProtectionCheck([this](const EpisodeRow &e) { return isProtectedFromCleanup(e); });
    // (473) The folders cardTarget() uses; a podcast without a name never had one there
    m_downloads->setCardFolders([this]() {
        QHash<QString, QList<qint64> > folders;
        const QList<PodcastRow> podcasts = m_database->podcasts();
        for (int i = 0; i < podcasts.size(); ++i) {
            const PodcastRow &p = podcasts.at(i);
            const QString name = p.archiveFolder.isEmpty()
                    ? m_database->setting(QStringLiteral("podcast.%1.musicFolder").arg(p.id)) : p.archiveFolder;
            if (!name.isEmpty()) {
                folders[FileNames::fitBytes(name, 240)].append(p.id);
            }
        }
        return folders;
    });
    m_downloads->setDownloadDirectory(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                      + QStringLiteral("/downloads"));
    m_sync = new SyncEngine(m_database, m_updater, this);
    m_archiver = new Archiver(m_database, m_updater, m_downloads, this);
    m_musicRootPath = QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + QStringLiteral("/Podcasts");
    m_archiver->setMusicRoot(musicRoot());     // (416)
    m_archiver->setArchiveRoot(archiveRoot());
    m_archiver->setVideoRoot(videoRoot());
    m_archiver->setDownloadDirectory(m_downloads->downloadDirectory());
    m_downloads->setVideoRoot(videoRoot());
    // (375) Playlist and cover for other players in external folders
    m_folderExtras = new FolderExtras(m_database, this);
    m_folderExtras->setDownloadDirectory(m_downloads->downloadDirectory());
    m_folderExtras->setVideoRoot(videoRoot());
    m_folderExtras->setCoverScaler(&scaleFolderCover);
    // (376) Memory cards: watched from the start, values in the log
    m_cards = new RemovableMedia(this);
    connect(m_cards, &RemovableMedia::changed, this, &AppCore::removableCardsChanged);
    // (478) A folder of the user on the card: reachable or not
    connect(m_cards, &RemovableMedia::changed, this, [this]() {
        if (!LocalFolders::roots().isEmpty() && !m_restoring) {
            sortLocalBooks();
            emit dataChanged();
        }
    });
    connect(m_cards, &RemovableMedia::writeTested, this, &AppCore::cardWriteTested);
    // (377, step 2) Downloads on a card are judged from the scan: the
    // card class tells where a path lies, the manager looks at the files in
    // a worker, only when the card is there and as remembered
    m_cards->setKnownUuids(storedCardUuids());
    m_downloads->setRemovableMedia(m_cards);
    connect(m_cards, &RemovableMedia::firstScanFinished, this, &AppCore::onCardsReady);
    connect(m_cards, &RemovableMedia::cardAppeared, this, [this](const QString &) {
        onCardsReady();
        // (388, SD step 4) Mount, verify and the tracker need a moment
        QTimer::singleShot(5000, this, &AppCore::cardCatchUp);
    });
    // (398) "Move downloads": one job at a time in a worker, every file
    // checked here before the database changes
    m_mover = new DownloadMover(this);
    m_mover->setDecider([this](const MoveItem &item, QString *target, bool check) {
        return decideMove(item, target, check);
    });
    // (401b) A checked card rename ended without a commit
    connect(m_mover, &DownloadMover::holdReleased, this, [this](qint64 episodeId) {
        if (m_moveHeld == episodeId) {
            m_moveHeld = 0;
        }
    });
    m_mover->setTimingLog(m_database->setting(QStringLiteral("debug.timing")) == QLatin1String("1"));
    connect(m_mover, &DownloadMover::progressChanged, this, &AppCore::moveStatusChanged);
    connect(m_mover, &DownloadMover::finished, this, &AppCore::onMoveFinished);
    // A card of the job is not there as the known one any more: the job
    // stops (the worker sees it too, before every file)
    connect(m_cards, &RemovableMedia::changed, this, [this]() {
        if (!m_mover->isRunning()) {
            return;
        }
        const QStringList used = m_mover->cards();
        const QList<RemovableMedia::Card> cards = m_cards->snapshot();
        for (int i = 0; i < used.size(); ++i) {
            bool there = false;
            for (int k = 0; k < cards.size(); ++k) {
                there = there || (cards.at(k).id == used.at(i) && cards.at(k).mounted && cards.at(k).ready);
            }
            if (!there) {
                qInfo("Move: a memory card of the move went away - stopping");
                m_mover->stop(MoveSummary::CardRemoved);
            }
        }
    });
    m_cards->startWatching();
    m_chapters = new ChaptersLoader(m_database, this);
    m_probe = new FeedProbe(this);
    connect(m_probe, &FeedProbe::finished, this, &AppCore::onFeedChecked);
    m_index = new PodcastIndex(this);
    connect(m_index, &PodcastIndex::searchFinished, this,
            [this](const QString &term, const QList<PodcastSearchResult> &results) {
        QVariantList list;
        for (int i = 0; i < results.size(); ++i) {
            list.append(podcastMap(results.at(i)));
        }
        emit searchFinished(term, list);
    });
    // Discover (137)
    m_forYou = new ForYou(m_database, this);
    m_forYou->setPhoneLanguage(QLocale::system().name());
    // A long list, loaded page by page while scrolling (140)
    m_forYou->setMaxItems(100);
    connect(m_forYou, &ForYou::finished, this, [this](const ForYouProfile &, const QList<ForYouItem> &items) {
        if (m_forYouAgain) {
            // Changed while it was running: compute again, show that one
            m_forYouAgain = false;
            refreshForYou();
            return;
        }
        QVariantList list;
        for (int i = 0; i < items.size(); ++i) {
            list.append(suggestionMap(items.at(i)));
        }
        emit forYouReady(list);
    });
    m_discoverFyyd = new Fyyd(this);
    // "Ähnliche Podcasts" (141)
    m_similarFyyd = new Fyyd(this);
    connect(m_similarFyyd, &Fyyd::similarReady, this,
            [this](const QString &feedUrl, int podcastId, const QList<FyydPodcast> &podcasts) {
        QVariantList list;
        for (int i = 0; i < podcasts.size(); ++i) {
            const FyydPodcast &p = podcasts.at(i);
            if (!ForYou::isSpam(p.title, p.language) && !m_forYou->isUnwanted(p.title, p.description, QStringList())) {
                list.append(podcastMap(p));
            }
        }
        emit similarReady(feedUrl, list, podcastId > 0);
    });
    connect(m_similarFyyd, &Fyyd::failed, this, [this](const QString &, const QString &error) {
        emit similarFailed(error);
    });
    // "Neu" (149): Hörsuppe's curation of first episodes, and their podcasts
    m_newFyyd = new Fyyd(this);
    connect(m_newFyyd, &Fyyd::curationReady, this, [this](const FyydCuration &, const QList<FyydEpisode> &episodes) {
        QList<FyydEpisode> sorted = episodes;
        std::stable_sort(sorted.begin(), sorted.end(), [](const FyydEpisode &a, const FyydEpisode &b) {
            return a.added > b.added;
        });
        QVariantList list;
        for (int i = 0; i < sorted.size(); ++i) {
            const FyydEpisode &e = sorted.at(i);
            const QString description = cleanDescription(e.description);
            if (e.podcastId <= 0 || m_forYou->isUnwanted(e.title, description, QStringList())) {
                continue;
            }
            QVariantMap map;
            map.insert(QStringLiteral("key"), QString::number(e.podcastId));
            map.insert(QStringLiteral("episodeTitle"), e.title);
            map.insert(QStringLiteral("guid"), e.guid);
            map.insert(QStringLiteral("imageUrl"), e.imageUrl);
            map.insert(QStringLiteral("published"), double(e.published));
            map.insert(QStringLiteral("duration"), e.duration);
            map.insert(QStringLiteral("added"), double(e.added));
            map.insert(QStringLiteral("description"), description.left(400));
            list.append(map);
        }
        emit newReady(QStringLiteral("de"), list);
    });
    connect(m_newFyyd, &Fyyd::failed, this, [this](const QString &, const QString &error) {
        emit newFailed(QStringLiteral("de"), error);
    });
    m_newInfoFyyd = new Fyyd(this);
    m_newInfoFyyd->cache().setMaxAge(7 * 24 * 3600);
    connect(m_newInfoFyyd, &Fyyd::podcastReady, this, [this](int requested, const FyydPodcast &p) {
        emit newPodcastReady(QString::number(requested), newPodcastMap(p));
    });
    connect(m_newInfoFyyd, &Fyyd::failed, this, [this](const QString &request, const QString &) {
        // "podcast 1234": the row stays without its podcast
        const int id = request.section(QLatin1Char(' '), 1).toInt();
        if (request.startsWith(QLatin1String("podcast ")) && id > 0) {
            emit newPodcastReady(QString::number(id), QVariantMap());
        }
    });
    // "Neu" in English (193): Podnews' trailers of new shows, and the shows
    // in Podcast Index (by the feed address Podnews names)
    m_podnews = new Podnews(this);
    connect(m_podnews, &Podnews::trailersReady, this, [this](const QList<PodnewsTrailer> &trailers) {
        m_newTrailers.clear();
        QVariantList list;
        for (int i = 0; i < trailers.size(); ++i) {
            const PodnewsTrailer &t = trailers.at(i);
            if (m_forYou->isUnwanted(t.title, t.description, QStringList() << t.genre)) {
                continue;
            }
            m_newTrailers.insert(t.feedUrl, t);
            QVariantMap map;
            map.insert(QStringLiteral("key"), t.feedUrl);
            map.insert(QStringLiteral("title"), t.title);
            map.insert(QStringLiteral("author"), t.author);
            map.insert(QStringLiteral("episodeTitle"), QString());
            map.insert(QStringLiteral("guid"), QString());
            map.insert(QStringLiteral("imageUrl"), t.imageUrl);
            map.insert(QStringLiteral("published"), double(t.published));
            map.insert(QStringLiteral("duration"), t.duration);
            map.insert(QStringLiteral("added"), double(t.published));
            map.insert(QStringLiteral("description"), t.description.left(400));
            map.insert(QStringLiteral("trailer"), true);
            list.append(map);
        }
        emit newReady(QStringLiteral("en"), list);
    });
    connect(m_podnews, &Podnews::gone, this, [this]() {
        m_database->setSetting(QStringLiteral("discover.podnewsGoneAt"),
                               QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
    });
    connect(m_podnews, &Podnews::failed, this, [this](const QString &error) {
        emit newFailed(QStringLiteral("en"), error);
    });
    m_newIndex = new PodcastIndex(this);
    m_newIndex->cache().setMaxAge(7 * 24 * 3600);
    connect(m_newIndex, &PodcastIndex::byFeedUrlFinished, this,
            [this](const QString &feedUrl, const QList<PodcastSearchResult> &results) {
        if (m_newTrailers.contains(feedUrl)) {
            const PodcastSearchResult r = results.isEmpty() ? PodcastSearchResult() : results.first();
            emit newPodcastReady(feedUrl, newPodcastMap(m_newTrailers.value(feedUrl), r));
        }
    });
    connect(m_newIndex, &PodcastIndex::byFeedUrlFailed, this, [this](const QString &feedUrl, const QString &) {
        // Not reachable (or no key): the row keeps Podnews' data
        if (m_newTrailers.contains(feedUrl)) {
            emit newPodcastReady(feedUrl, newPodcastMap(m_newTrailers.value(feedUrl), PodcastSearchResult()));
        }
    });

    m_discoverIndex = new PodcastIndex(this);
    connect(m_discoverIndex, &PodcastIndex::trendingFinished, this,
            [this](const QString &language, const QString &, const QList<PodcastSearchResult> &results) {
        QVariantList list;
        const QStringList never = m_forYou->profile().never;
        for (int i = 0; i < results.size(); ++i) {
            const PodcastSearchResult &r = results.at(i);
            if (!ForYou::isSpam(r.title, r.language) && !m_forYou->isUnwanted(r.title, r.description, r.categories)) {
                QVariantMap map = podcastMap(r);
                QStringList names;
                QStringList labels;
                categoriesOf(r.categories, &names, &labels);
                if (trendingRow(map, names, labels, never)) {
                    list.append(map);
                }
            }
        }
        trendingPartReady(language, false, list);
    });
    connect(m_discoverIndex, &PodcastIndex::trendingFailed, this,
            [this](const QString &language, const QString &, const QString &) {
        trendingPartReady(language, false, QVariantList());
    });
    // Browsing a category (150)
    m_catIndex = new PodcastIndex(this);
    connect(m_catIndex, &PodcastIndex::trendingFinished, this,
            [this](const QString &language, const QString &category, const QList<PodcastSearchResult> &results) {
        if (category != indexCategory(m_catName)) {
            return;
        }
        QVariantList list;
        for (int i = 0; i < results.size(); ++i) {
            const PodcastSearchResult &r = results.at(i);
            const QVariantMap map = podcastMap(r);
            if (!ForYou::isSpam(r.title, r.language) && !m_forYou->isUnwanted(r.title, r.description, r.categories)
                    && categoryWanted(map, r.newestItemTime)) {
                list.append(map);
            }
        }
        categoryPartReady(QStringLiteral("pi:") + language, list);
    });
    connect(m_catIndex, &PodcastIndex::trendingFailed, this,
            [this](const QString &language, const QString &category, const QString &) {
        if (category == indexCategory(m_catName)) {
            categoryPartReady(QStringLiteral("pi:") + language, QVariantList());
        }
    });
    m_catFyyd = new Fyyd(this);
    connect(m_catFyyd, &Fyyd::hotReady, this, [this](const QString &language, const QList<FyydPodcast> &podcasts) {
        // Only those of the category (fyyd's hot list ignores a category, 130)
        const QList<FyydCategory> tree = m_discoverFyyd->cachedCategories();
        QHash<int, FyydCategory> byId;
        for (int i = 0; i < tree.size(); ++i) {
            byId.insert(tree.at(i).id, tree.at(i));
        }
        const QString wanted = Fyyd::normalized(m_catName);
        const bool sub = m_catName.contains(QLatin1Char('/'));
        QVariantList list;
        for (int i = 0; i < podcasts.size(); ++i) {
            const FyydPodcast &p = podcasts.at(i);
            bool match = false;
            for (int c = 0; c < p.categories.size() && !match; ++c) {
                const FyydCategory cat = byId.value(p.categories.at(c));
                if (cat.id <= 0) {
                    continue;
                }
                const QString top = cat.parentId == 0 ? cat.name : byId.value(cat.parentId).name;
                const QString full = cat.parentId == 0 ? cat.name : top + QLatin1Char('/') + cat.name;
                match = Fyyd::normalized(sub ? full : top) == wanted;
            }
            const QVariantMap map = podcastMap(p);
            if (match && !ForYou::isSpam(p.title, p.language)
                    && !m_forYou->isUnwanted(p.title, p.description, QStringList())
                    && categoryWanted(map, p.lastPub)) {
                list.append(map);
            }
        }
        categoryPartReady(QStringLiteral("fy:") + language, list);
    });
    connect(m_catFyyd, &Fyyd::failed, this, [this](const QString &request, const QString &) {
        if (request.startsWith(QLatin1String("hot"))) {
            categoryPartReady(QStringLiteral("fy:") + request.mid(4).trimmed(), QVariantList());
        }
    });

    // The category tree arrived: German names for "Meine Interessen"
    connect(m_discoverFyyd, &Fyyd::categoriesReady, this, [this](const QList<FyydCategory> &) {
        m_tree.clear();     // (197) read again when next needed
        emit interestsChanged();
    });
    connect(m_discoverFyyd, &Fyyd::hotReady, this, [this](const QString &language, const QList<FyydPodcast> &podcasts) {
        QVariantList list;
        const QStringList never = m_forYou->profile().never;
        for (int i = 0; i < podcasts.size(); ++i) {
            const FyydPodcast &p = podcasts.at(i);
            if (!ForYou::isSpam(p.title, p.language) && !m_forYou->isUnwanted(p.title, p.description, QStringList())) {
                QVariantMap map = podcastMap(p);
                QStringList names;
                QStringList labels;
                categoriesOf(p.categories, &names, &labels);
                if (trendingRow(map, names, labels, never)) {
                    list.append(map);
                }
            }
        }
        trendingPartReady(language, true, list);
    });
    connect(m_discoverFyyd, &Fyyd::failed, this, [this](const QString &request, const QString &) {
        if (request.startsWith(QLatin1String("hot"))) {
            trendingPartReady(request.mid(4).trimmed(), true, QVariantList());
        }
    });
    // Nextcloud login in the browser (44)
    m_browserLogin = new NextcloudLogin(this);
    connect(m_browserLogin, &NextcloudLogin::activeChanged, this, &AppCore::browserLoginActiveChanged);
    connect(m_browserLogin, &NextcloudLogin::loginUrl, this, &AppCore::browserLoginUrl);
    connect(m_browserLogin, &NextcloudLogin::finished, this, &AppCore::browserLoginFinished);
    connect(m_browserLogin, &NextcloudLogin::failed, this, [this](int error, const QString &detail) {
        QString text;
        switch (error) {
        case NextcloudLogin::InvalidAddress: text = tr("Invalid server address"); break;
        case NextcloudLogin::NoNextcloud: text = tr("No Nextcloud found at this address"); break;
        case NextcloudLogin::NotStarted: text = tr("The server did not start the login – is it a Nextcloud?"); break;
        case NextcloudLogin::TimedOut: text = tr("The login in the browser was not completed in time"); break;
        case NextcloudLogin::Incomplete: text = tr("The server sent an incomplete answer"); break;
        default: text = tr("Login failed: %1").arg(detail); break;
        }
        emit browserLoginFailed(text);
    });
    // Database backup into the Nextcloud (83)
    m_webdav = new WebDavBackup(this);
    connect(m_webdav, &WebDavBackup::listed, this,
            [this](bool ok, const QList<WebDavBackup::Entry> &entries, const QString &error) {
        if (ok) {
            noteCloudEntries(entries);      // (473)
        }
        QVariantList list;
        for (int i = 0; i < entries.size(); ++i) {
            QVariantMap map;
            map.insert(QStringLiteral("name"), entries.at(i).name);
            // (472) When it was made: an old one can have been sent later
            bool dayOnly = false;
            map.insert(QStringLiteral("modified"), double(DatabaseCopy::madeAt(entries.at(i).name, 0, entries.at(i).modified, &dayOnly)));
            map.insert(QStringLiteral("dayOnly"), dayOnly);
            map.insert(QStringLiteral("size"), double(entries.at(i).size));
            const QString tag = WebDavBackup::tagOf(entries.at(i).name);
            map.insert(QStringLiteral("other"), !tag.isEmpty() && tag != installId().left(6));     // (471)
            list.append(map);
        }
        std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("modified")).toDouble() > b.toMap().value(QStringLiteral("modified")).toDouble();
        });
        emit nextcloudBackupsListed(ok, list, UrlMask::maskText(error));
        if (m_hintLook) {       // (475) see wantNextcloudLook
            m_hintLook = false;
            if (ok) {
                m_database->setSetting(QStringLiteral("cloud.oldLooked"), QStringLiteral("1"));
                if (nextcloudOld().value(QStringLiteral("count")).toInt() > 0) {
                    emit nextcloudOldHint();
                }
            }
        }
    });
    connect(m_webdav, &WebDavBackup::fetched, this, [this](bool ok, const QString &path, const QString &error) {
        setTransfer(&m_nextcloudDownload, QString(), 0, 0);
        emit nextcloudBackupFetched(ok, path, UrlMask::maskText(error));
    });
    // (472) Progress and "Stop"
    connect(m_webdav, &WebDavBackup::fetchStep, this, [this](qint64 done, qint64 total) {
        setTransfer(&m_nextcloudDownload, QStringLiteral("load"), done, total);
    });
    connect(m_webdav, &WebDavBackup::fetchStopped, this, [this]() {
        setTransfer(&m_nextcloudDownload, QString(), 0, 0);
        emit nextcloudBackupFetched(false, QString(), QString());
    });
    connect(m_webdav, &WebDavBackup::seen, this, &AppCore::noteCloudEntries);           // (473)
    connect(m_webdav, &WebDavBackup::removed, this, &AppCore::onCloudRemoved);
    connect(m_webdav, &WebDavBackup::uploadStep, this, [this](int step, qint64 done, qint64 total) {
        if (m_cloudClean.active) {      // (473) shown on its own page
            if (!onWifi() && step != WebDavBackup::Finishing) {
                m_cloudClean.noWifi = true;
                m_webdav->stopUpload();
                return;
            }
            showCloudClean(step == WebDavBackup::Finishing ? QStringLiteral("finish") : QStringLiteral("send"), done, total);
            return;
        }
        setTransfer(&m_nextcloudUpload, step == WebDavBackup::Packing ? QStringLiteral("pack")
                                        : step == WebDavBackup::Sending ? QStringLiteral("send") : QStringLiteral("finish"), done, total);
    });
    connect(m_webdav, &WebDavBackup::uploadStopped, this, [this]() {
        if (m_cloudClean.active) {
            emit backupUploadingChanged();
            endCloudClean(QString());
            return;
        }
        m_uploadStopped = true;
        m_webdavManual = false;
        setTransfer(&m_nextcloudUpload, QString(), 0, 0);
        emit backupUploadingChanged();
        emitMessage(uploadStoppedText());
    });
    m_copier = new DatabaseCopy(this);
    connect(m_copier, &DatabaseCopy::backedUp, this, &AppCore::onBackedUp);
    connect(m_copier, &DatabaseCopy::restorePrepared, this, &AppCore::onRestorePrepared);
    // (473) Podcasts are merged after a copy; what is not packed yet is packed later
    connect(m_copier, &DatabaseCopy::copied, this, &AppCore::onMergeCopied);
    m_mergeTimer.setSingleShot(true);
    connect(&m_mergeTimer, &QTimer::timeout, this, &AppCore::startMergeCopy);
    connect(m_copier, &DatabaseCopy::packEnded, this, [this](bool complete) {
        if (!complete) {
            packBackupsLater();     // stopped by something more important
        } else {
            m_packedOnce = true;
            wantNextcloudLook();    // (475)
        }
        emit localBackupsChanged();
    });
    m_packTimer.setSingleShot(true);
    connect(&m_packTimer, &QTimer::timeout, this, &AppCore::packBackups);
    m_cardPackTimer.setSingleShot(true);
    connect(&m_cardPackTimer, &QTimer::timeout, this, &AppCore::packCardBackups);
    connect(m_webdav, &WebDavBackup::finished, this, [this](bool ok, const QString &error) {
        if (m_cloudClean.active) {
            emit backupUploadingChanged();
            onCloudReplaced(ok, error);
            return;
        }
        if (ok) {
            if (nextcloudOld().value(QStringLiteral("count")).toInt() > 0) {
                emit nextcloudOldHint();        // (473) shown once
            }
            m_database->setSetting(QStringLiteral("backup.lastNextcloud"),
                                   QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
            emit settingsChanged();
            if (m_webdavManual) {
                emitMessage(tr("Backup saved in the Nextcloud"));
            }
        } else {
            emitMessage(tr("Backup to the Nextcloud failed: %1").arg(error));
        }
        m_webdavManual = false;
        setTransfer(&m_nextcloudUpload, QString(), 0, 0);
        emit backupUploadingChanged();
    });
    // (471) Backups on the memory card
    m_cardBackups = new CardBackups(this);
    connect(m_cardBackups, &CardBackups::copied, this, [this](bool ok, const QString &path, const QString &error) {
        m_cardBackupRunning = false;
        m_cardPackTimer.start(60000);       // (473) it stopped the packing there
        m_cardBackupError = ok ? QString() : cardBackupErrorText(error);
        m_database->setSetting(QStringLiteral("move.backupCard"), ok ? path : QString());
        if (ok) {
            emitMessage(tr("Backup saved on the memory card"));
        } else {
            qWarning("Backup to the memory card failed: %s", qPrintable(error));
            emitMessage(tr("Backup to the memory card failed: %1").arg(m_cardBackupError));
        }
        emit moveBackupChanged();
    });
    connect(m_cardBackups, &CardBackups::listed, this, [this](const QVariantList &backups) {
        QVariantList list;
        for (int i = 0; i < backups.size(); ++i) {
            QVariantMap map = backups.at(i).toMap();
            const QString owner = map.take(QStringLiteral("owner")).toString();
            map.insert(QStringLiteral("other"), !owner.isEmpty() && owner != installId());
            list.append(map);
        }
        emit cardBackupsListed(list);
    });
    connect(m_cardBackups, &CardBackups::fetched, this, [this](bool ok, const QString &path, const QString &error) {
        m_cardPackTimer.start(60000);       // (473)
        emit cardBackupFetched(ok, path, ok ? QString() : cardBackupErrorText(error));
    });
    // gpodder.net devices (51)
    m_devices = new GpodderDevices(this);
    connect(m_devices, &GpodderDevices::listed, this, [this](const QList<GpodderDevice> &devices) {
        QVariantList list;
        for (int i = 0; i < devices.size(); ++i) {
            QVariantMap map;
            map.insert(QStringLiteral("id"), devices.at(i).id);
            map.insert(QStringLiteral("caption"), devices.at(i).caption);
            map.insert(QStringLiteral("type"), devices.at(i).type);
            map.insert(QStringLiteral("subscriptions"), devices.at(i).subscriptions);
            map.insert(QStringLiteral("group"), devices.at(i).group);
            list.append(map);
        }
        emit devicesListed(list);
    });
    connect(m_devices, &GpodderDevices::failed, this, [this](const QString &error) {
        emit devicesFailed(tr("Devices could not be loaded: %1").arg(error));
    });
    connect(m_devices, &GpodderDevices::synchronized, this, [this]() {
        // The Sailcast device exists on the server now
        m_database->setSetting(QStringLiteral("sync.deviceExisting"), QStringLiteral("1"));
        emit settingsChanged();
        emitMessage(tr("The devices now share their subscriptions – synchronize to get them"));
        emit devicesSynchronized();
    });
    connect(m_devices, &GpodderDevices::synchronizeFailed, this, [this](const QString &error) {
        emitMessage(tr("The devices could not be grouped: %1").arg(error));
    });
    connect(m_index, &PodcastIndex::searchFailed, this, [this](const QString &term, const QString &error) {
        // Only the reason: the search page shows "Search failed" as the title
        // above it (59: the text said it twice)
        emit searchFailed(term, UrlMask::maskText(error));
    });
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
    m_networkConfig = new QNetworkConfigurationManager(this);
    // (289) The list of connections is filled a moment after the start: an
    // update right at the start saw "no Wi-Fi" and skipped the automatic
    // downloads. They wait for the list now (see autoDownload).
    const auto networkReady = [this]() {
        if (m_networkReady) {
            return;
        }
        m_networkReady = true;
        updateWifiHold();
        const QList<QPair<qint64, int> > waiting = m_autoDeferred;
        m_autoDeferred.clear();
        for (int i = 0; i < waiting.size(); ++i) {
            autoDownload(waiting.at(i).first, waiting.at(i).second);
        }
    };
    connect(m_networkConfig, &QNetworkConfigurationManager::updateCompleted, this, networkReady);
    QTimer::singleShot(5000, this, networkReady);    // the list never completes: go on anyway
    m_networkConfig->updateConfigurations();
    // (474) New transcripts that waited for the Wi-Fi
    connect(m_networkConfig, &QNetworkConfigurationManager::updateCompleted, this, &AppCore::onNetworkChanged);
    connect(m_networkConfig, &QNetworkConfigurationManager::configurationChanged, this, &AppCore::onNetworkChanged);
    connect(this, &AppCore::settingsChanged, this, &AppCore::updateWifiHold);     // (478) "only on Wi-Fi" switched
#endif
    m_metadataTimer = new QTimer(this);
    m_metadataTimer->setSingleShot(true);
    m_metadataTimer->setInterval(MetadataDelayMs);
    connect(m_metadataTimer, &QTimer::timeout, this, &AppCore::writeArchiveMetadata);
    // (401c) The playlists and covers after a move, one podcast per pass
    m_moveTailTimer = new QTimer(this);
    m_moveTailTimer->setSingleShot(true);
    m_moveTailTimer->setInterval(30);
    connect(m_moveTailTimer, &QTimer::timeout, this, &AppCore::onMoveTail);

    // (408) Playlists and covers one podcast per step
    m_extrasStepTimer = new QTimer(this);
    m_extrasStepTimer->setSingleShot(true);
    m_extrasStepTimer->setInterval(30);
    connect(m_extrasStepTimer, &QTimer::timeout, this, &AppCore::onExtrasStep);
    // (390b, test 4.335) The pages' own counts (start page, playlist,
    // downloads, ...) ran inside every dataChanged: ~650 ms per signal, 3-5 s
    // at the change to the next episode (several signals). They listen to
    // dataSettled: once, at most 150 ms after the first change of a burst.
    m_settleTimer = new QTimer(this);
    m_settleTimer->setSingleShot(true);
    m_settleTimer->setInterval(150);
    connect(this, &AppCore::dataChanged, this, [this]() {
        ++m_settleMerged;
        if (!m_settleTimer->isActive()) {
            m_settleTimer->start();
        }
    });
    connect(m_settleTimer, &QTimer::timeout, this, [this]() {
        const int merged = m_settleMerged;
        m_settleMerged = 0;
        QElapsedTimer clock;
        clock.start();
        emit dataSettled();
        if (m_timing) {
            qWarning("TIMING data settled: %d changes merged, page handlers %lld ms",
                     merged, (long long)clock.elapsed());
        }
    });

    // --- Feed updates ---
    connect(m_updater, &FeedUpdater::progress, this, [this](int done, int total) {
        m_updateDone = done;
        m_updateTotal = total;
        emit updatingChanged();
    });
    // (248) The same podcast twice (a feed moved to another subscription's
    // address): merged at once, the update goes on with the remaining one
    connect(m_updater, &FeedUpdater::duplicateFound, this, &AppCore::mergeDuplicate, Qt::DirectConnection);
    // (248) Subscriptions differing only in the case of the address: merged
    // once after the start
    QTimer::singleShot(3000, this, &AppCore::mergeCaseDuplicates);
    m_timingUpdateClock.start();
    startTiming();
    // (289) After the connection list is complete (5 s): interrupted downloads go on
    QTimer::singleShot(6000, this, &AppCore::resumeDownloads);
    // (1.7) Chapters from the show notes for the episodes already stored:
    // once, a while after the start (the first lists and the feed update come
    // first), in small slices; the lists reload when it is done
    m_notesScan = new NotesScan(m_database, this);
    connect(m_notesScan, &NotesScan::finished, this, [this](int, int found) {
        if (found > 0) {
            emit dataChanged();
        }
    });
    QTimer::singleShot(10000, m_notesScan, &NotesScan::start);
    // (477) "Downloading · 3 of 7" of a list ends with the last of them
    connect(this, &AppCore::downloadsChanged, this, [this]() {
        const QSet<int> loading = m_listDownloads.isEmpty() ? QSet<int>() : loadingIds();
        for (QHash<int, QSet<int> >::iterator it = m_listDownloads.begin(); it != m_listDownloads.end();) {
            QSet<int> left = it.value();
            left.intersect(loading);
            if (left.isEmpty()) {
                it = m_listDownloads.erase(it);
            } else {
                ++it;
            }
        }
    });
    connect(m_updater, &FeedUpdater::podcastUpdated, this, [this](qint64 id, int newEpisodes) {
        // (383) A point in time, not a duration (the line was read as one)
        if (m_timing && newEpisodes > 0) {    // (review 383) not for 50 quiet feeds
            qWarning("TIMING podcastUpdated, %d new episodes, at %.1f s after the start", newEpisodes,
                     m_timingUpdateClock.elapsed() / 1000.0);
        }
        emit podcastRefreshed(int(id), true);
        // Loaded for "Anhören ohne Abo" (147): not counted as new episodes
        if (m_previews.contains(id)) {
            const QString guid = m_previews.take(id);
            const qint64 episodeId = guid.isEmpty() ? -1 : m_database->findEpisodeByGuid(id, guid);
            emit dataChanged();
            emit previewReady(int(id), int(episodeId));
            return;
        }
        if (m_database->podcast(id).provisional) {
            return;
        }
        if (m_subscribedNow.remove(int(id))) {
            qInfo("Subscription of podcast %lld: first update done (%d episodes)", (long long)id, newEpisodes);
            emit subscribedMessage(int(id), m_database->podcast(id).title);
        }
        m_updateRegular = true;
        // (289) The first update of a subscription brings the whole back
        // catalog, but only the newest episode counts as new
        const int counted = newEpisodes >= m_database->podcast(id).episodeCount ? qMin(newEpisodes, 1) : newEpisodes;
        m_updateNew += counted;
        // (340, Thomas 17 Nov) "7 new episodes" with New episodes empty: the
        // part in podcasts hidden there is named in the message
        if (m_database->hiddenFromNew().contains(id)) {
            m_updateNewHidden += counted;
        }
        if (newEpisodes > 0) {
            if (newEpisodes >= m_database->podcast(id).episodeCount) {
                m_transcriptFetcher->firstUpdate(id);       // (474)
            }
            // (289) Heard elsewhere: the states waiting for these episodes are
            // applied first, so such an episode is not loaded or added
            QElapsedTimer steps;
            steps.start();
            m_database->applyPendingActions();
            const qint64 pendingMs = steps.restart();
            // (385) The choice at subscribing: the older episodes count as
            // listened before anything is loaded or added to the playlist
            const QString keepKey = QStringLiteral("podcast.%1.keepNewest").arg(id);
            const QString keepValue = m_database->setting(keepKey);
            if (!keepValue.isEmpty() && newEpisodes >= m_database->podcast(id).episodeCount) {
                const int marked = m_database->markOlderPlayedLocal(id, keepValue.toInt());
                m_database->setSetting(keepKey, QString());
                qInfo("Subscription of podcast %lld: %d older episodes marked as listened (newest %d stay)",
                      (long long)id, marked, keepValue.toInt());
                emit dataChanged();
            } else if (!keepValue.isEmpty()) {
                qInfo("Subscription of podcast %lld: choice (newest %s) kept for the update with all episodes",
                      (long long)id, qPrintable(keepValue));
            }
            autoDownload(id, newEpisodes);
            const qint64 autoMs = steps.restart();
            applyListRules(id, newEpisodes);    // (476) wins over Auto-Add
            autoAddToPlaylist(id, newEpisodes);
            if (m_timing) {
                qWarning("TIMING podcastUpdated %lld: sync states %lld ms, auto-download %lld ms, auto-add %lld ms",
                         (long long)id, (long long)pendingMs, (long long)autoMs, (long long)steps.elapsed());
            }
            // "New since you last looked" marker on the podcast (50)
            m_database->setSetting(QStringLiteral("podcast.%1.newAt").arg(id),
                                   QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
        }
    });
    connect(m_updater, &FeedUpdater::podcastFailed, this, [this](qint64 id, const QString &error) {
        emit podcastRefreshed(int(id), false);
        m_subscribedNow.remove(int(id));    // (385, review)
        if (m_previews.contains(id)) {
            m_previews.remove(id);
            // Nothing stored yet: no trace left (320, code review: unless it
            // was subscribed in the meantime)
            if (m_database->podcast(id).episodeCount == 0 && m_database->podcast(id).provisional) {
                removeProvisional(id);
            }
            emit previewFailed(UrlMask::maskText(error));
            return;
        }
        if (m_database->podcast(id).provisional) {
            return;
        }
        m_updateRegular = true;
        ++m_updateFailed;
        // (355, Thomas 18 Nov) Named in the message and in the log
        const PodcastRow p = m_database->podcast(id);
        // (review 355) title is already custom/feed title/URL: a URL masked
        const QString name = (p.customTitle.isEmpty() && p.feedTitle.isEmpty()) ? UrlMask::maskText(p.url) : p.title;
        m_updateFailedNames << name;
        // (review 355) Offline, every feed fails: ten lines, then one summary
        // line at the end (the Log page shows only the last part)
        if (m_updateFailedNames.size() <= 10) {
            qWarning("Update: %s failed: %s", qPrintable(name), qPrintable(UrlMask::maskText(error)));
        }
    });
    connect(m_updater, &FeedUpdater::finished, this, [this]() {
        if (m_timing) {
            qWarning("TIMING feed update finished, all jobs, at %.1f s after the start",
                     m_timingUpdateClock.elapsed() / 1000.0);
        }
        m_database->applyPendingActions();
        // (309) Playlist episodes added without Wi-Fi: loaded now
        downloadPlaylistCatchUp();
        // (168) Imported with "only the newest unplayed": now that the
        // episodes are there (and the sync's states applied)
        markImportedOlder();
        afterMarkedPlayed();
        QTimer::singleShot(0, m_transcriptFetcher, &TranscriptFetcher::lookForNew);     // (474)
        m_missingTranscripts = -1;
        m_updateDone = 0;
        m_updateTotal = 0;
        emit updatingChanged();
        emit dataChanged();
        if (m_sync->isRunning()) {
            // (289) The sync is still running (at the start both run side by
            // side): the result is told when it is over, not lost
            m_updateSummaryPending = true;
            return;
        }
        emitUpdateSummary();
    });

    // --- Sync ---
    // (289) Another device unsubscribed a podcast: clean up like a local unsubscribe
    m_sync->setKeepPodcast([this](qint64 podcastId) {
        return m_currentEpisode > 0 && m_database->episode(m_currentEpisode).podcastId == podcastId;
    });
    connect(m_sync, &SyncEngine::podcastRemoving, this, [this](qint64 id) {
        flushArchiveMetadata(id);
        const QList<qint64> pending = m_downloads->pendingIds();
        for (int i = 0; i < pending.size(); ++i) {
            if (m_database->episode(pending.at(i)).podcastId == id) {
                cancelDownload(int(pending.at(i)));
            }
        }
        // (320, code review) An ended ("archived") podcast keeps its
        // downloads, as in the clean-up: another device must not take them
        if (m_database->podcast(id).archived) {
            return;
        }
        const QList<EpisodeRow> downloads = m_database->episodes(id, -1, Database::Downloaded);
        QSet<QString> folders;
        const QString podcastTitle = m_database->podcast(id).title;
        QStringList keptPaths;
        for (int i = 0; i < downloads.size(); ++i) {
            if (staysOnDelete(downloads.at(i))) {
                keptPaths.append(downloads.at(i).downloadPath);     // (482)
                continue;
            }
            if (downloads.at(i).id != m_currentEpisode) {
                // (388, SD step 4) Never an automatic deletion on a memory
                // card (rule 7: no file access to a card in the GUI thread;
                // rule 1: nothing is deleted by itself there). The file
                // stays on the card, only the entry goes with the podcast.
                if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
                    qInfo("Sync: podcast removed on another device - \"%s\" - \"%s\" stays on the memory card",
                          qPrintable(podcastTitle), qPrintable(downloads.at(i).title));
                    continue;
                }
                LocalFolders::removeFile(downloads.at(i).downloadPath);
                folders.insert(QFileInfo(downloads.at(i).downloadPath).absolutePath());
                // (374) Every automatic deletion is in the log
                qInfo("Sync: podcast removed on another device - deleted \"%s\" - \"%s\"",
                      qPrintable(podcastTitle), qPrintable(downloads.at(i).title));
            }
        }
        rememberKeptLeft(keptPaths);   // (482)
        m_folderExtras->update(id);    // (375) the playlist without the deleted files
        removeEmptyFolders(folders);
    });
    connect(m_sync, &SyncEngine::podcastRemoved, this, [this](qint64 id, const QString &title) {
        m_updater->setPassword(id, QString());
        m_downloads->setPassword(id, QString());
        m_database->removeSettings(QStringLiteral("podcast.%1.").arg(id));
        m_metadataDirty.remove(id);
        m_noFolderLogged.remove(id);
        m_autoWaitingCard.remove(id);       // (388, review)
        emit cardNoticesChanged();          // (388, review)
        emit podcastForgotten(int(id));     // (320) the page layer forgets the password
        m_transcriptCleaner->start();                 // (468)
        emit bookmarksChanged(0);
        emit favoritesChanged(0);   // (445)
        emit listsChanged();        // (476)
        reloadQueue();
        emit queueChanged();
        emit dataChanged();
        emitMessage(tr("Removed by the sync: %1").arg(title));
    });
    connect(m_sync, &SyncEngine::finished, this, [this](const SyncResult &r) {
        // Episodes played on another device leave the playlist here too
        afterMarkedPlayed();
        emit syncingChanged();
        emit dataChanged();
        emit queueChanged();
        // (426) Plural forms for both counts
        emitMessage(tr("Synchronized: %1").arg(
                        tr("%n listening states", "", r.applied.applied + r.actionsUploaded)
                        + QStringLiteral(", ")
                        + tr("%n subscription changes", "", r.podcastsAdded + r.podcastsRemoved + r.subscriptionsUploaded)));
        if (m_updateSummaryPending && !m_updater->isBusy()) {
            emitUpdateSummary();
        }
        // The sync password is known now: a Nextcloud backup that is due
        backupIfDue();
    });
    connect(m_sync, &SyncEngine::failed, this, [this](const QString &error) {
        emit syncingChanged();
        emitMessage(tr("Sync failed: %1").arg(error));
        if (m_updateSummaryPending && !m_updater->isBusy()) {
            emitUpdateSummary();
        }
    });

    // --- Downloads ---
    // (374) Entries removed because their files are gone: the lists and the
    // player refresh (queued: also sent from calls made by bindings)
    connect(m_downloads, &DownloadManager::cardNoticesChanged, this, &AppCore::cardNoticesChanged);
    connect(m_downloads, &DownloadManager::cardNoticeAppeared, this, &AppCore::cardNoticeAppeared);
    connect(m_downloads, &DownloadManager::vanishedChanged, this, &AppCore::vanishedChanged);
    connect(m_downloads, &DownloadManager::cardSizesChanged, this, &AppCore::dataChanged);
    connect(m_downloads, &DownloadManager::rescanFinished, this,
            [this](qint64 podcastId, int found, int stillMissing, int linked) {
        if (m_relinkRescan) {
            // (464) Started after a restore: no message, the next podcast (also the late answer
            // for a search that ended or began anew meanwhile)
            m_relinkRescan = false;
            if (m_relink.active && m_relink.cardPodcast > 0 && m_relink.cardPodcast == podcastId) {
                m_relink.cardPodcast = 0;
                m_relinkTimer->start(10);
            }
            return;
        }
        forgetFoundIds();       // (467)
        const int phoneChanged = m_rescanPhoneChanged;      // its own message came before
        m_rescanPhoneChanged = 0;
        if (linked > 0) {
            // (401e) Files put into the folder by hand: the playlist and the cover follow
            markFoldersChanged(int(podcastId));
            takeKeptBack();     // (464)
            takeKeptLeft(podcastId);    // (482)
        }
        if (stillMissing < 0) {
            emitMessage(tr("The memory card changed meanwhile – try again"));
        } else if (linked > 0) {
            QString text = tr("Rescan: %n files linked to episodes", "", linked);
            if (found > 0) {
                text += QStringLiteral(" · ") + tr("%n files found again", "", found);
            }
            if (stillMissing > 0) {
                text += QStringLiteral(" · ") + tr("%n still missing", "", stillMissing);
            }
            emitMessage(text);
        } else if (found == 0 && stillMissing == 0) {
            if (phoneChanged == 0) {
                emitMessage(tr("Rescan: nothing changed"));
            }
        } else if (found > 0 && stillMissing == 0) {
            emitMessage(tr("%n files found again", "", found));
        } else if (found > 0) {
            emitMessage(tr("%n files found again", "", found) + QStringLiteral(" · ")
                        + tr("%n still missing", "", stillMissing));
        } else {
            emitMessage(tr("No file found again – the entries stay until you remove them"));
        }
        emit dataChanged();
    });
    // (464) The files after a restore
    m_relinkTimer = new QTimer(this);
    m_relinkTimer->setSingleShot(true);
    connect(m_relinkTimer, &QTimer::timeout, this, &AppCore::relinkStep);
    connect(m_downloads, &DownloadManager::cardsVerified, this, [this]() {
        if (m_relink.active && m_relink.waiting) {
            m_relink.waiting = false;
            m_relinkTimer->start(10);
        }
    });
    connect(m_downloads, &DownloadManager::cardFilesDeleted, this, [this](int deleted, int failed, qint64 bytes, int reason) {
        if (deleted > 0) {
            markFoldersChanged(0);
        }
        // (415) The early ends have their own texts; a file that stays names
        // the reason of the first one (log: one line per file)
        if (deleted == 0 && reason == DownloadManager::CardDeleteRunning) {
            emitMessage(tr("Deleting on the memory card is already running"));
        } else if (deleted == 0 && reason == DownloadManager::CardDeleteNoFile) {
            emitMessage(tr("No played downloads on the memory card"));
        } else if (failed > 0) {
            QString why;
            switch (reason) {
            case DownloadManager::CardDeleteNotReady: why = tr("memory card not ready"); break;
            case DownloadManager::CardDeleteNotRecognized: why = tr("memory card not recognized"); break;
            case DownloadManager::CardDeleteOtherCard: why = tr("another memory card is inserted"); break;
            case DownloadManager::CardDeleteReadOnly: why = tr("memory card is read-only"); break;
            case DownloadManager::CardDeleteWriteError: why = tr("write error on the memory card"); break;
            default: break;
            }
            emitMessage(tr("%n downloads deleted", "", deleted) + QStringLiteral(" · ")
                        + tr("%n could not be deleted", "", failed)
                        + (why.isEmpty() ? QString() : QStringLiteral(" (") + why + QLatin1Char(')')));
        } else {
            emitMessage(tr("%n downloads deleted", "", deleted) + QStringLiteral(" · ")
                        + tr("%1 MB").arg(qMax<qint64>(1, (bytes + 524288) / 1048576)));
        }
        emit dataChanged();
    });
    connect(m_downloads, &DownloadManager::entriesCleared, this, [this](const QList<qint64> &ids) {
        for (int i = 0; i < ids.size(); ++i) {
            emit episodeChanged(int(ids.at(i)));
            markFoldersChanged(m_database->episode(ids.at(i)).podcastId);    // (375)
        }
        QMetaObject::invokeMethod(this, "dataChanged", Qt::QueuedConnection);
    });
    connect(m_downloads, &DownloadManager::progress, this, [this](qint64 id, qint64 received, qint64 total) {
        const qreal progress = total > 0 ? qreal(received) / qreal(total) : 0.0;
        m_downloadProgress.insert(int(id), progress);
        emit downloadProgressChanged(int(id), progress);
        if (m_archivingId && (!m_archiveProgressClock.isValid() || m_archiveProgressClock.elapsed() >= 800)) {
            m_archiveProgressClock.restart();
            emit archiveProgressChanged();     // (431) the archive page's bar
        }
    });
    connect(m_downloads, &DownloadManager::downloaded, this, [this](qint64 id, const QString &) {
        setCardKept(id, false);     // (392, review) a new download is not kept
        setKeptByHand(id, false);   // (398b) nor kept by hand
        setKeptInPlace(id, false);  // (488) nor in place
        // (488) "Keep downloads automatically" of the podcast: waits like a restored "kept"
        // mark (protected at once, kept when the player and a move let go of it)
        if (m_database->setting(QStringLiteral("podcast.%1.keepDownloads").arg(m_database->episode(id).podcastId))
                == QLatin1String("1")) {
            setRekeep(id, true);
        }
        if (rekeepIds().contains(id)) {
            QTimer::singleShot(0, this, &AppCore::rekeepPending);   // (464) kept in the restored backup
        }
        QSet<qint64> notFound = notFoundIds();
        if (notFound.remove(id)) {
            saveNotFoundIds(notFound);      // (467) deleted later it is not missing again
        }
        // (390, test 4.334) Each step timed (ui block ~1 s at the end of a download)
        QElapsedTimer clock;
        clock.start();
        forgetResumable(int(id));
        const qint64 resumableMs = clock.restart();
        m_downloadProgress.remove(int(id));
        // (334, code review Downloads 14) The "for the playlist" mark ends with
        // the download: a later own download must not stop with queueRemove
        m_downloadByPlaylist.remove(int(id));
        markFoldersChanged(m_database->episode(id).podcastId);    // (375)
        const qint64 foldersMs = clock.restart();
        emit downloadFinished(int(id), true);
        const qint64 finishedMs = clock.restart();
        emit episodeChanged(int(id));
        const qint64 episodeMs = clock.restart();
        emit downloadsChanged();
        const qint64 downloadsMs = clock.restart();
        // Download counts and the downloads list
        emit dataChanged();
        if (m_timing) {
            qWarning("TIMING download end %lld: resumable %lld ms, folders %lld ms, downloadFinished %lld ms,"
                     " episodeChanged %lld ms, downloadsChanged %lld ms, dataChanged %lld ms",
                     (long long)id, (long long)resumableMs, (long long)foldersMs, (long long)finishedMs,
                     (long long)episodeMs, (long long)downloadsMs, (long long)clock.elapsed());
        }
        m_transcriptFetcher->downloaded(id);    // (474)
    });
    connect(m_downloads, &DownloadManager::failed, this, [this](qint64 id, const QString &error) {
        // (review 380) A card that is not there (yet): the download is tried
        // again at the next start instead of being forgotten
        if (error != DownloadManager::cardMissingError()) {
            forgetResumable(int(id));
        }
        m_downloadProgress.remove(int(id));
        m_downloadByPlaylist.remove(int(id));   // (334) as above
        emit downloadFinished(int(id), false);
        emit episodeChanged(int(id));
        scheduleDownloadsChanged();
        const bool cancelledHere = m_cancelled.remove(int(id));
        // (380, SD step 3) Downloads to the memory card
        if (error == DownloadManager::cardMissingError()) {
            noteCard(QStringLiteral("not available - download stopped"));
            emitMessage(tr("Memory card not available – download stopped"));
        } else if (error == DownloadManager::cardReadOnlyError()) {
            noteCard(QStringLiteral("read-only - download stopped"));
            emitMessage(tr("The memory card is read-only – download stopped"));
        } else if (error == DownloadManager::cardNoSpaceError()) {
            noteCard(QStringLiteral("no space left - download stopped"));
            emitMessage(tr("No space left on the memory card – download stopped"));
        } else if (error == DownloadManager::fatLimitError()) {
            noteCard(QStringLiteral("file too big for FAT32 (4 GB per file) - download stopped"));
            emitMessage(tr("The file is too big for this memory card (FAT32 allows 4 GB per file)"));
        } else if (error == DownloadManager::noSpaceError()) {
            // (289) Equal texts are shown once: a burst of failed downloads is one line
            emitMessage(tr("No space left – download stopped (%1 MB free)")
                         .arg(qint64(qMax<qint64>(0, m_downloads->freeBytes()) / 1048576)));
        } else if (!cancelledHere && error != DownloadManager::cancelledError()) {
            emitMessage(tr("Download failed: %1").arg(shownError(error)));
        }
    });

    // --- Archive ---
    connect(m_archiver, &Archiver::progress, this, [this](const QString &) {
        // The archive queues its downloads right after this signal
        QTimer::singleShot(0, this, [this]() {
            if (m_archiveCancelled) {
                cancelArchive();
            }
            emit downloadsChanged();
        });
    });
    connect(m_archiver, &Archiver::advanced, this, &AppCore::archiveProgressChanged);     // (431)
    connect(m_archiver, &Archiver::finished, this, &AppCore::onArchiveFinished);
    connect(m_archiver, &Archiver::failed, this, [this](const QString &error) {
        // Also emitted when an archive could not start (no podcast id set)
        if (!m_archiver->isRunning()) {
            m_archivingId = 0;
            m_archiveCancelled = false;
            m_archiveEndAfter = false;
            m_database->setSetting(QStringLiteral("archive.endAfter"), QString());
            emit archivingChanged();
        }
        emitMessage(tr("Copying to the archive folder failed: %1").arg(error));
    });

    // --- Chapters ---
    connect(m_chapters, &ChaptersLoader::loaded, this, [this](qint64 id, int) {
        emit episodeChanged(int(id));
    });

    reloadQueue();
    if (m_database->setting(QStringLiteral("restore.adopt")) == QLatin1String("1")) {
        // (472) Closed right after a restore had replaced the database: the folders of another
        // phone first, the files are looked for below
        const bool adopted = adoptRestored();
        updateProtection();     // (478) the folders with audiobooks may have another path now
        if (adopted) {
            useRestoredPlaces();
            checkSecretOwners();
        }
    }
    if (relinkPending()) {
        m_relink.wanted = restoreWanted();      // (464) what is kept, until startRelink
    }
    cleanupOnStart();
    // (391, review) Blocked at once (an update at the start must not touch the half-removed
    // podcast); the removal itself continues 3 s later, not during the start itself
    {
        const int pending = m_database->setting(QStringLiteral("removing.pending"), QString()).toInt();
        if (pending > 0 && m_database->podcast(pending).id) {
            m_updater->setBlocked(pending, true);
        }
    }
    QTimer::singleShot(3000, this, &AppCore::resumeRemoval);
    // (466) "Keep it and save all episodes" ended with the app: not continued by itself, but said
    QTimer::singleShot(6000, this, &AppCore::tellInterruptedArchive);
    // (464) The app was closed while the files of a restore were looked for
    if (relinkPending()) {
        QTimer::singleShot(8000, this, [this]() {
            if (relinkPending() && !m_relink.active) {
                startRelink();
            }
        });
    }
    setupAppUpdate();
    QTimer::singleShot(60000, this, &AppCore::cleanTranscripts);        // (468)
    m_packTimer.start(45000);           // (473)
    // Not during the start itself: the backup copies the whole database
    QTimer::singleShot(20000, this, &AppCore::backupIfDue);
    QTimer::singleShot(12000, this, &AppCore::startKeepMigration);      // (398c)
    QTimer::singleShot(15000, this, &AppCore::rekeepPending);          // (488) still waiting to be kept
    QTimer::singleShot(90000, this, &AppCore::dailyEmptyFolders);       // (422)
    // (375) Playlists and covers that are missing or outdated (also after
    // the start-up clean-up): with the episodes.json timer
    markFoldersChanged(0);
}

AppCore::~AppCore()
{
    m_closing = true;   // (289) aborting downloads now must not empty the list to resume
    dropBulk();         // (488) the rest stays downloaded
    m_gpodderCancel = true;     // (421) a running gPodder search ends at the next folder
    m_emptyCancel = true;       // (431)
    // Pending episodes.json updates of archived podcasts (375: and playlists;
    // a cover fetch started now would not finish - next start)
    m_folderExtras->setCoverScaler(FolderExtras::CoverScaler());
    m_extrasAll = false;    // all podcasts: the next start does it, not the closing
    // (408, review) What the steps had not done yet waits for the next start
    // as well (it checks all podcasts); only the podcasts changed since the
    // timer are written now, as before the steps (a job already begun is finished)
    m_extrasQueue.clear();
    writeArchiveMetadata();
    flushExtrasSteps();     // (408) these
    flushMoveTail();        // (401c) what a move left for its steps
    delete m_copier;            // (472) waits for the block or the check in work
    m_copier = nullptr;
    // The workers use the database - delete them first
    m_keepPool.clear();         // (398c) only reads files
    m_keepPool.waitForDone();
    delete m_mover;         // (398) waits up to 2 s for a copy in work
    m_mover = nullptr;
    delete m_chapters;
    m_database->setUrlChanged(Database::UrlChanged());
    m_database->setGuidChanged(Database::GuidChanged());
    delete m_transcriptFetcher;     // (474)
    m_transcriptFetcher = nullptr;
    delete m_transcripts;       // (468) waits for a file being read
    m_transcripts = nullptr;
    deleteHtmlJob();
    delete m_archiver;
    delete m_sync;
    delete m_downloads;
    delete m_updater;
    delete m_notesScan;         // (1.7) uses the database
    m_notesScan = nullptr;
    delete m_folderExtras;      // (review 375) a worker, before the database
    m_folderExtras = nullptr;
    delete m_database;
    s_instance = nullptr;
}

AppCore *AppCore::instance()
{
    return s_instance;
}

QString AppCore::databasePath() const
{
    // Sailjail: ~/.local/share/harbour-sailcast/harbour-sailcast
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/sailcast.db");
}

void AppCore::openDatabase()
{
    m_databaseError.clear();
    if (!m_database->open(databasePath())) {
        m_databaseError = m_database->lastError();
        return;
    }
    // (400) The folder on the memory card, for all threads
    CardFolder::setRelative(m_database->setting(QStringLiteral("card.folder")));
    CardFolder::setPrevious(m_database->setting(QStringLiteral("card.previousFolders"))
                            .split(QLatin1Char('\n'), QString::SkipEmptyParts));
    // (304) Once with 1.4: before 302 hardly anything took the "new" flag
    // away, so months of old episodes would fill the view "New". They stay
    // unplayed (view "All unplayed"); only the flag goes.
    if (m_database->setting(QStringLiteral("migrate.newCleared14")).isEmpty()) {
        m_database->clearAllNew();
        m_database->setSetting(QStringLiteral("migrate.newCleared14"), QStringLiteral("1"));
    }
    updateProtection();     // (478) before anything may delete or move a file
}

bool AppCore::isKept(const EpisodeRow &e) const
{
    // (209) In the archive folder and named there (kept by "Save in Music"
    // or archived) - a file of "Downloads in Music" is a normal download;
    // (245) video files in the Videos folder likewise
    if (!e.downloaded || e.archiveFile.isEmpty()) {
        return false;
    }
    // (434) A file of another app taken over where it lies ("Leave where they are"): its own
    // list (not "kept by hand": an old entry there must not keep a new card download), named
    // in archiveFile - never deleted automatically, "Stop keeping" undoes it. (488) Before the download folder
    // rule: an automatic keep leaves a file there when the archive folder is on another file system
    if (keptInPlace().contains(e.id) && QFileInfo(e.downloadPath).fileName() == e.archiveFile) {
        return true;
    }
    // (418) The app's own download folder never holds an archive copy: a very
    // wide archive folder (HOME) or old root must not make a plain download
    // with a leftover archive name "kept" for good
    if (isInside(e.downloadPath, m_downloads->downloadDirectory())) {
        return false;
    }
    if (isInside(e.downloadPath, archiveRoot()) || isInside(e.downloadPath, videoRoot())) {
        return true;
    }
    // (392) Marked as kept on the memory card (cleanup leaves it alone). Own
    // list (review): archiveFile alone may be left from an earlier copy in
    // the archive or Music folder and must not make a new card download kept
    if (m_downloads->isCardPath(e.downloadPath)) {
        if (cardKept().contains(e.id)) {
            return true;
        }
        // (416b, device test 5 Dec) Kept by hand into an archive folder on the
        // card that was changed later: stays kept (only "Keep" is in the list,
        // so a new card download with a leftover archiveFile is not kept)
        if (keptByHand().contains(e.id)) {
            const QStringList oldCard = oldArchiveRoots();
            for (int i = 0; i < oldCard.size(); ++i) {
                if (isInside(e.downloadPath, oldCard.at(i))) {
                    return true;
                }
            }
        }
        return false;
    }
    // (289) Files kept under an archive folder that was changed later
    const QStringList old = oldArchiveRoots();
    for (int i = 0; i < old.size(); ++i) {
        if (isInside(e.downloadPath, old.at(i))) {
            return true;
        }
    }
    return false;
}

// (448) What the clean-up never deletes: what isKept says, and a file named in
// the archive that lies in an old archive folder on the memory card (an archive
// copy of a folder that was changed later; not "kept by hand", so isKept does
// not list it as kept). A leftover name on a plain download (the app's download
// folder, Music/Podcasts/<podcast> ...) does not protect any more.
bool AppCore::isProtectedFromCleanup(const EpisodeRow &e) const
{
    // (464) Kept in a restored backup, the mark follows (takeKeptBack)
    return (e.downloaded && keepPending(e.id)) || isProtectedByRules(e);
}

bool AppCore::isProtectedByRules(const EpisodeRow &e) const
{
    if (isKept(e)) {
        return true;
    }
    if (!e.downloaded || e.archiveFile.isEmpty()) {
        return false;
    }
    if (isInside(e.downloadPath, m_downloads->downloadDirectory())) {
        // (448, review) A podcast with an archive copy whose episode is still in
        // the app's folder (it was playing while the copy was made, or the copy
        // in the archive is shorter): the file stays until the copy is complete
        return !m_database->podcast(e.podcastId).archiveFolder.isEmpty();
    }
    const QStringList old = oldArchiveRoots();
    for (int i = 0; i < old.size(); ++i) {
        if (isInside(e.downloadPath, old.at(i))) {
            return true;
        }
    }
    return false;
}

// (482) What no deletion on request takes either (the lists, "Delete downloads",
// unsubscribe): kept, waiting for its kept mark, or an archive copy in an archive
// folder that was changed later. Not isProtectedFromCleanup: that also protects
// leftovers in the app's own folder, which would be left without an entry
bool AppCore::staysOnDelete(const EpisodeRow &e) const
{
    if (isKept(e)) {
        return true;
    }
    if (!e.downloaded) {
        return false;
    }
    if (keepPending(e.id)) {
        return true;
    }
    if (e.archiveFile.isEmpty() || isInside(e.downloadPath, m_downloads->downloadDirectory())) {
        return false;
    }
    const QStringList old = oldArchiveRoots();
    for (int i = 0; i < old.size(); ++i) {
        if (isInside(e.downloadPath, old.at(i))) {
            return true;
        }
    }
    return false;
}

// (482) Files that stayed when their podcast went: after subscribing again,
// "Rescan folder" links them, and they are kept again (takeKeptLeft)
void AppCore::rememberKeptLeft(const QStringList &paths)
{
    if (paths.isEmpty()) {
        return;
    }
    QStringList left = m_database->setting(QStringLiteral("kept.left")).split(QLatin1Char('\n'), QString::SkipEmptyParts);
    for (int i = 0; i < paths.size(); ++i) {
        if (!left.contains(paths.at(i))) {
            left.append(paths.at(i));
        }
    }
    m_database->setSetting(QStringLiteral("kept.left"), left.join(QLatin1Char('\n')));
}

void AppCore::takeKeptLeft(qint64 podcastId)
{
    QStringList left = m_database->setting(QStringLiteral("kept.left")).split(QLatin1Char('\n'), QString::SkipEmptyParts);
    if (left.isEmpty()) {
        return;
    }
    bool changed = false;
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId > 0 ? podcastId : -1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        if (left.removeAll(downloads.at(i).downloadPath) > 0) {
            setRekeep(downloads.at(i).id, true);
            changed = true;
        }
    }
    if (changed) {
        m_database->setSetting(QStringLiteral("kept.left"), left.join(QLatin1Char('\n')));
        rekeepPending();
    }
}

QStringList AppCore::oldArchiveRoots() const
{
    const QString raw = m_database->setting(QStringLiteral("archive.oldRoots"));
    return raw.isEmpty() ? QStringList() : raw.split(QLatin1Char('\n'), QString::SkipEmptyParts);
}

QString AppCore::videoRoot() const
{
    return QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + QStringLiteral("/Podcasts");
}

QString AppCore::mediaRootFor(const EpisodeRow &e) const
{
    return e.mimeType.startsWith(QLatin1String("video/")) ? videoRoot() : archiveRoot();
}

QString AppCore::musicMediaRootFor(const EpisodeRow &e) const
{
    return e.mimeType.startsWith(QLatin1String("video/")) ? videoRoot() : musicRoot();
}

bool AppCore::inMusicPlace(const QString &path, const QString &archive) const
{
    // (416) An own archive folder on the phone lies in Music, too (Sailjail);
    // on a card it is the place "card" (asked before this)
    return isInside(path, musicRoot()) || isInside(path, videoRoot())
            || (!archive.isEmpty() && !m_downloads->isCardPath(archive) && isInside(path, archive));
}

QString AppCore::archiveRoot() const
{
    const QString dir = m_database->setting(QStringLiteral("archive.dir"));
    return dir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::MusicLocation)
                           + QStringLiteral("/Podcasts")
                         : dir;
}

QString AppCore::versionText()
{
    return QStringLiteral("1.8.2");
}

QString AppCore::version() const
{
    return versionText();
}

QString AppCore::logHeader() const
{
    // The settings the player's decisions depend on - so a log tells the
    // whole story (no addresses, no account data)
    const QStringList keys {
        QStringLiteral("player.afterSingle"), QStringLiteral("player.queueMode"),
        QStringLiteral("player.remoteButtons"), QStringLiteral("player.countPlayedBelow"),
        QStringLiteral("player.skipBack"), QStringLiteral("video.mobile"),
        QStringLiteral("downloads.wifiOnly"), QStringLiteral("player.last"),
        QStringLiteral("player.autoClose"),     // (390)
        QStringLiteral("player.list"),          // (475)
        QStringLiteral("player.listEnded")      // (476)
    };
    QString header = QStringLiteral("Sailcast ") + version() + QStringLiteral(" - log of ")
                     + QDateTime::currentDateTime().toString(Qt::ISODate) + QStringLiteral("\n");
    for (const QString &key : keys) {
        const QString value = m_database->setting(key);
        header += key + QStringLiteral(" = ") + (value.isEmpty() ? QStringLiteral("(default)") : value)
                  + QStringLiteral("\n");
    }
    return header;
}

QString AppCore::logText() const
{
    // (354) The last lines only: a TextArea with the whole 512 KB is sluggish
    // (review 354: 600, a TextEdit lays out everything at once)
    return logHeader() + QStringLiteral("\n") + AppLog::tail(600);
}

// (482) The frequent feed and download errors come from core/ as fixed English
// texts; they are translated only where they are shown (stored values and the
// log stay as they are).
QString AppCore::shownError(const QString &error)
{
    static const QRegularExpression withStatus(QStringLiteral("\\(HTTP (\\d+)\\)"));
    const QString status = withStatus.match(error).captured(1);
    if (error.startsWith(QLatin1String("Wrong user name or password"))) {
        return tr("Wrong user name or password (HTTP %1)").arg(status);
    }
    if (error.startsWith(QLatin1String("Password missing"))) {
        return tr("Password missing (HTTP %1)").arg(status);
    }
    if (error.startsWith(QLatin1String("Login required (HTTP"))) {
        return tr("Login required (HTTP 401) - set user name and password");
    }
    if (error.startsWith(QLatin1String("Login required or wrong"))) {
        return tr("Login required or wrong (HTTP 401)");
    }
    if (error.startsWith(QLatin1String("Access denied"))) {
        return tr("Access denied (HTTP 403)");
    }
    if (status == QLatin1String("404") || error.endsWith(QLatin1String("server replied: Not Found"))) {
        return tr("Not found (HTTP %1)").arg(404);
    }
    // (484) The rest of what Qt says so: "Error transferring <address> - server replied: Gateway Timeout"
    const int replied = error.indexOf(QLatin1String("server replied:"));
    if (replied >= 0) {
        const QString reason = error.mid(replied + 15).simplified().left(60);
        return reason.isEmpty() ? tr("The server answered with an error")
                                : tr("The server answered with an error (%1)").arg(reason);
    }
    if (error.startsWith(QLatin1String("Not available (HTTP"))) {
        return tr("Not available (HTTP %1)").arg(status);
    }
    if (error == QLatin1String("Timeout")) {
        return tr("Timeout – the server did not answer");
    }
    if (error.startsWith(QLatin1String("Timeout or write error"))) {
        return tr("Timeout or write error - can be resumed");
    }
    if (error == QLatin1String("Not a podcast feed") || error.startsWith(QLatin1String("XML error in line"))) {
        return tr("Not a podcast feed");
    }
    return error;
}

bool AppCore::podnewsAway() const
{
    const qint64 at = m_database->setting(QStringLiteral("discover.podnewsGoneAt")).toLongLong();
    const qint64 since = QDateTime::currentMSecsSinceEpoch() / 1000 - at;
    return at > 0 && since >= 0 && since < 3 * 24 * 3600;
}

QVariantList AppCore::failedPodcasts() const
{
    QVariantList result;
    const QList<Database::FailedPodcast> list = m_database->failedPodcasts();
    for (const Database::FailedPodcast &p : list) {
        QVariantMap m;
        m.insert(QStringLiteral("podcastId"), int(p.id));
        m.insert(QStringLiteral("title"), p.name.startsWith(QStringLiteral("http")) ? UrlMask::maskText(p.name) : p.name);
        m.insert(QStringLiteral("error"), UrlMask::maskText(shownError(p.error)));
        result << m;
    }
    return result;
}

QString AppCore::saveLogText(const QString &text) const
{
    return AppLog::writeText(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), text);
}

bool AppCore::logEnabled() const
{
    return AppLog::isEnabled();
}

void AppCore::setLogEnabled(bool on)
{
    if (on == AppLog::isEnabled()) {
        return;
    }
    AppLog::setEnabled(on);
    // the switch shows what really happened (marker not written: still on)
    emit logEnabledChanged();
}

QVariantMap AppCore::anonymizedLog(const QString &text) const
{
    QList<LogScrub::Name> names;
    auto add = [&names](const QString &value, const QString &replacement, bool address) {
        if (value.trimmed().isEmpty()) {
            return;
        }
        LogScrub::Name n;
        n.text = value;
        n.replacement = replacement;
        n.address = address;
        names << n;
        if (address) {
            // (review 371) as the log writes it: long path parts and keys
            // masked (AppLog::clean)
            const QString cleaned = AppLog::clean(value);
            if (cleaned != value) {
                n.text = cleaned;
                names << n;
            }
        } else if (value.contains(QLatin1Char('"'))) {
            // qDebug() writes a title in quotes with \"
            n.text = QString(value).replace(QLatin1Char('"'), QStringLiteral("\\\""));
            names << n;
        }
    };
    // (review 371) A host that belongs to one podcast only names it
    // ("freakshow.fm", "feeds.fokus-europa.de"); shared hosts (libsyn,
    // podigee) are left to the shortening of addresses
    QHash<QString, QSet<qint64> > hostOwners;
    // (review 371) Hosting platforms, CDNs and big sites are shared with
    // podcasts that are not subscribed: never one podcast's name
    static const QStringList shared {
        QStringLiteral("libsyn.com"), QStringLiteral("podigee.io"), QStringLiteral("cloudfront.net"),
        QStringLiteral("amazonaws.com"), QStringLiteral("youtube.com"), QStringLiteral("patreon.com"),
        QStringLiteral("apple.com"), QStringLiteral("mzstatic.com"), QStringLiteral("spotify.com"),
        QStringLiteral("scdn.co"), QStringLiteral("soundcloud.com"), QStringLiteral("sndcdn.com"),
        QStringLiteral("blubrry.com"), QStringLiteral("anchor.fm"), QStringLiteral("megaphone.fm"),
        QStringLiteral("simplecast.com"), QStringLiteral("podbean.com"), QStringLiteral("buzzsprout.com"),
        QStringLiteral("transistor.fm"), QStringLiteral("captivate.fm"), QStringLiteral("acast.com"),
        QStringLiteral("art19.com"), QStringLiteral("omny.fm"), QStringLiteral("omnycontent.com"),
        QStringLiteral("audioboom.com"), QStringLiteral("spreaker.com"), QStringLiteral("podtrac.com"),
        QStringLiteral("chtbl.com"), QStringLiteral("pdst.fm"), QStringLiteral("podcastics.com"),
        QStringLiteral("letscast.fm"), QStringLiteral("podcaster.de"), QStringLiteral("podhost.de"),
        QStringLiteral("podseed.org"), QStringLiteral("podeo.co"), QStringLiteral("ausha.co"),
        QStringLiteral("feedburner.com"), QStringLiteral("google.com"), QStringLiteral("googleusercontent.com"),
        QStringLiteral("github.com"), QStringLiteral("githubusercontent.com"), QStringLiteral("wordpress.com"),
        QStringLiteral("wp.com"), QStringLiteral("squarespace.com"), QStringLiteral("substack.com"),
        QStringLiteral("akamaized.net"), QStringLiteral("fastly.net"), QStringLiteral("cdn77.org"),
        QStringLiteral("ard.de"), QStringLiteral("ardmediathek.de"), QStringLiteral("zdf.de"),
        QStringLiteral("orf.at"), QStringLiteral("br.de"), QStringLiteral("wdr.de"), QStringLiteral("ndr.de"),
        QStringLiteral("swr.de"), QStringLiteral("deutschlandfunk.de"), QStringLiteral("srf.ch"),
        QStringLiteral("bbc.co.uk"), QStringLiteral("bbci.co.uk"), QStringLiteral("npr.org"),
        QStringLiteral("heise.de"), QStringLiteral("radiofrance.fr")
    };
    auto isShared = [](const QString &host) {
        for (const QString &d : shared) {
            if (host == d || host.endsWith(QLatin1Char('.') + d)) {
                return true;
            }
        }
        return false;
    };
    // the host itself; the domain of a podcast's own website too
    auto hostsOf = [&isShared](const QString &address, bool website) {
        QStringList result;
        const QString host = QUrl(address).host().toLower();
        if (host.isEmpty() || !host.contains(QLatin1Char('.')) || isShared(host)) {
            return result;
        }
        result << host;
        const QStringList labels = host.split(QLatin1Char('.'));
        if (website && labels.size() > 2) {
            result << QStringList(labels.mid(labels.size() - 2)).join(QLatin1Char('.'));
        }
        return result;
    };
    // Podcasts: every name they go by, their folders and addresses
    const QHash<qint64, QString> musicFolders = m_database->podcastSettings(QStringLiteral("musicFolder"));
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (const PodcastRow &p : podcasts) {
        for (int i = 0; i < 3; ++i) {
            const QString address = i == 0 ? p.link : (i == 1 ? p.url : p.coverUrl);
            for (const QString &host : hostsOf(address, i == 0)) {
                hostOwners[host].insert(p.id);
            }
        }
    }
    for (auto it = hostOwners.constBegin(); it != hostOwners.constEnd(); ++it) {
        // "www.x.de" and "x.de" alike; at least "abc.de" (scrub: addresses
        // of six characters and more) - never a bare "fm"
        if (it.value().size() == 1 && it.key().length() >= 6) {
            add(it.key(), QStringLiteral("‹host of Podcast #%1›").arg(*it.value().constBegin()), true);
        }
    }
    for (const PodcastRow &p : podcasts) {
        const QString name = QStringLiteral("Podcast #%1").arg(p.id);
        add(p.title, name, false);
        add(p.feedTitle, name, false);
        add(p.customTitle, name, false);
        if (!p.title.trimmed().isEmpty()) {
            add(FileNames::safe(p.title), name, false);
        }
        add(p.archiveFolder, name, false);
        add(musicFolders.value(p.id), name, false);
        add(p.url, QStringLiteral("‹feed of %1›").arg(name), true);
        add(UrlMask::maskText(p.url), QStringLiteral("‹feed of %1›").arg(name), true);
        add(p.coverUrl, QStringLiteral("‹cover of %1›").arg(name), true);
        add(p.link, QStringLiteral("‹website of %1›").arg(name), true);
    }
    // Episodes: titles, addresses, file names (the paths go anyway)
    QSqlQuery q(m_database->handle());
    q.setForwardOnly(true);
    if (q.exec(QStringLiteral("SELECT id, title, url, image_url, link, download_path FROM episodes"))) {
        while (q.next()) {
            const QString name = QStringLiteral("Episode #%1").arg(q.value(0).toLongLong());
            add(q.value(1).toString(), name, false);
            add(q.value(2).toString(), QStringLiteral("‹%1›").arg(name), true);
            const QString address = q.value(2).toString();
            // (482) A file of the user is stored percent-encoded; QML logs it readable.
            // Not for the folder itself: replacing it would leave the names below it
            // readable, which the path rule would have removed.
            if (LocalFolders::isLocalUrl(address)) {
                add(QUrl(address).toString(), QStringLiteral("‹%1›").arg(name), true);
                add(LocalFolders::toPath(address), QStringLiteral("‹%1›").arg(name), true);
            }
            add(q.value(3).toString(), QStringLiteral("‹image of %1›").arg(name), true);
            add(q.value(4).toString(), QStringLiteral("‹website of %1›").arg(name), true);
            const QString path = q.value(5).toString();
            if (!path.isEmpty()) {
                add(QFileInfo(path).completeBaseName(), name, false);
            }
        }
    }
    QString result = LogScrub::scrub(text, names);
    // What the text shows now (review 371: not what was replaced and then
    // went with a path)
    QSet<QString> podcastIds;
    QSet<QString> episodeIds;
    static const QRegularExpression id(QStringLiteral("(Podcast|Episode) #(\\d+)"));
    QRegularExpressionMatchIterator ids = id.globalMatch(result);
    while (ids.hasNext()) {
        const QRegularExpressionMatch m = ids.next();
        (m.captured(1) == QLatin1String("Podcast") ? podcastIds : episodeIds).insert(m.captured(2));
    }
    // A note for whoever reads it: the numbers are the app's own ids
    const int firstLine = result.indexOf(QLatin1Char('\n'));
    const QString note = QStringLiteral("names replaced: \"Podcast #n\" / \"Episode #n\" are ids in the app,"
                                        " web addresses shortened to the domain\n");
    result.insert(firstLine >= 0 ? firstLine + 1 : 0, note);
    QVariantMap map;
    map.insert(QStringLiteral("text"), result);
    map.insert(QStringLiteral("podcasts"), podcastIds.size());
    map.insert(QStringLiteral("episodes"), episodeIds.size());
    return map;
}

void AppCore::reloadQueue()
{
    m_queue.clear();
    const QList<qint64> queue = m_database->queuedIds();     // (475) all lists
    for (int i = 0; i < queue.size(); ++i) {
        m_queue.insert(int(queue.at(i)));
    }
    m_lastList = m_database->setting(QStringLiteral("player.list")).toLongLong();
    if (m_lastList > 0 && m_database->listName(m_lastList).isEmpty()) {
        m_lastList = 0;
    }
    m_lastListEnded = m_lastList > 0 && m_database->setting(QStringLiteral("player.listEnded")) == QLatin1String("1");
    m_pinned.clear();
    const QList<qint64> pinned = m_database->queuePinnedIds();
    for (int i = 0; i < pinned.size(); ++i) {
        m_pinned.insert(int(pinned.at(i)));
    }
    m_autoAdded.clear();
    const QList<qint64> autoAdded = m_database->queueAutoIds();
    for (int i = 0; i < autoAdded.size(); ++i) {
        m_autoAdded.insert(int(autoAdded.at(i)));
    }
}

// (289) "n new episodes" of the update just finished
void AppCore::emitUpdateSummary()
{
    m_updateSummaryPending = false;
    if (m_updateRegular) {
        // (280) "No new episodes" instead of "0 new episodes"
        QString found = m_updateNew > 0 ? tr("%n new episodes", "", m_updateNew) : tr("No new episodes");
        // (340) The part New episodes does not show
        if (m_updateNew > 0 && m_updateNewHidden >= m_updateNew) {
            found = tr("%n new episodes, all in podcasts not shown in New", "", m_updateNew);
        } else if (m_updateNewHidden > 0) {
            found += QStringLiteral(" – ") + tr("%n of them in podcasts not shown in New", "", m_updateNewHidden);
        }
        // (355, Thomas 18 Nov) Which ones: up to three names, then "and n more"
        QString failed;
        if (m_updateFailed > 0) {
            const int shown = m_updateFailedNames.size() > 3 ? 3 : m_updateFailedNames.size();
            failed = tr("%n feeds failed", "", m_updateFailed);
            if (shown > 0) {
                failed += QStringLiteral(": ") + QStringList(m_updateFailedNames.mid(0, shown)).join(QStringLiteral(", "));
                if (m_updateFailedNames.size() > shown) {
                    failed += QStringLiteral(" ") + tr("and %n more", "", m_updateFailedNames.size() - shown);
                }
            }
        }
        emitMessage(m_updateFailed > 0 ? found + QStringLiteral(", ") + failed : found);
        if (m_updateFailedNames.size() > 10) {
            qWarning("Update: %d feeds failed in all (%d more not listed)", m_updateFailedNames.size(),
                     m_updateFailedNames.size() - 10);
        }
        // (355) The hint line on the Podcasts page shows again after an update
        emit failedPodcastsChanged();
    }
    m_updateNew = 0;
    m_updateNewHidden = 0;
    m_updateFailed = 0;
    m_updateFailedNames.clear();
    m_updateRegular = false;
}

bool AppCore::updating() const
{
    return m_updater->isBusy();
}

qreal AppCore::updateProgress() const
{
    return m_updateTotal > 0 ? qreal(m_updateDone) / qreal(m_updateTotal) : 0.0;
}

bool AppCore::syncing() const
{
    return m_sync->isRunning();
}

bool AppCore::syncConfigured() const
{
    return m_database->isSyncConfigured();
}

QString AppCore::syncAccount() const
{
    if (!m_database->isSyncConfigured()) {
        return QString();
    }
    return m_database->setting(QStringLiteral("sync.user")) + QStringLiteral(" @ ")
            + QUrl(m_database->setting(QStringLiteral("sync.server"))).host();
}

int AppCore::podcastCount() const
{
    // (390b, review) Read by bindings at every dataChanged: one count of the
    // podcasts, not stats() (a scan of all episodes)
    return m_database->subscribedPodcastCount();
}

int AppCore::queueCount() const
{
    return m_database->queueIds().size();   // the playlist alone
}

int AppCore::downloadCount() const
{
    return m_downloads->pendingIds().size();
}

// --- Feeds -------------------------------------------------------------------

void AppCore::updateAll()
{
    rescanLocal(0);     // (478)
    m_updater->updateAll();
    emit updatingChanged();
}

void AppCore::updatePodcast(int podcastId)
{
    if (isLocalPodcast(podcastId)) {    // (478) read the folder again
        rescanLocal(podcastId);
        return;
    }
    m_updater->updatePodcast(podcastId);
    emit updatingChanged();
}

void AppCore::subscribe(const QString &url, int folderId, bool hiddenFromNew, int keepNewest, const QString &location)
{
    QElapsedTimer subscribeClock;
    subscribeClock.start();
    const bool wasSubscribed = isSubscribed(url);    // (385, review) no message for a second subscribe
    const qint64 id = m_updater->subscribe(url.trimmed());
    timing(QStringLiteral("subscribe (database + start of the update)"), subscribeClock.elapsed());
    if (id < 0) {
        emitMessage(tr("Cannot subscribe: %1").arg(m_database->lastError()));
        return;
    }
    if (folderId > 0) {
        m_database->setPodcastFolder(id, folderId);
    }
    // (398b, Thomas 25 Nov) The download location chosen in the subscribe
    // dialog, before the first download can start ("" = as set globally:
    // an own choice of an earlier subscription of the same feed stays)
    if (location == QLatin1String("phone") || location == QLatin1String("music") || location == QLatin1String("card")) {
        setPodcastLocation(int(id), location);
    }
    // (343) "Show in New episodes" switched off in the subscribe dialog
    if (hiddenFromNew) {
        QList<qint64> ids = m_database->hiddenFromNew();
        if (!ids.contains(id)) {
            ids.append(id);
            m_database->setHiddenFromNew(ids);
        }
    }
    // (385) Applied after the first update (the episodes are not there yet);
    // kept in a setting in case the app ends before
    const QString keepKey = QStringLiteral("podcast.%1.keepNewest").arg(id);
    if (keepNewest >= 0 && m_database->podcast(id).episodeCount > 0) {
        // (385, review) The episodes are there already (loaded by "Listen
        // without subscribing"): no first update will come with all of them
        const int marked = m_database->markOlderPlayedLocal(id, keepNewest);
        qInfo("Subscription of podcast %lld: %d older episodes marked as listened (newest %d stay)",
              (long long)id, marked, keepNewest);
        m_database->setSetting(keepKey, QString());
    } else {
        // A choice of an earlier subscription must not apply to this one
        m_database->setSetting(keepKey, keepNewest >= 0 ? QString::number(keepNewest) : QString());
        if (keepNewest >= 0) {
            qInfo("Subscription of podcast %lld: older episodes after the first update - the newest %d stay unplayed",
                  (long long)id, keepNewest);
        }
    }
    if (!wasSubscribed) {
        m_subscribedNow.insert(int(id));
    }
    emit dataChanged();
    emit updatingChanged();
    timing(QStringLiteral("subscribe (whole call)"), subscribeClock.elapsed());
}

// (297) Everything the statistics page shows for one period. The heat map is
// always the last 53 weeks (Monday first), whatever the period.
// (329) Few queries, no ranking/categories (the full statistics take longer):
// read every time the Podcasts page becomes active
QVariantMap AppCore::listeningOverview() const
{
    QVariantMap map;
    const QDate today = QDate::currentDate();
    const QString dayFormat = QStringLiteral("yyyyMMdd");
    auto dayOf = [&dayFormat](const QDate &d) { return d.toString(dayFormat).toInt(); };
    const QList<QPair<int, qint64>> everyDay = m_database->listeningPerDay(0);
    QHash<int, qint64> allDays;
    qint64 total = 0;
    for (int i = 0; i < everyDay.size(); ++i) {
        allDays.insert(everyDay.at(i).first, everyDay.at(i).second);
        total += everyDay.at(i).second;
    }
    // Same period as listeningStatistics(7): today and the 6 days before
    qint64 week = 0;
    for (int i = 0; i < 7; ++i) {
        week += allDays.value(dayOf(today.addDays(-i)));
    }
    // Current series as in listeningStatistics: ends today or yesterday
    int current = 0;
    QDate cursor = allDays.value(dayOf(today)) > 0 ? today : today.addDays(-1);
    while (allDays.value(dayOf(cursor)) > 0) {
        ++current;
        cursor = cursor.addDays(-1);
    }
    map.insert(QStringLiteral("empty"), total <= 0);
    map.insert(QStringLiteral("weekSeconds"), double(week));
    map.insert(QStringLiteral("totalSeconds"), double(total));
    map.insert(QStringLiteral("streak"), current);
    return map;
}

QVariantMap AppCore::listeningStatistics(int days) const
{
    QVariantMap map;
    const QDate today = QDate::currentDate();
    const QString dayFormat = QStringLiteral("yyyyMMdd");
    const int fromDay = days > 0 ? today.addDays(-(days - 1)).toString(dayFormat).toInt() : 0;
    const ListeningTotals totals = m_database->listeningTotals(fromDay);
    map.insert(QStringLiteral("seconds"), double(totals.seconds));
    map.insert(QStringLiteral("saved"), double(totals.savedSeconds));
    map.insert(QStringLiteral("episodes"), totals.episodes);
    map.insert(QStringLiteral("noTime"), m_database->listenedWithoutTime());
    const ListeningSummary all = m_database->listeningSummary();
    map.insert(QStringLiteral("firstDay"), all.firstDay);
    map.insert(QStringLiteral("empty"), all.days == 0);

    // Seconds per day of the period and of the last year
    const QList<QPair<int, qint64>> perDay = m_database->listeningPerDay(fromDay);
    QHash<int, qint64> secondsOf;
    for (int i = 0; i < perDay.size(); ++i) {
        secondsOf.insert(perDay.at(i).first, perDay.at(i).second);
    }
    auto dayOf = [&dayFormat](const QDate &d) { return d.toString(dayFormat).toInt(); };

    // Course: one bar per day (7 and 30 days); "all": see below
    QVariantList bars;
    QString unit = QStringLiteral("day");
    if (days > 0) {
        for (int i = days - 1; i >= 0; --i) {
            const QDate d = today.addDays(-i);
            QVariantMap bar;
            bar.insert(QStringLiteral("seconds"), double(secondsOf.value(dayOf(d))));
            bar.insert(QStringLiteral("label"), days <= 7 ? exportLocale().dayName(d.dayOfWeek(), QLocale::ShortFormat)
                                                             : QString::number(d.day()));
            bars.append(bar);
        }
    } else if (all.firstDay > 0) {
        // (314) The unit after the length of the log: days up to two months,
        // weeks up to half a year, else months (a log of two weeks showed
        // one single bar "Nov - Nov")
        const QDate first = QDate::fromString(QString::number(all.firstDay), dayFormat);
        const qint64 span = first.daysTo(today) + 1;
        auto shortDate = [this](const QDate &d) { return exportLocale().toString(d, QStringLiteral("d MMM")); };
        if (span <= 62) {
            unit = QStringLiteral("day");
            for (QDate d = first; d <= today; d = d.addDays(1)) {
                QVariantMap bar;
                bar.insert(QStringLiteral("seconds"), double(secondsOf.value(dayOf(d))));
                bar.insert(QStringLiteral("label"), shortDate(d));
                bars.append(bar);
            }
        } else if (span <= 26 * 7) {
            unit = QStringLiteral("week");
            QDate week = first.addDays(1 - first.dayOfWeek());
            for (; week <= today; week = week.addDays(7)) {
                qint64 sum = 0;
                for (int i = 0; i < 7; ++i) {
                    const QDate d = week.addDays(i);
                    if (d >= first && d <= today) {
                        sum += secondsOf.value(dayOf(d));
                    }
                }
                QVariantMap bar;
                bar.insert(QStringLiteral("seconds"), double(sum));
                bar.insert(QStringLiteral("label"), shortDate(week < first ? first : week));
                bars.append(bar);
            }
        } else {
            unit = QStringLiteral("month");
            QDate month(first.year(), first.month(), 1);
            const QDate lastMonth(today.year(), today.month(), 1);
            while (month.addMonths(24) <= lastMonth) {
                month = month.addMonths(1);
            }
            const QDate firstMonth = month;
            for (; month <= lastMonth; month = month.addMonths(1)) {
                qint64 sum = 0;
                for (QDate d = month; d.month() == month.month() && d <= today; d = d.addDays(1)) {
                    sum += secondsOf.value(dayOf(d));
                }
                QVariantMap bar;
                bar.insert(QStringLiteral("seconds"), double(sum));
                // (323, blind test) First and last bar and every January with
                // the year: "Nov ... Nov" over 13 months did not say which
                QString label = exportLocale().monthName(month.month(), QLocale::ShortFormat);
                if (month == firstMonth || month == lastMonth || month.month() == 1) {
                    label += QLatin1Char(' ') + QString::number(month.year());
                }
                bar.insert(QStringLiteral("label"), label);
                bars.append(bar);
            }
        }
    }
    map.insert(QStringLiteral("bars"), bars);
    map.insert(QStringLiteral("barUnit"), unit);

    // Heat map: 53 weeks, Monday first, cells after today are -1
    const QDate gridStart = today.addDays(-(52 * 7 + today.dayOfWeek() - 1));
    const QList<QPair<int, qint64>> yearDays = m_database->listeningPerDay(dayOf(gridStart));
    QHash<int, qint64> yearSeconds;
    for (int i = 0; i < yearDays.size(); ++i) {
        yearSeconds.insert(yearDays.at(i).first, yearDays.at(i).second);
    }
    QVariantList heat;
    for (int w = 0; w < 53; ++w) {
        for (int d = 0; d < 7; ++d) {
            const QDate date = gridStart.addDays(w * 7 + d);
            heat.append(date > today ? -1.0 : double(yearSeconds.value(dayOf(date))));
        }
    }
    map.insert(QStringLiteral("heat"), heat);
    // Month names under the heat map: the week in which a month starts
    QVariantList heatMonths;
    for (int w = 0; w < 53; ++w) {
        const QDate monday = gridStart.addDays(w * 7);
        if (w == 0 || monday.month() != monday.addDays(-7).month()) {
            QVariantMap m;
            m.insert(QStringLiteral("week"), w);
            m.insert(QStringLiteral("label"), exportLocale().monthName(monday.month(), QLocale::ShortFormat));
            heatMonths.append(m);
        }
    }
    map.insert(QStringLiteral("heatMonths"), heatMonths);

    // Series (from all days of the period, in the order of the days)
    int longest = 0;
    int run = 0;
    QDate previous;
    qint64 weekdays[7] = {0, 0, 0, 0, 0, 0, 0};
    qint64 bestDaySeconds = 0;
    int bestDay = 0;
    qint64 sum = 0;
    for (int i = 0; i < perDay.size(); ++i) {
        const QDate d = QDate::fromString(QString::number(perDay.at(i).first), dayFormat);
        if (!d.isValid()) {
            continue;
        }
        run = (previous.isValid() && previous.daysTo(d) == 1) ? run + 1 : 1;
        longest = qMax(longest, run);
        previous = d;
        weekdays[d.dayOfWeek() - 1] += perDay.at(i).second;
        sum += perDay.at(i).second;
        if (perDay.at(i).second > bestDaySeconds) {
            bestDaySeconds = perDay.at(i).second;
            bestDay = perDay.at(i).first;
        }
    }
    // Current series: ends today, or yesterday (the day is not over yet)
    // (322) Not limited to the chosen period: "current" is a fact about today,
    // "record" the longest series of the whole log (the other tiles follow the period)
    int current = 0;
    {
        QHash<int, qint64> allDays;
        const QList<QPair<int, qint64>> everyDay = m_database->listeningPerDay(0);
        for (int i = 0; i < everyDay.size(); ++i) {
            allDays.insert(everyDay.at(i).first, everyDay.at(i).second);
        }
        QDate cursor = allDays.contains(dayOf(today)) ? today : today.addDays(-1);
        while (allDays.value(dayOf(cursor)) > 0) {
            ++current;
            cursor = cursor.addDays(-1);
        }
    }
    longest = qMax(longest, all.longestStreak);
    int periodDays = days;
    if (days == 0 && all.firstDay > 0) {
        periodDays = int(QDate::fromString(QString::number(all.firstDay), dayFormat).daysTo(today)) + 1;
    }
    map.insert(QStringLiteral("longestStreak"), longest);
    map.insert(QStringLiteral("currentStreak"), current);
    map.insert(QStringLiteral("activeDays"), perDay.size());
    map.insert(QStringLiteral("activePercent"), periodDays > 0 ? qRound(100.0 * perDay.size() / periodDays) : 0);
    map.insert(QStringLiteral("perActiveDay"), perDay.isEmpty() ? 0.0 : double(sum) / perDay.size());
    QVariantList weekdayList;
    int favourite = -1;
    qint64 favouriteSeconds = 0;
    for (int i = 0; i < 7; ++i) {
        QVariantMap w;
        w.insert(QStringLiteral("seconds"), double(weekdays[i]));
        w.insert(QStringLiteral("label"), exportLocale().dayName(i + 1, QLocale::ShortFormat));
        weekdayList.append(w);
        if (weekdays[i] > favouriteSeconds) {
            favouriteSeconds = weekdays[i];
            favourite = i;
        }
    }
    map.insert(QStringLiteral("weekdays"), weekdayList);
    map.insert(QStringLiteral("favouriteWeekday"), favourite >= 0 ? exportLocale().dayName(favourite + 1, QLocale::LongFormat) : QString());

    // Records
    map.insert(QStringLiteral("bestDaySeconds"), double(bestDaySeconds));
    map.insert(QStringLiteral("bestDay"), bestDay > 0
               ? exportLocale().toString(QDate::fromString(QString::number(bestDay), dayFormat), xr("d MMM")) : QString());
    // (324, code review) "Most listened episode" is no longer shown (315):
    // its query is gone

    // Per podcast, folder and category
    // (324, code review) The category names from the cache file once per
    // calculation (it read and parsed the file for every podcast and category)
    const QList<FyydCategory> categoryTree = m_discoverFyyd->cachedCategories();
    QHash<QString, QString> topLabels;
    auto topLabel = [this, &categoryTree, &topLabels](const QString &top) {
        if (!topLabels.contains(top)) {
            topLabels.insert(top, categoryLabelsIn(QStringList(top), categoryTree).value(0, top));
        }
        return topLabels.value(top);
    };
    const QList<ListeningRank> ranking = m_database->listeningRanking(fromDay);
    QHash<qint64, PodcastRow> podcasts;
    const QList<PodcastRow> rows = m_database->podcasts();
    for (int i = 0; i < rows.size(); ++i) {
        podcasts.insert(rows.at(i).id, rows.at(i));
    }
    QHash<qint64, QString> folderNames;
    const QList<FolderRow> folders = m_database->folders();
    for (int i = 0; i < folders.size(); ++i) {
        folderNames.insert(folders.at(i).id, folders.at(i).name);
    }
    QVariantList rankList;
    QHash<QString, qint64> byFolder;
    QHash<QString, qint64> byMain;
    QHash<QString, double> byAll;     // (297) shared equally between the categories of a podcast
    const QString none = xr("No category");
    for (int i = 0; i < ranking.size(); ++i) {
        const ListeningRank &r = ranking.at(i);
        const bool exists = podcasts.contains(r.podcastId);
        const PodcastRow p = podcasts.value(r.podcastId);
        QVariantMap item;
        item.insert(QStringLiteral("podcastId"), r.podcastId);
        item.insert(QStringLiteral("title"), exists ? p.title : r.title);
        item.insert(QStringLiteral("coverUrl"), exists ? p.coverUrl : QString());
        item.insert(QStringLiteral("seconds"), double(r.seconds));
        item.insert(QStringLiteral("exists"), exists && !p.provisional);
        rankList.append(item);
    }
    // The folder and category sums use all podcasts of the log, not only the first 50
    const QList<ListeningRank> everyone = m_database->listeningRanking(fromDay, 100000);
    for (int i = 0; i < everyone.size(); ++i) {
        const ListeningRank &r = everyone.at(i);
        if (!podcasts.contains(r.podcastId)) {
            byFolder[xr("Gone podcasts")] += r.seconds;
            byMain[none] += r.seconds;
            byAll[none] += double(r.seconds);
            continue;
        }
        const PodcastRow &p = podcasts[r.podcastId];
        byFolder[p.folderId > 0 && folderNames.contains(p.folderId) ? folderNames.value(p.folderId) : xr("Other podcasts")] += r.seconds;
        QStringList tops;
        for (int c = 0; c < p.categories.size(); ++c) {
            const QString top = p.categories.at(c).trimmed().section(QLatin1Char('/'), 0, 0);
            if (!top.isEmpty() && !tops.contains(top)) {
                tops.append(top);
            }
        }
        if (tops.isEmpty()) {
            byMain[none] += r.seconds;
            byAll[none] += r.seconds;
            continue;
        }
        byMain[topLabel(tops.first())] += r.seconds;
        for (int t = 0; t < tops.size(); ++t) {
            byAll[topLabel(tops.at(t))] += double(r.seconds) / tops.size();
        }
    }
    auto toList = [](const QHash<QString, double> &hash) {
        QList<QPair<double, QString>> sorted;
        for (QHash<QString, double>::const_iterator it = hash.constBegin(); it != hash.constEnd(); ++it) {
            sorted.append(qMakePair(it.value(), it.key()));
        }
        std::sort(sorted.begin(), sorted.end(), [](const QPair<double, QString> &a, const QPair<double, QString> &b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        QVariantList list;
        for (int i = 0; i < sorted.size(); ++i) {
            QVariantMap item;
            item.insert(QStringLiteral("label"), sorted.at(i).second);
            item.insert(QStringLiteral("seconds"), sorted.at(i).first);
            list.append(item);
        }
        return list;
    };
    map.insert(QStringLiteral("ranking"), rankList);
    QHash<QString, double> folderSeconds;
    for (QHash<QString, qint64>::const_iterator it = byFolder.constBegin(); it != byFolder.constEnd(); ++it) {
        folderSeconds.insert(it.key(), double(it.value()));
    }
    QHash<QString, double> mainSeconds;
    for (QHash<QString, qint64>::const_iterator it = byMain.constBegin(); it != byMain.constEnd(); ++it) {
        mainSeconds.insert(it.key(), double(it.value()));
    }
    map.insert(QStringLiteral("folders"), toList(folderSeconds));
    map.insert(QStringLiteral("categoriesMain"), toList(mainSeconds));
    map.insert(QStringLiteral("categoriesAll"), toList(byAll));
    return map;
}

void AppCore::resetListeningStatistics()
{
    if (m_database->replaceListeningLog(QList<ListeningEntry>())) {
        emit dataChanged();
    }
}

void AppCore::resetListeningOf(int podcastId)
{
    if (m_database->deleteListeningOfPodcast(podcastId)) {
        emit dataChanged();
    }
}

QVariantMap AppCore::podcastStats(int podcastId) const
{
    QVariantMap map;
    const PodcastRow p = m_database->podcast(podcastId);
    map.insert(QStringLiteral("listened"), double(p.listenedSeconds));
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    int started = 0;
    int downloads = 0;
    qint64 bytes = 0;
    QList<qint64> dates;
    for (const EpisodeRow &e : episodes) {
        if (e.played || e.position > 0) {
            ++started;
        }
        if (e.downloaded) {
            ++downloads;
            bytes += QFileInfo(e.downloadPath).size();
        }
        if (e.published > 0) {
            dates.append(e.published);
        }
    }
    map.insert(QStringLiteral("started"), started);
    map.insert(QStringLiteral("downloads"), downloads);
    map.insert(QStringLiteral("bytes"), double(bytes));

    const QVariantMap rhythm = rhythmOf(dates);
    map.insert(QStringLiteral("rhythm"), rhythm.value(QStringLiteral("rhythm")));
    map.insert(QStringLiteral("next"), rhythm.value(QStringLiteral("next")));
    return map;
}

QVariantMap AppCore::rhythmOf(QList<qint64> dates) const
{
    QVariantMap map;
    // Rhythm from the last up to 10 intervals: the median, and whether most
    // intervals are near it (within 30 %)
    std::sort(dates.begin(), dates.end(), std::greater<qint64>());
    QList<double> days;
    for (int i = 0; i + 1 < dates.size() && days.size() < 10; ++i) {
        const double d = double(dates.at(i) - dates.at(i + 1)) / 86400.0;
        if (d > 0.1) {
            days.append(d);
        }
    }
    QString rhythm;
    qint64 next = 0;
    if (days.size() >= 3) {
        QList<double> sorted = days;
        std::sort(sorted.begin(), sorted.end());
        const double median = sorted.at(sorted.size() / 2);
        int near = 0;
        for (int i = 0; i < days.size(); ++i) {
            near += qAbs(days.at(i) - median) <= median * 0.3 + 0.5 ? 1 : 0;
        }
        const bool regular = near * 10 >= days.size() * 6;
        // The usual weekday (local time), when at least 70 % of the last
        // episodes share it
        QHash<int, int> weekdays;
        const int look = qMin(dates.size(), 8);
        for (int i = 0; i < look; ++i) {
            weekdays[QDateTime::fromMSecsSinceEpoch(dates.at(i) * 1000).date().dayOfWeek()] += 1;
        }
        int weekday = 0;
        for (QHash<int, int>::const_iterator it = weekdays.constBegin(); it != weekdays.constEnd(); ++it) {
            if (it.value() * 10 >= look * 7) {
                weekday = it.key();
            }
        }
        const QString day = weekday > 0 ? exportLocale().dayName(weekday, QLocale::LongFormat) : QString();
        if (!regular) {
            rhythm = xr("irregular");
        } else if (median <= 1.5) {
            rhythm = xr("daily");
        } else if (median >= 5.5 && median <= 8.5) {
            rhythm = day.isEmpty() ? xr("weekly") : xr("weekly, %1").arg(day);
        } else if (median >= 12 && median <= 16) {
            rhythm = day.isEmpty() ? xr("every 2 weeks") : xr("every 2 weeks, %1").arg(day);
        } else if (median >= 26 && median <= 35) {
            rhythm = xr("monthly");
        } else if (median > 16 && qAbs(median / 7.0 - qRound(median / 7.0)) <= 0.15) {
            rhythm = xr("every %n weeks", "", qRound(median / 7.0));
        } else {
            rhythm = xr("every %n days", "", qRound(median));
        }
        if (regular) {
            const qint64 estimate = dates.first() + qint64(median * 86400.0);
            // Not when it is overdue already (a pause, or the end)
            if (estimate * 1000 >= QDateTime::currentMSecsSinceEpoch() - 86400000LL) {
                next = estimate * 1000;
            }
        }
    }
    map.insert(QStringLiteral("rhythm"), rhythm);
    map.insert(QStringLiteral("next"), double(next));
    return map;
}

QStringList AppCore::categoryLabels(const QStringList &categories) const
{
    return categoryLabelsIn(categories, m_discoverFyyd->cachedCategories());
}

QStringList AppCore::categoryLabelsIn(const QStringList &categories, const QList<FyydCategory> &tree, bool exportLang) const
{
    // (454) For an export the chosen language counts ("" = as the phone)
    const bool german = exportLang && !m_exportLang.isEmpty() ? m_exportLang == QLatin1String("de")
                                                              : QLocale::system().language() == QLocale::German;
    auto label = [&tree, german](const QString &name, bool sub) {
        for (int i = 0; i < tree.size(); ++i) {
            if ((tree.at(i).parentId != 0) == sub && Fyyd::normalized(tree.at(i).name) == Fyyd::normalized(name)) {
                return german && !tree.at(i).nameDe.isEmpty() ? tree.at(i).nameDe : tree.at(i).name;
            }
        }
        return name;
    };
    QStringList tops;
    QStringList result;
    for (int i = 0; i < categories.size(); ++i) {
        const QString c = categories.at(i).trimmed();
        if (c.contains(QLatin1Char('/'))) {
            tops.append(c.section(QLatin1Char('/'), 0, 0));
        }
    }
    for (int i = 0; i < categories.size(); ++i) {
        const QString c = categories.at(i).trimmed();
        if (c.isEmpty()) {
            continue;
        }
        QString text;
        if (c.contains(QLatin1Char('/'))) {
            text = label(c.section(QLatin1Char('/'), 0, 0), false) + QStringLiteral(" / ")
                    + label(c.section(QLatin1Char('/'), 1), true);
        } else if (!tops.contains(c)) {
            text = label(c, false);
        }
        if (!text.isEmpty() && !result.contains(text)) {
            result.append(text);
        }
    }
    return result;
}

// (438) The own names of the languages (also for interests())
struct Language { const char *code; const char *name; };
static const Language codes[] = {
    { "de", "Deutsch" }, { "en", "English" }, { "fr", "Français" }, { "es", "Español" },
    { "it", "Italiano" }, { "nl", "Nederlands" }, { "pt", "Português" }, { "pl", "Polski" },
    { "sv", "Svenska" }, { "da", "Dansk" }, { "no", "Norsk" }, { "fi", "Suomi" },
    { "cs", "Čeština" }, { "hu", "Magyar" }, { "hr", "Hrvatski" }, { "sl", "Slovenščina" },
    { "sk", "Slovenčina" }, { "ro", "Română" }, { "tr", "Türkçe" }, { "el", "Ελληνικά" },
    { "ru", "Русский" }, { "uk", "Українська" }, { "ja", "日本語" }, { "zh", "中文" } };

QString AppCore::languageName(const QString &code) const
{
    // (438) Without interests(): it builds the whole listening profile (about 140 ms),
    // which the HTML export paid for every podcast. Unknown codes stay as they are
    // (interests() adds them as their own name).
    const QString c = code.trimmed().toLower().section(QLatin1Char('-'), 0, 0).section(QLatin1Char('_'), 0, 0);
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
        if (c == QLatin1String(codes[i].code)) {
            return QString::fromUtf8(codes[i].name);
        }
    }
    return code;
}

void AppCore::subscribePodcast(int podcastId)
{
    const PodcastRow p = m_database->podcast(podcastId);
    if (p.id > 0 && p.provisional) {
        subscribe(p.url);
    }
}

void AppCore::listenWithoutSubscribing(const QString &url, const QString &title, const QString &guid)
{
    const QString address = FeedProbe::normalize(url);
    qint64 id = m_database->findPodcast(address);
    if (id >= 0 && m_database->podcast(id).episodeCount > 0) {
        // Subscribed, or listened to before: there already
        const qint64 episodeId = guid.isEmpty() ? -1 : m_database->findEpisodeByGuid(id, guid);
        if (!guid.isEmpty() && episodeId < 0 && m_database->podcast(id).provisional) {
            // A newer episode than the stored ones: load the feed again
            m_previews.insert(id, guid);
            m_updater->updatePodcast(id);
            return;
        }
        emit previewReady(int(id), int(episodeId));
        return;
    }
    if (id < 0) {
        id = m_database->addPodcast(address, title, false, true);
    }
    if (id < 0) {
        emit previewFailed(m_database->lastError());
        return;
    }
    m_previews.insert(id, guid);
    m_updater->updatePodcast(id);
}

// Removes a podcast listened to without subscribing (147): its downloads
// (not files in the archive), settings and the row - no message, no sync
void AppCore::removeProvisional(qint64 podcastId)
{
    // (320, code review) Subscribed since: nothing to remove
    if (!m_database->podcast(podcastId).provisional) {
        return;
    }
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    QSet<QString> folders;
    const QString podcastTitle = m_database->podcast(podcastId).title;
    // (388, SD step 4) A download on a memory card: nothing is removed by
    // itself (files are never deleted automatically there, and the entry
    // would be lost with the row). The podcast stays until the user decides.
    for (int i = 0; i < downloads.size(); ++i) {
        if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
            qInfo("Not subscribed for 30 days: \"%s\" has downloads on the memory card - not removed", qPrintable(podcastTitle));
            return;
        }
    }
    QStringList keptPaths;
    for (int i = 0; i < downloads.size(); ++i) {
        if (staysOnDelete(downloads.at(i))) {
            keptPaths.append(downloads.at(i).downloadPath);
        } else {
            LocalFolders::removeFile(downloads.at(i).downloadPath);
            folders.insert(QFileInfo(downloads.at(i).downloadPath).absolutePath());
            // (374) Every automatic deletion is in the log
            qInfo("Not subscribed for 30 days: deleted \"%s\" - \"%s\"",
                  qPrintable(podcastTitle), qPrintable(downloads.at(i).title));
        }
    }
    rememberKeptLeft(keptPaths);    // (482)
    m_folderExtras->update(podcastId);    // (375) the playlist without the deleted files
    removeEmptyFolders(folders);
    m_database->removePodcast(podcastId, false);
    m_transcriptCleaner->start();     // (468)
    m_database->removeSettings(QStringLiteral("podcast.%1.").arg(podcastId));
    emit favoritesChanged(0);   // (445, review) cascade; harmless when there were none
}

void AppCore::unsubscribe(int podcastId)
{
    if (m_restoring) {
        return;     // (472)
    }
    // (391) One removal at a time, in slices; another one asked for meanwhile
    // (a folder with several podcasts) waits and starts when this one is done
    if (m_removal.active) {
        if (m_removal.podcastId != podcastId && !m_removalWaiting.contains(podcastId)) {
            m_removalWaiting.append(podcastId);
        }
        return;
    }
    m_subscribedNow.remove(podcastId);    // (385, review)
    // (320, code review) The episode in the player: its file would go and the
    // player would hold an episode that no longer exists (same rule as for
    // deleting a download, 289)
    if (m_currentEpisode > 0 && m_database->episode(m_currentEpisode).podcastId == podcastId) {
        const QString why = tr("Cannot unsubscribe while an episode of this podcast is loaded in the player");
        if (m_removalBatch) {
            m_removalNote = why;    // (482) at the end
        } else {
            emitMessage(why);
        }
        startNextWaiting();
        return;
    }
    forgetLocalBook(podcastId);     // (478) not found again by the next scan
    // (398) A move of its downloads stops; a copy that is ready is refused
    // (DownloadMover::onReady), the source files are handled below as always
    if (podcastMoving(podcastId)) {
        m_mover->stop(MoveSummary::Unsubscribed);
    }
    flushArchiveMetadata(podcastId);
    // (466, review) Its copy to the archive folder ends, too: as cancelled, not with failures
    if (m_archivingId == podcastId) {
        m_archiveCancelled = true;
        m_archiveEndAfter = false;
        m_database->setSetting(QStringLiteral("archive.endAfter"), QString());
    }
    // Running downloads of the podcast end first
    const QList<qint64> pending = m_downloads->pendingIds();
    for (int i = 0; i < pending.size(); ++i) {
        if (m_database->episode(pending.at(i)).podcastId == podcastId) {
            cancelDownload(int(pending.at(i)));
        }
    }
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    // (480, review) What is kept is asked first: on a card the marks below are what says so
    // (asked after them, the files just kept with "Keep downloads" were deleted)
    QSet<qint64> kept;
    QStringList keptPaths;
    for (int i = 0; i < downloads.size(); ++i) {
        if (staysOnDelete(downloads.at(i))) {
            kept.insert(downloads.at(i).id);
            keptPaths.append(downloads.at(i).downloadPath);
        }
    }
    rememberKeptLeft(keptPaths);    // (482)
    // (398b, review) The marks of its episodes go now: episode ids can be
    // used again by a later subscription (INTEGER PRIMARY KEY)
    for (int i = 0; i < downloads.size(); ++i) {
        setKeptByHand(downloads.at(i).id, false, false);
        setCardKept(downloads.at(i).id, false);
        setRekeep(downloads.at(i).id, false);   // (482)
    }
    saveKeptByHand();
    QSet<QString> folders;
    int onMissingCard = 0;
    QList<qint64> cardIds;
    for (int i = 0; i < downloads.size(); ++i) {
        // Files in the archive stay, normal downloads are deleted (209: also
        // those in Music by "Downloads in Music")
        if (!kept.contains(downloads.at(i).id)) {
            // (380) Files on a memory card that is not there stay on the card
            if (m_downloads->isCardPath(downloads.at(i).downloadPath)
                    && m_downloads->storageMissing(downloads.at(i).downloadPath)) {
                ++onMissingCard;
                continue;
            }
            // (389) On a card that is there a worker removes them (the GUI
            // thread does not touch a card)
            if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
                cardIds.append(downloads.at(i).id);
                continue;
            }
            LocalFolders::removeFile(downloads.at(i).downloadPath);
            folders.insert(QFileInfo(downloads.at(i).downloadPath).absolutePath());
        }
    }
    if (onMissingCard > 0) {
        noteCard(QStringLiteral("%1 file(s) stay on the memory card (card not available)").arg(onMissingCard));
        emitMessage(tr("%n files stay on the memory card (card not available)", "", onMissingCard));
    }
    // (389) Card files: entries read now, the worker starts when the podcast is
    // really gone. No playlist update for the card folder (the GUI thread does
    // not touch the card; the worker removes the playlist with the folder).
    const QList<CardEntry> cardEntries = m_downloads->prepareCardRemoval(cardIds);
    if (cardIds.isEmpty()) {
        m_folderExtras->update(podcastId);    // (375) the playlist without the deleted files
    }
    removeEmptyFolders(folders);
    if (!m_database->podcast(podcastId).id) {
        startNextWaiting();
        return;
    }
    m_removal = RemovalJob();
    m_removal.cardEntries = cardEntries;
    startRemoval(podcastId, false);
}

// (391) The removal itself: the sync removal is queued first (an outbox entry
// only), then the episodes go in slices of a few dozen (one slice per event
// loop turn with a short pause, so frames are painted), the podcast row last.
// "removing.pending" lets the next start finish it after a kill.
void AppCore::startRemoval(int podcastId, bool resumed)
{
    m_removal.active = true;
    if (m_removalBatch) {
        ++m_removalNumber;      // (482)
    }
    m_removal.podcastId = podcastId;
    m_removal.title = m_database->podcast(podcastId).title;
    m_removalTitle = m_removal.title;
    m_removal.local = LocalFolders::isLocalUrl(m_database->podcast(podcastId).url);
    m_removal.resumed = resumed;
    m_removal.slices = 0;
    m_removal.episodes = 0;
    m_removal.limit = 40;
    m_removal.totalMs = 0;
    m_removal.maxMs = 0;
    m_removal.wall.start();
    if (!resumed) {
        m_database->queuePodcastRemoval(podcastId);    // before any slice (a sync must not bring it back)
    }
    m_updater->setBlocked(podcastId, true);
    // (391, review) Its playlist entries go first (one small DELETE): the player must not
    // advance into an episode the next slice deletes, no download may start for it
    m_database->queueRemovePodcast(podcastId);
    for (int i = m_startQueue.size() - 1; i >= 0; --i) {
        if (m_database->episode(m_startQueue.at(i)).podcastId == podcastId) {
            m_startQueue.removeAt(i);
        }
    }
    reloadQueue();
    emit queueChanged();
    m_database->setSetting(QStringLiteral("removing.pending"), QString::number(podcastId));
    qInfo("Unsubscribe: removing \"%s\" (podcast %d) in slices%s", qPrintable(m_removal.title), podcastId,
          resumed ? " (finishing a removal from the last run)" : "");
    emit removingChanged();
    if (!m_removalTimer) {
        m_removalTimer = new QTimer(this);
        m_removalTimer->setSingleShot(true);
        connect(m_removalTimer, &QTimer::timeout, this, &AppCore::removalSlice);
    }
    m_removalTimer->start(20);
}

void AppCore::removalSlice()
{
    if (!m_removal.active) {
        return;
    }
    QElapsedTimer clock;
    clock.start();
    const int n = m_database->removeEpisodeSlice(m_removal.podcastId, m_removal.limit);
    const qint64 ms = clock.elapsed();
    if (n < 0) {
        // Aborted: the podcast stays, sync gets its "add" back, no retry by itself
        qWarning("Unsubscribe: slice failed for podcast %d: %s", m_removal.podcastId, qPrintable(m_database->lastError()));
        abortRemoval(m_database->lastError());
        return;
    }
    ++m_removal.slices;
    m_removal.episodes += n;
    m_removal.totalMs += ms;
    m_removal.maxMs = qMax(m_removal.maxMs, ms);
    if (m_timing) {
        qWarning("TIMING unsubscribe slice %d: %d episodes, %lld ms (limit %d)", m_removal.slices, n, ms, m_removal.limit);
    }
    // Count tuned by the time: about 8 ms a slice, never below 5 or above 200 episodes
    if (ms > 30) {
        m_removal.limit = qMax(5, m_removal.limit / 2);
    } else if (ms < 6 && n >= m_removal.limit) {
        m_removal.limit = qMin(200, m_removal.limit + m_removal.limit / 2);
    }
    if (n == 0) {
        finishRemoval();
        return;
    }
    m_removalTimer->start(15);
}

void AppCore::finishRemoval()
{
    const int podcastId = m_removal.podcastId;
    m_downloads->dismissVanished(podcastId);     // (392, review)
    const QString title = m_removal.title;
    const bool local = m_removal.local;
    // The podcast row last (never subscribed: nothing for the sync server, 147 –
    // the removal was queued before the slices)
    // (391, review) A row that is already gone (sync of another device, a failed preview) is success
    if (!m_database->removePodcast(podcastId, false) && m_database->podcast(podcastId).id) {
        qWarning("[AppCore] Unsubscribe %d failed: %s", podcastId, qPrintable(m_database->lastError()));
        abortRemoval(m_database->lastError());
        return;
    }
    m_downloads->removeCardFilesInBackground(m_removal.cardEntries);
    m_updater->setPassword(podcastId, QString());
    m_downloads->setPassword(podcastId, QString());
    // (391, review) Still blocked for a while: a late reply of a running job must not write into
    // the deleted (or, with a reused id, a new) podcast
    QTimer::singleShot(60000, this, [this, podcastId]() {
        if (!(m_removal.active && m_removal.podcastId == podcastId)) {
            m_updater->setBlocked(podcastId, false);
        }
    });
    m_autoWaitingCard.remove(podcastId);    // (388, review)
    emit cardNoticesChanged();              // (388, review) its notice is gone (cardNotices() skips it)
    emit bookmarksChanged(0);   // its bookmarks went with its episodes
    emit favoritesChanged(0);   // (445) and its favorites
    m_database->removeSettings(QStringLiteral("podcast.%1.").arg(podcastId));
    m_database->removeSettings(QStringLiteral("removing.pending"));
    m_metadataDirty.remove(podcastId);
    m_noFolderLogged.remove(podcastId);
    // (391) The success is in the log (4.335: there was no line)
    qInfo("Unsubscribed \"%s\" (podcast %d): %d episodes removed in %d slices, %lld ms in slices (longest %lld ms), %lld ms in all",
          qPrintable(title), podcastId, m_removal.episodes, m_removal.slices, m_removal.totalMs, m_removal.maxMs,
          m_removal.wall.elapsed());
    m_removal = RemovalJob();
    pruneLocalRoots();      // (478)
    reloadQueue();
    emit removingChanged();
    emit podcastRemoved(podcastId);
    emit listsChanged();              // (476) it may have been in a rule
    m_transcriptCleaner->start();     // (468)
    emit dataChanged();
    emit queueChanged();
    // (479) A folder of the user was not subscribed to, and its files stay
    if (m_removalBatch) {       // (482) one message for the whole series
        ++m_removalDone;
        m_removalDoneLocal += local ? 1 : 0;
    } else {
        emitMessage(local ? tr("Removed from Sailcast: %1").arg(title) : tr("Unsubscribed: %1").arg(title));
    }
    // (391) "Delete right after listening" waited for the end of the removal
    // (releases the hold of the unsubscribe flow, runs what was due)
    holdCleanup(false);
    // The next one asked for meanwhile
    startNextWaiting();
}

void AppCore::unsubscribeMany(const QVariantList &podcastIds)
{
    if (podcastIds.size() > 1 && !m_removal.active && m_removalStarting == 0 && m_removalWaiting.isEmpty()) {
        m_removalBatch = true;
        m_removalBatchFilling = true;
        m_removalTotal = podcastIds.size();
        m_removalNumber = 0;
        m_removalDone = 0;
        m_removalDoneLocal = 0;
        m_removalNote.clear();
    }
    for (int i = 0; i < podcastIds.size(); ++i) {
        unsubscribe(podcastIds.at(i).toInt());
    }
    if (m_removalBatchFilling) {
        m_removalBatchFilling = false;
        startNextWaiting();         // (482) none started: the series ends here
        emit removingChanged();
    }
}

void AppCore::endRemovalBatch()
{
    if (!m_removalBatch || m_removalBatchFilling) {
        return;
    }
    m_removalBatch = false;
    emit removingChanged();
    QString text = m_removalDone == 0 ? QString()
                 : m_removalDoneLocal == 0 ? tr("Unsubscribed from %n podcasts", "", m_removalDone)
                                           : tr("%n removed from Sailcast", "", m_removalDone);
    if (!m_removalNote.isEmpty()) {
        text += (text.isEmpty() ? QString() : QStringLiteral(" · ")) + m_removalNote;
    }
    if (!text.isEmpty()) {
        emitMessage(text);
    }
}

// (391, review) The next waiting unsubscribe; when it returns early (player, gone), the one after it
void AppCore::startNextWaiting()
{
    if (m_removal.active) {
        return;
    }
    while (!m_removalWaiting.isEmpty()) {
        const int next = m_removalWaiting.takeFirst();
        if (m_database->podcast(next).id) {
            ++m_removalStarting;
            QTimer::singleShot(50, this, [this, next]() {
                --m_removalStarting;
                // (415) The database may have been replaced in these 50 ms
                // (no longer: a restore waits for this) - the id is checked again
                if (!m_database->podcast(next).id) {
                    startNextWaiting();
                    return;
                }
                unsubscribe(next);
            });
            return;
        }
    }
    if (m_removalStarting == 0) {
        endRemovalBatch();      // (482)
    }
}

bool AppCore::removalOrMoveBusy() const
{
    return bulkBusy() || m_removal.active || m_removalStarting > 0 || !m_removalWaiting.isEmpty()
            || (m_mover && m_mover->isRunning()) || !m_tailPodcasts.isEmpty();
}

// (391, review) A removal that cannot finish: the podcast stays (half emptied, the next
// update refills it); the sync gets its "add" back; nothing is retried by itself
void AppCore::abortRemoval(const QString &error)
{
    const int id = m_removal.podcastId;
    if (m_removalBatch) {
        m_removalNote = tr("Cannot unsubscribe: %1").arg(error);     // (482)
    } else {
        emitMessage(tr("Cannot unsubscribe: %1").arg(error));
    }
    m_database->queuePodcastRemovalUndo(id);
    m_database->removeSettings(QStringLiteral("removing.pending"));
    m_updater->setBlocked(id, false);
    m_removal = RemovalJob();
    reloadQueue();
    emit removingChanged();
    emit dataChanged();
    emit queueChanged();
    holdCleanup(false);
    startNextWaiting();
}

// (391) After a kill in the middle of a removal: finished once per start
// (the files were deleted before the first slice, only rows are left)
void AppCore::resumeRemoval()
{
    if (m_restoring) {      // (472)
        QTimer::singleShot(5000, this, &AppCore::resumeRemoval);
        return;
    }
    const int id = m_database->setting(QStringLiteral("removing.pending"), QString()).toInt();
    if (id <= 0) {
        return;
    }
    if (!m_database->podcast(id).id) {
        m_database->removeSettings(QStringLiteral("removing.pending"));
        return;
    }
    if (m_removal.active) {
        // (391, review) the user started another one in the first seconds: this one waits
        if (m_removal.podcastId != id && !m_removalWaiting.contains(id)) {
            m_removalWaiting.append(id);
        }
        return;
    }
    m_removal = RemovalJob();
    startRemoval(id, true);
}

void AppCore::checkFeed(const QString &url)
{
    m_probe->check(url);
}

bool AppCore::searchAvailable() const
{
    return m_index->isAvailable();
}

void AppCore::searchPodcasts(const QString &term)
{
    m_index->search(term);
}

QVariantMap AppCore::podcastMap(const PodcastSearchResult &r) const
{
    QVariantMap map;
    map.insert(QStringLiteral("title"), r.title);
    map.insert(QStringLiteral("author"), r.author);
    map.insert(QStringLiteral("url"), r.url);
    map.insert(QStringLiteral("imageUrl"), r.imageUrl);
    map.insert(QStringLiteral("description"), r.description);
    map.insert(QStringLiteral("language"), r.language);
    map.insert(QStringLiteral("episodes"), r.episodeCount);
    map.insert(QStringLiteral("link"), r.link);
    map.insert(QStringLiteral("ownerName"), r.ownerName);
    map.insert(QStringLiteral("categories"), r.categories);
    map.insert(QStringLiteral("lastUpdate"), double(r.lastUpdate > 0 ? r.lastUpdate : r.newestItemTime));
    map.insert(QStringLiteral("explicit"), r.explicitContent);
    map.insert(QStringLiteral("fundingUrl"), r.fundingUrl);
    map.insert(QStringLiteral("fundingMessage"), r.fundingMessage);
    map.insert(QStringLiteral("subscribed"), m_database->findSubscribed(r.url) >= 0);
    return map;
}

QVariantMap AppCore::podcastMap(const FyydPodcast &p) const
{
    QVariantMap map;
    map.insert(QStringLiteral("title"), p.title);
    map.insert(QStringLiteral("author"), p.author);
    map.insert(QStringLiteral("url"), p.url);
    map.insert(QStringLiteral("imageUrl"), p.imageUrl);
    map.insert(QStringLiteral("description"), p.description);
    map.insert(QStringLiteral("language"), p.language);
    map.insert(QStringLiteral("episodes"), p.episodeCount);
    map.insert(QStringLiteral("link"), p.link);
    map.insert(QStringLiteral("lastUpdate"), double(p.lastPub));
    map.insert(QStringLiteral("subscribed"), m_database->findSubscribed(p.url) >= 0);
    return map;
}

QVariantMap AppCore::suggestionMap(const ForYouItem &item) const
{
    QVariantMap map;
    map.insert(QStringLiteral("title"), item.title);
    map.insert(QStringLiteral("author"), item.author);
    map.insert(QStringLiteral("url"), item.url);
    map.insert(QStringLiteral("imageUrl"), item.imageUrl);
    map.insert(QStringLiteral("description"), item.description);
    map.insert(QStringLiteral("language"), item.language);
    map.insert(QStringLiteral("episodes"), item.episodeCount);
    map.insert(QStringLiteral("categories"), item.categories);
    map.insert(QStringLiteral("lastUpdate"), double(item.newest));
    map.insert(QStringLiteral("subscribed"), false);
    // The reason, worded here (the core gives the parts)
    QString reason;
    switch (item.reason) {
    case ForYouItem::ReasonSimilar:
        reason = tr("Similar to %1").arg(item.reasonPodcast);
        break;
    case ForYouItem::ReasonKeyword:
        reason = tr("Keyword \"%1\"").arg(item.reasonKeyword);
        break;
    case ForYouItem::ReasonCollections:
        reason = tr("In %n collections with %1", "", item.reasonCount).arg(item.reasonPodcast);
        break;
    case ForYouItem::ReasonCategory: {
        const QString name = QLocale::system().language() == QLocale::German && !item.reasonCategoryDe.isEmpty()
                ? item.reasonCategoryDe : item.reasonCategory.section(QLatin1Char('/'), -1);
        reason = tr("Because you listen to %1").arg(name);
        break;
    }
    case ForYouItem::ReasonTrending:
        reason = tr("Trending");
        break;
    }
    map.insert(QStringLiteral("reason"), reason);
    return map;
}

void AppCore::discover()
{
    refreshForYou();
    const ForYouProfile profile = m_forYou->profile();
    discoverTrending(profile.languages.isEmpty() ? QString() : profile.languages.first());
}

void AppCore::refreshForYou()
{
    // (348) Opt-in (forum 17 Nov): sends the 10 most listened feeds to fyyd
    m_forYou->setUseSubscriptions(m_database->setting(QStringLiteral("discover.fromSubscriptions"),
                                                      QStringLiteral("0")) == QLatin1String("1"));
    emit forYouStarted();
    if (m_forYou->isRunning()) {
        m_forYouAgain = true;
        return;
    }
    m_forYou->start();
}

void AppCore::discoverTrending(const QString &language)
{
    const QString lang = language.trimmed().toLower();
    m_trendIndex.remove(lang);
    m_trendFyyd.remove(lang);
    m_trendIndexDone.remove(lang);
    m_trendFyydDone.remove(lang);
    m_discoverIndex->trending(lang, QString(), 100);
    m_discoverFyyd->hot(lang, 100);
}

QString AppCore::indexCategory(const QString &category)
{
    QString name = category.contains(QLatin1Char('/')) ? category.section(QLatin1Char('/'), 1) : category;
    name.replace(QStringLiteral(" & "), QStringLiteral(","));
    return name;
}

void AppCore::discoverCategory(const QString &category)
{
    m_catName = category.trimmed();
    m_catResults.clear();
    m_catParts.clear();
    QStringList languages = m_forYou->profile().languages;
    if (languages.isEmpty()) {
        languages << QLocale::system().name().section(QLatin1Char('_'), 0, 0);
    }
    for (int i = 0; i < languages.size(); ++i) {
        m_catParts << QStringLiteral("pi:") + languages.at(i) << QStringLiteral("fy:") + languages.at(i);
    }
    for (int i = 0; i < languages.size(); ++i) {
        m_catIndex->trending(languages.at(i), indexCategory(m_catName), 100);
        m_catFyyd->hot(languages.at(i), 200);
    }
}

// Not hidden, an episode in the last 24 months (when known)
bool AppCore::categoryWanted(const QVariantMap &map, qint64 newest) const
{
    if (newest > 0 && newest < QDateTime::currentMSecsSinceEpoch() / 1000 - qint64(730) * 86400) {
        return false;
    }
    return !m_forYou->isHidden(map.value(QStringLiteral("url")).toString(), map.value(QStringLiteral("title")).toString(),
                               map.value(QStringLiteral("author")).toString());
}

void AppCore::categoryPartReady(const QString &part, const QVariantList &items)
{
    if (!m_catParts.contains(part) || m_catResults.contains(part)) {
        return;
    }
    m_catResults.insert(part, items);
    if (m_catResults.size() < m_catParts.size()) {
        return;
    }
    // Taking turns between the sources, the same podcast once
    QVariantList merged;
    QSet<QString> seen;
    QStringList urls;
    int longest = 0;
    for (int p = 0; p < m_catParts.size(); ++p) {
        longest = qMax(longest, m_catResults.value(m_catParts.at(p)).size());
    }
    for (int i = 0; i < longest; ++i) {
        for (int p = 0; p < m_catParts.size(); ++p) {
            const QVariantList list = m_catResults.value(m_catParts.at(p));
            if (i >= list.size()) {
                continue;
            }
            const QVariantMap map = list.at(i).toMap();
            const QString key = Fyyd::normalized(map.value(QStringLiteral("title")).toString()) + QLatin1Char('|')
                    + Fyyd::normalized(map.value(QStringLiteral("author")).toString());
            const QString url = map.value(QStringLiteral("url")).toString();
            bool known = seen.contains(key);
            for (int u = 0; u < urls.size() && !known; ++u) {
                known = Fyyd::sameFeed(urls.at(u), url);
            }
            if (known) {
                continue;
            }
            seen.insert(key);
            urls.append(url);
            merged.append(map);
        }
    }

    // Order (152, Thomas: "Brandschutz To Go" first under Technik): named by
    // both sources first, then what fits the user (a "Mehr davon" keyword,
    // a strongly listened sub-category - with the reason), then the rest,
    // subscribed ones last; otherwise the sources keep taking turns
    QHash<QString, int> sources;
    for (int p = 0; p < m_catParts.size(); ++p) {
        const QVariantList list = m_catResults.value(m_catParts.at(p));
        QSet<QString> inThisPart;
        for (int i = 0; i < list.size(); ++i) {
            const QVariantMap map = list.at(i).toMap();
            inThisPart.insert(Fyyd::normalized(map.value(QStringLiteral("title")).toString()) + QLatin1Char('|')
                              + Fyyd::normalized(map.value(QStringLiteral("author")).toString()));
        }
        for (QSet<QString>::const_iterator it = inThisPart.constBegin(); it != inThisPart.constEnd(); ++it) {
            sources[*it] += 1;
        }
    }
    const ForYouProfile profile = m_forYou->profile();
    double strongest = 0;
    for (int i = 0; i < profile.categories.size(); ++i) {
        if (!profile.categories.at(i).first.contains(QLatin1Char('/'))) {
            strongest = qMax(strongest, profile.categories.at(i).second);
        }
    }
    // Strong sub-categories of this category: the last word of the name
    // as Podcast Index lists it ("Leisure/Automotive" -> "automotive")
    QHash<QString, QString> strongSubs;
    const QList<FyydCategory> tree = m_discoverFyyd->cachedCategories();
    const bool german = QLocale::system().language() == QLocale::German;
    for (int i = 0; i < profile.categories.size(); ++i) {
        const QString name = profile.categories.at(i).first;
        if (!name.contains(QLatin1Char('/')) || name == QLatin1String("Leisure/Hobbies")
                || strongest <= 0 || profile.categories.at(i).second < strongest / 3) {
            continue;
        }
        QString label = name.section(QLatin1Char('/'), 1);
        for (int t = 0; t < tree.size(); ++t) {
            if (tree.at(t).parentId != 0 && Fyyd::normalized(tree.at(t).name) == Fyyd::normalized(label)) {
                label = german && !tree.at(t).nameDe.isEmpty() ? tree.at(t).nameDe : tree.at(t).name;
            }
        }
        strongSubs.insert(Fyyd::normalized(name.section(QLatin1Char('/'), 1)), label);
    }
    QList<QVariantList> groups;
    for (int g = 0; g < 4; ++g) {
        groups.append(QVariantList());
    }
    for (int i = 0; i < merged.size(); ++i) {
        QVariantMap map = merged.at(i).toMap();
        const QString key = Fyyd::normalized(map.value(QStringLiteral("title")).toString()) + QLatin1Char('|')
                + Fyyd::normalized(map.value(QStringLiteral("author")).toString());
        // The reason: a keyword, else a strong sub-category
        const QStringList tokens = TopicWords::tokens(map.value(QStringLiteral("title")).toString() + QLatin1Char(' ')
                                                      + map.value(QStringLiteral("description")).toString());
        QString reason;
        for (int k = 0; k < profile.moreKeywords.size() && reason.isEmpty(); ++k) {
            for (int f = 0; f < profile.moreKeywords.at(k).size() && reason.isEmpty(); ++f) {
                if (TopicWords::containsPhrase(tokens, profile.moreKeywords.at(k).at(f))) {
                    reason = tr("Keyword \"%1\"").arg(profile.moreKeywords.at(k).first());
                }
            }
        }
        const QStringList categories = map.value(QStringLiteral("categories")).toStringList();
        for (int c = 0; c < categories.size() && reason.isEmpty(); ++c) {
            const QString label = strongSubs.value(Fyyd::normalized(categories.at(c)));
            if (!label.isEmpty()) {
                reason = tr("Because you listen to %1").arg(label);
            }
        }
        if (!reason.isEmpty()) {
            map.insert(QStringLiteral("reason"), reason);
        }
        const int group = map.value(QStringLiteral("subscribed")).toBool() ? 3
                        : sources.value(key) >= 2 ? 0 : !reason.isEmpty() ? 1 : 2;
        groups[group].append(map);
    }
    QVariantList ordered;
    for (int g = 0; g < groups.size(); ++g) {
        ordered += groups.at(g);
    }
    emit categoryReady(m_catName, ordered);
}

void AppCore::trendingPartReady(const QString &language, bool fromFyyd, const QVariantList &items)
{
    if (fromFyyd) {
        m_trendFyyd.insert(language, items);
        m_trendFyydDone.insert(language);
    } else {
        m_trendIndex.insert(language, items);
        m_trendIndexDone.insert(language);
    }
    if (!m_trendFyydDone.contains(language) || !m_trendIndexDone.contains(language)) {
        return;
    }
    // Taking turns (fyyd first - better stocked for German), the same
    // podcast once (title + author, or the same address)
    const QVariantList a = m_trendFyyd.value(language);
    const QVariantList b = m_trendIndex.value(language);
    QVariantList merged;
    QSet<QString> seen;
    QStringList urls;
    for (int i = 0; i < qMax(a.size(), b.size()); ++i) {
        for (int k = 0; k < 2; ++k) {
            const QVariantList &list = k == 0 ? a : b;
            if (i >= list.size()) {
                continue;
            }
            const QVariantMap map = list.at(i).toMap();
            const QString key = Fyyd::normalized(map.value(QStringLiteral("title")).toString()) + QLatin1Char('|')
                    + Fyyd::normalized(map.value(QStringLiteral("author")).toString());
            const QString url = map.value(QStringLiteral("url")).toString();
            bool known = seen.contains(key);
            for (int u = 0; u < urls.size() && !known; ++u) {
                known = Fyyd::sameFeed(urls.at(u), url);
            }
            if (known) {
                continue;
            }
            seen.insert(key);
            urls.append(url);
            merged.append(map);
        }
    }
    emit trendingReady(language, merged);
}

QVariantMap AppCore::interests() const
{
    QVariantMap result;
    const ForYouProfile profile = m_forYou->profile();
    // Languages
    result.insert(QStringLiteral("languages"), profile.languages);
    result.insert(QStringLiteral("languagesChosen"), profile.languagesChosen);
    QVariantMap names;
    QVariantList available;
    // Own names (140): QLocale gives the main country's variant ("American
    // English", "Español de España")

    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
        const QString code = QString::fromLatin1(codes[i].code);
        const QString name = QString::fromUtf8(codes[i].name);
        names.insert(code, name.isEmpty() ? code : name);
        QVariantMap entry;
        entry.insert(QStringLiteral("code"), code);
        entry.insert(QStringLiteral("name"), name.isEmpty() ? code : name);
        available.append(entry);
    }
    for (int i = 0; i < profile.languages.size(); ++i) {
        if (!names.contains(profile.languages.at(i))) {
            names.insert(profile.languages.at(i), profile.languages.at(i));
        }
    }
    result.insert(QStringLiteral("languageNames"), names);
    result.insert(QStringLiteral("available"), available);

    // Categories: fyyd's tree (German names), shares from the profile
    QHash<QString, double> share;
    double strongest = 0;
    for (int i = 0; i < profile.categories.size(); ++i) {
        share.insert(profile.categories.at(i).first, profile.categories.at(i).second);
        if (!profile.categories.at(i).first.contains(QLatin1Char('/'))) {
            strongest = qMax(strongest, profile.categories.at(i).second);
        }
    }
    const bool german = QLocale::system().language() == QLocale::German;
    const QList<FyydCategory> tree = m_discoverFyyd->cachedCategories();
    if (tree.isEmpty()) {
        // Loaded once (cached 24 h); interestsChanged() when it is there
        const_cast<Fyyd *>(m_discoverFyyd)->categories();
    }
    // The 12 categories most listeners in Germany want (146, Bitkom survey
    // "beliebteste Podcast-Themen 2025", mapped to Apple's categories):
    // order of the tiles while nothing has been listened to, and the
    // choice on the first start ("Was interessiert dich?")
    static const char *const Popular[] = {
        "News", "Business", "Music", "History", "Technology", "Health & Fitness",
        "Sports", "Society & Culture", "Science", "Education", "Comedy", "True Crime" };
    QHash<int, QString> topName;
    QVariantList categories;
    for (int i = 0; i < tree.size(); ++i) {
        const FyydCategory &c = tree.at(i);
        if (c.parentId == 0) {
            topName.insert(c.id, c.name);
        }
        // Apple's name as the profile uses it ("Leisure/Automotive")
        const QString name = c.parentId == 0 ? c.name : topName.value(c.parentId) + QLatin1Char('/') + c.name;
        QVariantMap entry;
        entry.insert(QStringLiteral("name"), name);
        entry.insert(QStringLiteral("label"), german && !c.nameDe.isEmpty() ? c.nameDe : c.name);
        entry.insert(QStringLiteral("parent"), c.parentId == 0 ? QString() : topName.value(c.parentId));
        double s = 0;
        double l = 0;
        // The profile may spell it slightly differently ("Non-Profit" / "Non-profit")
        for (QHash<QString, double>::const_iterator it = share.constBegin(); it != share.constEnd(); ++it) {
            if (Fyyd::normalized(it.key()) == Fyyd::normalized(name)) {
                s = it.value();
                l = profile.listened.value(it.key());
            }
        }
        entry.insert(QStringLiteral("share"), strongest > 0 ? qMin(1.0, s / strongest) : 0.0);
        entry.insert(QStringLiteral("listened"), l);
        int level = profile.interests.value(name, 0);
        for (QHash<QString, int>::const_iterator it = profile.interests.constBegin();
             it != profile.interests.constEnd(); ++it) {
            if (Fyyd::normalized(it.key()) == Fyyd::normalized(name)) {
                level = it.value();
            }
        }
        entry.insert(QStringLiteral("level"), level);
        int popular = -1;
        for (int p = 0; c.parentId == 0 && p < int(sizeof(Popular) / sizeof(Popular[0])); ++p) {
            if (Fyyd::normalized(name) == Fyyd::normalized(QString::fromLatin1(Popular[p]))) {
                popular = p;
            }
        }
        entry.insert(QStringLiteral("popular"), popular);
        categories.append(entry);
    }
    result.insert(QStringLiteral("categories"), categories);

    // Keywords
    for (int k = 0; k < 2; ++k) {
        const QList<QStringList> &list = k == 0 ? profile.moreKeywords : profile.neverKeywords;
        QVariantList words;
        for (int i = 0; i < list.size(); ++i) {
            QVariantMap entry;
            entry.insert(QStringLiteral("word"), list.at(i).first());
            entry.insert(QStringLiteral("forms"), QStringList(list.at(i).mid(1)));
            words.append(entry);
        }
        result.insert(k == 0 ? QStringLiteral("more") : QStringLiteral("never"), words);
    }
    // (146) Anything listened to or subscribed - else Discover asks "Was
    // interessiert dich?" until a level or keyword is set
    bool listened = false;
    for (QHash<QString, double>::const_iterator it = profile.listened.constBegin();
         it != profile.listened.constEnd() && !listened; ++it) {
        listened = it.value() > 0;
    }
    result.insert(QStringLiteral("hasListening"), listened);
    result.insert(QStringLiteral("customized"), !profile.interests.isEmpty() || !profile.moreKeywords.isEmpty()
                  || !profile.neverKeywords.isEmpty());
    result.insert(QStringLiteral("fromSubscriptions"),
                  m_database->setting(QStringLiteral("discover.fromSubscriptions"), QStringLiteral("0"))
                  == QLatin1String("1"));
    return result;
}

void AppCore::setInterest(const QString &category, int level)
{
    m_forYou->setInterest(category, ForYou::Interest(qBound(0, level, 3)));
    interestsEdited();
}

void AppCore::setDiscoverLanguages(const QStringList &languages)
{
    m_forYou->setLanguages(languages);
    interestsEdited();
}

QStringList AppCore::translateKeyword(const QString &word) const
{
    return m_forYou->translate(word);
}

void AppCore::setKeyword(int kind, const QString &word, const QStringList &forms, const QString &oldWord)
{
    const ForYou::Interest k = kind == ForYou::Never ? ForYou::Never : ForYou::More;
    if (!oldWord.trimmed().isEmpty()) {
        m_forYou->removeKeyword(k, oldWord);
    }
    if (word.trimmed().isEmpty()) {
        interestsEdited();
        return;
    }
    QStringList clean;
    for (int i = 0; i < forms.size(); ++i) {
        if (!forms.at(i).trimmed().isEmpty()) {
            clean.append(forms.at(i).trimmed());
        }
    }
    // No other forms wanted: the word itself (addKeyword() would translate
    // on its own with an empty list, and drops a form equal to the word)
    m_forYou->addKeyword(k, word, clean.isEmpty() ? QStringList() << word.trimmed() : clean);
    interestsEdited();
}

void AppCore::removeKeyword(int kind, const QString &word)
{
    m_forYou->removeKeyword(kind == ForYou::Never ? ForYou::Never : ForYou::More, word);
    interestsEdited();
}

void AppCore::setRecommendFromSubscriptions(bool on)
{
    m_database->setSetting(QStringLiteral("discover.fromSubscriptions"), on ? QStringLiteral("1") : QStringLiteral("0"));
    interestsEdited();
}

// Hörsuppe's curation "Nullnummern" on fyyd: the first episode of every
// German podcast new on fyyd (149)
static const int NewCurationId = 609;

void AppCore::discoverNew(const QString &language)
{
    m_newProfile.reset();
    if (language == QLatin1String("en")) {
        m_podnews->trailers();
    } else {
        m_newFyyd->curation(NewCurationId);
    }
}

void AppCore::newPodcastInfo(const QString &key)
{
    if (m_newTrailers.contains(key)) {
        m_newIndex->byFeedUrl(key);
        return;
    }
    const int fyydId = key.toInt();
    if (fyydId > 0) {
        m_newInfoFyyd->podcast(fyydId);
    }
}

QVariantMap AppCore::trailerAndFirst(int podcastId, int trailerSeconds) const
{
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId, -1, Database::AllEpisodes, true);
    qint64 trailer = -1;
    // 1. marked as trailer in the feed (the newest such one)
    for (int i = 0; i < episodes.size(); ++i) {
        if (episodes.at(i).type == QLatin1String("trailer")) {
            trailer = episodes.at(i).id;
        }
    }
    // 2. "Trailer" in the title, 3. the length Podnews names (a few
    // seconds' leeway), short episodes only
    for (int i = 0; i < episodes.size() && trailer < 0; ++i) {
        if (episodes.at(i).title.contains(QLatin1String("trailer"), Qt::CaseInsensitive)
                && (episodes.at(i).duration <= 0 || episodes.at(i).duration < 15 * 60)) {
            trailer = episodes.at(i).id;
        }
    }
    for (int i = 0; i < episodes.size() && trailer < 0 && trailerSeconds > 0; ++i) {
        const int d = episodes.at(i).duration;
        if (d > 0 && qAbs(d - trailerSeconds) <= 3) {
            trailer = episodes.at(i).id;
        }
    }
    // The first full episode: the oldest one that is neither the trailer
    // nor a bonus
    qint64 first = -1;
    for (int i = 0; i < episodes.size() && first < 0; ++i) {
        const EpisodeRow &e = episodes.at(i);
        if (e.id != trailer && e.type.isEmpty()) {
            first = e.id;
        }
    }
    QVariantMap map;
    map.insert(QStringLiteral("trailer"), int(trailer));
    map.insert(QStringLiteral("first"), int(first));
    return map;
}

QVariantMap AppCore::newPodcastMap(const FyydPodcast &p) const
{
    QVariantMap map;
    if (p.id <= 0) {
        return map;
    }
    map.insert(QStringLiteral("title"), p.title);
    map.insert(QStringLiteral("author"), p.author);
    map.insert(QStringLiteral("url"), p.url);
    // The original cover (151: fyyd's small copies are often not made yet
    // for podcasts new on fyyd - the rows showed only initials)
    map.insert(QStringLiteral("imageUrl"), p.imageUrl);
    map.insert(QStringLiteral("description"), cleanDescription(p.description).left(600));
    map.insert(QStringLiteral("episodes"), p.episodeCount);

    // Its categories as Apple names ("History", "Leisure/Automotive") and
    // labels, from fyyd's tree
    QStringList names;
    QStringList labels;
    categoriesOf(p.categories, &names, &labels);
    // (197) The main category for the row
    map.insert(QStringLiteral("category"), labels.isEmpty() ? QString() : labels.first());
    markNew(map, names, labels, p.title, p.description, p.language);
    return map;
}

// (193) A show of Podnews: its podcast as Podcast Index knows it (result
// may be empty - then Podnews' own data), its categories as Apple names
// from Podcast Index's words ("Society", "Culture") and Podnews' genre
QVariantMap AppCore::newPodcastMap(const PodnewsTrailer &t, const PodcastSearchResult &r) const
{
    const bool known = !r.url.isEmpty();
    QVariantMap map;
    map.insert(QStringLiteral("title"), known && !r.title.isEmpty() ? r.title : t.title);
    map.insert(QStringLiteral("author"), known && !r.author.isEmpty() ? r.author : t.author);
    // The address Podnews names: the one played and subscribed
    map.insert(QStringLiteral("url"), t.feedUrl);
    map.insert(QStringLiteral("imageUrl"), !t.imageUrl.isEmpty() ? t.imageUrl : r.imageUrl);
    map.insert(QStringLiteral("description"),
               cleanDescription(known && !r.description.isEmpty() ? r.description : t.description).left(600));
    map.insert(QStringLiteral("episodes"), r.episodeCount);

    // Podnews' genre first: it is the show's main category
    QStringList words;
    if (!t.genre.isEmpty()) {
        words.append(t.genre);
    }
    words += r.categories;
    QStringList names;
    QStringList labels;
    categoriesOf(words, &names, &labels);
    if (names.isEmpty() && !t.genre.isEmpty()) {
        // fyyd's tree not loaded yet: the genre alone, for "Nie"
        names.append(t.genre);
        labels.append(t.genre);
    }
    map.insert(QStringLiteral("category"), labels.isEmpty() ? QString() : labels.first());
    markNew(map, names, labels, map.value(QStringLiteral("title")).toString(), t.description,
            known ? r.language : QString());
    return map;
}

// "Neu" (149, shared since 193): subscribed, wanted (not hidden, no "Nie"
// category or keyword, no spam) and the interest it fits
void AppCore::markNew(QVariantMap &map, const QStringList &names, const QStringList &labels, const QString &title,
                      const QString &description, const QString &language) const
{
    const QString url = map.value(QStringLiteral("url")).toString();
    const QString author = map.value(QStringLiteral("author")).toString();
    map.insert(QStringLiteral("subscribed"), m_database->findSubscribed(url) >= 0);

    if (!m_newProfile) {
        m_newProfile.reset(new ForYouProfile(m_forYou->profile()));
    }
    const ForYouProfile &profile = *m_newProfile;
    const bool never = neverCategory(names, profile.never);
    // (195) Not in one of the user's languages (Podnews' list mixes them:
    // a Spanish show among the English ones); unknown = kept
    const QString primary = language.trimmed().toLower().section(QLatin1Char('-'), 0, 0).section(QLatin1Char('_'), 0, 0);
    const bool otherLanguage = !primary.isEmpty() && !profile.languages.isEmpty()
            && !profile.languages.contains(primary);
    const bool wanted = !never && !otherLanguage && !ForYou::isSpam(title, language)
            && !m_forYou->isUnwanted(title, description, labels)
            && !m_forYou->isHidden(url, title, author);
    map.insert(QStringLiteral("wanted"), wanted);

    // Fits the interests - specific only, as Für dich (133): a category set
    // to "mehr", a strong sub-category (not "Hobbies"), or a strong one of
    // History, Technology, True Crime, Government (151: "Gesellschaft &
    // Kultur" and "Musik" matched almost every new podcast)
    double strongest = 0;
    for (int i = 0; i < profile.categories.size(); ++i) {
        if (!profile.categories.at(i).first.contains(QLatin1Char('/'))) {
            strongest = qMax(strongest, profile.categories.at(i).second);
        }
    }
    QString match;
    for (int i = 0; i < names.size() && match.isEmpty(); ++i) {
        bool more = false;
        for (QHash<QString, int>::const_iterator it = profile.interests.constBegin();
             it != profile.interests.constEnd(); ++it) {
            if (it.value() == ForYou::More && Fyyd::normalized(it.key()) == Fyyd::normalized(names.at(i))) {
                more = true;
            }
        }
        const QString name = names.at(i);
        const bool strong = strongest > 0 && profile.share(name) >= strongest / 3;
        const bool sub = name.contains(QLatin1Char('/'));
        static const char *const SpecificTops[] = { "History", "Technology", "True Crime", "Government" };
        bool specificTop = false;
        for (size_t t = 0; t < sizeof(SpecificTops) / sizeof(SpecificTops[0]); ++t) {
            specificTop = specificTop || name == QLatin1String(SpecificTops[t]);
        }
        if (more || (strong && ((sub && name != QLatin1String("Leisure/Hobbies")) || specificTop))) {
            match = labels.at(i);
        }
    }
    map.insert(QStringLiteral("match"), match);
}

void AppCore::loadCategoryTree() const
{
    if (m_tree.isEmpty()) {
        m_tree = m_discoverFyyd->cachedCategories();
        m_treeById.clear();
        for (int i = 0; i < m_tree.size(); ++i) {
            m_treeById.insert(m_tree.at(i).id, m_tree.at(i));
        }
    }
}

void AppCore::categoriesOf(const QList<int> &fyydIds, QStringList *names, QStringList *labels) const
{
    loadCategoryTree();
    const QHash<int, FyydCategory> &byId = m_treeById;
    const bool german = QLocale::system().language() == QLocale::German;
    QStringList n;
    QStringList l;
    for (int i = 0; i < fyydIds.size(); ++i) {
        const FyydCategory c = byId.value(fyydIds.at(i));
        if (c.id <= 0) {
            continue;
        }
        const QString name = c.parentId == 0 ? c.name : byId.value(c.parentId).name + QLatin1Char('/') + c.name;
        if (n.contains(name)) {
            continue;
        }
        // (197) A top category first: the main category of the row
        const int at = c.parentId == 0 ? 0 : n.size();
        n.insert(at, name);
        l.insert(at, german && !c.nameDe.isEmpty() ? c.nameDe : c.name);
    }
    *names = n;
    *labels = l;
}

void AppCore::categoriesOf(const QStringList &words, QStringList *names, QStringList *labels) const
{
    QStringList n;
    QStringList l;
    if (!words.isEmpty()) {
        loadCategoryTree();
        const QList<FyydCategory> &tree = m_tree;
        const QHash<int, FyydCategory> &byId = m_treeById;
        const bool german = QLocale::system().language() == QLocale::German;
        // The top category holding the first word is the main one
        int main = -1;
        for (int i = 0; i < tree.size(); ++i) {
            const FyydCategory &c = tree.at(i);
            const QString name = c.parentId == 0 ? c.name : byId.value(c.parentId).name + QLatin1Char('/') + c.name;
            if (n.contains(name) || !ForYou::categoryIn(name, words)) {
                continue;
            }
            const QString label = german && !c.nameDe.isEmpty() ? c.nameDe : c.name;
            if (main < 0 && c.parentId == 0 && ForYou::categoryIn(c.name, QStringList() << words.first())) {
                main = 0;
                n.prepend(name);
                l.prepend(label);
            } else {
                n.append(name);
                l.append(label);
            }
        }
        // Otherwise the first top category found
        if (main < 0) {
            for (int i = 0; i < n.size(); ++i) {
                if (!n.at(i).contains(QLatin1Char('/'))) {
                    n.move(i, 0);
                    l.move(i, 0);
                    break;
                }
            }
        }
    }
    *names = n;
    *labels = l;
}

bool AppCore::neverCategory(const QStringList &names, const QStringList &never)
{
    for (int i = 0; i < names.size(); ++i) {
        const QString name = Fyyd::normalized(names.at(i));
        const QString top = Fyyd::normalized(names.at(i).section(QLatin1Char('/'), 0, 0));
        for (int n = 0; n < never.size(); ++n) {
            const QString no = Fyyd::normalized(never.at(n));
            if (no == name || no == top) {
                return true;
            }
        }
    }
    return false;
}

bool AppCore::trendingRow(QVariantMap &map, const QStringList &names, const QStringList &labels,
                          const QStringList &never) const
{
    if (neverCategory(names, never)) {
        return false;
    }
    map.insert(QStringLiteral("category"), labels.isEmpty() ? QString() : labels.first());
    return true;
}

void AppCore::similarPodcasts(const QString &feedUrl, const QString &title, const QString &author,
                              const QString &website)
{
    if (LocalFolders::isLocalUrl(feedUrl)) {    // (478) neither path nor folder name leaves the device
        return;
    }
    // (415) A feed with a login of its own: the address stays on the phone,
    // fyyd gets title and author only (an address with a token in it is held
    // back in Fyyd::lookupThen, for every caller)
    const qint64 subscribed = m_database->findPodcast(feedUrl);
    const bool hasLogin = subscribed > 0 && !m_database->podcast(subscribed).authUser.isEmpty();
    m_similarFyyd->similarForFeed(feedUrl, 30, title, author, website, !hasLogin);
}

void AppCore::hideSuggestion(const QString &url, const QString &title, const QString &author)
{
    m_forYou->hide(url, title, author);
    // Not counted as a change of the interests: the row goes away on its own
    emit suggestionHidden(url);
}

int AppCore::podcastIdForUrl(const QString &url) const
{
    return int(m_database->findPodcast(url));
}

bool AppCore::isSubscribed(const QString &url) const
{
    const QString normalized = FeedProbe::normalize(url);
    return !normalized.isEmpty() && m_database->findSubscribed(normalized) >= 0;
}

void AppCore::onFeedChecked(const FeedProbeResult &r)
{
    QVariantMap map;
    map.insert(QStringLiteral("requested"), r.requestedUrl);
    map.insert(QStringLiteral("ok"), r.ok());
    map.insert(QStringLiteral("needsLogin"), r.status == FeedProbeResult::LoginRequired);
    map.insert(QStringLiteral("url"), r.url);
    map.insert(QStringLiteral("title"), r.title);
    map.insert(QStringLiteral("author"), r.author);
    map.insert(QStringLiteral("coverUrl"), r.coverUrl);
    map.insert(QStringLiteral("link"), r.link);                 // (157)
    map.insert(QStringLiteral("categories"), r.categories);     // (157)
    {
        // (163) How often it appears, and when next
        const QVariantMap rhythm = rhythmOf(r.dates);
        map.insert(QStringLiteral("rhythm"), rhythm.value(QStringLiteral("rhythm")));
        map.insert(QStringLiteral("next"), rhythm.value(QStringLiteral("next")));
    }
    map.insert(QStringLiteral("episodes"), r.episodes);
    map.insert(QStringLiteral("video"), r.video);
    map.insert(QStringLiteral("description"), r.description);
    QVariantList latest;
    for (int i = 0; i < r.latest.size(); ++i) {
        QVariantMap e;
        e.insert(QStringLiteral("title"), r.latest.at(i).title);
        e.insert(QStringLiteral("published"), double(r.latest.at(i).published));
        e.insert(QStringLiteral("duration"), r.latest.at(i).duration);
        e.insert(QStringLiteral("guid"), r.latest.at(i).guid);
        latest.append(e);
    }
    map.insert(QStringLiteral("latest"), latest);
    // A shared episode link (148): the episode of that page, and the time
    // in the link ("#t=1:02:03", "#t=754", "?t=12m30s")
    if (r.hasShared) {
        QVariantMap e;
        e.insert(QStringLiteral("title"), r.shared.title);
        e.insert(QStringLiteral("published"), double(r.shared.published));
        e.insert(QStringLiteral("duration"), r.shared.duration);
        e.insert(QStringLiteral("guid"), r.shared.guid);
        e.insert(QStringLiteral("start"), linkSeconds(r.requestedUrl));
        map.insert(QStringLiteral("shared"), e);
    }
    map.insert(QStringLiteral("discovered"), r.discovered);
    map.insert(QStringLiteral("pageTitle"), r.pageTitle);
    // A web page without a podcast feed (102): "no podcast on this page"
    map.insert(QStringLiteral("noPodcast"), r.status == FeedProbeResult::NotAFeed
               || (r.ok() && r.episodes == 0));
    map.insert(QStringLiteral("subscribed"), !r.url.isEmpty() && m_database->findSubscribed(r.url) >= 0);
    QString error;
    switch (r.status) {
    case FeedProbeResult::Ok:
        break;
    case FeedProbeResult::LoginRequired:
        error = tr("The feed needs a login (HTTP %1) – after subscribing, set it in the podcast's settings").arg(r.httpStatus);
        break;
    case FeedProbeResult::NotAFeed:
        error = r.discovered ? tr("None of the feeds this page names loads.")
                             : tr("This address is not a podcast feed");
        break;
    case FeedProbeResult::HttpError:
        error = r.httpStatus == 404 || r.httpStatus == 410 ? tr("Nothing found at this address (HTTP %1)").arg(r.httpStatus)
                                                           : tr("The server answered with an error (HTTP %1)").arg(r.httpStatus);
        break;
    case FeedProbeResult::NetworkError:
        error = tr("Not reachable: %1").arg(UrlMask::maskText(r.error));
        break;
    case FeedProbeResult::Timeout:
        error = tr("No answer from the server");
        break;
    case FeedProbeResult::InvalidUrl:
        error = tr("Not a web address");
        break;
    }
    map.insert(QStringLiteral("error"), error);
    emit feedChecked(map);
}

int AppCore::linkSeconds(const QString &url)
{
    QRegularExpression time(QStringLiteral("[#?&]t=([0-9:hms]+)"));
    const QRegularExpressionMatch m = time.match(url);
    if (!m.hasMatch()) {
        return 0;
    }
    const QString value = m.captured(1);
    int seconds = 0;
    if (value.contains(QLatin1Char(':'))) {
        const QStringList parts = value.split(QLatin1Char(':'));
        for (int i = 0; i < parts.size(); ++i) {
            seconds = seconds * 60 + parts.at(i).toInt();
        }
    } else if (value.contains(QRegularExpression(QStringLiteral("[hms]")))) {
        QRegularExpression unit(QStringLiteral("([0-9]+)([hms])"));
        QRegularExpressionMatchIterator it = unit.globalMatch(value);
        while (it.hasNext()) {
            const QRegularExpressionMatch u = it.next();
            const int n = u.captured(1).toInt();
            seconds += u.captured(2) == QLatin1String("h") ? n * 3600 : (u.captured(2) == QLatin1String("m") ? n * 60 : n);
        }
    } else {
        seconds = value.toInt();
    }
    return qMax(0, seconds);
}

void AppCore::setFeedLogin(int podcastId, const QString &user, const QString &password)
{
    const QString name = user.trimmed();
    m_database->setAuthUser(podcastId, name);
    setFeedPassword(podcastId, name.isEmpty() ? QString() : password);
    // (464) The saved password is the one of this podcast again
    QStringList stale = m_database->setting(QStringLiteral("restore.staleLogins")).split(QLatin1Char(','), QString::SkipEmptyParts);
    if (stale.removeAll(QString::number(podcastId)) > 0) {
        m_database->setSetting(QStringLiteral("restore.staleLogins"), stale.join(QLatin1Char(',')));
    }
    emit dataChanged();
}

void AppCore::setFeedPassword(int podcastId, const QString &password)
{
    m_updater->setPassword(podcastId, password);
    m_downloads->setPassword(podcastId, password);
}

QVariantList AppCore::feedsWithLogin() const
{
    QVariantList ids;
    const QStringList stale = m_database->setting(QStringLiteral("restore.staleLogins")).split(QLatin1Char(','), QString::SkipEmptyParts);
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        // (464) not a password saved for another podcast of the same number
        if (!podcasts.at(i).authUser.isEmpty() && !stale.contains(QString::number(podcasts.at(i).id))) {
            ids.append(int(podcasts.at(i).id));
        }
    }
    return ids;
}

// --- Sync --------------------------------------------------------------------

void AppCore::sync(const QString &password)
{
    if (m_sync->isRunning() || m_restoring) {      // (472)
        return;
    }
    m_sync->setPassword(password);
    m_sync->start();
    emit syncingChanged();
}

bool AppCore::setSyncAccount(const QString &backend, const QString &server, const QString &user)
{
    SyncEngine::Backend type;
    QString address = server.trimmed();
    const QString name = user.trimmed();
    if (!SyncEngine::backendFromName(backend, &type) || address.isEmpty() || name.isEmpty()) {
        return false;
    }
    while (address.endsWith(QLatin1Char('/'))) {
        address.chop(1);
    }
    if (!address.startsWith(QLatin1String("https://")) && !address.startsWith(QLatin1String("http://"))) {
        address.prepend(QStringLiteral("https://"));
    }
    if (!QUrl(address).isValid() || QUrl(address).host().isEmpty()) {
        return false;
    }
    // Another account or server: start over (the "since" timestamps and the
    // outbox belong to the old one). The device name only matters for the
    // gpodder.net API; an imported database keeps its own.
    const bool sameAccount = m_database->setting(QStringLiteral("sync.backend")) == SyncEngine::backendName(type)
            && m_database->setting(QStringLiteral("sync.server")) == address
            && m_database->setting(QStringLiteral("sync.user")) == name;
    if (!sameAccount) {
        m_database->resetSyncState();
    }
    m_database->setSetting(QStringLiteral("sync.backend"), SyncEngine::backendName(type));
    m_database->setSetting(QStringLiteral("sync.server"), address);
    m_database->setSetting(QStringLiteral("sync.user"), name);
    if (m_database->setting(QStringLiteral("sync.device")).isEmpty()) {
        m_database->setSetting(QStringLiteral("sync.device"), QStringLiteral("sailcast"));
    }
    syncPasswordEntered();      // (464) the page stores the password with the account
    emit settingsChanged();
    return true;
}

void AppCore::removeSyncAccount()
{
    if (m_sync->isRunning()) {
        emitMessage(tr("Please wait until the sync is finished"));
        return;
    }
    m_database->resetSyncState();
    m_database->setSetting(QStringLiteral("sync.backend"), QString());
    m_database->setSetting(QStringLiteral("sync.server"), QString());
    m_database->setSetting(QStringLiteral("sync.user"), QString());
    m_database->setSetting(QStringLiteral("sync.device"), QString());
    m_database->setSetting(QStringLiteral("sync.deviceExisting"), QString());
    syncPasswordEntered();      // (464) the page removes the password, too
    emit settingsChanged();
}

// --- Episodes ----------------------------------------------------------------

QVariantMap AppCore::episodeStatus(int episodeId) const
{
    QVariantMap map;
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id) {
        return map;
    }
    map.insert(QStringLiteral("episodeId"), int(e.id));
    map.insert(QStringLiteral("podcastId"), int(e.podcastId));
    map.insert(QStringLiteral("podcastTitle"), e.podcastTitle);
    map.insert(QStringLiteral("played"), e.played);
    map.insert(QStringLiteral("inProgress"), e.inProgress());
    map.insert(QStringLiteral("isNew"), e.isNew);
    map.insert(QStringLiteral("downloaded"), e.downloaded);
    map.insert(QStringLiteral("downloading"), isDownloading(episodeId));
    map.insert(QStringLiteral("queued"), isQueued(episodeId));
    map.insert(QStringLiteral("listName"), listName(queueList(episodeId)));     // (475)
    map.insert(QStringLiteral("pinned"), isPinned(episodeId));
    map.insert(QStringLiteral("provisional"), m_database->podcast(e.podcastId).provisional);
    map.insert(QStringLiteral("favorite"), e.favorite);     // (445)
    map.insert(QStringLiteral("local"), LocalFolders::isLocalUrl(e.url));      // (478)
    map.insert(QStringLiteral("book"), isBookFile(e));
    return map;
}

QVariantMap AppCore::episode(int episodeId) const
{
    QVariantMap map;
    EpisodeRow e = m_database->episode(episodeId);
    // (374) Playing and the episode page: a download whose file is gone is
    // none (entry removed, the sources below are the stream)
    // (377) Not for a path on a card: the GUI thread never asks a card; the
    // worker of verifyCardEntries does (it only runs when the card is there)
    if (e.id && e.downloaded && !m_downloads->isCardPath(e.downloadPath) && !QFileInfo::exists(e.downloadPath)
            && !m_downloads->storageMissing(e.downloadPath) && !m_downloads->isActive(e.id)
            && m_database->clearDownload(e.id)) {
        qInfo("Downloads: the file of \"%s\" is not there any more - entry removed", qPrintable(e.title));
        e = m_database->episode(episodeId);
        const_cast<AppCore *>(this)->markFoldersChanged(e.podcastId);    // (375)
        QMetaObject::invokeMethod(const_cast<AppCore *>(this), "dataChanged", Qt::QueuedConnection);
    }
    if (!e.id) {
        return map;
    }
    map.insert(QStringLiteral("episodeId"), int(e.id));
    map.insert(QStringLiteral("podcastId"), int(e.podcastId));
    map.insert(QStringLiteral("title"), e.title);
    map.insert(QStringLiteral("podcastTitle"), e.podcastTitle);
    // (147) Listened to without subscribing: the page offers "Abonnieren"
    map.insert(QStringLiteral("provisional"), m_database->podcast(e.podcastId).provisional);
    map.insert(QStringLiteral("podcastUrl"), m_database->podcast(e.podcastId).url);
    map.insert(QStringLiteral("imageUrl"), e.displayImageUrl);
    map.insert(QStringLiteral("episodeImageUrl"), e.imageUrl);
    map.insert(QStringLiteral("coverUrl"), m_database->podcastCoverUrl(e.podcastId));
    const bool local = LocalFolders::isLocalUrl(e.url);     // (478)
    map.insert(QStringLiteral("local"), local);
    if (local) {
        const QString file = LocalFolders::toPath(e.url);
        map.insert(QStringLiteral("localPath"), file);
        map.insert(QStringLiteral("away"), !QFileInfo(file).isReadable());
    }
    map.insert(QStringLiteral("book"), isBookFile(e));
    map.insert(QStringLiteral("published"), isBookFile(e) ? 0.0 : double(e.published) * 1000.0);
    map.insert(QStringLiteral("duration"), e.duration);
    map.insert(QStringLiteral("position"), e.position);
    map.insert(QStringLiteral("remaining"), e.remaining());
    map.insert(QStringLiteral("played"), e.played);
    // (291) When the position was stored last (Unix time): the length of the
    // pause after a restart decides whether smart resume rewinds
    map.insert(QStringLiteral("positionUpdated"), double(e.positionUpdated));
    // (189) Skipped with "next": where it was left, for playing it again
    map.insert(QStringLiteral("skippedAt"), e.played ? skippedAt(int(e.id)) : 0);
    map.insert(QStringLiteral("isNew"), e.isNew);
    map.insert(QStringLiteral("downloaded"), e.downloaded);
    map.insert(QStringLiteral("kept"), isKept(e));
    map.insert(QStringLiteral("favorite"), e.favorite);     // (445)
    map.insert(QStringLiteral("link"), e.link);
    map.insert(QStringLiteral("chapterCount"), e.chapterCount);
    map.insert(QStringLiteral("chaptersFromNotes"), e.chaptersFromNotes);
    map.insert(QStringLiteral("hasChaptersUrl"), !e.chaptersUrl.isEmpty());
    // (468) There is a transcript to read or to load
    map.insert(QStringLiteral("hasTranscript"),
               m_transcripts->state(e.id, m_database->feedState(e.podcastId).url, e.guid) != TranscriptManager::None);
    map.insert(QStringLiteral("season"), e.season);
    map.insert(QStringLiteral("episodeNumber"), e.episodeNumber);
    QString description = m_database->episodeDescription(e.id, true);
    if (description.isEmpty()) {
        description = m_database->episodeDescription(e.id, false);
    }
    map.insert(QStringLiteral("description"), cleanDescription(description));

    // (390, SD step 5, rule 1) A file on a memory card: judged by the card
    // state (never a stat in the GUI thread); card not there = the stream,
    // marked "cardMissing" for the player
    // (390, review) Before the first card scan the state is unknown, not
    // "missing": looked at as before (once, right after the start). A file
    // the scan did not find (in a card notice) is not playable either.
    const QString playedFrom = filePathOf(e);
    const bool onCard = !playedFrom.isEmpty() && m_downloads->isCardPath(playedFrom);
    const bool scanned = m_cards->firstScanDone();
    const bool cardMissing = onCard && scanned
            && (m_downloads->storageMissing(playedFrom) || m_downloads->cardEntryMissing(e.id));
    map.insert(QStringLiteral("onCard"), onCard);
    map.insert(QStringLiteral("cardMissing"), cardMissing);
    // (393) Where the file lies (episode page): place, size, path, card state.
    // The card's size comes from the card scan, nothing is asked of the card.
    {
        const QString place = storageOf(e);
        map.insert(QStringLiteral("place"), place);
        if (!place.isEmpty()) {
            qint64 size = 0;
            if (onCard) {
                size = m_downloads->cardFileSize(e.id);
                if (size < 0) {
                    size = qMax<qint64>(0, e.fileSize);
                }
            } else {
                size = QFileInfo(e.downloadPath).size();
            }
            map.insert(QStringLiteral("placeBytes"), double(size));
            map.insert(QStringLiteral("placePath"), e.downloadPath);
            if (onCard) {
                const QString cardId = m_cards->idForPath(e.downloadPath);
                QString name;
                bool readOnly = false;
                const QList<RemovableMedia::Card> cards = m_cards->snapshot();
                for (int i = 0; i < cards.size(); ++i) {
                    if (cards.at(i).id == cardId) {
                        name = cardDisplayName(cards.at(i));
                        readOnly = cards.at(i).readOnly;
                    }
                }
                if (name.isEmpty() && cardId.startsWith(QLatin1String("card:"))) {
                    name = cardFolderDisplayName(cardId.mid(5));
                }
                map.insert(QStringLiteral("placeCardName"), severalCards() ? name : QString());
                map.insert(QStringLiteral("placeReadOnly"), readOnly && !cardMissing);
            }
        }
    }
    QStringList sources;
    const QList<PlaybackSource> list = Archiver::playbackSources(m_database, e.id, [this, scanned](const EpisodeRow &row) {
        if (!m_downloads->isCardPath(row.downloadPath) || !scanned) {
            return -1;      // the phone (or no scan yet): looked at as before
        }
        return (m_downloads->storageMissing(row.downloadPath) || m_downloads->cardEntryMissing(row.id)) ? 0 : 1;
    });
    for (int i = 0; i < list.size(); ++i) {
        sources.append(list.at(i).url.toString(QUrl::FullyEncoded));
    }
    // (244) Video version preferred for the podcast: streamed first, the
    // audio (download, original, archive) as the fallback
    const ParsedAlternate video = videoAlternate(e);
    if (!video.url.isEmpty()) {
        sources.prepend(QUrl(video.url).toString(QUrl::FullyEncoded));
    }
    map.insert(QStringLiteral("sources"), sources);
    map.insert(QStringLiteral("videoVersion"), !video.url.isEmpty());
    const QList<ParsedAlternate> alternates = m_database->alternates(e.id);
    map.insert(QStringLiteral("hasAlternates"), !alternates.isEmpty());
    // (245) A video or HLS version in the feed (camera symbol, switch)
    bool videoAlternate = false;
    for (int i = 0; i < alternates.size(); ++i) {
        const QString type = alternates.at(i).mimeType.toLower();
        if (type.startsWith(QLatin1String("video/")) || type.contains(QLatin1String("mpegurl"))) {
            videoAlternate = true;
        }
    }
    map.insert(QStringLiteral("hasVideoAlternate"), videoAlternate);
    // (274) What the camera stands for: "stream" (HLS, in the enclosure or as
    // a version), "file" (a plain video file), "" (audio)
    QString videoKind;
    if (e.mimeType.toLower().contains(QLatin1String("mpegurl"))) {
        videoKind = QStringLiteral("stream");
    } else if (e.mimeType.startsWith(QLatin1String("video/"))) {
        videoKind = QStringLiteral("file");
    } else {
        for (int i = 0; i < alternates.size(); ++i) {
            const QString type = alternates.at(i).mimeType.toLower();
            if (type.contains(QLatin1String("mpegurl"))) {
                videoKind = QStringLiteral("stream");
                break;
            }
            if (type.startsWith(QLatin1String("video/"))) {
                videoKind = QStringLiteral("file");
            }
        }
    }
    map.insert(QStringLiteral("videoKind"), videoKind);
    map.insert(QStringLiteral("mimeType"), e.mimeType);
    map.insert(QStringLiteral("fileSize"), double(e.fileSize));
    // (245) Size of the video that would be streamed (the version's length,
    // else bitrate x duration; the file's for a video file), 0 = unknown
    double videoBytes = 0;
    if (!video.url.isEmpty()) {
        videoBytes = video.length > 0 ? double(video.length)
                   : (video.bitrate > 0 && e.duration > 0 ? double(video.bitrate) / 8.0 * e.duration : 0);
    } else if (e.mimeType.startsWith(QLatin1String("video/"))) {
        videoBytes = double(e.fileSize);
    }
    map.insert(QStringLiteral("videoBytes"), videoBytes);

    QVariantList chapters;
    const QList<ParsedChapter> parsed = m_database->chapters(e.id);
    for (int i = 0; i < parsed.size(); ++i) {
        QVariantMap chapter;
        chapter.insert(QStringLiteral("start"), double(parsed.at(i).startMs));
        chapter.insert(QStringLiteral("title"), parsed.at(i).title);
        chapters.append(chapter);
    }
    map.insert(QStringLiteral("chapters"), chapters);
    return map;
}

QVariantMap AppCore::podcast(int podcastId) const
{
    const SlowCall slow("podcast");
    QVariantMap map;
    const PodcastRow p = m_database->podcast(podcastId);
    if (!p.id) {
        return map;
    }
    map.insert(QStringLiteral("podcastId"), int(p.id));
    map.insert(QStringLiteral("title"), p.title);
    map.insert(QStringLiteral("feedTitle"), p.feedTitle);
    map.insert(QStringLiteral("customTitle"), p.customTitle);
    // (245) "Video podcast" on the podcast page
    map.insert(QStringLiteral("video"), m_database->isVideoPodcast(p.id));
    map.insert(QStringLiteral("language"), p.language);
    map.insert(QStringLiteral("categories"), p.categories);
    map.insert(QStringLiteral("author"), p.author);
    map.insert(QStringLiteral("description"), cleanDescription(p.description));
    map.insert(QStringLiteral("coverUrl"), p.coverUrl);
    map.insert(QStringLiteral("link"), p.link);
    map.insert(QStringLiteral("url"), p.url);
    map.insert(QStringLiteral("local"), LocalFolders::isLocalUrl(p.url));      // (478)
    map.insert(QStringLiteral("localPath"), LocalFolders::toPath(p.url));
    if (LocalFolders::isLocalUrl(p.url)) {
        map.insert(QStringLiteral("book"), !isLocalShow(p.id));
        map.insert(QStringLiteral("away"), localAway(p.url));
        map.insert(QStringLiteral("readAt"), double(m_database->setting(QStringLiteral("podcast.%1.localRead").arg(p.id)).toLongLong()) * 1000.0);
    }
    map.insert(QStringLiteral("episodeCount"), p.episodeCount);
    map.insert(QStringLiteral("unplayed"), p.unplayedCount);
    map.insert(QStringLiteral("started"), p.startedCount);
    map.insert(QStringLiteral("archived"), p.archived);
    map.insert(QStringLiteral("manualUpdate"), p.manualUpdate);
    map.insert(QStringLiteral("folderId"), int(p.folderId));
    map.insert(QStringLiteral("archiveFolder"), p.archiveFolder.isEmpty()
               ? QString() : QDir(archiveRoot()).absoluteFilePath(p.archiveFolder));
    map.insert(QStringLiteral("lastError"), shownError(p.lastError));
    map.insert(QStringLiteral("authUser"), p.authUser);
    map.insert(QStringLiteral("downloadedCount"), p.downloadedCount);
    map.insert(QStringLiteral("provisional"), p.provisional);   // (147)
    map.insert(QStringLiteral("newest"), double(p.newestPublished) * 1000.0);   // (158)
    // podcast:funding (83): [{url, title}]
    map.insert(QStringLiteral("funding"), p.funding.isEmpty()
               ? QVariantList() : QJsonDocument::fromJson(p.funding.toUtf8()).array().toVariantList());
    // For the archive dialog: size as declared in the feed (often missing)
    qint64 bytes = 0;
    int withMedia = 0;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    for (int i = 0; i < episodes.size(); ++i) {
        if (!episodes.at(i).url.isEmpty()) {
            ++withMedia;
            bytes += qMax<qint64>(0, episodes.at(i).fileSize);
        }
    }
    map.insert(QStringLiteral("mediaCount"), withMedia);
    map.insert(QStringLiteral("declaredBytes"), double(bytes));
    return map;
}

void AppCore::markPlayed(int episodeId)
{
    m_database->markPlayed(episodeId);
    archiveStateChanged(episodeId);
    afterMarkedPlayed();
    emit episodeChanged(episodeId);
    emit dataChanged();
}

void AppCore::markUnplayed(int episodeId)
{
    m_database->markUnplayed(episodeId);
    // (189) Skipped before: back where it was left (in progress again)
    const int at = skippedAt(episodeId);
    if (at > 0) {
        const EpisodeRow e = m_database->episode(episodeId);
        m_database->recordPlayback(episodeId, 0, at, e.duration);
        clearSkipped(episodeId);
    }
    archiveStateChanged(episodeId);
    emit episodeChanged(episodeId);
    emit dataChanged();
}

void AppCore::removeFromNew(int episodeId)
{
    m_database->clearNew(episodeId);
    emit episodeChanged(episodeId);
    emit dataChanged();
}

void AppCore::restoreNew(int episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (e.id && !e.played && m_database->setNew(episodeId)) {
        emit episodeChanged(episodeId);
        emit dataChanged();
    }
}

int AppCore::homeNewCount() const
{
    return m_database->homeNewCount();
}

// (335) Counts of the page New episodes for the download filter
int AppCore::homeCount(bool onlyNew, bool filtered) const
{
    return m_database->homeCount(onlyNew, filtered);
}

// (335) "Clear %n shown": with a download filter only what the page shows
void AppCore::removeShownFromNew(int upToEpisodeId, const QString &filter)
{
    // (336, review 16 Nov) The filter of the tap, not the one after the countdown
    m_database->clearShownNew(upToEpisodeId, filter);
    // (337) The undo marks of ➕ stay: those episodes are no longer "new",
    // so "Clear shown" did not touch them
    emit dataChanged();
}

int AppCore::newEpisodesSnapshot() const
{
    return int(m_database->maxNewEpisodeId());
}

void AppCore::removeAllFromNew(int upToEpisodeId)
{
    // (302) All of them; nothing left to undo. (340) Not those of hidden
    // podcasts: they keep their flags until shown again (as "Clear %n shown")
    // (322) Of those that were there at the tap (not what the update brought during the countdown)
    m_database->clearAllNew(upToEpisodeId);
    m_triageByPlaylist.clear();
    emit dataChanged();
}

// (302) The user took an episode up: the "new" flag goes (the page keeps the
// row until it is left - see EpisodeListModel::keepVanished). Not for
// Auto-Add and Auto-Download, they do not call this.
void AppCore::triageByUser(int episodeId, bool viaPlaylist)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !e.isNew || e.played) {
        return;
    }
    QElapsedTimer clock;
    clock.start();
    m_database->clearNew(episodeId);
    if (viaPlaylist) {
        m_triageByPlaylist.insert(episodeId);
    }
    const qint64 dbMs = clock.restart();
    emit episodeChanged(episodeId);
    const qint64 episodeMs = clock.restart();
    emit dataChanged();
    // (390, test 4.334: ~1 s ui block right after "Download" on New episodes)
    if (m_timing) {
        qWarning("TIMING triage %d: clearNew %lld ms, episodeChanged %lld ms, dataChanged %lld ms",
                 episodeId, (long long)dbMs, (long long)episodeMs, (long long)clock.elapsed());
    }
}

void AppCore::noteDownloadByUser(int episodeId)
{
    triageByUser(episodeId, false);
}

void AppCore::downloadByUser(int episodeId)
{
    // (415b, Thomas 5 Dez) Before, the episode left "New" first ("weggelegt",
    // only "Undo" left) and the download then failed with "memory card not
    // available": neither downloaded nor in New nor addable
    const bool running = m_downloadProgress.contains(episodeId);
    allowMobileIfAsked(episodeId);
    if (startDownload(episodeId) || running) {
        triageByUser(episodeId, false);
    }
}

// (334) Hide a podcast from the statistics (instead of deleting its listening
// history): its time stays in the log and counts again when shown
bool AppCore::hiddenFromStats(int podcastId) const
{
    return m_database->statsHidden().contains(podcastId);
}

void AppCore::setHiddenFromStats(int podcastId, bool hidden)
{
    QList<qint64> ids = m_database->statsHidden();
    if (hidden == ids.contains(podcastId)) {
        return;
    }
    if (hidden) {
        ids.append(podcastId);
    } else {
        ids.removeAll(podcastId);
    }
    m_database->setStatsHidden(ids);
    emit dataChanged();
}

// The hidden podcasts for the list "n podcasts hidden": title (also of a
// podcast no longer subscribed, from the log) and its whole listening time
QVariantList AppCore::statsHiddenPodcasts() const
{
    QVariantList list;
    const QList<qint64> ids = m_database->statsHidden();
    for (qint64 id : ids) {
        const PodcastRow p = m_database->podcast(id);
        QString title = p.id ? p.title : QString();
        if (title.isEmpty()) {
            title = m_database->listeningTitle(id);
        }
        QVariantMap item;
        item.insert(QStringLiteral("podcastId"), double(id));
        item.insert(QStringLiteral("title"), title.isEmpty() ? tr("Podcast no longer there") : title);
        item.insert(QStringLiteral("seconds"), double(m_database->listenedSeconds(id)));
        item.insert(QStringLiteral("subscribed"), p.id > 0 && !p.provisional);
        list.append(item);
    }
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("title")).toString().localeAwareCompare(
                   b.toMap().value(QStringLiteral("title")).toString()) < 0;
    });
    return list;
}

bool AppCore::hiddenFromNew(int podcastId) const
{
    return m_database->hiddenFromNew().contains(podcastId);
}

void AppCore::setHiddenFromNew(int podcastId, bool hidden)
{
    QList<qint64> ids = m_database->hiddenFromNew();
    const bool now = ids.contains(podcastId);
    if (hidden == now) {
        return;
    }
    if (hidden) {
        ids.append(podcastId);
    } else {
        // (340, review) Shown again with its flags: the line and the choice
        // page show beforehand how many new episodes come back (302 cleared
        // them here, which emptied exactly what the line had promised)
        ids.removeAll(podcastId);
    }
    m_database->setHiddenFromNew(ids);
    if (ids.isEmpty() && m_database->showHiddenOnHome()) {
        m_database->setShowHiddenOnHome(false);     // (398e, review) nothing hidden: the switch ends with it
        emit showHiddenEpisodesChanged();
    }
    emit dataChanged();
}

// (398e) Off at every start (not stored): the podcasts stay hidden in the
// settings, the page only looks at them for now
bool AppCore::showHiddenEpisodes() const
{
    return m_database->showHiddenOnHome();
}

void AppCore::setShowHiddenEpisodes(bool on)
{
    if (on == m_database->showHiddenOnHome()) {
        return;
    }
    m_database->setShowHiddenOnHome(on);
    emit showHiddenEpisodesChanged();
    emit dataChanged();     // the list and the numbers are read again
}

// (340) Hidden podcasts that are still subscribed (the list can hold ids
// of podcasts removed meanwhile)
int AppCore::hiddenFromNewCount() const
{
    return m_database->hiddenFromNewCount();
}

int AppCore::homeHiddenCount(bool onlyNew) const
{
    return m_database->homeHiddenCount(onlyNew);
}

// (340) All subscribed podcasts for the choice page "Show in New episodes":
// title, hidden or not, and its unplayed (onlyNew: new) episodes
QVariantList AppCore::newChoicePodcasts(bool onlyNew) const
{
    QVariantList list;
    const QList<qint64> hidden = m_database->hiddenFromNew();
    const QHash<qint64, int> counts = m_database->homeCountsByPodcast(onlyNew);
    const QList<PodcastRow> podcasts = m_database->podcasts();
    int order = 0;
    for (const PodcastRow &p : podcasts) {
        if (p.provisional || (LocalFolders::isLocalUrl(p.url) && !isLocalShow(p.id))) {     // (478) books are never there
            continue;
        }
        QVariantMap item;
        item.insert(QStringLiteral("podcastId"), double(p.id));
        item.insert(QStringLiteral("title"), p.title.isEmpty() ? p.url : p.title);
        item.insert(QStringLiteral("hidden"), hidden.contains(p.id));
        item.insert(QStringLiteral("order"), order++);
        item.insert(QStringLiteral("count"), counts.value(p.id));
        // (436) Date of the newest episode (ms, 0 = none)
        item.insert(QStringLiteral("newest"), double(p.newestPublished) * 1000.0);
        list.append(item);
    }
    // (436, Thomas 16 Dec) The hidden ones first, each part by title
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap ma = a.toMap();
        const QVariantMap mb = b.toMap();
        const bool ha = ma.value(QStringLiteral("hidden")).toBool();
        const bool hb = mb.value(QStringLiteral("hidden")).toBool();
        if (ha != hb) {
            return ha;
        }
        return Database::comparePodcastTitles(ma.value(QStringLiteral("title")).toString(),
                                              mb.value(QStringLiteral("title")).toString()) < 0;
    });
    // (461) The place by title alone, so the page can sort again when a switch is turned
    QList<int> byTitle;
    for (int i = 0; i < list.size(); ++i) {
        byTitle.append(i);
    }
    std::sort(byTitle.begin(), byTitle.end(), [&list](int x, int y) {
        return Database::comparePodcastTitles(list.at(x).toMap().value(QStringLiteral("title")).toString(),
                                              list.at(y).toMap().value(QStringLiteral("title")).toString()) < 0;
    });
    for (int rank = 0; rank < byTitle.size(); ++rank) {
        QVariantMap item = list.at(byTitle.at(rank)).toMap();
        item.insert(QStringLiteral("order"), rank);
        list[byTitle.at(rank)] = item;
    }
    return list;
}

QVariantList AppCore::newChoiceEpisodes(int podcastId, bool onlyNew) const
{
    return m_database->homeEpisodesOfPodcast(podcastId, onlyNew, 100);
}

// (340) "All" / "None" on the choice page: one change, one reload
void AppCore::setAllHiddenFromNew(bool hidden)
{
    const QList<qint64> before = m_database->hiddenFromNew();
    QList<qint64> ids;
    if (hidden) {
        const QList<PodcastRow> podcasts = m_database->podcasts();
        for (const PodcastRow &p : podcasts) {
            if (!p.provisional && !LocalFolders::isLocalUrl(p.url)) {
                ids.append(p.id);
            }
        }
    }
    if (ids == before) {
        return;
    }
    m_database->setHiddenFromNew(ids);
    if (ids.isEmpty() && m_database->showHiddenOnHome()) {
        m_database->setShowHiddenOnHome(false);     // (463) as setHiddenFromNew: nothing hidden, the switch ends
        emit showHiddenEpisodesChanged();
    }
    emit dataChanged();
}

// (463) For the undo of "Hide all" / "None" on the choice page
QVariantList AppCore::hiddenFromNewIds() const
{
    QVariantList list;
    const QList<qint64> ids = m_database->hiddenFromNew();
    for (qint64 id : ids) {
        list.append(id);
    }
    return list;
}

void AppCore::restoreHiddenFromNew(const QVariantList &list)
{
    QList<qint64> ids;
    for (const QVariant &v : list) {
        bool ok = false;
        const qint64 id = v.toLongLong(&ok);
        if (ok && id > 0 && !ids.contains(id)) {
            ids.append(id);
        }
    }
    if (ids == m_database->hiddenFromNew()) {
        return;
    }
    m_database->setHiddenFromNew(ids);
    if (ids.isEmpty() && m_database->showHiddenOnHome()) {
        m_database->setShowHiddenOnHome(false);
        emit showHiddenEpisodesChanged();
    }
    emit dataChanged();
}

// (473) Two parts: a worker makes a fresh copy, "before-merge.db" (restorable on Settings → Backup;
// 320, code review: before only the first merge got one), then the podcasts are merged. In the GUI
// thread the copy held up a large database for seconds
void AppCore::mergeDuplicate(qint64 from, qint64 into)
{
    const QPair<qint64, qint64> pair(from, into);
    if (m_restoring || m_mergeQueue.contains(pair)) {
        return;
    }
    m_mergeQueue.append(pair);
    if (!m_mergeCopying && !m_mergeTimer.isActive()) {
        m_mergeTimer.start(0);      // not from within the feed update that found it
    }
}

// What must not run while podcasts are merged; tried again when it is over
bool AppCore::mergeHindered() const
{
    return m_updater->isBusy() || m_sync->isRunning() || m_downloads->isBusy() || m_archiver->isRunning()
            || removalOrMoveBusy() || relinkPending() || backupRunning();
}

// Both still there, and no episode of it is in the player (else the next update finds it again)
bool AppCore::mergePossible(qint64 from, qint64 into) const
{
    if (!m_database->podcast(from).id || !m_database->podcast(into).id) {
        return false;
    }
    const EpisodeRow current = m_database->episode(m_currentEpisode);
    if (current.id && current.podcastId == from) {
        qWarning() << "Duplicate subscription" << from << "of" << into << "left for later (busy)";
        return false;
    }
    return true;
}

void AppCore::startMergeCopy()
{
    // No copy for nothing: it would replace the one of the last merge
    for (int i = m_mergeQueue.size() - 1; i >= 0; --i) {
        if (!mergePossible(m_mergeQueue.at(i).first, m_mergeQueue.at(i).second)) {
            m_mergeQueue.removeAt(i);
        }
    }
    if (m_mergeQueue.isEmpty() || m_mergeCopying || m_restoring) {
        return;
    }
    if (mergeHindered()) {
        m_mergeTimer.start(5000);
        return;
    }
    if (!QDir().mkpath(backupDirectory())) {
        m_mergeQueue.clear();
        return;
    }
    stampBackup();
    m_mergeCopying = true;
    m_copier->copyAside(databasePath(), backupDirectory() + QStringLiteral("/before-merge.db"));
}

void AppCore::onMergeCopied(int error)
{
    m_mergeCopying = false;
    packBackupsLater();
    if (error != DatabaseCopy::NoError) {
        qWarning("Duplicate subscriptions not merged: no backup copy (%d)", error);
        m_mergeQueue.clear();       // the next update or start finds them again
        return;
    }
    if (mergeHindered()) {
        m_mergeTimer.start(5000);   // something began meanwhile: later, with a new copy
        return;
    }
    const QList<QPair<qint64, qint64> > pairs = m_mergeQueue;
    m_mergeQueue.clear();
    for (int i = 0; i < pairs.size(); ++i) {
        mergeNow(pairs.at(i).first, pairs.at(i).second);
    }
    markFoldersChanged(0);          // (375)
}

void AppCore::mergeNow(qint64 from, qint64 into)
{
    if (!mergePossible(from, into)) {
        return;
    }
    const QString title = m_database->podcast(into).title;
    // (320, code review) Files of the source that the merge does not take over
    // (the same episode is downloaded in both) would stay without an entry
    QStringList sourceFiles;
    {
        const QList<EpisodeRow> src = m_database->episodes(from, -1, Database::Downloaded);
        for (int i = 0; i < src.size(); ++i) {
            if (!staysOnDelete(src.at(i))) {
                sourceFiles.append(src.at(i).downloadPath);
            }
        }
    }
    const QString fromUrl = m_database->feedState(from).url;
    if (m_database->mergePodcasts(from, into)) {
        m_transcripts->feedMoved(into, fromUrl, m_database->feedState(into).url);     // (468)
        // (470, review) An own transcript follows to the episode that remains
        const QList<QPair<QString, QString> > guids = m_database->lastMergeGuids();
        for (int i = 0; i < guids.size(); ++i) {
            m_transcripts->guidChanged(into, guids.at(i).first, guids.at(i).second);
        }
        emit favoritesChanged(0);   // (445, review) a heart both episodes had counts once now
        emit bookmarksChanged(0);   // (458, review) the bookmarks and the folder marks moved too
        emit savedFoldersChanged();
        // (444, review 1.7.3) A download taken over by an episode of the remaining
        // subscription keeps its protection: "kept" marks are kept by episode id
        {
            const QList<QPair<qint64, qint64> > moved = m_database->lastMergeDownloads();
            for (int i = 0; i < moved.size(); ++i) {
                if (keptInPlace().contains(moved.at(i).first)) {
                    setKeptInPlace(moved.at(i).second, true, false);
                    setKeptInPlace(moved.at(i).first, false, false);
                }
                if (keptByHand().contains(moved.at(i).first)) {
                    setKeptByHand(moved.at(i).second, true, false);
                    setKeptByHand(moved.at(i).first, false, false);
                }
                // (482) The memory card's mark and a mark still to come, too
                if (cardKept().contains(moved.at(i).first)) {
                    setCardKept(moved.at(i).second, true);
                    setCardKept(moved.at(i).first, false);
                }
                if (rekeepIds().contains(moved.at(i).first)) {
                    setRekeep(moved.at(i).second, true);
                    setRekeep(moved.at(i).first, false);
                }
            }
            saveKeptInPlace();
            saveKeptByHand();
        }
        // (337, review 16 Nov) "Hidden" (statistics, New episodes) goes with
        // the episodes and the listening log to the remaining podcast
        {
            QList<qint64> stats = m_database->statsHidden();
            if (stats.removeAll(from) > 0) {
                if (!stats.contains(into)) {
                    stats.append(into);
                }
                m_database->setStatsHidden(stats);
            }
            QList<qint64> fresh = m_database->hiddenFromNew();
            if (fresh.removeAll(from) > 0) {
                if (!fresh.contains(into)) {
                    fresh.append(into);
                }
                m_database->setHiddenFromNew(fresh);
            }
        }
        QSet<QString> used;
        const QList<EpisodeRow> now = m_database->episodes(into, -1, Database::Downloaded);
        for (int i = 0; i < now.size(); ++i) {
            used.insert(now.at(i).downloadPath);
        }
        for (int i = 0; i < sourceFiles.size(); ++i) {
            if (!used.contains(sourceFiles.at(i))) {
                LocalFolders::removeFile(sourceFiles.at(i));
            }
        }
        qWarning() << "Duplicate subscription" << from << "merged into" << into << title;
        // (431, code review 412) The merge moved playlist rows to other episode ids
        reloadQueue();
        emit queueChanged();
        emit listsChanged();        // (476) the rules name the remaining one
        emit dataChanged();
        emitMessage(tr("Duplicate subscription merged: %1").arg(title));
    }
}

void AppCore::mergeCaseDuplicates()
{
    const QList<QPair<qint64, qint64>> pairs = m_database->caseDuplicates();
    for (int i = 0; i < pairs.size(); ++i) {
        mergeDuplicate(pairs.at(i).first, pairs.at(i).second);
    }
}

QVariantList AppCore::markablePodcasts(bool keepNewest) const
{
    QVariantList list;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        // (482) Not audiobooks: their place is what counts, the book page has its own action
        if (podcasts.at(i).provisional || isLocalBook(int(podcasts.at(i).id))) {
            continue;
        }
        const int count = m_database->markAllPlayedCount(podcasts.at(i).id, keepNewest);
        if (count > 0) {
            QVariantMap map;
            map.insert(QStringLiteral("podcastId"), int(podcasts.at(i).id));
            map.insert(QStringLiteral("title"), podcasts.at(i).title);
            map.insert(QStringLiteral("count"), count);
            map.insert(QStringLiteral("archived"), podcasts.at(i).archived);
            list.append(map);
        }
    }
    return list;
}

QVariantList AppCore::unplayedToDownload(int newest) const
{
    QVariantList list;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        const PodcastRow &p = podcasts.at(i);
        if (p.provisional || p.archived) {
            continue;
        }
        // Newest first
        const QList<EpisodeRow> episodes = m_database->episodes(p.id, -1, Database::Unplayed);
        int count = 0;
        qint64 bytes = 0;
        QVariantList ids;
        for (const EpisodeRow &e : episodes) {
            if (e.downloaded || noDownload(e.url) || m_downloadProgress.contains(int(e.id))) {
                continue;
            }
            if (newest > 0 && count >= newest) {
                break;
            }
            ++count;
            bytes += qMax<qint64>(0, e.fileSize);
            ids.append(int(e.id));
        }
        if (count > 0) {
            QVariantMap map;
            map.insert(QStringLiteral("podcastId"), int(p.id));
            map.insert(QStringLiteral("title"), p.customTitle.isEmpty() ? p.title : p.customTitle);
            map.insert(QStringLiteral("count"), count);
            map.insert(QStringLiteral("bytes"), double(bytes));
            map.insert(QStringLiteral("ids"), ids);
            list.append(map);
        }
    }
    return list;
}

void AppCore::markEverythingPlayed(bool keepNewest, const QVariantList &podcastIds)
{
    // (248) Only the chosen podcasts (empty = all)
    QSet<qint64> chosen;
    for (int i = 0; i < podcastIds.size(); ++i) {
        chosen.insert(podcastIds.at(i).toLongLong());
    }
    const QList<PodcastRow> podcasts = m_database->podcasts();
    int count = 0;
    for (int i = 0; i < podcasts.size(); ++i) {
        if (podcasts.at(i).provisional || isLocalBook(int(podcasts.at(i).id))
                || (!chosen.isEmpty() && !chosen.contains(podcasts.at(i).id))) {
            continue;
        }
        count += m_database->markAllPlayed(podcasts.at(i).id, keepNewest);
        if (!podcasts.at(i).archiveFolder.isEmpty()) {
            m_metadataDirty.insert(podcasts.at(i).id);
        }
    }
    if (!m_metadataDirty.isEmpty()) {
        m_metadataTimer->start();
    }
    afterMarkedPlayed();
    emit dataChanged();
    emitMessage(tr("%n episodes marked as played", "", count));
}

void AppCore::markAllPlayed(int podcastId)
{
    const int count = m_database->markAllPlayed(podcastId);
    afterMarkedPlayed();
    if (!m_database->podcast(podcastId).archiveFolder.isEmpty()) {
        m_metadataDirty.insert(podcastId);
        m_metadataTimer->start();
    }
    emit dataChanged();
    emitMessage(isLocalBook(podcastId) ? tr("%n files marked as played", "", count)     // (484)
                                       : tr("%n episodes marked as played", "", count));
}

void AppCore::setNotesChapters(int podcastId, const QString &value)
{
    if (podcastId > 0) {
        const QString own = (value == QLatin1String("on") || value == QLatin1String("off")) ? value : QString();
        m_database->setSetting(QStringLiteral("podcast.%1.notesChapters").arg(podcastId), own);
    } else {
        m_database->setSetting(QStringLiteral("playback.notesChapters"),
                               value == QLatin1String("0") ? QStringLiteral("0") : QStringLiteral("1"));
    }
    emit settingsChanged();
    emit dataChanged();
}

void AppCore::confirmedLength(int episodeId, int seconds)
{
    if (seconds > 0 && m_database->trimNotesChapters(episodeId, seconds)) {
        emit episodeChanged(episodeId);
    }
}

void AppCore::recordPlayback(int episodeId, int started, int position, int total)
{
    const bool wasPlayed = m_database->episode(episodeId).played;
    m_database->recordPlayback(episodeId, started, position, total);
    // (254) The new position replaces the skip position (189)
    clearSkipped(episodeId);
    archiveStateChanged(episodeId);
    emit episodeChanged(episodeId);
    // Played state changed: counts in the lists change too
    const bool played = m_database->episode(episodeId).played;
    if (played && !wasPlayed) {
        afterPlayed();
    }
    if (played != wasPlayed) {
        emit dataChanged();
    }
}

void AppCore::refreshPodcast(int podcastId)
{
    if (isLocalPodcast(podcastId)) {        // (478) no feed: the folder is looked at
        rescanLocal(podcastId);
        QTimer::singleShot(0, this, [this, podcastId]() { emit podcastRefreshed(podcastId, false); });
        return;
    }
    // Full update: the feed may answer 304 although the links in it changed
    m_updater->updatePodcast(podcastId, true);
    emit updatingChanged();
}

void AppCore::loadChapters(int episodeId)
{
    m_chapters->load(QList<qint64>() << episodeId);
}

// --- Transcripts (468) -------------------------------------------------------

void AppCore::setupTranscripts()
{
    m_transcripts = new TranscriptManager(m_database, QFileInfo(databasePath()).absolutePath() + QStringLiteral("/transcripts"),
                                          [this](qint64 podcastId) { return m_updater->password(podcastId); }, this,
                                          QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                          + QStringLiteral("/transcript-search"));
    // Several podcasts removed at once: one clean-up
    m_transcriptCleaner = new QTimer(this);
    m_transcriptCleaner->setSingleShot(true);
    m_transcriptCleaner->setInterval(500);
    connect(m_transcriptCleaner, &QTimer::timeout, this, &AppCore::cleanTranscripts);
    m_database->setUrlChanged([this](qint64 id, const QString &oldUrl, const QString &newUrl) {
        m_transcripts->feedMoved(id, oldUrl, newUrl);
    });
    m_database->setGuidChanged([this](qint64 podcastId, const QString &oldGuid, const QString &newGuid) {
        m_transcripts->guidChanged(podcastId, oldGuid, newGuid);
    });
    m_transcripts->takeFromBackup();      // (469) what an interrupted restore left
    connect(m_transcripts, &TranscriptManager::fileRead, this, &AppCore::describeTranscriptFile);
    connect(m_transcripts, &TranscriptManager::changed, this, [this](qint64 id) {
        emit transcriptChanged(int(id));
    });
    // (478) One that comes after the episode was kept
    connect(m_transcripts, &TranscriptManager::stored, this, [this](qint64 id) {
        const EpisodeRow e = m_database->episode(id);
        if (isKept(e)) {
            markFoldersChanged(e.podcastId);
        }
    });
    connect(m_transcripts, &TranscriptManager::progress, this, [this](qint64 id, qint64 received, qint64 total) {
        emit transcriptProgress(int(id), double(received), double(total));
    });
    connect(m_transcripts, &TranscriptManager::unchanged, this, [this]() {
        emitMessage(tr("The transcript has not changed"));
    });
    connect(m_transcripts, &TranscriptManager::storeFailed, this, [this](qint64 id, const QString &) {
        emit transcriptFailed(int(id), tr("The transcript could not be saved. Is there space left on the phone?"));
    });
    connect(m_transcripts, &TranscriptManager::failed, this, [this](qint64 id, int kind, int code, int status) {
        QString text;
        if (kind == TranscriptManager::FileFailure) {
            switch (code) {
            case Transcript::Empty: text = tr("The transcript is empty."); break;
            case Transcript::TooLarge: text = tr("The transcript is too large (more than 5 MB)."); break;
            case Transcript::WebPage: text = tr("The server sent a web page instead of the transcript."); break;
            default: text = tr("The file from the server cannot be read as a transcript."); break;
            }
        } else {
            switch (code) {
            case TranscriptLoader::Insecure: text = tr("Not loaded: the server offers the transcript only without encryption."); break;
            case TranscriptLoader::NotFound: text = tr("The transcript is not on the server any more."); break;
            case TranscriptLoader::Denied: text = tr("The server does not give out the transcript (login needed)."); break;
            case TranscriptLoader::ServerError: text = tr("The server reports an error (HTTP %1). Try again later.").arg(status); break;
            case TranscriptLoader::Timeout: text = tr("The server does not answer. Try again later."); break;
            case TranscriptLoader::TooLarge: text = tr("The transcript is too large (more than 5 MB)."); break;
            case TranscriptLoader::NoConnection: text = tr("No connection to the server. Is the phone online?"); break;
            default: text = tr("The address of the transcript in the feed does not work."); break;
            }
        }
        emit transcriptFailed(int(id), text);
    });

    // (474) What is loaded without a tap
    TranscriptFetcher::Surroundings around;
    around.wifi = [this]() { return onWifi(); };
    around.online = [this]() { return hasNetwork(); };
    around.room = [this]() { return storageAllows(1048576, true); };
    around.busy = [this]() { return m_restoring || m_closing || relinkPending(); };
    around.leaving = [this](qint64 id) {
        return (m_removal.active && m_removal.podcastId == id) || m_removalWaiting.contains(int(id));
    };
    m_transcriptFetcher = new TranscriptFetcher(m_database, m_transcripts, around, this);
    connect(m_transcriptFetcher, &TranscriptFetcher::taskChanged, this, &AppCore::transcriptTaskChanged);
    connect(m_transcriptFetcher, &TranscriptFetcher::taskEnded, this, &AppCore::tellTranscriptTask);
    // Many at once are told once
    m_transcriptsTimer = new QTimer(this);
    m_transcriptsTimer->setSingleShot(true);
    m_transcriptsTimer->setInterval(400);
    connect(m_transcriptsTimer, &QTimer::timeout, this, &AppCore::transcriptsChanged);
    connect(this, &AppCore::transcriptsChanged, this, [this]() { m_missingTranscripts = -1; });
    connect(m_transcripts, &TranscriptManager::paragraphsRead, this, [this](int number, const TranscriptParagraphs &paragraphs) {
        if (number == m_quotesNumber) {
            m_quotes = paragraphs;
            emit savedQuotesRead();
        }
    });
    connect(m_transcripts, &TranscriptManager::ended, this, [this]() { m_transcriptsTimer->start(); });
    connect(m_transcripts->searcher(), &TranscriptSearcher::progress, this, &AppCore::transcriptSearchProgress);
    connect(m_transcripts->searcher(), &TranscriptSearcher::finished, this, [this](const TranscriptHitsPtr &hits) {
        QVariantList episodes;
        for (int i = 0; i < hits->list.size(); ++i) {
            const TranscriptHit &hit = hits->list.at(i);
            const EpisodeRow e = m_database->episode(hit.episodeId);
            if (!e.id) {
                continue;
            }
            QVariantMap map;
            map.insert(QStringLiteral("episodeId"), int(e.id));
            map.insert(QStringLiteral("title"), e.title);
            map.insert(QStringLiteral("podcastTitle"), e.podcastTitle);
            map.insert(QStringLiteral("imageUrl"), e.displayImageUrl);
            map.insert(QStringLiteral("published"), isBookFile(e) ? 0.0 : double(e.published) * 1000.0);
            map.insert(QStringLiteral("played"), e.played);
            map.insert(QStringLiteral("count"), hit.count);
            QVariantList passages;
            for (int j = 0; j < hit.passages.size(); ++j) {
                const TranscriptPassage &passage = hit.passages.at(j);
                QVariantMap piece;
                piece.insert(QStringLiteral("row"), passage.row);
                piece.insert(QStringLiteral("seconds"), passage.startMs < 0 ? -1 : int(passage.startMs / 1000));
                piece.insert(QStringLiteral("text"), passage.text);
                passages.append(piece);
            }
            map.insert(QStringLiteral("passages"), passages);
            episodes.append(map);
        }
        QVariantMap result;
        result.insert(QStringLiteral("searched"), hits->searched);
        result.insert(QStringLiteral("more"), hits->more);
        result.insert(QStringLiteral("episodes"), episodes);
        emit transcriptsFound(hits->number, result);
    });
}

void AppCore::onNetworkChanged()
{
    const bool wifi = onWifi();
    if (wifi && !m_hadWifi) {
        QTimer::singleShot(5000, this, &AppCore::wantNextcloudLook);       // (475)
        QTimer::singleShot(5000, m_transcriptFetcher, &TranscriptFetcher::lookForNew);
    }
    m_hadWifi = wifi;
    updateWifiHold();
}

QString AppCore::transcriptRule(int podcastId) const
{
    return podcastId > 0 ? m_transcriptFetcher->ownRule(podcastId) : m_transcriptFetcher->globalRule();
}

void AppCore::setTranscriptRule(int podcastId, const QString &rule)
{
    m_transcriptFetcher->setRule(podcastId, rule);
    emit settingsChanged();
}

QVariantMap AppCore::podcastTranscripts(int podcastId) const
{
    QVariantMap map;
    map.insert(QStringLiteral("offered"), m_database->hasTranscriptOffers(podcastId));
    map.insert(QStringLiteral("stored"), m_transcripts->countOf(podcastId));
    return map;
}

QVariantMap AppCore::missingTranscripts(int podcastId, int newest) const
{
    const TranscriptFetcher::Missing missing = m_transcriptFetcher->missing(podcastId, newest);
    const int loaded = m_transcripts->loadedCount();
    QVariantMap map;
    map.insert(QStringLiteral("count"), missing.list.size());
    // No feed says how large they are: as large as the loaded ones on average (a few say nothing)
    map.insert(QStringLiteral("bytes"), loaded >= 5 ? double(m_transcripts->loadedBytes()) / loaded * missing.list.size() : -1.0);
    map.insert(QStringLiteral("notThere"), missing.notThere);
    map.insert(QStringLiteral("removed"), missing.removed);
    return map;
}

bool AppCore::startTranscriptTask(int podcastId, int newest, bool mobile)
{
    return m_transcriptFetcher->startTask(podcastId, newest, mobile);
}

void AppCore::stopTranscriptTask()
{
    m_transcriptFetcher->stopTask();
}

QVariantMap AppCore::transcriptTask() const
{
    const TranscriptFetcher::Task &task = m_transcriptFetcher->task();
    QVariantMap map;
    map.insert(QStringLiteral("running"), task.running);
    map.insert(QStringLiteral("podcastId"), int(task.podcastId));
    map.insert(QStringLiteral("title"), task.podcastId > 0 ? m_database->podcast(task.podcastId).title : QString());
    map.insert(QStringLiteral("total"), task.total);
    map.insert(QStringLiteral("done"), task.done);
    map.insert(QStringLiteral("loaded"), task.loaded);
    map.insert(QStringLiteral("notAvailable"), task.notAvailable);
    map.insert(QStringLiteral("end"), task.end == TranscriptFetcher::Stopped ? QStringLiteral("stopped")
                                    : task.end == TranscriptFetcher::NoWifi ? QStringLiteral("wifi")
                                    : task.end == TranscriptFetcher::NoConnection ? QStringLiteral("connection")
                                    : task.end == TranscriptFetcher::NoSpace ? QStringLiteral("space")
                                                                             : QStringLiteral("finished"));
    return map;
}

void AppCore::tellTranscriptTask()
{
    const TranscriptFetcher::Task &task = m_transcriptFetcher->task();
    m_transcriptsTimer->start();
    if (m_restoring || task.end == TranscriptFetcher::Stopped) {
        return;     // the user knows
    }
    QString text = tr("%n transcripts loaded", "", task.loaded);
    if (task.notAvailable > 0) {
        text += QStringLiteral(", ") + tr("%n not available", "", task.notAvailable);
    }
    if (task.end == TranscriptFetcher::NoWifi) {
        text = tr("Loading transcripts stopped: no Wi-Fi.") + QLatin1Char(' ') + text;
    } else if (task.end == TranscriptFetcher::NoConnection) {
        text = tr("Loading transcripts stopped: no connection.") + QLatin1Char(' ') + text;
    } else if (task.end == TranscriptFetcher::NoSpace) {
        text = tr("Loading transcripts stopped: not enough space.") + QLatin1Char(' ') + text;
    }
    emitMessage(text);
}

void AppCore::removeLoadedTranscripts()
{
    m_transcriptFetcher->stopAll();
    const int removed = m_transcripts->removeLoaded();
    qInfo("Transcripts: %d loaded ones deleted by hand", removed);
    emitMessage(tr("%n transcripts deleted", "", removed));
    emit transcriptsChanged();
}

int AppCore::missingTranscriptCount()
{
    if (m_missingTranscripts < 0) {
        m_missingTranscripts = m_transcriptFetcher->missing(0, 0).list.size();
    }
    return m_missingTranscripts;
}

int AppCore::transcriptCount() const
{
    return m_transcripts->searchCount();
}

int AppCore::searchTranscripts(const QString &term)
{
    return m_transcripts->startSearch(term);
}

void AppCore::stopTranscriptSearch()
{
    m_transcripts->stopSearch();
}

QString AppCore::markedText(const QString &text, const QString &term, const QString &color) const
{
    return TranscriptText::markup(text, TranscriptText::fold(term.trimmed()), color);
}

QVariantMap AppCore::transcriptInfo(int episodeId) const
{
    const TranscriptManager::Info info = m_transcripts->info(episodeId);
    QVariantMap map;
    map.insert(QStringLiteral("state"), info.state == TranscriptManager::Stored ? QStringLiteral("stored")
                                      : info.state == TranscriptManager::Loading ? QStringLiteral("loading")
                                      : info.state == TranscriptManager::Offered ? QStringLiteral("offered")
                                                                                 : QStringLiteral("none"));
    map.insert(QStringLiteral("stored"), info.stored);
    map.insert(QStringLiteral("own"), info.own);
    map.insert(QStringLiteral("offered"), info.offered);
    map.insert(QStringLiteral("format"), info.format == Transcript::Unknown || info.format == Transcript::Unsupported
               ? QString() : Transcript::suffixOf(info.format).toUpper());
    map.insert(QStringLiteral("language"), languageName(info.language));
    map.insert(QStringLiteral("host"), info.host);
    return map;
}

void AppCore::loadTranscript(int episodeId)
{
    m_transcripts->load(episodeId);
}

void AppCore::cancelTranscript(int episodeId)
{
    m_transcripts->cancel(episodeId);
}

void AppCore::removeTranscript(int episodeId)
{
    if (!m_transcripts->remove(episodeId)) {
        emitMessage(tr("The transcript could not be deleted"));
    }
    m_transcriptsTimer->start();
    emit episodeChanged(episodeId);     // (470) the symbol in the lists
}

int AppCore::readTranscriptFile(const QString &path)
{
    return m_transcripts->readFile(path);
}

void AppCore::dropTranscriptFile(int number)
{
    m_transcripts->dropFile(number);
}

bool AppCore::useTranscriptFile(int number, int episodeId)
{
    QString error;
    if (!m_transcripts->useFile(number, episodeId, &error)) {
        emitMessage(tr("The transcript could not be saved. Is there space left on the phone?"));
        return false;
    }
    m_transcriptsTimer->start();
    emit episodeChanged(episodeId);     // the symbol in the lists
    return true;
}

static QVariantMap transcriptPiece(const TranscriptBlock &b)
{
    QVariantMap piece;
    piece.insert(QStringLiteral("seconds"), b.startMs < 0 ? -1 : int(b.startMs / 1000));
    piece.insert(QStringLiteral("speaker"), b.speaker);
    piece.insert(QStringLiteral("text"), b.text);
    return piece;
}

void AppCore::describeTranscriptFile(int number, const TranscriptPtr &transcript)
{
    QVariantMap map;
    QString error;
    switch (transcript->error) {
    case Transcript::NoError: break;
    case Transcript::Empty: error = tr("The file is empty."); break;
    case Transcript::TooLarge: error = tr("The file is too large (more than 5 MB)."); break;
    case Transcript::NotText: error = tr("This is not a text file."); break;
    default: error = tr("The file cannot be read as a transcript."); break;
    }
    const QList<TranscriptBlock> &blocks = transcript->blocks;
    qint64 last = 0;
    QSet<QString> speakers;
    for (int i = 0; i < blocks.size(); ++i) {
        last = qMax(last, qMax(blocks.at(i).startMs, blocks.at(i).endMs));
        if (!blocks.at(i).speaker.isEmpty()) {
            speakers.insert(blocks.at(i).speaker);
        }
    }
    const int Shown = 3;
    QVariantList first;
    for (int i = 0; i < blocks.size() && i < Shown; ++i) {
        first.append(transcriptPiece(blocks.at(i)));
    }
    QVariantList end;
    if (blocks.size() > Shown) {
        end.append(transcriptPiece(blocks.last()));
    }
    map.insert(QStringLiteral("error"), error);
    map.insert(QStringLiteral("format"), Transcript::suffixOf(transcript->format).toUpper());
    map.insert(QStringLiteral("timed"), transcript->timed);
    map.insert(QStringLiteral("last"), transcript->timed ? int(last / 1000) : -1);
    map.insert(QStringLiteral("speakers"), speakers.size());
    map.insert(QStringLiteral("count"), blocks.size());
    map.insert(QStringLiteral("first"), first);
    map.insert(QStringLiteral("end"), end);
    emit transcriptFileRead(number, map);
}

QVariantMap AppCore::transcriptFileFit(int episodeId, int lastSeconds) const
{
    const EpisodeRow e = m_database->episode(episodeId);
    const Transcript::Fit fit = Transcript::fitOf(qint64(lastSeconds) * 1000, qint64(e.duration) * 1000);
    QVariantMap map;
    map.insert(QStringLiteral("duration"), e.duration);
    map.insert(QStringLiteral("fit"), fit == Transcript::TooShort ? QStringLiteral("short")
                                    : fit == Transcript::TooLong ? QStringLiteral("long")
                                    : fit == Transcript::Fits ? QStringLiteral("ok") : QString());
    return map;
}

static QString fileSafeName(const QString &title);
static QString shareClock(int seconds);

// "Documents/Sailcast": short, the message must not hide the page (470)
static QString shownFolder(const QString &folder)
{
    const QString home = QDir::homePath() + QLatin1Char('/');
    return folder.startsWith(home) ? folder.mid(home.size()) : folder;
}

QString AppCore::saveTranscript(int episodeId)
{
    const QString source = m_transcripts->filePath(episodeId);
    QFile file(source);
    if (source.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        emitMessage(tr("The transcript could not be saved"));
        return QString();
    }
    const QByteArray data = file.readAll();
    file.close();
    const EpisodeRow e = m_database->episode(episodeId);
    const QString name = fileSafeName(e.podcastTitle) + QLatin1Char('_') + fileSafeName(e.title);
    const QString suffix = QLatin1Char('.') + QFileInfo(source).suffix();
    const QStringList folders = QStringList()
            << QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/Sailcast")
            << QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    for (int i = 0; i < folders.size(); ++i) {
        if (!QDir().mkpath(folders.at(i))) {
            continue;
        }
        // The same file is not saved twice; another one of that name stays
        QString path;
        for (int n = 1; ; ++n) {
            path = folders.at(i) + QLatin1Char('/') + name + (n > 1 ? QLatin1Char('-') + QString::number(n) : QString()) + suffix;
            QFile there(path);
            if (!there.exists()) {
                break;
            }
            if (there.size() == data.size() && there.open(QIODevice::ReadOnly) && there.readAll() == data) {
                emitMessage(tr("Already saved in %1").arg(shownFolder(folders.at(i))));
                return path;
            }
        }
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit()) {
            emitMessage(tr("Saved in %1").arg(shownFolder(folders.at(i))));
            return path;
        }
    }
    emitMessage(tr("The transcript could not be saved"));
    return QString();
}

QVariantMap AppCore::transcriptShareText(int episodeId, int seconds, const QString &speaker, const QString &text) const
{
    QVariantMap map;
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id) {
        return map;
    }
    QString head = e.podcastTitle.isEmpty() ? e.title : QStringLiteral("%1: %2").arg(e.podcastTitle, e.title);
    if (seconds >= 0) {
        head += QStringLiteral(" (") + shareClock(seconds) + QLatin1Char(')');
    }
    QString all = xr("From the transcript:") + QStringLiteral("\n\n") + shareEpisodeBlock(e) + QStringLiteral("\n\n")
            + (seconds >= 0 ? shareClock(seconds) + QStringLiteral(" – ") : QString())
            + (speaker.isEmpty() ? QString() : speaker + QStringLiteral(": ")) + text;
    all += shareLinkLines(episodeId, qMax(0, seconds)) + shareFooter();
    map.insert(QStringLiteral("subject"), head);
    map.insert(QStringLiteral("text"), all);
    return map;
}

QVariantMap AppCore::loadedTranscripts() const
{
    QVariantMap map;
    map.insert(QStringLiteral("count"), m_transcripts->loadedCount());
    map.insert(QStringLiteral("bytes"), double(m_transcripts->loadedBytes()));
    map.insert(QStringLiteral("own"), m_transcripts->ownCount());      // (470)
    return map;
}

// Transcripts from feeds go with their episodes (unsubscribed here or by the sync)
void AppCore::cleanTranscripts()
{
    if (m_removal.active || m_restoring || relinkPending()) {
        return;     // the next start does it
    }
    m_transcripts->cleanUp();
    m_transcriptFetcher->expire();      // (474)
    emit transcriptsChanged();
}

// --- Downloads ---------------------------------------------------------------

// (289) Storage protection: false (with a message) when `bytes` would leave
// less than the reserve free
bool AppCore::storageAllowsAt(qint64 bytes, bool quiet, const QString &path)
{
    if (path.isEmpty() || !m_downloads->isCardPath(path)) {
        return storageAllows(bytes, quiet);
    }
    if (m_downloads->fitsAt(path, bytes)) {
        return true;
    }
    if (!quiet) {
        const qint64 free = m_downloads->freeBytesAt(path);
        const int reserve = int(m_downloads->reserveFor(path) / 1048576);
        noteCard(bytes > 0
                 ? QStringLiteral("not enough space: about %1 MB needed, %2 MB free (%3 MB stay free)")
                   .arg(qint64(bytes / 1048576)).arg(qint64(qMax<qint64>(0, free) / 1048576)).arg(reserve)
                 : QStringLiteral("not enough space: %1 MB free (%2 MB stay free)")
                   .arg(qint64(qMax<qint64>(0, free) / 1048576)).arg(reserve));
        emitMessage(bytes > 0
                     ? tr("Not enough space on the memory card: about %1 MB needed, %2 MB free (%3 MB stay free)")
                       .arg(qint64(bytes / 1048576)).arg(qint64(qMax<qint64>(0, free) / 1048576)).arg(reserve)
                     : tr("Not enough space on the memory card: %1 MB free (%2 MB stay free)")
                       .arg(qint64(qMax<qint64>(0, free) / 1048576)).arg(reserve));
    }
    return false;
}

bool AppCore::storageAllowsFor(const QList<EpisodeRow> &episodes, bool quiet)
{
    qint64 phone = 0;
    qint64 card = 0;
    bool anyPhone = false;
    bool anyCard = false;
    QHash<qint64, bool> onCard;
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        if (!onCard.contains(e.podcastId)) {
            onCard.insert(e.podcastId, podcastLocation(e.podcastId) == QLatin1String("card"));
        }
        if (onCard.value(e.podcastId)) {
            card += qMax<qint64>(0, e.fileSize);
            anyCard = true;
        } else {
            phone += qMax<qint64>(0, e.fileSize);
            anyPhone = true;
        }
    }
    // Unknown sizes (0) still need the reserve (as before 380)
    if ((anyPhone || episodes.isEmpty()) && !storageAllows(phone, quiet)) {
        return false;
    }
    if (anyCard) {
        // A card that is not there: each download tells it (equal texts once)
        QString error;
        const QString root = downloadCardRoot(&error);
        if (!root.isEmpty() && !storageAllowsAt(card, quiet, CardFolder::root(root))) {
            return false;
        }
    }
    return true;
}

bool AppCore::storageAllows(qint64 bytes, bool quiet)
{
    if (m_downloads->fitsInStorage(bytes)) {
        return true;
    }
    if (!quiet) {
        const qint64 free = m_downloads->freeBytes();
        const int reserve = int(DownloadManager::reserveBytes() / 1048576);
        emitMessage(bytes > 0
                     ? tr("Not enough space: about %1 MB needed, %2 MB free (%3 MB stay free)")
                       .arg(qint64(bytes / 1048576)).arg(qint64(qMax<qint64>(0, free) / 1048576)).arg(reserve)
                     : tr("Not enough space: %1 MB free (%2 MB stay free)")
                       .arg(qint64(qMax<qint64>(0, free) / 1048576)).arg(reserve));
    }
    return false;
}

void AppCore::download(int episodeId)
{
    allowMobileIfAsked(episodeId);
    startDownload(episodeId);
}

// (478) The question "over mobile data?" was answered with yes: what is started now, by the same
// tap, goes on over mobile data. Everything else waits for Wi-Fi
void AppCore::mobileDataAccepted()
{
    m_mobileAccepted = true;
    QTimer::singleShot(0, this, [this]() { m_mobileAccepted = false; });
}

void AppCore::allowMobileIfAsked(int episodeId)
{
    if (m_mobileAccepted && !downloadAllowed()) {
        m_downloads->allowMobile(episodeId);
    }
}

// (478) "Only on Wi-Fi": without Wi-Fi the other downloads stop and wait
void AppCore::updateWifiHold()
{
    if (!m_networkReady && !onWifi()) {
        return;
    }
    m_downloads->setWifiOnly(m_database->setting(QStringLiteral("downloads.wifiOnly"), QStringLiteral("0")) == QLatin1String("1"));
    const bool hold = !downloadAllowed();
    if (hold == m_downloads->isHeld()) {
        return;
    }
    m_downloads->setHold(hold);
    qInfo("Downloads: %s", hold ? "no Wi-Fi - waiting" : "go on");
    scheduleDownloadsChanged();
    if (!hold && m_resumeSkipped) {
        resumeDownloads();
    }
}

// (380) download() with the answer whether it started (counts and messages
// of the callers; a card that is not there stops it before)
bool AppCore::startDownload(int episodeId)
{
    if (m_downloadProgress.contains(episodeId) || m_restoring) {      // (472)
        return false;
    }
    if (LocalFolders::isLocalUrl(m_database->episode(episodeId).url)) {   // (478) it is on the device
        return false;
    }
    // (390, test 4.334) Each step timed: a single download caused ~1 s of
    // "ui blocked" at its start and its end
    QElapsedTimer clock;
    clock.start();
    // (374) A download whose file is gone is loaded again
    {
        const SlowCall slow("download start: looking for an old file");
        verifyDownload(episodeId);
    }
    const qint64 verifyMs = clock.restart();
    // (380, SD step 3) To the memory card: the file there, or a message (no
    // download to the phone instead)
    QString cardFile;
    {
        const EpisodeRow check = m_database->episode(episodeId);
        // (398, Opus review) Not while the podcast's downloads are moved: a new
        // file could take a name the move uses (same date and title)
        if (check.id && m_downloads->isMoving(check.podcastId)) {
            emitMessage(tr("Not while downloads are being moved"));
            m_downloadByPlaylist.remove(episodeId);
            emit downloadFinished(episodeId, false);
            return false;
        }
        if (check.id && podcastLocation(check.podcastId) == QLatin1String("card")) {
            QString error;
            const SlowCall slow("download start: the file on the memory card");
            cardFile = cardTarget(check, &error);
            if (cardFile.isEmpty()) {
                noteCard(s_cardReason);
                cardMessage(error);
                // (334) the "for the playlist" mark ends with the attempt
                m_downloadByPlaylist.remove(episodeId);
                emit downloadFinished(episodeId, false);
                return false;
            }
        }
        // Several at once: the burst gets one message (equal texts are shown once)
        if (check.id && !m_startSpaceChecked && !storageAllowsAt(qMax<qint64>(0, check.fileSize), false, cardFile)) {
            m_downloadByPlaylist.remove(episodeId);
            emit downloadFinished(episodeId, false);
            return false;
        }
    }
    const qint64 checkMs = clock.restart();
    m_cancelled.remove(episodeId);
    m_downloadProgress.insert(episodeId, 0.0);
    emit downloadProgressChanged(episodeId, 0.0);
    const qint64 progressMs = clock.restart();
    // (209) Setting "Downloads in Music": into the podcast's folder there
    // (cleaned up as any download; "Save in Music" keeps a file)
    // (211) Per podcast: "podcast.<id>.inMusic" "1" Music, "0" the app's
    // folder, empty = the global setting
    QString target = cardFile;
    const EpisodeRow episode = m_database->episode(episodeId);
    if (target.isEmpty() && episode.id && podcastInMusic(episode.podcastId)) {
        target = m_archiver->musicTarget(episodeId);
        if (target.isEmpty()) {
            // (289) Was loaded silently to the phone before
            emitMessage(tr("A file of this episode is already in the Music folder – loading to the phone"));
        }
    }
    m_downloads->download(episodeId, target);
    const qint64 queueMs = clock.restart();
    // (289) Loading when the app ends: goes on at the next start
    m_resumable.insert(episodeId);
    qint64 saveMs = 0;
    if (!m_batchStart) {
        saveResumable();
        saveMs = clock.restart();
        emit downloadsChanged();
    }
    if (m_timing && !m_batchStart) {
        qWarning("TIMING download start %d: verify %lld ms, target/room %lld ms, progress signal %lld ms,"
                 " queued %lld ms, saveResumable %lld ms, downloadsChanged %lld ms",
                 episodeId, (long long)verifyMs, (long long)checkMs, (long long)progressMs,
                 (long long)queueMs, (long long)saveMs, (long long)clock.elapsed());
    }
    return true;
}

bool AppCore::cardReadyForBatch(qint64 podcastId)
{
    if (podcastLocation(podcastId) != QLatin1String("card")) {
        return true;
    }
    QString error;
    if (downloadCardRoot(&error).isEmpty()) {
        noteCard(s_cardReason);
        cardMessage(error);
        return false;
    }
    return true;
}

void AppCore::finishBatchStart()
{
    m_batchStart = false;
    saveResumable();
    emit downloadsChanged();
}

// (385) The episodes start in rounds; the message and the timing line come
// after the last round
void AppCore::queueBatchStart(const QList<int> &ids, bool spaceChecked)
{
    if (ids.isEmpty()) {
        return;
    }
    if (!m_startRunning) {
        m_startStarted = 0;
        m_startTotal = 0;
        m_startClock.start();
        m_startSpaceChecked = spaceChecked;
    } else if (!spaceChecked) {
        m_startSpaceChecked = false;
    }
    m_startQueue += ids;
    m_startTotal += ids.size();
    // (385, review) Remembered at once: closing the app in the middle of a
    // large batch must not forget the episodes of the rounds still to come
    for (int i = 0; i < ids.size(); ++i) {
        m_resumable.insert(ids.at(i));
        allowMobileIfAsked(ids.at(i));
    }
    scheduleResumableSave();
    if (!m_startRunning) {
        m_startRunning = true;
        QTimer::singleShot(0, this, &AppCore::startBatchRound);
    }
}

void AppCore::startBatchRound()
{
    static const int RoundSize = 25;
    QElapsedTimer round;
    round.start();
    m_batchStart = true;
    int roundStarted = 0;
    bool forgot = false;
    for (int n = 0; n < RoundSize && !m_startQueue.isEmpty(); ++n) {
        const int id = m_startQueue.takeFirst();
        if (id > 0 && startDownload(id)) {
            ++roundStarted;
        } else if (m_resumable.contains(id)
                   && podcastLocation(m_database->episode(id).podcastId) != QLatin1String("card")) {
            // Not started (already loading, no room, ...): not kept for the next start
            m_resumable.remove(id);
            forgot = true;
        }
    }
    m_startStarted += roundStarted;
    if (roundStarted > 0) {
        finishBatchStart();
    } else {
        m_batchStart = false;
        if (forgot) {
            scheduleResumableSave();
        }
    }
    if (m_timing && round.elapsed() >= 100) {
        qWarning("TIMING download round: 25 episodes %lld ms (%d started, %d waiting)",
                 (long long)round.elapsed(), m_startStarted, int(m_startQueue.size()));
    }
    if (!m_startQueue.isEmpty()) {
        QTimer::singleShot(0, this, &AppCore::startBatchRound);
        return;
    }
    m_startRunning = false;
    m_startSpaceChecked = false;
    if (m_timing) {
        qWarning("TIMING download batch: %d of %d started in %lld ms", m_startStarted, m_startTotal,
                 (long long)m_startClock.elapsed());
    }
    if (m_startStarted > 0) {
        emitMessage(tr("%n downloads started", "", m_startStarted));
    }
}

// (289) The downloads started by the app (not those of an archive copy) are
// kept in a setting while they run: the queue lives in memory only, and after
// the app was closed or stopped by the system the waiting ones were forgotten
void AppCore::saveResumable()
{
    // (431, code review 412) The list of the last run is only read by resumeDownloads()
    // (6 s after the start, and not at all on mobile data with "only on Wi-Fi"): a download
    // started before wrote just its own id over it
    if (!m_resumableMerged) {
        m_resumableMerged = true;
        const QStringList stored = m_database->setting(QStringLiteral("downloads.resume"))
                .split(QLatin1Char(','), QString::SkipEmptyParts);
        for (int i = 0; i < stored.size(); ++i) {
            m_resumable.insert(stored.at(i).toInt());
        }
    }
    QStringList ids;
    foreach (int id, m_resumable) {
        ids << QString::number(id);
    }
    m_database->setSetting(QStringLiteral("downloads.resume"), ids.join(QLatin1Char(',')));
}

void AppCore::forgetResumable(int episodeId)
{
    if (!m_closing && m_resumable.remove(episodeId)) {
        scheduleResumableSave();
    }
}

void AppCore::scheduleResumableSave()
{
    if (!m_resumableSavePending) {
        m_resumableSavePending = true;
        QTimer::singleShot(0, this, [this]() {
            m_resumableSavePending = false;
            saveResumable();
        });
    }
}

void AppCore::scheduleDownloadsChanged()
{
    if (!m_downloadsChangedPending) {
        m_downloadsChangedPending = true;
        QTimer::singleShot(0, this, [this]() {
            m_downloadsChangedPending = false;
            emit downloadsChanged();
        });
    }
}

void AppCore::resumeDownloads()
{
    const QStringList ids = m_database->setting(QStringLiteral("downloads.resume"))
            .split(QLatin1Char(','), QString::SkipEmptyParts);
    if (ids.isEmpty()) {
        return;
    }
    m_resumeSkipped = !downloadAllowed();
    if (m_resumeSkipped) {
        return;     // no Wi-Fi: they are not started over mobile data without asking
                    // (321, code review: the list stays for the next start, was cleared before)
    }
    QElapsedTimer clock;
    clock.start();
    m_resumable.clear();
    m_resumableMerged = true;       // (431) the list is read here, the loop below builds it again
    saveResumable();
    int started = 0;
    // (384, 4.329: the list of an aborted "Download all" with ~1900 episodes
    // froze the app at the start) saved once at the end, as the other batches
    m_batchStart = true;
    for (int i = 0; i < ids.size(); ++i) {
        const EpisodeRow e = m_database->episode(ids.at(i).toInt());
        // (388, review) The card is back while downloads run or wait in a
        // batch: those stay in the list as they are (a second start is no
        // start, and a kill now must not lose them)
        if (e.id && (m_downloadProgress.contains(int(e.id)) || m_startQueue.contains(int(e.id)))) {
            m_resumable.insert(int(e.id));
            continue;
        }
        if (e.id && !e.downloaded && !noDownload(e.url)) {
            if (startDownload(int(e.id))) {
                ++started;
            } else {
                // (380) The card is not there: kept for the next start
                // (waiting for the card is a later step); (413, code review)
                // the same for every other refusal (space, a move running):
                // the list was wiped for those
                m_resumable.insert(int(e.id));
            }
        }
        if (m_timing && i > 0 && i % 200 == 0) {
            qWarning("TIMING resume downloads: %d of %d after %lld ms", i, int(ids.size()), (long long)clock.elapsed());
        }
    }
    finishBatchStart();
    if (m_timing) {
        qWarning("TIMING resume downloads: %d listed, %d started, %lld ms", int(ids.size()), started, (long long)clock.elapsed());
    }
    if (started > 0) {
        emitMessage(tr("%n interrupted downloads continue", "", started));
    }
}

void AppCore::cancelDownload(int episodeId)
{
    // (385, review) Still waiting in a round that has not come: not started later
    m_startQueue.removeAll(episodeId);
    forgetResumable(episodeId);
    m_cancelled.insert(episodeId);
    if (!m_downloads->cancel(episodeId)) {
        m_cancelled.remove(episodeId);
        m_downloadProgress.remove(episodeId);
        emit downloadFinished(episodeId, false);
        scheduleDownloadsChanged();
    }
}

const QList<PodcastRow> &AppCore::podcastRowsShared(QSet<qint64> *videoIds)
{
    if (!m_podcastCacheValid || !m_podcastCacheAge.isValid() || m_podcastCacheAge.elapsed() > 1000) {
        m_podcastCache = m_database->podcasts();
        m_podcastCacheVideo = m_database->videoPodcasts();
        m_podcastCacheValid = true;
        m_podcastCacheAge.start();
    }
    if (videoIds) {
        *videoIds = m_podcastCacheVideo;
    }
    return m_podcastCache;
}

int AppCore::reloadDelay(qint64 lastMs, const QElapsedTimer &lastEnd)
{
    if (lastMs >= 40 && lastEnd.isValid() && lastEnd.elapsed() < 1000) {
        return int(qMin<qint64>(400, 3 * lastMs));
    }
    return 0;
}

void AppCore::noteReload(const char *model, qint64 totalMs, int rows)
{
    Q_UNUSED(rows);
    if (!m_timing) {
        return;
    }
    if (!m_reloadWindow.isValid()) {
        m_reloadWindow.start();
    }
    QPair<int, qint64> &entry = m_reloadCounts[QString::fromLatin1(model)];
    entry.first += 1;
    entry.second += totalMs;
    if (m_reloadWindow.elapsed() >= 2000) {
        QStringList parts;
        for (QHash<QString, QPair<int, qint64> >::const_iterator it = m_reloadCounts.constBegin();
             it != m_reloadCounts.constEnd(); ++it) {
            parts << QStringLiteral("%1 %2x %3 ms").arg(it.key()).arg(it.value().first).arg(it.value().second);
        }
        qWarning("TIMING reloads in %.1f s: %s", m_reloadWindow.elapsed() / 1000.0, qPrintable(parts.join(QStringLiteral(", "))));
        m_reloadCounts.clear();
        m_reloadWindow.start();
    }
}

void AppCore::setTimingContext(const QString &text)
{
    m_timingContext = text;
}

void AppCore::userCancelDownload(int episodeId)
{
    const bool inPlaylist = m_queue.contains(episodeId);
    const int listId = queueList(episodeId);    // (475)
    // (309) A download "to the playlist" stops without taking the episode out
    m_downloadByPlaylist.remove(episodeId);
    cancelDownload(episodeId);
    if (listId > 0) {
        emitMessage(tr("Download cancelled – the episode stays in \"%1\"").arg(m_database->listName(listId)));
    } else if (inPlaylist) {
        emitMessage(tr("Download cancelled – the episode stays in the playlist"));
    }
}

void AppCore::cancelAllDownloads()
{
    // (385) Rounds not started yet are dropped; the rest is cancelled as one
    // block (81 single cancels took 21.8 s: a save and a signal each)
    for (int i = 0; i < m_startQueue.size(); ++i) {
        m_resumable.remove(m_startQueue.at(i));
    }
    m_startQueue.clear();
    m_startStarted = 0;
    m_startTotal = 0;
    QElapsedTimer clock;
    clock.start();
    const QList<qint64> ids = m_downloads->pendingIds();
    m_batchStart = true;
    for (int i = ids.size() - 1; i >= 0; --i) {
        cancelDownload(int(ids.at(i)));
    }
    m_batchStart = false;
    saveResumable();
    emit downloadsChanged();
    if (m_timing) {
        qWarning("TIMING cancel all downloads: %d cancelled in %lld ms", int(ids.size()), (long long)clock.elapsed());
    }
}

// --- (477) "Download all" of the playlist or an own list -------------------------

QSet<int> AppCore::loadingIds() const
{
    QSet<int> ids = QSet<int>::fromList(m_downloadProgress.keys());
    for (int i = 0; i < m_startQueue.size(); ++i) {
        ids.insert(m_startQueue.at(i));
    }
    return ids;
}

QVariantList AppCore::listDownloadCandidates(int listId) const
{
    const QSet<int> loading = loadingIds();
    const QList<EpisodeRow> rows = m_database->episodes(-1, -1, Database::Queue, false, QString(), 0, listId);
    QVariantList list;
    for (const EpisodeRow &e : rows) {
        if (e.downloaded || noDownload(e.url) || loading.contains(int(e.id))) {
            continue;
        }
        QVariantMap map;
        map.insert(QStringLiteral("id"), int(e.id));
        map.insert(QStringLiteral("title"), e.title);
        map.insert(QStringLiteral("podcast"), e.podcastTitle);
        map.insert(QStringLiteral("published"), isBookFile(e) ? 0.0 : double(e.published) * 1000.0);
        map.insert(QStringLiteral("duration"), e.duration);
        map.insert(QStringLiteral("size"), double(qMax<qint64>(0, e.fileSize)));
        map.insert(QStringLiteral("played"), e.played);
        map.insert(QStringLiteral("section"), QString());
        map.insert(QStringLiteral("card"), podcastLocation(e.podcastId) == QLatin1String("card"));
        list.append(map);
    }
    return list;
}

void AppCore::downloadList(int listId, const QVariantList &episodeIds)
{
    if (downloadEpisodes(episodeIds) <= 0) {
        return;     // no room or no card: the message is out
    }
    QSet<int> &batch = m_listDownloads[listId];
    for (int i = 0; i < episodeIds.size(); ++i) {
        batch.insert(episodeIds.at(i).toInt());
    }
    scheduleDownloadsChanged();
}

void AppCore::cancelListDownloads(int listId)
{
    // What was started together, else (after a new start of the app) what is loading of the list
    // An episode moved to another list meanwhile is not counted on the page and goes on
    QSet<int> here;
    const QSet<int> loading = loadingIds();
    const QList<qint64> queued = m_database->queueIds(listId);
    for (qint64 id : queued) {
        if (loading.contains(int(id))) {
            here.insert(int(id));
        }
    }
    QSet<int> wanted = m_listDownloads.take(listId);
    wanted.intersect(here);
    if (wanted.isEmpty()) {
        wanted = here;
    }
    // As one block, the ones waiting first (cancelAllDownloads)
    const QList<qint64> pending = m_downloads->pendingIds();
    m_batchStart = true;
    for (int i = pending.size() - 1; i >= 0; --i) {
        const int id = int(pending.at(i));
        if (wanted.remove(id)) {
            m_downloadByPlaylist.remove(id);
            cancelDownload(id);
        }
    }
    for (int id : wanted) {     // in a round still to come
        m_downloadByPlaylist.remove(id);
        cancelDownload(id);
    }
    m_batchStart = false;
    saveResumable();
    emit downloadsChanged();
}

void AppCore::deleteDownload(int episodeId)
{
    if (m_restoring) {
        return;     // (472) the file would go, the entry could not
    }
    const EpisodeRow e = m_database->episode(episodeId);
    if (e.downloaded) {
        if (isKept(e)) {
            emitMessage(tr("The file is part of the archive and stays"));
            return;
        }
        if (episodeId == m_currentEpisode) {
            // (289) The file of the episode in the player is in use
            emitMessage(tr("Not while this episode is loaded in the player"));
            return;
        }
        // (401b) Being renamed on the card right now
        if (m_moveHeld > 0 && episodeId == m_moveHeld) {
            emitMessage(tr("Not while downloads are being moved"));
            return;
        }
        // (380) On a memory card that is not there: the file would come back
        // with the card without an entry - the entry stays
        if (m_downloads->isCardPath(e.downloadPath) && m_downloads->storageMissing(e.downloadPath)) {
            emitMessage(tr("Memory card not available – the download stays"));
            return;
        }
        // (320, code review) Not gone (read-only card, foreign owner): the
        // entry stays, otherwise a new download would make a second file
        if (!LocalFolders::removeFile(e.downloadPath) && QFileInfo::exists(e.downloadPath)) {
            emitMessage(tr("The file could not be deleted"));
            return;
        }
        m_database->clearDownload(episodeId);
        setRekeep(episodeId, false);    // (488) deleted on purpose: no "keep" for a later download
        forgetPendingPlaylistDownload(episodeId);
        // (422) Its folder goes when it is empty now (a card folder: the daily pass)
        if (!m_downloads->isCardPath(e.downloadPath)) {
            removeEmptyFolders(QSet<QString>() << QFileInfo(e.downloadPath).absolutePath());
        }
        markFoldersChanged(e.podcastId);    // (375)
    }
    emit episodeChanged(episodeId);
    emit dataChanged();
}

// (314) Deleted on purpose: not loaded again by the catch-up after the next
// update (a marker could still be there when the file came another way)
void AppCore::forgetPendingPlaylistDownload(int episodeId)
{
    QSet<int> pending = pendingPlaylistDownloads();
    if (pending.remove(episodeId)) {
        storePendingPlaylistDownloads(pending);
    }
}

int AppCore::deleteDownloads(const QVariantList &episodeIds)
{
    return startDeleteDownloads(episodeIds, std::function<void()>());
}

// (488) In portions (runBulk): 19 files on the memory card in one go froze the app. What the
// first portion does happens at once, so a few files are gone when this returns. Returns the
// number deleted so far
int AppCore::startDeleteDownloads(const QVariantList &episodeIds, const std::function<void()> &after)
{
    if (m_restoring || episodeIds.isEmpty()) {
        return 0;     // (472)
    }
    struct Counts {
        int deleted = 0;
        int stays = 0;
        QElapsedTimer clock;
    };
    const std::shared_ptr<Counts> counts(new Counts);
    BulkJob job;
    job.title = tr("Deleting downloads …");
    for (const QVariant &v : episodeIds) {
        job.ids.append(v.toLongLong());
    }
    // Everything is asked when the episode's turn comes: the player may have loaded it since
    job.step = [this, counts](qint64 id) {
        if (!counts->clock.isValid()) {
            counts->clock.start();
        }
        const EpisodeRow e = m_database->episode(id);
        if (!e.downloaded) {
            return;
        }
        // The archive and the episode in the player keep their file;
        // (401b) so does one being renamed on the card right now
        if (staysOnDelete(e) || id == m_currentEpisode || (m_moveHeld > 0 && id == m_moveHeld)) {
            ++counts->stays;
            return;
        }
        // (380) On a memory card that is not there: stays noted (see above)
        if ((m_downloads->isCardPath(e.downloadPath) && m_downloads->storageMissing(e.downloadPath))
                || (!LocalFolders::removeFile(e.downloadPath) && QFileInfo::exists(e.downloadPath))) {
            ++counts->stays;    // (320, code review) could not be deleted: stays noted
            return;
        }
        m_database->clearDownload(id);
        forgetPendingPlaylistDownload(int(id));
        markFoldersChanged(e.podcastId);    // (375)
        ++counts->deleted;
    };
    job.finish = [this, counts, after]() {
        if (after) {
            after();
        }
        qInfo("Delete downloads: %d deleted, %d stay, %lld ms", counts->deleted, counts->stays,
              counts->clock.isValid() ? counts->clock.elapsed() : 0);
        if (counts->deleted > 0) {
            emit dataChanged();
        }
        if (counts->stays > 0) {
            emitMessage(tr("%n episodes stay: archive or playing now", "", counts->stays));
        }
    };
    runBulk(job);
    return counts->deleted;
}

void AppCore::runBulk(const BulkJob &job)
{
    m_bulkWaiting.append(job);
    if (!m_bulkActive) {
        startNextBulk();
    }
}

void AppCore::startNextBulk()
{
    if (m_bulkActive || m_bulkWaiting.isEmpty()) {
        return;
    }
    m_bulk = m_bulkWaiting.takeFirst();
    m_bulkActive = true;
    m_bulkSlices = 0;
    m_bulkLongestMs = 0;
    m_bulkWall.start();
    bulkSlice();
}

void AppCore::bulkSlice()
{
    if (!m_bulkActive) {
        return;
    }
    if (m_restoring) {
        dropBulk();     // the ids belong to the database that is being replaced
        return;
    }
    QElapsedTimer clock;
    clock.start();
    const bool batch = m_database->beginBatch();
    while (m_bulk.next < m_bulk.ids.size()) {
        m_bulk.step(m_bulk.ids.at(m_bulk.next));
        ++m_bulk.next;
        if (clock.elapsed() >= m_bulkSliceMs) {
            break;
        }
    }
    if (batch && !m_database->commitBatch()) {
        qWarning("Bulk work: %s", qPrintable(m_database->lastError()));
        m_database->rollbackBatch();
    }
    ++m_bulkSlices;
    m_bulkLongestMs = qMax(m_bulkLongestMs, clock.elapsed());
    if (m_bulk.next < m_bulk.ids.size()) {
        // Over the screen only when it takes a moment
        m_bulkShown = m_bulkShown || m_bulkWall.elapsed() >= 400;
        emit bulkChanged();
        if (!m_bulkTimer) {
            m_bulkTimer = new QTimer(this);
            m_bulkTimer->setSingleShot(true);
            connect(m_bulkTimer, &QTimer::timeout, this, &AppCore::bulkSlice);
        }
        m_bulkTimer->start(15);
        return;
    }
    if (m_bulkSlices > 1 || m_timing) {
        qInfo("Bulk work: %d episodes in %d portions, %lld ms (longest portion %lld ms)", m_bulk.ids.size(),
              m_bulkSlices, m_bulkWall.elapsed(), m_bulkLongestMs);
    }
    const std::function<void()> finish = m_bulk.finish;
    m_bulkActive = false;
    m_bulk = BulkJob();
    if (m_bulkWaiting.isEmpty()) {
        m_bulkShown = false;
    }
    if (finish) {
        finish();
    }
    emit bulkChanged();
    startNextBulk();
}

// (488) What is not done yet stays as it was
void AppCore::dropBulk()
{
    if (!m_bulkActive) {
        return;
    }
    qInfo("Bulk work stopped after %d of %d episodes", m_bulk.next, m_bulk.ids.size());
    if (m_bulkTimer) {
        m_bulkTimer->stop();
    }
    m_bulkActive = false;
    m_bulkShown = false;
    m_bulk = BulkJob();
    m_bulkWaiting.clear();
    if (!m_restoring) {
        saveKeptByHand();   // (489, review) files "Keep several" has moved already
    }
    emit bulkChanged();
}

QList<EpisodeRow> AppCore::deletableDownloadRows(int podcastId, bool withPlayer) const
{
    QList<EpisodeRow> result;
    m_downloads->reconcile(podcastId);    // (374) files gone are no downloads
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (!e.downloaded || staysOnDelete(e) || (!withPlayer && e.id == m_currentEpisode) || m_downloads->isActive(e.id)) {
            continue;
        }
        result.append(e);
    }
    return result;
}

QVariantMap AppCore::deletableDownloads(int podcastId, bool withPlayer) const
{
    const SlowCall slow("deletableDownloads");
    const QList<EpisodeRow> rows = deletableDownloadRows(podcastId, withPlayer);
    double bytes = 0;
    int inPlace = 0;
    int videos = 0;
    int onCard = 0;
    int cardAway = 0;
    int deleted = 0;
    QHash<QString, int> placeCount;
    QHash<QString, double> placeBytes;
    for (int i = 0; i < rows.size(); ++i) {
        const EpisodeRow &e = rows.at(i);
        // (392) Split by place for the unsubscribe dialog; files on a card
        // that is not there are not deleted (unsubscribe), so not counted
        // in count/bytes
        qint64 fileBytes = 0;
        QString place;
        if (cardFileBytes(e.downloadPath, e.id, &fileBytes)) {
            if (fileBytes < 0) {
                fileBytes = qMax<qint64>(0, e.fileSize);
            }
            if (m_downloads->storageMissing(e.downloadPath)) {
                ++cardAway;
                continue;
            }
            ++onCard;
            place = QStringLiteral("card");
        } else {
            fileBytes = QFileInfo(e.downloadPath).size();
            place = isInside(e.downloadPath, videoRoot()) ? QStringLiteral("videos")
                  : inMusicPlace(e.downloadPath, archiveRoot()) ? QStringLiteral("music") : QStringLiteral("phone");     // (416)
        }
        ++placeCount[place];
        placeBytes[place] += double(qMax<qint64>(0, fileBytes));
        ++deleted;
        bytes += double(qMax<qint64>(0, fileBytes));
        // (368) Already in the folder "Keep" would move it to (archive folder,
        // Videos for video): keeping only marks it, nothing moves
        if (isInside(e.downloadPath, mediaRootFor(e))) {
            ++inPlace;
        }
        if (e.mimeType.startsWith(QLatin1String("video/"))) {
            ++videos;
        }
    }
    QVariantMap map;
    map.insert(QStringLiteral("count"), rows.size());      // all downloads that are not kept
    map.insert(QStringLiteral("bytes"), bytes);            // (392) of those deleted (not on a card that is away)
    map.insert(QStringLiteral("deleted"), deleted);        // (392) what "Delete" really deletes
    map.insert(QStringLiteral("inPlace"), inPlace);
    map.insert(QStringLiteral("onCard"), onCard);          // (392) files on the card that is there
    map.insert(QStringLiteral("cardAway"), cardAway);      // (392) entries on a card that is not there
    // (481) The kept ones stay: said on the page
    int kept = 0;
    int keptCard = 0;
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    for (const EpisodeRow &e : downloads) {
        if (e.downloaded && staysOnDelete(e)) {
            ++kept;
            keptCard += m_downloads->isCardPath(e.downloadPath) ? 1 : 0;
        }
    }
    map.insert(QStringLiteral("kept"), kept);
    map.insert(QStringLiteral("keptCard"), keptCard);
    const char *places[] = {"phone", "music", "videos", "card"};
    for (int k = 0; k < 4; ++k) {
        const QString key = QLatin1String(places[k]);
        map.insert(key + QStringLiteral("Count"), placeCount.value(key));
        map.insert(key + QStringLiteral("Bytes"), placeBytes.value(key));
    }
    // (369, Thomas 19 Nov) The podcast's own folder, short ("Music/Podcasts/
    // <podcast>"): all already there -> where they are; else its archive
    // folder (known after the first save), else the root
    const QString root = !rows.isEmpty() && videos == rows.size() ? videoRoot() : archiveRoot();
    QString folder = root;
    if (!rows.isEmpty() && inPlace == rows.size()) {
        folder = QFileInfo(rows.first().downloadPath).absolutePath();
    } else {
        const QString name = m_database->podcast(podcastId).archiveFolder;
        if (!name.isEmpty()) {
            folder = QDir(root).absoluteFilePath(name);
        }
    }
    const QString home = QDir::homePath() + QLatin1Char('/');
    if (folder.startsWith(home)) {
        folder = folder.mid(home.size());
    }
    map.insert(QStringLiteral("folder"), folder);
    return map;
}

int AppCore::deletePodcastDownloads(int podcastId)
{
    QVariantList ids;
    QSet<QString> folders;
    const QList<EpisodeRow> rows = deletableDownloadRows(podcastId);
    for (int i = 0; i < rows.size(); ++i) {
        ids.append(int(rows.at(i).id));
        folders.insert(QFileInfo(rows.at(i).downloadPath).absolutePath());
    }
    // (488) After the last portion, when the files are gone
    return startDeleteDownloads(ids, [this, podcastId, folders]() {
        m_folderExtras->update(podcastId);    // (375) before the folder check: own files go
        removeEmptyFolders(folders);    // (366) all of the podcast: its folder too
    });
}

bool AppCore::podcastInPlayer(int podcastId) const
{
    return m_currentEpisode > 0 && m_database->episode(m_currentEpisode).podcastId == podcastId;
}

void AppCore::removeEmptyFolders(const QSet<QString> &folders)
{
    QStringList roots;
    roots << m_downloads->downloadDirectory() << archiveRoot() << musicRoot() << videoRoot() << oldArchiveRoots();     // (416)
    for (const QString &folder : folders) {
        const QString path = QDir::cleanPath(QDir(folder).absolutePath());
        if (path.isEmpty() || path == QLatin1String("/")) {
            continue;
        }
        bool isRoot = false;
        bool inside = false;
        for (const QString &root : roots) {
            if (root.isEmpty()) {
                continue;
            }
            if (QDir::cleanPath(QDir(root).absolutePath()) == path) {
                isRoot = true;
            } else if (isInside(path, root)) {
                inside = true;
            }
        }
        if (isRoot || !inside) {
            continue;
        }
        QDir dir(path);
        // (375) Only Sailcast's playlist and cover left: they go with the folder
        const QStringList left = dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        bool onlyOwn = !left.isEmpty();
        for (int i = 0; i < left.size() && onlyOwn; ++i) {
            onlyOwn = m_folderExtras->isOwnExtra(path, left.at(i));
        }
        if (onlyOwn) {
            m_folderExtras->removeOwnExtras(path);
        }
        if (dir.exists() && dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot).isEmpty()) {
            if (LocalFolders::removeDir(path)) {
                qInfo("[AppCore] Removed the empty folder %s", qPrintable(QFileInfo(path).fileName()));
            }
        }
    }
}

void AppCore::keepEpisode(int episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (isKept(e)) {
        emitMessage(tr("Already kept in %1").arg(QFileInfo(e.downloadPath).absolutePath()));
        return;
    }
    // (392) On the memory card: "Keep" marks it, the file stays where it is.
    // (398b, review) Checked first, as in keepPodcastDownloads (a Music
    // folder on the card)
    if (e.downloaded && m_downloads->isCardPath(e.downloadPath)) {
        markCardKept(e);
        setRekeep(e.id, false);   // (488) no mark waits any more
        markFoldersChanged(e.podcastId);    // (480) the transcript beside the file, now
        emit episodeChanged(episodeId);
        emit dataChanged();
        emitMessage(tr("Kept – never deleted automatically. Undo in the episode menu."));    // (398c)
        return;
    }
    // (209) Already in Music ("Downloads in Music"): only marked as kept;
    // (245) a video file in Videos
    if (e.downloaded && isInside(e.downloadPath, mediaRootFor(e))) {
        m_database->setArchiveFile(e.id, QFileInfo(e.downloadPath).fileName());
        setKeptByHand(e.id, true);          // (398b) "Stop keeping" can undo it
        setRekeep(e.id, false);   // (488) no mark waits any more
        markFoldersChanged(e.podcastId);    // (375)
        emit episodeChanged(episodeId);
        emit dataChanged();
        emitMessage(tr("Kept – never deleted automatically. Undo in the episode menu."));    // (398c) no dialog: nothing moves
        return;
    }
    if (episodeId == m_currentEpisode && e.downloaded) {
        // (289) Moving the file would break the episode playing
        emitMessage(tr("Not while this episode is loaded in the player – save it afterwards"));
        return;
    }
    QString error;
    const QString path = m_archiver->keepEpisode(episodeId, &error);
    if (path.isEmpty()) {
        emitMessage(error == DownloadManager::cardMissingError()     // (review 380)
                    ? tr("Memory card not available – the episode was not saved")
                    : tr("Cannot save the episode: %1").arg(error));
        return;
    }
    setKeptByHand(e.id, true);          // (398b) moved into the Music folder by "Keep"
    setRekeep(e.id, false);   // (488) no mark waits any more
    markFoldersChanged(e.podcastId);    // (375)
    emit episodeChanged(episodeId);
    emit dataChanged();
    emitMessage(tr("Kept in %1").arg(QFileInfo(path).absolutePath()));
}

QVariantMap AppCore::downloadAllInfo(int podcastId) const
{
    m_downloads->reconcile(podcastId);    // (374) at most once in 5 s (binding)
    int all = 0, allUnknown = 0, unplayed = 0, unplayedUnknown = 0;
    qint64 allBytes = 0, unplayedBytes = 0;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    for (const EpisodeRow &e : episodes) {
        if (e.downloaded || noDownload(e.url) || m_downloadProgress.contains(int(e.id))) {
            continue;
        }
        ++all;
        allBytes += qMax<qint64>(0, e.fileSize);
        allUnknown += e.fileSize > 0 ? 0 : 1;
        if (!e.played) {
            ++unplayed;
            unplayedBytes += qMax<qint64>(0, e.fileSize);
            unplayedUnknown += e.fileSize > 0 ? 0 : 1;
        }
    }
    QVariantMap map;
    map.insert(QStringLiteral("all"), all);
    map.insert(QStringLiteral("allBytes"), double(allBytes));
    map.insert(QStringLiteral("allUnknown"), allUnknown);
    map.insert(QStringLiteral("unplayed"), unplayed);
    map.insert(QStringLiteral("unplayedBytes"), double(unplayedBytes));
    map.insert(QStringLiteral("unplayedUnknown"), unplayedUnknown);
    return map;
}

int AppCore::downloadAll(int podcastId, bool unplayedOnly)
{
    // (383, 4.327: 8.4 s frozen with 1931 episodes and no card) Where the
    // time goes, with debug.timing
    QElapsedTimer clock;
    clock.start();
    // (384, 4.328: frozen with the card out) The card first: one message, no loop
    if (!cardReadyForBatch(podcastId)) {
        if (m_timing) {
            qWarning("TIMING download all of podcast %d: card not ready, stopped after %lld ms", podcastId, (long long)clock.elapsed());
        }
        return 0;
    }
    m_downloads->reconcile(podcastId, true);    // (374)
    const qint64 reconcileMs = clock.restart();
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    // (289) Everything at once: the whole size must fit before anything starts
    // (380) on the phone and on the memory card each
    QList<EpisodeRow> wanted;
    for (const EpisodeRow &e : episodes) {
        if (!(e.downloaded || noDownload(e.url) || (unplayedOnly && e.played)
                || m_downloadProgress.contains(int(e.id)))) {
            wanted.append(e);
        }
    }
    const qint64 listMs = clock.restart();
    if (!storageAllowsFor(wanted, false)) {
        if (m_timing) {
            qWarning("TIMING download all of podcast %d: reconcile %lld ms, list %lld ms (%d wanted), room check %lld ms - stopped",
                     podcastId, (long long)reconcileMs, (long long)listMs, wanted.size(), (long long)clock.elapsed());
        }
        return 0;
    }
    const qint64 roomMs = clock.restart();
    QList<int> ids;
    for (const EpisodeRow &e : wanted) {
        ids.append(int(e.id));
    }
    queueBatchStart(ids, true);
    if (m_timing) {
        qWarning("TIMING download all of podcast %d: reconcile %lld ms, list %lld ms (%d wanted), room check %lld ms, queued after %lld ms",
                 podcastId, (long long)reconcileMs, (long long)listMs, wanted.size(), (long long)roomMs,
                 (long long)clock.elapsed());
    }
    return ids.size();
}

QVariantList AppCore::downloadCandidates(int podcastId) const
{
    m_downloads->reconcile(podcastId, true);    // (374)
    const bool oldestFirst = m_database->setting(QStringLiteral("podcast.%1.oldestFirst").arg(podcastId),
                                                 QStringLiteral("0")) == QLatin1String("1");
    const bool bySeason = m_database->seasonCount(podcastId) >= 2;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId, -1, Database::AllEpisodes, oldestFirst);
    QVariantList list;
    for (const EpisodeRow &e : episodes) {
        if (e.downloaded || noDownload(e.url) || m_downloadProgress.contains(int(e.id))) {
            continue;
        }
        QVariantMap map;
        map.insert(QStringLiteral("id"), int(e.id));
        map.insert(QStringLiteral("title"), e.title);
        map.insert(QStringLiteral("published"), isBookFile(e) ? 0.0 : double(e.published) * 1000.0);
        map.insert(QStringLiteral("duration"), e.duration);
        map.insert(QStringLiteral("size"), double(qMax<qint64>(0, e.fileSize)));
        map.insert(QStringLiteral("played"), e.played);
        map.insert(QStringLiteral("section"), EpisodeListModel::sectionLabel(e, bySeason));
        list.append(map);
    }
    return list;
}

QVariantList AppCore::unplayedCandidates(int podcastId, bool played) const
{
    const bool oldestFirst = m_database->setting(QStringLiteral("podcast.%1.oldestFirst").arg(podcastId),
                                                 QStringLiteral("0")) == QLatin1String("1");
    const bool bySeason = m_database->seasonCount(podcastId) >= 2;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId, -1, Database::AllEpisodes, oldestFirst);
    QVariantList list;
    for (const EpisodeRow &e : episodes) {
        if (e.played != played) {
            continue;
        }
        QVariantMap map;
        map.insert(QStringLiteral("id"), int(e.id));
        map.insert(QStringLiteral("title"), e.title);
        map.insert(QStringLiteral("published"), isBookFile(e) ? 0.0 : double(e.published) * 1000.0);
        map.insert(QStringLiteral("duration"), e.duration);
        map.insert(QStringLiteral("inProgress"), e.inProgress());
        map.insert(QStringLiteral("section"), EpisodeListModel::sectionLabel(e, bySeason));
        list.append(map);
    }
    return list;
}

int AppCore::markEpisodesPlayed(const QVariantList &episodeIds)
{
    int marked = 0;
    for (int i = 0; i < episodeIds.size(); ++i) {
        const int id = episodeIds.at(i).toInt();
        const EpisodeRow e = id > 0 ? m_database->episode(id) : EpisodeRow();
        if (!e.id || e.played) {
            continue;
        }
        m_database->markPlayed(e.id);
        archiveStateChanged(id);
        emit episodeChanged(id);
        ++marked;
    }
    if (marked > 0) {
        afterMarkedPlayed();
        emit dataChanged();
    }
    emitMessage(tr("%n episodes marked as played", "", marked));
    return marked;
}

int AppCore::markEpisodesUnplayed(const QVariantList &episodeIds)
{
    int marked = 0;
    for (int i = 0; i < episodeIds.size(); ++i) {
        const int id = episodeIds.at(i).toInt();
        const EpisodeRow e = id > 0 ? m_database->episode(id) : EpisodeRow();
        if (!e.id || !e.played) {
            continue;
        }
        m_database->markUnplayed(e.id);
        // (289) Like the menu: skipped before = back where it was left
        const int at = skippedAt(id);
        if (at > 0) {
            m_database->recordPlayback(id, 0, at, e.duration);
            clearSkipped(id);
        }
        archiveStateChanged(id);
        emit episodeChanged(id);
        ++marked;
    }
    if (marked > 0) {
        emit dataChanged();
    }
    emitMessage(tr("%n episodes marked as unplayed", "", marked));
    return marked;
}

QList<EpisodeRow> AppCore::sectionEpisodes(int podcastId, const QString &section) const
{
    const bool oldestFirst = m_database->setting(QStringLiteral("podcast.%1.oldestFirst").arg(podcastId),
                                                 QStringLiteral("0")) == QLatin1String("1");
    const bool bySeason = m_database->seasonCount(podcastId) >= 2;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId, -1, Database::AllEpisodes, oldestFirst);
    QList<EpisodeRow> result;
    for (const EpisodeRow &e : episodes) {
        if (EpisodeListModel::sectionLabel(e, bySeason) == section) {
            result.append(e);
        }
    }
    return result;
}

int AppCore::downloadSection(int podcastId, const QString &section)
{
    m_downloads->reconcile(podcastId, true);    // (374)
    QVariantList ids;
    const QList<EpisodeRow> episodes = sectionEpisodes(podcastId, section);
    for (const EpisodeRow &e : episodes) {
        if (!e.downloaded && !noDownload(e.url)) {
            ids.append(int(e.id));
        }
    }
    return downloadEpisodes(ids);
}

int AppCore::queueSection(int podcastId, const QString &section)
{
    int added = 0;
    QList<EpisodeRow> episodes = sectionEpisodes(podcastId, section);
    // (165) Always in the order they appeared (oldest first) - a series is
    // heard from its beginning
    std::stable_sort(episodes.begin(), episodes.end(), [](const EpisodeRow &a, const EpisodeRow &b) {
        return a.published < b.published;
    });
    for (const EpisodeRow &e : episodes) {
        if (!e.played && !m_queue.contains(int(e.id))) {
            queueAdd(int(e.id), false);
            ++added;
        }
    }
    if (added > 0) {
        emitMessage(tr("%n episodes added to the playlist", "", added));
    }
    return added;
}

int AppCore::queuePodcastCount(int podcastId) const
{
    int count = 0;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId, -1, Database::Unplayed, true);
    for (const EpisodeRow &e : episodes) {
        if (!m_queue.contains(int(e.id))) {
            ++count;
        }
    }
    return count;
}

int AppCore::queueDownloadedCount() const
{
    int count = 0;
    const QList<EpisodeRow> episodes = m_database->episodes(-1, -1, Database::Downloaded);
    for (const EpisodeRow &e : episodes) {
        if (!e.played && !m_queue.contains(int(e.id)) && e.id != m_currentEpisode) {
            ++count;
        }
    }
    return count;
}

int AppCore::queuePodcast(int podcastId)
{
    int added = 0;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId, -1, Database::Unplayed, true);
    bool inOwnList = false;    // (475)
    for (const EpisodeRow &e : episodes) {
        if (!m_queue.contains(int(e.id))) {
            queueAdd(int(e.id), false);
            ++added;
        } else if (queueList(int(e.id)) > 0) {
            inOwnList = true;
        }
    }
    emitMessage(added > 0 ? tr("%n episodes added to the playlist", "", added)
                : inOwnList ? tr("All unplayed episodes are in the playlist or a list already")
                            : tr("All unplayed episodes are in the playlist already"));
    return added;
}

int AppCore::markSectionPlayed(int podcastId, const QString &section)
{
    int marked = 0;
    const QList<EpisodeRow> episodes = sectionEpisodes(podcastId, section);
    for (const EpisodeRow &e : episodes) {
        if (!e.played) {
            m_database->markPlayed(e.id);
            archiveStateChanged(int(e.id));
            emit episodeChanged(int(e.id));
            ++marked;
        }
    }
    if (marked > 0) {
        afterMarkedPlayed();
        emit dataChanged();
    }
    return marked;
}

int AppCore::downloadEpisodes(const QVariantList &episodeIds)
{
    QElapsedTimer clock;
    clock.start();
    // (384) Ids that are free; one pass, the episodes are loaded once
    QList<int> ids;
    for (int i = 0; i < episodeIds.size(); ++i) {
        const int id = episodeIds.at(i).toInt();
        if (id > 0 && !m_downloadProgress.contains(id)) {
            ids.append(id);
        }
    }
    if (ids.isEmpty()) {
        return 0;
    }
    // (380) The card first, for every podcast of the batch (431, code review 412: it
    // looked at the first podcast only, but "Download unplayed" passes many); the episodes of
    // a podcast whose card is not ready are left out, the others go on
    // (433, review) There is one download card: it is asked once (one message), not per podcast
    QList<EpisodeRow> wanted;
    QHash<qint64, bool> cardReady;
    int cardState = -1;     // -1 not asked yet, 0 not ready, 1 ready
    for (int k = 0; k < ids.size(); ++k) {
        const EpisodeRow e = m_database->episode(ids.at(k));
        if (!e.id) {
            continue;
        }
        if (!cardReady.contains(e.podcastId)) {
            bool ready = true;
            if (podcastLocation(e.podcastId) == QLatin1String("card")) {
                if (cardState < 0) {
                    cardState = cardReadyForBatch(e.podcastId) ? 1 : 0;
                }
                ready = cardState == 1;
            }
            cardReady.insert(e.podcastId, ready);
        }
        if (cardReady.value(e.podcastId)) {
            wanted.append(e);
        }
    }
    if (wanted.isEmpty()) {
        if (m_timing) {
            qWarning("TIMING download episodes (%d): card not ready, stopped after %lld ms", int(ids.size()), (long long)clock.elapsed());
        }
        return 0;
    }
    const qint64 loadMs = clock.restart();
    if (!storageAllowsFor(wanted, false)) {
        if (m_timing) {
            qWarning("TIMING download episodes (%d): load %lld ms, room check %lld ms - stopped",
                     int(ids.size()), (long long)loadMs, (long long)clock.elapsed());
        }
        return 0;
    }
    const qint64 roomMs = clock.restart();
    QList<int> queue;
    for (int k = 0; k < wanted.size(); ++k) {
        queue.append(int(wanted.at(k).id));
    }
    queueBatchStart(queue, true);
    if (m_timing) {
        qWarning("TIMING download episodes (%d): load %lld ms, room check %lld ms, queued after %lld ms",
                 int(ids.size()), (long long)loadMs, (long long)roomMs, (long long)clock.elapsed());
    }
    return queue.size();
}

bool AppCore::podcastInMusic(qint64 podcastId) const
{
    return podcastLocation(podcastId) == QLatin1String("music");
}

QString AppCore::podcastLocation(qint64 podcastId) const
{
    const auto valid = [](const QString &value) {
        return value == QLatin1String("phone") || value == QLatin1String("music")
                || value == QLatin1String("card");
    };
    if (!m_previewLocations.isEmpty()) {
        // (453) "As if" (cardBackInfo): a place of the podcast, else the general one
        if (m_previewLocations.contains(podcastId)) {
            return m_previewLocations.value(podcastId);
        }
        if (podcastId != 0 && m_database->setting(QStringLiteral("podcast.%1.location").arg(podcastId)).isEmpty()
                && m_database->setting(QStringLiteral("podcast.%1.inMusic").arg(podcastId)).isEmpty()
                && m_previewLocations.contains(0)) {
            return m_previewLocations.value(0);
        }
    }
    const QString own = m_database->setting(QStringLiteral("podcast.%1.location").arg(podcastId));
    if (valid(own)) {
        return own;
    }
    const QString ownMusic = m_database->setting(QStringLiteral("podcast.%1.inMusic").arg(podcastId));
    if (!ownMusic.isEmpty()) {
        return ownMusic == QLatin1String("1") ? QStringLiteral("music") : QStringLiteral("phone");
    }
    const QString global = m_database->setting(QStringLiteral("downloads.location"));
    if (valid(global)) {
        return global;
    }
    return m_database->setting(QStringLiteral("downloads.inMusic"), QStringLiteral("0")) == QLatin1String("1")
            ? QStringLiteral("music") : QStringLiteral("phone");
}

QString AppCore::downloadCardId(QString *error)
{
    const QString key = QStringLiteral("downloads.cardId");
    const QString chosen = m_database->setting(key);
    if (!chosen.isEmpty()) {
        return chosen;
    }
    // (392) Not chosen yet: the card the entries lie on, else the only card
    const QString migrated = migrateCardId();
    if (!migrated.isEmpty()) {
        return migrated;
    }
    // The only memory card there now (not a USB drive)
    QStringList present;
    QStringList mounts;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).mounted && cards.at(i).ready && cards.at(i).kind == QLatin1String("card")) {
            present.append(cards.at(i).id);
        }
    }
    // (review 380) Not remembered: after a reformat (new volume id) the new
    // card is the only one there and is used; only downloads.cardId is a
    // fixed choice (settings page, step 6)
    if (present.size() == 1) {
        return present.first();
    }
    if (present.isEmpty()) {
        // The only card seen before (not a USB drive that is plugged in)
        QStringList known = m_cards->knownUuids().keys();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards.at(i).kind != QLatin1String("card")) {
                known.removeAll(cards.at(i).id);
            }
        }
        if (known.size() == 1) {
            return known.first();
        }
    }
    // (review 382) Only the reason here: the line goes to the log where the
    // message is shown (startDownload), not for internal checks
    s_cardReason = present.isEmpty() ? QStringLiteral("no memory card found - download not started")
                                     : QStringLiteral("several memory cards are inserted - download not started");
    *error = present.isEmpty() ? tr("No memory card found – download not started")
                               : tr("Several memory cards are inserted – download not started");
    return QString();
}

QString AppCore::migrateCardId()
{
    // (392) Once: the card most downloads lie on (entries know their volume
    // folder); else the only memory card inserted. Nothing is chosen when
    // there is nothing to go by - then the first card that is used is
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    QHash<QString, int> counts;
    for (int i = 0; i < downloads.size(); ++i) {
        if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
            const QString id = m_cards->idForPath(downloads.at(i).downloadPath);
            if (!id.isEmpty()) {
                counts[id] += 1;
            }
        }
    }
    QString best;
    int most = 0;
    for (QHash<QString, int>::const_iterator it = counts.constBegin(); it != counts.constEnd(); ++it) {
        if (it.value() > most) {
            most = it.value();
            best = it.key();
        }
    }
    if (best.isEmpty()) {
        QStringList present;
        const QList<RemovableMedia::Card> cards = m_cards->snapshot();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards.at(i).mounted && cards.at(i).ready && cards.at(i).kind == QLatin1String("card")) {
                present.append(cards.at(i).id);
            }
        }
        if (present.size() != 1) {
            return QString();
        }
        best = present.first();
    }
    m_database->setSetting(QStringLiteral("downloads.cardId"), best);
    {
        const QList<RemovableMedia::Card> now = m_cards->snapshot();
        for (int i = 0; i < now.size(); ++i) {
            if (now.at(i).id == best) {
                m_database->setSetting(QStringLiteral("downloads.cardLabel"), cardDisplayName(now.at(i)));
            }
        }
    }
    qInfo("Memory card chosen for the downloads: %s (%d entries)", qPrintable(best), most);
    return best;
}

// (392) A card is inserted that is not the chosen one while the chosen one
// is not there (or has other contents under the same name: another UUID)
static bool findOtherCard(const QList<RemovableMedia::Card> &cards, const QString &chosen,
                          const QHash<QString, QString> &known, RemovableMedia::Card *other)
{
    if (chosen.isEmpty()) {
        return false;
    }
    bool chosenThere = false;
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &c = cards.at(i);
        if (c.id == chosen && c.mounted && c.ready
                && (c.uuid.isEmpty() || known.value(chosen).isEmpty() || known.value(chosen) == c.uuid)) {
            chosenThere = true;
        }
    }
    if (chosenThere) {
        return false;
    }
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &c = cards.at(i);
        if (c.mounted && c.ready && c.kind == QLatin1String("card")) {
            if (other) {
                *other = c;
            }
            return true;
        }
    }
    return false;
}

void AppCore::cardMessage(const QString &error)
{
    // (392) A different card: the message opens the dialog
    if (newCardPending()) {
        // (review) Once in 10 s (a batch of downloads asks for each one)
        static QElapsedTimer since;
        if (!since.isValid() || since.elapsed() > 10000) {
            since.start();
            emit cardDecisionNeeded();
        }
        return;
    }
    emitMessage(error);
}

bool AppCore::newCardPending() const
{
    return findOtherCard(m_cards->snapshot(), m_database->setting(QStringLiteral("downloads.cardId")),
                         m_cards->knownUuids(), nullptr);
}

QString AppCore::downloadCardRoot(QString *error)
{
    const QString id = downloadCardId(error);
    if (id.isEmpty()) {
        return QString();
    }
    if (newCardPending()) {
        s_cardReason = QStringLiteral("a different memory card is inserted - card downloads are paused");
        *error = tr("New memory card – card downloads are paused");
        return QString();
    }
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &card = cards.at(i);
        if (card.id != id) {
            continue;
        }
        if (m_cards->pathState(CardFolder::root(card.mountPoint)) != RemovableMedia::CardAvailable) {
            break;
        }
        if (card.readOnly) {
            s_cardReason = QStringLiteral("the memory card is read-only - download not started");
            *error = tr("The memory card is read-only – download not started");
            return QString();
        }
        return card.mountPoint;
    }
    s_cardReason = QStringLiteral("memory card not available - download not started");
    *error = tr("Memory card not available – download not started");
    return QString();
}

QString AppCore::cardTarget(const EpisodeRow &episode, QString *error)
{
    const QString root = downloadCardRoot(error);
    const PodcastRow podcast = m_database->podcast(episode.podcastId);
    if (root.isEmpty() || !podcast.id) {
        return QString();
    }
    // <card>/<card folder>/<podcast>/<file> (400: "Podcasts" or the user's; decided 20 Nov: visible for other
    // players, the folder Android also uses); names cut to fit vfat (255
    // bytes per name, room for ".part" and " (<id>)")
    const QString folder = CardFolder::root(root) + QLatin1Char('/')
            + FileNames::fitBytes(m_archiver->cardFolderName(podcast), 240);     // (416, review)
    QString target = folder + QLatin1Char('/') + FileNames::fitBytes(FileNames::forEpisode(episode), 220);
    // (320) A file of the same name of another episode (or not ours): the
    // episode number goes into the name - never the phone instead. Looked at
    // once here, where writing to the card starts anyway.
    if (QFile::exists(target) && episode.downloadPath != target) {
        const QFileInfo info(target);
        const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
        target = info.absolutePath() + QLatin1Char('/') + info.completeBaseName()
                + QStringLiteral(" (%1)").arg(episode.id) + suffix;
    }
    return target;
}

QString AppCore::podcastFolderPath(int podcastId) const
{
    // The folder of the newest download that is there; none = no row (a guess
    // for new downloads could differ: foreign folder of the same name, ...)
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        // (392) A card path is not looked at here (GUI thread): the card's state
        if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
            if (!m_downloads->storageMissing(downloads.at(i).downloadPath)) {
                return QFileInfo(downloads.at(i).downloadPath).absolutePath();
            }
            continue;
        }
        if (QFileInfo::exists(downloads.at(i).downloadPath)) {
            return QFileInfo(downloads.at(i).downloadPath).absolutePath();
        }
    }
    return QString();
}

// (401b) Only from the path and the setting (no access to the card)
QString AppCore::cardFolderOf(const QString &path) const
{
    if (!m_downloads->isCardPath(path)) {
        return QString();
    }
    const QString mount = RemovableMedia::volumeOf(path, RemovableMedia::mountRoots());
    if (mount.isEmpty()) {
        return QStringLiteral("other");
    }
    if (CardFolder::inFolder(path, CardFolder::root(mount))) {
        return QStringLiteral("current");
    }
    const QStringList previous = CardFolder::previous();
    for (int i = 0; i < previous.size(); ++i) {
        if (CardFolder::inFolder(path, mount + QLatin1Char('/') + previous.at(i))) {
            return QStringLiteral("earlier");
        }
    }
    return QStringLiteral("other");
}

// (401b, Thomas 27 Nov) A podcast with files in more than one folder (an
// earlier card folder, phone and Music folder, ...): one row per folder.
// Same rules as podcastFolderPath: a card path is never looked at here.
QVariantList AppCore::podcastFolders(int podcastId) const
{
    QVariantList list;
    QHash<QString, int> index;
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const QString &path = downloads.at(i).downloadPath;
        if (path.isEmpty()) {
            continue;
        }
        if (m_downloads->isCardPath(path)) {
            if (m_downloads->storageMissing(path)) {
                continue;
            }
        } else if (!QFileInfo::exists(path)) {
            continue;
        }
        const QString folder = QFileInfo(path).absolutePath();
        if (!index.contains(folder)) {
            QVariantMap row;
            row.insert(QStringLiteral("path"), folder);
            row.insert(QStringLiteral("count"), 0);
            row.insert(QStringLiteral("earlier"), cardFolderOf(path) == QLatin1String("earlier"));
            index.insert(folder, list.size());
            list.append(row);
        }
        QVariantMap row = list.at(index.value(folder)).toMap();
        row.insert(QStringLiteral("count"), row.value(QStringLiteral("count")).toInt() + 1);
        list[index.value(folder)] = row;
    }
    return list;
}

// (398, review) Source file and target folder (its nearest existing
// parent) on the same file system: a rename is enough
static bool sameFileSystem(const QString &source, const QString &target)
{
    struct stat a;
    struct stat b;
    if (::stat(QFile::encodeName(source).constData(), &a) != 0) {
        return false;
    }
    QString folder = QFileInfo(target).absolutePath();
    while (!folder.isEmpty() && ::stat(QFile::encodeName(folder).constData(), &b) != 0) {
        const QString up = QFileInfo(folder).absolutePath();
        if (up == folder) {
            return false;
        }
        folder = up;
    }
    return !folder.isEmpty() && a.st_dev == b.st_dev;
}

// (398) What "Move downloads" would do for the podcasts (podcastId <= 0:
// all): per podcast the files outside its download location, where they
// go, and what keeps it from starting. Kept files, archived podcasts and
// podcasts being removed are left out; a card file is never looked at here
// (sizes from the card worker, else from the feed).
QList<AppCore::MovePlan> AppCore::movePlans(qint64 podcastId, const QString &clearTarget, bool forRun)
{
    const bool take = clearTarget == QLatin1String("card");     // (464) all files to the card
    // (471) What lies in a folder one cannot copy from (the app's own) to the Music folder
    const bool gather = clearTarget == QLatin1String("gather");
    const bool clear = !clearTarget.isEmpty() && !take;
    QList<MovePlan> plans;
    QHash<qint64, int> index;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    QHash<qint64, PodcastRow> podcastRows;
    for (int i = 0; i < podcasts.size(); ++i) {
        const PodcastRow &p = podcasts.at(i);
        // (452) Emptying the card takes the ended podcasts along (their files are protected, not forgotten)
        if ((podcastId > 0 && p.id != podcastId) || (p.archived && !clear && !take) || p.id == m_archivingId
                || (m_removal.active && m_removal.podcastId == p.id)) {
            continue;
        }
        MovePlan plan;
        plan.podcastId = p.id;
        plan.title = p.title;
        plan.ended = p.archived;
        plan.target = take ? clearTarget : gather ? QStringLiteral("music") : podcastLocation(p.id);
        if (clear) {
            podcastRows.insert(p.id, p);
            if (!gather && plan.target == QLatin1String("card")) {
                plan.target = clearTarget;      // as the settings will be after "empty" (or as they are)
            }
        }
        index.insert(p.id, plans.size());
        plans.append(plan);
    }
    if (plans.isEmpty()) {
        return plans;
    }
    // The chosen card (target of "card"), from the scan only
    const QVariantMap cardState = cardStateMap();
    const QString cardStateName = cardState.value(QStringLiteral("state")).toString();
    const QString chosenId = cardState.value(QStringLiteral("id")).toString();
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    const QHash<QString, QString> known = m_cards->knownUuids();
    RemovableMedia::Card chosen;
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).id == chosenId) {
            chosen = cards.at(i);
        }
    }
    const bool cardOk = cardStateName == QLatin1String("ok") && !chosen.id.isEmpty() && chosen.mounted;
    const bool cardFat = chosen.fileSystem == QLatin1String("vfat") || chosen.fileSystem == QLatin1String("msdos");
    const auto cardOf = [&](const QString &path) -> RemovableMedia::Card {
        const QString id = m_cards->idForPath(path);
        for (int i = 0; i < cards.size(); ++i) {
            if (cards.at(i).id == id) {
                return cards.at(i);
            }
        }
        return RemovableMedia::Card();
    };
    // Running and waiting downloads per podcast
    QSet<qint64> downloading;
    const QList<qint64> pending = m_downloads->pendingIds();
    for (int i = 0; i < pending.size(); ++i) {
        downloading.insert(m_database->episode(pending.at(i)).podcastId);
    }
    QHash<qint64, QString> cardFolders;     // podcast -> its folder on the chosen card
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId > 0 ? podcastId : -1, -1,
                                                             Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (!index.contains(e.podcastId) || !e.downloaded || e.downloadPath.isEmpty()) {
            continue;
        }
        if (clear && !gather && !m_downloads->isCardPath(e.downloadPath)) {
            continue;       // (452) only what lies on a card
        }
        if (gather && (storagePlace(e.downloadPath) != QLatin1String("phone") || !QFile::exists(e.downloadPath))) {
            continue;       // (471)
        }
        if (take && (m_downloads->isCardPath(e.downloadPath) || !QFile::exists(e.downloadPath))) {
            continue;       // (464) on a card already, or no file
        }
        // (452) Kept files on a card go to the archive (Videos) folder and stay kept
        // (452, review A) also an archive copy in an old archive folder on the card (not "kept by hand"):
        // it is protected from the clean-up by name and must stay so after the move
        const bool keptMove = (clear || take) && isProtectedFromCleanup(e);
        if (!keptMove && isKept(e)) {
            // (398b, Thomas 25 Nov) Never moved - counted when they are not at
            // the target, so the page can say why no button is offered. Not
            // the usual case "phone" with kept ones in the Music folder: "Keep"
            // puts them there on purpose
            MovePlan &keptPlan = plans[index.value(e.podcastId)];
            const QString place = storagePlace(e.downloadPath);
            if (place != keptPlan.target
                    && !(keptPlan.target == QLatin1String("phone") && place == QLatin1String("music"))) {
                ++keptPlan.kept;
            }
            continue;
        }
        MovePlan &plan = plans[index.value(e.podcastId)];
        const bool onCard = m_downloads->isCardPath(e.downloadPath);
        const bool video = e.mimeType.startsWith(QLatin1String("video/"));
        ++plan.total;
        bool rename = false;
        bool cardRename = false;    // (401b) earlier card folder -> current one, same card
        if (plan.target == QLatin1String("card")) {
            if (onCard) {
                // (400) On the chosen card in a podcast folder of an earlier
                // card folder (renamed, also several times): moved into the
                // current one by copying on the card. Anywhere else on a card
                // (archive folder, other folders, other cards): stays. Case
                // ignored (vfat/exFAT).
                if (!cardOk || cardOf(e.downloadPath).id != chosen.id
                        || CardFolder::inFolder(e.downloadPath, CardFolder::root(chosen.mountPoint))
                        || m_cards->pathState(e.downloadPath) != RemovableMedia::CardAvailable) {
                    continue;
                }
                bool earlier = false;
                const QStringList previous = CardFolder::previous();
                for (int p = 0; p < previous.size() && !earlier; ++p) {
                    earlier = CardFolder::inFolder(e.downloadPath, chosen.mountPoint + QLatin1Char('/') + previous.at(p));
                }
                if (!earlier) {
                    continue;
                }
                cardRename = true;
            }
            if (video && !take) {
                ++plan.videos;  // (17.4) videos are not moved to or from the card in 1.6
                continue;
            }
        } else if (onCard) {
            if (m_cards->pathState(e.downloadPath) != RemovableMedia::CardAvailable) {
                ++plan.missingCard;     // (18.3) only the files that can be reached
                continue;
            }
            if (video && !clear) {
                ++plan.videos;
                continue;
            }
        } else {
            // Phone <-> Music folder (videos: the Videos folder), as since 217
            // (416) The Music folder of the downloads, not the archive folder:
            // a download that "Music folder" put into an own archive folder
            // before 416 is offered for the move (to Music, or to the phone)
            const bool inMusic = isInside(e.downloadPath, musicMediaRootFor(e));
            const bool inArchive = !inMusic && archiveSeparate() && isInside(e.downloadPath, archiveRoot());     // (416, review)
            if (plan.target == QLatin1String("music") ? inMusic : !(inMusic || inArchive)) {
                continue;
            }
            if (!QFile::exists(e.downloadPath)) {
                continue;
            }
            rename = true;
            // (398, review) An archive folder on another file system (own
            // folder, bind mount): copied like a card file, no rename (EXDEV)
        }
        // (6) The episode in the player and running downloads stay (counted)
        if (e.id == m_currentEpisode || m_downloads->isActive(e.id)) {
            ++plan.playing;
            if (e.id == m_currentEpisode && plan.playingTitle.isEmpty()) {
                plan.playingTitle = e.title;
            }
            continue;
        }
        qint64 bytes = 0;
        if (onCard) {
            if (!cardFileBytes(e.downloadPath, e.id, &bytes) || bytes < 0) {
                bytes = qMax<qint64>(0, e.fileSize);
            }
        } else {
            bytes = QFileInfo(e.downloadPath).size();
        }
        ++plan.count;
        plan.bytes += bytes;
        const QString source = storagePlace(e.downloadPath);
        if (!plan.sources.contains(source)) {
            plan.sources.append(source);
        }
        if (!rename && !cardRename) {
            plan.copyBytes += bytes;
        }
        if (cardRename) {
            ++plan.cardRenames;
        }
        if (video) {
            ++plan.videoCount;
        }
        if (plan.target == QLatin1String("card") && !cardOk) {
            continue;       // counted; no items without the card (blocked below)
        }
        MoveItem item;
        item.episodeId = e.id;
        item.podcastId = e.podcastId;
        item.title = e.title;
        item.source = e.downloadPath;
        item.rename = rename;
        item.cardRename = cardRename;
        item.bytes = bytes;
        item.fromCardClear = clear && !gather;
        item.keepAfter = keptMove;
        if (keptMove && !take) {
            // (452) Into the archive folder (Videos folder) of the podcast, under the name it has as kept file
            const PodcastRow &podcast = podcastRows.value(e.podcastId);
            item.target = QDir(mediaRootFor(e)).absoluteFilePath(m_archiver->archiveFolderNameFor(podcast))
                    + QLatin1Char('/') + (e.archiveFile.isEmpty() ? QFileInfo(e.downloadPath).fileName() : e.archiveFile);
            ++plan.keptMoved;
            if (keptInPlace().contains(e.id)) {
                ++plan.inPlace;
            }
        } else if (plan.target == QLatin1String("card")) {
            if (!cardFolders.contains(e.podcastId)) {
                const PodcastRow podcast = m_database->podcast(e.podcastId);
                cardFolders.insert(e.podcastId, CardFolder::root(chosen.mountPoint) + QLatin1Char('/')
                                   + FileNames::fitBytes(take && !forRun ? m_archiver->cardFolderNameFor(podcast)      // (464) only looked at
                                                                     : m_archiver->cardFolderName(podcast), 240));     // (416, review)
            }
            item.target = cardFolders.value(e.podcastId) + QLatin1Char('/')
                    + FileNames::fitBytes(FileNames::forEpisode(e), 220);
            item.targetCard = chosen.id;
            item.targetUuid = known.value(chosen.id, chosen.uuid);
            item.targetMount = chosen.mountPoint;
            item.targetFat = cardFat;
            if (cardFat && bytes > DownloadManager::fatFileLimit() && !cardRename) {
                --plan.count;
                plan.bytes -= bytes;
                plan.copyBytes -= bytes;
                if (video) {
                    --plan.videoCount;
                }
                ++plan.tooBig;
                continue;
            }
            if (keptMove) {
                ++plan.keptMoved;       // (464) stays kept on the card (decideMove)
                if (keptInPlace().contains(e.id)) {
                    ++plan.inPlace;
                }
            }
        } else if (plan.target == QLatin1String("music")) {
            item.target = m_archiver->musicPath(e.id);
        } else {
            item.target = m_downloads->defaultTarget(e.id);
        }
        // (398, Opus review) A Music (archive) folder on a card: handled like
        // a card target (checks before every file, no folders on a vanished mount)
        if (plan.target != QLatin1String("card") && !item.target.isEmpty() && m_downloads->isCardPath(item.target)) {
            const RemovableMedia::Card music = cardOf(item.target);
            if (music.id.isEmpty() || !music.mounted || music.readOnly
                    || m_cards->pathState(item.target) != RemovableMedia::CardAvailable) {
                plan.sourceReadOnly = plan.sourceReadOnly || music.readOnly;
                plan.musicCardMissing = true;
            }
            item.targetCard = music.id;
            item.targetUuid = known.value(music.id, music.uuid);
            item.targetMount = music.mountPoint;
            item.targetFat = music.fileSystem == QLatin1String("vfat") || music.fileSystem == QLatin1String("msdos");
            if (rename) {
                rename = false;
                plan.copyBytes += bytes;
            }
            item.rename = false;
        }
        // (471) A kept file is copied, not renamed: only that way it is entered as kept again (decideMove)
        if (rename && !item.target.isEmpty()
                && !sameFileSystem(e.downloadPath, item.target)) {
            item.rename = false;
            rename = false;
            plan.copyBytes += bytes;
        }
        if (rename && gather && keptMove && !item.target.isEmpty()) {
            item.rename = false;
            plan.largestCopy = qMax(plan.largestCopy, bytes);
        }
        if (item.target.isEmpty()) {
            qInfo("Move: no target folder for %s - left out", qPrintable(QFileInfo(e.downloadPath).fileName()));
        }
        if (onCard) {
            const RemovableMedia::Card source = cardOf(e.downloadPath);
            item.sourceCard = source.id;
            item.sourceUuid = known.value(source.id, source.uuid);
            item.sourceMount = source.mountPoint;
            if (source.readOnly) {
                plan.sourceReadOnly = true;
            }
        }
        item.reserve = m_downloads->reserveFor(item.target);
        // (10) Never a file onto itself
        if (item.target.isEmpty() || QDir::cleanPath(item.target) == QDir::cleanPath(item.source)) {
            --plan.count;
            plan.bytes -= bytes;
            if (cardRename) {
                --plan.cardRenames;
            } else if (!rename) {
                plan.copyBytes -= bytes;
            }
            continue;
        }
        plan.items.append(item);
    }
    for (int i = 0; i < plans.size(); ++i) {
        MovePlan &plan = plans[i];
        if (m_mover->isRunning()) {
            plan.blocked = m_mover->podcasts().contains(plan.podcastId) ? QStringLiteral("moving")
                                                                        : QStringLiteral("otherMove");
        } else if (downloading.contains(plan.podcastId)) {
            plan.blocked = QStringLiteral("downloading");
        } else if (plan.target == QLatin1String("card") && !cardOk) {
            plan.blocked = cardStateName == QLatin1String("readOnly") ? QStringLiteral("cardReadOnly")
                         : cardStateName == QLatin1String("other") ? QStringLiteral("cardOther")
                                                                  : QStringLiteral("cardMissing");
        } else if (plan.target == QLatin1String("card") && chosen.readOnly) {
            plan.blocked = QStringLiteral("cardReadOnly");
        } else if (plan.musicCardMissing) {
            plan.blocked = QStringLiteral("cardMissing");
        } else if (plan.sourceReadOnly) {
            plan.blocked = QStringLiteral("cardReadOnly");
        } else if (plan.count == 0 && plan.missingCard > 0) {
            plan.blocked = QStringLiteral("cardMissing");   // (17.5) the source card is not there
        }
        if (plan.target == QLatin1String("card")) {
            plan.free = cardOk ? qint64(chosen.bytesFree) : -1;
            plan.reserve = m_downloads->reserveFor(CardFolder::root(chosen.mountPoint));
            plan.cardName = cardState.value(QStringLiteral("name")).toString();
        } else {
            plan.free = m_downloads->freeBytes();
            plan.reserve = DownloadManager::reserveBytes();
        }
    }
    return plans;
}

QVariantMap AppCore::planMap(const MovePlan &plan) const
{
    QVariantMap map;
    map.insert(QStringLiteral("podcastId"), int(plan.podcastId));
    map.insert(QStringLiteral("title"), plan.title);
    map.insert(QStringLiteral("count"), plan.count);
    map.insert(QStringLiteral("bytes"), double(plan.bytes));
    map.insert(QStringLiteral("copyBytes"), double(plan.copyBytes));
    map.insert(QStringLiteral("total"), plan.total);
    map.insert(QStringLiteral("target"), plan.target);
    map.insert(QStringLiteral("toMusic"), plan.target == QLatin1String("music"));
    map.insert(QStringLiteral("videos"), plan.videoCount);          // among the ones moved (Videos folder)
    map.insert(QStringLiteral("videosLeft"), plan.videos);          // not moved (card)
    map.insert(QStringLiteral("missingCard"), plan.missingCard);
    map.insert(QStringLiteral("tooBig"), plan.tooBig);
    map.insert(QStringLiteral("playing"), plan.playing);
    map.insert(QStringLiteral("playingTitle"), plan.playingTitle);   // (401c) in the player
    map.insert(QStringLiteral("kept"), plan.kept);
    map.insert(QStringLiteral("sources"), plan.sources);
    // (401b) Renames within the card copy nothing
    map.insert(QStringLiteral("copy"), plan.copyBytes > 0
                                       || (plan.count > plan.cardRenames
                                           && (plan.target == QLatin1String("card")
                                               || plan.sources.contains(QStringLiteral("card")))));
    map.insert(QStringLiteral("cardRenames"), plan.cardRenames);
    map.insert(QStringLiteral("withinCard"), plan.count > 0 && plan.cardRenames == plan.count);
    map.insert(QStringLiteral("cardFolder"), plan.target == QLatin1String("card") ? CardFolder::relative() : QString());
    map.insert(QStringLiteral("blocked"), plan.blocked);
    map.insert(QStringLiteral("free"), double(plan.free));
    map.insert(QStringLiteral("reserve"), double(plan.reserve));
    map.insert(QStringLiteral("enough"), plan.copyBytes <= 0 || plan.free < 0
                                         || plan.free - plan.reserve >= plan.copyBytes);
    map.insert(QStringLiteral("cardName"), plan.cardName);
    return map;
}

QVariantList AppCore::misplacedDownloads(int podcastId)
{
    const SlowCall slow("misplacedDownloads");
    QElapsedTimer planClock;
    planClock.start();
    const QList<MovePlan> plans = movePlans(podcastId);
    timing(QStringLiteral("misplacedDownloads(%1): %2 plans").arg(podcastId).arg(plans.size()), planClock.elapsed());
    QVariantList list;
    QList<int> order;
    for (int i = 0; i < plans.size(); ++i) {
        if (plans.at(i).count > 0 || (podcastId > 0 && plans.at(i).missingCard > 0)) {
            order.append(i);
        }
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return collator.compare(plans.at(a).title, plans.at(b).title) < 0;
    });
    for (int i = 0; i < order.size(); ++i) {
        list.append(planMap(plans.at(order.at(i))));
    }
    return list;
}

double AppCore::phoneFreeBytes() const
{
    return double(m_downloads->freeBytes());
}

QVariantMap AppCore::moveInfo(int podcastId)
{
    const QList<MovePlan> plans = movePlans(podcastId);
    return plans.isEmpty() ? QVariantMap() : planMap(plans.first());
}

int AppCore::moveDownloads(const QVariantList &podcastIds)
{
    return startMove(podcastIds) ? 1 : 0;
}

// (472) Not during a restore (the ids will be others), and not while the database is copied: a move
// makes sure after each file that the new place is on the disk, and would wait for the copy
bool AppCore::moveHindered()
{
    if (m_restoring) {
        return true;
    }
    if (backupRunning()) {
        emitMessage(tr("Please wait until the backup is finished"));
        return true;
    }
    if (m_mergeCopying) {       // (473)
        emitMessage(tr("Please wait until the backup is finished"));
        return true;
    }
    m_copier->stopPacking();    // (473) goes on after the move
    return false;
}

bool AppCore::startMove(const QVariantList &podcastIds)
{
    if (m_mover->isRunning()) {
        emitMessage(tr("Another move is running"));
        return false;
    }
    if (moveHindered()) {
        return false;
    }
    QSet<qint64> wanted;
    for (int i = 0; i < podcastIds.size(); ++i) {
        wanted.insert(podcastIds.at(i).toLongLong());
    }
    return startPlans(movePlans(wanted.size() == 1 ? *wanted.constBegin() : 0), wanted);
}

bool AppCore::startPlans(const QList<MovePlan> &plans, const QSet<qint64> &wanted)
{
    QList<MoveItem> items;
    QSet<qint64> podcasts;
    QHash<QString, qint64> needed;
    m_moveTargets.clear();
    m_moveSkippedAtStart = 0;
    m_moveSkippedTitle.clear();
    for (int i = 0; i < plans.size(); ++i) {
        const MovePlan &plan = plans.at(i);
        if (!wanted.contains(plan.podcastId) || !plan.blocked.isEmpty() || plan.items.isEmpty()) {
            continue;
        }
        // (9) Not started when the files do not fit (the dialog says so);
        // (review) summed per target over the chosen podcasts
        const QString store = plan.target == QLatin1String("card") ? plan.target : QStringLiteral("phone");
        if (plan.copyBytes + plan.largestCopy > 0 && plan.free >= 0
                && plan.free - plan.reserve < plan.copyBytes + plan.largestCopy + needed.value(store)) {
            continue;
        }
        needed[store] += plan.copyBytes;
        items += plan.items;
        podcasts.insert(plan.podcastId);
        m_moveSkippedAtStart += plan.playing;
        if (m_moveSkippedTitle.isEmpty()) {
            m_moveSkippedTitle = plan.playingTitle;
        }
        if (!m_moveTargets.contains(plan.target)) {
            m_moveTargets.append(plan.target);
        }
    }
    if (items.isEmpty() || !m_mover->start(items)) {
        return false;
    }
    QSet<QString> parts = m_mover->partPaths();
    m_downloads->setMoveState(podcasts, parts);
    qInfo("Move: started - %d files of %d podcasts to %s", items.size(), podcasts.size(),
          qPrintable(m_moveTargets.join(QLatin1Char(','))));
    emit moveStatusChanged();
    emit dataChanged();
    return true;
}

// (452) --- Empty the memory card ------------------------------------------

// (465) Downloads on the card chosen for the downloads, inserted or not
int AppCore::chosenCardEntries() const
{
    const QString chosen = m_database->setting(QStringLiteral("downloads.cardId"));
    int entries = 0;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        if (m_downloads->isCardPath(downloads.at(i).downloadPath) && m_cards->idForPath(downloads.at(i).downloadPath) == chosen) {
            ++entries;
        }
    }
    return entries;
}

int AppCore::cardEntryCount() const
{
    int entries = 0;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
            ++entries;
        }
    }
    return entries;
}

QVariantMap AppCore::cardClearInfo(const QString &target)
{
    const QString place = target == QLatin1String("phone") ? target : QStringLiteral("music");
    const QList<MovePlan> plans = movePlans(0, place, false);
    int count = 0, kept = 0, ended = 0, videos = 0, playing = 0, missing = 0, inPlace = 0;
    qint64 bytes = 0, copyBytes = 0, free = -1, reserve = 0;
    QString playingTitle;
    QStringList blocked;
    for (int i = 0; i < plans.size(); ++i) {
        const MovePlan &plan = plans.at(i);
        if (plan.count == 0 && plan.playing == 0 && plan.missingCard == 0) {
            continue;
        }
        count += plan.count;
        bytes += plan.bytes;
        copyBytes += plan.copyBytes;
        kept += plan.keptMoved;
        inPlace += plan.inPlace;
        videos += plan.videoCount;
        playing += plan.playing;
        missing += plan.missingCard;
        if (plan.ended) {
            ended += plan.count;
        }
        if (playingTitle.isEmpty()) {
            playingTitle = plan.playingTitle;
        }
        // (452, review A) A podcast with files only on a card that is not there: they stay, nothing is blocked
        if (!plan.blocked.isEmpty() && plan.count > 0 && !blocked.contains(plan.blocked)) {
            blocked.append(plan.blocked);
        }
        free = plan.free;
        reserve = plan.reserve;
    }
    int ownCard = 0;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (m_database->setting(QStringLiteral("podcast.%1.location").arg(podcasts.at(i).id)) == QLatin1String("card")) {
            ++ownCard;
        }
    }
    const bool onCard = archiveOnCard();
    const bool enough = copyBytes <= 0 || free < 0 || free - reserve >= copyBytes;
    QVariantMap map;
    map.insert(QStringLiteral("target"), place);
    map.insert(QStringLiteral("count"), count);
    map.insert(QStringLiteral("bytes"), double(bytes));
    map.insert(QStringLiteral("copyBytes"), double(copyBytes));
    map.insert(QStringLiteral("kept"), kept);
    map.insert(QStringLiteral("inPlace"), inPlace);
    map.insert(QStringLiteral("ended"), ended);
    map.insert(QStringLiteral("videos"), videos);
    map.insert(QStringLiteral("playing"), playing);
    map.insert(QStringLiteral("playingTitle"), playingTitle);
    map.insert(QStringLiteral("missingCard"), missing);
    map.insert(QStringLiteral("blocked"), blocked);
    map.insert(QStringLiteral("archiveOnCard"), onCard);
    map.insert(QStringLiteral("ownCard"), ownCard);
    map.insert(QStringLiteral("globalCard"), podcastLocation(0) == QLatin1String("card"));
    map.insert(QStringLiteral("free"), double(free));
    map.insert(QStringLiteral("reserve"), double(reserve));
    map.insert(QStringLiteral("enough"), enough);
    map.insert(QStringLiteral("canStart"), count > 0 && !onCard && blocked.isEmpty() && enough);
    return map;
}

bool AppCore::startCardClear(const QString &target, bool forget)
{
    const QString place = target == QLatin1String("phone") ? target : QStringLiteral("music");
    if (m_mover->isRunning()) {
        emitMessage(tr("Another move is running"));
        return false;
    }
    if (moveHindered()) {
        return false;
    }
    const QVariantMap info = cardClearInfo(place);
    if (!info.value(QStringLiteral("canStart")).toBool()) {
        emitMessage(tr("Nothing can be moved right now – open the task again to see why."));
        return false;
    }
    // (453) The card that is emptied; forgotten at the end when nothing is left on it
    {
        QString cardError;
        m_clearCardId = downloadCardId(&cardError);
    }
    m_clearForget = forget;
    const bool hadRestore = cardRestorePending();
    // What goes back to the card later (the way back, build 453) is saved first, then the settings
    // are switched; a second run adds to it and never replaces it with the switched state
    QSet<qint64> back;
    const QStringList old = m_database->setting(QStringLiteral("cardClear.restore")).split(QLatin1Char(','), QString::SkipEmptyParts);
    for (int i = 0; i < old.size(); ++i) {
        back.insert(old.at(i).toLongLong());
    }
    const QList<PodcastRow> podcasts = m_database->podcasts();
    QList<qint64> ownCard;
    for (int i = 0; i < podcasts.size(); ++i) {
        if (m_database->setting(QStringLiteral("podcast.%1.location").arg(podcasts.at(i).id)) == QLatin1String("card")) {
            ownCard.append(podcasts.at(i).id);
            back.insert(podcasts.at(i).id);
        }
    }
    const bool globalCard = podcastLocation(0) == QLatin1String("card");
    if (!ownCard.isEmpty() || globalCard || !back.isEmpty()) {
        QStringList ids;
        for (QSet<qint64>::const_iterator it = back.constBegin(); it != back.constEnd(); ++it) {
            ids.append(QString::number(*it));
        }
        m_database->setSetting(QStringLiteral("cardClear.restore"), ids.join(QLatin1Char(',')));
        if (globalCard) {
            m_database->setSetting(QStringLiteral("cardClear.restoreGlobal"), QStringLiteral("1"));
        }
        if (!hadRestore) {
            m_database->setSetting(QStringLiteral("cardClear.restoreAt"), QString::number(Database::now()));
            m_database->setSetting(QStringLiteral("cardClear.fromId"), m_clearCardId);      // (478)
            m_database->setSetting(QStringLiteral("cardClear.restoreCard"), cardStateMap().value(QStringLiteral("name")).toString());
        }
    }
    // The general place off the card first; the podcasts that were set to the card follow the choice of
    // the dialog: "as global" when that is the same place, else this place (both keys, as setPodcastLocation does)
    if (globalCard) {
        setDownloadLocation(place);     // settingsChanged
    }
    const QString general = podcastLocation(0);
    for (int i = 0; i < ownCard.size(); ++i) {
        m_database->setSetting(QStringLiteral("podcast.%1.location").arg(ownCard.at(i)),
                               general == place ? QString() : place);
        m_database->setSetting(QStringLiteral("podcast.%1.inMusic").arg(ownCard.at(i)), QString());
    }
    if (!globalCard) {
        emit settingsChanged();
    }
    // The plan again with the switched settings (the same targets as the dialog said)
    const QList<MovePlan> plans = movePlans(0, place, true);
    QSet<qint64> wanted;
    for (int i = 0; i < plans.size(); ++i) {
        wanted.insert(plans.at(i).podcastId);
    }
    m_clearJob = true;
    if (!startPlans(plans, wanted)) {
        m_clearJob = false;
        m_clearForget = false;
        m_clearCardId.clear();
        emitMessage(tr("Nothing could be moved – the places are switched. Open the task again to see why."));
        return false;
    }
    return true;
}

// (453) The card is not the card of the downloads any more: the next card inserted is the one
// (the same as after "remove the old card", but nothing is left on it)
bool AppCore::forgetCard(const QString &cardId)
{
    if (cardId.isEmpty()) {
        return false;
    }
    const QString chosen = m_database->setting(QStringLiteral("downloads.cardId"));
    if (!chosen.isEmpty() && chosen != cardId) {
        return false;
    }
    m_database->setSetting(QStringLiteral("downloads.cardId"), QString());
    m_database->setSetting(QStringLiteral("downloads.cardLabel"), QString());
    QHash<QString, QString> known = m_cards->knownUuids();
    if (known.contains(cardId)) {
        known.remove(cardId);
        m_cards->setKnownUuids(known);
        QStringList lines;
        for (QHash<QString, QString>::const_iterator it = known.constBegin(); it != known.constEnd(); ++it) {
            lines.append(it.key() + QLatin1Char('\t') + it.value());
        }
        m_database->setSetting(QStringLiteral("cards.known"), lines.join(QLatin1Char('\n')));
    }
    m_announcedCard.clear();
    m_database->setSetting(QStringLiteral("cardClear.forgotId"), cardId);
    qInfo("Memory card forgotten: %s", qPrintable(cardId));
    return true;
}

qint64 AppCore::lastCardClear() const
{
    QFile file(backupDirectory() + QStringLiteral("/card-cleared.txt"));
    if (!file.open(QIODevice::ReadOnly)) {
        return 0;
    }
    return file.readAll().trimmed().toLongLong();
}

bool AppCore::cardRestorePending() const
{
    return !m_database->setting(QStringLiteral("cardClear.restore")).isEmpty()
            || m_database->setting(QStringLiteral("cardClear.restoreGlobal")) == QLatin1String("1");
}

// (464) --- "Move to a new phone": everything to the memory card ---

QVariantMap AppCore::cardTakeInfo()
{
    return takeInfo(QStringLiteral("card"));
}

QVariantMap AppCore::gatherInfo()
{
    return takeInfo(QStringLiteral("gather"));
}

QVariantMap AppCore::takeInfo(const QString &target)
{
    const QList<MovePlan> plans = movePlans(0, target);
    int count = 0, kept = 0, ended = 0, videos = 0, playing = 0, tooBig = 0, inPlace = 0;
    qint64 bytes = 0, largest = 0, free = -1, reserve = 0;
    QString playingTitle, cardName;
    QStringList blocked;
    for (int i = 0; i < plans.size(); ++i) {
        const MovePlan &plan = plans.at(i);
        count += plan.count;
        bytes += plan.copyBytes;
        largest = qMax(largest, plan.largestCopy);
        kept += plan.keptMoved;
        videos += plan.videoCount;
        playing += plan.playing;
        tooBig += plan.tooBig;
        inPlace += plan.inPlace;
        if (plan.ended) {
            ended += plan.count;
        }
        if (playingTitle.isEmpty()) {
            playingTitle = plan.playingTitle;
        }
        if (plan.count > 0 && !plan.blocked.isEmpty() && !blocked.contains(plan.blocked)) {
            blocked.append(plan.blocked);
        }
        free = plan.free;
        reserve = plan.reserve;
        cardName = plan.cardName;
    }
    bytes += largest;
    const bool enough = bytes <= 0 || free < 0 || free - reserve >= bytes;
    QVariantMap map;
    map.insert(QStringLiteral("count"), count);
    map.insert(QStringLiteral("bytes"), double(bytes));
    map.insert(QStringLiteral("kept"), kept);
    map.insert(QStringLiteral("ended"), ended);
    map.insert(QStringLiteral("videos"), videos);
    map.insert(QStringLiteral("playing"), playing);
    map.insert(QStringLiteral("playingTitle"), playingTitle);
    map.insert(QStringLiteral("tooBig"), tooBig);
    map.insert(QStringLiteral("inPlace"), inPlace);     // of the kept ones: files of other apps, they leave their folder
    map.insert(QStringLiteral("cardName"), cardName);
    map.insert(QStringLiteral("blocked"), blocked);
    map.insert(QStringLiteral("free"), double(free));
    map.insert(QStringLiteral("reserve"), double(reserve));
    map.insert(QStringLiteral("enough"), enough);
    map.insert(QStringLiteral("canStart"), count > 0 && blocked.isEmpty() && enough);
    return map;
}

bool AppCore::startCardTake()
{
    return startTake(QStringLiteral("card"));
}

bool AppCore::startGather()
{
    return startTake(QStringLiteral("gather"));
}

bool AppCore::startTake(const QString &target)
{
    if (m_mover->isRunning()) {
        emitMessage(tr("Another move is running"));
        return false;
    }
    if (moveHindered()) {
        return false;
    }
    if (relinkPending()) {
        emitMessage(tr("The files are still being looked for after the restore"));
        return false;
    }
    if (!takeInfo(target).value(QStringLiteral("canStart")).toBool()) {
        emitMessage(tr("Nothing can be moved right now – open the task again to see why."));
        return false;
    }
    const QList<MovePlan> plans = movePlans(0, target, true);
    QSet<qint64> wanted;
    for (int i = 0; i < plans.size(); ++i) {
        wanted.insert(plans.at(i).podcastId);
    }
    if (!startPlans(plans, wanted)) {
        emitMessage(tr("Nothing can be moved right now – open the task again to see why."));
        return false;
    }
    return true;
}

int AppCore::leftForCard()
{
    int count = 0;
    const QList<MovePlan> plans = movePlans(0);
    for (const MovePlan &plan : plans) {
        if (plan.target == QLatin1String("card")) {
            count += plan.count + plan.playing;
        }
    }
    return count;
}

QVariantList AppCore::podcastsLeftForCard()
{
    QVariantList ids;
    const QList<MovePlan> plans = movePlans(0);
    for (const MovePlan &plan : plans) {
        if (plan.target == QLatin1String("card") && plan.count > 0) {
            ids.append(int(plan.podcastId));
        }
    }
    return ids;
}

void AppCore::dropCardRestore()
{
    const char *keys[] = {"cardClear.restore", "cardClear.restoreGlobal", "cardClear.restoreAt", "cardClear.restoreCard",
                          "cardClear.fromId"};
    LocalFolders::removeFile(backupDirectory() + QStringLiteral("/card-cleared.txt"));
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        m_database->setSetting(QString::fromLatin1(keys[i]), QString());
    }
    emit settingsChanged();
}

// The podcasts that were on the card before it was emptied (ended ones and removed ones left out)
static QList<qint64> restoreIds(Database *db)
{
    QList<qint64> ids;
    const QStringList parts = db->setting(QStringLiteral("cardClear.restore")).split(QLatin1Char(','), QString::SkipEmptyParts);
    for (int i = 0; i < parts.size(); ++i) {
        const PodcastRow p = db->podcast(parts.at(i).toLongLong());
        if (p.id && !p.archived) {
            ids.append(p.id);
        }
    }
    return ids;
}

// (465) Only whether the way back can be offered; cardBackInfo works out the whole move
QVariantMap AppCore::cardBackState() const
{
    QVariantMap map;
    const bool pending = cardRestorePending();
    map.insert(QStringLiteral("pending"), pending);
    if (pending) {
        const QVariantMap card = cardStateMap();
        QString state = card.value(QStringLiteral("state")).toString();
        // The card that was just emptied and forgotten is still in: not the one to go back to
        const QString forgot = m_database->setting(QStringLiteral("cardClear.forgotId"));
        if (!forgot.isEmpty() && state == QLatin1String("ok") && card.value(QStringLiteral("id")).toString() == forgot) {
            state = QStringLiteral("same");
        }
        map.insert(QStringLiteral("state"), state);
        // (478) Still the card that was to be emptied, also when it could not be forgotten
        const QString from = m_database->setting(QStringLiteral("cardClear.fromId"));
        map.insert(QStringLiteral("oldCard"), !from.isEmpty() && card.value(QStringLiteral("id")).toString() == from);
    }
    return map;
}

QVariantMap AppCore::cardBackInfo()
{
    // (465) Another card than the chosen one is inserted (formatted, replaced): worked out as if
    // it was chosen already, startCardBack takes it over
    const bool newCard = newCardPending();
    m_previewNewCard = newCard;
    QVariantMap map = cardBackState();
    if (!map.value(QStringLiteral("pending")).toBool()) {
        m_previewNewCard = false;
        return map;
    }
    const QVariantMap card = cardStateMap();
    const QString state = map.value(QStringLiteral("state")).toString();
    const QList<qint64> ids = restoreIds(m_database);
    const bool global = m_database->setting(QStringLiteral("cardClear.restoreGlobal")) == QLatin1String("1");
    // As if the places were set again
    m_previewLocations.clear();
    if (global) {
        m_previewLocations.insert(0, QStringLiteral("card"));
    }
    for (int i = 0; i < ids.size(); ++i) {
        m_previewLocations.insert(ids.at(i), QStringLiteral("card"));
    }
    const QList<MovePlan> plans = movePlans(0);
    m_previewLocations.clear();
    m_previewNewCard = false;
    const int leftOnOld = newCard ? chosenCardEntries() : 0;
    int count = 0, podcasts = 0;
    qint64 bytes = 0, copyBytes = 0, free = -1, reserve = 0;
    QStringList blocked;
    for (int i = 0; i < plans.size(); ++i) {
        const MovePlan &plan = plans.at(i);
        if (plan.target != QLatin1String("card") || plan.count == 0) {
            continue;
        }
        count += plan.count;
        bytes += plan.bytes;
        copyBytes += plan.copyBytes;
        ++podcasts;
        if (!plan.blocked.isEmpty() && !blocked.contains(plan.blocked)) {
            blocked.append(plan.blocked);
        }
        free = plan.free;
        reserve = plan.reserve;
    }
    const bool enough = copyBytes <= 0 || free < 0 || free - reserve >= copyBytes;
    map.insert(QStringLiteral("newCard"), newCard);
    map.insert(QStringLiteral("leftOnOld"), leftOnOld);
    const bool sameName = sameNameUndecided();
    map.insert(QStringLiteral("sameName"), sameName);
    map.insert(QStringLiteral("cardName"), card.value(QStringLiteral("name")));
    map.insert(QStringLiteral("cardFree"), card.value(QStringLiteral("bytesFree")));
    map.insert(QStringLiteral("cardTotal"), card.value(QStringLiteral("bytesTotal")));
    map.insert(QStringLiteral("at"), double(m_database->setting(QStringLiteral("cardClear.restoreAt")).toLongLong()) * 1000.0);
    map.insert(QStringLiteral("global"), global);
    map.insert(QStringLiteral("count"), count);
    map.insert(QStringLiteral("podcasts"), podcasts);
    map.insert(QStringLiteral("bytes"), double(bytes));
    map.insert(QStringLiteral("copyBytes"), double(copyBytes));
    map.insert(QStringLiteral("free"), double(free));
    map.insert(QStringLiteral("reserve"), double(reserve));
    map.insert(QStringLiteral("enough"), enough);
    map.insert(QStringLiteral("blocked"), blocked);
    // (453, review) Also with nothing to move: the places go back to the card and the offer ends
    map.insert(QStringLiteral("canStart"), state == QLatin1String("ok") && blocked.isEmpty() && enough && !sameName);
    return map;
}

bool AppCore::startCardBack()
{
    if (m_mover->isRunning()) {
        emitMessage(tr("Another move is running"));
        return false;
    }
    if (moveHindered()) {
        return false;
    }
    const QVariantMap info = cardBackInfo();
    if (!info.value(QStringLiteral("canStart")).toBool()) {
        emitMessage(tr("Nothing can be moved right now – open the task again to see why."));
        return false;
    }
    if (!useNewCard()) {        // (465) the inserted card, when another one was chosen before
        return false;
    }
    const QList<qint64> ids = restoreIds(m_database);
    const bool global = m_database->setting(QStringLiteral("cardClear.restoreGlobal")) == QLatin1String("1");
    // The places back to the card: the general one, the podcasts as "as general" when that is the card too
    if (global) {
        setDownloadLocation(QStringLiteral("card"));
    }
    const bool generalCard = podcastLocation(0) == QLatin1String("card");
    for (int i = 0; i < ids.size(); ++i) {
        m_database->setSetting(QStringLiteral("podcast.%1.location").arg(ids.at(i)),
                               generalCard ? QString() : QStringLiteral("card"));
        m_database->setSetting(QStringLiteral("podcast.%1.inMusic").arg(ids.at(i)), QString());
    }
    if (!global) {
        if (m_database->setting(QStringLiteral("downloads.cardId")).isEmpty()) {
            migrateCardId();
        }
        emit settingsChanged();
    }
    const QList<MovePlan> plans = movePlans(0);
    QSet<qint64> wanted;
    for (int i = 0; i < plans.size(); ++i) {
        if (plans.at(i).target == QLatin1String("card")) {
            wanted.insert(plans.at(i).podcastId);
        }
    }
    // What was remembered has been used: from here on the normal "Move" of the page continues when
    // the job is stopped (the places are set)
    dropCardRestore();
    LocalFolders::removeFile(backupDirectory() + QStringLiteral("/card-cleared.txt"));
    if (wanted.isEmpty()) {
        emitMessage(tr("The downloads go to the memory card from now on"));
        return true;
    }
    if (!startPlans(plans, wanted)) {
        emitMessage(tr("Nothing could be moved – the places are set to the card. Open the task again to see why."));
        return false;
    }
    return true;
}

void AppCore::stopMove()
{
    m_mover->stop(MoveSummary::User);
}

bool AppCore::moveBlocks(int podcastId)
{
    if (!m_mover || !m_mover->isRunning() || (podcastId > 0 && !m_mover->podcasts().contains(podcastId))) {
        return false;
    }
    emitMessage(tr("Not while downloads are being moved"));
    return true;
}

bool AppCore::moveHolds(int episodeId) const
{
    return m_moveHeld > 0 && episodeId == m_moveHeld;
}

bool AppCore::podcastMoving(int podcastId) const
{
    return m_mover && m_mover->isRunning() && m_mover->podcasts().contains(podcastId);
}

QVariantMap AppCore::moveStatus() const
{
    QVariantMap map;
    map.insert(QStringLiteral("running"), m_mover && m_mover->isRunning());
    if (!m_mover || !m_mover->isRunning()) {
        return map;
    }
    // (420) The job of "gPodder downloads" (its page shows the progress)
    map.insert(QStringLiteral("gpodder"), m_moveImport);
    const MoveItem item = m_mover->currentItem();
    const QList<qint64> order = m_mover->podcastOrder();
    QVariantList ids;
    for (int i = 0; i < order.size(); ++i) {
        ids.append(int(order.at(i)));
    }
    map.insert(QStringLiteral("podcasts"), ids);
    map.insert(QStringLiteral("podcastId"), int(item.podcastId));
    map.insert(QStringLiteral("podcastIndex"), order.indexOf(item.podcastId) + 1);
    map.insert(QStringLiteral("podcastCount"), order.size());
    map.insert(QStringLiteral("done"), m_mover->done());
    map.insert(QStringLiteral("total"), m_mover->total());
    map.insert(QStringLiteral("title"), item.title);
    // (401b) The progress names the folder on the card
    map.insert(QStringLiteral("cardFolder"), m_moveTargets.contains(QStringLiteral("card")) ? CardFolder::relative()
                                                                                         : QString());
    const qint64 size = m_mover->currentTotal();
    map.insert(QStringLiteral("percent"), size > 0 ? int(qMin<qint64>(100, m_mover->currentBytes() * 100 / size)) : 0);
    return map;
}

// (398) A finished copy (or a rename item) - in the GUI thread, right before
// the database: the episode must still have this file and be free
int AppCore::decideMove(const MoveItem &item, QString *finalTarget, bool check)
{
    const EpisodeRow e = m_database->episode(item.episodeId);
    if (item.adopt) {
        // (419) A file of gPodder for an episode without a download: the
        // episode must still have none, and the podcast must still be there
        if (!e.id || e.downloaded || !m_database->podcast(item.podcastId).id
                || (m_removal.active && m_removal.podcastId == item.podcastId)) {
            qInfo("Move: %s changed meanwhile - not taken over", qPrintable(QFileInfo(item.source).fileName()));
            return DownloadMover::Reject;
        }
        if (m_downloads->isActive(e.id)) {
            return DownloadMover::Skip;     // downloading right now
        }
        {
            // No episode owns this file yet (a folder inside Sailcast's own ones)
            QSqlQuery q(m_database->handle());
            q.prepare(QStringLiteral("SELECT COUNT(*) FROM episodes WHERE download_state = 2 AND download_path = ?"));
            q.addBindValue(sqlText(item.source));
            if (!q.exec() || !q.next() || q.value(0).toInt() != 0) {
                qWarning("gPodder files: %s belongs to an episode already - not taken over",
                         qPrintable(QFileInfo(item.source).fileName()));
                return DownloadMover::Fail;
            }
        }
    } else if (!e.id || !e.downloaded || e.downloadPath != item.source
            || (item.keepAfter ? !isProtectedFromCleanup(e) : isKept(e))      // (452) a kept file only as kept item
            || !m_database->podcast(item.podcastId).id
            || (m_removal.active && m_removal.podcastId == item.podcastId)) {
        qInfo("Move: %s changed meanwhile - not taken over", qPrintable(QFileInfo(item.source).fileName()));
        return DownloadMover::Reject;
    }
    // (398, Opus review) Old data (320): another episode points to the same
    // file - removing the source would take it from that one too
    if (!item.adopt) {
        QSqlQuery q(m_database->handle());
        q.prepare(QStringLiteral("SELECT COUNT(*) FROM episodes WHERE download_state = 2 AND download_path = ?"));
        q.addBindValue(sqlText(item.source));
        if (!q.exec() || !q.next() || q.value(0).toInt() != 1) {
            qWarning("Move: %s belongs to more than one episode - not moved", qPrintable(QFileInfo(item.source).fileName()));
            return DownloadMover::Fail;
        }
    }
    // (14c c) Loaded in the player or downloading meanwhile
    // (419) a gPodder file may be taken over for the episode in the player
    if (!item.adopt && (e.id == m_currentEpisode || m_downloads->isActive(e.id))) {
        qInfo("Move: %s is playing - skipped", qPrintable(QFileInfo(item.source).fileName()));
        return DownloadMover::Skip;
    }
    if (check) {
        // (401b) A card rename item before the worker renames it: held until
        // the commit (a delete meanwhile would find no file and clear the entry)
        if (item.cardRename) {
            m_moveHeld = item.episodeId;
        }
        return DownloadMover::Accept;
    }
    if (item.rename) {
        // Phone <-> Music folder: the same file system, only renamed (the
        // database follows at once, as Archiver::relocate did)
        QString target = item.target;
        if (QFile::exists(target)) {
            target = DownloadManager::withEpisodeNumber(item.target, item.episodeId);
            if (QFile::exists(target)) {
                qWarning("Move: name already taken: %s", qPrintable(QFileInfo(target).fileName()));
                return DownloadMover::Fail;
            }
        }
        if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
            return DownloadMover::Fail;
        }
        if (LocalFolders::sysRename(QFile::encodeName(item.source).constData(), QFile::encodeName(target).constData()) != 0) {
            const int error = errno;
            qWarning("Move: cannot rename %s (errno %d%s)", qPrintable(QFileInfo(item.source).fileName()), error,
                     error == EXDEV ? ", not the same file system" : "");
            return DownloadMover::Fail;
        }
        if (!m_database->setDownloaded(e.id, target)) {
            // Back, so the database and the file agree again
            LocalFolders::sysRename(QFile::encodeName(target).constData(), QFile::encodeName(item.source).constData());
            return DownloadMover::Fail;
        }
        *finalTarget = target;
    } else {
        if (!m_database->setDownloaded(e.id, *finalTarget)) {
            return DownloadMover::Fail;     // the copy goes, the database is unchanged
        }
        if (m_downloads->isCardPath(*finalTarget)) {
            m_downloads->noteCardSize(e.id, qMax<qint64>(0, item.bytes));
        }
        if (item.fromCardClear && (e.played || e.lastPlayed > 0)) {
            // (452) The period of the clean-up starts anew with the move (files on a card were never
            // deleted automatically: all played ones would be due at once)
            m_database->setDownloadedAt(e.id, QDateTime::currentMSecsSinceEpoch() / 1000);
        }
        if (item.keepAfter && m_downloads->isCardPath(*finalTarget)) {
            // (464) Kept on the phone (by hand, archive copy, in place), now on the card: on its
            // list there. The podcast's archive folder is not touched, an ended one stays ended
            markCardKept(m_database->episode(e.id));
            setKeptInPlace(e.id, false);
            setKeptByHand(e.id, false);
        } else if (item.keepAfter) {
            // (452) Kept before on the card (cards.kept / "leave where they are" / old archive folder),
            // now in the archive (Videos) folder under the name it got: kept by hand there
            m_database->setArchiveFile(e.id, QFileInfo(*finalTarget).fileName());
            setCardKept(e.id, false);
            setKeptInPlace(e.id, false, false);
            setKeptByHand(e.id, true, false);
            saveKeptInPlace();
            saveKeptByHand();
            const PodcastRow podcast = m_database->podcast(e.podcastId);
            if (podcast.id && podcast.archiveFolder.isEmpty()) {
                m_database->setArchiveFolder(podcast.id, QFileInfo(*finalTarget).dir().dirName());
            }
        }
    }
    markFoldersChanged(e.podcastId);
    emit episodeChanged(int(e.id));
    // (398, Opus review) The worker removes the source after this answer: the
    // new path must be on disk first (WAL with synchronous=NORMAL keeps the
    // last commits only in the log; a power loss would lose them)
    {
        QSqlQuery q(m_database->handle());
        q.exec(QStringLiteral("PRAGMA wal_checkpoint(FULL)"));
    }
    // (401b, Opus review) A card rename's hold ends with an accepted commit;
    // a refused one is released by the worker once the old name is back
    if (item.cardRename && m_moveHeld == item.episodeId) {
        m_moveHeld = 0;
    }
    return DownloadMover::Accept;
}

void AppCore::onMoveFinished(const MoveSummary &s)
{
    m_downloads->setMoveState(QSet<qint64>(), QSet<QString>());
    m_moveHeld = 0;
    MoveSummary summary = s;
    summary.skipped += m_moveSkippedAtStart;
    m_moveSkippedAtStart = 0;
    // (11) Playlist and cover once at the end, the emptied folders go.
    // (401c, test 4.356: 1974 ms for 10 podcasts blocked the page after the
    // move) The banner comes first; the podcasts follow one per event loop
    // pass (onMoveTail), so the page stays usable in between. On exit
    // everything is done here, as before.
    for (int i = 0; i < summary.podcasts.size(); ++i) {
        if (!m_tailPodcasts.contains(summary.podcasts.at(i))) {
            m_tailPodcasts.append(summary.podcasts.at(i));
        }
    }
    m_tailPhoneFolders += summary.phoneFolders.toSet();
    m_tailCardFolders += summary.cardFolders;
    if (summary.stop == MoveSummary::Exit) {
        flushMoveTail();
    } else {
        m_moveTailTimer->start();
    }
    const QString target = m_moveTargets.size() == 1 ? m_moveTargets.first() : QString();
    const int left = summary.notMoved + summary.failed;
    QString text;
    if (summary.stop == MoveSummary::CardRemoved) {
        text = tr("Card removed: %1 moved, %2 not moved").arg(summary.moved).arg(summary.total - summary.moved);
    } else if (summary.stop == MoveSummary::NoSpace) {
        text = tr("Not enough space: %1 moved, %2 not moved").arg(summary.moved).arg(summary.total - summary.moved);
    } else if (summary.stop == MoveSummary::User || summary.stop == MoveSummary::Unsubscribed) {
        text = tr("Stopped: %1 moved, %2 not moved").arg(summary.moved).arg(summary.total - summary.moved);
    } else if (summary.moved == 0 && summary.skipped > 0 && summary.failed == 0 && summary.notMoved == 0) {
        text = tr("Nothing moved (%n playing)", "", summary.skipped);
    } else if (summary.failed > 0) {
        text = tr("%1 moved, %n failed (original kept)", "", summary.failed).arg(summary.moved);
    } else if (summary.oldKept > 0) {
        text = tr("%1 moved; %n old copies could not be removed", "", summary.oldKept).arg(summary.moved);
    } else if (summary.notMoved > 0) {
        text = tr("%1 moved, %2 not moved").arg(summary.moved).arg(left + summary.skipped);
    } else if (summary.skipped > 0) {
        text = tr("%1 moved, %n skipped (playing)", "", summary.skipped).arg(summary.moved);
    } else if (m_clearJob) {
        // (453) kept files and videos went elsewhere: no single place to name
        text = tr("%n downloads moved", "", summary.moved);
    } else if (target == QLatin1String("card")) {
        // (401b) The folder named (also a move within the card)
        text = tr("Moved %n downloads to %1 on the memory card", "", summary.moved).arg(CardFolder::relative());
    } else if (target == QLatin1String("music")) {
        text = tr("Moved %n downloads to the Music folder", "", summary.moved);
    } else if (target == QLatin1String("phone")) {
        text = tr("Moved %n downloads to the phone", "", summary.moved);
    } else {
        text = tr("%n downloads moved", "", summary.moved);
    }
    if (m_moveImport) {
        // (419) gPodder files: "taken over", not "moved" (a copy leaves the original)
        if (summary.stop == MoveSummary::None && summary.failed == 0 && summary.notMoved == 0) {
            text = tr("%n gPodder downloads taken over", "", summary.moved);
        } else if (summary.stop == MoveSummary::None) {
            text = tr("%1 gPodder downloads taken over, %2 not").arg(summary.moved).arg(left + summary.skipped);
        }
    }
    qInfo("Move: done - %d of %d moved, %d skipped, %d failed, %d not moved, %d old copies kept (stop %d)",
          summary.moved, summary.total, summary.skipped, summary.failed, summary.notMoved, summary.oldKept,
          summary.stop);
    m_moveTargets.clear();
    if (summary.moved > 0) {
        m_database->setSetting(QStringLiteral("move.backupAt"), QString());     // (471) it knows the old places
    }
    const bool wasImport = m_moveImport;
    m_moveImport = false;
    emit moveStatusChanged();
    emit dataChanged();
    emit downloadsChanged();
    if (wasImport && summary.stop != MoveSummary::Exit) {
        QTimer::singleShot(0, this, &AppCore::keepImported);    // (419) "keep" of gPodder, one per pass
    } else if (wasImport) {
        m_importKeep.clear();
    }
    if (summary.stop != MoveSummary::Exit) {
        emit moveFinished(text, summary.podcasts.isEmpty() ? 0 : int(summary.podcasts.first()));
        // (401c, Thomas 27 Nov) Which episode stayed: a second line, which
        // also keeps the banner up longer
        if (summary.skipped > 0 && !m_moveSkippedTitle.isEmpty()) {
            emitMessage(tr("\"%1\" is in the player and was not moved").arg(m_moveSkippedTitle));
        }
    }
    m_moveSkippedTitle.clear();
    if (summary.stop != MoveSummary::Exit) {
        QTimer::singleShot(0, this, &AppCore::catchUpLater);        // (465)
        QTimer::singleShot(0, this, &AppCore::rekeepPending);       // (488) kept now the move let go
    }
    if (m_clearJob) {
        // (452) "Card empty" only from a recount, never from the summary of the job
        m_clearJob = false;
        if (summary.stop != MoveSummary::Exit) {
            const int remaining = cardEntryCount();
            // An old copy that could not be removed (card pulled) is not in the database any more
            if (remaining == 0 && summary.oldKept == 0) {
                const bool forgot = m_clearForget && !m_clearCardId.isEmpty() && forgetCard(m_clearCardId);
                // (453, review W6) A backup of the state before the move would point to the card again
                requestBackup(BackupRequest());
                const QString marker = backupDirectory() + QStringLiteral("/card-cleared.txt");
                QFile file(marker);
                if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    file.write(QByteArray::number(Database::now()));
                }
                emit settingsChanged();
                emitMessage(forgot ? tr("The memory card is empty and forgotten – you can format or replace it now")
                                   : m_clearForget ? tr("The memory card is empty, but it could not be forgotten")
                                                   : tr("There are no Sailcast files on the memory card any more"));
            } else {
                emitMessage(tr("%n files are still on the memory card", "", remaining));
            }
        }
        m_clearForget = false;
        m_clearCardId.clear();
    }
}

// (401c) All of it at once: on exit and when the app closes with steps pending
// (review: the closing would have dropped the queue)
void AppCore::flushMoveTail()
{
    m_moveTailTimer->stop();
    while (!m_tailPodcasts.isEmpty()) {
        m_folderExtras->update(m_tailPodcasts.takeFirst());
    }
    removeEmptyFolders(m_tailPhoneFolders);
    if (m_mover) {
        m_mover->removeEmptyCardFolders(m_tailCardFolders);
    }
    m_tailPhoneFolders.clear();
    m_tailCardFolders.clear();
    m_tailMs = 0;
    m_tailCount = 0;
}

// (401c) The work after a move, one podcast per call: the folder timer ("what
// the move left") and the emptied folders wait until the last one
void AppCore::onMoveTail()
{
    if (m_mover && m_mover->isRunning()) {
        return;     // the next move's end starts this again
    }
    if (!m_tailPodcasts.isEmpty()) {
        QElapsedTimer clock;
        clock.start();
        m_folderExtras->update(m_tailPodcasts.takeFirst());
        m_tailMs += clock.elapsed();
        ++m_tailCount;
        m_moveTailTimer->start();
        return;
    }
    QElapsedTimer clock;
    clock.start();
    removeEmptyFolders(m_tailPhoneFolders);
    if (m_mover) {
        m_mover->removeEmptyCardFolders(m_tailCardFolders);
    }
    m_tailPhoneFolders.clear();
    m_tailCardFolders.clear();
    if (m_timing) {
        qWarning("TIMING move end: playlist and cover of %d podcasts %lld ms (in steps), empty folders %lld ms",
                 m_tailCount, (long long)m_tailMs, (long long)clock.elapsed());
    }
    m_tailMs = 0;
    m_tailCount = 0;
    // (401b) What the folder timer left for the end of the move
    if (m_foldersAfterMove) {
        m_foldersAfterMove = false;
        if (!m_metadataTimer->isActive()) {
            m_metadataTimer->start();
        }
    }
}

// One download of "Keep downloads …" and "Keep several …": marked where it lies, or moved.
// Kept: true, "folder" is where it is. False without "error": nothing to do (kept already,
// or the episode in the player, whose file would have to move: "inPlayer"). saveKeptByHand() by
// the caller
bool AppCore::keepRow(const EpisodeRow &e, QString *folder, QSet<QString> *movedFrom, QString *error,
                      bool *inPlayer)
{
    if (!e.downloaded || isKept(e)) {
        return false;
    }
    if (m_downloads->isCardPath(e.downloadPath)) {
        // (392) On the memory card: only marked as kept
        markCardKept(e);
        *folder = QFileInfo(e.downloadPath).absolutePath();
    } else if (isInside(e.downloadPath, mediaRootFor(e))) {
        // (209) Already in Music: only marked as kept (245: or Videos)
        m_database->setArchiveFile(e.id, QFileInfo(e.downloadPath).fileName());
        setKeptByHand(e.id, true, false);   // (398b) written after the loop
        *folder = QFileInfo(e.downloadPath).absolutePath();
    } else {
        // (398b, review) The episode in the player keeps its file (moving it
        // would break the playing); the others go on
        if (e.id == m_currentEpisode) {
            *inPlayer = true;
            return false;
        }
        const QString path = m_archiver->keepEpisode(e.id, error);
        if (path.isEmpty()) {
            return false;
        }
        setKeptByHand(e.id, true, false);   // (398b)
        movedFrom->insert(QFileInfo(e.downloadPath).absolutePath());
        *folder = QFileInfo(path).absolutePath();
    }
    setRekeep(e.id, false);   // (488)
    emit episodeChanged(int(e.id));
    return true;
}

void AppCore::keepFinished(const QSet<qint64> &podcasts, int saved, const QString &folder,
                           const QSet<QString> &movedFrom, const QString &error, int failed,
                           bool inPlayer)
{
    saveKeptByHand();
    // (366) All downloads moved to the archive: the old folder, now empty, goes
    removeEmptyFolders(movedFrom);
    if (saved > 0) {
        foreach (qint64 podcastId, podcasts) {
            markFoldersChanged(podcastId);    // (375)
        }
        emit dataChanged();
    }
    // (489, review) What could not be kept is always said, also beside what was
    QString problem;
    if (error == DownloadManager::cardMissingError()) {     // (review 380)
        problem = tr("Memory card not available – the episode was not saved");
    } else if (failed == 1) {
        problem = tr("Cannot save the episode: %1").arg(error);
    } else if (failed > 1) {
        problem = tr("%n episodes could not be saved: %1", "", failed).arg(error);
    }
    if (saved > 0) {
        const QString done = tr("%n episodes kept in %1", "", saved).arg(folder);
        emitMessage(problem.isEmpty() ? done : done + QStringLiteral(" · ") + problem);
    } else if (!problem.isEmpty()) {
        emitMessage(problem);
    } else if (inPlayer) {
        emitMessage(tr("Not while this episode is loaded in the player – save it afterwards"));
    } else {
        emitMessage(tr("All downloads are already kept"));
    }
}

int AppCore::keepPodcastDownloads(int podcastId)
{
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    int saved = 0;
    int failed = 0;
    bool inPlayer = false;
    QString folder;
    QString error;
    QSet<QString> movedFrom;
    // (489, review) One file that cannot be moved does not stop the others; a card that is not
    // there does
    for (int i = 0; i < episodes.size() && error != DownloadManager::cardMissingError(); ++i) {
        QString one;
        saved += keepRow(episodes.at(i), &folder, &movedFrom, &one, &inPlayer) ? 1 : 0;
        if (!one.isEmpty()) {
            ++failed;
            error = one;
        }
    }
    QSet<qint64> podcasts;
    podcasts.insert(podcastId);
    keepFinished(podcasts, saved, folder, movedFrom, error, failed, inPlayer);
    return saved;
}

// (489) "Keep several …" on the Downloads page, in portions (runBulk), as keepPodcastDownloads
void AppCore::keepEpisodes(const QVariantList &episodeIds)
{
    if (m_restoring || episodeIds.isEmpty()) {
        return;
    }
    struct Work {
        int saved = 0;
        int failed = 0;
        bool inPlayer = false;
        QString folder, error;
        QSet<QString> movedFrom;
        QSet<qint64> podcasts;
    };
    const std::shared_ptr<Work> work(new Work);
    BulkJob job;
    job.title = tr("Keeping downloads …");
    for (const QVariant &v : episodeIds) {
        job.ids.append(v.toLongLong());
    }
    job.step = [this, work](qint64 id) {
        if (work->error == DownloadManager::cardMissingError()) {
            return;
        }
        const EpisodeRow e = m_database->episode(id);
        QString error;
        if (keepRow(e, &work->folder, &work->movedFrom, &error, &work->inPlayer)) {
            ++work->saved;
            work->podcasts.insert(e.podcastId);
        }
        if (!error.isEmpty()) {
            ++work->failed;
            work->error = error;
        }
    };
    job.finish = [this, work]() {
        qInfo("Keep: %d of the selected downloads kept", work->saved);
        keepFinished(work->podcasts, work->saved, work->folder, work->movedFrom, work->error,
                     work->failed, work->inPlayer);
    };
    runBulk(job);
}

// (489) "Stop keeping several …" and "Also delete the downloads": the marks go (the files stay),
// then, with "alsoDelete", those downloads are deleted as with "Delete several"
void AppCore::stopKeepingEpisodes(const QVariantList &episodeIds, bool alsoDelete)
{
    if (m_restoring || episodeIds.isEmpty()) {
        return;
    }
    struct Work {
        QVariantList done;
        QSet<qint64> podcasts;
    };
    const std::shared_ptr<Work> work(new Work);
    BulkJob job;
    job.title = tr("Stopping keeping …");
    for (const QVariant &v : episodeIds) {
        job.ids.append(v.toLongLong());
    }
    job.step = [this, work](qint64 id) {
        const EpisodeRow e = m_database->episode(id);
        if (stopKeepingRow(e)) {
            work->done.append(int(id));
            work->podcasts.insert(e.podcastId);
        }
    };
    job.finish = [this, work, alsoDelete]() {
        saveKeptByHand();
        if (work->done.isEmpty()) {
            return;
        }
        qInfo("Keep: %d downloads are normal downloads again%s", work->done.size(), alsoDelete ? ", deleting them" : "");
        foreach (qint64 podcastId, work->podcasts) {
            markFoldersChanged(podcastId);
        }
        emit dataChanged();
        if (alsoDelete) {
            startDeleteDownloads(work->done, std::function<void()>());
        } else {
            emitMessage(tr("%n downloads no longer kept", "", work->done.size()));
        }
    };
    runBulk(job);
}

QVariantList AppCore::keptEpisodeIds(int podcastId) const
{
    QVariantList ids;
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    for (const EpisodeRow &e : episodes) {
        if (canStopKeepingRow(e)) {
            ids.append(int(e.id));
        }
    }
    return ids;
}

QVariantList AppCore::stoppableEpisodeIds(const QVariantList &episodeIds) const
{
    QVariantList ids;
    for (const QVariant &v : episodeIds) {
        if (canStopKeeping(v.toInt())) {
            ids.append(v.toInt());
        }
    }
    return ids;
}

// (490) As the steps of deleteDownloads and keepEpisodes
QVariantList AppCore::deletableEpisodeIds(const QVariantList &episodeIds) const
{
    QVariantList ids;
    for (const QVariant &v : episodeIds) {
        const EpisodeRow e = m_database->episode(v.toLongLong());
        if (e.downloaded && !staysOnDelete(e) && e.id != m_currentEpisode && !(m_moveHeld > 0 && e.id == m_moveHeld)
                && !(m_downloads->isCardPath(e.downloadPath) && m_downloads->storageMissing(e.downloadPath))) {
            ids.append(int(e.id));
        }
    }
    return ids;
}

QVariantList AppCore::keepableEpisodeIds(const QVariantList &episodeIds) const
{
    QVariantList ids;
    for (const QVariant &v : episodeIds) {
        const EpisodeRow e = m_database->episode(v.toLongLong());
        // The episode in the player: only when its file stays where it is
        if (e.downloaded && !isKept(e) && !(e.id == m_currentEpisode && keepMovesFile(int(e.id)))) {
            ids.append(int(e.id));
        }
    }
    return ids;
}

int AppCore::queueDownloaded()
{
    QList<EpisodeRow> episodes = m_database->episodes(-1, -1, Database::Downloaded);
    std::sort(episodes.begin(), episodes.end(), [](const EpisodeRow &a, const EpisodeRow &b) {
        return a.published < b.published;
    });
    int added = 0;
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        if (e.played || m_queue.contains(int(e.id)) || e.id == m_currentEpisode) {
            continue;
        }
        queueAddImpl(int(e.id), false, true, false);   // (288) sorted in with "Sorted: keep" like the other bulk paths
        ++added;
    }
    emitMessage(added > 0 ? tr("%n episodes added to the playlist", "", added)
                          : tr("No unplayed downloads outside the playlist"));
    return added;
}

QString AppCore::downloadPath(int episodeId)
{
    // (374) The file to share: checked right now, a gone one is no download
    // any more (➕ and "Download" load it again)
    if (!verifyDownload(episodeId)) {
        return QString();
    }
    return m_database->episode(episodeId).downloadPath;
}

bool AppCore::keepMovesFile(int episodeId) const
{
    // (390) As keepEpisode(): a file already in the media folder is only
    // marked; anything else is moved (the player must let go of it first)
    const EpisodeRow e = m_database->episode(episodeId);
    return e.id && e.downloaded && !isInside(e.downloadPath, mediaRootFor(e))
            && !m_downloads->isCardPath(e.downloadPath);    // (392) on the card: only marked
}

bool AppCore::cardTrouble(int episodeId) const
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !e.downloaded || !m_downloads->isCardPath(e.downloadPath)) {
        return false;
    }
    // (390, SD step 5, rules 4 and 6) Not there now. (Review: a time window
    // after "changed" was wrong - the signal also comes on every return to
    // the app; the player asks again 4 s after an error instead.)
    return m_downloads->storageMissing(e.downloadPath);
}

// (478) The file an episode is played from: its download, or a file of the user; empty = streamed
QString AppCore::filePathOf(const EpisodeRow &e)
{
    return e.downloaded ? e.downloadPath : LocalFolders::toPath(e.url);
}

bool AppCore::cardMissingForRow(const EpisodeRow &e) const
{
    // As in episode(): the card state of the last scan, never a stat; before
    // the first scan the state is unknown, not "missing"
    return e.id && e.downloaded && m_downloads->isCardPath(e.downloadPath) && m_cards->firstScanDone()
            && (m_downloads->storageMissing(e.downloadPath) || m_downloads->cardEntryMissing(e.id));
}

bool AppCore::cardMissingFor(int episodeId) const
{
    const EpisodeRow e = m_database->episode(episodeId);
    const QString path = filePathOf(e);
    return e.id && !path.isEmpty() && m_downloads->isCardPath(path) && m_downloads->storageMissing(path);
}

bool AppCore::verifyDownload(int episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !e.downloaded) {
        return false;
    }
    // (377) A path on a card: the answer comes from the last scan, nothing
    // is read from the card here. Card there: trusted (the worker removes
    // entries whose file is gone); not there or not sure: not playable now,
    // the entry stays
    if (m_downloads->isCardPath(e.downloadPath)) {
        if (m_downloads->storageMissing(e.downloadPath)) {
            return false;
        }
        m_downloads->verifyCardEntries();
        return true;
    }
    if (QFileInfo::exists(e.downloadPath)) {
        return true;
    }
    // On a card that is out the download stays noted, the file is back with
    // it; a running download is not touched
    if (m_downloads->storageMissing(e.downloadPath) || m_downloads->isActive(episodeId)
            || m_downloadProgress.contains(episodeId)) {
        return false;
    }
    if (m_database->clearDownload(episodeId)) {
        qInfo("Downloads: the file of \"%s\" is not there any more - entry removed", qPrintable(e.title));
        markFoldersChanged(e.podcastId);    // (375)
        emit episodeChanged(episodeId);
        emit dataChanged();
    }
    return false;
}

int AppCore::reconcileDownloads()
{
    return m_downloads->reconcile(0, true);     // signals: entriesCleared
}

ParsedAlternate AppCore::videoAlternate(const EpisodeRow &e) const
{
    ParsedAlternate best;
    if (m_database->setting(QStringLiteral("podcast.%1.version").arg(e.podcastId)) != QLatin1String("video")) {
        return best;
    }
    const QList<ParsedAlternate> list = m_database->alternates(e.id);
    for (int i = 0; i < list.size(); ++i) {
        const ParsedAlternate &a = list.at(i);
        const QString type = a.mimeType.toLower();
        if (!type.startsWith(QLatin1String("video/")) && !type.contains(QLatin1String("mpegurl"))) {
            continue;
        }
        // The default one, else the first; up to 1080 lines preferred
        if (best.url.isEmpty() || (a.isDefault && !best.isDefault)
                || (best.height > 1080 && a.height > 0 && a.height <= 1080)) {
            best = a;
        }
    }
    return best;
}

bool AppCore::podcastHasVideoVersion(int podcastId) const
{
    return m_database->hasVideoAlternates(podcastId);
}

void AppCore::logListening(int episodeId, int seconds, int mediaSeconds)
{
    // A stretch is at most a few minutes (the player sends every 30 s);
    // (245) the episode time at most 4x the wall clock
    if (seconds > 0 && seconds <= 3600) {
        m_database->addListening(episodeId, seconds, qBound(0, mediaSeconds, 4 * seconds));
    }
}

QString AppCore::mimeType(int episodeId) const
{
    // (244) Playing the video version: its type (HLS counts as video)
    const ParsedAlternate alt = videoAlternate(m_database->episode(episodeId));
    if (!alt.url.isEmpty()) {
        return alt.mimeType.toLower().startsWith(QLatin1String("video/"))
                ? alt.mimeType : QStringLiteral("video/x-mpegurl");
    }
    const QString type = m_database->episode(episodeId).mimeType;
    return type.isEmpty() ? QStringLiteral("audio/mpeg") : type;
}

bool AppCore::isDownloading(int episodeId) const
{
    return m_downloadProgress.contains(episodeId) || m_downloads->pendingIds().contains(episodeId);
}

qreal AppCore::downloadProgress(int episodeId) const
{
    return m_downloadProgress.value(episodeId, 0.0);
}

QVariantList AppCore::activeDownloads() const
{
    QVariantList list;
    const QList<qint64> ids = m_downloads->pendingIds();
    for (int i = 0; i < ids.size(); ++i) {
        const EpisodeRow e = m_database->episode(ids.at(i));
        if (!e.id) {
            continue;
        }
        QVariantMap map;
        map.insert(QStringLiteral("episodeId"), int(e.id));
        map.insert(QStringLiteral("title"), e.title);
        map.insert(QStringLiteral("podcastTitle"), e.podcastTitle);
        map.insert(QStringLiteral("imageUrl"), e.displayImageUrl);
        map.insert(QStringLiteral("progress"), m_downloadProgress.value(int(e.id), 0.0));
        map.insert(QStringLiteral("running"), m_downloads->isActive(e.id));
        map.insert(QStringLiteral("noWifi"), m_downloads->waitsForHold(e.id));
        list.append(map);
    }
    return list;
}

int AppCore::downloadedCount() const
{
    return m_database->downloadedCount();
}

QVariantMap AppCore::downloadStats() const
{
    // (398b, test 4.344 B9) Settings -> Downloads blocked ~1 s when it opened:
    // measured in parts (debug.timing)
    QElapsedTimer statsClock;
    statsClock.start();
    int count = 0;
    qint64 bytes = 0;
    int played = 0;
    qint64 playedBytes = 0;
    int cardPlayed = 0;
    qint64 cardPlayedBytes = 0;
    // (217) Of them in the Music folder (download location or kept)
    int music = 0;
    int videos = 0;     // (397) part of music
    qint64 musicBytes = 0;
    const QString root = archiveRoot();
    // (275) Of them the archived ones (own section on the Downloads page)
    qint64 archivedBytes = 0;
    QHash<qint64, bool> podcastArchived;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    int onCard = 0;
    qint64 cardBytes = 0;
    for (int i = 0; i < downloads.size(); ++i) {
        // (388, SD step 4) A file on a memory card is never asked here (GUI
        // thread): the worker's last look gives the size, the size from the
        // feed until it has looked; the entry counts as long as it is kept
        if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
            const qint64 known = m_downloads->cardFileSize(downloads.at(i).id);
            ++count;
            ++onCard;
            const qint64 size = known >= 0 ? known : qMax<qint64>(0, downloads.at(i).fileSize);
            bytes += size;
            cardBytes += size;
            continue;
        }
        const QFileInfo info(downloads.at(i).downloadPath);
        if (info.exists()) {
            ++count;
            bytes += info.size();
            if (!podcastArchived.contains(downloads.at(i).podcastId)) {
                podcastArchived.insert(downloads.at(i).podcastId, m_database->podcast(downloads.at(i).podcastId).archived);
            }
            if (podcastArchived.value(downloads.at(i).podcastId) || isKept(downloads.at(i))) {    // (448)
                archivedBytes += info.size();
            }
            // (245) The Videos folder counts with Music (both shared folders)
            // (416) Music root and an archive folder on the phone
            const bool inVideos = isInside(downloads.at(i).downloadPath, videoRoot());
            if (inMusicPlace(downloads.at(i).downloadPath, root)) {
                ++music;
                musicBytes += info.size();
                // (397) Of them in the Videos folder (the settings line names it then)
                if (inVideos) {
                    ++videos;
                }
            }
        }
    }
    const qint64 filesMs = statsClock.restart();
    // (190) Played ones: what "Delete played downloads" would free - (274)
    // counted by the cleanup itself (dry run), so the tile and the button
    // agree: kept files, "never" podcasts and archived ones are not counted
    {
        const CleanupResult freeable = m_downloads->cleanup(0, archiveRoot(), m_currentEpisode, podcastCleanupDays(), true, true);
        played = freeable.files;
        playedBytes = freeable.bytes;
        cardPlayed = freeable.cardFiles;
        cardPlayedBytes = freeable.cardBytes;
    }
    QVariantMap map;
    map.insert(QStringLiteral("onCard"), onCard);
    map.insert(QStringLiteral("cardBytes"), double(cardBytes));
    map.insert(QStringLiteral("cardPlayed"), cardPlayed);
    map.insert(QStringLiteral("cardPlayedBytes"), double(cardPlayedBytes));
    map.insert(QStringLiteral("count"), count);
    map.insert(QStringLiteral("bytes"), double(bytes));
    map.insert(QStringLiteral("played"), played);
    map.insert(QStringLiteral("playedBytes"), double(playedBytes));
    map.insert(QStringLiteral("archivedBytes"), double(archivedBytes));
    map.insert(QStringLiteral("music"), music);
    map.insert(QStringLiteral("musicBytes"), double(musicBytes));
    map.insert(QStringLiteral("videos"), videos);
    // (190) Free space where the downloads go
    QStorageInfo storage(m_downloads->downloadDirectory());
    map.insert(QStringLiteral("free"), storage.isValid() ? double(storage.bytesAvailable()) : -1.0);
    map.insert(QStringLiteral("reserve"), double(DownloadManager::reserveBytes()));
    // (393) The memory card's tile: state and free space from the card scan
    // (no access to the card here); "none" = no card known, no line
    {
        const QVariantMap card = cardStateMap();
        const QString state = card.value(QStringLiteral("state")).toString();
        // Only a card chosen before counts as known (one just inserted, with
        // nothing chosen yet, has no line)
        const bool known = card.value(QStringLiteral("chosen")).toBool() && state != QLatin1String("none");
        map.insert(QStringLiteral("cardState"), known ? state : QStringLiteral("none"));
        map.insert(QStringLiteral("cardFree"), card.value(QStringLiteral("bytesFree")).toDouble());
    }
    if (m_timing) {
        qWarning("TIMING downloadStats: %d downloads, files %lld ms, cleanup dry run and the rest %lld ms",
                 downloads.size(), (long long)filesMs, (long long)statsClock.elapsed());
    }
    return map;
}

QVariantMap AppCore::queueStats(int excludeId, int listId) const
{
    // (190) The playlist page tiles: episodes, time left, downloaded;
    // (246) the episode playing left out - the page adds it with its live
    // position
    const QList<EpisodeRow> rows = m_database->episodes(-1, -1, Database::Queue, false, QString(), 0, listId);
    int count = 0;
    qint64 seconds = 0;
    int downloaded = 0;
    const QSet<int> loadingNow = loadingIds();
    const QSet<int> batch = m_listDownloads.value(listId);
    int missing = 0;
    int loading = 0;
    int batchLoading = 0;
    int batchDone = 0;
    for (const EpisodeRow &e : rows) {
        const bool inBatch = batch.contains(int(e.id));
        if (e.downloaded) {
            batchDone += inBatch ? 1 : 0;
        } else if (loadingNow.contains(int(e.id))) {
            ++loading;
            batchLoading += inBatch ? 1 : 0;
        } else if (!e.url.isEmpty()) {
            ++missing;
        }
        if (e.id == excludeId) {
            continue;
        }
        ++count;
        seconds += qMax(0, e.remaining());
        if (e.downloaded) {
            ++downloaded;
        }
    }
    QVariantMap map;
    map.insert(QStringLiteral("count"), count);
    map.insert(QStringLiteral("seconds"), double(seconds));
    map.insert(QStringLiteral("downloaded"), downloaded);
    map.insert(QStringLiteral("missing"), missing);
    map.insert(QStringLiteral("loading"), loading);
    map.insert(QStringLiteral("batchDone"), batchDone);
    map.insert(QStringLiteral("batchTotal"), batchLoading > 0 ? batchDone + batchLoading : 0);
    return map;
}

QHash<qint64, int> AppCore::podcastCleanupDays() const
{
    QHash<qint64, int> result;
    const QHash<qint64, QString> values = m_database->podcastSettings(QStringLiteral("cleanupDays"));
    for (QHash<qint64, QString>::const_iterator it = values.constBegin(); it != values.constEnd(); ++it) {
        bool ok = false;
        const int days = it.value().toInt(&ok);
        if (ok) {
            result.insert(it.key(), days < 0 ? -1 : days);
        }
    }
    return result;
}

int AppCore::cleanupDownloads(int days)
{
    // days >= 0: asked for by the user ("Delete played downloads" = 0) -
    // every podcast except those set to "never" (117); -1: the settings
    const bool all = days >= 0;
    if (relinkPending()) {
        emitMessage(tr("The files are still being looked for after the restore"));     // (464)
        return 0;
    }
    if (!all) {
        bool ok = false;
        days = m_database->setting(QStringLiteral("cleanup.days"), QStringLiteral("7")).toInt(&ok);
        if (!ok) {
            days = -1;
        }
    }
    const CleanupResult r = m_downloads->cleanup(days, archiveRoot(), m_currentEpisode, podcastCleanupDays(), all);
    if (r.files > 0) {
        markFoldersChanged(0);    // (375)
    }
    // (422) The folders of what went (also on a card); (424) always, this is the user's button:
    // folders left by earlier deletions go too
    scanEmptyFolders(true);
    emit dataChanged();
    // (274) Say what stayed and why when the user asked and something stayed
    // (Thomas 7 Nov: "0 downloads deleted" with nine played ones listed)
    QStringList why;
    if (all && r.keptNever > 0) {
        why << tr("podcast set to \"Never\"");
    }
    if (all && r.keptArchived > 0) {
        why << tr("ended podcast");
    }
    if (all && r.keptInMusic > 0) {
        why << tr("kept");
    }
    // (391, 4.336) The rest of the reasons
    if (all && r.keptCardMissing > 0) {
        why << tr("memory card not available");
    }
    if (all && r.keptQueued > 0) {
        why << tr("in the playlist");
    }
    if (all && r.keptFavorite > 0) {
        why << tr("favorite");
    }
    if (all && r.keptPlaying > 0) {
        why << tr("playing now");
    }
    if (why.isEmpty()) {
        emitMessage(tr("%n downloads deleted", "", r.files));
    } else {
        const int kept = r.keptNever + r.keptArchived + r.keptInMusic + r.keptCardMissing + r.keptQueued + r.keptPlaying
                         + r.keptFavorite;
        emitMessage(tr("%n downloads deleted", "", r.files) + QStringLiteral(" · ") + tr("%n kept", "", kept)
                    + QStringLiteral(" (") + why.join(QStringLiteral(", ")) + QLatin1Char(')'));
    }
    return r.files;
}

// (398d, Thomas 26 Nov) "Right now" on the page "Automatic clean-up": every
// download in exactly one group (the order of the groups is the order of the
// checks, so the numbers add up): kept (also an archived podcast: the section
// "Kept and archived"), protected (player, playlist, memory card, podcast set
// to "never", clean-up off), not played yet, marked as played only (the
// automatic clean-up never takes it), played (deleted by the clean-up, with
// the time: now / within a day / within a week / later)
QVariantMap AppCore::cleanupOverview() const
{
    bool ok = false;
    int days = m_database->setting(QStringLiteral("cleanup.days"), QStringLiteral("7")).toInt(&ok);
    if (!ok) {
        days = -1;
    }
    QList<CleanupItem> items;
    m_downloads->cleanup(days, archiveRoot(), m_currentEpisode, podcastCleanupDays(), false, true, &items);
    QSet<qint64> archived;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (podcasts.at(i).archived) {
            archived.insert(podcasts.at(i).id);
        }
    }
    QHash<qint64, EpisodeRow> rows;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        rows.insert(downloads.at(i).id, downloads.at(i));
    }
    const qint64 now = Database::now();
    int kept = 0, prot = 0, unplayed = 0, marked = 0, played = 0;
    int dueNow = 0, dueDay = 0, dueWeek = 0, dueLater = 0;
    qint64 playedBytes = 0;
    for (int i = 0; i < items.size(); ++i) {
        const CleanupItem &item = items.at(i);
        const EpisodeRow e = rows.value(item.episodeId);
        if (!e.id) {
            continue;
        }
        if (archived.contains(e.podcastId) || isKept(e)) {
            ++kept;
            continue;
        }
        switch (item.reason) {
        case CleanupItem::Unplayed:
            ++unplayed;
            break;
        case CleanupItem::MarkedOnly:
            ++marked;
            break;
        case CleanupItem::Delete:
            ++played;
            playedBytes += item.bytes;
            if (item.dueAt <= now) {
                ++dueNow;
            } else if (item.dueAt <= now + 86400) {
                ++dueDay;
            } else if (item.dueAt <= now + 7 * 86400) {
                ++dueWeek;
            } else {
                ++dueLater;
            }
            break;
        default:        // player, playlist, card, "never", clean-up off, kept
            ++prot;
            break;
        }
    }
    QVariantMap map;
    map.insert(QStringLiteral("total"), kept + prot + unplayed + marked + played);
    map.insert(QStringLiteral("kept"), kept);
    map.insert(QStringLiteral("protected"), prot);
    map.insert(QStringLiteral("unplayed"), unplayed);
    map.insert(QStringLiteral("marked"), marked);
    map.insert(QStringLiteral("played"), played);
    map.insert(QStringLiteral("playedBytes"), double(playedBytes));
    map.insert(QStringLiteral("dueNow"), dueNow);
    map.insert(QStringLiteral("dueDay"), dueDay);
    map.insert(QStringLiteral("dueWeek"), dueWeek);
    map.insert(QStringLiteral("dueLater"), dueLater);
    // (398d review) A podcast with its own days is cleaned up also when the global setting is "never"
    bool anyOn = days >= 0;
    const QHash<qint64, int> ownDays = podcastCleanupDays();
    for (QHash<qint64, int>::const_iterator it = ownDays.constBegin(); it != ownDays.constEnd(); ++it) {
        anyOn = anyOn || it.value() >= 0;
    }
    map.insert(QStringLiteral("cleanupOn"), anyOn);
    return map;
}

// (398d) One download: "kind" = kept, archived, delete (dueAt: seconds since
// 1970; <= now: at the next clean-up), marked, unplayed, never, off, queued,
// playing, card. Empty when the episode is not downloaded.
QVariantMap AppCore::deletionInfo(int episodeId) const
{
    QVariantMap map;
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !e.downloaded) {
        return map;
    }
    if (isKept(e)) {
        map.insert(QStringLiteral("kind"), QStringLiteral("kept"));
        return map;
    }
    if (m_database->podcast(e.podcastId).archived) {
        map.insert(QStringLiteral("kind"), QStringLiteral("archived"));
        return map;
    }
    bool ok = false;
    int days = m_database->setting(QStringLiteral("cleanup.days"), QStringLiteral("7")).toInt(&ok);
    if (!ok) {
        days = -1;
    }
    QList<CleanupItem> items;
    m_downloads->cleanup(days, archiveRoot(), m_currentEpisode, podcastCleanupDays(), false, true, &items, e.id);
    if (items.isEmpty()) {
        return map;
    }
    static const char *const kinds[] = { "", "delete", "marked", "unplayed", "kept", "archived",
                                         "never", "off", "queued", "playing", "card", "favorite" };
    const CleanupItem &item = items.first();
    if (item.reason < 1 || item.reason > 11) {
        return map;
    }
    map.insert(QStringLiteral("kind"), QString::fromLatin1(kinds[item.reason]));
    if (item.reason == CleanupItem::Delete) {
        map.insert(QStringLiteral("dueAt"), double(item.dueAt));
    }
    return map;
}

// (320, code review) Episodes were marked as played or states came from the
// sync: the player may hold one of them (see PlayerController)
void AppCore::afterMarkedPlayed()
{
    afterPlayed();
    emit listenStateChanged();
}

void AppCore::afterPlayed()
{
    // Played episodes leave the playlist (475: and the lists)
    const QList<qint64> queue = m_database->queuedIds();
    bool queueChangedHere = false;
    QSet<int> pending = pendingPlaylistDownloads();
    const int pendingBefore = pending.size();
    for (int i = 0; i < queue.size(); ++i) {
        if (m_database->episode(queue.at(i)).played) {
            m_database->queueRemove(queue.at(i));
            // (337, review 16 Nov) Out of the playlist = off the waiting list
            // (else the catch-up loaded it after a later "without downloading")
            pending.remove(int(queue.at(i)));
            queueChangedHere = true;
        }
    }
    if (pending.size() != pendingBefore) {
        storePendingPlaylistDownloads(pending);
    }
    if (queueChangedHere) {
        reloadQueue();
        emit queueChanged();
    }
    cleanupRightAfterListening();
}

void AppCore::setCurrentEpisode(int episodeId)
{
    const int previous = m_currentEpisode;
    m_currentEpisode = episodeId;
    m_archiver->setCurrentEpisode(episodeId);
    if (previous > 0 && previous != episodeId && rekeepIds().contains(previous)) {
        QTimer::singleShot(0, this, &AppCore::rekeepPending);       // (464) its file may be moved now
    }
    // (189) Played again: the skip position has been used (or not wanted) -
    // (254) not here any more but when the new position is saved, see
    // recordPlayback(): clearing it as soon as the episode was loaded lost it
    // when nothing was saved afterwards (left again before it played, a
    // stream that did not start, the app closed with the episode only
    // restored) - the played episode then started from the beginning
    // (186) The episode playing is the first of the playlist: what the list
    // shows below "Now playing" is exactly what comes next
    // (475) The same in an own list; that list runs from now on
    if (episodeId > 0 && m_queue.contains(episodeId)) {
        rememberList(m_database->queueListOf(episodeId));
        currentFirst();
    } else if (episodeId > 0 && m_lastList > 0
               && (m_lastListEnded || m_database->queueIds(m_lastList).isEmpty())) {
        // (475) An episode from elsewhere after the list that ran was heard or emptied: the
        // playlist follows again
        rememberList(0);
    }
    // (183) An episode heard to the end keeps its file while it is in the
    // player; when the next one is loaded, "right after listening" deletes
    // it now (with the message) instead of at the next start
    if (previous > 0 && previous != episodeId) {
        const EpisodeRow e = m_database->episode(previous);
        if (e.id && e.played && e.downloaded) {
            if (m_cleanupHeld || m_removal.active) {    // (391) also during a removal
                m_cleanupDue = true;
            } else {
                cleanupRightAfterListening();
            }
        }
    }
}

void AppCore::holdCleanup(bool hold)
{
    m_cleanupHeld = hold;
    // (391) Safety: a hold that nobody releases (a cancelled dialog or countdown) ends after 10 minutes
    if (!m_holdTimer) {
        m_holdTimer = new QTimer(this);
        m_holdTimer->setSingleShot(true);
        connect(m_holdTimer, &QTimer::timeout, this, [this]() { holdCleanup(false); });
    }
    if (hold) {
        m_holdTimer->start(600000);
    } else {
        m_holdTimer->stop();
    }
    if (!hold && m_cleanupDue && !m_removal.active) {
        m_cleanupDue = false;
        cleanupRightAfterListening();
    }
}

void AppCore::noteSkipped(int episodeId, int seconds)
{
    if (episodeId > 0 && seconds > 0) {
        m_database->setSetting(QStringLiteral("episode.%1.skippedAt").arg(episodeId), QString::number(seconds));
    }
}

int AppCore::skippedAt(int episodeId) const
{
    return m_database->setting(QStringLiteral("episode.%1.skippedAt").arg(episodeId)).toInt();
}

void AppCore::clearSkipped(int episodeId)
{
    m_database->removeSettings(QStringLiteral("episode.%1.skippedAt").arg(episodeId));
}

void AppCore::noteHeard(int episodeId)
{
    if (episodeId <= 0) {
        return;
    }
    const QString key = QStringLiteral("player.recent");
    QStringList ids = m_database->setting(key).split(QLatin1Char(','), QString::SkipEmptyParts);
    const QString id = QString::number(episodeId);
    ids.removeAll(id);
    ids.prepend(id);
    while (ids.size() > 30) {
        // (189) Its skip position goes with it
        clearSkipped(ids.last().toInt());
        ids.removeLast();
    }
    m_database->setSetting(key, ids.join(QLatin1Char(',')));
    emit dataChanged();
}

void AppCore::cleanupRightAfterListening()
{
    // "Right after listening": delete their downloads now, not only at the
    // next start - never the file in the player
    // (also when only single podcasts are set to that, 117)
    if (relinkPending() || m_restoring || m_database->setting(QStringLiteral("restore.adopt")) == QLatin1String("1")) {
        return;     // (464) not before the files of a restore are linked
    }
    const QHash<qint64, int> own = podcastCleanupDays();
    bool ok = false;
    int days = m_database->setting(QStringLiteral("cleanup.days"), QStringLiteral("7")).toInt(&ok);
    if (!ok) {
        days = -1;
    }
    if (days == 0 || own.values().contains(0)) {
        const CleanupResult r = m_downloads->cleanup(days, archiveRoot(), m_currentEpisode, own);
        if (r.files > 0) {
            markFoldersChanged(0);    // (375)
            emit dataChanged();
            // (183) Say so - marking as played can delete downloads
            emitMessage(tr("%n played downloads deleted", "", r.files));
        }
    }
}

void AppCore::cleanupOnStart()
{
    if (relinkPending() || m_database->setting(QStringLiteral("restore.adopt")) == QLatin1String("1")) {
        return;     // (464) not before the files of a restore are linked
    }
    // "cleanup.days": -1 = never, 0 = right after listening, N = days
    bool ok = false;
    int days = m_database->setting(QStringLiteral("cleanup.days"), QStringLiteral("7")).toInt(&ok);
    if (!ok) {
        days = -1;
    }
    // Also with "never" globally: podcasts may have their own choice (117)
    const CleanupResult cleaned = m_downloads->cleanup(days, archiveRoot(), m_currentEpisode, podcastCleanupDays());
    if (cleaned.files > 0) {
        emit dataChanged();
        // (374, Thomas 19 Nov) Deleted without being asked: say so. The page is
        // not loaded yet at this point of the start - a little later
        const QString text = tr("%n played downloads deleted · %1 MB", "", cleaned.files)
                .arg(qMax<qint64>(1, (cleaned.bytes + 524288) / 1048576));
        QTimer::singleShot(4000, this, [this, text]() { emitMessage(text); });
    }
    // (209) Half downloads of failed attempts never tried again
    m_downloads->removeStaleParts(archiveRoot(), 1);   // (289) 1 day, was 7
    if (QDir::cleanPath(musicRoot()) != QDir::cleanPath(archiveRoot())) {
        m_downloads->removeStaleParts(musicRoot(), 1, true);     // (416)
    }
    m_downloads->removeStaleParts(videoRoot(), 1);
    // Listened to without subscribing (147): gone after 30 days without use
    // (not the player's episode, not with an episode in the playlist)
    const qint64 last = m_database->setting(QStringLiteral("player.last"), QStringLiteral("0")).toLongLong();
    const QList<qint64> stale = m_database->staleProvisional(30, last);
    for (int i = 0; i < stale.size(); ++i) {
        removeProvisional(stale.at(i));
    }
}

// (391, 4.336) Any active connection (Wi-Fi, mobile data, Ethernet); true while the
// bearer plugin has not told yet (right after the start), so nobody gets
// "No network connection" because the question came too early
bool AppCore::hasNetwork() const
{
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
    if (!m_networkConfig) {
        return true;
    }
    if (m_networkConfig->allConfigurations().isEmpty()) {
        return true;
    }
    return !m_networkConfig->allConfigurations(QNetworkConfiguration::Active).isEmpty();
#else
    return true;
#endif
}

bool AppCore::onWifi() const
{
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
    // Sailfish OS (Qt 5.6): the active connections of the bearer plugin
    const QList<QNetworkConfiguration> active
            = m_networkConfig->allConfigurations(QNetworkConfiguration::Active);
    for (int i = 0; i < active.size(); ++i) {
        const QNetworkConfiguration::BearerType type = active.at(i).bearerType();
        if (type == QNetworkConfiguration::BearerWLAN || type == QNetworkConfiguration::BearerEthernet) {
            return true;
        }
    }
    return false;
#else
    // Bearer management is gone from Qt 5.15 on (desktop only); the tests switch it off
    return !property("noWifi").toBool();
#endif
}

bool AppCore::downloadAllowed() const
{
    return m_database->setting(QStringLiteral("downloads.wifiOnly"), QStringLiteral("0")) != QLatin1String("1")
            || onWifi();
}

void AppCore::autoDownload(qint64 podcastId, int newEpisodes)
{
    // Per podcast (112): "1" always, "0" never, empty = the global setting
    QString autoSetting = m_database->setting(QStringLiteral("podcast.%1.autoDownload").arg(podcastId));
    if (autoSetting.isEmpty()) {
        autoSetting = m_database->setting(QStringLiteral("downloads.auto"), QStringLiteral("0"));
    }
    if (autoSetting != QLatin1String("1")) {
        return;
    }
    if (!m_networkReady && !onWifi()) {
        // (289) The list of connections is not complete yet
        m_autoDeferred.append(qMakePair(podcastId, newEpisodes));
        return;
    }
    if (!downloadAllowed()) {
        return;
    }
    const PodcastRow podcast = m_database->podcast(podcastId);
    // The first update of a subscription brings the whole back catalog -
    // nothing is loaded automatically then
    // Being archived: the archive loads the new episodes into its folder
    // Not subscribed (147): nothing is loaded by itself
    if (!podcast.id || podcast.archived || podcast.provisional || newEpisodes >= podcast.episodeCount
            || podcast.id == m_archivingId) {
        return;
    }
    // (289) The episodes of THIS update (not "all new ones of the podcast": old
    // ones left over from earlier updates took the places), without those
    // already heard (also on another device, see podcastUpdated) or loaded,
    // in the podcast's own order - the first ones to listen to come first
    const bool oldestFirst = m_database->setting(QStringLiteral("podcast.%1.oldestFirst").arg(podcastId),
                                                 QStringLiteral("0")) == QLatin1String("1");
    // (380, SD step 3) A podcast that loads to the memory card: the card's
    // room; without the card nothing is loaded now (waiting for the card is
    // a later step)
    QString cardRoot;
    if (podcastLocation(podcastId) == QLatin1String("card")) {
        QString error;
        cardRoot = downloadCardRoot(&error);
        if (cardRoot.isEmpty()) {
            // (382) The reason in English (error is the translated text)
            qInfo("Auto-download of podcast %lld skipped: %s", podcastId, qPrintable(s_cardReason));
            // (388) Done once when the card is back (the most episodes of the updates in between)
            m_autoWaitingCard.insert(podcastId, qMax(newEpisodes, m_autoWaitingCard.value(podcastId, 0)));
            return;
        }
        cardRoot = CardFolder::root(cardRoot);     // (400)
    }
    m_autoWaitingCard.remove(podcastId);    // (388, review) not waiting for the card any more
    if (!storageAllowsAt(0, true, cardRoot)) {
        // (289) Storage protection: stops for the whole run, told once
        if (!m_lowSpaceTold) {
            m_lowSpaceTold = true;
            emitMessage(cardRoot.isEmpty() ? tr("Storage almost full – automatic downloads stopped")
                                           : tr("Memory card almost full – automatic downloads stopped"));
            QTimer::singleShot(60000, this, [this]() { m_lowSpaceTold = false; });
        }
        return;
    }
    QList<EpisodeRow> episodes = updateEpisodes(podcastId, newEpisodes);
    for (int i = episodes.size() - 1; i >= 0; --i) {
        if (episodes.at(i).played || episodes.at(i).downloaded || noDownload(episodes.at(i).url)) {
            episodes.removeAt(i);
        }
    }
    std::stable_sort(episodes.begin(), episodes.end(), [oldestFirst](const EpisodeRow &a, const EpisodeRow &b) {
        return oldestFirst ? (a.published != b.published ? a.published < b.published : a.id < b.id)
                           : (a.published != b.published ? a.published > b.published : a.id > b.id);
    });
    while (episodes.size() > AutoDownloadLimit) {
        episodes.removeLast();
    }
    for (int i = 0; i < episodes.size(); ++i) {
        // (289) A video is large: automatically only on Wi-Fi, also with
        // "Only on Wi-Fi" off (by hand it asks)
        if (episodes.at(i).mimeType.startsWith(QLatin1String("video/")) && !onWifi()) {
            continue;
        }
        if (!storageAllowsAt(qMax<qint64>(0, episodes.at(i).fileSize), true, cardRoot)) {
            break;
        }
        download(int(episodes.at(i).id));
    }
}

// (289) The rows inserted by the last update of the podcast: new rows have the
// highest ids
QList<EpisodeRow> AppCore::updateEpisodes(qint64 podcastId, int newEpisodes) const
{
    QList<EpisodeRow> episodes = m_database->episodes(podcastId, -1, Database::AllEpisodes);
    std::sort(episodes.begin(), episodes.end(), [](const EpisodeRow &a, const EpisodeRow &b) {
        return a.id > b.id;
    });
    while (episodes.size() > newEpisodes) {
        episodes.removeLast();
    }
    return episodes;
}

// --- Playlist ----------------------------------------------------------------

// (334, review Downloads 11, Thomas 15 Nov) A heard episode put into the
// playlist by hand is to be heard again: unplayed as with "Mark as unplayed"
// (goes to the sync), else the next update/sync took it out again
// (afterPlayed). Only played == true: a started, unheard episode keeps its
// position. Auto-Add does not come here (it takes no heard episodes).
void AppCore::replayIfPlayed(int episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (e.id && e.played) {
        markUnplayed(episodeId);
    }
}

void AppCore::queueAddDefault(int episodeId)
{
    if (m_database->queueListOf(episodeId) > 0) {
        return;     // (475) it is in a list: ＋ does not take it out of there
    }
    replayIfPlayed(episodeId);
    const bool keep = keepSorted();
    const bool next = !keep && m_database->setting(QStringLiteral("playlist.addTo"), QStringLiteral("end")) == QLatin1String("next");
    queueAdd(episodeId, next);
    triageByUser(episodeId, true);
    downloadForPlaylist(episodeId);
}

// (334, forum 16 Nov) Context menu: like ➕, with the other download choice
// than the setting "Download playlist episodes" (without downloading when it
// is on, with downloading when it is off)
void AppCore::queueAddDefaultOtherDownload(int episodeId)
{
    if (m_database->queueListOf(episodeId) > 0) {
        return;
    }
    replayIfPlayed(episodeId);
    const bool loads = m_database->setting(QStringLiteral("playlist.download"), QStringLiteral("1")) == QLatin1String("1");
    const bool keep = keepSorted();
    const bool next = !keep && m_database->setting(QStringLiteral("playlist.addTo"), QStringLiteral("end")) == QLatin1String("next");
    queueAdd(episodeId, next);
    triageByUser(episodeId, true);
    if (!loads) {
        downloadForPlaylist(episodeId, true);
    } else {
        // (337) "Without downloading": no older waiting mark loads it later
        forgetPendingPlaylistDownload(episodeId);
    }
}

bool AppCore::keepSorted() const
{
    return m_database->setting(QStringLiteral("playlist.sortKeep"), QStringLiteral("0")) == QLatin1String("1")
            && !m_database->setting(QStringLiteral("playlist.sortMode")).isEmpty();
}

void AppCore::queueAdd(int episodeId, bool next)
{
    queueAddImpl(episodeId, next, true, false);
}

// (277) The explicit choice of the context menu ("Play next", "Add to end
// of playlist"): with "Sorted: keep" the place is not overruled by the
// sorting - the episode is pinned there instead (without it no pin: a
// later sorting may place it like any other)
void AppCore::queueAddPlaced(int episodeId, bool next)
{
    replayIfPlayed(episodeId);
    // (475) "Play next" while a list runs: into that list, right after the episode playing
    const qint64 listId = next ? playNextList() : 0;
    if (listId > 0) {
        queueAddImpl(episodeId, true, false, false, false, listId);
        triageByUser(episodeId, true);
        downloadForPlaylist(episodeId);
        emitMessage(tr("Plays next in \"%1\"").arg(m_database->listName(listId)));
        return;
    }
    const bool keep = keepSorted();
    // (288) An episode in the playlist moved by "Play next" (Up next tab)
    // keeps a pin it had
    const bool wasPinned = m_pinned.contains(episodeId);
    const int from = queueList(episodeId);
    queueAddImpl(episodeId, next, !keep, keep || wasPinned);
    triageByUser(episodeId, true);
    downloadForPlaylist(episodeId);
    // (475) The playlist runs: the episode leaves its own list, say so
    if (from > 0) {
        emitMessage(tr("Plays next – moved from \"%1\" to the playlist").arg(m_database->listName(from)));
    }
}

void AppCore::queueAddImpl(int episodeId, bool next, bool sortIn, bool pin, bool autoAdded, qint64 listId)
{
    // The row is written again (INSERT OR REPLACE): pin and Auto-Add mark are gone
    m_database->queueAdd(episodeId, next, listId);
    m_pinned.remove(episodeId);
    m_autoAdded.remove(episodeId);
    // (183) "Play next" = right after the episode playing now when that one
    // is in the playlist: since 169 the playlist continues after the
    // current episode's place, so the front would only come after the end
    if (next && m_currentEpisode > 0 && m_currentEpisode != episodeId) {
        QList<qint64> ids = m_database->queueIds(listId);
        ids.removeAll(episodeId);
        const int current = ids.indexOf(m_currentEpisode);
        if (current >= 0) {
            m_database->queueMove(episodeId, current + 1);
        }
    }
    // (288) To the very front but behind pins that stand at the front: they
    // keep their places
    if (next && !m_pinned.isEmpty() && !(m_currentEpisode > 0 && m_currentEpisode != episodeId
                                          && m_database->queueIds(listId).contains(m_currentEpisode))) {
        QList<qint64> ids = m_database->queueIds(listId);
        ids.removeAll(episodeId);
        int lead = 0;
        while (lead < ids.size() && m_pinned.contains(int(ids.at(lead)))) {
            ++lead;
        }
        if (lead > 0) {
            m_database->queueMove(episodeId, lead);
        }
    }
    // (275) "Sorted: keep": added to the end = put in its place (the playlist only)
    if (!next && sortIn && listId == 0) {
        placeSorted(episodeId);
    }
    if (pin) {
        m_database->queueSetPinned(episodeId, true);
        m_pinned.insert(episodeId);
    }
    // (286) Only Auto-Add sets the mark (hand-added episodes never carry it)
    if (autoAdded && !pin) {
        m_database->queueSetAuto(episodeId, true);
        m_autoAdded.insert(episodeId);
    }
    m_queue.insert(episodeId);
    if (episodeId == m_currentEpisode) {
        rememberList(listId);
    }
    emit queueChanged();
    emit episodeChanged(episodeId);
}

// (277) Releases one pin; with "Sorted: keep" the episode goes to its
// place in the sorting at once
void AppCore::queueUnpin(int episodeId)
{
    if (!m_pinned.contains(episodeId)) {
        return;
    }
    m_database->queueSetPinned(episodeId, false);
    m_pinned.remove(episodeId);
    if (keepSorted() && m_database->queueListOf(episodeId) == 0) {
        const QString mode = m_database->setting(QStringLiteral("playlist.sortMode"));
        if (mode == QLatin1String("smartShuffle")) {
            // (334, code review Downloads 17) Smart Shuffle is random: a new
            // sorting mixed the whole list. Only this episode goes to its
            // place (insertion rule of placeSorted), the rest stays.
            // (336, review 16 Nov) The episode playing stays where it is: the
            // playlist goes on after its place
            if (episodeId != m_currentEpisode) {
                placeSorted(episodeId);
            }
            emit queueChanged();
        } else {
            queueSort(mode, true);
        }
    } else {
        emit queueChanged();
    }
}

void AppCore::queueRemove(int episodeId)
{
    queueStopLoading(episodeId);
    m_database->queueRemove(episodeId);
    const bool restore = queueForget(episodeId);
    emit queueChanged();
    emit episodeChanged(episodeId);
    if (restore) {
        emit dataChanged();
    }
}

// (490) What goes with an episode leaving a list, before its row is deleted
void AppCore::queueStopLoading(int episodeId)
{
    // (309) A download "to the playlist" started and still running stops with it
    if (m_downloadByPlaylist.remove(episodeId) && m_downloadProgress.contains(episodeId)) {
        cancelDownload(episodeId);
    }
    // (310) Not caught up any more
    {
        QSet<int> pending = pendingPlaylistDownloads();
        if (pending.remove(episodeId)) {
            storePendingPlaylistDownloads(pending);
        }
    }
}

// (490) ... and after; true: the "new" flag is back
bool AppCore::queueForget(int episodeId)
{
    m_queue.remove(episodeId);
    m_pinned.remove(episodeId);
    m_autoAdded.remove(episodeId);
    // (302) The flag this session's "to the playlist" took away: back (only for
    // an episode not heard yet - setNew checks)
    return m_triageByPlaylist.remove(episodeId) && m_database->setNew(episodeId);
}

int AppCore::queueRemoveSeveral(const QVariantList &episodeIds, int listId)
{
    if (m_restoring) {
        return 0;
    }
    // Moved or played away since they were marked: not touched
    QList<int> ids;
    for (const QVariant &v : episodeIds) {
        const int id = v.toInt();
        if (m_database->queueListOf(id) == listId && !ids.contains(id)) {
            ids.append(id);
        }
    }
    if (ids.isEmpty()) {
        return 0;
    }
    for (int id : ids) {
        queueStopLoading(id);
    }
    bool restore = false;
    const bool batch = m_database->beginBatch();
    for (int id : ids) {
        m_database->queueRemove(id);
        restore = queueForget(id) || restore;
    }
    if (batch && !m_database->commitBatch()) {
        qWarning("Remove several: %s", qPrintable(m_database->lastError()));
        m_database->rollbackBatch();
        reloadQueue();
    }
    emit queueChanged();
    for (int id : ids) {
        emit episodeChanged(id);
    }
    if (restore) {
        emit dataChanged();
    }
    return ids.size();
}

QSet<int> AppCore::pendingPlaylistDownloads() const
{
    QSet<int> ids;
    const QStringList parts = m_database->setting(QStringLiteral("playlist.pendingDownload"))
            .split(QLatin1Char(','), QString::SkipEmptyParts);
    for (const QString &part : parts) {
        const int id = part.toInt();
        if (id > 0) {
            ids.insert(id);
        }
    }
    return ids;
}

void AppCore::storePendingPlaylistDownloads(const QSet<int> &ids)
{
    QStringList parts;
    for (int id : ids) {
        parts << QString::number(id);
    }
    m_database->setSetting(QStringLiteral("playlist.pendingDownload"), parts.join(QLatin1Char(',')));
    // (336) The "always" marks are a part of the waiting list: what leaves
    // it (loaded, removed, deleted on purpose) loses its mark, too
    const QSet<int> always = pendingAlwaysDownloads();
    QSet<int> keep = always;
    keep.intersect(ids);
    if (keep != always) {
        storePendingAlwaysDownloads(keep);
    }
}

// (336, review 16 Nov) "Add to playlist and download" with the setting
// "Download playlist episodes" off: waiting for Wi-Fi it must be loaded by
// the catch-up all the same (that one dropped every waiting episode when
// the setting was off). Setting "playlist.pendingDownloadAlways".
QSet<int> AppCore::pendingAlwaysDownloads() const
{
    QSet<int> ids;
    const QStringList parts = m_database->setting(QStringLiteral("playlist.pendingDownloadAlways"))
            .split(QLatin1Char(','), QString::SkipEmptyParts);
    for (const QString &part : parts) {
        const int id = part.toInt();
        if (id > 0) {
            ids.insert(id);
        }
    }
    return ids;
}

void AppCore::storePendingAlwaysDownloads(const QSet<int> &ids)
{
    QStringList parts;
    for (int id : ids) {
        parts << QString::number(id);
    }
    m_database->setSetting(QStringLiteral("playlist.pendingDownloadAlways"), parts.join(QLatin1Char(',')));
}

void AppCore::downloadForPlaylist(int episodeId, bool always)
{
    if (!always && m_database->setting(QStringLiteral("playlist.download"), QStringLiteral("1")) != QLatin1String("1")) {
        return;
    }
    verifyDownload(episodeId);    // (374) a gone file is no download
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || e.downloaded || noDownload(e.url) || m_downloadProgress.contains(episodeId)) {
        return;
    }
    // Without Wi-Fi under "Wi-Fi only", or a video without Wi-Fi (245):
    // streamed for now, remembered and loaded after the next update with
    // Wi-Fi (downloadPlaylistCatchUp)
    if (!downloadAllowed() || (e.mimeType.startsWith(QLatin1String("video/")) && !onWifi())) {
        QSet<int> pending = pendingPlaylistDownloads();
        pending.insert(episodeId);
        storePendingPlaylistDownloads(pending);
        if (always) {
            QSet<int> marks = pendingAlwaysDownloads();
            marks.insert(episodeId);
            storePendingAlwaysDownloads(marks);
        }
        return;
    }
    m_downloadByPlaylist.insert(episodeId);
    download(episodeId);
}

void AppCore::downloadPlaylistCatchUp()
{
    QSet<int> pending = pendingPlaylistDownloads();
    if (pending.isEmpty()) {
        return;
    }
    if (m_database->setting(QStringLiteral("playlist.download"), QStringLiteral("1")) != QLatin1String("1")) {
        // (336) Setting off: only what was added with "… and download" waits on
        pending.intersect(pendingAlwaysDownloads());
        if (pending.isEmpty()) {
            storePendingPlaylistDownloads(pending);
            return;
        }
    }
    if (!downloadAllowed()) {
        storePendingPlaylistDownloads(pending);
        return;
    }
    // (310) Only what was added by hand and could not be loaded then - not
    // every episode of the playlist that is not loaded
    const QSet<qint64> queued = QSet<qint64>::fromList(m_database->queuedIds());
    const QList<int> ids = pending.toList();
    for (int id : ids) {
        verifyDownload(id);    // (374)
        const EpisodeRow e = m_database->episode(id);
        if (!e.id || !queued.contains(id) || e.downloaded) {
            pending.remove(id);
            continue;
        }
        if (e.mimeType.startsWith(QLatin1String("video/")) && !onWifi()) {
            continue;
        }
        pending.remove(id);
        if (!m_downloadProgress.contains(id)) {
            m_downloadByPlaylist.insert(id);
            // (380) The card is not there: stays for the next catch-up
            if (!startDownload(id) && podcastLocation(e.podcastId) == QLatin1String("card")) {
                pending.insert(id);
            }
        }
    }
    storePendingPlaylistDownloads(pending);
}

void AppCore::queueMove(int episodeId, int newIndex)
{
    m_database->queueMove(episodeId, newIndex);
    emit queueChanged();
}

void AppCore::queueSetOrder(const QVariantList &episodeIds, int movedId, int listId)
{
    QList<qint64> ids;
    // Queued episodes that are not in the list (the current one) first
    const QList<qint64> current = m_database->queueIds(listId);
    QSet<qint64> shown;
    for (int i = 0; i < episodeIds.size(); ++i) {
        shown.insert(episodeIds.at(i).toLongLong());
    }
    for (int i = 0; i < current.size(); ++i) {
        if (!shown.contains(current.at(i))) {
            ids.append(current.at(i));
        }
    }
    for (int i = 0; i < episodeIds.size(); ++i) {
        ids.append(episodeIds.at(i).toLongLong());
    }
    const bool changed = ids != current;
    m_database->queueSetOrder(ids, listId);
    // (275) An episode dragged to another place stays there when sorting
    if (changed && movedId > 0 && m_queue.contains(movedId)) {
        m_database->queueSetPinned(movedId, true);
        m_pinned.insert(movedId);
        // (286) Moved by hand: no longer "put there by Auto-Add"
        if (m_autoAdded.remove(movedId)) {
            m_database->queueSetAuto(movedId, false);
        }
    }
    emit queueChanged();
}

namespace {

// (275) What sorting the playlist needs of an episode
struct SortItem
{
    qint64 id = 0;
    qint64 podcastId = 0;
    QString podcastTitle;
    qint64 published = 0;
    int duration = 0;
    qint64 downloadedAt = 0;
    bool oldestFirst = false;   // the podcast's own episode order
};

// Order within one podcast: as set for the podcast (oldest or newest first)
bool inPodcastOrder(const SortItem &a, const SortItem &b)
{
    if (a.published != b.published) {
        return a.oldestFirst ? a.published < b.published : a.published > b.published;
    }
    return a.id < b.id;
}

bool sortLess(const QString &mode, const SortItem &a, const SortItem &b)
{
    if (mode == QLatin1String("oldest")) {
        return a.published != b.published ? a.published < b.published : a.id < b.id;
    }
    if (mode == QLatin1String("newest")) {
        return a.published != b.published ? a.published > b.published : a.id < b.id;
    }
    if (mode == QLatin1String("shortest")) {
        // Unknown length (0) last
        const bool au = a.duration <= 0;
        const bool bu = b.duration <= 0;
        if (au != bu) {
            return bu;
        }
        if (a.duration != b.duration) {
            return a.duration < b.duration;
        }
        // (288) Same length: the newer one first (a visible reason), then storage order
        return a.published != b.published ? a.published > b.published : a.id < b.id;
    }
    if (mode == QLatin1String("lastDownloaded")) {
        if (a.downloadedAt != b.downloadedAt) {
            // Not downloaded (0) last
            return a.downloadedAt > b.downloadedAt;
        }
        return a.published != b.published ? a.published > b.published : a.id < b.id;
    }
    // byPodcast
    const int c = QString::compare(a.podcastTitle, b.podcastTitle, Qt::CaseInsensitive);
    if (c != 0) {
        return c < 0;
    }
    if (a.podcastId != b.podcastId) {
        return a.podcastId < b.podcastId;
    }
    return inPodcastOrder(a, b);
}

} // namespace

void AppCore::queueSort(const QString &mode, bool keep, int listId)
{
    static const QStringList modes = QStringList() << QStringLiteral("oldest") << QStringLiteral("newest")
            << QStringLiteral("shortest") << QStringLiteral("lastDownloaded") << QStringLiteral("byPodcast")
            << QStringLiteral("smartShuffle");
    if (!modes.contains(mode)) {
        return;
    }
    // (475) A list is sorted once; "keep sorted" and Smart Shuffle stay with the playlist
    if (listId > 0 && mode == QLatin1String("smartShuffle")) {
        return;
    }
    if (listId == 0) {
        m_database->setSetting(QStringLiteral("playlist.sortMode"), mode);
        m_database->setSetting(QStringLiteral("playlist.sortKeep"), keep ? QStringLiteral("1") : QStringLiteral("0"));
    } else {
        m_database->setSetting(QStringLiteral("list.%1.sortMode").arg(listId), mode);
    }

    const QList<qint64> ids = m_database->queueIds(listId);
    QList<SortItem> items;
    QList<bool> fixed;
    QHash<qint64, bool> oldestFirst;
    for (int i = 0; i < ids.size(); ++i) {
        const EpisodeRow e = m_database->episode(ids.at(i));
        SortItem item;
        item.id = ids.at(i);
        item.podcastId = e.podcastId;
        item.podcastTitle = e.podcastTitle;
        item.published = e.published;
        item.duration = e.duration;
        item.downloadedAt = e.downloadedAt;
        if (!oldestFirst.contains(e.podcastId)) {
            oldestFirst.insert(e.podcastId, m_database->setting(
                    QStringLiteral("podcast.%1.oldestFirst").arg(e.podcastId), QStringLiteral("0")) == QLatin1String("1"));
        }
        item.oldestFirst = oldestFirst.value(e.podcastId);
        items.append(item);
        // The episode playing and pinned ones keep their place
        fixed.append(int(ids.at(i)) == m_currentEpisode || m_pinned.contains(int(ids.at(i))));
    }

    QList<SortItem> movable;
    for (int i = 0; i < items.size(); ++i) {
        if (!fixed.at(i)) {
            movable.append(items.at(i));
        }
    }
    if (mode == QLatin1String("smartShuffle")) {
        // Per podcast in its own order; every episode gets a place on the
        // way 0..1 (its rank plus a random part, divided by the number of
        // the podcast's episodes): the podcasts alternate, the order within
        // a podcast stays
        static bool seeded = false;
        if (!seeded) {
            qsrand(uint(QDateTime::currentMSecsSinceEpoch() & 0x7fffffff));
            seeded = true;
        }
        QHash<qint64, QList<SortItem> > groups;
        for (int i = 0; i < movable.size(); ++i) {
            groups[movable.at(i).podcastId].append(movable.at(i));
        }
        QList<QPair<double, SortItem> > keyed;
        for (QHash<qint64, QList<SortItem> >::iterator g = groups.begin(); g != groups.end(); ++g) {
            std::sort(g.value().begin(), g.value().end(), inPodcastOrder);
            const int n = g.value().size();
            for (int i = 0; i < n; ++i) {
                const double r = qrand() / (double(RAND_MAX) + 1.0);
                keyed.append(qMakePair((i + r) / n, g.value().at(i)));
            }
        }
        std::stable_sort(keyed.begin(), keyed.end(), [](const QPair<double, SortItem> &a, const QPair<double, SortItem> &b) {
            return a.first != b.first ? a.first < b.first : a.second.id < b.second.id;
        });
        movable.clear();
        for (int i = 0; i < keyed.size(); ++i) {
            movable.append(keyed.at(i).second);
        }
    } else {
        std::stable_sort(movable.begin(), movable.end(), [&mode](const SortItem &a, const SortItem &b) {
            return sortLess(mode, a, b);
        });
    }

    QList<qint64> result;
    int next = 0;
    for (int i = 0; i < ids.size(); ++i) {
        result.append(fixed.at(i) ? ids.at(i) : movable.at(next++).id);
    }
    m_database->queueSetOrder(result, listId);
    emit queueChanged();
}

// (275) "Sorted: keep": an episode added to the end goes where the chosen
// sorting wants it. Never before the episode playing (the playlist goes on
// after its place). Smart Shuffle: behind the last episode of its podcast
// already in the list (before the first when the podcast is newest first),
// without one at the end.
void AppCore::placeSorted(int episodeId)
{
    if (m_database->setting(QStringLiteral("playlist.sortKeep"), QStringLiteral("0")) != QLatin1String("1")) {
        return;
    }
    const QString mode = m_database->setting(QStringLiteral("playlist.sortMode"));
    if (mode.isEmpty()) {
        return;
    }
    QList<qint64> ids = m_database->queueIds();
    if (!ids.removeOne(episodeId)) {
        return;
    }
    auto itemOf = [this](qint64 id) {
        const EpisodeRow e = m_database->episode(id);
        SortItem item;
        item.id = id;
        item.podcastId = e.podcastId;
        item.podcastTitle = e.podcastTitle;
        item.published = e.published;
        item.duration = e.duration;
        item.downloadedAt = e.downloadedAt;
        item.oldestFirst = m_database->setting(QStringLiteral("podcast.%1.oldestFirst").arg(e.podcastId),
                                               QStringLiteral("0")) == QLatin1String("1");
        return item;
    };
    // (288) With pins in the list: one sorting around them (the pins keep
    // their places; a single move would push them). Not Smart Shuffle:
    // that sorting is random.
    if (!m_pinned.isEmpty() && mode != QLatin1String("smartShuffle")) {
        queueSort(mode, true);
        return;
    }
    const SortItem added = itemOf(episodeId);
    const int current = m_currentEpisode > 0 ? ids.indexOf(m_currentEpisode) : -1;
    int minIndex = current >= 0 ? current + 1 : 0;
    // (337, review 16 Nov) Never before the pins right behind the episode
    // playing ("Play next" with Keep sorted pins): they come next
    while (minIndex < ids.size() && m_pinned.contains(int(ids.at(minIndex)))) {
        ++minIndex;
    }
    int target = ids.size();
    if (mode == QLatin1String("smartShuffle")) {
        // (288) By the podcast's own order and the dates: before the first
        // episode of the podcast that comes after the new one, else behind
        // the last one (an older episode used to land before newer ones)
        int firstAfter = -1;
        int last = -1;
        for (int i = minIndex; i < ids.size(); ++i) {
            if (m_database->episode(ids.at(i)).podcastId == added.podcastId) {
                last = i;
                if (firstAfter < 0 && inPodcastOrder(added, itemOf(ids.at(i)))) {
                    firstAfter = i;
                }
            }
        }
        if (last >= 0) {
            target = firstAfter >= 0 ? firstAfter : last + 1;
        }
    } else {
        for (int i = minIndex; i < ids.size(); ++i) {
            if (sortLess(mode, added, itemOf(ids.at(i)))) {
                target = i;
                break;
            }
        }
    }
    // (336) Also to the end (an unpinned episode whose podcast has no other
    // episode in the list goes there, as a new one would); an episode added
    // at the end is there already
    if (target != m_database->queueIds().indexOf(episodeId)) {
        m_database->queueMove(episodeId, target);
    }
}

int AppCore::nextEpisodeOfPodcast(int finishedEpisodeId) const
{
    const EpisodeRow finished = m_database->episode(finishedEpisodeId);
    if (!finished.id || finished.podcastId <= 0) {
        return -1;
    }
    const bool oldestFirst = m_database->setting(QStringLiteral("podcast.%1.oldestFirst").arg(finished.podcastId),
                                                 QStringLiteral("0")) == QLatin1String("1");
    const QList<EpisodeRow> episodes = m_database->episodes(finished.podcastId, -1, Database::AllEpisodes, oldestFirst);
    const QSet<qint64> gone = LocalFolders::isLocalUrl(finished.url) ? m_database->goneFiles(finished.podcastId)
                                                                     : QSet<qint64>();      // (478)
    // A book goes on in its order, also through files heard before ("Listen again", or gone back)
    const bool book = isBookFile(finished);
    // (479, review) The folder is there, a file in it is not (deleted, renamed): passed over.
    // The whole folder is away (card out): the next file is named, the player says why it stops
    const bool skipMissing = LocalFolders::isLocalUrl(finished.url)
            && QFileInfo(LocalFolders::toPath(m_database->podcast(finished.podcastId).url)).isReadable();
    bool after = false;
    for (int i = 0; i < episodes.size(); ++i) {
        if (episodes.at(i).id == finished.id) {
            after = true;
        } else if (after && (book || !episodes.at(i).played) && !episodes.at(i).url.isEmpty() && !gone.contains(episodes.at(i).id)) {
            if (skipMissing && !QFileInfo(LocalFolders::toPath(episodes.at(i).url)).isReadable()) {
                continue;
            }
            return int(episodes.at(i).id);
        }
    }
    return -1;
}

bool AppCore::isPinned(int episodeId) const
{
    return m_pinned.contains(episodeId);
}

bool AppCore::isAutoAdded(int episodeId) const
{
    return m_autoAdded.contains(episodeId);
}

int AppCore::pinnedCount(int listId) const
{
    if (m_pinned.isEmpty()) {
        return 0;
    }
    int count = 0;
    const QList<qint64> ids = m_database->queueIds(listId);
    for (qint64 id : ids) {
        if (m_pinned.contains(int(id))) {
            ++count;
        }
    }
    return count;
}

void AppCore::queueClearPins(int listId)
{
    m_database->queueClearPins(listId);
    const QList<qint64> ids = m_database->queueIds(listId);
    for (qint64 id : ids) {
        m_pinned.remove(int(id));
    }
    // (288) Like releasing one pin: with "Sorted: keep" the episodes go to
    // their places at once
    if (listId == 0 && keepSorted()) {
        queueSort(m_database->setting(QStringLiteral("playlist.sortMode")), true);
    } else {
        emit queueChanged();
    }
}

// (275) Auto-Add per podcast ("podcast.<id>.autoAdd": empty = off, "end",
// "top" or (277) "sorted"; "podcast.<id>.autoAddLimit": "all", "1", "3", "5" - at most that
// many of the new episodes per update, the newest ones). Not for the first
// update of a subscription (the whole back catalog), archived or not
// subscribed podcasts. Played episodes and those already in it are skipped.
void AppCore::autoAddToPlaylist(qint64 podcastId, int newEpisodes)
{
    const QString where = m_database->setting(QStringLiteral("podcast.%1.autoAdd").arg(podcastId));
    if (where != QLatin1String("end") && where != QLatin1String("top") && where != QLatin1String("sorted")) {
        return;
    }
    const PodcastRow podcast = m_database->podcast(podcastId);
    if (!podcast.id || podcast.archived || podcast.provisional || newEpisodes >= podcast.episodeCount) {
        return;
    }
    const QString limitText = m_database->setting(QStringLiteral("podcast.%1.autoAddLimit").arg(podcastId),
                                                  QStringLiteral("3"));
    const int limit = limitText == QLatin1String("all") ? newEpisodes : qBound(1, limitText.toInt(), newEpisodes);
    const bool oldestFirst = m_database->setting(QStringLiteral("podcast.%1.oldestFirst").arg(podcastId),
                                                 QStringLiteral("0")) == QLatin1String("1");
    // (288) The episodes of THIS update (new rows have the highest ids), of
    // those the newest ones up to the limit. Before it took the newest
    // "new" episodes of the podcast: older ones found in a later update
    // were skipped as long as newer unplayed ones were there.
    QList<EpisodeRow> episodes = updateEpisodes(podcastId, newEpisodes);
    // (289) Heard ones (on another device too) and ones already in the list
    // are left out BEFORE the limit counts - before, a heard newest episode
    // used up the only place
    for (int i = episodes.size() - 1; i >= 0; --i) {
        if (episodes.at(i).played || m_queue.contains(int(episodes.at(i).id))) {
            episodes.removeAt(i);
        }
    }
    std::sort(episodes.begin(), episodes.end(), [](const EpisodeRow &a, const EpisodeRow &b) {
        return a.published != b.published ? a.published > b.published : a.id > b.id;
    });
    while (episodes.size() > limit) {
        episodes.removeLast();
    }
    // Added in the podcast's own order
    std::stable_sort(episodes.begin(), episodes.end(), [oldestFirst](const EpisodeRow &a, const EpisodeRow &b) {
        return oldestFirst ? a.published < b.published : a.published > b.published;
    });
    if (where == QLatin1String("top")) {
        // One after the other to the front: the last one added ends up first
        std::reverse(episodes.begin(), episodes.end());
    }
    bool any = false;
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        if (e.played || m_queue.contains(int(e.id))) {
            continue;
        }
        // (277) "end" and "top" are literal; "sorted" follows the sorting of
        // the playlist (with "Sorted: keep"; otherwise = end)
        queueAddImpl(int(e.id), where == QLatin1String("top"), where == QLatin1String("sorted"), false, true);
        any = true;
    }
    if (any) {
        emit dataChanged();
    }
}

void AppCore::queueClear(int listId)
{
    m_database->queueClear(listId);
    reloadQueue();
    emit queueChanged();
    emit dataChanged();
}

bool AppCore::isQueued(int episodeId) const
{
    return m_queue.contains(episodeId);
}

// (169) The episode after the finished one in the playlist - not simply the
// first: an episode left unfinished above it (skipped with "next") would
// come again. At the end of the list the first remaining one.
// (475) In the list the finished one is in, else in the list that ran last
int AppCore::queueNext(int finishedEpisodeId)
{
    const int listId = contextList(finishedEpisodeId);
    const int index = m_database->queueIds(listId).indexOf(finishedEpisodeId);
    if (m_queue.contains(finishedEpisodeId)) {
        queueRemove(finishedEpisodeId);
    }
    const QList<qint64> ids = m_database->queueIds(listId);
    if (ids.isEmpty()) {
        return -1;
    }
    return index >= 0 && index < ids.size() ? int(ids.at(index)) : int(ids.first());
}

// (479) The play button of the cover while nothing is loaded: the top of the playlist, else the
// latest episode in progress that waits in no list; -1 = nothing to play
int AppCore::coverEpisode() const
{
    const QList<qint64> queue = m_database->queueIds(0);
    if (!queue.isEmpty()) {
        return int(queue.first());
    }
    const QList<EpisodeRow> started = m_database->episodes(-1, 20, Database::InProgress);
    for (const EpisodeRow &e : started) {
        if (m_database->queueListOf(e.id) <= 0) {
            return int(e.id);
        }
    }
    return -1;
}

int AppCore::nextEpisode(int currentEpisodeId) const
{
    const int listId = contextList(currentEpisodeId);
    const QList<qint64> queue = m_database->queueIds(listId);
    // (169) The one after the current episode, then from the start
    const int index = queue.indexOf(currentEpisodeId);
    if (index >= 0 && index + 1 < queue.size()) {
        return int(queue.at(index + 1));
    }
    for (int i = 0; i < queue.size(); ++i) {
        if (queue.at(i) != currentEpisodeId) {
            return int(queue.at(i));
        }
    }
    // (475) An own list ends where it ends
    if (listId > 0) {
        return -1;
    }
    const QList<EpisodeRow> started = m_database->episodes(-1, -1, Database::InProgress);
    for (int i = 0; i < started.size(); ++i) {
        // (475) not one that waits in a list
        if (started.at(i).id != currentEpisodeId && m_database->queueListOf(started.at(i).id) <= 0) {
            return int(started.at(i).id);
        }
    }
    return -1;
}

QVariantList AppCore::upNext(int currentEpisodeId, int count) const
{
    QVariantList list;
    const QList<qint64> queue = m_database->queueIds(contextList(currentEpisodeId));
    // (169) In the order they will play: after the current one, then from
    // the start (as nextEpisode / queueNext)
    const int start = queue.indexOf(currentEpisodeId) + 1;
    for (int n = 0; n < queue.size() && list.size() < count; ++n) {
        const int i = (start + n) % queue.size();
        if (queue.at(i) != currentEpisodeId) {
            const QVariantMap map = episode(int(queue.at(i)));
            if (!map.isEmpty()) {
                list.append(map);
            }
        }
    }
    return list;
}

// --- (475) Own lists ----------------------------------------------------------

void AppCore::rememberList(qint64 listId)
{
    if (listId >= 0 && m_lastListEnded) {
        m_lastListEnded = false;
        m_database->setSetting(QStringLiteral("player.listEnded"), QStringLiteral("0"));
    }
    if (listId >= 0 && listId != m_lastList) {
        m_lastList = listId;
        m_database->setSetting(QStringLiteral("player.list"), QString::number(listId));
    }
}

void AppCore::currentFirst()
{
    if (m_currentEpisode <= 0) {
        return;
    }
    const qint64 listId = m_database->queueListOf(m_currentEpisode);
    if (listId < 0) {
        return;
    }
    const QList<qint64> ids = m_database->queueIds(listId);
    if (!ids.isEmpty() && ids.first() != m_currentEpisode) {
        m_database->queueMove(m_currentEpisode, 0);
        emit queueChanged();
    }
}

int AppCore::listCount() const
{
    return m_database->listCount();
}

QVariantList AppCore::lists() const
{
    QVariantList result;
    const QList<Database::ListRow> rows = m_database->lists();
    for (const Database::ListRow &row : rows) {
        QVariantMap map;
        map.insert(QStringLiteral("listId"), int(row.id));
        map.insert(QStringLiteral("name"), row.name);
        map.insert(QStringLiteral("count"), row.count);
        map.insert(QStringLiteral("hasRule"), row.hasRule);
        map.insert(QStringLiteral("ruleActive"), row.hasRule && m_database->listRules(row.id).isActive());
        result.append(map);
    }
    return result;
}

QString AppCore::listName(int listId) const
{
    return listId > 0 ? m_database->listName(listId) : QString();
}

int AppCore::listNameProblem(const QString &name, int exceptId) const
{
    return m_database->listNameProblem(name, exceptId);
}

int AppCore::createList(const QString &name)
{
    const qint64 id = m_database->createList(name);
    if (id > 0) {
        emit listsChanged();
        emit queueChanged();
    }
    return int(id);
}

bool AppCore::renameList(int listId, const QString &name)
{
    if (!m_database->renameList(listId, name)) {
        return false;
    }
    emit listsChanged();
    emit queueChanged();
    return true;
}

void AppCore::moveList(int listId, int step)
{
    if (m_database->moveList(listId, step)) {
        emit listsChanged();
    }
}

void AppCore::deleteList(int listId, bool toPlaylist)
{
    const QList<qint64> moved = toPlaylist ? m_database->queueIds(listId) : QList<qint64>();
    if (!m_database->deleteList(listId, toPlaylist)) {
        return;
    }
    m_database->removeSettings(QStringLiteral("list.%1.").arg(listId));
    reloadQueue();      // also forgets the list that ran last
    if (m_lastList == 0) {
        m_database->setSetting(QStringLiteral("player.list"), QStringLiteral("0"));
    }
    // A playlist kept sorted takes them in their places
    for (qint64 id : moved) {
        placeSorted(int(id));
    }
    currentFirst();
    emit listsChanged();
    emit queueChanged();
    emit dataChanged();
}

int AppCore::queueList(int episodeId) const
{
    return m_queue.contains(episodeId) ? int(m_database->queueListOf(episodeId)) : -1;
}

int AppCore::contextList(int episodeId) const
{
    const int own = queueList(episodeId);
    return own >= 0 ? own : int(m_lastList);
}

int AppCore::playNextList() const
{
    return m_currentEpisode > 0 ? contextList(m_currentEpisode) : 0;
}

void AppCore::moveToList(int episodeId, int listId)
{
    if (episodeId <= 0 || listId < 0 || (listId > 0 && m_database->listName(listId).isEmpty())) {
        return;
    }
    const int from = queueList(episodeId);
    if (from == listId) {
        return;
    }
    if (from < 0) {
        replayIfPlayed(episodeId);
        queueAddImpl(episodeId, false, true, false, false, listId);
        triageByUser(episodeId, true);
        downloadForPlaylist(episodeId);
    } else {
        // Not queueRemove: the download goes on and the "new" flag stays gone
        if (!m_database->queueSetList(episodeId, listId)) {
            return;
        }
        m_pinned.remove(episodeId);
        m_autoAdded.remove(episodeId);
        if (listId == 0) {
            placeSorted(episodeId);
        }
        emit queueChanged();
        emit episodeChanged(episodeId);
    }
    if (episodeId == m_currentEpisode) {
        rememberList(listId);
        currentFirst();
    }
}

int AppCore::moveSeveralToList(const QVariantList &episodeIds, int listId)
{
    if (m_restoring || listId < 0 || (listId > 0 && m_database->listName(listId).isEmpty())) {
        return 0;
    }
    // The order they were given in is kept at the end of the target
    QList<int> ids;
    const bool batch = m_database->beginBatch();
    for (const QVariant &v : episodeIds) {
        const int id = v.toInt();
        const qint64 from = m_database->queueListOf(id);
        if (from >= 0 && from != listId && m_database->queueSetList(id, listId)) {
            ids.append(id);
        }
    }
    if (batch && !m_database->commitBatch()) {
        qWarning("Move several: %s", qPrintable(m_database->lastError()));
        m_database->rollbackBatch();
        return 0;
    }
    if (ids.isEmpty()) {
        return 0;
    }
    for (int id : ids) {
        m_pinned.remove(id);
        m_autoAdded.remove(id);
    }
    // A playlist kept sorted: one sorting for all (Smart Shuffle is random: one by one)
    const QString mode = m_database->setting(QStringLiteral("playlist.sortMode"));
    if (listId == 0 && keepSorted() && mode != QLatin1String("smartShuffle")) {
        queueSort(mode, true);
    } else if (listId == 0) {
        for (int id : ids) {
            placeSorted(id);
        }
    }
    emit queueChanged();
    for (int id : ids) {
        emit episodeChanged(id);
    }
    if (ids.contains(m_currentEpisode)) {
        rememberList(listId);
        currentFirst();
    }
    return ids.size();
}

// --- (476) The rule of a list ---------------------------------------------------

ListRules AppCore::rulesFrom(const QVariantMap &map)
{
    ListRules rules;
    const QVariantList podcasts = map.value(QStringLiteral("podcasts")).toList();
    for (int i = 0; i < podcasts.size(); ++i) {
        const qint64 id = podcasts.at(i).toLongLong();
        if (id > 0 && !rules.podcasts.contains(id)) {
            rules.podcasts.append(id);
        }
    }
    const QVariantList folders = map.value(QStringLiteral("folders")).toList();
    for (int i = 0; i < folders.size(); ++i) {
        const qint64 id = folders.at(i).toLongLong();
        if (id >= 0 && !rules.folders.contains(id)) {
            rules.folders.append(id);
        }
    }
    rules.words = ListRules::splitWords(map.value(QStringLiteral("words")).toString());
    rules.without = ListRules::splitWords(map.value(QStringLiteral("without")).toString());
    rules.inDescription = map.value(QStringLiteral("description")).toBool();
    rules.sourcesLost = map.value(QStringLiteral("lost")).toBool() && !rules.hasSources();
    rules.newestOnly = map.value(QStringLiteral("newest")).toBool();
    rules.atLeast = qMax(0, map.value(QStringLiteral("atLeast")).toInt());
    rules.atMost = qMax(0, map.value(QStringLiteral("atMost")).toInt());
    return rules;
}

QVariantMap AppCore::listRules(int listId) const
{
    const ListRules rules = m_database->listRules(listId);
    QVariantList podcasts;
    for (qint64 id : rules.podcasts) {
        podcasts.append(int(id));
    }
    QVariantList folders;
    for (qint64 id : rules.folders) {
        folders.append(int(id));
    }
    QVariantMap map;
    map.insert(QStringLiteral("podcasts"), podcasts);
    map.insert(QStringLiteral("folders"), folders);
    map.insert(QStringLiteral("words"), rules.words.join(QStringLiteral(", ")));
    map.insert(QStringLiteral("without"), rules.without.join(QStringLiteral(", ")));
    map.insert(QStringLiteral("description"), rules.inDescription);
    map.insert(QStringLiteral("lost"), rules.sourcesLost);
    map.insert(QStringLiteral("newest"), rules.newestOnly);
    map.insert(QStringLiteral("atLeast"), rules.atLeast);
    map.insert(QStringLiteral("atMost"), rules.atMost);
    return map;
}

int AppCore::listRulesState(const QVariantMap &map) const
{
    const ListRules rules = rulesFrom(map);
    return rules.sourcesLost ? 3 : !rules.lengthPossible() ? 4 : (rules.isActive() ? 0 : (rules.isEmpty() ? 1 : 2));
}

bool AppCore::listRulesChanged(int listId, const QVariantMap &map) const
{
    return rulesFrom(map).toJson() != m_database->listRules(listId).toJson();
}

void AppCore::setListRules(int listId, const QVariantMap &map, bool fill, bool remove, bool move)
{
    ListRules rules = rulesFrom(map);
    m_database->dropMissingSources(&rules);
    if (rules.isEmpty()) {
        removeListRules(listId);
        return;
    }
    if (m_restoring || listId <= 0 || !m_database->setListRules(listId, rules)) {
        return;
    }
    stopFillingList(listId);        // with the rule before
    emit listsChanged();
    if ((fill || remove || move) && rules.isActive()) {
        fillList(listId, rules, fill, remove, move);
    }
}

void AppCore::removeListRules(int listId)
{
    if (m_restoring || listId <= 0 || !m_database->dropListRules(listId)) {
        return;
    }
    stopFillingList(listId);
    for (qint64 id : m_database->queueIds(listId)) {
        m_autoAdded.remove(int(id));
    }
    emit listsChanged();
    emit queueChanged();
    emitMessage(tr("\"%1\" is no longer filled automatically").arg(m_database->listName(listId)));
}

void AppCore::stopFillingList(qint64 listId)
{
    if (ListRuleSearcher *searcher = m_ruleFillers.take(listId)) {
        searcher->stop();
        searcher->deleteLater();
    }
}

// (476) A list that had run to its end does not take over again because the rule filled it
void AppCore::listRanOut(qint64 listId)
{
    if (listId == m_lastList) {
        m_lastListEnded = true;
        m_database->setSetting(QStringLiteral("player.listEnded"), QStringLiteral("1"));
    }
}

// The episodes keep "new", as with Auto-Add
QList<qint64> AppCore::addByRule(const QList<qint64> &episodeIds, qint64 listId)
{
    const bool wasEmpty = m_database->queueIds(listId).isEmpty();
    const QList<qint64> added = m_database->queueAddAll(episodeIds, listId, true);
    for (qint64 id : added) {
        m_queue.insert(int(id));
        m_autoAdded.insert(int(id));
    }
    if (wasEmpty && !added.isEmpty()) {
        listRanOut(listId);
    }
    return added;
}

// Not queueRemove(): a download that runs goes on
QList<qint64> AppCore::removeByRule(const QList<qint64> &episodeIds, qint64 listId)
{
    QList<qint64> ids = episodeIds;
    ids.removeAll(m_currentEpisode);
    const QList<qint64> removed = m_database->queueRemoveAuto(ids, listId);
    for (qint64 id : removed) {
        m_queue.remove(int(id));
        m_pinned.remove(int(id));
        m_autoAdded.remove(int(id));
        m_downloadByPlaylist.remove(int(id));
    }
    return removed;
}

void AppCore::fillList(qint64 listId, const ListRules &rules, bool add, bool remove, bool move)
{
    ListRuleSearcher *searcher = new ListRuleSearcher(this);
    m_ruleFillers.insert(listId, searcher);
    connect(searcher, &ListRuleSearcher::finished, this, [this, add, remove, move](const RuleMatchesPtr &matches) {
        onListFillFound(matches, add, remove, move);
    });
    // Not the episode playing: when it ends, the list would go on by itself
    searcher->start(databasePath(), rules, m_currentEpisode, listId);
}

void AppCore::onListFillFound(const RuleMatchesPtr &matches, bool add, bool remove, bool move)
{
    const qint64 listId = matches->listId;
    stopFillingList(listId);
    const QString name = m_database->listName(listId);
    if (m_restoring || name.isEmpty()) {
        return;
    }
    if (!matches->ok) {
        emitMessage(tr("The episodes of \"%1\" could not be checked").arg(name));
        return;
    }
    // (484) First those of the playlist, in its order: pins and the Auto-Add mark follow from the
    // row, a download goes on
    QList<qint64> waiting;
    for (int i = 0; move && i < matches->fromPlaylist.size(); ++i) {
        if (matches->fromPlaylist.at(i).id != m_currentEpisode) {
            waiting.append(matches->fromPlaylist.at(i).id);
        }
    }
    const bool wasEmpty = m_database->queueIds(listId).isEmpty();
    const QList<qint64> moved = m_database->queueTakeFromPlaylist(waiting, listId);
    if (wasEmpty && !moved.isEmpty()) {
        listRanOut(listId);
    }
    // At the end like everything new, the newest last
    QList<qint64> ids;
    for (int i = matches->hits.size() - 1; add && i >= 0; --i) {
        if (!matches->hits.at(i).placed() && matches->hits.at(i).id != m_currentEpisode) {
            ids.append(matches->hits.at(i).id);
        }
    }
    // First added, then removed: a list that ran last must not look run out in between
    const QList<qint64> added = addByRule(ids, listId);
    // (487) "Newest only": an older one leaves for a newer one only when all of those have arrived; one
    // of them may have been started, pinned or put elsewhere while this was searching
    int offered = 0;
    for (int i = 0; i < matches->hits.size(); ++i) {
        offered += matches->hits.at(i).placed() ? 0 : 1;
    }
    const QList<RuleHit> found = matches->leaving(add && added.size() == offered,
                                                  move && moved.size() == matches->fromPlaylist.size());
    QList<qint64> leaving;
    for (int i = 0; remove && i < found.size(); ++i) {
        leaving.append(found.at(i).id);
    }
    const QList<qint64> removed = removeByRule(leaving, listId);
    if (!added.isEmpty() || !removed.isEmpty() || !moved.isEmpty()) {
        emit queueChanged();
        emit dataChanged();
    }
    if (!moved.isEmpty()) {
        QString text = tr("%n episodes moved to \"%1\"", "", moved.size()).arg(name);
        if (!added.isEmpty()) {
            text += QStringLiteral(", ") + tr("%n added", "", added.size());
        }
        if (!removed.isEmpty()) {
            text += QStringLiteral(", ") + tr("%n removed", "", removed.size());
        }
        emitMessage(text);
    } else if (!added.isEmpty()) {
        const QString text = tr("%n episodes added to \"%1\"", "", added.size()).arg(name);
        emitMessage(removed.isEmpty() ? text : text + QStringLiteral(", ") + tr("%n removed", "", removed.size()));
    } else if (!removed.isEmpty()) {
        emitMessage(tr("%n episodes removed from \"%1\"", "", removed.size()).arg(name));
    } else if (add || move) {
        emitMessage(tr("Nothing added to \"%1\"").arg(name));
    }
}

int AppCore::countListRules(const QVariantMap &map, int listId)
{
    if (m_restoring) {
        return 0;
    }
    if (!m_ruleCounter) {
        m_ruleCounter = new ListRuleSearcher(this);
        connect(m_ruleCounter, &ListRuleSearcher::finished, this, [this](const RuleMatchesPtr &matches) {
            m_ruleMatches = matches;
            emit listRulesCounted(matches->number, matches->ok ? matches->matching : -1,
                                  matches->ok ? matches->waiting() : 0, matches->ok ? matches->leaving(false, false).size() : 0,
                                  matches->ok ? matches->leaving(true, false).size() : 0,
                                  matches->ok ? matches->inList() : 0);
        });
    }
    return m_ruleCounter->start(databasePath(), rulesFrom(map), m_currentEpisode, listId);
}

void AppCore::stopCountingListRules()
{
    if (m_ruleCounter) {
        m_ruleCounter->stop();
    }
}

QVariantList AppCore::listRulePreview(const QString &color, int which) const
{
    const auto marked = [&color](const QString &text, const QList<RuleRange> &ranges) {
        QString html;
        int from = 0;
        for (int i = 0; i < ranges.size(); ++i) {
            const RuleRange &range = ranges.at(i);
            html += text.mid(from, range.at - from).toHtmlEscaped() + QStringLiteral("<b><font color=\"") + color
                    + QStringLiteral("\">") + text.mid(range.at, range.length).toHtmlEscaped()
                    + QStringLiteral("</font></b>");
            from = range.at + range.length;
        }
        return html + text.mid(from).toHtmlEscaped();
    };
    // (485) From just before the first place: for one line, which is cut at its end
    const auto brief = [&marked](const QString &text, const QList<RuleRange> &ranges) {
        const int at = ranges.isEmpty() ? 0 : ranges.first().at;
        int start = 0;
        if (at > 20) {
            const int space = text.indexOf(QLatin1Char(' '), at - 16);
            start = space >= 0 && space < at ? space + 1 : at;
        }
        const QString lead = start > 0 ? QStringLiteral("… ") : QString();
        QList<RuleRange> moved;
        for (const RuleRange &range : ranges) {
            moved.append(RuleRange { range.at - start + lead.size(), range.length });
        }
        return marked(lead + text.mid(start), moved);
    };
    QVariantList list;
    if (!m_ruleMatches || !m_ruleMatches->ok) {
        return list;
    }
    const QList<RuleHit> hits = which == 0 ? m_ruleMatches->hits
                              : which == 5 ? m_ruleMatches->fromPlaylist
                                           : m_ruleMatches->leaving(which == 2 || which == 4, which >= 3);
    for (int i = 0; i < hits.size(); ++i) {
        const RuleHit &hit = hits.at(i);
        QVariantMap map;
        map.insert(QStringLiteral("title"), marked(hit.title, hit.inTitle));
        map.insert(QStringLiteral("excerpt"), marked(hit.excerpt, hit.inExcerpt));
        // (485) One line: from the description, or from the title, for one so long that the word is cut off
        map.insert(QStringLiteral("brief"), hit.inTitle.isEmpty() ? brief(hit.excerpt, hit.inExcerpt)
                                                                  : brief(hit.title, hit.inTitle));
        map.insert(QStringLiteral("wordAt"), hit.inTitle.isEmpty() ? -1 : hit.inTitle.first().at);
        // (486) To see whether the word is in the lines shown, with the dots a cut line ends with
        if (!hit.inTitle.isEmpty()) {
            const RuleRange first = hit.inTitle.first();
            map.insert(QStringLiteral("upToWord"), QString(marked(hit.title.left(first.at + first.length), QList<RuleRange>() << first)
                                                           + QStringLiteral("…")));
        } else {
            map.insert(QStringLiteral("upToWord"), QString());
        }
        map.insert(QStringLiteral("imageUrl"), m_database->episode(hit.id).displayImageUrl);
        map.insert(QStringLiteral("podcastName"), hit.podcast);
        map.insert(QStringLiteral("podcast"), marked(hit.podcast, hit.inPodcast));
        map.insert(QStringLiteral("published"), double(hit.published) * 1000.0);
        map.insert(QStringLiteral("placed"), hit.placed());
        map.insert(QStringLiteral("playing"), hit.playing);
        map.insert(QStringLiteral("movable"), hit.movable);
        map.insert(QStringLiteral("duration"), hit.duration);
        map.insert(QStringLiteral("listId"), int(hit.listId));
        map.insert(QStringLiteral("listName"), hit.listId > 0 ? m_database->listName(hit.listId) : QString());
        list.append(map);
    }
    return list;
}

QVariantMap AppCore::listRuleCounts() const
{
    const bool ok = m_ruleMatches && m_ruleMatches->ok;
    int shown = 0;
    for (int i = 0; ok && i < m_ruleMatches->hits.size(); ++i) {
        shown += m_ruleMatches->hits.at(i).movable ? 1 : 0;
    }
    QVariantMap map;
    map.insert(QStringLiteral("movable"), ok ? m_ruleMatches->fromPlaylist.size() : 0);
    map.insert(QStringLiteral("movableShown"), shown);
    // (487) Fewer than 50 with "newest only": those are gone for which the list has a newer one
    map.insert(QStringLiteral("shown"), ok ? m_ruleMatches->hits.size() : 0);
    map.insert(QStringLiteral("unknownLength"), ok ? m_ruleMatches->unknownLength : 0);
    map.insert(QStringLiteral("leavingMoving"), ok ? m_ruleMatches->leaving(false, true).size() : 0);
    map.insert(QStringLiteral("leavingBoth"), ok ? m_ruleMatches->leaving(true, true).size() : 0);
    return map;
}

// alone: not within a sentence ("from …"); other languages need another case there (479)
QString AppCore::sourcesText(const ListRules &rules, int most, bool alone) const
{
    QStringList names = m_database->sourceNames(rules);
    for (int i = 0; i < names.size(); ++i) {
        if (names.at(i).isEmpty()) {
            names[i] = tr("Other podcasts");
        }
    }
    const int more = names.size() - most;
    return more > 0 ? (alone ? tr("%1 and %n others", "", more) : tr("%1 and %n more", "", more))
                              .arg(QStringList(names.mid(0, most)).join(QStringLiteral(", ")))
                    : names.join(QStringLiteral(", "));
}

QString AppCore::listRuleSources(const QVariantMap &map, int most) const
{
    return sourcesText(rulesFrom(map), most, true);
}

QString AppCore::wordsText(const QStringList &words, int most) const
{
    QStringList quoted;
    for (int i = 0; i < words.size(); ++i) {
        quoted << tr("\"%1\"").arg(words.at(i));
    }
    if (quoted.size() < 2) {
        return quoted.join(QString());
    }
    const int more = quoted.size() - most;
    if (more > 1) {
        const QString shown = QStringList(quoted.mid(0, most)).join(QStringLiteral(", "));
        return tr("%1 or %n more words", "", more).arg(shown);
    }
    const QString last = quoted.takeLast();
    return tr("%1 or %2").arg(quoted.join(QStringLiteral(", ")), last);
}

// Whole sentences to translate, not parts: word order and cases differ
QString AppCore::listRuleSentence(const QVariantMap &map) const
{
    ListRules rules = rulesFrom(map);
    m_database->dropMissingSources(&rules);     // deleted while the page is open
    if (rules.sourcesLost) {
        return tr("The podcasts or folders chosen are gone, so nothing is added any more. Choose anew under \"Episodes from\".");
    }
    if (rules.isEmpty()) {
        return tr("Nothing is added by itself yet. Choose certain podcasts or folders, or enter a word.");
    }
    if (!rules.lengthPossible()) {
        return tr("No episode is at least %1 and at most %2 minutes long. Change one of the two.").arg(rules.atLeast).arg(rules.atMost);
    }
    if (!rules.isActive()) {
        return tr("Something is still missing: choose certain podcasts or folders, or enter a word to look for. Words to leave out or a length are not enough.");
    }
    const QString sources = sourcesText(rules, 3);
    const QString words = wordsText(rules.words, 3);
    const bool one = rules.folders.size() + rules.podcasts.size() == 1;
    QString sentence;
    if (!rules.hasSources()) {
        sentence = (rules.inDescription ? tr("New episodes from all podcasts with %1 in the title, podcast name or description.")
                                        : tr("New episodes from all podcasts with %1 in the title or podcast name.")).arg(words);
    } else if (one && !rules.folders.isEmpty() && rules.folders.first() > 0) {
        sentence = rules.words.isEmpty() ? tr("All new episodes from the folder %1.").arg(sources)
                 : (rules.inDescription ? tr("New episodes from the folder %1 with %2 in the title, podcast name or description.")
                                        : tr("New episodes from the folder %1 with %2 in the title or podcast name.")).arg(sources, words);
    } else {
        sentence = rules.words.isEmpty() ? tr("All new episodes from %1.").arg(sources)
                 : (rules.inDescription ? tr("New episodes from %1 with %2 in the title, podcast name or description.")
                                        : tr("New episodes from %1 with %2 in the title or podcast name.")).arg(sources, words);
    }
    if (!rules.without.isEmpty()) {
        sentence += QLatin1Char(' ')
                + (rules.inDescription ? tr("Left out: episodes with %1 in the title, podcast name or description.")
                                       : tr("Left out: episodes with %1 in the title or podcast name.")).arg(wordsText(rules.without, 3));
    }
    if (rules.hasLength()) {
        sentence += QLatin1Char(' ')
                + (rules.atLeast <= 0 ? tr("Only episodes of at most %1 minutes.").arg(rules.atMost)
                   : rules.atMost <= 0 ? tr("Only episodes of at least %1 minutes.").arg(rules.atLeast)
                                       : tr("Only episodes of %1 to %2 minutes.").arg(rules.atLeast).arg(rules.atMost));
    }
    if (rules.newestOnly) {
        sentence += QLatin1Char(' ') + tr("Only the newest of each podcast stays.");
    }
    return sentence;
}

QString AppCore::listRuleSummary(int listId) const
{
    const ListRules rules = m_database->listRules(listId);
    if (rules.isEmpty()) {
        return QString();
    }
    if (!rules.isActive()) {
        return tr("Paused – its podcasts are gone");
    }
    const QString sources = sourcesText(rules, 2);
    const QString words = wordsText(rules.words, 2);
    const QString text = !rules.hasSources() ? tr("From all podcasts, with %1").arg(words)
                       : (words.isEmpty() ? tr("All from %1").arg(sources)
                                          : tr("From %1, with %2").arg(sources, words));
    QString full = rules.without.isEmpty() ? text : tr("%1, without %2").arg(text, wordsText(rules.without, 1));
    if (rules.hasLength()) {
        // The numbers first: a name may hold a placeholder
        full = (rules.atLeast <= 0 ? tr("%2, at most %1 min").arg(rules.atMost)
                : rules.atMost <= 0 ? tr("%2, at least %1 min").arg(rules.atLeast)
                                    : tr("%3, %1 to %2 min").arg(rules.atLeast).arg(rules.atMost)).arg(full);
    }
    return rules.newestOnly ? tr("%1, only the newest").arg(full) : full;
}

// Only episodes this update brought, each one once: taken out of a list by hand it stays out.
// As Auto-Add: nothing at the first update of a subscription, no download
void AppCore::applyListRules(qint64 podcastId, int newEpisodes)
{
    const QList<QPair<qint64, ListRules> > all = m_database->allListRules();
    if (all.isEmpty()) {
        return;
    }
    const PodcastRow podcast = m_database->podcast(podcastId);
    if (!podcast.id || podcast.archived || podcast.provisional || newEpisodes >= podcast.episodeCount) {
        return;
    }
    QList<qint64> listIds;
    QList<RuleMatcher> matchers;
    QList<bool> newestOnly;     // (477)
    QList<ListRules> rules;     // (484) for the length
    bool withDescription = false;
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).second.concerns(podcastId, podcast.folderId)) {
            listIds.append(all.at(i).first);
            matchers.append(RuleMatcher(all.at(i).second));
            newestOnly.append(all.at(i).second.newestOnly);
            rules.append(all.at(i).second);
            withDescription = withDescription || matchers.last().needsDescription();
        }
    }
    if (listIds.isEmpty()) {
        return;
    }
    QList<QList<qint64> > wanted;
    for (int i = 0; i < listIds.size(); ++i) {
        wanted.append(QList<qint64>());
    }
    const QList<Database::RuleEpisode> rows = m_database->updateRows(podcastId, newEpisodes, withDescription);
    for (int r = 0; r < rows.size(); ++r) {
        for (int i = 0; i < matchers.size(); ++i) {
            // The list further up wins
            if (rules.at(i).lengthFits(rows.at(r).duration)
                    && matchers.at(i).matches(rows.at(r).title, rows.at(r).description, podcast.title)) {
                if (newestOnly.at(i)) {
                    // (477) The rows come oldest first: the last one is left. None at all when the
                    // list has a newer one (a feed that delivers late)
                    ListEntry entry;
                    entry.id = rows.at(r).id;
                    entry.podcastId = podcastId;
                    entry.published = rows.at(r).published;
                    wanted[i].clear();
                    if (!ListEntry::notNewest(m_database->listEntries(listIds.at(i), podcastId, m_currentEpisode) << entry)
                             .contains(entry.id)) {
                        wanted[i].append(entry.id);
                    }
                } else {
                    wanted[i].append(rows.at(r).id);
                }
                break;
            }
        }
    }
    bool any = false;
    for (int i = 0; i < listIds.size(); ++i) {
        const QList<qint64> added = addByRule(wanted.at(i), listIds.at(i));
        if (!added.isEmpty() && newestOnly.at(i)) {
            const QList<qint64> older = ListEntry::notNewest(m_database->listEntries(listIds.at(i), podcastId, m_currentEpisode));
            const int gone = removeByRule(older, listIds.at(i)).size();
            if (gone > 0) {
                qInfo("List rules: %d older episodes of podcast %lld leave list %lld", gone,
                      (long long)podcastId, (long long)listIds.at(i));
            }
        }
        if (!added.isEmpty()) {
            any = true;
            qInfo("List rules: %d new episodes of podcast %lld into list %lld", added.size(),
                  (long long)podcastId, (long long)listIds.at(i));
        }
    }
    if (any) {
        emit queueChanged();
        emit dataChanged();
    }
}

int AppCore::inProgressCount(int excludeEpisodeId) const
{
    int count = m_database->stats().inProgress;
    if (excludeEpisodeId > 0 && m_database->episode(excludeEpisodeId).inProgress()) {
        --count;
    }
    return qMax(0, count);
}

// --- Archive -----------------------------------------------------------------

void AppCore::archivePodcast(int podcastId, bool endAfter)
{
    if (m_archiver->isRunning()) {
        emitMessage(tr("An archive is already running"));
        return;
    }
    if (isLocalPodcast(podcastId)) {    // (478) the files are the user's, where they are
        return;
    }
    // (380) On a memory card only when it is there (never a folder on the phone
    // in place of the card)
    QString folderError;
    if (!m_downloads->makeFolder(archiveRoot(), &folderError)) {
        emitMessage(folderError == DownloadManager::cardMissingError()
                    ? tr("Memory card not available – archive not started")
                    : tr("Cannot create the archive folder %1").arg(archiveRoot()));
        return;
    }
    // (289) The whole podcast must fit (what is not on the phone yet)
    {
        qint64 needed = 0;
        const QList<EpisodeRow> all = m_database->episodes(podcastId);
        for (int i = 0; i < all.size(); ++i) {
            if (!all.at(i).downloaded && !noDownload(all.at(i).url)) {
                needed += qMax<qint64>(0, all.at(i).fileSize);
            }
        }
        // (review 380) An archive on a memory card copies the downloads that
        // are on the phone, too (another file system: no rename)
        if (m_downloads->isCardPath(archiveRoot())) {
            const QString root = QDir::cleanPath(archiveRoot()) + QLatin1Char('/');
            for (int i = 0; i < all.size(); ++i) {
                if (all.at(i).downloaded && !all.at(i).downloadPath.startsWith(root)
                        && !m_downloads->isCardPath(all.at(i).downloadPath)) {
                    needed += qMax<qint64>(0, QFileInfo(all.at(i).downloadPath).size());
                }
            }
        }
        if (!storageAllowsAt(needed, false, archiveRoot())) {     // (380)
            return;
        }
    }
    m_archiver->setArchiveRoot(archiveRoot());
    m_archiver->setVideoRoot(videoRoot());
    m_archiver->setDownloadDirectory(m_downloads->downloadDirectory());
    m_downloads->setVideoRoot(videoRoot());
    m_folderExtras->setVideoRoot(videoRoot());
    m_archivingId = podcastId;
    m_downloads->setArchiveAllowedOnMobile(!downloadAllowed());     // (478) its page says so
    m_archiveCancelled = false;
    m_archiveEndAfter = endAfter;
    m_database->setSetting(QStringLiteral("archive.endAfter"), endAfter ? QString::number(podcastId) : QString());
    // (398b) "Copy podcast to archive folder": its downloads are the archive
    // from now on - none of them can stop being kept
    {
        const QList<EpisodeRow> all = m_database->episodes(podcastId);
        for (int i = 0; i < all.size(); ++i) {
            setKeptByHand(all.at(i).id, false, false);
        }
        saveKeptByHand();
        markArchiveCopy(podcastId);     // (398c) its feed.xml comes with the run
    }
    emit archivingChanged();
    if (endAfter) {
        emitMessage(tr("Loading all episodes into the archive folder; the podcast counts as ended once they are there"));
    }
    m_archiver->archive(podcastId);
}

QVariantMap AppCore::archiveProgress() const
{
    QVariantMap map;
    map.insert(QStringLiteral("step"), m_archiver->stepIndex());
    map.insert(QStringLiteral("total"), m_archiver->totalEpisodes());
    map.insert(QStringLiteral("done"), m_archiver->doneEpisodes());
    map.insert(QStringLiteral("failed"), m_archiver->failedEpisodes());
    // The episodes loading now count with the part they have (one is ~100 MB:
    // the bar would stand still for minutes)
    double partial = 0;
    const QSet<qint64> pending = m_archiver->pendingIds();
    for (QSet<qint64>::const_iterator it = pending.constBegin(); it != pending.constEnd(); ++it) {
        partial += m_downloadProgress.value(int(*it), 0.0);
    }
    map.insert(QStringLiteral("partial"), partial);
    return map;
}

void AppCore::tellInterruptedArchive()
{
    const int id = m_database->setting(QStringLiteral("archive.endAfter")).toInt();
    if (id <= 0 || m_archiver->isRunning()) {
        return;
    }
    m_database->setSetting(QStringLiteral("archive.endAfter"), QString());
    const PodcastRow p = m_database->podcast(id);
    if (p.id && !p.archived) {
        emitMessage(tr("Saving all episodes of %1 was interrupted – you are still subscribed").arg(p.title));
    }
}

void AppCore::cancelArchive()
{
    if (!m_archivingId) {
        return;
    }
    m_archiveCancelled = true;
    const QList<qint64> pending = m_downloads->pendingIds();
    for (int i = 0; i < pending.size(); ++i) {
        if (m_database->episode(pending.at(i)).podcastId == m_archivingId) {
            cancelDownload(int(pending.at(i)));
        }
    }
}

void AppCore::onArchiveFinished(const ArchiveResult &result)
{
    if (m_notesScan) {
        m_notesScan->start();   // (1.7) a restored archive brings episodes without parsed show notes
    }
    const bool cancelled = m_archiveCancelled;
    const qint64 archivedId = m_archivingId;
    const bool endAfter = m_archiveEndAfter;
    m_archivingId = 0;
    m_archiveCancelled = false;
    m_archiveEndAfter = false;
    if (endAfter && !m_closing) {
        m_database->setSetting(QStringLiteral("archive.endAfter"), QString());
    }
    // (466) "Keep it and save all episodes": only when nothing is missing
    const bool ended = endAfter && !cancelled && result.failures.isEmpty();
    if (ended) {
        setArchived(int(archivedId), true);
    }
    markFoldersChanged(archivedId);    // (375)
    emit archivingChanged();
    emit dataChanged();
    emit downloadsChanged();
    const int inArchive = result.present + result.moved + result.downloaded;
    if (cancelled) {
        emitMessage(tr("Archiving cancelled: %n episodes in the archive", "", inArchive)
                    + (endAfter ? QStringLiteral(" \u2013 ") + tr("you are still subscribed") : QString()));
    } else if (!result.failures.isEmpty()) {
        emitMessage(tr("Archived: %n episodes, %1 failed", "", inArchive).arg(result.failures.size())
                    + (endAfter ? QStringLiteral(" \u2013 ") + tr("you are still subscribed") : QString()));
    } else if (ended) {
        emitMessage(tr("Archived: %n episodes; the podcast counts as ended now", "", inArchive));
    } else {
        emitMessage(tr("Archived: %n episodes", "", inArchive));
    }
}

void AppCore::setManualUpdate(int podcastId, bool manual)
{
    m_database->setManualUpdate(podcastId, manual);
    emit dataChanged();
}

void AppCore::setPodcastTitle(int podcastId, const QString &title)
{
    QString name = title.simplified();
    // The feed's own title typed again is no own name
    if (name == m_database->podcast(podcastId).feedTitle.simplified()) {
        name.clear();
    }
    if (name == m_database->podcast(podcastId).customTitle) {
        return;
    }
    m_database->setCustomTitle(podcastId, name);
    emit dataChanged();
}

void AppCore::setArchived(int podcastId, bool archived)
{
    m_database->setArchived(podcastId, archived);
    if (!m_database->podcast(podcastId).archiveFolder.isEmpty()) {
        m_metadataDirty.insert(podcastId);
        m_metadataTimer->start();
    }
    emit dataChanged();
}

QString AppCore::archiveDirectory() const
{
    return archiveRoot();
}

QString AppCore::defaultArchiveDirectory() const
{
    return musicRoot();     // (416) the same folder as before
}

bool AppCore::archiveSeparate() const
{
    return QDir::cleanPath(archiveRoot()) != QDir::cleanPath(musicRoot());
}

bool AppCore::archiveOnCard() const
{
    return m_downloads->isCardPath(archiveRoot());
}

QString AppCore::musicFolderOf(int podcastId) const
{
    const PodcastRow podcast = m_database->podcast(podcastId);
    QString folder = musicRoot();
    if (podcast.id) {
        folder = QDir(folder).absoluteFilePath(m_archiver->folderNameFor(podcast));
    }
    const QString home = QDir::homePath() + QLatin1Char('/');
    return folder.startsWith(home) ? folder.mid(home.size()) : folder;
}

bool AppCore::setArchiveDirectory(const QString &path)
{
    QString folder = path.trimmed();
    if (folder.startsWith(QLatin1String("~/"))) {
        folder = QDir::homePath() + folder.mid(1);
    }
    while (folder.length() > 1 && folder.endsWith(QLatin1Char('/'))) {
        folder.chop(1);
    }
    if (folder == defaultArchiveDirectory()) {
        folder.clear();
    }
    // (478) Sailcast writes and cleans up in its archive: never in a folder of the user
    if (LocalFolders::overlaps(folder.isEmpty() ? defaultArchiveDirectory() : folder)) {
        emitMessage(tr("This folder is one of your local folders. Choose another one"));
        return false;
    }
    if (!folder.isEmpty()) {
        const QFileInfo info(folder);
        // (380) makeFolder: on a memory card only when it is there
        if (!info.isAbsolute() || !m_downloads->makeFolder(folder) || !QFileInfo(folder).isWritable()) {
            emitMessage(tr("Cannot write to %1").arg(folder));
            return false;
        }
    }
    // (289) Remember the folder that was in use: files kept there stay protected
    const QString before = archiveRoot();
    m_database->setSetting(QStringLiteral("archive.dir"), folder);
    if (archiveRoot() != before) {
        QStringList old = oldArchiveRoots();
        old.removeAll(archiveRoot());
        if (!old.contains(before)) {
            old.append(before);
        }
        m_database->setSetting(QStringLiteral("archive.oldRoots"), old.join(QLatin1Char('\n')));
    }
    m_archiver->setArchiveRoot(archiveRoot());
    markFoldersChanged(0);    // (375)
    m_archiver->setVideoRoot(videoRoot());
    m_archiver->setDownloadDirectory(m_downloads->downloadDirectory());
    m_downloads->setVideoRoot(videoRoot());
    emit settingsChanged();
    return true;
}

QVariantList AppCore::archiveFolders() const
{
    QVariantList list;
    const QFileInfoList dirs = QDir(archiveRoot()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot,
                                                                 QDir::Name | QDir::IgnoreCase);
    for (int i = 0; i < dirs.size(); ++i) {
        QFile file(dirs.at(i).absoluteFilePath() + QStringLiteral("/episodes.json"));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        const QJsonObject podcast = root.value(QStringLiteral("podcast")).toObject();
        const QString url = podcast.value(QStringLiteral("url")).toString();
        if (url.isEmpty()) {
            continue;
        }
        QVariantMap map;
        map.insert(QStringLiteral("path"), dirs.at(i).absoluteFilePath());
        map.insert(QStringLiteral("title"), podcast.value(QStringLiteral("title")).toString());
        map.insert(QStringLiteral("episodes"), root.value(QStringLiteral("episodes")).toArray().size());
        map.insert(QStringLiteral("subscribed"), m_database->findSubscribed(url) >= 0);
        list.append(map);
    }
    return list;
}

void AppCore::importArchiveFolder(const QString &path)
{
    const ArchiveImportResult r = m_archiver->importFolder(path);
    if (!r.ok) {
        emitMessage(tr("Import failed: %1").arg(r.error));
        return;
    }
    // (398b, review) Imported files are archive copies: no "Stop keeping"
    {
        const QList<EpisodeRow> all = m_database->episodes(r.podcastId);
        for (int i = 0; i < all.size(); ++i) {
            setKeptByHand(all.at(i).id, false, false);
        }
        saveKeptByHand();
        markArchiveCopy(r.podcastId);   // (398c)
    }
    markFoldersChanged(r.podcastId);    // (375)
    emit dataChanged();
    emitMessage(tr("Archive imported: %n episodes, %1 files", "", r.episodesAdded).arg(r.filesFound));
}

void AppCore::archiveStateChanged(int episodeId)
{
    const qint64 podcastId = m_database->episode(episodeId).podcastId;
    if (podcastId && !m_database->podcast(podcastId).archiveFolder.isEmpty()) {
        m_metadataDirty.insert(podcastId);
        m_metadataTimer->start();
    }
}

// (320, code review) The pending change of episodes.json of one podcast is
// written now (before the podcast and its rows go: afterwards there is
// nothing to write it from)
void AppCore::flushArchiveMetadata(qint64 podcastId)
{
    if (!m_metadataDirty.contains(podcastId)) {
        return;
    }
    if (m_archiver->isRunning() && podcastId == m_archivingId) {
        return;
    }
    QString error;
    if (!m_archiver->writeMetadata(podcastId, &error)) {
        logMetadataError(podcastId, error);
    }
    m_metadataDirty.remove(podcastId);
}

// (378) A podcast without an archive folder (its card or drive is out, or
// the archive is not set up) is normal: one info line per podcast and run,
// not a warning at each timer run. Other errors stay warnings.
bool AppCore::logMetadataError(qint64 podcastId, const QString &error)
{
    if (error == QLatin1String("The podcast has no archive folder")) {
        if (!m_noFolderLogged.contains(podcastId)) {
            m_noFolderLogged.insert(podcastId);
            qInfo("[AppCore] episodes.json not written, no archive folder for \"%s\" (written when the folder is back)",
                  qPrintable(m_database->podcast(podcastId).title));
        }
        return true;
    }
    qWarning("[AppCore] episodes.json: %s", qPrintable(error));
    return false;
}

// (378) Measurement aid for the UI-thread stalls (scroll animations, the
// subscribe flow). Off unless setting debug.timing is "1": no timer runs then.
void AppCore::startTiming()
{
    m_timing = setting(QStringLiteral("debug.timing"), QStringLiteral("0")) == QLatin1String("1");
    m_downloads->setTimingLog(m_timing);    // (380) downloads to a memory card
    m_folderExtras->setTimingLog(m_timing);    // (382) playlists left unchanged
    m_updater->setTimingLog(m_timing);    // (383) feeds written in the GUI thread
    if (!m_timing) {
        return;
    }
    m_uiWatchClock.start();
    m_uiTrailClock.start();
    m_uiWatch = new QTimer(this);
    m_uiWatch->setInterval(50);
    connect(m_uiWatch, &QTimer::timeout, this, [this]() {
        const qint64 gap = m_uiWatchClock.restart();
        if (gap > 150) {
            // (385) What the player was doing: blocks with video (~190 ms every
            // 4 s) against blocks while paused
            // (391) What came just before (4.336: a 2.4 s block with no hint)
            QString before;
            const qint64 now = m_uiTrailClock.elapsed();
            for (int i = m_uiTrail.size() - 1, shown = 0; i >= 0 && shown < 3; --i) {
                const qint64 age = now - m_uiTrail.at(i).first;
                if (age > gap + 3000) {
                    break;
                }
                before += QStringLiteral("%1 %2 ms before the end").arg(m_uiTrail.at(i).second).arg(age)
                        + (shown < 2 ? QStringLiteral("; ") : QString());
                ++shown;
            }
            qWarning("TIMING ui blocked %lld ms (%s)%s%s", (long long)gap, qPrintable(m_timingContext),
                     before.isEmpty() ? "" : " last: ", qPrintable(before));
        }
    });
    m_uiWatch->start();
    qWarning("TIMING started (debug.timing = 1)");
}

void AppCore::noteUi(const QString &what)
{
    if (!m_timing) {
        return;
    }
    m_uiTrail.append(qMakePair(m_uiTrailClock.elapsed(), what));
    while (m_uiTrail.size() > 12) {
        m_uiTrail.removeFirst();
    }
}

void AppCore::timing(const QString &what, qint64 msecs) const
{
    if (m_timing) {
        qWarning("TIMING %s %lld ms", qPrintable(what), (long long)msecs);
    }
}

void AppCore::writeArchiveMetadata()
{
    m_metadataTimer->stop();
    // (401b, test 4.354: "ui blocked" 3.8 s and 9.4 s right with the move's
    // fsync) Playlists, covers and episodes.json may lie on the card: written
    // by the GUI thread, they waited for the card behind the move. Not during
    // a move - kept and written when it is over (not when the app closes:
    // then the move has been stopped already)
    if (sender() == m_metadataTimer && m_mover && m_mover->isRunning()) {
        if (!m_foldersAfterMove && m_timing) {
            qWarning("TIMING folders: timer fired during a move - put off to its end");
        }
        m_foldersAfterMove = true;
        return;
    }
    // (382, 4.325 (a): a playlist came 3 minutes late, without a log line)
    // (review 382) Not for the direct call when the app closes
    if (m_timing && sender() && (m_extrasAll || !m_extrasDirty.isEmpty())) {
        qWarning("TIMING folders: timer fired, %s", m_extrasAll ? "all podcasts"
                 : qPrintable(QStringLiteral("%1 podcast(s)").arg(m_extrasDirty.size())));
    }
    const QList<qint64> ids = m_metadataDirty.values();
    m_metadataDirty.clear();
    for (int i = 0; i < ids.size(); ++i) {
        // Not while the archive itself writes it
        if (m_archiver->isRunning() && ids.at(i) == m_archivingId) {
            continue;
        }
        QString error;
        if (!m_archiver->writeMetadata(ids.at(i), &error)) {
            // (378, review) No folder now (card out): kept, written again
            // when a card comes (onCardsReady) or with the next change
            if (logMetadataError(ids.at(i), error) && !m_database->podcast(ids.at(i)).archiveFolder.isEmpty()) {
                m_metadataDirty.insert(ids.at(i));
            }
        } else {
            m_noFolderLogged.remove(ids.at(i));
        }
    }
    // (375) Playlists and covers of external folders; (408) in steps (the loop held
    // the page for 1.4 s with 10 podcasts), (410) one folder per step
    if (m_extrasAll) {
        queueExtras(m_folderExtras->podcastIdsForUpdateAll());
    } else {
        queueExtras(m_extrasDirty.values());
    }
    m_extrasAll = false;
    m_extrasDirty.clear();
}

void AppCore::queueExtras(const QList<qint64> &ids)
{
    for (int i = 0; i < ids.size(); ++i) {
        if (!m_extrasQueue.contains(ids.at(i))) {
            m_extrasQueue.append(ids.at(i));
        }
    }
    if (!m_extrasQueue.isEmpty() && !m_extrasStepTimer->isActive()) {
        m_extrasStepTimer->start();
    }
}

void AppCore::onExtrasStep()
{
    if (m_extrasQueue.isEmpty() && !m_folderExtras->updateBusy()) {
        return;
    }
    // Not during a move (the card is busy with it): the end of the move
    // starts the folder timer, which queues nothing twice
    if (m_mover && m_mover->isRunning()) {
        // (410, review) A job begun before the move has an out-of-date file list: dropped
        // (411: its podcast is queued again below; the end of the move starts the timer)
        // (411) The podcast half done is put at the front of the queue again: it
        // was taken out of it and out of m_extrasDirty, a move of other podcasts
        // would not bring it back
        if (m_folderExtras->updateBusy()) {
            const qint64 id = m_folderExtras->updatePodcastId();
            m_folderExtras->abortUpdate();
            if (id > 0 && !m_extrasQueue.contains(id)) {
                m_extrasQueue.prepend(id);
            }
        }
        m_foldersAfterMove = true;
        return;
    }
    // (410) One step = the reading of one podcast or the writing of one
    // folder (a card needs 100-350 ms per folder)
    QElapsedTimer clock;
    clock.start();
    if (m_folderExtras->updateBusy()) {
        m_folderExtras->updateStep();
    } else {
        const qint64 id = m_extrasQueue.first();
        if (updateTranscriptCopies(id, 100)) {      // else: on with this one in the next step
            m_extrasQueue.removeFirst();
            m_folderExtras->beginUpdate(id);
        }
    }
    m_extrasStepMs += clock.elapsed();
    ++m_extrasStepCount;
    if (!m_extrasQueue.isEmpty() || m_folderExtras->updateBusy()) {
        m_extrasStepTimer->start();
        return;
    }
    if (m_timing) {
        qWarning("TIMING folders: playlist and cover in %d steps %lld ms (in steps)", m_extrasStepCount,
                 (long long)m_extrasStepMs);
    }
    m_extrasStepMs = 0;
    m_extrasStepCount = 0;
    sweepTranscriptCopies();
}

// (478) The transcripts of the kept episodes of a podcast, beside their files in the archive folder
// false: the time is up (limitMs, 0 = none), the next call goes on from there
bool AppCore::updateTranscriptCopies(qint64 podcastId, int limitMs)
{
    const int from = m_copiesNext.first == podcastId ? m_copiesNext.second : 0;
    m_copiesNext = qMakePair(qint64(0), 0);
    if (!m_transcripts || m_transcripts->countOf(podcastId) == 0) {
        return true;
    }
    QElapsedTimer clock;
    clock.start();
    const QStringList roots = QStringList(oldArchiveRoots()) << archiveRoot() << videoRoot();
    const QString feedUrl = m_database->podcast(podcastId).url;
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    int written = 0;
    for (int i = from; i < downloads.size(); ++i) {
        if (limitMs > 0 && i > from && clock.elapsed() > limitMs) {
            m_copiesNext = qMakePair(podcastId, i);
            return false;
        }
        const EpisodeRow &e = downloads.at(i);
        if (!m_transcripts->isStored(feedUrl, e.guid) || !isKept(e)) {
            continue;
        }
        // Not beside a file of another app. (479) Beside a kept file on the memory card, too
        const bool onCard = m_downloads->isCardPath(e.downloadPath);
        bool wanted = onCard && cardKept().contains(e.id);
        for (int k = 0; k < roots.size() && !wanted; ++k) {
            wanted = !roots.at(k).isEmpty() && isInside(e.downloadPath, roots.at(k));
        }
        if (!wanted || keptInPlace().contains(e.id) || (onCard && m_downloads->storageMissing(e.downloadPath))
                || !QFileInfo::exists(e.downloadPath)) {
            continue;
        }
        const TranscriptStore::Entry entry = m_transcripts->entry(feedUrl, e.guid);
        if (TranscriptCopies::write(m_database, e.downloadPath, m_transcripts->filePath(e.id), entry.sha256,
                                    Transcript::suffixOf(entry.format)) == TranscriptCopies::Written) {
            ++written;
        }
    }
    if (written > 0) {
        qInfo("Folders: %d transcripts written beside kept episodes", written);
    }
    return true;
}

void AppCore::sweepTranscriptCopies()
{
    const int removed = TranscriptCopies::sweep(m_database);
    if (removed > 0) {
        qInfo("Folders: %d transcripts removed, their episodes are not there any more", removed);
    }
}

// All that is waiting, at once: when the app closes or the database is replaced
void AppCore::flushExtrasSteps()
{
    m_extrasStepTimer->stop();
    m_folderExtras->finishUpdate();
    const bool any = !m_extrasQueue.isEmpty();
    while (!m_extrasQueue.isEmpty()) {
        const qint64 id = m_extrasQueue.takeFirst();
        updateTranscriptCopies(id);
        m_folderExtras->update(id);
    }
    if (any) {
        sweepTranscriptCopies();
    }
    m_extrasStepMs = 0;
    m_extrasStepCount = 0;
}

void AppCore::markFoldersChanged(qint64 podcastId)
{
    // (review 382) The timing line once per podcast and round (a reconcile
    // calls this once per episode)
    const bool fresh = podcastId <= 0 ? !m_extrasAll : !m_extrasDirty.contains(podcastId);
    if (podcastId <= 0) {
        m_extrasAll = true;
    } else {
        m_extrasDirty.insert(podcastId);
    }
    const QString which = podcastId <= 0 ? QStringLiteral("all podcasts")
                                         : QStringLiteral("podcast %1").arg(podcastId);
    // (401b, review) During a move the end of the move starts it
    if (m_mover && m_mover->isRunning()) {
        m_foldersAfterMove = true;
        return;
    }
    // (review 375) Not restarted: a series of downloads would otherwise
    // put off the playlists (and episodes.json) until 60 s of quiet
    if (!m_metadataTimer->isActive()) {
        m_metadataTimer->start();
        if (m_timing) {
            qWarning("TIMING folders: %s changed, timer started (%d s)", qPrintable(which),
                     m_metadataTimer->interval() / 1000);
        }
    } else if (m_timing && fresh) {
        qWarning("TIMING folders: %s changed, timer running (%d s left)", qPrintable(which),
                 m_metadataTimer->remainingTime() / 1000);
    }
}

void AppCore::refreshFolderExtras(int podcastId)
{
    // After the switch has moved (all podcasts can take a moment)
    QTimer::singleShot(0, this, [this, podcastId]() {
        if (podcastId <= 0) {
            queueExtras(m_folderExtras->podcastIdsForUpdateAll());      // (408) in steps
        } else {
            m_folderExtras->update(podcastId);
        }
    });
}

bool AppCore::podcastHasExternalFiles(int podcastId) const
{
    return podcastLocation(podcastId) != QLatin1String("phone")    // (380) music or memory card
            || !m_database->podcast(podcastId).archiveFolder.isEmpty()
            || !m_folderExtras->externalFolders(podcastId).isEmpty();
}

QVariantList AppCore::removableCards() const
{
    // The last scan (made in a worker thread: a card can hang)
    QVariantList list;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &c = cards.at(i);
        QVariantMap map;
        map.insert(QStringLiteral("id"), c.id);
        map.insert(QStringLiteral("name"), cardDisplayName(c));
        map.insert(QStringLiteral("mountPoint"), c.mountPoint);
        map.insert(QStringLiteral("kind"), c.kind);
        map.insert(QStringLiteral("fileSystem"), c.fileSystem);
        map.insert(QStringLiteral("uuid"), c.uuid);
        // double: QML has no 64-bit integers
        map.insert(QStringLiteral("bytesTotal"), double(c.bytesTotal));
        map.insert(QStringLiteral("bytesFree"), double(c.bytesFree));
        map.insert(QStringLiteral("mounted"), c.mounted);
        map.insert(QStringLiteral("readOnly"), c.readOnly);
        map.insert(QStringLiteral("ready"), c.ready);
        list.append(map);
    }
    return list;
}

void AppCore::checkRemovableCards()
{
    m_cards->checkNow();
}

void AppCore::onCardsReady()
{
    // (453) A card forgotten after emptying: not offered as the card to bring the downloads back to
    // until it was out once (formatted or replaced)
    {
        const QString gate = m_database->setting(QStringLiteral("cardClear.forgotId"));
        if (!gate.isEmpty()) {
            bool present = false;
            const QList<RemovableMedia::Card> now = m_cards->snapshot();
            for (int i = 0; i < now.size(); ++i) {
                present = present || (now.at(i).mounted && now.at(i).ready && now.at(i).id == gate);
            }
            if (!present) {
                m_database->setSetting(QStringLiteral("cardClear.forgotId"), QString());
            }
        }
    }
    // Remember the UUID of every card the first time it is seen: the same
    // folder name with another UUID is another card from then on
    QHash<QString, QString> known = m_cards->knownUuids();
    bool added = false;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &card = cards.at(i);
        // (393) Only memory cards (a USB stick is not one of "the cards")
        if (card.mounted && card.ready && card.kind == QLatin1String("card") && !card.uuid.isEmpty()
                && !known.contains(card.id)) {
            known.insert(card.id, card.uuid);
            added = true;
        }
    }
    if (added) {
        m_cards->setKnownUuids(known);
        QStringList lines;
        for (QHash<QString, QString>::const_iterator it = known.constBegin(); it != known.constEnd(); ++it) {
            lines.append(it.key() + QLatin1Char('\t') + it.value());
        }
        m_database->setSetting(QStringLiteral("cards.known"), lines.join(QLatin1Char('\n')));
    }
    // (392) A different card where the chosen one was: told once per card
    RemovableMedia::Card other;
    // (465) No downloads (and no archive folder) on the chosen one, e.g. emptied and formatted:
    // nothing to decide, the inserted card is used
    if (findOtherCard(cards, m_database->setting(QStringLiteral("downloads.cardId")), m_cards->knownUuids(), &other)
            && !m_mover->isRunning() && !archiveOnCard() && chosenCardEntries() == 0) {
        applyNewCard(other.id, other.uuid, cardDisplayName(other),
                     cardChoice().value(QStringLiteral("location")).toBool());
        cardCatchUp();
    } else if (findOtherCard(cards, m_database->setting(QStringLiteral("downloads.cardId")), m_cards->knownUuids(), &other)) {
        if (m_announcedCard != other.id + other.uuid) {
            m_announcedCard = other.id + other.uuid;
            emit newCardInserted(cardFolderDisplayName(m_database->setting(QStringLiteral("downloads.cardLabel"))), cardDisplayName(other));
        }
    } else {
        m_announcedCard.clear();
    }
    // Downloads on a card that is there: which files are gone?
    m_downloads->verifyCardEntries(true);
    m_cardPackTimer.start(60000);       // (473) backups there from before
    // (378) episodes.json that could not be written while the card was out
    if (!m_metadataDirty.isEmpty()) {
        m_metadataTimer->start();
    }
}

// --- (388, SD step 4) Files missing on the card, catch-up, delete played ------

QVariantList AppCore::cardNotices() const
{
    return m_downloads->cardNotices();
}

QVariantMap AppCore::cardNoticeFor(int podcastId) const
{
    const QVariantList all = m_downloads->cardNotices();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).toMap().value(QStringLiteral("podcastId")).toInt() == podcastId) {
            return all.at(i).toMap();
        }
    }
    return QVariantMap();
}

bool AppCore::cardPathMissing(const EpisodeRow &e) const
{
    return e.downloaded && !e.downloadPath.isEmpty() && m_downloads->isCardPath(e.downloadPath)
            && m_downloads->storageMissing(e.downloadPath);
}

void AppCore::placeRoots(QString *archive, QString *video) const
{
    *archive = archiveRoot();
    *video = videoRoot();
}

QString AppCore::storageOf(const EpisodeRow &e, const QString &archive, const QString &video) const
{
    if (!e.downloaded || e.downloadPath.isEmpty()) {
        return QString();
    }
    if (m_downloads->isCardPath(e.downloadPath)) {
        return QStringLiteral("card");
    }
    if (isInside(e.downloadPath, archive) || isInside(e.downloadPath, video)
            || isInside(e.downloadPath, musicRoot())) {     // (416)
        return QStringLiteral("music");
    }
    return QStringLiteral("phone");
}

QString AppCore::storageOf(const EpisodeRow &e) const
{
    QString archive, video;
    placeRoots(&archive, &video);
    return storageOf(e, archive, video);
}

QHash<qint64, int> AppCore::podcastPlaceMasks() const
{
    QHash<qint64, int> masks;
    QString archive, video;
    placeRoots(&archive, &video);
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const QString place = storageOf(downloads.at(i), archive, video);
        if (place.isEmpty()) {
            continue;
        }
        masks[downloads.at(i).podcastId] |= place == QLatin1String("card") ? 4
                                          : place == QLatin1String("music") ? 2 : 1;
    }
    return masks;
}

bool AppCore::severalCards() const
{
    QSet<QString> ids;
    const QHash<QString, QString> known = m_cards->knownUuids();
    for (QHash<QString, QString>::const_iterator it = known.constBegin(); it != known.constEnd(); ++it) {
        ids.insert(it.key());
    }
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).kind == QLatin1String("card")) {
            ids.insert(cards.at(i).id);
        }
    }
    return ids.size() > 1;
}

int AppCore::episodesOnMissingCard() const
{
    int count = 0;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        if (cardPathMissing(downloads.at(i))) {
            ++count;
        }
    }
    return count;
}

int AppCore::missingCardEpisodes(int podcastId) const
{
    if (podcastId <= 0) {
        return 0;       // -1 would mean all podcasts
    }
    int count = 0;
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        if (cardPathMissing(downloads.at(i))) {
            ++count;
        }
    }
    return count;
}

bool AppCore::cardFileBytes(const QString &path, qint64 episodeId, qint64 *bytes) const
{
    if (!m_downloads->isCardPath(path)) {
        return false;
    }
    *bytes = m_downloads->cardFileSize(episodeId);
    return true;
}

void AppCore::verifyCardNow()
{
    m_downloads->verifyCardEntries(true);
}

void AppCore::rescanCardEntries(int podcastId)
{
    if (moveBlocks(podcastId)) {     // (398, 14c d)
        return;
    }
    m_downloads->rescanCardEntries(podcastId);
}

void AppCore::removeMissingCardEntries(int podcastId)
{
    const int removed = m_downloads->removeMissingCardEntries(podcastId);
    emit dataChanged();
    emitMessage(tr("%n entries removed", "", removed));
}

QList<EpisodeRow> AppCore::formerCardRows() const
{
    QList<EpisodeRow> rows;
    const QString chosen = m_database->setting(QStringLiteral("downloads.cardId"));
    if (chosen.isEmpty()) {
        return rows;    // no card chosen yet: nothing counts as "former"
    }
    // (401g review) Before the first card scan the list is empty and every
    // card would look "not inserted": nothing counts then
    if (!m_cards->firstScanDone()) {
        return rows;
    }
    // Cards inserted now (also one with another UUID or not answering): their
    // entries are never "former" - a card that is only out for a while is the
    // chosen one, and a card in the slot is handled by the card-change question
    QSet<QString> present;
    QStringList mounts;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).mounted) {
            present.insert(cards.at(i).id);
        }
    }
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (e.downloadPath.isEmpty()) {
            continue;
        }
        const QString id = m_cards->idForPath(e.downloadPath);
        if (!id.isEmpty() && id != chosen && !present.contains(id)) {
            rows.append(e);
        }
    }
    return rows;
}

int AppCore::formerCardEntries() const
{
    return int(formerCardRows().size());
}

void AppCore::removeFormerCardEntries()
{
    // Counted again now: the card list may have changed since the page showed it
    const QList<EpisodeRow> rows = formerCardRows();
    QList<qint64> cleared;
    QSet<qint64> podcasts;
    for (int i = 0; i < rows.size(); ++i) {
        const EpisodeRow &e = rows.at(i);
        // The card is not there, so the file cannot be played or written; an
        // active download stays (the same rule as decideNewCard)
        if (!m_downloads->isActive(e.id) && m_database->clearDownload(e.id)) {
            cleared.append(e.id);
            podcasts.insert(e.podcastId);
        }
    }
    for (int i = 0; i < cleared.size(); ++i) {
        emit episodeChanged(int(cleared.at(i)));
        setCardKept(cleared.at(i), false);
    }
    for (QSet<qint64>::const_iterator it = podcasts.constBegin(); it != podcasts.constEnd(); ++it) {
        markFoldersChanged(*it);
    }
    m_downloads->forgetCardNotices(podcasts);
    qInfo("Former memory cards: %d of %d entries removed by the user", int(cleared.size()), int(rows.size()));
    emit dataChanged();
    emitMessage(tr("%n entries removed", "", int(cleared.size())));
}

void AppCore::deleteCardPlayed()
{
    if (moveBlocks(0)) {     // (398, Opus review)
        return;
    }
    // The same rules as the tile on the Downloads page (cleanup, dry run);
    // the files are deleted by a worker
    const CleanupResult r = m_downloads->cleanup(0, archiveRoot(), m_currentEpisode, podcastCleanupDays(), true, true);
    if (r.cardIds.isEmpty()) {
        emitMessage(tr("No played downloads on the memory card"));
        return;
    }
    m_downloads->deleteCardFiles(r.cardIds);
}

void AppCore::cardCatchUp()
{
    // Only what was due by the normal rules anyway: interrupted downloads
    // (downloads.resume) and the automatic downloads of updates that came
    // while the card was out - one podcast after the other, no queue stored
    qInfo("Memory card is back - catch-up: %d podcasts with skipped auto-download", int(m_autoWaitingCard.size()));
    resumeDownloads();
    m_catchUp = m_autoWaitingCard.keys();
    if (!m_catchUp.isEmpty()) {
        QTimer::singleShot(0, this, &AppCore::catchUpNextPodcast);
    }
}

void AppCore::catchUpNextPodcast()
{
    if (m_catchUp.isEmpty()) {
        return;
    }
    const qint64 id = m_catchUp.takeFirst();
    const int count = m_autoWaitingCard.take(id);
    if (count > 0 && m_database->podcast(id).id) {
        autoDownload(id, count);
    }
    if (!m_catchUp.isEmpty()) {
        QTimer::singleShot(1500, this, &AppCore::catchUpNextPodcast);
    }
}

void AppCore::testCardWrite(const QString &cardId)
{
    // Only a card of the last scan, at its own mount point - QML cannot make
    // us write elsewhere
    m_cards->requestWriteTest(cardId);
}

// --- (392, SD step 6) Location choice, storage page, rescan -----------------

const QSet<qint64> &AppCore::cardKept() const
{
    if (!m_cardKeptLoaded) {
        m_cardKeptLoaded = true;
        const QStringList ids = m_database->setting(QStringLiteral("cards.kept")).split(QLatin1Char(','), QString::SkipEmptyParts);
        for (int i = 0; i < ids.size(); ++i) {
            m_cardKeptIds.insert(ids.at(i).toLongLong());
        }
    }
    return m_cardKeptIds;
}

void AppCore::setCardKept(qint64 episodeId, bool kept)
{
    cardKept();
    if (kept == m_cardKeptIds.contains(episodeId)) {
        return;
    }
    if (kept) {
        m_cardKeptIds.insert(episodeId);
    } else {
        m_cardKeptIds.remove(episodeId);
    }
    QStringList ids;
    for (QSet<qint64>::const_iterator it = m_cardKeptIds.constBegin(); it != m_cardKeptIds.constEnd(); ++it) {
        ids.append(QString::number(*it));
    }
    m_database->setSetting(QStringLiteral("cards.kept"), ids.join(QLatin1Char(',')));
}

void AppCore::markCardKept(const EpisodeRow &e)
{
    // archiveFile as for a kept file in Music (the "kept" mark of the rows,
    // cleanup skips it), the own list for isKept
    m_database->setArchiveFile(e.id, QFileInfo(e.downloadPath).fileName());
    setCardKept(e.id, true);
}

// --- (398b, Thomas 25 Nov) Kept by hand, "Stop keeping" ----------------------
// archiveFile marks "Keep" and the archive copies (Archiver, import) alike;
// only the downloads kept with "Keep" may become normal downloads again.
// The memory card has its own list since 392 (cards.kept, only set by
// "Keep"); the Music and Videos folders get one here ("kept.byHand"). Older
// keeps have no entry: they stay kept (an archive copy could not be told
// apart). A podcast's archiveFolder says nothing here: "Keep" of a file on
// the phone sets it too (Archiver::ensureFolderName).

const QSet<qint64> &AppCore::keptByHand() const
{
    if (!m_keptByHandLoaded) {
        m_keptByHandLoaded = true;
        const QStringList ids = m_database->setting(QStringLiteral("kept.byHand")).split(QLatin1Char(','), QString::SkipEmptyParts);
        for (int i = 0; i < ids.size(); ++i) {
            m_keptByHandIds.insert(ids.at(i).toLongLong());
        }
    }
    return m_keptByHandIds;
}

// (434) Files of another app taken over where they lie ("import.inPlace")
const QSet<qint64> &AppCore::keptInPlace() const
{
    if (!m_keptInPlaceLoaded) {
        m_keptInPlaceLoaded = true;
        const QStringList ids = m_database->setting(QStringLiteral("import.inPlace")).split(QLatin1Char(','), QString::SkipEmptyParts);
        for (int i = 0; i < ids.size(); ++i) {
            m_keptInPlaceIds.insert(ids.at(i).toLongLong());
        }
    }
    return m_keptInPlaceIds;
}

void AppCore::setKeptInPlace(qint64 episodeId, bool kept, bool save)
{
    keptInPlace();
    if (kept == m_keptInPlaceIds.contains(episodeId)) {
        return;
    }
    if (kept) {
        m_keptInPlaceIds.insert(episodeId);
    } else {
        m_keptInPlaceIds.remove(episodeId);
    }
    m_keptInPlaceDirty = true;
    if (save) {
        saveKeptInPlace();
    }
}

void AppCore::saveKeptInPlace()
{
    if (!m_keptInPlaceDirty) {
        return;
    }
    m_keptInPlaceDirty = false;
    QStringList ids;
    QSet<qint64> stale;
    for (QSet<qint64>::const_iterator it = m_keptInPlaceIds.constBegin(); it != m_keptInPlaceIds.constEnd(); ++it) {
        if (!m_database->episode(*it).id) {
            stale.insert(*it);
            continue;
        }
        ids.append(QString::number(*it));
    }
    m_keptInPlaceIds.subtract(stale);
    m_database->setSetting(QStringLiteral("import.inPlace"), ids.join(QLatin1Char(',')));
}

void AppCore::setKeptByHand(qint64 episodeId, bool kept, bool save)
{
    keptByHand();
    if (kept == m_keptByHandIds.contains(episodeId)) {
        return;
    }
    if (kept) {
        m_keptByHandIds.insert(episodeId);
    } else {
        m_keptByHandIds.remove(episodeId);
    }
    m_keptByHandDirty = true;
    if (save) {
        saveKeptByHand();
    }
}

// (398b, review) Written once after a loop (save = false in it)
void AppCore::saveKeptByHand()
{
    if (!m_keptByHandDirty) {
        return;
    }
    m_keptByHandDirty = false;
    // Entries of episodes that are gone go with the write
    QStringList ids;
    QSet<qint64> stale;
    for (QSet<qint64>::const_iterator it = m_keptByHandIds.constBegin(); it != m_keptByHandIds.constEnd(); ++it) {
        if (!m_database->episode(*it).id) {
            stale.insert(*it);
            continue;
        }
        ids.append(QString::number(*it));
    }
    m_keptByHandIds.subtract(stale);
    m_database->setSetting(QStringLiteral("kept.byHand"), ids.join(QLatin1Char(',')));
}

// (398c, Thomas 26 Nov) Every kept download can stop being kept. What it is:
// by hand ("Keep": the lists above), an archive copy (the podcast has the
// mark "podcast.<id>.archiveCopy", set by "Copy podcast to archive folder"
// and by the import, and by the migration below for older ones), or not
// checked yet (the migration is waiting for a memory card). The card list
// counts for a file on the card only (an archive run may have copied it
// elsewhere); "Copy podcast to archive folder" clears the Music list of the
// podcast (archivePodcast).
int AppCore::keptKind(const EpisodeRow &e) const
{
    if (!e.id || !e.downloaded || !isKept(e)) {
        return NotKept;
    }
    const bool cardMark = m_downloads->isCardPath(e.downloadPath) && cardKept().contains(e.id)
                          && !isInside(e.downloadPath, archiveRoot());     // an archive folder on the card
    if (cardMark || keptByHand().contains(e.id) || keptInPlace().contains(e.id)) {
        return KeptByHandKind;
    }
    if (m_database->setting(QStringLiteral("podcast.%1.archiveCopy").arg(e.podcastId)) == QLatin1String("1")) {
        return ArchiveCopyKind;
    }
    // Not by hand and not marked: after the migration only an archive copy
    // can be left (kept to the safe side), before it nobody knows
    return keepMigrated() ? ArchiveCopyKind : UncheckedKind;
}

bool AppCore::keepMigrated() const
{
    return m_database->setting(QStringLiteral("migrate.keeps")) == QLatin1String("1");
}

void AppCore::markArchiveCopy(qint64 podcastId)
{
    m_database->setSetting(QStringLiteral("podcast.%1.archiveCopy").arg(podcastId), QStringLiteral("1"));
}


// --- (398c) Migration: archive copy or kept by hand? --------------------------
// Downloads kept before 398b have no mark. "feed.xml" is written only by
// "Copy podcast to archive folder" (and comes with an import), so a kept
// file whose folder (or the podcast's archive folder) has one is an archive
// copy, any other one was kept by hand. The folders are looked at in a
// worker (a memory card must not be touched in the GUI thread); a file that
// is not there (card out) is left for the next start.

namespace {

struct KeepProbe
{
    qint64 episodeId = 0;
    qint64 podcastId = 0;
    QString file;
    QStringList folders;
    bool postpone = false;      // the archive folder is on a card that is not there
};

class KeepProbeJob : public QRunnable
{
public:
    KeepProbeJob(AppCore *target, const QList<KeepProbe> &probes) : m_target(target), m_probes(probes) {}
    void run() override
    {
        QVariantList results;
        for (int i = 0; i < m_probes.size(); ++i) {
            const KeepProbe &probe = m_probes.at(i);
            int status = 0;     // 0 = not known (file not there), 1 = by hand, 2 = archive copy
            if (!probe.postpone && QFileInfo(probe.file).exists()) {
                status = 1;
                for (int f = 0; f < probe.folders.size() && status == 1; ++f) {
                    // (review) An archive of a dead feed has no feed.xml, but
                    // the cover the archive saves (a kept file never adds one)
                    if (QFileInfo(probe.folders.at(f) + QLatin1String("/feed.xml")).exists()
                            || !QDir(probe.folders.at(f)).entryList(QStringList() << QStringLiteral("cover.*"),
                                                                    QDir::Files).isEmpty()) {
                        status = 2;
                    }
                }
            }
            QVariantMap map;
            map.insert(QStringLiteral("episode"), probe.episodeId);
            map.insert(QStringLiteral("podcast"), probe.podcastId);
            map.insert(QStringLiteral("file"), probe.file);
            map.insert(QStringLiteral("status"), status);
            results.append(map);
        }
        if (m_target) {
            QMetaObject::invokeMethod(m_target.data(), "onKeepMigrated", Qt::QueuedConnection,
                                      Q_ARG(QVariantList, results));
        }
    }
private:
    QPointer<AppCore> m_target;
    QList<KeepProbe> m_probes;
};

} // namespace

void AppCore::startKeepMigration()
{
    if (keepMigrated() || m_keepMigrating) {
        return;
    }
    QList<KeepProbe> probes;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    QHash<qint64, QString> archiveFolders;      // podcast id -> its archive folder (read once)
    const bool archiveGone = m_downloads->storageMissing(archiveRoot());
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (!isKept(e) || keptByHand().contains(e.id)) {
            continue;
        }
        if (m_downloads->isCardPath(e.downloadPath) && cardKept().contains(e.id)
                && !isInside(e.downloadPath, archiveRoot())) {
            continue;       // kept by hand on the card
        }
        KeepProbe probe;
        probe.episodeId = e.id;
        probe.podcastId = e.podcastId;
        probe.file = e.downloadPath;
        probe.folders.append(QFileInfo(e.downloadPath).absolutePath());
        // The videos of an archived podcast lie in the Videos folder, its
        // feed.xml in the archive folder
        if (!archiveFolders.contains(e.podcastId)) {
            archiveFolders.insert(e.podcastId, m_database->podcast(e.podcastId).archiveFolder);
        }
        const QString folder = archiveFolders.value(e.podcastId);
        if (!folder.isEmpty()) {
            probe.folders.append(QDir::cleanPath(archiveRoot() + QLatin1Char('/') + folder));
            // (review) Nothing to see there without the card: not "by hand"
            probe.postpone = archiveGone && !isInside(e.downloadPath, archiveRoot());
        }
        probes.append(probe);
    }
    if (probes.isEmpty()) {
        m_database->setSetting(QStringLiteral("migrate.keeps"), QStringLiteral("1"));
        return;
    }
    m_keepMigrating = true;
    m_keepPool.start(new KeepProbeJob(this, probes));
}

void AppCore::onKeepMigrated(const QVariantList &results)
{
    m_keepMigrating = false;
    int hand = 0, archive = 0, later = 0;
    QSet<qint64> archivePodcasts;
    for (int i = 0; i < results.size(); ++i) {
        const QVariantMap map = results.at(i).toMap();
        const qint64 id = map.value(QStringLiteral("episode")).toLongLong();
        const int status = map.value(QStringLiteral("status")).toInt();
        // The row may have changed meanwhile (deleted, no longer kept)
        const EpisodeRow e = m_database->episode(id);
        if (!e.id || !e.downloaded || !isKept(e)) {
            continue;
        }
        // (review) Ids are reused, and an archive run or an import may have
        // come in between: the row must be the one that was looked at, and
        // nothing may undo a mark made since
        if (e.podcastId != map.value(QStringLiteral("podcast")).toLongLong()
                || e.downloadPath != map.value(QStringLiteral("file")).toString()
                || keptByHand().contains(id)) {
            ++later;
            continue;
        }
        const bool marked = m_database->setting(QStringLiteral("podcast.%1.archiveCopy").arg(e.podcastId))
                            == QLatin1String("1");
        if (status == 1 && !marked) {
            setKeptByHand(id, true, false);
            ++hand;
        } else if (status == 2 || marked) {
            archivePodcasts.insert(e.podcastId);
            ++archive;
        } else if (m_downloads->isCardPath(e.downloadPath)) {
            ++later;        // the card is out: next start
        }       // else the file is gone from the phone: not known, kept to the safe side
    }
    saveKeptByHand();
    for (QSet<qint64>::const_iterator it = archivePodcasts.constBegin(); it != archivePodcasts.constEnd(); ++it) {
        markArchiveCopy(*it);
    }
    if (later == 0) {
        m_database->setSetting(QStringLiteral("migrate.keeps"), QStringLiteral("1"));
    }
    qInfo("Keep migration: %d kept by hand, %d archive copies, %d to look at again (memory card)", hand, archive, later);
    emit dataChanged();
}

bool AppCore::canStopKeepingRow(const EpisodeRow &e) const
{
    return keptKind(e) != NotKept;
}

bool AppCore::canStopKeeping(int episodeId) const
{
    return canStopKeepingRow(m_database->episode(episodeId));
}

bool AppCore::stopKeepingRow(const EpisodeRow &e)
{
    if (!canStopKeepingRow(e)) {
        return false;
    }
    // The file stays where it is; only the marks go
    if (!m_database->setArchiveFile(e.id, QString())) {
        return false;
    }
    setCardKept(e.id, false);
    TranscriptCopies::removeFor(m_database, e.downloadPath);      // (479) it came with the keeping
    setKeptByHand(e.id, false, false);  // written by the caller (saveKeptByHand)
    setKeptInPlace(e.id, false, true);  // (434)
    setRekeep(e.id, false);             // (488) or it would be kept again
    emit episodeChanged(int(e.id));
    return true;
}

void AppCore::stopKeeping(int episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!stopKeepingRow(e)) {
        emitMessage(tr("This download stays kept"));
        return;
    }
    saveKeptByHand();
    qInfo("Keep: episode %d is a normal download again", episodeId);
    markFoldersChanged(e.podcastId);
    emit dataChanged();
    emitMessage(tr("No longer kept"));
}

int AppCore::stopKeepingPodcast(int podcastId)
{
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    int done = 0;
    for (int i = 0; i < episodes.size(); ++i) {
        if (stopKeepingRow(episodes.at(i))) {
            ++done;
        }
    }
    saveKeptByHand();
    if (done > 0) {
        qInfo("Keep: %d downloads of podcast %d are normal downloads again", done, podcastId);
        markFoldersChanged(podcastId);
        emit dataChanged();
        emitMessage(tr("%n downloads no longer kept", "", done));
    }
    return done;
}

QVariantMap AppCore::keepInfo(int podcastId, int episodeId, bool stop) const
{
    const SlowCall slow("keepInfo");
    QList<EpisodeRow> rows;
    if (episodeId > 0) {
        rows.append(m_database->episode(episodeId));
    } else {
        rows = m_database->episodes(podcastId);
    }
    return keepInfoRows(rows, stop, episodeId > 0);
}

QVariantMap AppCore::keepInfoFor(const QVariantList &episodeIds, bool stop) const
{
    QList<EpisodeRow> rows;
    for (const QVariant &v : episodeIds) {
        rows.append(m_database->episode(v.toLongLong()));
    }
    return keepInfoRows(rows, stop, false);
}

// "single": one episode, asked from its menu (the page closes the player first)
QVariantMap AppCore::keepInfoRows(const QList<EpisodeRow> &rows, bool stop, bool single) const
{
    int count = 0;
    int move = 0;       // keep: files on the phone that go to the Music folder
    int played = 0;     // stop: played ones the clean-up may take
    int archive = 0;    // (398c) stop: archive copies (or not checked yet) among them
    int archivePlayed = 0;
    int unsure = 0;     // (398c) stop: of those, not checked yet
    int moveVideos = 0;
    int playing = 0;    // (489) stop: the episode in the player is among them
    int cardAway = 0;   // (489) stop: on a memory card that is not there
    // Can a clean-up take the played ones? (review) "Delete played downloads" by hand takes
    // every podcast but those set to "never" and the ended ones, also when the automatic
    // clean-up is off. (489) Asked for each podcast of the rows
    const QHash<qint64, int> own = podcastCleanupDays();
    QHash<qint64, bool> cleanable;
    bool cleanup = false;
    const auto cleans = [&](qint64 podcastId) {
        if (!cleanable.contains(podcastId)) {
            const int days = m_database->podcast(podcastId).archived ? -1 : own.value(podcastId, 0);
            cleanable.insert(podcastId, days >= 0);
        }
        return cleanable.value(podcastId);
    };
    for (int i = 0; i < rows.size(); ++i) {
        const EpisodeRow &e = rows.at(i);
        if (e.id) {
            cleanup = cleans(e.podcastId) || cleanup;
        }
        if (stop) {
            const int kind = keptKind(e);
            if (kind != NotKept) {
                ++count;
                if (e.id == m_currentEpisode) {
                    ++playing;
                }
                if (e.id != m_currentEpisode && m_downloads->isCardPath(e.downloadPath)
                        && m_downloads->storageMissing(e.downloadPath)) {
                    ++cardAway;     // (review) counted once, as "playing" or as this
                }
                if (e.played && cleans(e.podcastId)) {
                    ++played;
                }
                if (kind != KeptByHandKind) {
                    ++archive;
                    if (e.played && cleans(e.podcastId)) {
                        ++archivePlayed;
                    }
                    if (kind == UncheckedKind) {
                        ++unsure;
                    }
                }
            }
            continue;
        }
        if (!e.id || !e.downloaded || isKept(e)) {
            continue;
        }
        const bool moves = !m_downloads->isCardPath(e.downloadPath) && !isInside(e.downloadPath, mediaRootFor(e));
        // (398b, review) All of a podcast: the episode in the player is not
        // moved (keepPodcastDownloads skips it); one episode: the page
        // closes the player first
        if (moves && !single && e.id == m_currentEpisode) {
            continue;
        }
        ++count;
        if (moves) {
            ++move;
            if (e.mimeType.startsWith(QLatin1String("video/"))) {
                ++moveVideos;   // (245) into the Videos folder
            }
        }
    }
    QVariantMap map;
    map.insert(QStringLiteral("count"), count);
    map.insert(QStringLiteral("move"), move);
    map.insert(QStringLiteral("moveVideos"), moveVideos);
    map.insert(QStringLiteral("played"), played);
    map.insert(QStringLiteral("archive"), archive);
    map.insert(QStringLiteral("archivePlayed"), archivePlayed);
    map.insert(QStringLiteral("unsure"), unsure);
    map.insert(QStringLiteral("cleanup"), cleanup);
    map.insert(QStringLiteral("playing"), playing);
    map.insert(QStringLiteral("cardAway"), cardAway);
    return map;
}

QString AppCore::storagePlace(const QString &path) const
{
    if (m_downloads->isCardPath(path)) {
        return QStringLiteral("card");
    }
    if (inMusicPlace(path, archiveRoot())) {     // (416) Music root, archive on the phone, Videos
        return QStringLiteral("music");
    }
    return QStringLiteral("phone");
}

QVariantMap AppCore::cardChoice() const
{
    QVariantMap map = cardStateMap();
    int entries = 0;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        if (m_downloads->isCardPath(downloads.at(i).downloadPath)) {
            ++entries;
        }
    }
    map.insert(QStringLiteral("used"), map.value(QStringLiteral("chosen")).toBool() || entries > 0);
    map.insert(QStringLiteral("entries"), entries);
    // (465) Of these on the chosen card; the inserted one only has its name
    map.insert(QStringLiteral("chosenEntries"), chosenCardEntries());
    map.insert(QStringLiteral("sameName"), sameNameUndecided());
    // (review) The card is a download location (global or of a podcast)
    bool location = podcastLocation(0) == QLatin1String("card");
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; !location && i < podcasts.size(); ++i) {
        location = podcastLocation(podcasts.at(i).id) == QLatin1String("card");
    }
    map.insert(QStringLiteral("location"), location);
    return map;
}

// (393) The state of the chosen card, from the card scan only (also for the
// Downloads page tile; no access to the card, no database scan)
QVariantMap AppCore::cardStateMap() const
{
    QVariantMap map;
    QString chosen = m_database->setting(QStringLiteral("downloads.cardId"));
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    RemovableMedia::Card other;
    bool pending = findOtherCard(cards, chosen, m_cards->knownUuids(), &other);
    if (pending && m_previewNewCard) {
        chosen = other.id;      // (465) as if the inserted card was chosen (cardBackInfo)
        pending = false;
    }
    QString state = QStringLiteral("none");
    QString id = chosen;
    QString name = cardFolderDisplayName(m_database->setting(QStringLiteral("downloads.cardLabel")));
    qint64 free = -1, total = -1;
    if (chosen.isEmpty()) {
        // Nothing chosen yet: the one card there is offered
        QStringList present;
        for (int i = 0; i < cards.size(); ++i) {
            if (cards.at(i).mounted && cards.at(i).ready && cards.at(i).kind == QLatin1String("card")) {
                present.append(cards.at(i).id);
                id = cards.at(i).id;
                name = cardDisplayName(cards.at(i));
                free = cards.at(i).bytesFree;
                total = cards.at(i).bytesTotal;
            }
        }
        state = present.isEmpty() ? QStringLiteral("none") : QStringLiteral("ok");
        if (present.size() != 1) {
            id.clear();
            free = -1;      // (393) two cards: no free space of "one of them"
            total = -1;
        }
    } else {
        state = QStringLiteral("missing");
        for (int i = 0; i < cards.size(); ++i) {
            const RemovableMedia::Card &c = cards.at(i);
            if (c.id != chosen || pending) {
                continue;
            }
            name = cardDisplayName(c);
            free = c.bytesFree;
            total = c.bytesTotal;
            state = !c.mounted ? QStringLiteral("missing")
                  : !c.ready ? QStringLiteral("notReady")
                  : c.readOnly ? QStringLiteral("readOnly") : QStringLiteral("ok");
        }
        if (pending) {
            state = QStringLiteral("other");
        }
    }
    if (name.isEmpty() && !id.isEmpty()) {
        name = cardFolderDisplayName(id.startsWith(QLatin1String("card:")) ? id.mid(5) : id);
    }
    map.insert(QStringLiteral("state"), state);
    map.insert(QStringLiteral("id"), id);
    map.insert(QStringLiteral("name"), name);
    map.insert(QStringLiteral("bytesFree"), double(free));
    map.insert(QStringLiteral("bytesTotal"), double(total));
    map.insert(QStringLiteral("chosen"), !chosen.isEmpty());
    if (pending) {
        map.insert(QStringLiteral("newId"), other.id);
        map.insert(QStringLiteral("newName"), cardDisplayName(other));
        map.insert(QStringLiteral("newBytes"), double(other.bytesTotal));
    }
    return map;
}

// (400) The mount point of the chosen card while it can be used, "" otherwise
QString AppCore::chosenCardMount() const
{
    const QVariantMap state = cardStateMap();
    if (state.value(QStringLiteral("state")).toString() != QLatin1String("ok")) {
        return QString();
    }
    const QString id = state.value(QStringLiteral("id")).toString();
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).id == id && cards.at(i).mounted) {
            return QDir::cleanPath(cards.at(i).mountPoint);
        }
    }
    return QString();
}

QString AppCore::cardFolder() const
{
    return CardFolder::relative();
}

bool AppCore::cardFolderShown() const
{
    if (!m_database->setting(QStringLiteral("downloads.cardId")).isEmpty()
            || podcastLocation(0) == QLatin1String("card")) {
        return true;
    }
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (podcastLocation(podcasts.at(i).id) == QLatin1String("card")) {
            return true;
        }
    }
    return false;
}

// (407) A medium mounted below /run/media that is neither a card nor a USB
// stick (kind "other"), not the chosen card
QVariantMap AppCore::unrecognizedMedium() const
{
    QVariantMap map;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &c = cards.at(i);
        if (c.mounted && c.ready && c.kind == QLatin1String("other")) {
            map.insert(QStringLiteral("kind"), c.kind);
            map.insert(QStringLiteral("device"), c.device);
            break;
        }
    }
    return map;
}

QString AppCore::cardFolderBlocked() const
{
    if (m_mover->isRunning()) {
        return QStringLiteral("busyMove");
    }
    if (!m_downloads->pendingIds().isEmpty()) {
        return QStringLiteral("busyDownloads");
    }
    const QString state = cardStateMap().value(QStringLiteral("state")).toString();
    if (state == QLatin1String("ok")) {
        return chosenCardMount().isEmpty() ? QStringLiteral("cardMissing") : QString();
    }
    // (407) Nothing there that counts as a card, but a medium of an unknown
    // kind is mounted: say that, not "not inserted"
    if ((state == QLatin1String("none") || state == QLatin1String("missing"))
            && !unrecognizedMedium().isEmpty()) {
        return QStringLiteral("cardUnrecognized");
    }
    return state == QLatin1String("other") ? QStringLiteral("cardOther")
         : state == QLatin1String("readOnly") ? QStringLiteral("cardReadOnly")
         : state == QLatin1String("notReady") ? QStringLiteral("cardNotReady")
         : state == QLatin1String("none") ? QStringLiteral("cardNone")
                                          : QStringLiteral("cardMissing");
}

QVariantMap AppCore::checkCardFolder(const QString &input) const
{
    QVariantMap map;
    QString clean;
    QString error = CardFolder::check(input, &clean);
    const QString current = CardFolder::relative();
    const QString mount = chosenCardMount();
    if (error.isEmpty()) {
        if (clean == current) {
            error = QStringLiteral("unchanged");
        } else if (clean.compare(current, Qt::CaseInsensitive) == 0) {
            // (Gemini) vfat: the same folder - never "moved" onto itself
            error = QStringLiteral("caseOnly");
        } else if (!mount.isEmpty()) {
            // Not the archive or videos folder, not inside or above them
            const QString candidate = QDir::cleanPath(mount + QLatin1Char('/') + clean);
            const QString roots[2] = { QDir::cleanPath(archiveRoot()), QDir::cleanPath(videoRoot()) };
            for (int i = 0; i < 2 && error.isEmpty(); ++i) {
                if (roots[i].compare(candidate, Qt::CaseInsensitive) == 0
                        || roots[i].startsWith(candidate + QLatin1Char('/'), Qt::CaseInsensitive)
                        || candidate.startsWith(roots[i] + QLatin1Char('/'), Qt::CaseInsensitive)) {
                    error = QStringLiteral("archive");
                }
            }
        }
        // (478) A folder of the user with audiobooks, on this card or on any other one (also one
        // that is out): the downloads may go to that card later
        const QStringList bookFolders = LocalFolders::roots();
        for (int i = 0; error.isEmpty() && i < bookFolders.size(); ++i) {
            const QString card = RemovableMedia::volumeOf(bookFolders.at(i), RemovableMedia::mountRoots());
            if (!card.isEmpty() && LocalFolders::overlaps(QDir::cleanPath(card) + QLatin1Char('/') + clean)) {
                error = QStringLiteral("books");
            }
        }
        if (error.isEmpty() && !mount.isEmpty() && LocalFolders::overlaps(mount + QLatin1Char('/') + clean)) {
            error = QStringLiteral("books");
        }
    }
    map.insert(QStringLiteral("ok"), error.isEmpty());
    map.insert(QStringLiteral("error"), error);
    map.insert(QStringLiteral("clean"), clean);
    map.insert(QStringLiteral("path"), mount.isEmpty() || clean.isEmpty() ? QString()
                                                                          : mount + QLatin1Char('/') + clean);
    return map;
}

bool AppCore::setCardFolder(const QString &input)
{
    if (!cardFolderBlocked().isEmpty()) {
        return false;
    }
    const QVariantMap check = checkCardFolder(input);
    if (!check.value(QStringLiteral("ok")).toBool()) {
        return false;
    }
    const QString clean = check.value(QStringLiteral("clean")).toString();
    const QString before = CardFolder::relative();
    // (400, review) The earlier folders: files there are offered for moving
    QStringList previous = m_database->setting(QStringLiteral("card.previousFolders"))
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
    previous.removeAll(clean);
    if (!previous.contains(before, Qt::CaseInsensitive)) {
        previous.append(before);
    }
    while (previous.size() > 10) {
        previous.removeFirst();
    }
    m_database->setSetting(QStringLiteral("card.previousFolders"), previous.join(QLatin1Char('\n')));
    m_database->setSetting(QStringLiteral("card.folder"), clean);
    CardFolder::setPrevious(previous);
    CardFolder::setRelative(clean);
    // (review) No folder names in the log (they may be private): only the depth
    qInfo("Card folder changed (now %d folder levels, %d earlier folders)",
          CardFolder::relative().count(QLatin1Char('/')) + 1, previous.size());
    emit settingsChanged();
    return true;
}

QString AppCore::cardRelativePath(const QString &folder) const
{
    const QString mount = chosenCardMount();
    QString clean = folder;
    if (clean.startsWith(QLatin1String("file://"))) {
        clean = QUrl(clean).toLocalFile();
    }
    clean = QDir::cleanPath(clean);
    if (mount.isEmpty() || !clean.startsWith(mount + QLatin1Char('/'))) {
        return QString();
    }
    return clean.mid(mount.size() + 1);
}

void AppCore::decideNewCard(bool removeOld)
{
    const QString chosen = m_database->setting(QStringLiteral("downloads.cardId"));
    RemovableMedia::Card other;
    if (!findOtherCard(m_cards->snapshot(), chosen, m_cards->knownUuids(), &other)) {
        // (405) The card was taken out again while the question was open
        emitMessage(tr("The new memory card is no longer there – nothing was changed"));
        return;
    }
    if (removeOld) {
        // Only the entries: the files on the old card stay where they are
        const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
        QList<qint64> cleared;
        for (int i = 0; i < downloads.size(); ++i) {
            const EpisodeRow &e = downloads.at(i);
            // (401f, test 4.359 session) The episode in the player too: the old card
            // is not there (that is why this question was asked), so its file
            // cannot be played; kept, the entry could never be removed ("Memory
            // card not available - the download stays") and showed "1 episode unavailable"
            if (m_downloads->isCardPath(e.downloadPath) && m_cards->idForPath(e.downloadPath) == chosen
                    && !m_downloads->isActive(e.id)
                    && m_database->clearDownload(e.id)) {
                cleared.append(e.id);
            }
        }
        QSet<qint64> podcasts;
        for (int i = 0; i < cleared.size(); ++i) {
            emit episodeChanged(int(cleared.at(i)));
            setCardKept(cleared.at(i), false);
        }
        for (int i = 0; i < downloads.size(); ++i) {
            if (cleared.contains(downloads.at(i).id)) {
                podcasts.insert(downloads.at(i).podcastId);
            }
        }
        for (QSet<qint64>::const_iterator it = podcasts.constBegin(); it != podcasts.constEnd(); ++it) {
            markFoldersChanged(*it);
        }
        // (review) Notices about files missing on the old card are moot now
        m_downloads->forgetCardNotices(podcasts);
        qInfo("New memory card: %d entries of the old card removed", int(cleared.size()));
    }
    applyNewCard(other.id, other.uuid, cardDisplayName(other), true);
    // What waited for the card (interrupted and automatic downloads)
    cardCatchUp();
}

// (465, review) The inserted card has the name of the chosen one, which still has downloads: with it
// their entries would point here and count as missing - only the question about the card decides that
bool AppCore::sameNameUndecided() const
{
    const QString chosen = m_database->setting(QStringLiteral("downloads.cardId"));
    RemovableMedia::Card other;
    return findOtherCard(m_cards->snapshot(), chosen, m_cards->knownUuids(), &other)
            && other.id == chosen && chosenCardEntries() > 0;
}

bool AppCore::useNewCard()
{
    RemovableMedia::Card other;
    if (!findOtherCard(m_cards->snapshot(), m_database->setting(QStringLiteral("downloads.cardId")),
                       m_cards->knownUuids(), &other)) {
        return true;
    }
    if (m_mover->isRunning()) {
        emitMessage(tr("Another move is running"));
        return false;
    }
    if (moveHindered()) {
        return false;
    }
    if (sameNameUndecided()) {
        emit cardDecisionNeeded();
        return false;
    }
    applyNewCard(other.id, other.uuid, cardDisplayName(other), false);
    // The downloads that waited for a card start after the move (a podcast that is downloading
    // cannot be moved); without a move a minute later
    m_catchUpAfterMove = true;
    QTimer::singleShot(60000, this, &AppCore::catchUpLater);
    return true;
}

void AppCore::catchUpLater()
{
    if (m_catchUpAfterMove && !m_mover->isRunning()) {
        m_catchUpAfterMove = false;
        if (!newCardPending() && !chosenCardMount().isEmpty()) {
            cardCatchUp();
        }
    }
}

void AppCore::applyNewCard(const QString &id, const QString &uuid, const QString &name, bool say)
{
    const QString chosen = m_database->setting(QStringLiteral("downloads.cardId"));
    // The same folder name with another UUID is this card from now on
    if (id == chosen && !uuid.isEmpty()) {
        QHash<QString, QString> known = m_cards->knownUuids();
        known.insert(id, uuid);
        m_cards->setKnownUuids(known);
        QStringList lines;
        for (QHash<QString, QString>::const_iterator it = known.constBegin(); it != known.constEnd(); ++it) {
            lines.append(it.key() + QLatin1Char('\t') + it.value());
        }
        m_database->setSetting(QStringLiteral("cards.known"), lines.join(QLatin1Char('\n')));
    }
    m_database->setSetting(QStringLiteral("downloads.cardId"), id);
    m_database->setSetting(QStringLiteral("downloads.cardLabel"), name);
    m_announcedCard.clear();
    qInfo("Memory card for the downloads is now %s", qPrintable(id));
    m_downloads->verifyCardEntries(true);
    emit settingsChanged();
    emit dataChanged();
    if (say) {
        emitMessage(tr("Downloads now go to %1").arg(name));
    }
}

QVariantMap AppCore::storageData()
{
    QVariantMap summary;
    const char *places[] = {"phone", "music", "card"};
    for (int i = 0; i < 3; ++i) {
        QVariantMap one;
        one.insert(QStringLiteral("count"), 0);
        one.insert(QStringLiteral("bytes"), 0.0);
        summary.insert(QLatin1String(places[i]), one);
    }
    QHash<qint64, QVariantMap> byPodcast;
    QList<qint64> order;
    int kept = 0;
    int total = 0;
    int estimated = 0;
    int earlier = 0;
    // (424) The same count as the clean-up page and the Downloads page: "kept or archived" (a file
    // of an archived podcast is archived, whether it was marked or not)
    QSet<qint64> archivedPodcasts;
    {
        const QList<PodcastRow> all = m_database->podcasts();
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).archived) {
                archivedPodcasts.insert(all.at(i).id);
            }
        }
    }
    m_downloads->reconcile(0);
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (!e.downloaded || e.downloadPath.isEmpty()) {
            continue;
        }
        qint64 bytes = 0;
        const bool onCard = cardFileBytes(e.downloadPath, e.id, &bytes);
        if (onCard) {
            if (bytes < 0) {
                ++estimated;
                bytes = qMax<qint64>(0, e.fileSize);
            }
        } else {
            bytes = QFileInfo(e.downloadPath).size();
        }
        const QString place = storagePlace(e.downloadPath);
        QVariantMap one = summary.value(place).toMap();
        one.insert(QStringLiteral("count"), one.value(QStringLiteral("count")).toInt() + 1);
        one.insert(QStringLiteral("bytes"), one.value(QStringLiteral("bytes")).toDouble() + double(bytes));
        summary.insert(place, one);
        // (394) Kept episodes count in the podcast rows too (with their own
        // number), so the rows add up to the places above
        const bool isKeptEpisode = isKept(e);
        const bool inArchivedPodcast = !isKeptEpisode && archivedPodcasts.contains(e.podcastId);
        if (isKeptEpisode || inArchivedPodcast) {
            ++kept;
        }
        ++total;
        if (!byPodcast.contains(e.podcastId)) {
            QVariantMap row;
            row.insert(QStringLiteral("podcastId"), int(e.podcastId));
            row.insert(QStringLiteral("title"), e.podcastTitle);
            byPodcast.insert(e.podcastId, row);
            order.append(e.podcastId);
        }
        QVariantMap &row = byPodcast[e.podcastId];
        const QString cKey = place + QStringLiteral("Count");
        const QString bKey = place + QStringLiteral("Bytes");
        row.insert(cKey, row.value(cKey).toInt() + 1);
        row.insert(bKey, row.value(bKey).toDouble() + double(bytes));
        if (isKeptEpisode) {
            row.insert(QStringLiteral("keptCount"), row.value(QStringLiteral("keptCount")).toInt() + 1);
            // (435, device test) per place too: the row of a podcast in several places shows it
            const QString kKey = place + QStringLiteral("Kept");
            row.insert(kKey, row.value(kKey).toInt() + 1);
        }
        if (inArchivedPodcast) {
            row.insert(QStringLiteral("archivedCount"), row.value(QStringLiteral("archivedCount")).toInt() + 1);
            const QString aKey = place + QStringLiteral("Archived");
            row.insert(aKey, row.value(aKey).toInt() + 1);
        }
        // (401b) On the card, but in an earlier card folder
        if (place == QLatin1String("card") && cardFolderOf(e.downloadPath) == QLatin1String("earlier")) {
            ++earlier;
            row.insert(QStringLiteral("earlierCount"), row.value(QStringLiteral("earlierCount")).toInt() + 1);
        }
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(order.begin(), order.end(), [&](qint64 a, qint64 b) {
        return collator.compare(byPodcast.value(a).value(QStringLiteral("title")).toString(),
                                byPodcast.value(b).value(QStringLiteral("title")).toString()) < 0;
    });
    QVariantList rows;
    for (int i = 0; i < order.size(); ++i) {
        rows.append(byPodcast.value(order.at(i)));
    }
    QVariantMap map;
    map.insert(QStringLiteral("summary"), summary);
    map.insert(QStringLiteral("rows"), rows);
    map.insert(QStringLiteral("kept"), kept);
    map.insert(QStringLiteral("total"), total);
    map.insert(QStringLiteral("estimated"), estimated);
    map.insert(QStringLiteral("cardEarlier"), earlier);
    map.insert(QStringLiteral("cardFolder"), CardFolder::relative());
    return map;
}

QVariantMap AppCore::podcastStorage(int podcastId)
{
    const SlowCall slow("podcastStorage");
    QVariantMap map;
    const char *places[] = {"phone", "music", "card"};
    int count[3] = {0, 0, 0};
    double bytes[3] = {0, 0, 0};
    m_downloads->reconcile(podcastId);
    const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (!e.downloaded || e.downloadPath.isEmpty()) {
            continue;
        }
        qint64 size = 0;
        if (!cardFileBytes(e.downloadPath, e.id, &size)) {
            size = QFileInfo(e.downloadPath).size();
        } else if (size < 0) {
            size = qMax<qint64>(0, e.fileSize);    // not measured yet (as storageData)
        }
        const QString place = storagePlace(e.downloadPath);
        for (int k = 0; k < 3; ++k) {
            if (place == QLatin1String(places[k])) {
                ++count[k];
                bytes[k] += double(qMax<qint64>(0, size));
            }
        }
    }
    for (int k = 0; k < 3; ++k) {
        map.insert(QLatin1String(places[k]) + QStringLiteral("Count"), count[k]);
        map.insert(QLatin1String(places[k]) + QStringLiteral("Bytes"), bytes[k]);
    }
    const QVariantMap choice = cardChoice();
    const QString state = choice.value(QStringLiteral("state")).toString();
    map.insert(QStringLiteral("cardMissing"), state == QLatin1String("missing") || state == QLatin1String("notReady")
                                              || state == QLatin1String("other"));
    map.insert(QStringLiteral("cardReadOnly"), state == QLatin1String("readOnly"));
    map.insert(QStringLiteral("cardName"), choice.value(QStringLiteral("name")));
    return map;
}

QString AppCore::exampleFileName(int podcastId)
{
    // One row only (the newest episode); no file is looked at
    const QList<EpisodeRow> newest = m_database->episodes(podcastId, 1);
    if (newest.isEmpty()) {
        return QString();
    }
    return FileNames::fitBytes(FileNames::forEpisode(newest.first()), 220);
}

bool AppCore::cardDecisionPending() const
{
    return newCardPending();
}

bool AppCore::episodeOnCard(int episodeId) const
{
    const EpisodeRow e = m_database->episode(episodeId);
    return e.id && e.downloaded && m_downloads->isCardPath(e.downloadPath);
}

QString AppCore::locationOf(int podcastId) const
{
    return podcastLocation(podcastId);
}

void AppCore::setPodcastLocation(int podcastId, const QString &value)
{
    // (398, 17.1) Not while its downloads are being moved
    if (moveBlocks(podcastId)) {
        return;
    }
    const bool valid = value == QLatin1String("phone") || value == QLatin1String("music")
            || value == QLatin1String("card");
    m_database->setSetting(QStringLiteral("podcast.%1.location").arg(podcastId), valid ? value : QString());
    // The old switch is replaced by this choice
    m_database->setSetting(QStringLiteral("podcast.%1.inMusic").arg(podcastId), QString());
    // A card chosen for the first time: this card from now on
    if (value == QLatin1String("card") && m_database->setting(QStringLiteral("downloads.cardId")).isEmpty()) {
        migrateCardId();
    }
    emit settingsChanged();
}

void AppCore::setDownloadLocation(const QString &value)
{
    if (value != QLatin1String("phone") && value != QLatin1String("music") && value != QLatin1String("card")) {
        return;
    }
    m_database->setSetting(QStringLiteral("downloads.location"), value);
    m_database->setSetting(QStringLiteral("downloads.inMusic"),
                           value == QLatin1String("music") ? QStringLiteral("1") : QStringLiteral("0"));
    if (value == QLatin1String("card") && m_database->setting(QStringLiteral("downloads.cardId")).isEmpty()) {
        migrateCardId();
    }
    emit settingsChanged();
}

// (451) A place of their own: podcast.<id>.location or the old podcast.<id>.inMusic
static bool hasOwnLocation(Database *db, qint64 podcastId)
{
    return !db->setting(QStringLiteral("podcast.%1.location").arg(podcastId)).isEmpty()
            || !db->setting(QStringLiteral("podcast.%1.inMusic").arg(podcastId)).isEmpty();
}

int AppCore::podcastsWithOwnLocation() const
{
    int count = 0;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        // Ended podcasts are not moved (their files are protected), so they do not count
        if (!podcasts.at(i).archived && hasOwnLocation(m_database, podcasts.at(i).id)) {
            ++count;
        }
    }
    return count;
}

bool AppCore::setLocationForAll(const QString &value, bool includeOwn)
{
    if (value != QLatin1String("phone") && value != QLatin1String("music") && value != QLatin1String("card")) {
        return false;
    }
    if (moveBlocks(0)) {
        return false;
    }
    if (includeOwn) {
        // Back to "as global": the places of their own are cleared (setPodcastLocation does the same
        // per podcast); settingsChanged comes once, from setDownloadLocation
        const QList<PodcastRow> podcasts = m_database->podcasts();
        for (int i = 0; i < podcasts.size(); ++i) {
            const PodcastRow &p = podcasts.at(i);
            if (!p.archived && hasOwnLocation(m_database, p.id)) {
                m_database->setSetting(QStringLiteral("podcast.%1.location").arg(p.id), QString());
                m_database->setSetting(QStringLiteral("podcast.%1.inMusic").arg(p.id), QString());
            }
        }
    }
    setDownloadLocation(value);
    return true;
}

void AppCore::rescanFolder(int podcastId)
{
    if (moveBlocks(podcastId)) {     // (398, 14c d)
        return;
    }
    if (m_relink.active) {
        emitMessage(tr("The files are still being looked for after the restore"));     // (464)
        return;
    }
    // The memory card is looked at by a worker (never from here); its
    // result comes with rescanFinished. (review) Phone and Music folder are
    // looked at as well: a podcast may have files in more than one place
    bool cardToo = podcastLocation(podcastId) == QLatin1String("card");
    {
        const QList<EpisodeRow> downloads = m_database->episodes(podcastId, -1, Database::Downloaded);
        for (int i = 0; !cardToo && i < downloads.size(); ++i) {
            cardToo = m_downloads->isCardPath(downloads.at(i).downloadPath);
        }
    }
    const PodcastRow podcast = m_database->podcast(podcastId);
    if (cardToo) {
        m_downloads->rescanCardEntries(podcastId, podcast.id ? cardLookFor(podcast) : CardLookFor());
    }
    int removed = 0;
    int found = 0;
    if (podcast.id) {
        found = relinkPhone(podcast, &removed);
    } else {
        removed = qMax(0, m_downloads->reconcile(podcastId, true));
        m_downloads->dismissVanished(podcastId);
    }
    qInfo("Rescan of podcast %d: %d files found, %d entries without a file removed", podcastId, found, removed);
    m_rescanPhoneChanged = cardToo ? found + removed : 0;
    if (found > 0) {
        takeKeptBack();     // (464)
        takeKeptLeft(podcastId);    // (482)
    }
    if (found > 0 || removed > 0) {
        markFoldersChanged(podcastId);
        emit dataChanged();
        emitMessage(tr("Rescan: %n files found, %1 missing ones removed from Downloads", "", found).arg(removed));
    } else if (!cardToo) {
        emitMessage(tr("Rescan: nothing changed"));     // the card rescan has its own message
    }
}

// (401e) The memory card: files put into the podcast's folder by hand.
// Two episodes without a download whose names are the same after the cut
// for vfat (the same title on one day): a file of that name cannot be
// told apart, so for them only the name with the episode number counts
// (as the download names the second one). The folder name is only
// looked at, never saved (saved, it would switch the Music folder on)
CardLookFor AppCore::cardLookFor(const PodcastRow &podcast) const
{
    const QList<EpisodeRow> all = m_database->episodes(podcast.id);
    QHash<QString, int> cardSame;
    for (int i = 0; i < all.size(); ++i) {
        if (!all.at(i).downloaded && !all.at(i).url.isEmpty()) {
            ++cardSame[FileNames::fitBytes(FileNames::forEpisode(all.at(i)), 220)
                       .normalized(QString::NormalizationForm_C).toLower()];
        }
    }
    CardLookFor look;
    look.cardId = m_database->setting(QStringLiteral("downloads.cardId"));
    look.folderName = FileNames::fitBytes(m_archiver->cardFolderNameFor(podcast), 240);     // (416, review)
    for (int i = 0; i < all.size(); ++i) {
        const EpisodeRow &e = all.at(i);
        if (e.downloaded || noDownload(e.url) || m_downloads->isActive(e.id)) {
            continue;
        }
        // The names cardTarget gives (cut for vfat)
        const QString plain = FileNames::fitBytes(FileNames::forEpisode(e), 220);
        const QFileInfo info(plain);
        const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
        CardCandidate candidate;
        candidate.id = e.id;
        if (cardSame.value(plain.normalized(QString::NormalizationForm_C).toLower()) <= 1) {
            candidate.names.append(plain);
        }
        candidate.names.append(info.completeBaseName() + QStringLiteral(" (%1)").arg(e.id) + suffix);
        look.candidates.append(candidate);
    }
    return look;
}

int AppCore::relinkPhone(const PodcastRow &podcast, int *removed)
{
    const int podcastId = int(podcast.id);
    // Phone and Music folder: entries without a file go, then the files the
    // naming gives are linked to episodes without a download
    *removed = qMax(0, m_downloads->reconcile(podcastId, true));
    int found = 0;
    QSet<qint64> linkedHere;
    QHash<QString, bool> folderThere;       // (464) asked once, not per episode
    const QList<EpisodeRow> episodes = m_database->episodes(podcastId);
    // (401e) The same rule for the phone and the Music folder: two episodes
    // without a download with the same plain name - only the numbered name counts
    // (after reconcile: entries without a file count as without a download)
    QHash<QString, int> sameName;
    for (int i = 0; i < episodes.size(); ++i) {
        if (!episodes.at(i).downloaded && !episodes.at(i).url.isEmpty()) {
            ++sameName[FileNames::forEpisode(episodes.at(i)).normalized(QString::NormalizationForm_C).toLower()];
        }
    }
    // A file already linked to an episode is not given to another one
    QSet<QString> taken;
    for (int i = 0; i < episodes.size(); ++i) {
        if (episodes.at(i).downloaded) {
            taken.insert(episodes.at(i).downloadPath);
        }
    }
    // (464) After a restore: the place the file had in the backup first (an entry may have been
    // removed before the file was copied to this phone; any name, any folder)
    if (m_relink.active) {
        for (int i = 0; i < episodes.size(); ++i) {
            const EpisodeRow &e = episodes.at(i);
            const QString path = m_relink.wanted.value(e.id).path;
            if (e.downloaded || path.isEmpty() || taken.contains(path) || m_downloads->isActive(e.id)
                    || m_downloads->isCardPath(path)) {
                continue;
            }
            const QFileInfo file(path);
            if (file.isFile() && file.size() > 0 && m_database->setDownloaded(e.id, path)) {
                taken.insert(path);
                linkedHere.insert(e.id);
                ++found;
                emit episodeChanged(int(e.id));
            }
        }
    }
    // The Music folder only when the podcast has one (no folder name chosen here)
    const bool withMusic = podcastLocation(podcastId) == QLatin1String("music") || !podcast.archiveFolder.isEmpty()
            || !m_database->setting(QStringLiteral("podcast.%1.musicFolder").arg(podcastId)).isEmpty();
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        if (e.downloaded || linkedHere.contains(e.id) || noDownload(e.url) || m_downloads->isActive(e.id)) {
            continue;
        }
        // The names a download gets: "<date> <title>.<ext>", with the episode
        // number when two episodes share the name
        const QString name = FileNames::forEpisode(e);
        const QFileInfo info(name);
        const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
        const QString numbered = info.completeBaseName() + QStringLiteral(" (%1)").arg(e.id) + suffix;
        QStringList folders;
        // (as DownloadManager::defaultTarget)
        folders.append(m_downloads->downloadDirectory() + QLatin1Char('/') + FileNames::safe(e.podcastTitle));
        if (withMusic) {
            // (as Archiver::musicTarget; 416: the Music root, the name only looked at)
            folders.append(QDir(musicMediaRootFor(e)).absoluteFilePath(m_archiver->folderNameFor(podcast)));
        }
        // (416) The podcast's archive folder on the phone (an own one, apart
        // from Music): only the file the archive named for this episode - so
        // a file found there is a kept one, never a download the clean-up
        // may take. On a memory card: not here (no card access in this thread).
        QString archiveFolder;
        if (!podcast.archiveFolder.isEmpty() && !e.archiveFile.isEmpty() && archiveSeparate()) {
            const QString folder = QDir(mediaRootFor(e)).absoluteFilePath(podcast.archiveFolder);
            if (!m_downloads->isCardPath(folder) && !folders.contains(folder)) {
                archiveFolder = folder;
                folders.append(folder);
            }
        }
        bool linked = false;
        for (int f = 0; !linked && f < folders.size(); ++f) {
            if (!folderThere.contains(folders.at(f))) {
                folderThere.insert(folders.at(f), !m_downloads->isCardPath(folders.at(f)) && QFileInfo(folders.at(f)).isDir());
            }
            if (!folderThere.value(folders.at(f))) {
                continue;
            }
            QStringList paths;
            if (folders.at(f) == archiveFolder) {
                paths << folders.at(f) + QLatin1Char('/') + e.archiveFile;
            } else {
                if (sameName.value(name.normalized(QString::NormalizationForm_C).toLower()) <= 1) {     // (401e)
                    paths << folders.at(f) + QLatin1Char('/') + name;
                }
                paths << folders.at(f) + QLatin1Char('/') + numbered;
            }
            for (int k = 0; !linked && k < paths.size(); ++k) {
                const QString &path = paths.at(k);
                const QFileInfo file(path);
                if (!taken.contains(path) && !m_downloads->isCardPath(path) && file.isFile() && file.size() > 0
                        && m_database->setDownloaded(e.id, path)) {
                    taken.insert(path);
                    linked = true;
                    ++found;
                    emit episodeChanged(int(e.id));
                }
            }
        }
    }
    m_downloads->dismissVanished(podcastId);
    return found;
}

QVariantList AppCore::vanishedNotices() const
{
    return m_downloads->vanishedNotices();
}

QVariantMap AppCore::vanishedFor(int podcastId) const
{
    const QVariantList all = m_downloads->vanishedNotices();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).toMap().value(QStringLiteral("podcastId")).toInt() == podcastId) {
            return all.at(i).toMap();
        }
    }
    return QVariantMap();
}

void AppCore::dismissVanished(int podcastId)
{
    m_downloads->dismissVanished(podcastId);
}

bool AppCore::cardEpisodeInPlayer() const
{
    if (m_currentEpisode <= 0) {
        return false;
    }
    const EpisodeRow e = m_database->episode(m_currentEpisode);
    return e.id && e.downloaded && m_downloads->isCardPath(e.downloadPath);
}

// --- Settings ----------------------------------------------------------------

QString AppCore::setting(const QString &key, const QString &defaultValue) const
{
    return m_database->setting(key, defaultValue);
}

void AppCore::setSetting(const QString &key, const QString &value)
{
    m_database->setSetting(key, value);
    // (390b, review) The player's own book-keeping (written at every load):
    // nothing on the pages depends on it, and settingsChanged reloads every
    // podcast list
    if (key == QLatin1String("player.last") || key == QLatin1String("player.queueMode")
            || key == QLatin1String("player.list") || key == QLatin1String("player.listEnded") || key == QLatin1String("ui.playlistList")) {
        return;
    }
    emit settingsChanged();
}

// --- Import and export -------------------------------------------------------

QVariantMap AppCore::opmlInfo(const QString &path) const
{
    QVariantMap map;
    const QFileInfo info(path);
    map.insert(QStringLiteral("name"), info.fileName());
    QFile file(path);
    // (442) Sailjail hides the other folders (Documents …) completely: "not found" there
    // is "not allowed". Readable places: Downloads, Music, Videos, the memory card
    const QString home = QDir::homePath() + QLatin1Char('/');
    const bool readablePlace = path.startsWith(home + QLatin1String("Downloads/"))
            || path.startsWith(home + QLatin1String("Music/"))
            || path.startsWith(home + QLatin1String("Videos/"))
            || path.startsWith(QLatin1String("/run/media/")) || path.startsWith(QLatin1String("/media/"));
    if (!info.isFile() && readablePlace) {
        map.insert(QStringLiteral("ok"), false);
        map.insert(QStringLiteral("error"), tr("File not found: %1").arg(path));
        return map;
    }
    if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
        // Sailjail: only Downloads, Music, Videos and the memory card can be read
        map.insert(QStringLiteral("ok"), false);
        map.insert(QStringLiteral("error"), tr("Sailcast may only read files in Downloads, Music, Videos and on the memory card. Move the file to Downloads and open it again."));
        return map;
    }
    file.close();
    QString error;
    const QList<OpmlEntry> entries = Opml::read(path, &error);
    if (entries.isEmpty()) {
        map.insert(QStringLiteral("ok"), false);
        map.insert(QStringLiteral("error"), error.isEmpty() ? tr("No feeds in %1").arg(info.fileName()) : error);
        return map;
    }
    int added = 0;
    QSet<QString> folders;
    for (const OpmlEntry &e : entries) {
        if (m_database->findSubscribed(e.url) < 0) {
            ++added;
        }
        if (!e.folder.isEmpty()) {
            folders.insert(e.folder);
        }
    }
    map.insert(QStringLiteral("ok"), true);
    map.insert(QStringLiteral("total"), entries.size());
    map.insert(QStringLiteral("added"), added);
    map.insert(QStringLiteral("folders"), folders.size());
    return map;
}

void AppCore::importOpml(const QString &path, int folderId, bool markOlder)
{
    QString error;
    const QList<OpmlEntry> entries = Opml::read(path, &error);
    if (entries.isEmpty()) {
        emitMessage(error.isEmpty() ? tr("No feeds in %1").arg(QFileInfo(path).fileName())
                                     : tr("Import failed: %1").arg(error));
        return;
    }
    int added = 0;
    QStringList waiting = m_database->setting(QStringLiteral("import.markOlder")).split(QLatin1Char(','), QString::SkipEmptyParts);
    for (int i = 0; i < entries.size(); ++i) {
        qint64 id = m_database->findSubscribed(entries.at(i).url);
        const bool existed = id >= 0;
        if (!existed) {
            id = m_database->addPodcast(entries.at(i).url, entries.at(i).title);
            if (id >= 0) {
                ++added;
                if (markOlder) {
                    waiting.append(QString::number(id));
                }
            }
        }
        // Folders from the file (45): new podcasts, and existing ones that
        // are in no folder yet
        if (id >= 0 && !entries.at(i).folder.isEmpty()
                && (!existed || m_database->podcast(id).folderId == 0)) {
            m_database->setPodcastFolder(id, m_database->createFolder(entries.at(i).folder));
        } else if (id >= 0 && !existed && folderId > 0) {
            // No folder in the file: the folder chosen on the import page
            m_database->setPodcastFolder(id, folderId);
        }
    }
    m_database->setSetting(QStringLiteral("import.markOlder"), waiting.join(QLatin1Char(',')));
    emit dataChanged();
    emit savedFoldersChanged();     // (458, review) folders of the file
    emitMessage(added > 0 ? tr("%n podcasts added – loading the episodes", "", added)
                           : tr("All podcasts of the file are already subscribed"));
    if (added > 0) {
        updateAll();
    }
}

void AppCore::markImportedOlder()
{
    const QString key = QStringLiteral("import.markOlder");
    const QStringList waiting = m_database->setting(key).split(QLatin1Char(','), QString::SkipEmptyParts);
    if (waiting.isEmpty()) {
        return;
    }
    QStringList still;
    int marked = 0;
    for (const QString &value : waiting) {
        const qint64 id = value.toLongLong();
        const PodcastRow p = m_database->podcast(id);
        if (!p.id) {
            continue;                       // unsubscribed meanwhile
        }
        if (p.episodeCount == 0) {
            still.append(value);            // feed not loaded yet
            continue;
        }
        marked += m_database->markAllButNewestPlayed(id);
    }
    m_database->setSetting(key, still.join(QLatin1Char(',')));
    if (marked > 0) {
        emitMessage(tr("%n older episodes marked as played", "", marked));
    }
}

bool AppCore::importGpodder(const QString &path)
{
    if (m_updater->isBusy() || m_sync->isRunning()) {
        emitMessage(tr("Please wait until updates and the sync are finished"));
        return false;
    }
    // (422) The small "database.minidb" (lowercase) next to the real
    // "Database.minidb" is an empty leftover: said clearly instead of
    // importing nothing (or a cryptic error)
    const QFileInfo file(path);
    QString problem;
    if (!file.isFile()) {
        // (436, AL25) Said in the app's language (the core's text is English)
        problem = tr("File not found: %1").arg(path);
    } else if (file.size() == 0) {
        problem = tr("This file is empty. gPodder's database is called Database.minidb (capital D).");
    }
    GpodderImportResult r;
    if (problem.isEmpty()) {
        r = GpodderImport::run(m_database, path);
        if (!r.ok) {
            problem = r.error.startsWith(QLatin1String("Not a gPodder"))
                      ? tr("Not a valid gPodder database. The file is usually called Database.minidb (capital D).")
                      : r.error;
        }
    }
    if (!problem.isEmpty()) {
        m_database->setSetting(QStringLiteral("gpodder.importError"), problem);
        emit settingsChanged();
        emitMessage(tr("Import failed: %1").arg(problem));
        return false;
    }
    // (420) The page "gPodder downloads" offers the same file
    m_database->setSetting(QStringLiteral("gpodder.dbPath"), path);
    // (422) What the page shows: counts of the file and the time
    m_database->setSetting(QStringLiteral("gpodder.importError"), QString());
    m_database->setSetting(QStringLiteral("gpodder.importInfo"),
                           QStringLiteral("%1|%2|%3|%4|%5")
                           .arg(r.podcastsAdded + r.podcastsExisting).arg(r.episodesAdded + r.episodesMerged)
                           .arg(r.played).arg(r.inProgress).arg(QDateTime::currentDateTime().toTime_t()));
    reloadQueue();
    emit dataChanged();
    emit settingsChanged();
    if (m_notesScan) {
        m_notesScan->start();   // (1.7)
    }
    emitMessage(tr("gPodder: %n podcasts added, %1 episodes, %2 played, %3 in progress", "", r.podcastsAdded)
                 .arg(r.episodesAdded + r.episodesMerged).arg(r.played).arg(r.inProgress));
    updateAll();
    return true;
}

QVariantMap AppCore::gpodderImportInfo() const
{
    QVariantMap map;
    const QString error = m_database->setting(QStringLiteral("gpodder.importError"));
    map.insert(QStringLiteral("error"), error);
    const QStringList parts = m_database->setting(QStringLiteral("gpodder.importInfo")).split(QLatin1Char('|'));
    if (parts.size() == 5) {
        map.insert(QStringLiteral("podcasts"), parts.at(0).toInt());
        map.insert(QStringLiteral("episodes"), parts.at(1).toInt());
        map.insert(QStringLiteral("played"), parts.at(2).toInt());
        map.insert(QStringLiteral("inProgress"), parts.at(3).toInt());
        const QDateTime at = QDateTime::fromTime_t(parts.at(4).toUInt());
        map.insert(QStringLiteral("time"), QLocale().toString(at.time(), QLocale::ShortFormat));
        map.insert(QStringLiteral("date"), QLocale().toString(at.date(), QLocale::ShortFormat));
        map.insert(QStringLiteral("today"), at.date() == QDate::currentDate());
        map.insert(QStringLiteral("imported"), true);
    } else {
        map.insert(QStringLiteral("imported"), false);
    }
    return map;
}

// (419) gPodder files. The plan: for every usable file the place of its
// podcast (phone, Music folder, card), like "Move downloads"; a copy needs
// room (the newest and unheard first when it does not all fit), a move needs
// a rename for every file (same file system, or the same card)
AppCore::GpodderFilesPlan AppCore::gpodderFilesPlan(const GpodderFilesReport &report, bool move)
{
    GpodderFilesPlan plan;
    const QVariantMap cardState = cardStateMap();
    const QString cardStateName = cardState.value(QStringLiteral("state")).toString();
    const QString chosenId = cardState.value(QStringLiteral("id")).toString();
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    const QHash<QString, QString> known = m_cards->knownUuids();
    RemovableMedia::Card chosen;
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).id == chosenId) {
            chosen = cards.at(i);
        }
    }
    const bool cardOk = cardStateName == QLatin1String("ok") && !chosen.id.isEmpty() && chosen.mounted
            && !chosen.readOnly;
    const bool cardFat = chosen.fileSystem == QLatin1String("vfat") || chosen.fileSystem == QLatin1String("msdos");
    const auto cardOf = [&](const QString &path) -> RemovableMedia::Card {
        const QString id = m_cards->idForPath(path);
        for (int i = 0; i < cards.size(); ++i) {
            if (cards.at(i).id == id) {
                return cards.at(i);
            }
        }
        return RemovableMedia::Card();
    };
    plan.freePhone = m_downloads->freeBytes();
    plan.freeCard = cardOk ? qint64(chosen.bytesFree) : -1;

    // The usable files: unheard first, then the newest (for a partial copy)
    struct Candidate { GpodderFileEntry entry; EpisodeRow row; };
    QList<Candidate> list;
    for (int i = 0; i < report.entries.size(); ++i) {
        const GpodderFileEntry &entry = report.entries.at(i);
        if (entry.status != GpodderFileEntry::Found && entry.status != GpodderFileEntry::SizeDiffers) {
            continue;
        }
        Candidate c;
        c.entry = entry;
        c.row = m_database->episode(entry.episodeId);
        if (c.row.id) {
            list.append(c);
        }
    }
    std::stable_sort(list.begin(), list.end(), [](const Candidate &a, const Candidate &b) {
        if (a.row.played != b.row.played) {
            return !a.row.played;
        }
        return a.row.published > b.row.published;
    });

    QHash<qint64, QString> cardFolders;
    QHash<QString, qint64> needed;      // per target store: bytes copied so far
    QSet<QString> targets;
    // A file of the folder that is a download of Sailcast already (the folder lies in Sailcast's
    // own folders) or that two episodes of the list point to (a flat copy with equal names): never
    const QHash<QString, qint64> owners = m_database->downloadPathOwners();
    QSet<QString> sources;
    for (int i = 0; i < list.size(); ++i) {
        const GpodderFileEntry &entry = list.at(i).entry;
        const EpisodeRow &e = list.at(i).row;
        const QString sourceKey = QFileInfo(entry.source).absoluteFilePath();
        if (owners.contains(entry.source) || owners.contains(sourceKey) || sources.contains(sourceKey)) {
            ++plan.skipped;
            continue;
        }
        sources.insert(sourceKey);
        // (434) Move per file: a file that must not be moved is copied (its original stays)
        bool copyOnly = false;
        if (QFileInfo(entry.source).isSymLink()) {
            copyOnly = true;            // a link would be moved as the link
        }
        // (431, review) A file much smaller than gPodder noted may be cut off: a move
        // would remove the only copy, so only a copy
        if (entry.status == GpodderFileEntry::SizeDiffers && entry.expected > 0
                && entry.size < entry.expected - entry.expected / 10) {
            copyOnly = true;
        }
        const QString location = podcastLocation(e.podcastId);
        const bool video = e.mimeType.startsWith(QLatin1String("video/"));
        MoveItem item;
        item.adopt = true;
        item.keepSource = !move || copyOnly;
        item.episodeId = e.id;
        item.podcastId = e.podcastId;
        item.title = e.title;
        item.source = entry.source;
        item.bytes = entry.size;
        if (location == QLatin1String("card") && !video) {
            if (!cardOk) {
                ++plan.cardUnavailable;
                continue;
            }
            if (!cardFolders.contains(e.podcastId)) {
                const PodcastRow podcast = m_database->podcast(e.podcastId);
                cardFolders.insert(e.podcastId, CardFolder::root(chosen.mountPoint) + QLatin1Char('/')
                                   + FileNames::fitBytes(m_archiver->cardFolderName(podcast), 240));
            }
            item.target = cardFolders.value(e.podcastId) + QLatin1Char('/')
                    + FileNames::fitBytes(FileNames::forEpisode(e), 220);
            item.targetCard = chosen.id;
            item.targetUuid = known.value(chosen.id, chosen.uuid);
            item.targetMount = chosen.mountPoint;
            item.targetFat = cardFat;
        } else if (location == QLatin1String("music") || (location == QLatin1String("card") && video)) {
            // (videos are not stored on the card in 1.7: the Videos folder)
            item.target = m_archiver->musicPath(e.id);
        } else {
            item.target = m_downloads->defaultTarget(e.id);
        }
        if (item.target.isEmpty()) {
            ++plan.skipped;
            continue;
        }
        // A Music folder on a card: like a card target
        if (item.targetCard.isEmpty() && m_downloads->isCardPath(item.target)) {
            const RemovableMedia::Card music = cardOf(item.target);
            if (music.id.isEmpty() || !music.mounted || music.readOnly
                    || m_cards->pathState(item.target) != RemovableMedia::CardAvailable) {
                ++plan.cardUnavailable;
                continue;
            }
            item.targetCard = music.id;
            item.targetUuid = known.value(music.id, music.uuid);
            item.targetMount = music.mountPoint;
            item.targetFat = music.fileSystem == QLatin1String("vfat") || music.fileSystem == QLatin1String("msdos");
        }
        if (item.targetFat && entry.size > DownloadManager::fatFileLimit()) {
            ++plan.tooBig;
            continue;
        }
        // The source on a card (the user put the files there)
        if (m_downloads->isCardPath(item.source)) {
            const RemovableMedia::Card source = cardOf(item.source);
            if (source.id.isEmpty() || !source.mounted
                    || m_cards->pathState(item.source) != RemovableMedia::CardAvailable) {
                ++plan.cardUnavailable;
                continue;
            }
            item.sourceCard = source.id;
            item.sourceUuid = known.value(source.id, source.uuid);
            item.sourceMount = source.mountPoint;
            if (source.readOnly) {
                item.keepSource = true;     // nothing can be removed from a read-only card: a copy
            }
        }
        // Never a file onto itself
        if (QDir::cleanPath(item.target) == QDir::cleanPath(item.source) || targets.contains(item.target)) {
            ++plan.skipped;
            continue;
        }
        // The rename, if there is one: same file system on the phone, or the same card
        bool rename = false;
        bool cardRename = false;
        // (427, test 4.385) On the phone never a rename: ~/Downloads and ~/Music are
        // separate mounts of the sandbox (errno 18, "not the same file system" although
        // st_dev was equal). Moving there is a copy and then removing the source, the
        // worker's usual way. Only on one card is it a rename.
        if (!item.sourceCard.isEmpty() && item.sourceCard == item.targetCard) {
            cardRename = true;
        }
        // Room at the target (phone and Music folder: the phone; a card: that card)
        const QString store = item.targetCard.isEmpty() ? QStringLiteral("phone") : item.targetCard;
        const qint64 free = item.targetCard.isEmpty() ? plan.freePhone
                          : item.targetCard == chosen.id ? plan.freeCard : cardOf(item.target).bytesFree;
        const qint64 reserve = m_downloads->reserveFor(item.targetCard.isEmpty()
                                                       ? m_downloads->downloadDirectory() : item.targetMount);
        // (434, review) Only on the same store does a move free what it fills (the source goes
        // after each file): there room for one file at a time is enough. Phone to card (or
        // card to phone) fills the target with every file, as a copy does.
        const QString sourceStore = item.sourceCard.isEmpty() ? QStringLiteral("phone") : item.sourceCard;
        if (move && !item.keepSource && sourceStore == store) {
            item.rename = rename;
            item.cardRename = cardRename;
            // A move by copying needs room for one file at a time (the source goes after each one)
            if (!cardRename && free >= 0 && free - reserve < entry.size) {
                ++plan.notFit;
                plan.notFitBytes += entry.size;
                continue;
            }
        } else {
            if (move && item.keepSource) {
                ++plan.copiedInstead;       // (434) moved where possible, this one copied
            } else if (move) {
                item.rename = rename;
                item.cardRename = cardRename;
            }
            if (free >= 0 && free - reserve < needed.value(store) + entry.size) {
                ++plan.notFit;
                plan.notFitBytes += entry.size;
                if (move && item.keepSource) {
                    --plan.copiedInstead;
                }
                continue;
            }
            needed[store] += entry.size;
        }
        item.reserve = m_downloads->reserveFor(item.target);
        targets.insert(item.target);
        plan.items.append(item);
        plan.bytes += entry.size;
        plan.podcasts.insert(e.podcastId);
        if (entry.archive) {
            plan.keep.append(e.id);
        } else if (e.played) {
            plan.played.append(e.id);
        }
    }
    if (plan.items.isEmpty()) {
        plan.canMove = false;
    }
    return plan;
}

QVariantMap AppCore::gpodderFilesReport(const QString &gpodderDb, const QString &baseFolder)
{
    return gpodderReportMap(GpodderFiles::scan(m_database, gpodderDb, baseFolder));
}

QVariantMap AppCore::gpodderReportMap(const GpodderFilesReport &report)
{
    QVariantMap map;
    map.insert(QStringLiteral("ok"), report.ok);
    map.insert(QStringLiteral("error"), report.error);
    if (!report.ok) {
        return map;
    }
    map.insert(QStringLiteral("total"), report.total);
    map.insert(QStringLiteral("found"), report.found);
    map.insert(QStringLiteral("sizeDiffers"), report.sizeDiffers);
    map.insert(QStringLiteral("missing"), report.missing);
    map.insert(QStringLiteral("unknown"), report.unknown);
    map.insert(QStringLiteral("alreadyHere"), report.alreadyHere);
    map.insert(QStringLiteral("usable"), report.usable());
    map.insert(QStringLiteral("usableBytes"), double(report.usableBytes));
    map.insert(QStringLiteral("suggestedBase"), report.suggestedBase);
    QStringList missing;
    for (int i = 0; i < report.entries.size() && missing.size() < 20; ++i) {
        if (report.entries.at(i).status == GpodderFileEntry::Missing) {
            missing.append(report.entries.at(i).title);
        }
    }
    map.insert(QStringLiteral("missingTitles"), missing);
    // What a copy would do (room, cards) and whether a move is possible
    const GpodderFilesPlan copy = gpodderFilesPlan(report, false);
    const GpodderFilesPlan move = gpodderFilesPlan(report, true);
    map.insert(QStringLiteral("planned"), copy.items.size());
    map.insert(QStringLiteral("copyBytes"), double(copy.bytes));
    map.insert(QStringLiteral("notFit"), copy.notFit);
    map.insert(QStringLiteral("cardUnavailable"), copy.cardUnavailable);
    map.insert(QStringLiteral("tooBig"), copy.tooBig);
    map.insert(QStringLiteral("skipped"), copy.skipped);
    map.insert(QStringLiteral("keepCount"), copy.keep.size());
    map.insert(QStringLiteral("playedCount"), copy.played.size());     // (424)
    map.insert(QStringLiteral("freePhone"), double(copy.freePhone));
    map.insert(QStringLiteral("freeCard"), double(copy.freeCard));
    map.insert(QStringLiteral("notFitBytes"), double(copy.notFitBytes));
    // (434) Move per file: what would be moved, what copied instead, what does not fit
    map.insert(QStringLiteral("canMove"), !move.items.isEmpty());
    map.insert(QStringLiteral("movePlanned"), move.items.size());
    map.insert(QStringLiteral("moveCopied"), move.copiedInstead);
    map.insert(QStringLiteral("moveNotFit"), move.notFit);
    map.insert(QStringLiteral("busy"), m_mover->isRunning());
    // (434) "Leave where they are": every usable file, no space needed; per podcast; files
    // that are in Sailcast already and still here as the original ("exists twice")
    int leave = 0;
    qint64 leaveBytes = 0;
    int twice = 0;
    qint64 twiceBytes = 0;
    QMap<QString, QVariantMap> podcasts;
    QMap<QString, int> folders;         // where the files lie: place -> count
    const QHash<QString, qint64> owners = m_database->downloadPathOwners();
    for (int i = 0; i < report.entries.size(); ++i) {
        const GpodderFileEntry &entry = report.entries.at(i);
        if (entry.status == GpodderFileEntry::Found || entry.status == GpodderFileEntry::SizeDiffers) {
            if (owners.contains(entry.source)) {
                continue;
            }
            ++leave;
            leaveBytes += entry.size;
            const QString where = gpodderPlaceName(QFileInfo(entry.source).absolutePath());
            folders.insert(where, folders.value(where) + 1);
            const PodcastRow p = m_database->podcast(entry.podcastId);
            const QString key = p.title.toLower() + QLatin1Char('\t') + QString::number(p.id);
            QVariantMap one = podcasts.value(key);
            one.insert(QStringLiteral("podcastId"), int(p.id));
            one.insert(QStringLiteral("title"), p.title);
            one.insert(QStringLiteral("count"), one.value(QStringLiteral("count")).toInt() + 1);
            one.insert(QStringLiteral("bytes"), one.value(QStringLiteral("bytes")).toDouble() + double(entry.size));
            podcasts.insert(key, one);
        } else if (entry.status == GpodderFileEntry::AlreadyHere && !entry.source.isEmpty()) {
            const EpisodeRow e = m_database->episode(entry.episodeId);
            // (434, review) Sailcast's file on the card is not touched in the GUI thread: counted
            // by its path (the delete checks the size itself before it removes anything)
            bool same = false;
            if (e.downloaded && !e.downloadPath.isEmpty() && e.downloadPath != entry.source
                    && !owners.contains(entry.source)) {
                if (m_downloads->isCardPath(e.downloadPath)) {
                    same = true;
                } else {
                    const QFileInfo mine(e.downloadPath);
                    same = mine.isFile() && mine.size() == entry.size
                            && mine.canonicalFilePath() != QFileInfo(entry.source).canonicalFilePath();
                }
            }
            if (same) {
                ++twice;
                twiceBytes += entry.size;
            }
        }
    }
    map.insert(QStringLiteral("leave"), leave);
    map.insert(QStringLiteral("leaveBytes"), double(leaveBytes));
    QVariantList podcastList;
    for (QMap<QString, QVariantMap>::const_iterator it = podcasts.constBegin(); it != podcasts.constEnd(); ++it) {
        podcastList.append(it.value());     // by title
    }
    map.insert(QStringLiteral("podcasts"), podcastList);
    QStringList folderList;
    for (QMap<QString, int>::const_iterator it = folders.constBegin(); it != folders.constEnd(); ++it) {
        folderList.append(it.key());
    }
    map.insert(QStringLiteral("folders"), folderList);
    map.insert(QStringLiteral("twice"), twice);
    map.insert(QStringLiteral("twiceBytes"), double(twiceBytes));
    return map;
}

namespace {

// (421) The walk through the folders, off the GUI thread
class GpodderBaseJob : public QRunnable
{
public:
    GpodderBaseJob(AppCore *target, int serial, const QStringList &roots, const QSet<QString> &folders,
                   const std::atomic<bool> *cancel)
        : m_target(target), m_serial(serial), m_roots(roots), m_folders(folders), m_cancel(cancel) {}
    void run() override
    {
        const QStringList bases = GpodderFiles::findBases(m_roots, m_folders, 3, 20000, m_cancel);
        if (!m_cancel->load() && m_target) {
            QMetaObject::invokeMethod(m_target.data(), "onGpodderBasesFound", Qt::QueuedConnection,
                                      Q_ARG(int, m_serial), Q_ARG(QStringList, bases));
        }
    }
private:
    QPointer<AppCore> m_target;
    int m_serial;
    QStringList m_roots;
    QSet<QString> m_folders;
    const std::atomic<bool> *m_cancel;      // AppCore's: the pool is its member and waits
};

} // namespace

namespace {

// (422) The look into the podcast folders, off the GUI thread (a card is
// slow); on a card the empty folders go right here, never in the GUI thread
class EmptyFoldersJob : public QRunnable
{
public:
    EmptyFoldersJob(AppCore *target, int serial, const QStringList &phone, const QStringList &card,
                    bool clean, const std::atomic<bool> *cancel)
        : m_target(target), m_serial(serial), m_phone(phone), m_card(card), m_clean(clean), m_cancel(cancel) {}
    void run() override
    {
        const EmptyFolders::Scan phone = EmptyFolders::scan(m_phone, false, m_cancel);
        const EmptyFolders::Scan card = EmptyFolders::scan(m_card, m_clean, m_cancel);
        if (m_cancel->load() || !m_target) {
            return;
        }
        // On a card Sailcast's own extras cannot be told from foreign ones
        // here (that needs the database): they stay; an archive entry counts
        // only when episodes.json is the only file in it
        QStringList cardArchive;
        QStringList cardOther = card.otherFiles + card.ownOnly;
        if (m_clean) {
            cardOther += card.empty;    // could not be removed
        }
        for (int i = 0; i < card.archiveOnly.size(); ++i) {
            const QStringList files = QDir(card.archiveOnly.at(i)).entryList(
                        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
            if (files.size() == 1) {
                cardArchive.append(card.archiveOnly.at(i));
            } else {
                cardOther.append(card.archiveOnly.at(i));
            }
        }
        QVariantMap result;
        result.insert(QStringLiteral("phoneEmpty"), phone.empty);
        result.insert(QStringLiteral("phoneOwn"), phone.ownOnly);
        result.insert(QStringLiteral("phoneArchive"), phone.archiveOnly);
        result.insert(QStringLiteral("phoneOther"), phone.otherFiles);
        result.insert(QStringLiteral("cardArchive"), cardArchive);
        result.insert(QStringLiteral("cardOther"), cardOther);
        result.insert(QStringLiteral("cardRemoved"), card.removedEmpty);
        QMetaObject::invokeMethod(m_target.data(), "onEmptyFoldersScanned", Qt::QueuedConnection,
                                  Q_ARG(int, m_serial), Q_ARG(QVariantMap, result));
    }
private:
    QPointer<AppCore> m_target;
    int m_serial;
    QStringList m_phone;
    QStringList m_card;
    bool m_clean;
    const std::atomic<bool> *m_cancel;
};

// (422) Archive entries on the card (only episodes.json in the folder)
class CardArchiveDeleteJob : public QRunnable
{
public:
    CardArchiveDeleteJob(AppCore *target, const QStringList &folders) : m_target(target), m_folders(folders) {}
    void run() override
    {
        for (int i = 0; i < m_folders.size(); ++i) {
            const QDir dir(m_folders.at(i));
            const QStringList files = dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
            if (files.size() == 1 && files.at(0) == QLatin1String("episodes.json")
                    && LocalFolders::removeFile(dir.filePath(files.at(0)))) {
                LocalFolders::removeDir(m_folders.at(i));
                qInfo("[EmptyFolders] Removed the archive entry %s on the card", qPrintable(dir.dirName()));
            }
        }
        if (m_target) {
            QMetaObject::invokeMethod(m_target.data(), "scanEmptyFolders", Qt::QueuedConnection, Q_ARG(bool, false));
        }
    }
private:
    QPointer<AppCore> m_target;
    QStringList m_folders;
};

} // namespace

void AppCore::scanEmptyFolders(bool clean)
{
    if (m_emptyScanRunning) {
        m_emptyScanClean = m_emptyScanClean || clean;
        return;
    }
    // The folder of a card: its "Podcasts" folder (the user's name), only for
    // the card of the downloads and only while it is there and writable
    const QString archive = archiveRoot();
    const bool archiveOnCard = m_downloads->isCardPath(archive);
    QStringList phone;
    QStringList card;
    phone << m_downloads->downloadDirectory() << musicRoot() << videoRoot();
    // An archive folder of the user's own choice may be any folder (Music
    // itself, say): its empty folders are not ours. The default, or a
    // folder named "Podcasts", is
    if (archive == musicRoot() || QFileInfo(archive).fileName() == QLatin1String("Podcasts")) {
        (archiveOnCard ? card : phone) << archive;
    }
    const QString cardId = m_database->setting(QStringLiteral("downloads.cardId"));
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &c = cards.at(i);
        if (!cardId.isEmpty() && c.id == cardId && c.mounted && c.ready && !c.readOnly && !c.mountPoint.isEmpty()
                && m_cards->pathState(CardFolder::root(c.mountPoint)) == RemovableMedia::CardAvailable) {
            card << CardFolder::root(c.mountPoint);
        }
    }
    phone.removeDuplicates();
    card.removeDuplicates();
    // (review) Not while a move or a download runs: a folder made for a file
    // that is about to be written must not go
    const bool jobClean = clean && !m_mover->isRunning() && m_downloads->pendingIds().isEmpty();
    m_emptyScanRunning = true;
    m_emptyScanClean = clean;
    m_emptyJobClean = jobClean;
    const int serial = ++m_emptyScanSerial;
    m_folderPool.start(new EmptyFoldersJob(this, serial, phone, card, jobClean, &m_emptyCancel));
}

void AppCore::onEmptyFoldersScanned(int serial, const QVariantMap &r)
{
    if (serial != m_emptyScanSerial) {
        return;
    }
    m_emptyScanRunning = false;
    // Phone: the verified ones go here (the database decides what is
    // Sailcast's own); not while a move or a download runs (a folder may be
    // about to get its file)
    const bool busy = m_mover->isRunning() || !m_downloads->pendingIds().isEmpty();
    QStringList other = r.value(QStringLiteral("phoneOther")).toStringList();
    int removed = r.value(QStringLiteral("cardRemoved")).toInt();
    QStringList candidates = r.value(QStringLiteral("phoneEmpty")).toStringList();
    candidates += r.value(QStringLiteral("phoneOwn")).toStringList();
    if (m_emptyScanClean && !busy && !candidates.isEmpty()) {
        removeEmptyFolders(QSet<QString>::fromList(candidates));
        for (int i = 0; i < candidates.size(); ++i) {
            if (!QFileInfo::exists(candidates.at(i))) {
                ++removed;
            } else if (EmptyFolders::classify(candidates.at(i)) != EmptyFolders::Empty) {
                other.append(candidates.at(i));     // a foreign folder.jpg or playlist
            }
        }
    }
    other += r.value(QStringLiteral("cardOther")).toStringList();
    // (422, Thomas 8 Dez) Only an archive entry of a podcast that is in Sailcast and not archived
    // can go: its state is in the database, episodes.json only mirrors it (written again once the
    // folder is there). The rest (a podcast that is not in Sailcast: the file is the only copy; an
    // archived one: the archive's own file) stays and is only counted
    QSet<QString> mirrored;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (podcasts.at(i).archived) {
            continue;
        }
        if (!podcasts.at(i).archiveFolder.isEmpty()) {
            mirrored.insert(podcasts.at(i).archiveFolder);
        }
        mirrored.insert(m_archiver->cardFolderNameFor(podcasts.at(i)));    // (the const one: nothing is saved)
    }
    int archiveStays = 0;
    const auto onlyMirrored = [&](const QStringList &paths) {
        QStringList safe;
        for (int i = 0; i < paths.size(); ++i) {
            if (mirrored.contains(QFileInfo(paths.at(i)).fileName())) {
                safe.append(paths.at(i));
            } else {
                ++archiveStays;
            }
        }
        return safe;
    };
    m_emptyArchivePhone = onlyMirrored(r.value(QStringLiteral("phoneArchive")).toStringList());
    m_emptyArchiveCard = onlyMirrored(r.value(QStringLiteral("cardArchive")).toStringList());
    QStringList names;
    const QStringList all = m_emptyArchivePhone + m_emptyArchiveCard;
    for (int i = 0; i < all.size(); ++i) {
        names.append(QFileInfo(all.at(i)).fileName());
    }
    names.sort(Qt::CaseInsensitive);
    m_emptyFolders.clear();
    m_emptyFolders.insert(QStringLiteral("done"), true);
    m_emptyFolders.insert(QStringLiteral("archiveEntries"), names);
    m_emptyFolders.insert(QStringLiteral("otherFolders"), other.size());
    m_emptyFolders.insert(QStringLiteral("archiveStays"), archiveStays);
    m_emptyFolders.insert(QStringLiteral("removed"), removed);
    if (removed > 0) {
        qInfo("[AppCore] Empty podcast folders removed: %d, archive entries without files: %d, other: %d",
              removed, int(names.size()), int(other.size()));
    }
    emit emptyFoldersChanged();
    // (review) A pass with removal was asked for while a look-only job ran
    if (m_emptyScanClean && !m_emptyJobClean && !busy) {
        m_emptyScanClean = false;
        scanEmptyFolders(true);
    }
}

int AppCore::deleteArchiveEntries()
{
    if (m_mover->isRunning()) {
        emitMessage(tr("Not while downloads are being moved"));
        return 0;
    }
    int deleted = 0;
    const QStringList phone = m_emptyArchivePhone;
    for (int i = 0; i < phone.size(); ++i) {
        const QString path = phone.at(i);
        // Looked at again: only episodes.json (and Sailcast's own extras) in it
        if (EmptyFolders::classify(path) != EmptyFolders::ArchiveOnly) {
            continue;
        }
        // ... and what else is in it is Sailcast's own (a foreign folder.jpg keeps the folder and the entry)
        const QStringList left = QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        bool allOwn = true;
        for (int k = 0; k < left.size() && allOwn; ++k) {
            allOwn = left.at(k) == QLatin1String("episodes.json") || m_folderExtras->isOwnExtra(path, left.at(k));
        }
        if (!allOwn) {
            continue;
        }
        const QSet<QString> one = QSet<QString>() << path;
        LocalFolders::removeFile(QDir(path).filePath(QStringLiteral("episodes.json")));
        removeEmptyFolders(one);
        if (!QFileInfo::exists(path)) {
            ++deleted;
            qInfo("[AppCore] Removed the archive entry without files %s", qPrintable(QFileInfo(path).fileName()));
        }
    }
    const QStringList card = m_emptyArchiveCard;
    if (!card.isEmpty()) {
        m_folderPool.start(new CardArchiveDeleteJob(this, card));
        deleted += card.size();
    }
    m_emptyArchivePhone.clear();
    m_emptyArchiveCard.clear();
    m_emptyFolders.insert(QStringLiteral("archiveEntries"), QStringList());
    emit emptyFoldersChanged();
    if (card.isEmpty()) {
        scanEmptyFolders(false);
    }
    return deleted;
}

// (422) Once a day: after the start (not while the app starts up) and then
// every 24 hours while it runs; a pass less than 20 hours after the last
// one is left out (many starts a day)
void AppCore::dailyEmptyFolders()
{
    const qint64 last = m_database->setting(QStringLiteral("cleanup.emptyFoldersAt")).toLongLong();
    const qint64 now = QDateTime::currentDateTime().toTime_t();
    if (now - last >= 20 * 3600 || last > now) {
        m_database->setSetting(QStringLiteral("cleanup.emptyFoldersAt"), QString::number(now));
        scanEmptyFolders(true);
    }
    QTimer::singleShot(24 * 3600 * 1000, this, &AppCore::dailyEmptyFolders);
}

// (421) "~/Downloads/gpodder", "Memory card: Podcasts/gpodder"
QString AppCore::gpodderPlaceName(const QString &folder) const
{
    // (the cards of the search's start: a rescan in between changes nothing here)
    for (int i = 0; i < m_gpodderSearchMounts.size(); ++i) {
        const QString mount = m_gpodderSearchMounts.at(i);
        if (!mount.isEmpty() && (QDir::cleanPath(folder) == QDir::cleanPath(mount) || isInside(folder, mount))) {
            const QString rel = QDir(mount).relativeFilePath(folder);
            return rel.isEmpty() || rel == QLatin1String(".") ? tr("Memory card")
                                                              : tr("Memory card: %1").arg(rel);
        }
    }
    const QString home = QDir::homePath();
    if (folder == home) {
        return QStringLiteral("~");
    }
    return isInside(folder, home) ? QStringLiteral("~/") + QDir(home).relativeFilePath(folder) : folder;
}

void AppCore::gpodderFilesSearch(const QString &gpodderDb, const QString &extraFolder)
{
    if (gpodderDb.isEmpty()) {      // no file (yet): no old result either
        ++m_gpodderSearchSerial;
        m_gpodderSearch.clear();
        emit gpodderSearchChanged();
        return;
    }
    QString error;
    const QSet<QString> folders = GpodderFiles::downloadFolders(gpodderDb, &error);
    m_gpodderSearchDb = gpodderDb;
    m_gpodderSearchExtra = extraFolder;
    const int serial = ++m_gpodderSearchSerial;
    m_gpodderSearch.clear();
    if (!error.isEmpty()) {
        m_gpodderSearch.insert(QStringLiteral("error"), error);
        m_gpodderSearch.insert(QStringLiteral("done"), true);
        emit gpodderSearchChanged();
        return;
    }
    // The places Sailcast may read (Sailjail); not gPodder's own folder
    QStringList roots;
    if (!extraFolder.isEmpty()) {
        roots << extraFolder;   // first: chosen by hand, maybe below another root
    }
    roots << QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
          << QStandardPaths::writableLocation(QStandardPaths::MusicLocation)
          << QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    QStringList mounts;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).mounted && cards.at(i).ready && !cards.at(i).mountPoint.isEmpty()) {
            roots << cards.at(i).mountPoint;
            mounts << cards.at(i).mountPoint;
        }
    }
    m_gpodderSearchMounts = mounts;
    m_gpodderSearchRoots = roots;
    m_gpodderSearch.insert(QStringLiteral("running"), true);
    emit gpodderSearchChanged();
    qInfo("gPodder files: searching %d places for %d podcast folders", roots.size(), folders.size());
    m_gpodderPool.start(new GpodderBaseJob(this, serial, roots, folders, &m_gpodderCancel));
}

// (421) One report per folder found (and per root: files copied flat into
// it), the most usable first; a place whose usable files are all in a place
// above is left out (the same files copied twice)
struct AppCore::GpodderScanState
{
    struct Place { QString base; GpodderFilesReport report; QSet<qint64> usable; bool originals = false; };
    QStringList candidates;
    int next = 0;
    QList<Place> places;
    QSet<qint64> wanted;        // episodes of Sailcast that gPodder has as downloaded, not here yet
    int total = 0;
    int unknown = 0;
    int alreadyHere = 0;
    bool any = false;
    QString error;
};

void AppCore::onGpodderBasesFound(int serial, const QStringList &bases)
{
    if (serial != m_gpodderSearchSerial) {
        return;     // an older search
    }
    // The folders with the most podcast folders (a common folder name can
    // turn up in many places). (431) The scans need the database, so they run
    // here, but one place per pass of the event loop: the page stays alive
    m_gpodderScan = QSharedPointer<GpodderScanState>::create();
    QStringList candidates = bases.mid(0, 12);
    for (int i = 0; i < m_gpodderSearchRoots.size(); ++i) {
        const QString root = QDir::cleanPath(m_gpodderSearchRoots.at(i));
        if (!candidates.contains(root)) {
            candidates << root;
        }
    }
    m_gpodderScan->candidates = candidates;
    gpodderSearchStep(serial);
}

void AppCore::gpodderSearchStep(int serial)
{
    if (serial != m_gpodderSearchSerial || !m_gpodderScan || m_gpodderCancel.load()) {
        return;     // an older search, or the app is closing
    }
    GpodderScanState &state = *m_gpodderScan;
    if (state.next < state.candidates.size()) {
        const QString base = state.candidates.at(state.next++);
        if (QFileInfo(base).isDir()) {
            GpodderScanState::Place place;
            place.base = base;
            place.report = GpodderFiles::scan(m_database, m_gpodderSearchDb, place.base, false);
            if (!place.report.ok) {
                state.error = place.report.error;
            } else {
                if (!state.any) {
                    state.any = true;
                    state.total = place.report.total;
                    state.unknown = place.report.unknown;
                    state.alreadyHere = place.report.alreadyHere;
                }
                for (int k = 0; k < place.report.entries.size(); ++k) {
                    const GpodderFileEntry &entry = place.report.entries.at(k);
                    if (entry.status == GpodderFileEntry::Found || entry.status == GpodderFileEntry::SizeDiffers) {
                        place.usable.insert(entry.episodeId);
                        state.wanted.insert(entry.episodeId);
                    } else if (entry.status == GpodderFileEntry::Missing) {
                        state.wanted.insert(entry.episodeId);
                    } else if (entry.status == GpodderFileEntry::AlreadyHere && !entry.source.isEmpty()) {
                        place.originals = true;     // (434) taken over before, the original still here
                    }
                }
                if (!place.usable.isEmpty() || place.originals) {
                    state.places.append(place);
                }
            }
        }
        QTimer::singleShot(0, this, [this, serial]() { gpodderSearchStep(serial); });
        return;
    }
    gpodderSearchFinish();
}

void AppCore::gpodderSearchFinish()
{
    typedef GpodderScanState::Place Place;
    QList<Place> places = m_gpodderScan->places;
    const QSet<qint64> wanted = m_gpodderScan->wanted;
    const int total = m_gpodderScan->total;
    const int unknown = m_gpodderScan->unknown;
    const int alreadyHere = m_gpodderScan->alreadyHere;
    const bool any = m_gpodderScan->any;
    const QString error = m_gpodderScan->error;
    m_gpodderScan.clear();
    std::stable_sort(places.begin(), places.end(), [](const Place &a, const Place &b) {
        return a.usable.size() > b.usable.size();
    });
    QSet<qint64> covered;
    QVariantList locations;
    for (int i = 0; i < places.size(); ++i) {
        const Place &place = places.at(i);
        QSet<qint64> rest = place.usable;
        rest.subtract(covered);
        QVariantMap map;
        if (rest.isEmpty()) {
            // (434) Only originals of files already taken over: listed if some exist twice
            if (!place.originals) {
                continue;
            }
            map = gpodderReportMap(place.report);
            if (map.value(QStringLiteral("twice")).toInt() == 0 || !place.usable.isEmpty()) {
                continue;
            }
        } else {
            map = gpodderReportMap(place.report);
        }
        map.insert(QStringLiteral("base"), place.base);
        map.insert(QStringLiteral("place"), gpodderPlaceName(place.base));
        map.insert(QStringLiteral("alsoAbove"), place.usable.size() - rest.size());
        locations.append(map);
        covered.unite(place.usable);
    }
    QSet<qint64> notFound = wanted;
    notFound.subtract(covered);
    m_gpodderSearch.clear();
    m_gpodderSearch.insert(QStringLiteral("done"), true);
    m_gpodderSearch.insert(QStringLiteral("error"), any ? QString()
                                                    : !error.isEmpty() ? error : QStringLiteral("No folder to search"));
    m_gpodderSearch.insert(QStringLiteral("total"), total);
    m_gpodderSearch.insert(QStringLiteral("unknown"), unknown);
    m_gpodderSearch.insert(QStringLiteral("alreadyHere"), alreadyHere);
    m_gpodderSearch.insert(QStringLiteral("notFound"), notFound.size());
    m_gpodderSearch.insert(QStringLiteral("locations"), locations);
    qInfo("gPodder files: %d places with files, %d not found, %d already here, %d unknown",
          locations.size(), notFound.size(), alreadyHere, unknown);
    emit gpodderSearchChanged();
}

bool AppCore::gpodderFilesStart(const QString &gpodderDb, const QString &baseFolder, const QString &mode,
                                const QVariantList &podcastIds)
{
    if (mode != QLatin1String("move") && mode != QLatin1String("copy") && mode != QLatin1String("leave")) {
        return false;
    }
    const GpodderFilesReport report = onlyPodcasts(GpodderFiles::scan(m_database, gpodderDb, baseFolder), podcastIds);
    if (!report.ok || report.usable() == 0) {
        return false;
    }
    if (mode == QLatin1String("leave")) {
        int failed = 0;
        const int done = leaveInPlace(report, &failed);
        emitMessage(failed > 0 ? tr("%n files taken over where they are, %1 not", "", done).arg(failed)
                               : tr("%n files taken over where they are", "", done));
        return done > 0;
    }
    return startTakeOver(report, mode == QLatin1String("move"), QStringLiteral("gpodder"));
}

GpodderFilesReport AppCore::onlyPodcasts(const GpodderFilesReport &report, const QVariantList &podcastIds)
{
    if (podcastIds.isEmpty()) {
        return report;
    }
    QSet<qint64> wanted;
    for (int i = 0; i < podcastIds.size(); ++i) {
        wanted.insert(podcastIds.at(i).toLongLong());
    }
    GpodderFilesReport only = report;
    only.entries.clear();
    only.found = 0;
    only.sizeDiffers = 0;
    only.usableBytes = 0;
    for (int i = 0; i < report.entries.size(); ++i) {
        const GpodderFileEntry &entry = report.entries.at(i);
        if (!wanted.contains(entry.podcastId)) {
            continue;
        }
        only.entries.append(entry);
        if (entry.status == GpodderFileEntry::Found) {
            ++only.found;
            only.usableBytes += entry.size;
        } else if (entry.status == GpodderFileEntry::SizeDiffers) {
            ++only.sizeDiffers;
            only.usableBytes += entry.size;
        }
    }
    return only;
}

// (434) "Leave where they are": the episode gets the file as its download, where it lies, and
// is kept (never deleted automatically; the clean-up and "Move downloads" leave it alone).
// Nothing is copied: no space needed. A file of a card only while that card is there.
int AppCore::leaveInPlace(const GpodderFilesReport &report, int *failed)
{
    int done = 0;
    *failed = 0;
    const QHash<QString, qint64> owners = m_database->downloadPathOwners();
    QSet<QString> used;
    QSet<qint64> podcasts;
    QList<qint64> changed;
    // (434, review) One transaction for all rows (thousands of files: one commit, not two per file)
    QSqlDatabase db = m_database->handle();
    const bool batch = db.transaction();
    for (int i = 0; i < report.entries.size(); ++i) {
        const GpodderFileEntry &entry = report.entries.at(i);
        if (entry.status != GpodderFileEntry::Found && entry.status != GpodderFileEntry::SizeDiffers) {
            continue;
        }
        // The real file (a link is followed: the link may go with the other app)
        const QString path = QFileInfo(entry.source).canonicalFilePath();
        const EpisodeRow e = m_database->episode(entry.episodeId);
        if (path.isEmpty() || !e.id || e.downloaded || owners.contains(path) || owners.contains(entry.source)
                || used.contains(path) || m_downloads->isActive(e.id) || isInside(path, m_downloads->downloadDirectory())
                || (m_downloads->isCardPath(path) && m_cards->pathState(path) != RemovableMedia::CardAvailable)) {
            ++*failed;
            continue;
        }
        used.insert(path);
        if (!m_database->setDownloaded(e.id, path) || !m_database->setArchiveFile(e.id, QFileInfo(path).fileName())) {
            ++*failed;
            continue;
        }
        setKeptInPlace(e.id, true, false);
        podcasts.insert(e.podcastId);
        ++done;
        changed.append(e.id);
    }
    if (batch && !db.commit()) {
        qWarning("Import files: commit failed: %s", qPrintable(db.lastError().text()));
        db.rollback();
        m_keptInPlaceLoaded = false;     // read again from the database
        m_keptInPlaceIds.clear();
        m_keptInPlaceDirty = false;
        *failed += done;
        return 0;
    }
    // Single rows told one by one only for a few; many: the dataChanged below reloads the lists
    if (changed.size() <= 50) {
        for (int i = 0; i < changed.size(); ++i) {
            emit episodeChanged(int(changed.at(i)));
        }
    }
    saveKeptInPlace();
    for (QSet<qint64>::const_iterator it = podcasts.constBegin(); it != podcasts.constEnd(); ++it) {
        markFoldersChanged(*it);
    }
    qInfo("Import files: %d taken over where they are, %d not", done, *failed);
    emit dataChanged();
    return done;
}

bool AppCore::startTakeOver(const GpodderFilesReport &report, bool move, const QString &app)
{
    if (m_mover->isRunning()) {
        emitMessage(tr("Another move is running"));
        return false;
    }
    if (moveHindered()) {
        return false;
    }
    if (m_updater->isBusy() || m_sync->isRunning()) {
        emitMessage(tr("Please wait until updates and the sync are finished"));
        return false;
    }
    const GpodderFilesPlan plan = gpodderFilesPlan(report, move);
    // (434) A move per file: what can be moved is moved, the rest copied; a stop, a refused
    // file or a card taken out still ends a job in between - what was moved stays moved
    if (plan.items.isEmpty()) {
        return false;
    }
    m_moveTargets.clear();
    m_moveSkippedAtStart = 0;
    m_moveSkippedTitle.clear();
    // (431, review) Only episodes without a download now: what the job takes over; one that
    // has a file of Sailcast already must not be kept because of the other app's mark
    QList<qint64> keepIds = plan.keep;
    if (m_database->setting(app + QStringLiteral(".keepPlayed")) == QLatin1String("1")) {
        keepIds += plan.played;    // (424) the played ones are kept too: the clean-up leaves them
    }
    for (int i = 0; i < keepIds.size(); ++i) {
        if (!m_database->episode(keepIds.at(i)).downloaded) {
            m_importKeep.append(keepIds.at(i));     // (an earlier list not done yet stays)
        }
    }
    m_moveImport = true;
    if (!m_mover->start(plan.items)) {
        m_moveImport = false;
        m_importKeep.clear();
        return false;
    }
    m_downloads->setMoveState(plan.podcasts, m_mover->partPaths());
    qInfo("Import files (%s): started - %d files of %d podcasts (%s, %d copied instead)", qPrintable(app),
          plan.items.size(), plan.podcasts.size(), move ? "move" : "copy", plan.copiedInstead);
    emit moveStatusChanged();
    emit dataChanged();
    return true;
}

// ---------------------------------------------------------------------------
// (434) Import from Podcatcher and PodQast (and the common entry for gPodder)

static AppImport::App appOf(const QString &app)
{
    return app == QLatin1String("podcatcher") ? AppImport::Podcatcher
         : app == QLatin1String("podqast") ? AppImport::Podqast : AppImport::Unknown;
}

QVariantMap AppCore::importApp(const QString &app, const QString &path)
{
    QVariantMap result;
    const AppImport::App detected = AppImport::detect(path);
    const QString detectedName = detected == AppImport::Podcatcher ? QStringLiteral("podcatcher")
                               : detected == AppImport::Podqast ? QStringLiteral("podqast") : QString();
    result.insert(QStringLiteral("app"), detectedName);
    QString problem;
    if (!QFileInfo(path).isFile()) {
        problem = tr("File not found: %1").arg(path);
    } else if (!detectedName.isEmpty() && detectedName != app) {
        problem = detected == AppImport::Podcatcher
                ? tr("This is a database of Podcatcher, not of this app. Use the Podcatcher entry for it.")
                : tr("This is a database of PodQast, not of this app. Use the PodQast entry for it.");
    }
    if (problem.isEmpty() && app == QLatin1String("gpodder")) {
        const bool ok = importGpodder(path);
        result.insert(QStringLiteral("ok"), ok);
        return result;
    }
    if (problem.isEmpty() && detected == AppImport::Unknown) {
        problem = app == QLatin1String("podcatcher")
                ? tr("Not a Podcatcher database. The file is called podcatcher.sql.")
                : tr("Not a PodQast database. The file is called podqast.sqlite.");
    }
    if (problem.isEmpty() && (m_updater->isBusy() || m_sync->isRunning())) {
        // (436, AL28) Only said: not kept as the import's error, the summary
        // of the last import stays (the page also waits with the button)
        emitMessage(tr("Please wait until updates and the sync are finished"));
        result.insert(QStringLiteral("ok"), false);
        result.insert(QStringLiteral("busy"), true);
        return result;
    }
    GpodderImportResult r;
    if (problem.isEmpty()) {
        r = AppImport::run(appOf(app), m_database, path);
        if (!r.ok) {
            problem = r.error;
        }
    }
    if (!problem.isEmpty()) {
        m_database->setSetting(app + QStringLiteral(".importError"), problem);
        emit settingsChanged();
        emitMessage(tr("Import failed: %1").arg(problem));
        result.insert(QStringLiteral("ok"), false);
        result.insert(QStringLiteral("error"), problem);
        return result;
    }
    m_database->setSetting(app + QStringLiteral(".dbPath"), path);
    m_database->setSetting(app + QStringLiteral(".importError"), QString());
    m_database->setSetting(app + QStringLiteral(".importInfo"),
                           QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
                           .arg(r.podcastsAdded + r.podcastsExisting).arg(r.episodesAdded + r.episodesMerged)
                           .arg(r.played).arg(r.inProgress).arg(QDateTime::currentDateTime().toTime_t())
                           .arg(r.favorites).arg(r.queued).arg(r.notImported));
    qInfo("Import %s: %d podcasts added, %d there, %d episodes added, %d merged, %d played, %d begun,"
          " %d favorites (%d without a file), %d queued, %d not subscribed", qPrintable(app), r.podcastsAdded,
          r.podcastsExisting, r.episodesAdded, r.episodesMerged, r.played, r.inProgress, r.favorites,
          r.favoritesNoFile, r.queued, r.notImported);
    reloadQueue();
    emit queueChanged();
    emit dataChanged();
    emit favoritesChanged(0);   // (445) PodQast's favorites
    emit settingsChanged();
    if (m_notesScan) {
        m_notesScan->start();
    }
    emitMessage(tr("%n podcasts added, %1 episodes, %2 played", "", r.podcastsAdded)
                .arg(r.episodesAdded + r.episodesMerged).arg(r.played));
    updateAll();
    result.insert(QStringLiteral("ok"), true);
    return result;
}

QVariantMap AppCore::appImportInfo(const QString &app) const
{
    if (app == QLatin1String("gpodder")) {
        QVariantMap map = gpodderImportInfo();
        map.insert(QStringLiteral("dbPath"), m_database->setting(QStringLiteral("gpodder.dbPath")));
        return map;
    }
    QVariantMap map;
    map.insert(QStringLiteral("error"), m_database->setting(app + QStringLiteral(".importError")));
    map.insert(QStringLiteral("dbPath"), m_database->setting(app + QStringLiteral(".dbPath")));
    const QStringList parts = m_database->setting(app + QStringLiteral(".importInfo")).split(QLatin1Char('|'));
    if (parts.size() == 8) {
        map.insert(QStringLiteral("podcasts"), parts.at(0).toInt());
        map.insert(QStringLiteral("episodes"), parts.at(1).toInt());
        map.insert(QStringLiteral("played"), parts.at(2).toInt());
        map.insert(QStringLiteral("inProgress"), parts.at(3).toInt());
        const QDateTime at = QDateTime::fromTime_t(parts.at(4).toUInt());
        map.insert(QStringLiteral("time"), QLocale().toString(at.time(), QLocale::ShortFormat));
        map.insert(QStringLiteral("date"), QLocale().toString(at.date(), QLocale::ShortFormat));
        map.insert(QStringLiteral("today"), at.date() == QDate::currentDate());
        map.insert(QStringLiteral("favorites"), parts.at(5).toInt());
        map.insert(QStringLiteral("queued"), parts.at(6).toInt());
        map.insert(QStringLiteral("notImported"), parts.at(7).toInt());
        map.insert(QStringLiteral("imported"), true);
    } else {
        map.insert(QStringLiteral("imported"), false);
    }
    return map;
}

GpodderFilesReport AppCore::filesReportOf(const QString &app, const QString &base)
{
    if (app == QLatin1String("gpodder")) {
        return GpodderFiles::scan(m_database, m_database->setting(QStringLiteral("gpodder.dbPath")), base);
    }
    // Not given: Downloads/<app>, where the help says to copy them
    const QString folder = base.isEmpty()
            ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + QLatin1Char('/') + app : base;
    return AppImport::files(appOf(app), m_database, m_database->setting(app + QStringLiteral(".dbPath")), folder);
}

QVariantMap AppCore::appFilesReport(const QString &app, const QString &baseFolder, const QVariantList &podcastIds)
{
    const GpodderFilesReport full = filesReportOf(app, baseFolder);
    QVariantMap map = gpodderReportMap(onlyPodcasts(full, podcastIds));
    if (!podcastIds.isEmpty()) {
        map.insert(QStringLiteral("podcasts"), gpodderReportMap(full).value(QStringLiteral("podcasts")));
    }
    const QString folder = baseFolder.isEmpty() && app != QLatin1String("gpodder")
            ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + QLatin1Char('/') + app : baseFolder;
    map.insert(QStringLiteral("base"), folder);
    map.insert(QStringLiteral("place"), folder.isEmpty() ? QString() : gpodderPlaceName(folder));
    return map;
}

bool AppCore::appFilesStart(const QString &app, const QString &baseFolder, const QString &mode,
                            const QVariantList &podcastIds)
{
    if (app == QLatin1String("gpodder")) {
        return gpodderFilesStart(m_database->setting(QStringLiteral("gpodder.dbPath")), baseFolder, mode, podcastIds);
    }
    if (mode != QLatin1String("move") && mode != QLatin1String("copy") && mode != QLatin1String("leave")) {
        return false;
    }
    const GpodderFilesReport report = onlyPodcasts(filesReportOf(app, baseFolder), podcastIds);
    if (!report.ok || report.usable() == 0) {
        return false;
    }
    if (mode == QLatin1String("leave")) {
        int failed = 0;
        const int done = leaveInPlace(report, &failed);
        emitMessage(failed > 0 ? tr("%n files taken over where they are, %1 not", "", done).arg(failed)
                               : tr("%n files taken over where they are", "", done));
        return done > 0;
    }
    return startTakeOver(report, mode == QLatin1String("move"), app);
}

bool AppCore::importDbPresent(const QString &path) const
{
    return !path.isEmpty() && QFileInfo(path).isFile();
}

int AppCore::appFilesDeleteOriginals(const QString &app, const QString &baseFolder)
{
    if (m_mover->isRunning()) {
        return 0;
    }
    const GpodderFilesReport report = filesReportOf(app, baseFolder);
    const QHash<QString, qint64> owners = m_database->downloadPathOwners();
    int deleted = 0;
    int failed = 0;
    for (int i = 0; i < report.entries.size(); ++i) {
        const GpodderFileEntry &entry = report.entries.at(i);
        if (entry.status != GpodderFileEntry::AlreadyHere || entry.source.isEmpty()) {
            continue;
        }
        const EpisodeRow e = m_database->episode(entry.episodeId);
        const QFileInfo mine(e.downloadPath);
        const QFileInfo original(entry.source);
        // Only a second copy of the same size; never the file Sailcast plays, never one that
        // another episode of Sailcast uses
        if (!e.downloaded || !mine.isFile() || !original.isFile() || mine.size() != original.size()
                || mine.canonicalFilePath() == original.canonicalFilePath()
                || owners.contains(original.canonicalFilePath()) || owners.contains(original.absoluteFilePath())) {
            continue;
        }
        if (LocalFolders::removeFile(original.absoluteFilePath())) {
            ++deleted;
        } else {
            ++failed;
        }
    }
    qInfo("Import files (%s): %d originals deleted, %d not", qPrintable(app), deleted, failed);
    emitMessage(failed > 0 ? tr("%n originals deleted, %1 could not be deleted", "", deleted).arg(failed)
                           : tr("%n originals deleted", "", deleted));
    return deleted;
}

// (419) After a job with gPodder files: the ones gPodder had marked "keep",
// one per pass of the event loop, with one message at the end
void AppCore::keepImported()
{
    if (m_importKeep.isEmpty() || (m_mover && m_mover->isRunning())) {
        m_quietMessages = false;
        if (m_importKeep.isEmpty() && m_importKeepFailed > 0) {
            emitMessage(tr("%n gPodder files could not be kept", "", m_importKeepFailed));
            m_importKeepFailed = 0;
        }
        return;     // (a list left by a new job running: the next end of a job goes on)
    }
    const qint64 id = m_importKeep.takeFirst();
    const EpisodeRow e = m_database->episode(id);
    if (e.id && e.downloaded && !isKept(e) && id != m_currentEpisode) {
        m_quietMessages = true;
        keepEpisode(int(id));
        m_quietMessages = false;
        if (!isKept(m_database->episode(id))) {
            ++m_importKeepFailed;
        }
    }
    if (m_importKeep.isEmpty()) {
        emit dataChanged();
        if (m_importKeepFailed > 0) {
            emitMessage(tr("%n gPodder files could not be kept", "", m_importKeepFailed));
            m_importKeepFailed = 0;
        }
        return;
    }
    QTimer::singleShot(0, this, &AppCore::keepImported);
}

void AppCore::forgetIdCaches()
{
    // (413, code review) caches keyed by ids of the old database
    m_cardKeptIds.clear();
    m_cardKeptLoaded = false;
    m_keptByHandIds.clear();
    m_keptByHandLoaded = false;
    m_keptByHandDirty = false;
    m_keptInPlaceIds.clear();       // (434, review) ids of the old database too
    m_keptInPlaceLoaded = false;
    m_keptInPlaceDirty = false;
    m_rekeepIds.clear();            // (464)
    m_rekeepLoaded = false;
    m_resumable.clear();
    m_metadataDirty.clear();
    m_autoWaitingCard.clear();
    m_downloadByPlaylist.clear();
    m_triageByPlaylist.clear();
}

// (464) --- Restore, also from another phone (NEWPHONE-PLAN, N1) ---------------

QHash<QString, QString> AppCore::storedCardUuids() const
{
    QHash<QString, QString> known;
    const QStringList lines = m_database->setting(QStringLiteral("cards.known")).split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        const QStringList parts = lines.at(i).split(QLatin1Char('\t'));
        if (parts.size() == 2 && !parts.at(0).isEmpty() && !parts.at(1).isEmpty()) {
            known.insert(parts.at(0), parts.at(1));
        }
    }
    return known;
}

QString AppCore::installId()
{
    if (!m_installId.isEmpty()) {
        return m_installId;
    }
    const QString path = QFileInfo(databasePath()).absolutePath() + QStringLiteral("/install-id");
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QString stored = QString::fromLatin1(file.read(64)).trimmed();
        if (stored.size() == 32) {
            m_installId = stored;
            return m_installId;
        }
    }
    m_installId = QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(m_installId.toLatin1()) != m_installId.size() || !out.commit()) {
        qWarning("Restore: the id of this installation could not be saved");
    }
    return m_installId;
}

// "/home/nemo/Music/x" -> "/home/nemo", "/run/media/nemo/CARD/x" -> "/run/media/nemo"
static QString userFolderOf(const QString &path, const QString &parent)
{
    if (!path.startsWith(parent + QLatin1Char('/'))) {
        return QString();
    }
    const QString user = path.mid(parent.size() + 1).section(QLatin1Char('/'), 0, 0);
    return user.isEmpty() ? QString() : parent + QLatin1Char('/') + user;
}

bool AppCore::adoptRestored()
{
    const QString homeParent = QStringLiteral("/home");
    const QString mediaParent = QStringLiteral("/run/media");
    const QString home = QDir::homePath();
    const QString media = mediaParent + QLatin1Char('/') + QFileInfo(home).fileName();
    const QString storedId = m_database->setting(QStringLiteral("backup.installId"));
    const QString storedHome = m_database->setting(QStringLiteral("backup.home"));

    // The user folders the database speaks of that are not the ones of this phone
    QStringList paths = m_database->downloadPathOwners().keys();
    const QStringList folderKeys { QStringLiteral("archive.dir"), QStringLiteral("archive.oldRoots"),
                                   QStringLiteral("downloads.dir") };
    for (int i = 0; i < folderKeys.size(); ++i) {
        paths += m_database->setting(folderKeys.at(i)).split(QLatin1Char('\n'), QString::SkipEmptyParts);
    }
    const QList<Database::LocalPodcast> books = m_database->localBooks();      // (478)
    for (const Database::LocalPodcast &book : books) {
        paths.append(book.path);
    }
    QHash<QString, QString> folders;        // of the other phone -> of this one
    for (int i = 0; i < paths.size(); ++i) {
        if (paths.at(i).startsWith(home + QLatin1Char('/'))) {
            continue;
        }
        const QString otherHome = userFolderOf(paths.at(i), homeParent);
        if (!otherHome.isEmpty() && otherHome != home) {
            folders.insert(otherHome, home);
        }
        const QString otherMedia = userFolderOf(paths.at(i), mediaParent);
        if (!otherMedia.isEmpty() && otherMedia != media) {
            folders.insert(otherMedia, media);
        }
    }
    const bool homeDiffers = !storedHome.isEmpty() && storedHome != home;
    // A backup from before 464 has no id: other user folders tell the other phone
    const bool foreign = storedId.isEmpty() ? homeDiffers || !folders.isEmpty()
                                            : homeDiffers || storedId != installId();
    if (homeDiffers) {
        folders.insert(storedHome, home);
    }

    if (!m_database->beginBatch()) {
        return false;
    }
    bool ok = true;
    if (foreign) {
        for (QHash<QString, QString>::const_iterator it = folders.constBegin(); ok && it != folders.constEnd(); ++it) {
            ok = m_database->replaceDownloadFolder(it.key(), it.value())
                    && m_database->replaceLocalFolder(it.key(), it.value());
        }
        // (478) The chosen folders, too: only what is listed there is protected
        QList<LocalRoot> roots = localRoots();
        QStringList ignored = localIgnored();
        for (QHash<QString, QString>::const_iterator it = folders.constBegin(); it != folders.constEnd(); ++it) {
            for (int i = 0; i < roots.size(); ++i) {
                if (roots.at(i).path.startsWith(it.key() + QLatin1Char('/'))) {
                    roots[i].path = it.value() + roots.at(i).path.mid(it.key().size());
                }
            }
            for (int i = 0; i < ignored.size(); ++i) {
                if (ignored.at(i).startsWith(it.key() + QLatin1Char('/'))) {
                    ignored[i] = it.value() + ignored.at(i).mid(it.key().size());
                }
            }
        }
        if (!roots.isEmpty()) {
            setLocalRoots(roots);
            m_database->setSetting(QStringLiteral("local.ignored"), ignored.join(QLatin1Char('\n')));
        }
        for (int i = 0; ok && i < folderKeys.size(); ++i) {
            const QString before = m_database->setting(folderKeys.at(i));
            QStringList lines = before.split(QLatin1Char('\n'), QString::SkipEmptyParts);
            for (int k = 0; k < lines.size(); ++k) {
                for (QHash<QString, QString>::const_iterator it = folders.constBegin(); it != folders.constEnd(); ++it) {
                    if (lines.at(k) == it.key() || lines.at(k).startsWith(it.key() + QLatin1Char('/'))) {
                        lines[k] = it.value() + lines.at(k).mid(it.key().size());
                        break;
                    }
                }
            }
            const QString after = lines.join(QLatin1Char('\n'));
            if (after != before) {
                ok = m_database->setSetting(folderKeys.at(i), after);
            }
        }
    }
    if (ok && foreign) {
        TranscriptCopies::forgetAll(m_database);        // (478)
        // (471) The steps of the move belong to the old phone, also "nothing by itself"
        if (phoneResting()) {
            applyPhoneResting(false);
        }
        const char *const steps[] = { "move.way", "move.backupAt", "move.backupPath", "move.backupCard" };
        for (int i = 0; ok && i < 4; ++i) {
            ok = m_database->setSetting(QLatin1String(steps[i]), QString());
        }
    }
    // What was kept - before the archive folder is reset (it is part of the rule)
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    QSet<qint64> keptIds;
    for (int i = 0; ok && i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        // (a card that is not visible is not known as one: its own list decides then)
        const bool offCard = !m_downloads->isCardPath(e.downloadPath) && e.downloadPath.startsWith(mediaParent + QLatin1Char('/'));
        if (isProtectedFromCleanup(e) || (offCard && (cardKept().contains(e.id) || keptByHand().contains(e.id)))) {
            keptIds.insert(e.id);
        }
    }
    // The archive folder must be usable here (e.g. /tmp of the desktop tool is not); one on a
    // memory card stays, the card may come later. A backup without an id that shows no other
    // phone: only a folder outside of home that is not there. The old folder is remembered as
    // in setArchiveDirectory: files there stay protected
    bool archiveReset = false;
    const QString archive = m_database->setting(QStringLiteral("archive.dir"));
    if (ok && !archive.isEmpty() && (foreign || storedId.isEmpty())
            && !m_downloads->isCardPath(archive) && !archive.startsWith(mediaParent + QLatin1Char('/'))) {
        const bool inHome = isInside(archive, home);
        if (foreign && inHome) {
            QDir().mkpath(archive);
        }
        const QFileInfo info(archive);
        if (!(info.isDir() && info.isWritable()) && (foreign || !inHome)) {
            archiveReset = true;
            QStringList old = oldArchiveRoots();
            if (!old.contains(archive)) {
                old.append(archive);
            }
            ok = m_database->setSetting(QStringLiteral("archive.oldRoots"), old.join(QLatin1Char('\n')))
                    && m_database->setSetting(QStringLiteral("archive.dir"), QString());
        }
    }
    // What was downloaded in the backup, with the place on this phone
    if (ok) {
        QStringList wanted;
        for (int i = 0; i < downloads.size(); ++i) {
            const EpisodeRow &e = downloads.at(i);
            const bool kept = keptIds.contains(e.id);
            wanted.append(QString::number(e.id) + QLatin1Char('\t') + (kept ? QLatin1Char('k') : QLatin1Char('-'))
                          + QLatin1Char('\t') + e.downloadPath);
        }
        ok = m_database->setSetting(QStringLiteral("restore.wanted"), wanted.join(QLatin1Char('\n')))
                && m_database->setSetting(QStringLiteral("restore.foreign"), foreign ? QStringLiteral("1") : QString())
                && m_database->setSetting(QStringLiteral("restore.archiveReset"), archiveReset ? QStringLiteral("1") : QString())
                && m_database->setSetting(QStringLiteral("restore.relink"), QStringLiteral("1"))
                && m_database->setSetting(QStringLiteral("restore.adopt"), QString())      // (472) done
                // (467) What a restore before this one left in the backup
                && m_database->setSetting(QStringLiteral("restore.missing"), QString())
                && m_database->setSetting(QStringLiteral("restore.passwords"), QString())
                && m_database->setSetting(QStringLiteral("restore.done"), QString())
                && m_database->setSetting(QStringLiteral("restore.at"),
                                          foreign ? QString::number(QDateTime::currentMSecsSinceEpoch() / 1000) : QString());
    }
    if (!ok || !m_database->commitBatch()) {
        const QString error = m_database->lastError();
        m_database->rollbackBatch();
        qWarning("Restore: the folders could not be adapted: %s", qPrintable(error));
        return false;
    }
    qInfo("Restore: backup of %s, %d user folders written anew%s", foreign ? "another phone" : "this phone",
          foreign ? int(folders.size()) : 0, archiveReset ? ", archive folder back to the default" : "");
    return true;
}

QHash<qint64, AppCore::RestoreEntry> AppCore::restoreWanted() const
{
    QHash<qint64, RestoreEntry> wanted;
    const QStringList lines = m_database->setting(QStringLiteral("restore.wanted"))
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
    for (int i = 0; i < lines.size(); ++i) {
        const qint64 id = lines.at(i).section(QLatin1Char('\t'), 0, 0).toLongLong();
        if (id > 0) {
            RestoreEntry entry;
            entry.kept = lines.at(i).section(QLatin1Char('\t'), 1, 1) == QLatin1String("k");
            entry.path = lines.at(i).section(QLatin1Char('\t'), 2);
            wanted.insert(id, entry);
        }
    }
    return wanted;
}

bool AppCore::relinkPending() const
{
    return m_database->setting(QStringLiteral("restore.relink")) == QLatin1String("1");
}

void AppCore::startRelink()
{
    m_relink = RelinkJob();
    m_relink.active = true;
    m_relink.wanted = restoreWanted();
    m_database->setSetting(QStringLiteral("restore.relink"), QStringLiteral("1"));
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        m_relink.podcasts.append(int(podcasts.at(i).id));
    }
    m_relink.total = m_relink.podcasts.size();
    m_relinkTimer->start(10);
    emit restoreResultChanged();
}

void AppCore::relinkAgain()
{
    if (m_relink.active) {
        return;
    }
    if (removalOrMoveBusy()) {
        emitMessage(tr("Please wait until the unsubscribe or move is finished"));
        return;
    }
    if (!m_database->setting(QStringLiteral("restore.missing")).isEmpty()) {
        // (467) With those a card came without: the search takes their entries away
        const QList<EpisodeRow> missing = restoreMissing();
        QSet<qint64> ids;
        for (int i = 0; i < missing.size(); ++i) {
            ids.insert(missing.at(i).id);
        }
        saveNotFoundIds(ids);
    }
    startRelink();
}

// One podcast (or one wait) per call, so the pages stay usable
void AppCore::relinkStep()
{
    if (!m_relink.active) {
        return;
    }
    if (removalOrMoveBusy()) {
        m_relinkTimer->start(1000);     // files and entries are being changed: afterwards
        return;
    }
    if (m_relink.phase == RelinkJob::Phone) {
        if (!m_relink.podcasts.isEmpty()) {
            const PodcastRow podcast = m_database->podcast(m_relink.podcasts.takeFirst());
            if (podcast.id) {
                int removed = 0;
                relinkPhone(podcast, &removed);
            }
            ++m_relink.step;
            m_relinkTimer->start(10);
            emit restoreResultChanged();
            return;
        }
        // Right after the start the cards are not known yet: up to half a minute
        if (!m_cards->firstScanDone() && ++m_relink.waited < 30) {
            m_relinkTimer->start(1000);
            return;
        }
        m_relink.waited = 0;
        // The card: which entries have no file there (worker; an answer that never comes, a
        // hanging card, must not hold the rest: at most a minute)
        m_relink.phase = RelinkJob::Verify;
        m_relink.waiting = m_downloads->verifyCardsNow();
        m_relinkTimer->start(m_relink.waiting ? 60000 : 10);
        return;
    }
    if (m_relink.phase == RelinkJob::Verify) {
        m_relink.waiting = false;
        m_relink.phase = RelinkJob::Card;
        // Files on the card for what is still missing (the backup is older than the move there)
        const QString mount = chosenCardMount();
        if (!mount.isEmpty() && m_cards->pathState(mount) == RemovableMedia::CardAvailable) {
            const QList<EpisodeRow> missing = restoreMissing();
            for (int i = 0; i < missing.size(); ++i) {
                if (!m_relink.podcasts.contains(int(missing.at(i).podcastId))) {
                    m_relink.podcasts.append(int(missing.at(i).podcastId));
                }
            }
        }
    }
    // A rescan the user started before, or the last one still running
    if (m_downloads->isRescanning() && ++m_relink.waited < 60) {
        m_relinkTimer->start(1000);
        return;
    }
    m_relink.cardPodcast = 0;
    if (m_relink.podcasts.isEmpty() || m_downloads->isRescanning()) {
        finishRelink();
        return;
    }
    m_relink.waited = 0;
    const PodcastRow podcast = m_database->podcast(m_relink.podcasts.takeFirst());
    if (!podcast.id) {
        m_relinkTimer->start(10);
        return;
    }
    m_relink.cardPodcast = int(podcast.id);
    m_relinkTimer->start(1000);     // before the call: its end may come at once
    m_relinkRescan = true;
    m_downloads->rescanCardEntries(podcast.id, cardLookFor(podcast));
}

void AppCore::finishRelink()
{
    const int wanted = m_relink.wanted.size();
    m_relink = RelinkJob();
    m_relinkTimer->stop();
    takeKeptBack();
    m_database->setSetting(QStringLiteral("restore.relink"), QString());
    // (467) From now on only these count as missing, not what is deleted later. After "Look
    // again": what was not found before. One on a card that is not there is not among them:
    // restoreMissing sees it when the card comes without the file
    const bool first = m_database->setting(QStringLiteral("restore.missing")).isEmpty();
    const QSet<qint64> before = notFoundIds();
    const QHash<qint64, RestoreEntry> entries = restoreWanted();
    QSet<qint64> notFound;
    for (QHash<qint64, RestoreEntry>::const_iterator it = entries.constBegin(); it != entries.constEnd(); ++it) {
        if (first || before.contains(it.key()) || m_downloads->cardEntryMissing(it.key())) {
            const EpisodeRow e = m_database->episode(it.key());
            if (e.id && (!e.downloaded || m_downloads->cardEntryMissing(e.id))) {
                notFound.insert(e.id);
            }
        }
    }
    saveNotFoundIds(notFound);
    // Which passwords are missing is known on the result page only: the row stays until that
    // page was open after the search
    if (first && (syncConfigured() || hasFeedLogins())) {
        m_database->setSetting(QStringLiteral("restore.passwords"), QStringLiteral("1"));
    }
    qInfo("Restore: %d downloads in the backup, %d without a file here", wanted, int(restoreMissing().size()));
    markFoldersChanged(0);
    emit downloadsChanged();
    emit dataChanged();
    emit restoreResultChanged();
}

// Kept in the backup and found, perhaps at another place: kept there, too. Done once per
// episode (the mark "k" goes, a later "Stop keeping" is not undone); what cannot be marked now
// waits in "restore.rekeep" and is protected until then
void AppCore::takeKeptBack()
{
    QHash<qint64, RestoreEntry> wanted = restoreWanted();
    bool changed = false;
    for (QHash<qint64, RestoreEntry>::iterator it = wanted.begin(); it != wanted.end(); ++it) {
        if (!it.value().kept) {
            continue;
        }
        const EpisodeRow e = m_database->episode(it.key());
        if (!e.id || !e.downloaded || m_downloads->storageMissing(e.downloadPath)) {
            continue;
        }
        const bool done = e.downloadPath == it.value().path ? isProtectedByRules(e) : isKept(e);
        if (!done) {
            setRekeep(e.id, true);
        }
        it.value().kept = false;
        changed = true;
    }
    if (changed) {
        saveRestoreWanted(wanted);
    }
    rekeepPending();
}

void AppCore::saveRestoreWanted(const QHash<qint64, RestoreEntry> &wanted)
{
    QStringList lines;
    for (QHash<qint64, RestoreEntry>::const_iterator it = wanted.constBegin(); it != wanted.constEnd(); ++it) {
        lines.append(QString::number(it.key()) + QLatin1Char('\t')
                     + (it.value().kept ? QLatin1Char('k') : QLatin1Char('-')) + QLatin1Char('\t') + it.value().path);
    }
    m_database->setSetting(QStringLiteral("restore.wanted"), lines.join(QLatin1Char('\n')));
}

const QSet<qint64> &AppCore::rekeepIds() const
{
    if (!m_rekeepLoaded) {
        m_rekeepLoaded = true;
        const QStringList ids = m_database->setting(QStringLiteral("restore.rekeep")).split(QLatin1Char(','), QString::SkipEmptyParts);
        for (int i = 0; i < ids.size(); ++i) {
            m_rekeepIds.insert(ids.at(i).toLongLong());
        }
    }
    return m_rekeepIds;
}

void AppCore::setRekeep(qint64 episodeId, bool on)
{
    if (rekeepIds().contains(episodeId) == on) {
        return;
    }
    if (on) {
        m_rekeepIds.insert(episodeId);
    } else {
        m_rekeepIds.remove(episodeId);
    }
    QStringList ids;
    for (QSet<qint64>::const_iterator it = m_rekeepIds.constBegin(); it != m_rekeepIds.constEnd(); ++it) {
        ids.append(QString::number(*it));
    }
    m_database->setSetting(QStringLiteral("restore.rekeep"), ids.join(QLatin1Char(',')));
}

bool AppCore::keepPending(qint64 episodeId) const
{
    return rekeepIds().contains(episodeId) || m_relink.wanted.value(episodeId).kept;
}

// The episodes that wait for their "kept" mark: downloaded again, or no longer in the player
void AppCore::rekeepPending()
{
    if (m_restoring || m_closing) {
        return;
    }
    const QList<qint64> ids = rekeepIds().toList();
    bool changed = false;
    for (int i = 0; i < ids.size(); ++i) {
        const EpisodeRow e = m_database->episode(ids.at(i));
        if (!e.id) {
            setRekeep(ids.at(i), false);
            continue;
        }
        if (!e.downloaded || e.id == m_currentEpisode || m_downloads->isActive(e.id) || podcastMoving(int(e.podcastId))) {
            continue;
        }
        if (!isKept(e)) {
            if (m_downloads->isCardPath(e.downloadPath)) {
                markCardKept(e);
            } else if (isInside(e.downloadPath, mediaRootFor(e))) {
                m_database->setArchiveFile(e.id, QFileInfo(e.downloadPath).fileName());
                setKeptByHand(e.id, true);
            } else if (!sameFileSystem(e.downloadPath,       // (398) of a target file in it
                                       mediaRootFor(e) + QLatin1Char('/') + QFileInfo(e.downloadPath).fileName())) {
                // (488) A move would copy the file in the GUI thread (phone -> memory card):
                // nothing waits for that here, the file is kept where it lies
                m_database->setArchiveFile(e.id, QFileInfo(e.downloadPath).fileName());
                setKeptInPlace(e.id, true);
            } else {
                QString error;
                if (m_archiver->keepEpisode(e.id, &error).isEmpty()) {
                    qWarning("Restore: a kept file could not be moved to the archive folder: %s", qPrintable(error));
                    continue;       // stays protected, tried again later
                }
                setKeptByHand(e.id, true);
            }
            markFoldersChanged(int(e.podcastId));
            emit episodeChanged(int(e.id));
            changed = true;
        }
        setRekeep(e.id, false);
    }
    if (changed) {
        emit dataChanged();     // (488) the counts and "Kept and archived"
    }
}

// --- Which feed and which sync account the passwords in Sailfish Secrets belong to -------
// They are stored by the podcast's number ("feed-<id>"), which is another podcast in the
// database of another phone. Beside the database, as hashes; written right before a
// replacement, compared right after it. Never the passwords themselves

static QString ownerHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString AppCore::syncOwner() const
{
    return ownerHash(m_database->setting(QStringLiteral("sync.backend")) + QLatin1Char('\n')
                     + m_database->setting(QStringLiteral("sync.server")) + QLatin1Char('\n')
                     + m_database->setting(QStringLiteral("sync.user")));
}

QHash<QString, QString> AppCore::secretOwners() const
{
    QHash<QString, QString> owners;
    QFile file(QFileInfo(databasePath()).absolutePath() + QStringLiteral("/password-owners"));
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromLatin1(file.readAll()).split(QLatin1Char('\n'), QString::SkipEmptyParts);
        for (int i = 0; i < lines.size(); ++i) {
            owners.insert(lines.at(i).section(QLatin1Char('\t'), 0, 0), lines.at(i).section(QLatin1Char('\t'), 1, 1));
        }
    }
    return owners;
}

void AppCore::rememberSecretOwners()
{
    // A login marked as stale keeps its old entry: the saved password is still that one's
    QHash<QString, QString> owners = secretOwners();
    const QVariantList logins = feedsWithLogin();
    for (int i = 0; i < logins.size(); ++i) {
        owners.insert(QStringLiteral("feed-%1").arg(logins.at(i).toInt()), ownerHash(m_database->podcast(logins.at(i).toInt()).url));
    }
    if (syncConfigured() && !syncPasswordStale()) {
        owners.insert(QStringLiteral("sync"), syncOwner());
    }
    QByteArray data;
    for (QHash<QString, QString>::const_iterator it = owners.constBegin(); it != owners.constEnd(); ++it) {
        data += it.key().toLatin1() + '\t' + it.value().toLatin1() + '\n';
    }
    QSaveFile file(QFileInfo(databasePath()).absolutePath() + QStringLiteral("/password-owners"));
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        qWarning("Restore: the owners of the saved passwords could not be noted");
    }
}

void AppCore::checkSecretOwners()
{
    const QHash<QString, QString> owners = secretOwners();
    QStringList stale;
    for (QHash<QString, QString>::const_iterator it = owners.constBegin(); it != owners.constEnd(); ++it) {
        if (!it.key().startsWith(QLatin1String("feed-"))) {
            continue;
        }
        const int id = it.key().mid(5).toInt();
        const PodcastRow podcast = m_database->podcast(id);
        if (!podcast.id || ownerHash(podcast.url) != it.value()) {
            setFeedPassword(id, QString());
            if (podcast.id && !podcast.authUser.isEmpty()) {
                stale.append(QString::number(id));
            }
        }
    }
    m_database->setSetting(QStringLiteral("restore.staleLogins"), stale.join(QLatin1Char(',')));
    const bool otherAccount = owners.contains(QStringLiteral("sync")) && owners.value(QStringLiteral("sync")) != syncOwner();
    if (otherAccount) {
        m_sync->setPassword(QString());
    }
    m_database->setSetting(QStringLiteral("restore.staleSync"),
                           otherAccount && syncConfigured() ? QStringLiteral("1") : QString());
}

bool AppCore::syncPasswordStale() const
{
    return m_database->setting(QStringLiteral("restore.staleSync")) == QLatin1String("1");
}

void AppCore::syncPasswordEntered()
{
    if (syncPasswordStale()) {
        m_database->setSetting(QStringLiteral("restore.staleSync"), QString());
    }
}

// (467) "restore.missing": the ids the search did not find, "-" = all were found, "" = no search
// has ended since the restore
QSet<qint64> AppCore::notFoundIds() const
{
    QSet<qint64> found;
    const QStringList ids = m_database->setting(QStringLiteral("restore.missing")).split(QLatin1Char(','), QString::SkipEmptyParts);
    for (int i = 0; i < ids.size(); ++i) {
        if (ids.at(i).toLongLong() > 0) {
            found.insert(ids.at(i).toLongLong());
        }
    }
    return found;
}

void AppCore::saveNotFoundIds(const QSet<qint64> &ids)
{
    QStringList list;
    for (QSet<qint64>::const_iterator it = ids.constBegin(); it != ids.constEnd(); ++it) {
        list.append(QString::number(*it));
    }
    m_database->setSetting(QStringLiteral("restore.missing"), list.isEmpty() ? QStringLiteral("-") : list.join(QLatin1Char(',')));
}

// Files found later by a scan of the card: deleted after that they are not missing again
void AppCore::forgetFoundIds()
{
    const QSet<qint64> ids = notFoundIds();
    QSet<qint64> left = ids;
    for (QSet<qint64>::const_iterator it = ids.constBegin(); it != ids.constEnd(); ++it) {
        const EpisodeRow e = m_database->episode(*it);
        if (!e.id || (e.downloaded && !m_downloads->cardEntryMissing(e.id) && !m_downloads->storageMissing(e.downloadPath))) {
            left.remove(*it);
        }
    }
    if (left.size() != ids.size()) {
        saveNotFoundIds(left);
    }
}

bool AppCore::hasFeedLogins() const
{
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (!podcasts.at(i).authUser.isEmpty()) {
            return true;
        }
    }
    return false;
}

QString AppCore::restoreState() const
{
    if (m_database->setting(QStringLiteral("restore.done")) == QLatin1String("1")) {
        return QString();
    }
    if (relinkPending()) {
        return QStringLiteral("running");
    }
    if (m_database->setting(QStringLiteral("restore.passwords")) == QLatin1String("1")) {
        return QStringLiteral("open");
    }
    const QSet<qint64> ids = notFoundIds();
    for (QSet<qint64>::const_iterator it = ids.constBegin(); it != ids.constEnd(); ++it) {
        const EpisodeRow e = m_database->episode(*it);      // ends at the first one that is missing
        if (e.id && (!e.downloaded || m_downloads->cardEntryMissing(e.id))) {
            return QStringLiteral("open");
        }
    }
    const QList<qint64> wanted = restoreWanted().keys();
    for (int i = 0; i < wanted.size(); ++i) {
        if (m_downloads->cardEntryMissing(wanted.at(i))) {
            return QStringLiteral("open");
        }
    }
    return QString();
}

void AppCore::setRestorePasswordsMissing(bool missing)
{
    const QString value = missing ? QStringLiteral("1") : QString();
    if (!relinkPending() && m_database->setting(QStringLiteral("restore.passwords")) != value) {
        m_database->setSetting(QStringLiteral("restore.passwords"), value);
    }
}

void AppCore::dismissRestore()
{
    m_database->setSetting(QStringLiteral("restore.done"), QStringLiteral("1"));
    emit restoreResultChanged();
}

// Downloads of the backup without a file here; those on a card that is not there are not missing
QList<EpisodeRow> AppCore::restoreMissing() const
{
    QList<EpisodeRow> missing;
    // (467) After the search only what it did not find
    const bool searched = !m_database->setting(QStringLiteral("restore.missing")).isEmpty();
    QList<qint64> ids = restoreWanted().keys();
    if (searched) {
        QSet<qint64> notFound = notFoundIds();
        for (int i = 0; i < ids.size(); ++i) {
            if (m_downloads->cardEntryMissing(ids.at(i))) {
                notFound.insert(ids.at(i));     // its card came later, without the file
            }
        }
        ids = notFound.toList();
    }
    for (int i = 0; i < ids.size(); ++i) {
        const EpisodeRow e = m_database->episode(ids.at(i));
        if (e.id && (!e.downloaded || m_downloads->cardEntryMissing(e.id))) {
            missing.append(e);
        }
    }
    std::sort(missing.begin(), missing.end(), [](const EpisodeRow &a, const EpisodeRow &b) {
        const int order = a.podcastTitle.localeAwareCompare(b.podcastTitle);
        return order != 0 ? order < 0 : a.published > b.published;
    });
    return missing;
}

QVariantMap AppCore::restoreResult() const
{
    QVariantMap map;
    const bool running = relinkPending();
    map.insert(QStringLiteral("running"), running);
    map.insert(QStringLiteral("step"), m_relink.step);
    map.insert(QStringLiteral("total"), m_relink.total);
    const bool foreign = m_database->setting(QStringLiteral("restore.foreign")) == QLatin1String("1");
    map.insert(QStringLiteral("foreign"), foreign);
    if (running) {
        return map;     // the figures come at the end
    }
    map.insert(QStringLiteral("podcasts"), podcastCount());
    map.insert(QStringLiteral("archiveReset"), m_database->setting(QStringLiteral("restore.archiveReset")) == QLatin1String("1"));
    const QHash<qint64, RestoreEntry> wanted = restoreWanted();
    int count = 0, absent = 0, loadable = 0;
    for (QHash<qint64, RestoreEntry>::const_iterator it = wanted.constBegin(); it != wanted.constEnd(); ++it) {
        const EpisodeRow e = m_database->episode(it.key());
        if (e.id) {
            ++count;
            absent += e.downloaded && !m_downloads->cardEntryMissing(e.id) && m_downloads->storageMissing(e.downloadPath) ? 1 : 0;
        }
    }
    const QList<EpisodeRow> missing = restoreMissing();
    QVariantList list;
    for (int i = 0; i < missing.size(); ++i) {
        const EpisodeRow &e = missing.at(i);
        const bool loading = m_downloadProgress.contains(int(e.id));
        loadable += !e.downloaded && !noDownload(e.url) && !loading ? 1 : 0;
        if (list.size() < 100) {
            QVariantMap row;
            row.insert(QStringLiteral("id"), int(e.id));
            row.insert(QStringLiteral("title"), e.title);
            row.insert(QStringLiteral("podcast"), e.podcastTitle);
            row.insert(QStringLiteral("kept"), wanted.value(e.id).kept);
            row.insert(QStringLiteral("loading"), loading);
            list.append(row);
        }
    }
    map.insert(QStringLiteral("wanted"), count);
    map.insert(QStringLiteral("absent"), absent);
    map.insert(QStringLiteral("missing"), missing.size());
    map.insert(QStringLiteral("found"), count - absent - missing.size());
    map.insert(QStringLiteral("loadable"), loadable);
    map.insert(QStringLiteral("list"), list);
    QVariantList logins;
    const QVariantList saved = feedsWithLogin();
    const QList<PodcastRow> podcasts = m_database->podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (!podcasts.at(i).authUser.isEmpty()) {
            QVariantMap row;
            row.insert(QStringLiteral("id"), int(podcasts.at(i).id));
            row.insert(QStringLiteral("title"), podcasts.at(i).title);
            row.insert(QStringLiteral("user"), podcasts.at(i).authUser);
            row.insert(QStringLiteral("mayBeSaved"), saved.contains(int(podcasts.at(i).id)));
            logins.append(row);
        }
    }
    map.insert(QStringLiteral("logins"), logins);
    map.insert(QStringLiteral("sync"), syncConfigured());
    map.insert(QStringLiteral("syncMayBeSaved"), !syncPasswordStale());
    return map;
}

int AppCore::downloadRestoreMissing()
{
    if (relinkPending()) {
        return 0;
    }
    QVariantList ids;
    const QHash<qint64, RestoreEntry> wanted = restoreWanted();
    const QList<EpisodeRow> missing = restoreMissing();
    for (int i = 0; i < missing.size(); ++i) {
        if (!missing.at(i).downloaded && !noDownload(missing.at(i).url)) {
            ids.append(int(missing.at(i).id));
            if (wanted.value(missing.at(i).id).kept) {
                setRekeep(missing.at(i).id, true);      // kept again once it is loaded
            }
        }
    }
    const int started = downloadEpisodes(ids);
    emit restoreResultChanged();
    return started;
}

// (472) A restore in two parts: the worker makes the new database beside the one in use, checks it
// and saves the current state (DatabaseCopy::prepareNow); then it replaces the old one here

QString AppCore::restoreHindrance() const
{
    if (m_updater->isBusy() || m_sync->isRunning() || m_downloads->isWorking() || m_archiver->isRunning()) {
        return tr("Please wait until updates and downloads are finished");
    }
    if (bulkBusy()) {     // (488)
        return tr("Please wait until the downloads are deleted");
    }
    if (removalOrMoveBusy()) {
        // (413, code review) a restore under a running unsubscribe or move would work on ids of the old database;
        // (415) also the waiting unsubscribes and the after-work of a move
        return tr("Please wait until the unsubscribe or move is finished");
    }
    if (backupRunning() || m_mergeCopying) {
        return tr("Please wait until the backup is finished");
    }
    return QString();
}

// Copies brought from a memory card or the Nextcloud: only needed for the restore
static void removeFetchedBackup(const QString &path, const QString &directory)
{
    const QString name = QFileInfo(path).fileName();
    if (QFileInfo(path).absolutePath() != QFileInfo(directory).absoluteFilePath()) {
        return;     // a file of the user with the same name
    }
    if (name == QLatin1String("card-download.db") || name == QLatin1String("nextcloud-download.db")
            || name == QLatin1String("nextcloud-download.db.gz")) {
        LocalFolders::removeFile(path);
    }
}

bool AppCore::restoreBackup(const QString &listed)
{
    if (m_restoring) {
        return false;
    }
    const QString path = BackupPack::existing(listed);      // (473) packed since the list was made
    QString hindrance = restoreHindrance();
    if (hindrance.isEmpty() && !QFileInfo(path).isFile()) {
        hindrance = tr("Backup not found: %1").arg(path);
    }
    if (!hindrance.isEmpty()) {
        emitMessage(hindrance);
        removeFetchedBackup(path, backupDirectory());
        return false;
    }
    if (QFileInfo(path).absoluteFilePath() == QFileInfo(databasePath()).absoluteFilePath()) {
        return false;
    }
    QDir().mkpath(backupDirectory());
    m_restoreSource = path;
    // (417, datatest finding) The episode in the player, by its guid and feed:
    // in a backup of another phone the same id can be another episode
    m_restoreGuid.clear();
    m_restoreFeed.clear();
    if (m_currentEpisode > 0) {
        const EpisodeRow current = m_database->episode(m_currentEpisode);
        m_restoreGuid = current.guid;
        m_restoreFeed = m_database->podcast(current.podcastId).url;
    }
    m_downloads->dropWaiting();     // (478) ids of this database
    rememberSecretOwners();     // (464)
    writeArchiveMetadata();
    flushExtrasSteps();     // (408) before the database is replaced
    m_relinkTimer->stop();      // the search after an earlier restore: goes on if this one fails
    stampBackup();
    // From here the current state is the one in "before-restore.db": no change is lost, none comes
    m_transcriptFetcher->stopAll();     // (474) ids of this database
    m_transcripts->stopSearch();
    delete m_ruleCounter;               // (476) waits for its connection to the database
    m_ruleCounter = nullptr;
    m_ruleMatches.clear();
    qDeleteAll(m_ruleFillers);
    m_ruleFillers.clear();
    m_restoring = true;
    m_mergeQueue.clear();       // (473) ids of this database
    m_mergeTimer.stop();
    m_updater->setPaused(true);
    m_database->setReadOnly(true);
    emit restoringChanged();
    DatabaseCopy::Restore restore;
    restore.source = path;
    restore.database = databasePath();
    restore.part = databasePath() + QStringLiteral(".part");
    restore.undo = backupDirectory() + QStringLiteral("/before-restore.db");
    m_copier->prepareRestore(restore);
    return true;
}

void AppCore::endRestore(bool ok, const QString &text)
{
    removeFetchedBackup(m_restoreSource, backupDirectory());
    m_restoreSource.clear();
    m_database->setReadOnly(false);
    m_updater->setPaused(false);
    m_restoring = false;
    packBackupsLater();     // (473) "before-restore.db"
    if (!ok && relinkPending()) {
        startRelink();      // the search of an earlier restore goes on
    }
    emit restoringChanged();
    emitMessage(text);
    emit restoreFinished(ok);
}

void AppCore::onRestorePrepared(int error, const QString &detail)
{
    if (!m_restoring) {
        return;
    }
    const QString target = databasePath();
    const QString part = target + QStringLiteral(".part");
    const QString undoPart = backupDirectory() + QStringLiteral("/before-restore.db.part");
    if (error != DatabaseCopy::NoError) {
        QString reason;
        switch (error) {
        case DatabaseCopy::NotSailcast: reason = tr("not a Sailcast database"); break;
        case DatabaseCopy::Damaged: reason = tr("the backup is damaged"); break;
        case DatabaseCopy::TooNew: reason = tr("it is from a newer version of Sailcast"); break;
        case DatabaseCopy::NoSpace: reason = tr("not enough space"); break;
        case DatabaseCopy::WriteError: reason = tr("the file could not be written"); break;
        case DatabaseCopy::UndoFailed: reason = tr("the current data could not be saved first"); break;
        default: reason = tr("the backup cannot be read"); break;
        }
        qWarning("Restore: not possible (%d) %s", error, qPrintable(detail));
        endRestore(false, tr("Import failed: %1").arg(reason) + QStringLiteral(". ") + tr("Nothing was changed."));
        return;
    }
    // Something that began meanwhile has ids of the old database
    const QString hindrance = restoreHindrance();
    if (!hindrance.isEmpty()) {
        DatabaseCopy::removeWithJournals(part);
        DatabaseCopy::removeWithJournals(undoPart);
        endRestore(false, hindrance);
        return;
    }
    // The old one is closed (its log is empty then: nothing was written since the copy), and the new
    // one takes its name in one step
    // (one that could not be opened may have a log: it is in the copy, as far as SQLite can read it)
    const bool wasOpen = m_database->isOpen();
    m_database->close();
    bool replaced = !wasOpen || QFileInfo(target + QStringLiteral("-wal")).size() == 0;
    if (replaced) {
        LocalFolders::removeFile(target + QStringLiteral("-wal"));
        LocalFolders::removeFile(target + QStringLiteral("-shm"));
        replaced = DatabaseCopy::replaceFile(part, target);
    }
    if (!replaced) {
        DatabaseCopy::removeWithJournals(part);
        openDatabase();
        finishUndo();
        endRestore(false, tr("Import failed: %1").arg(tr("the file could not be written")) + QStringLiteral(". ") + tr("Nothing was changed."));
        return;
    }
    openDatabase();
    // (464) Marks kept in memory by id belong to the old database
    forgetIdCaches();
    m_relink = RelinkJob();
    // Folders of another phone: before any page asks for a file
    if (m_databaseError.isEmpty() && !adoptRestored()) {
        m_databaseError = m_database->lastError();
        if (m_databaseError.isEmpty()) {
            m_databaseError = tr("the folders could not be adapted");
        }
    }
    updateProtection();     // (478) as at the start
    if (!m_databaseError.isEmpty() && QFile::exists(undoPart)) {
        // The new one does not work although it was checked: the old one back
        const QString reason = m_databaseError;
        m_database->close();
        bool back = QFile::copy(undoPart, part);
        if (back) {
            QFile::setPermissions(part, QFile::ReadOwner | QFile::WriteOwner);
            LocalFolders::removeFile(target + QStringLiteral("-wal"));
            LocalFolders::removeFile(target + QStringLiteral("-shm"));
            back = DatabaseCopy::replaceFile(part, target);
        }
        if (!back) {
            DatabaseCopy::removeWithJournals(part);
        }
        openDatabase();
        finishUndo();
        forgetIdCaches();       // (464) filled from the database that was refused
        reloadQueue();
        emit settingsChanged();
        emit dataChanged();
        emit queueChanged();
        endRestore(false, tr("Import failed: %1").arg(reason) + QLatin1Char(' ')
                   + (back ? tr("The previous data is back.")
                           : tr("The previous data could not be put back, a copy of it is in the backup folder.")));
        return;
    }
    finishUndo();
    useRestoredPlaces();
    checkSecretOwners();        // (464) before any password is loaded for the new data
    m_extrasDirty.clear();      // (review 375) ids of the old database
    if (m_currentEpisode > 0) {
        const EpisodeRow current = m_database->episode(m_currentEpisode);
        if (current.id != m_currentEpisode || current.guid != m_restoreGuid
                || m_database->podcast(current.podcastId).url != m_restoreFeed) {
            setCurrentEpisode(0);
        }
    }
    markFoldersChanged(0);
    reloadQueue();
    emit listsChanged();
    const bool ok = m_databaseError.isEmpty();
    if (ok) {
        m_transcripts->takeFromBackup();      // (469) before the pages read anew
    }
    emit settingsChanged();
    emit dataChanged();
    emit queueChanged();
    if (m_notesScan) {
        m_notesScan->start();   // (1.7) episodes of the imported database
    }
    if (ok) {
        if (m_cards->firstScanDone()) {
            onCardsReady();
        }
        startRelink();
    }
    endRestore(ok, ok ? tr("Database taken over: %n podcasts", "", m_database->stats().podcasts)
                      : tr("Import failed: %1").arg(m_databaseError));
}

// The folders and the card of a database that was restored
void AppCore::useRestoredPlaces()
{
    m_archiver->setArchiveRoot(archiveRoot());
    m_archiver->setVideoRoot(videoRoot());
    m_archiver->setDownloadDirectory(m_downloads->downloadDirectory());
    m_downloads->setVideoRoot(videoRoot());
    m_folderExtras->setVideoRoot(videoRoot());
    // (464) Which card is the known one: as the restored data says (until now only at the next start)
    m_downloads->databaseReplaced();
    m_cards->setKnownUuids(storedCardUuids());
    m_announcedCard.clear();
}

// (472) The copy of the data before a restore becomes "before the last restore" only when the new
// database is in use; one of a restore that did not come so far is removed. Also at the start, if the
// app ended in between
void AppCore::finishUndo()
{
    if (!m_databaseError.isEmpty()) {
        return;     // nothing is known: the copy stays
    }
    const QString undo = backupDirectory() + QStringLiteral("/before-restore.db");
    const QString part = undo + QStringLiteral(".part");
    if (m_database->setting(QStringLiteral("restore.undo")) != QLatin1String("1")) {
        DatabaseCopy::removeWithJournals(part);
        return;
    }
    if (QFile::exists(part) && !DatabaseCopy::replaceFile(part, undo)) {
        qWarning("Restore: the copy of the data before it could not be renamed");
        return;     // the next start tries again
    }
    if (QFile::exists(undo)) {
        LocalFolders::removeFile(undo + QStringLiteral(".gz"));    // (473) the one before; without a new one it stays
    }
    m_database->setSetting(QStringLiteral("restore.undo"), QString());
}

// (472) What a restore, a backup or a transfer left that ended with the app
void AppCore::removeLeftovers()
{
    DatabaseCopy::removeWithJournals(databasePath() + QStringLiteral(".part"));
    LocalFolders::removeFile(QFileInfo(databasePath()).absolutePath() + QStringLiteral("/nextcloud-upload.db.gz"));
    // (473) Packing that was interrupted: the unpacked file is still there
    const QFileInfo data(databasePath());
    const QStringList copies = data.dir().entryList(QStringList(data.fileName() + QStringLiteral(".before-v*.gz.part")), QDir::Files);
    for (int i = 0; i < copies.size(); ++i) {
        LocalFolders::removeFile(data.dir().filePath(copies.at(i)));
    }
    const QStringList names { QStringLiteral("sailcast-*.db.part*"), QStringLiteral("sailcast-*.db.gz.part"),
                              QStringLiteral("before-restore.db.gz.part"), QStringLiteral("before-merge.db.gz.part"),
                              QStringLiteral("before-merge.db.part*"), QStringLiteral("card-download.db*"),
                              QStringLiteral("nextcloud-download.db*"), QStringLiteral("restore-source.db") };
    const QFileInfoList files = QDir(backupDirectory()).entryInfoList(names, QDir::Files);
    for (int i = 0; i < files.size(); ++i) {
        LocalFolders::removeFile(files.at(i).absoluteFilePath());
    }
}

// (434) A name for a file: letters, digits, "-" and "_"; the rest becomes "-"
static QString fileSafeName(const QString &title)
{
    QString name;
    for (int i = 0; i < title.size() && name.size() < 40; ++i) {
        const QChar c = title.at(i);
        if (c.isLetterOrNumber()) {
            name += c;
        } else if (!name.isEmpty() && !name.endsWith(QLatin1Char('-'))) {
            name += QLatin1Char('-');
        }
    }
    while (name.endsWith(QLatin1Char('-'))) {
        name.chop(1);
    }
    return name.isEmpty() ? QStringLiteral("podcast") : name;
}

// (436) --- Export files: the name keeps the date; an existing file is
// replaced or the new one gets "-2", "-3" … (the question is asked before
// the export, exportFileInfo)

static bool sharedPrivately(const PodcastRow &p)
{
    // (478) A folder of the user: no path goes into a shared text or file
    return !p.authUser.isEmpty() || UrlMask::looksPrivate(p.url) || LocalFolders::isLocalUrl(p.url);
}

QString AppCore::exportStem(const QString &kind, int id) const
{
    QString name;
    if (kind == QLatin1String("html")) {
        name = QStringLiteral("sailcast-subscriptions-%1").arg(today());
    } else if (kind.startsWith(QLatin1String("overview"))) {        // (479)
        name = QStringLiteral("sailcast-overview-%1").arg(today());
    } else if (kind == QLatin1String("podcastHtml") || kind == QLatin1String("podcastOpml")) {
        const PodcastRow p = m_database->podcast(id);
        if (!p.id) {
            return QString();
        }
        name = QStringLiteral("sailcast-%1-%2").arg(fileSafeName(p.title), today());
    } else if (kind == QLatin1String("folderHtml") || kind == QLatin1String("folderOpml")) {
        const QString folder = folderShareInfo(id).value(QStringLiteral("name")).toString();
        if (folder.isEmpty()) {
            return QString();
        }
        name = QStringLiteral("sailcast-%1-%2").arg(fileSafeName(folder), today());
    } else {
        return QString();
    }
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + QLatin1Char('/') + name;
}

QString AppCore::exportPath(const QString &kind, int id, bool replace) const
{
    const QString stem = exportStem(kind, id);
    if (stem.isEmpty()) {
        return QString();
    }
    const QString ext = kind.endsWith(QLatin1String("Opml")) ? QStringLiteral(".opml")
                      : kind == QLatin1String("overviewPng") ? QStringLiteral(".png") : QStringLiteral(".html");
    QDir().mkpath(QFileInfo(stem).path());      // Downloads (always there on a phone)
    QString path = stem + ext;
    if (replace || !QFileInfo::exists(path)) {
        return path;
    }
    for (int n = 2; n < 1000; ++n) {
        path = stem + QStringLiteral("-%1").arg(n) + ext;
        if (!QFileInfo::exists(path)) {
            return path;
        }
    }
    return path;
}

QString AppCore::lastExportKey(const QString &kind, int id)
{
    if (kind.startsWith(QLatin1String("podcast"))) {
        return QStringLiteral("podcast.%1.last.%2").arg(id).arg(kind);      // goes with the podcast
    }
    if (kind.startsWith(QLatin1String("folder"))) {
        return QStringLiteral("folder.%1.last.%2").arg(id).arg(kind);
    }
    return QString();
}

QVariantMap AppCore::lastHtmlExport() const
{
    return lastExport(QStringLiteral("html"), 0);
}

QVariantMap AppCore::lastExport(const QString &kind, int id) const
{
    // (465) The newest one still in Downloads: "<name>-<date>.html", also "-2", "-3" ...
    // (466) The whole name is compared: "News" must not find "News-Extra"
    // For a podcast or a folder the path is remembered as well: two of them can have the same
    // name in the file (cut at 40 characters, a folder named as a podcast)
    QVariantMap map;
    const QString key = lastExportKey(kind, id);
    const QString remembered = key.isEmpty() ? QString() : m_database->setting(key);
    if (!key.isEmpty() && remembered.isEmpty()) {
        return map;
    }
    const QFileInfo stem(exportStem(kind, id));
    static const QRegularExpression date(QStringLiteral("\\d{4}-\\d{2}-\\d{2}$"));
    const QString prefix = stem.fileName().remove(date);
    if (prefix.isEmpty()) {
        return map;
    }
    const QString ext = kind.endsWith(QLatin1String("Opml")) ? QStringLiteral("opml") : QStringLiteral("html");
    const QRegularExpression name(QStringLiteral("^%1\\d{4}-\\d{2}-\\d{2}(-\\d+)?\\.%2$")
                                  .arg(QRegularExpression::escape(prefix), ext));
    const QFileInfoList files = QDir(stem.path()).entryInfoList(QStringList() << QStringLiteral("sailcast-*.") + ext,
                                                               QDir::Files, QDir::Time);
    for (int i = 0; i < files.size(); ++i) {
        if (name.match(files.at(i).fileName()).hasMatch()
                && (key.isEmpty() || files.at(i).absoluteFilePath() == remembered)) {
            map.insert(QStringLiteral("path"), files.at(i).absoluteFilePath());
            map.insert(QStringLiteral("modified"), double(files.at(i).lastModified().toMSecsSinceEpoch()));
            map.insert(QStringLiteral("bytes"), double(files.at(i).size()));
            break;
        }
    }
    return map;
}

QVariantMap AppCore::exportFileInfo(const QString &kind, int id) const
{
    QVariantMap map;
    const QString path = exportPath(kind, id, true);
    if (path.isEmpty()) {
        return map;
    }
    map.insert(QStringLiteral("name"), QFileInfo(path).fileName());
    map.insert(QStringLiteral("exists"), QFileInfo::exists(path));
    map.insert(QStringLiteral("newName"), QFileInfo(exportPath(kind, id, false)).fileName());
    return map;
}

QString AppCore::exportPodcastOpml(int podcastId, bool replace)
{
    const PodcastRow p = m_database->podcast(podcastId);
    if (!p.id || p.provisional) {
        return QString();
    }
    // (436, review) Shared with others: never a feed address with a login or a key
    if (sharedPrivately(p)) {
        emitMessage(tr("This feed has a login or a personal link and is not shared"));
        return QString();
    }
    OpmlEntry entry;
    entry.title = p.title;
    entry.url = p.url;
    entry.htmlUrl = p.link;
    const QString path = exportPath(QStringLiteral("podcastOpml"), podcastId, replace);
    QString error;
    if (!Opml::write(path, QList<OpmlEntry>() << entry, &error)) {
        emitMessage(tr("Export failed: %1").arg(error));
        return QString();
    }
    m_database->setSetting(lastExportKey(QStringLiteral("podcastOpml"), podcastId), path);
    return path;
}

bool AppCore::podcastIsPrivate(int podcastId) const
{
    return sharedPrivately(m_database->podcast(podcastId));
}

bool AppCore::startHtmlExportPodcast(int podcastId, bool replace, const QString &lang)
{
    const PodcastRow p = m_database->podcast(podcastId);
    if (!p.id || p.provisional || m_htmlChapters || m_htmlJob) {
        return false;
    }
    if (sharedPrivately(p)) {
        emitMessage(tr("This feed has a login or a personal link and is not put on a web page"));
        return false;
    }
    QVariantList excluded;
    const QList<PodcastRow> all = m_database->podcasts();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).id != p.id) {
            excluded << QVariant::fromValue(all.at(i).id);
        }
    }
    QVariantMap options;
    options.insert(QStringLiteral("descriptions"), true);
    options.insert(QStringLiteral("episodes"), 1);
    options.insert(QStringLiteral("episodeNotes"), true);
    options.insert(QStringLiteral("chapters"), false);
    options.insert(QStringLiteral("bookmarks"), false);
    options.insert(QStringLiteral("statistics"), 0);
    options.insert(QStringLiteral("excluded"), excluded);
    options.insert(QStringLiteral("onlyName"), fileSafeName(p.title));
    options.insert(QStringLiteral("fileKind"), QStringLiteral("podcastHtml"));
    options.insert(QStringLiteral("lang"), lang);
    options.insert(QStringLiteral("fileId"), podcastId);
    options.insert(QStringLiteral("replace"), replace);
    startHtmlExport(QVariantList(), options);
    return true;
}

QVariantMap AppCore::folderShareInfo(int folderId) const
{
    QVariantMap map;
    if (folderId <= 0) {
        return map;
    }
    const QList<FolderRow> folders = m_database->folders();
    for (int f = 0; f < folders.size(); ++f) {
        if (folders.at(f).id == folderId) {
            map.insert(QStringLiteral("name"), folders.at(f).name);
            break;
        }
    }
    if (map.isEmpty()) {
        return map;
    }
    int podcasts = 0;
    int hidden = 0;
    const QList<PodcastRow> all = m_database->podcasts();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).folderId != folderId || all.at(i).provisional) {
            continue;
        }
        ++podcasts;
        hidden += sharedPrivately(all.at(i)) ? 1 : 0;
    }
    map.insert(QStringLiteral("podcasts"), podcasts);
    map.insert(QStringLiteral("private"), hidden);
    return map;
}

bool AppCore::startHtmlExportFolder(int folderId, bool replace, const QString &lang)
{
    const QVariantMap info = folderShareInfo(folderId);
    if (info.isEmpty() || m_htmlChapters || m_htmlJob) {
        return false;
    }
    if (info.value(QStringLiteral("podcasts")).toInt() - info.value(QStringLiteral("private")).toInt() <= 0) {
        emitMessage(tr("This folder has no podcast that can be put on a web page"));
        return false;
    }
    QVariantMap options;
    options.insert(QStringLiteral("descriptions"), true);
    options.insert(QStringLiteral("episodes"), 1);
    options.insert(QStringLiteral("episodeNotes"), true);
    options.insert(QStringLiteral("chapters"), false);
    options.insert(QStringLiteral("bookmarks"), false);
    options.insert(QStringLiteral("statistics"), 0);
    options.insert(QStringLiteral("excluded"), QVariantList());
    options.insert(QStringLiteral("folderName"), info.value(QStringLiteral("name")));
    options.insert(QStringLiteral("fileKind"), QStringLiteral("folderHtml"));
    options.insert(QStringLiteral("lang"), lang);
    options.insert(QStringLiteral("fileId"), folderId);
    options.insert(QStringLiteral("replace"), replace);
    startHtmlExport(QVariantList() << folderId, options);
    return true;
}

QString AppCore::exportFolderOpml(int folderId, bool replace)
{
    const QVariantMap info = folderShareInfo(folderId);
    if (info.isEmpty()) {
        return QString();
    }
    QList<OpmlEntry> entries;
    int left = 0;
    const QList<PodcastRow> all = m_database->podcasts();
    for (int i = 0; i < all.size(); ++i) {
        const PodcastRow &p = all.at(i);
        if (p.folderId != folderId || p.provisional) {
            continue;
        }
        // Shared with others: never a feed with a login or a personal key
        if (sharedPrivately(p)) {
            ++left;
            continue;
        }
        OpmlEntry entry;
        entry.title = p.title;
        entry.url = p.url;
        entry.htmlUrl = p.link;
        entry.folder = info.value(QStringLiteral("name")).toString();
        entries.append(entry);
    }
    if (entries.isEmpty()) {
        emitMessage(tr("This folder has no podcast that can be shared"));
        return QString();
    }
    const QString path = exportPath(QStringLiteral("folderOpml"), folderId, replace);
    QString error;
    if (!Opml::write(path, entries, &error)) {
        emitMessage(tr("Export failed: %1").arg(error));
        return QString();
    }
    m_database->setSetting(lastExportKey(QStringLiteral("folderOpml"), folderId), path);
    if (left > 0) {
        emitMessage(tr("%n private feeds (with a password or a personal link) were left out", "", left));
    }
    return path;
}

QString AppCore::exportOpml(const QVariantList &folderIds)
{
    QList<OpmlEntry> entries;
    const QList<PodcastRow> podcasts = m_database->podcasts();
    // Folders (45): written as enclosing outlines, in the folder order
    QSet<int> wanted;
    for (int i = 0; i < folderIds.size(); ++i) {
        wanted.insert(folderIds.at(i).toInt());
    }
    const QList<FolderRow> folders = m_database->folders();
    QHash<qint64, QString> folderNames;
    for (int f = 0; f < folders.size(); ++f) {
        folderNames.insert(folders.at(f).id, folders.at(f).name);
    }
    for (int f = -1; f < folders.size(); ++f) {
        const qint64 folderId = f < 0 ? 0 : folders.at(f).id;
        for (int i = 0; i < podcasts.size(); ++i) {
            if (LocalFolders::isLocalUrl(podcasts.at(i).url)) {      // (478) no paths in OPML
                continue;
            }
            if (podcasts.at(i).folderId != folderId
                    && !(f < 0 && !folderNames.contains(podcasts.at(i).folderId))) {
                continue;
            }
            OpmlEntry entry;
            entry.title = podcasts.at(i).title;
            entry.url = podcasts.at(i).url;
            entry.htmlUrl = podcasts.at(i).link;
            entry.folder = folderNames.value(podcasts.at(i).folderId);
            // Only the chosen folders (45); a podcast in an unknown folder
            // counts as "Other podcasts" (0)
            const int key = folderNames.contains(podcasts.at(i).folderId) ? int(podcasts.at(i).folderId) : 0;
            if (!wanted.isEmpty() && !wanted.contains(key)) {
                continue;
            }
            entries.append(entry);
        }
    }
    const QString path = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
            + QStringLiteral("/sailcast-subscriptions-%1.opml").arg(today());
    QString error;
    if (!Opml::write(path, entries, &error)) {
        emitMessage(tr("Export failed: %1").arg(error));
        return QString();
    }
    return path;
}

// (294) --- HTML export ----------------------------------------------------

static QString clockText(qint64 seconds)
{
    const qint64 h = seconds / 3600;
    const qint64 m = (seconds / 60) % 60;
    const qint64 sec = seconds % 60;
    return h > 0 ? QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(sec, 2, 10, QLatin1Char('0'))
                 : QStringLiteral("%1:%2").arg(m, 2, 10, QLatin1Char('0')).arg(sec, 2, 10, QLatin1Char('0'));
}

// The export works in slices on the main thread: the database connection
// belongs to it, so a second thread would need its own connection. After each
// ~40 ms the event loop runs again, the page shows the progress.
struct AppCore::HtmlExportJob
{
    QList<QPair<int, PodcastRow> > plan;    // folder index, podcast
    QList<HtmlExport::Folder> folders;      // by folder index, "" = other podcasts (last)
    int skipped = 0;                        // private feeds left out
    int excluded = 0;                       // (348) left out by choice
    int next = 0;
    bool cancelled = false;
};

namespace {
struct HtmlNeeds
{
    QList<qint64> ids;      // episodes whose chapters would be loaded (for the chosen mode)
    int last5 = 0;          // ... if only the last 5 episodes are exported
    int all = 0;            // ... if all episodes are
    int episodes = 0;
};

// (481) Counted in SQL: loading all episodes of all podcasts stopped the page for a moment
HtmlNeeds htmlNeeds(const Database *db, const QList<QPair<int, PodcastRow> > &plan, int mode)
{
    HtmlNeeds needs;
    for (int k = 0; k < plan.size(); ++k) {
        const qint64 id = plan.at(k).second.id;
        needs.episodes += db->episodeCount(id);
        int last5 = 0;
        const QList<qint64> wanted = db->chaptersWanted(id, 5, &last5);      // newest first
        needs.all += wanted.size();
        needs.last5 += last5;
        if (mode >= 2) {
            needs.ids.append(wanted);
        } else if (mode == 1) {
            needs.ids.append(wanted.mid(0, last5));     // those of the newest 5 come first
        }
    }
    return needs;
}
} // namespace

// Which podcasts, in which folders: folders alphabetically, "Other podcasts"
// last, podcasts by title; provisional ones and feeds with a login or a key
// in the address stay out (a key must not travel in a page)
void AppCore::planHtmlExport(const QVariantList &folderIds, const QVariantList &excludedIds, HtmlExportJob *job,
                             bool choiceOnly) const
{
    QSet<int> wanted;
    for (int i = 0; i < folderIds.size(); ++i) {
        wanted.insert(folderIds.at(i).toInt());
    }
    QSet<qint64> excluded;
    for (int i = 0; i < excludedIds.size(); ++i) {
        excluded.insert(excludedIds.at(i).toLongLong());
    }
    // (481) To show the choice and to count, the podcasts without their episode counts do
    const QList<PodcastRow> podcasts = choiceOnly ? m_database->podcastsUncounted() : m_database->podcasts();
    const QList<FolderRow> folders = m_database->folders();
    QHash<qint64, QString> folderNames;
    for (int f = 0; f < folders.size(); ++f) {
        folderNames.insert(folders.at(f).id, folders.at(f).name);
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    QList<FolderRow> sortedFolders = folders;
    std::sort(sortedFolders.begin(), sortedFolders.end(), [&collator](const FolderRow &a, const FolderRow &b) {
        return collator.compare(a.name, b.name) < 0;
    });
    QList<PodcastRow> sortedPodcasts = podcasts;
    std::sort(sortedPodcasts.begin(), sortedPodcasts.end(), [&collator](const PodcastRow &a, const PodcastRow &b) {
        return collator.compare(a.title, b.title) < 0;
    });
    for (int f = 0; f <= sortedFolders.size(); ++f) {
        const bool other = f == sortedFolders.size();
        const qint64 folderId = other ? 0 : sortedFolders.at(f).id;
        HtmlExport::Folder folder;
        folder.name = other ? QString() : sortedFolders.at(f).name;
        job->folders.append(folder);
        for (int i = 0; i < sortedPodcasts.size(); ++i) {
            const PodcastRow &p = sortedPodcasts.at(i);
            if (p.folderId != folderId && !(other && !folderNames.contains(p.folderId))) {
                continue;
            }
            const int key = folderNames.contains(p.folderId) ? int(p.folderId) : 0;
            if ((!wanted.isEmpty() && !wanted.contains(key)) || p.provisional) {
                continue;
            }
            if (sharedPrivately(p)) {      // (478) also folders of the user
                if (!LocalFolders::isLocalUrl(p.url)) {     // (479) no "private feed": not counted as one
                    ++job->skipped;
                }
                continue;
            }
            // (348) Left out on the page "Podcasts": not named anywhere on
            // the page (statistics names only podcasts of the plan, 333)
            if (excluded.contains(p.id)) {
                ++job->excluded;
                continue;
            }
            job->plan.append(qMakePair(f, p));
        }
    }
}

// One podcast with what the options ask for (covers from the cache only)
// (454) --- Language of exports and shared texts -------------------------------
// The texts of an export come from a QTranslator of its own (never installed,
// the app keeps the language of the phone): xr() is tr() in that language, the
// locale gives dates, weekdays and months. "" = as the phone. Plural forms
// (%n) come from the .qm file; without a file the English source stays.

static QString translationsDirectory()
{
    const QByteArray own = qgetenv("SAILCAST_TRANSLATIONS");
    return own.isEmpty() ? QCoreApplication::applicationDirPath() + QStringLiteral("/../share/harbour-sailcast/translations")
                         : QString::fromLocal8Bit(own);
}

void AppCore::setExportLanguage(const QString &lang) const
{
    const QString wanted = (lang == QLatin1String("en") || lang == QLatin1String("de") || lang == QLatin1String("fr")) ? lang : QString();
    m_exportLang = wanted;
    if (wanted.isEmpty() || m_exportTrs.contains(wanted)) {
        return;
    }
    QTranslator *t = new QTranslator(const_cast<AppCore *>(this));
    if (!t->load(QStringLiteral("harbour-sailcast-") + wanted, translationsDirectory())) {
        delete t;
        t = nullptr;
    }
    m_exportTrs.insert(wanted, t);       // also a failure: not tried again
}

QString AppCore::xr(const char *source, const char *disambiguation, int n) const
{
    if (m_exportLang.isEmpty()) {
        return QCoreApplication::translate("AppCore", source, disambiguation, n);
    }
    QTranslator *translator = m_exportTrs.value(m_exportLang);
    QString text = translator ? translator->translate("AppCore", source, disambiguation, n) : QString();
    if (text.isEmpty()) {
        text = QString::fromUtf8(source);
    }
    if (n >= 0) {
        text.replace(QStringLiteral("%n"), QString::number(n));
    }
    return text;
}

QLocale AppCore::exportLocale() const
{
    return m_exportLang.isEmpty() ? QLocale() : QLocale(m_exportLang);
}

namespace {
// Sets the language for a scope and puts it back
struct ExportLanguageScope
{
    const AppCore *core;
    QString before;
    ExportLanguageScope(const AppCore *c, const QString &lang, const QString &current) : core(c), before(current)
    {
        core->setExportLanguage(lang);
    }
    ~ExportLanguageScope() { core->setExportLanguage(before); }
};
}

HtmlExport::Podcast AppCore::buildHtmlPodcast(const PodcastRow &p, const QVariantMap &options) const
{
    // episodes: 0 none, 1 the last 5, 2 all (5 shown, the rest folded)
    const int episodeMode = options.value(QStringLiteral("episodes")).toInt();
    const bool withEpisodes = episodeMode > 0;
    const bool withChapters = withEpisodes && options.value(QStringLiteral("chapters")).toBool();
    const bool withBookmarks = withEpisodes && options.value(QStringLiteral("bookmarks")).toBool();
    const bool withNotes = withEpisodes && options.value(QStringLiteral("episodeNotes"), true).toBool();
    // statistics: 0 none, 1 totals, 2 everything (also the time per podcast)
    const bool statistics = options.value(QStringLiteral("statistics")).toInt() >= 2;
    HtmlExport::Podcast h;
    h.title = p.title;
    h.author = p.author;
    h.language = languageName(p.language);
    h.categories = p.categories;
    h.description = p.description;
    h.link = p.link;
    h.feedUrl = p.url;
    const QList<EpisodeRow> episodes = m_database->episodes(p.id);
    h.episodeCount = episodes.size();
    QList<qint64> dates;
    int played = 0;
    for (const EpisodeRow &e : episodes) {
        if (e.published > 0) {
            dates.append(e.published);
        }
        played += e.played ? 1 : 0;
    }
    h.rhythm = rhythmOf(dates).value(QStringLiteral("rhythm")).toString();
    // (334) A podcast hidden from the statistics shows no listening time
    if (statistics && !m_database->statsHidden().contains(p.id)) {
        h.listenedSeconds = p.listenedSeconds;
        h.listenedEpisodes = played;
    }
    if (withEpisodes) {
        const int count = episodeMode >= 2 ? episodes.size() : qMin(5, int(episodes.size()));
        for (int k = 0; k < count; ++k) {
            const EpisodeRow &e = episodes.at(k);
            HtmlExport::Episode he;
            he.title = e.title;
            he.date = e.published > 0
                    ? exportLocale().toString(QDateTime::fromMSecsSinceEpoch(e.published * 1000).date(), QLocale::ShortFormat)
                    : QString();
            he.duration = e.duration > 0 ? xr("%1 min").arg(e.duration / 60) : QString();
            he.played = e.played;
            if (withNotes) {
                he.description = m_database->episodeDescription(e.id, false);
            }
            if (withChapters) {
                const QList<ParsedChapter> chapters = m_database->chapters(e.id);
                for (const ParsedChapter &c : chapters) {
                    he.chapters << clockText(c.startMs / 1000) + QLatin1Char(' ') + c.title;
                }
            }
            if (withBookmarks && e.bookmarkCount > 0) {
                const QList<BookmarkRow> bookmarks = m_database->bookmarks(e.id, true);    // (412) whole notes
                for (const BookmarkRow &b : bookmarks) {
                    QString text = clockText(b.position);
                    if (!b.title.isEmpty()) {
                        text += QLatin1Char(' ') + b.title;
                    }
                    if (!b.note.isEmpty()) {
                        text += QStringLiteral(" – ") + b.note;
                    }
                    he.bookmarks << text;
                }
            }
            h.episodes.append(he);
        }
    }
    // Cover: only from the cache (no loading here), a small JPEG
    if (!p.coverUrl.isEmpty()) {
        const QString local = QUrl(ImageCache::instance()->url(p.coverUrl)).toLocalFile();
        // (438) Measured 140 ms per podcast whatever its episodes (437): the cover is the
        // fixed part. Decode scaled down (JPEG does it in the decoder), then scale smooth
        QElapsedTimer coverTimer;
        coverTimer.start();
        QImageReader reader(local);
        const QSize full = reader.size();
        if (full.isValid() && full.width() > 192 && full.height() > 192) {
            const double f = qMax(192.0 / full.width(), 192.0 / full.height());
            reader.setScaledSize(QSize(qMax(192, int(full.width() * f)), qMax(192, int(full.height() * f))));
        }
        QImage image = reader.read();
        if (!image.isNull()) {
            image = image.scaled(144, 144, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);    // (479) was 96; it grows on the page
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            if (image.save(&buffer, "JPEG", 80)) {
                h.coverDataUri = QStringLiteral("data:image/jpeg;base64,")
                        + QString::fromLatin1(bytes.toBase64());
            }
        }
        if (m_database->setting(QStringLiteral("debug.timing")) == QLatin1String("1")) {
            qWarning("TIMING html cover \"%s\": %lld ms", qPrintable(p.title), (long long)coverTimer.elapsed());
        }
    }
    return h;
}

QVariantList AppCore::htmlExportPodcasts(const QVariantList &folderIds) const
{
    HtmlExportJob job;
    planHtmlExport(folderIds, QVariantList(), &job, true);
    QVariantList result;
    for (int i = 0; i < job.plan.size(); ++i) {
        const PodcastRow &p = job.plan.at(i).second;
        QVariantMap map;
        map.insert(QStringLiteral("podcastId"), int(p.id));
        map.insert(QStringLiteral("title"), p.title);
        map.insert(QStringLiteral("coverUrl"), p.coverUrl);
        result.append(map);
    }
    return result;
}

QVariantMap AppCore::htmlExportPreview(const QVariantList &folderIds, const QVariantList &excluded) const
{
    HtmlExportJob job;
    planHtmlExport(folderIds, excluded, &job, true);
    const HtmlNeeds needs = htmlNeeds(m_database, job.plan, 0);
    QVariantMap map;
    map.insert(QStringLiteral("podcasts"), job.plan.size());
    map.insert(QStringLiteral("skipped"), job.skipped);
    map.insert(QStringLiteral("excluded"), job.excluded);
    map.insert(QStringLiteral("chapterEpisodes"), needs.last5);       // last 5
    map.insert(QStringLiteral("chapterEpisodesAll"), needs.all);
    map.insert(QStringLiteral("episodesAll"), needs.episodes);
    return map;
}

void AppCore::startHtmlExport(const QVariantList &folderIds, const QVariantMap &options)
{
    if (m_htmlChapters || m_htmlJob) {
        return;                 // one at a time
    }
    m_htmlFolders = folderIds;
    m_htmlOptions = options;
    m_htmlDone = 0;
    m_htmlTotal = 0;
    const int mode = options.value(QStringLiteral("episodes")).toInt();
    if (mode > 0 && options.value(QStringLiteral("chapters")).toBool()) {
        HtmlExportJob job;
        planHtmlExport(folderIds, options.value(QStringLiteral("excluded")).toList(), &job);
        const HtmlNeeds needs = htmlNeeds(m_database, job.plan, mode);
        if (!needs.ids.isEmpty()) {
            m_htmlTotal = needs.ids.size();
            m_htmlChapters = new ChaptersLoader(m_database, this);
            const auto step = [this]() {
                ++m_htmlDone;
                emit htmlExportProgress(m_htmlDone, m_htmlTotal);
            };
            connect(m_htmlChapters, &ChaptersLoader::loaded, this, step);
            connect(m_htmlChapters, &ChaptersLoader::failed, this, step);
            connect(m_htmlChapters, &ChaptersLoader::finished, this, [this]() { finishHtmlExport(false); });
            emit htmlExportProgress(0, m_htmlTotal);
            m_htmlChapters->load(needs.ids);
            return;
        }
    }
    finishHtmlExport(false);
}

void AppCore::fillHtmlStatistics(HtmlExport::Statistics *st, int level, const QHash<qint64, PodcastRow> &shared) const
{
    const ListeningSummary sum = m_database->listeningSummary();
    const auto time = [this](qint64 seconds) { return exportDurationText(seconds); };
    st->level = level;
    const QDate first = QDate::fromString(QString::number(sum.firstDay), QStringLiteral("yyyyMMdd"));
    st->title = first.isValid() ? xr("Listening statistics (since %1)").arg(exportLocale().toString(first, QLocale::ShortFormat))
                                : xr("Listening statistics");
    st->total = time(sum.seconds);
    st->totalLabel = xr("Total listening time");
    // (321, code review) The same figure as on the statistics page (sum per row, not the difference of the sums)
    st->saved = time(m_database->listeningTotals(0).savedSeconds);
    st->savedLabel = xr("Time saved");
    st->episodes = QString::number(sum.episodes);
    st->episodesLabel = xr("Episodes listened to");
    st->perDay = time(sum.days > 0 ? sum.seconds / sum.days : 0);
    st->perDayLabel = xr("Per listening day");
    st->streak = QString::number(sum.longestStreak);
    st->streakLabel = xr("Days in a row (record, all time)");
    // (297) Explanations, as on the statistics page
    st->totalsNote = xr("Listening time: the time actually listened. Time saved: how much less time was needed by playing faster. Episodes: listened to for at least one minute.");
    st->streakNote = xr("Days in a row: consecutive days on which something was listened to.");
    st->topTitle = xr("Top podcasts");
    // (333, code review "Downloads 4") Podcast names and categories only from
    // the podcasts on this page: the log also holds podcasts listened to
    // without a subscription, unsubscribed ones, feeds with a login and
    // podcasts of folders that were not chosen. The totals stay for all.
    QList<ListeningRank> sharedRanking;
    {
        const QList<ListeningRank> everyone = m_database->listeningRanking(0, 100000);
        for (int i = 0; i < everyone.size(); ++i) {
            if (shared.contains(everyone.at(i).podcastId) && everyone.at(i).seconds > 0) {
                sharedRanking.append(everyone.at(i));
            }
        }
    }
    const qint64 most = sharedRanking.isEmpty() ? 1 : qMax<qint64>(1, sharedRanking.first().seconds);
    for (int i = 0; i < sharedRanking.size() && i < 5; ++i) {
        HtmlExport::Bar bar;
        bar.label = shared.value(sharedRanking.at(i).podcastId).title;
        bar.value = time(sharedRanking.at(i).seconds);
        bar.share = double(sharedRanking.at(i).seconds) / double(most);
        st->top.append(bar);
    }
    st->weekdaysTitle = xr("Weekdays");
    qint64 maxDay = 1;
    for (int i = 0; i < 7; ++i) {
        maxDay = qMax(maxDay, sum.weekdays[i]);
    }
    for (int i = 0; i < 7; ++i) {
        HtmlExport::Bar bar;
        bar.label = exportLocale().dayName(i + 1, QLocale::ShortFormat);
        bar.value = time(sum.weekdays[i]);
        bar.share = double(sum.weekdays[i]) / double(maxDay);
        st->weekdays.append(bar);
    }
    st->note = xr("Counts only what was played in Sailcast on this phone");
    st->topNote = xr("Only the podcasts on this page.");
    if (level < 2) {
        return;
    }
    // (297) The parts of the statistics page that make sense on a page that
    // shows the day of the export: course per month, heat map, categories
    // (main category), records - the same numbers as the page ("All")
    const QVariantMap page = listeningStatistics(0);
    st->activeDays = QStringLiteral("%1 %").arg(page.value(QStringLiteral("activePercent")).toInt());
    st->activeDaysLabel = xr("Days with listening");
    // (314) The unit follows the length of the log (day, week, month)
    const QString unit = page.value(QStringLiteral("barUnit")).toString();
    st->monthsTitle = unit == QLatin1String("day") ? xr("Over time, per day")
                    : unit == QLatin1String("week") ? xr("Over time, per week") : xr("Over time, per month");
    const QVariantList months = page.value(QStringLiteral("bars")).toList();
    double maxMonth = 1;
    for (int i = 0; i < months.size(); ++i) {
        maxMonth = qMax(maxMonth, months.at(i).toMap().value(QStringLiteral("seconds")).toDouble());
    }
    for (int i = 0; i < months.size(); ++i) {
        const QVariantMap m = months.at(i).toMap();
        HtmlExport::Bar bar;
        bar.label = m.value(QStringLiteral("label")).toString();
        bar.value = time(qint64(m.value(QStringLiteral("seconds")).toDouble()));
        bar.share = m.value(QStringLiteral("seconds")).toDouble() / maxMonth;
        st->months.append(bar);
    }
    st->heatTitle = xr("Activity in the last year");
    const QVariantList heat = page.value(QStringLiteral("heat")).toList();
    double maxHeat = 1;
    for (int i = 0; i < heat.size(); ++i) {
        maxHeat = qMax(maxHeat, heat.at(i).toDouble());
    }
    for (int i = 0; i < heat.size(); ++i) {
        const double v = heat.at(i).toDouble();
        st->heat.append(v < 0 ? -1 : (v <= 0 ? 0 : qBound(1, int(std::ceil(4.0 * v / maxHeat)), 4)));
    }
    const QVariantList heatMonths = page.value(QStringLiteral("heatMonths")).toList();
    for (int i = 0; i < heatMonths.size(); ++i) {
        const QVariantMap m = heatMonths.at(i).toMap();
        st->heatMonths.append(qMakePair(m.value(QStringLiteral("week")).toInt(), m.value(QStringLiteral("label")).toString()));
    }
    st->categoriesTitle = xr("Categories");
    st->categoriesNote = xr("Each podcast counts only for its first category. Only the podcasts on this page.");
    // (333) Main category per shared podcast, as listeningStatistics does it
    const QList<FyydCategory> categoryTree = m_discoverFyyd->cachedCategories();
    QHash<QString, double> byMain;
    double total = 0;
    for (int i = 0; i < sharedRanking.size(); ++i) {
        const PodcastRow &p = shared[sharedRanking.at(i).podcastId];
        QString top;
        for (int c = 0; c < p.categories.size() && top.isEmpty(); ++c) {
            top = p.categories.at(c).trimmed().section(QLatin1Char('/'), 0, 0);
        }
        const QString label = top.isEmpty() ? xr("No category")
                                            : categoryLabelsIn(QStringList(top), categoryTree, true).value(0, top);
        byMain[label] += double(sharedRanking.at(i).seconds);
        total += double(sharedRanking.at(i).seconds);
    }
    total = qMax(1.0, total);
    QList<QPair<double, QString>> sortedMain;
    for (QHash<QString, double>::const_iterator it = byMain.constBegin(); it != byMain.constEnd(); ++it) {
        sortedMain.append(qMakePair(it.value(), it.key()));
    }
    std::sort(sortedMain.begin(), sortedMain.end(), [](const QPair<double, QString> &a, const QPair<double, QString> &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    QVariantList categories;
    for (int i = 0; i < sortedMain.size(); ++i) {
        QVariantMap item;
        item.insert(QStringLiteral("label"), sortedMain.at(i).second);
        item.insert(QStringLiteral("seconds"), sortedMain.at(i).first);
        categories.append(item);
    }
    const double topCategory = categories.isEmpty() ? 1.0
            : qMax(1.0, categories.first().toMap().value(QStringLiteral("seconds")).toDouble());
    for (int i = 0; i < categories.size() && i < 10; ++i) {
        const QVariantMap c = categories.at(i).toMap();
        const double seconds = c.value(QStringLiteral("seconds")).toDouble();
        HtmlExport::Bar bar;
        bar.label = c.value(QStringLiteral("label")).toString();
        bar.value = QStringLiteral("%1 · %2 %").arg(time(qint64(seconds))).arg(qRound(100.0 * seconds / total));
        bar.share = seconds / topCategory;
        st->categories.append(bar);
    }
    st->recordsTitle = xr("Records");
    if (page.value(QStringLiteral("bestDaySeconds")).toDouble() > 0) {
        st->records.append(qMakePair(xr("Longest listening day"),
                                     time(qint64(page.value(QStringLiteral("bestDaySeconds")).toDouble()))
                                     + QStringLiteral(" · ") + page.value(QStringLiteral("bestDay")).toString()));
    }
    // (314) The most listened podcast instead of the "most listened episode";
    // (333) of the podcasts on this page
    if (!sharedRanking.isEmpty()) {
        st->records.append(qMakePair(xr("Most listened-to podcast"),
                                     shared.value(sharedRanking.first().podcastId).title + QStringLiteral(" · ")
                                     + time(sharedRanking.first().seconds)));
    }
    if (!page.value(QStringLiteral("favouriteWeekday")).toString().isEmpty()) {
        st->records.append(qMakePair(xr("Favorite weekday"), page.value(QStringLiteral("favouriteWeekday")).toString()));
    }
}

void AppCore::cancelHtmlExport()
{
    if (m_htmlChapters) {
        finishHtmlExport(true);
    }
}

void AppCore::finishHtmlExport(bool cancelled)
{
    if (m_htmlChapters) {
        m_htmlChapters->disconnect(this);
        m_htmlChapters->deleteLater();
        m_htmlChapters = nullptr;
    }
    delete m_htmlJob;
    m_htmlJob = new HtmlExportJob;
    m_htmlJob->cancelled = cancelled;
    planHtmlExport(m_htmlFolders, m_htmlOptions.value(QStringLiteral("excluded")).toList(), m_htmlJob);
    emit htmlExportBuilding(0, m_htmlJob->plan.size());
    QTimer::singleShot(0, this, [this]() { stepHtmlExport(); });
}

void AppCore::stepHtmlExport()
{
    HtmlExportJob *job = m_htmlJob;
    if (!job) {
        return;
    }
    // (455, review) The language only for this step: between the steps the event loop runs
    ExportLanguageScope language(this, m_htmlOptions.value(QStringLiteral("lang")).toString(), QString());
    QElapsedTimer timer;
    timer.start();
    const bool timing = m_database->setting(QStringLiteral("debug.timing")) == QLatin1String("1");
    while (job->next < job->plan.size() && timer.elapsed() < 40) {
        const QPair<int, PodcastRow> &item = job->plan.at(job->next);
        QElapsedTimer one;
        one.start();
        job->folders[item.first].podcasts.append(buildHtmlPodcast(item.second, m_htmlOptions));
        // (437) Measured: which podcast holds the GUI thread (one step = one podcast)
        if (timing && one.elapsed() >= 50) {
            qWarning("TIMING html podcast \"%s\": %lld ms, %d episodes",
                     qPrintable(item.second.title), (long long)one.elapsed(),
                     int(job->folders[item.first].podcasts.last().episodes.size()));
        }
        ++job->next;
    }
    emit htmlExportBuilding(job->next, job->plan.size());
    if (job->next < job->plan.size()) {
        QTimer::singleShot(0, this, [this]() { stepHtmlExport(); });
        return;
    }
    writeHtmlExport();
}

void AppCore::writeHtmlExport()
{
    ExportLanguageScope language(this, m_htmlOptions.value(QStringLiteral("lang")).toString(), QString());
    QList<HtmlExport::Folder> folders = m_htmlJob->folders;
    // (333) Names in the statistics only from the podcasts on this page
    QHash<qint64, PodcastRow> shared;
    for (int i = 0; i < m_htmlJob->plan.size(); ++i) {
        shared.insert(m_htmlJob->plan.at(i).second.id, m_htmlJob->plan.at(i).second);
    }
    const int skipped = m_htmlJob->skipped;
    const bool cancelled = m_htmlJob->cancelled;
    delete m_htmlJob;
    m_htmlJob = nullptr;
    int count = 0;
    for (int f = 0; f < folders.size(); ++f) {
        folders[f].countText = xr("%n podcasts", "", folders.at(f).podcasts.size());
        count += folders.at(f).podcasts.size();
    }
    HtmlExport::Options options;
    options.descriptions = m_htmlOptions.value(QStringLiteral("descriptions"), true).toBool();
    const int statsLevel = m_htmlOptions.value(QStringLiteral("statistics")).toInt();
    options.statistics = statsLevel >= 2;
    if (statsLevel > 0) {
        fillHtmlStatistics(&options.stats, statsLevel, shared);
    }
    HtmlExport::Labels &l = options.labels;
    l.lang = exportLocale().name().left(2);
    l.title = xr("My podcasts");
    // (434, review) The page of one podcast ("Share …"): its title, no counts and no
    // note about the other (private) subscriptions
    const QString fileKind = m_htmlOptions.value(QStringLiteral("fileKind"), QStringLiteral("html")).toString();
    const bool onePodcast = fileKind == QLatin1String("podcastHtml") && shared.size() == 1;
    // (436) The page of one folder ("Share …" of a folder): its name as title
    const QString folderName = fileKind == QLatin1String("folderHtml")
            ? m_htmlOptions.value(QStringLiteral("folderName")).toString() : QString();
    int named = 0;
    for (int f = 0; f < folders.size(); ++f) {
        named += (!folders.at(f).name.isEmpty() && !folders.at(f).podcasts.isEmpty()) ? 1 : 0;
    }
    l.subtitle = (named > 0 ? xr("%n podcasts", "", count) + QStringLiteral(" · ") + xr("%n folders", "", named)
                            : xr("%n podcasts", "", count))
            + QStringLiteral(" · ") + xr("exported %1").arg(exportLocale().toString(QDate::currentDate(), QLocale::ShortFormat));
    if (!folderName.isEmpty()) {
        l.title = folderName;
        l.subtitle = xr("%n podcasts", "", count) + QStringLiteral(" · ")
                + xr("exported %1").arg(exportLocale().toString(QDate::currentDate(), QLocale::ShortFormat));
    }
    if (onePodcast) {
        l.title = shared.constBegin().value().title;
        l.subtitle = xr("exported %1").arg(exportLocale().toString(QDate::currentDate(), QLocale::ShortFormat));
    }
    if (skipped > 0 && !onePodcast) {
        l.privateNote = xr("%n private feeds (with a password or a personal link) are not part of this page.", "", skipped);
    }
    options.filter = fileKind == QLatin1String("html");      // (479)
    l.copied = xr("Feed address copied");
    l.openInApp = xr("Open in podcast app");
    l.search = xr("Search podcasts");
    l.allFolders = xr("All folders");
    l.allCategories = xr("All categories");
    l.nothingFound = xr("No podcast found");
    l.intro = xr("Tap a folder or a podcast to see details and the latest episodes.");
    l.introPoints << xr("Subscribe: copies the feed address, to paste into any podcast app")
                  << xr("Open in podcast app: opens the podcast there, if the app supports such links")
                  << xr("OPML file: a list that almost every podcast app can import – all podcasts, one folder or the ones you tick")
                  << xr("Search: looks for the podcast by name on fyyd, Podcast Index, Spotify or Apple Podcasts, where it is listed");
    l.opmlAll = xr("Save all as OPML file");
    if (!folderName.isEmpty()) {
        options.opmlFileName = QStringLiteral("sailcast-%1.opml").arg(fileSafeName(folderName));
    }
    if (onePodcast) {
        // (435, device test) The page of one podcast: open, no tick boxes, the list is this podcast
        options.onePodcast = true;
        options.folders = false;       // no folder card around the one podcast
        options.opmlFileName = QStringLiteral("sailcast-%1.opml").arg(m_htmlOptions.value(QStringLiteral("onlyName")).toString());
        l.intro.clear();
        l.introPoints.clear();
        l.introPoints << xr("Subscribe: copies the feed address, to paste into any podcast app")
                      << xr("Open in podcast app: opens the podcast there, if the app supports such links")
                      << xr("Save as OPML file: a file with this podcast that almost every podcast app can import")
                      << xr("Search: looks for the podcast by name on fyyd, Podcast Index, Spotify or Apple Podcasts, where it is listed");
        l.opmlAll = xr("Save as OPML file");
    }
    l.opml = xr("OPML file");
    l.otherPodcasts = xr("Other podcasts");
    l.category = xr("Category");
    l.language = xr("Language");
    l.episodes = xr("Episodes");
    l.rhythm = xr("Rhythm");
    l.listened = xr("Listened");
    l.subscribe = xr("Subscribe");
    l.feed = xr("Feed address");
    l.website = xr("Website");
    l.lastEpisodes = xr("Last episodes");
    l.moreEpisodes = xr("More episodes (%1)");
    l.fyyd = xr("fyyd");
    l.podcastIndex = xr("Podcast Index");
    l.spotify = xr("Spotify");
    l.apple = xr("Apple Podcasts");
    l.sourceCode = xr("Sailcast on GitHub");
    l.sailfishOs = xr("More about Sailfish OS");
    l.promo = xr("Sailcast is a free, open-source podcast app for Sailfish OS, a Linux-based mobile operating system. It sorts podcasts into folders and offers chapters, bookmarks, a playlist and synchronization with gpodder.net and Nextcloud.");
    l.about = xr("The podcast search uses fyyd and Podcast Index.");
    l.chapters = xr("Chapters");
    l.bookmarks = xr("Bookmarks");
    l.showNotes = xr("Description");
    l.selected = xr("%1 selected");
    l.all = xr("All");
    l.none = xr("Deselect");
    l.saveSelection = xr("Save selection as OPML file");
    l.madeWith = xr("Made with Sailcast for Sailfish OS");
    l.hour = xr("h");
    l.minute = xr("min");
    {
        QImage icon(QStringLiteral("/usr/share/icons/hicolor/86x86/apps/harbour-sailcast.png"));
        if (!icon.isNull()) {
            icon = icon.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            if (icon.save(&buffer, "PNG")) {
                options.iconDataUri = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(bytes.toBase64());
            }
        }
    }
    QElapsedTimer assembling;
    assembling.start();
    const QString html = HtmlExport::build(folders, options);
    const qint64 builtMs = assembling.elapsed();
    // (436) Name with the date; an existing file replaced or the next "-2", "-3" …
    const QString path = exportPath(fileKind, m_htmlOptions.value(QStringLiteral("fileId")).toInt(),
                                    m_htmlOptions.value(QStringLiteral("replace")).toBool());
    if (path.isEmpty()) {
        emitMessage(tr("Export failed: %1").arg(fileKind));
        emit htmlExportFinished(QString(), cancelled);
        return;
    }
    QSaveFile file(path);
    QElapsedTimer writing;
    writing.start();
    const QByteArray bytes = html.toUtf8();
    const qint64 encodedMs = writing.elapsed();
    const bool written = file.open(QIODevice::WriteOnly) && file.write(bytes) >= 0 && file.commit();
    // (437) The end of a big export on the GUI thread: put together, UTF-8, written (fsync)
    if (m_database->setting(QStringLiteral("debug.timing")) == QLatin1String("1")) {
        qWarning("TIMING html export end: assemble %lld ms, utf-8 %lld ms, write %lld ms, %lld KB, %d podcasts",
                 (long long)builtMs, (long long)encodedMs, (long long)(writing.elapsed() - encodedMs),
                 (long long)(bytes.size() / 1024), count);
    }
    if (!written) {
        emitMessage(tr("Export failed: %1").arg(path));
        emit htmlExportFinished(QString(), cancelled);
        return;
    }
    if (skipped > 0 && !onePodcast) {     // (434) not for the page of one podcast
        emitMessage(tr("%n private feeds (with a password or a personal link) were left out", "", skipped));
    }
    const QString lastKey = lastExportKey(fileKind, m_htmlOptions.value(QStringLiteral("fileId")).toInt());
    if (!lastKey.isEmpty()) {
        m_database->setSetting(lastKey, path);
    }
    emit htmlExportFinished(path, cancelled);
}

// (479) --- The quick overview ----------------------------------------------
// The numbers come from the log of the listening statistics (without the podcasts hidden there) and
// count everything; names and covers only of podcasts that can be shared: not a private feed, not a
// folder of the user, not one left out on the page "Podcasts" of the export.

struct AppCore::OverviewJob
{
    QVariantMap options;
    Overview::Sheet sheet;
    QHash<qint64, QString> coverUrls;
    QList<qint64> waiting;                  // covers to read, one per step
    QHash<qint64, QByteArray> covers;
};

// (485) Here, where both jobs are known: before, the one of the overview was not destroyed properly
void AppCore::deleteHtmlJob()
{
    delete m_htmlJob;
    m_htmlJob = nullptr;
    delete m_overviewJob;
    m_overviewJob = nullptr;
}

void AppCore::overviewRange(const QString &period, QDate *from, QDate *to) const
{
    const QDate today = QDate::currentDate();
    *from = QDate();
    *to = today;
    if (period == QLatin1String("30")) {
        *from = today.addDays(-29);
    } else if (period == QLatin1String("year")) {
        *from = QDate(today.year(), 1, 1);
    } else if (period == QLatin1String("last")) {
        *from = QDate(today.year() - 1, 1, 1);
        *to = QDate(today.year() - 1, 12, 31);
    }
}

QString AppCore::overviewTitle(const QString &period) const
{
    return period == QLatin1String("30") ? xr("My month in podcasts")
         : period == QLatin1String("all") ? xr("My time with podcasts") : xr("My year in podcasts");
}

// Always written out; a log that starts later than the period says so
QString AppCore::overviewPeriodText(const QString &period, const QDate &first) const
{
    QDate from, to;
    overviewRange(period, &from, &to);
    const QLocale locale = exportLocale();
    const auto month = [&locale](const QDate &d) { return locale.standaloneMonthName(d.month()) + QLatin1Char(' ') + QString::number(d.year()); };
    if (period == QLatin1String("30")) {
        const QDate start = first.isValid() && first > from ? first : from;
        const QString format = xr("d MMM yyyy");
        return locale.toString(start, format) + QStringLiteral(" – ") + locale.toString(to, format);
    }
    if (period == QLatin1String("all")) {
        return first.isValid() ? xr("since %1").arg(month(first)) : QString();
    }
    if (!first.isValid() || first.month() == 1) {
        return QString::number(from.year());
    }
    if (period == QLatin1String("year")) {
        return xr("since %1").arg(month(first));
    }
    return first.month() == 12 ? month(first)
                               : locale.standaloneMonthName(first.month()) + QStringLiteral(" – ") + month(to);
}

QVariantMap AppCore::overviewPreview(const QString &period, const QString &lang) const
{
    ExportLanguageScope language(this, lang, m_exportLang);
    QDate from, to;
    overviewRange(period, &from, &to);
    const Overview::Numbers n = Overview::numbers(m_database->listeningEntries(), from, to);
    QVariantMap map;
    map.insert(QStringLiteral("seconds"), double(n.seconds));
    map.insert(QStringLiteral("podcasts"), n.podcasts);
    map.insert(QStringLiteral("title"), overviewTitle(period));
    map.insert(QStringLiteral("period"), overviewPeriodText(period, n.first));
    // (480) The real range, shown under "Period": from the first day with listening to the end
    // of the period (noon, so that no time zone moves the day)
    if (n.first.isValid()) {
        map.insert(QStringLiteral("from"), double(QDateTime(n.first, QTime(12, 0)).toMSecsSinceEpoch()));
        map.insert(QStringLiteral("to"), double(QDateTime(to, QTime(12, 0)).toMSecsSinceEpoch()));
    }
    return map;
}

void AppCore::startOverview(const QVariantMap &options)
{
    if (m_overviewJob) {
        return;
    }
    const QString lang = options.value(QStringLiteral("lang")).toString();
    const QString period = options.value(QStringLiteral("period")).toString();
    ExportLanguageScope language(this, lang, m_exportLang);
    QDate from, to;
    overviewRange(period, &from, &to);
    const Overview::Numbers n = Overview::numbers(m_database->listeningEntries(), from, to);
    if (n.seconds < 60) {
        emitMessage(tr("Nothing listened to in this period"));
        emit overviewFinished(QString());
        return;
    }
    m_overviewJob = new OverviewJob;
    m_overviewJob->options = options;
    Overview::Sheet &s = m_overviewJob->sheet;
    s.lang = exportLocale().name().left(2);
    s.title = options.value(QStringLiteral("title")).toString().simplified();
    if (s.title.isEmpty()) {
        s.title = overviewTitle(period);
    }
    s.period = overviewPeriodText(period, n.first);
    const double hours = n.seconds / 3600.0;
    if (hours < 1) {
        s.number = QString::number(qRound(n.seconds / 60.0));
        s.unit = xr("minutes");
    } else {
        s.number = hours < 9.95 ? exportLocale().toString(hours, 'f', 1) : QString::number(qRound(hours));
        s.unit = xr("hours");
    }
    if (hours >= 48) {
        s.comparison = xr("that is %n days and nights without a break", "", qRound(hours / 24));
    } else if (hours >= 24) {
        s.comparison = xr("that is more than a whole day and night");
    } else if (hours >= 4) {
        s.comparison = xr("as long as %n feature films", "", qRound(hours / 2));
    }
    s.episodes = QString::number(n.episodes);
    s.episodesLabel = xr("episodes");
    s.podcasts = QString::number(n.podcasts);
    s.podcastsLabel = xr("podcasts heard");
    s.topTitle = xr("Most listened to");

    QSet<qint64> excluded;
    const QVariantList left = options.value(QStringLiteral("excluded")).toList();
    for (const QVariant &id : left) {
        excluded.insert(id.toLongLong());
    }
    const auto time = [this](qint64 seconds) {
        return seconds >= 10 * 3600 ? xr("%1 h").arg(qRound(seconds / 3600.0)) : exportDurationText(seconds);
    };
    QList<Overview::Item> all;
    qint64 most = 0;
    for (const QPair<qint64, qint64> &rank : n.ranking) {
        const PodcastRow p = excluded.contains(rank.first) || rank.second < 60 ? PodcastRow() : m_database->podcast(rank.first);
        // Not subscribed, only listened to: not named, as in the full list (479, review)
        if (!p.id || p.provisional || sharedPrivately(p)) {
            continue;
        }
        Overview::Item item;
        most = qMax(most, rank.second);
        item.podcastId = p.id;
        item.title = p.title;
        item.value = time(rank.second);
        item.share = double(rank.second) / double(most);
        item.link = UrlMask::looksPrivate(p.link) ? QString() : p.link.trimmed();
        item.feedUrl = p.url;
        all.append(item);
        if (!p.coverUrl.isEmpty()) {
            m_overviewJob->coverUrls.insert(p.id, p.coverUrl);
        }
        if (p.id == n.discovery) {
            s.discovery.append(item);
            s.discoveryTitle = period == QLatin1String("30") ? xr("Newly discovered") : xr("Discovery of the year");
        }
        if (all.size() == 1) {
            item.value += QStringLiteral(" · %1 %").arg(qRound(100.0 * rank.second / n.seconds));
        }
        if (s.top.size() < 5) {
            s.top.append(item);
        }
    }
    // Bars: the days of the last 30, else months (at most 24)
    const QString dayFormat = QStringLiteral("yyyyMMdd");
    QList<QPair<QString, qint64> > bars;
    if (period == QLatin1String("30")) {
        s.barsTitle = xr("My days");
        for (QDate d = from; d <= to; d = d.addDays(1)) {
            bars.append(qMakePair(exportLocale().toString(d, QStringLiteral("d MMM")), n.perDay.value(d.toString(dayFormat).toInt())));
        }
    } else {
        s.barsTitle = xr("My months");
        QDate m = from.isValid() ? from : QDate(n.first.year(), n.first.month(), 1);
        if (n.first > m) {
            m = QDate(n.first.year(), n.first.month(), 1);
        }
        while (m.addMonths(24) <= to) {
            m = m.addMonths(1);
        }
        for (; m <= to; m = m.addMonths(1)) {
            qint64 seconds = 0;
            for (QDate d = m; d.month() == m.month(); d = d.addDays(1)) {
                seconds += n.perDay.value(d.toString(dayFormat).toInt());
            }
            bars.append(qMakePair(exportLocale().standaloneMonthName(m.month(), QLocale::ShortFormat), seconds));
        }
    }
    qint64 highest = 1;
    for (const QPair<QString, qint64> &bar : bars) {
        highest = qMax(highest, bar.second);
    }
    for (const QPair<QString, qint64> &bar : bars) {
        Overview::Bar b;
        b.label = bar.first;
        b.share = double(bar.second) / double(highest);
        s.bars.append(b);
    }
    QStringList closing;
    if (n.bestWeekday > 0) {
        closing << xr("Favorite weekday: %1").arg(exportLocale().standaloneDayName(n.bestWeekday));
    }
    if (n.longestStreak >= 2) {
        closing << xr("longest streak: %n days", "", n.longestStreak);
    }
    s.closing = closing.join(QStringLiteral(" · "));
    s.madeWith = xr("Made with Sailcast for Sailfish OS");
    s.subscribe = xr("Subscribe");
    s.copied = xr("Feed address copied");
    s.website = xr("Website");
    s.saveList = xr("Save these podcasts as OPML file");
    // The wall takes the podcasts with a cover on the phone: a few more are read than needed
    s.wall = all;
    for (const Overview::Item &item : all) {
        if (m_overviewJob->coverUrls.contains(item.podcastId) && m_overviewJob->waiting.size() < 24) {
            m_overviewJob->waiting.append(item.podcastId);
        }
    }
    for (const Overview::Item &item : s.discovery) {
        if (m_overviewJob->coverUrls.contains(item.podcastId) && !m_overviewJob->waiting.contains(item.podcastId)) {
            m_overviewJob->waiting.append(item.podcastId);
        }
    }
    QTimer::singleShot(0, this, [this]() { stepOverview(); });
}

// One cover per step: reading one takes up to 100 ms on the phone
void AppCore::stepOverview()
{
    OverviewJob *job = m_overviewJob;
    if (!job) {
        return;
    }
    if (job->waiting.isEmpty()) {
        writeOverview();
        return;
    }
    const qint64 id = job->waiting.takeFirst();
    QImageReader reader(QUrl(ImageCache::instance()->url(job->coverUrls.value(id))).toLocalFile());
    const QSize full = reader.size();
    const int side = 320;
    if (full.isValid() && full.width() > 2 * side && full.height() > 2 * side) {
        reader.setScaledSize(full.scaled(2 * side, 2 * side, Qt::KeepAspectRatioByExpanding));
    }
    QImage image = reader.read();
    if (!image.isNull()) {
        image = image.scaled(side, side, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        image = image.copy((image.width() - side) / 2, (image.height() - side) / 2, side, side);
        // On white: JPEG has no transparency
        QImage opaque(image.size(), QImage::Format_RGB32);
        opaque.fill(Qt::white);
        QPainter painter(&opaque);
        painter.drawImage(0, 0, image);
        painter.end();
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (opaque.save(&buffer, "JPEG", 82)) {
            job->covers.insert(id, bytes);
        }
    }
    QTimer::singleShot(0, this, [this]() { stepOverview(); });
}

void AppCore::writeOverview()
{
    const QScopedPointer<OverviewJob> job(m_overviewJob);
    m_overviewJob = nullptr;
    Overview::Sheet &s = job->sheet;
    for (int i = 0; i < s.top.size(); ++i) {
        s.top[i].cover = job->covers.value(s.top.at(i).podcastId);
    }
    for (int i = 0; i < s.discovery.size(); ++i) {
        s.discovery[i].cover = job->covers.value(s.discovery.at(i).podcastId);
    }
    // Full rows only: 16 or 8 covers, none twice
    QList<Overview::Item> wall;
    QSet<QByteArray> seen;
    for (Overview::Item item : s.wall) {
        item.cover = job->covers.value(item.podcastId);
        if (!item.cover.isEmpty() && !seen.contains(item.cover) && wall.size() < 16) {
            seen.insert(item.cover);
            wall.append(item);
        }
    }
    s.wall = wall.mid(0, wall.size() >= 16 ? 16 : wall.size() >= 8 ? 8 : 0);
    QFile icon(QStringLiteral("/usr/share/icons/hicolor/86x86/apps/harbour-sailcast.png"));
    if (icon.open(QIODevice::ReadOnly)) {
        s.icon = icon.readAll();
    }
    const bool picture = job->options.value(QStringLiteral("picture")).toBool();
    const QString kind = picture ? QStringLiteral("overviewPng") : QStringLiteral("overviewHtml");
    const QString path = exportPath(kind, 0, job->options.value(QStringLiteral("replace")).toBool());
    QSaveFile file(path);
    bool written = !path.isEmpty() && file.open(QIODevice::WriteOnly);
    if (written) {
        written = picture ? paintOverview(s).save(&file, "PNG") : file.write(Overview::html(s).toUtf8()) > 0;
        written = file.commit() && written;
    }
    if (!written) {
        emitMessage(tr("Export failed: %1").arg(path));
    }
    emit overviewFinished(written ? path : QString());
}

int AppCore::yearLineYear(const QDate &today)
{
    return today.month() == 12 && today.day() >= 15 ? today.year() : today.month() == 1 ? today.year() - 1 : 0;
}

int AppCore::yearLineOn(const QDate &today) const
{
    const int year = yearLineYear(today);
    if (year == 0 || m_database->setting(QStringLiteral("overview.yearLineDone")).toInt() >= year) {
        return 0;
    }
    const Overview::Numbers n = Overview::numbers(m_database->listeningEntries(), QDate(year, 1, 1), QDate(year, 12, 31));
    return n.seconds >= 10 * 3600 && n.podcasts >= 3 ? year : 0;
}

int AppCore::yearLine() const
{
    return yearLineOn(QDate::currentDate());
}

void AppCore::dismissYearLine()
{
    const int year = yearLineYear(QDate::currentDate());
    if (year > 0) {
        m_database->setSetting(QStringLiteral("overview.yearLineDone"), QString::number(year));
        emit yearLineChanged();
    }
}

QString AppCore::exportDatabase()
{
    if (m_removal.active) {    // (391) the database is in the middle of a removal
        emitMessage(tr("Wait until the podcast is removed"));
        return QString();
    }
    const QString path = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
            + QStringLiteral("/sailcast-%1.db").arg(today());
    if (!copyDatabaseTo(path, true)) {
        emitMessage(tr("Export failed: %1").arg(path));
        return QString();
    }
    return path;
}

// (464) Which phone the copy is from (adoptRestored)
void AppCore::stampBackup()
{
    const QString id = installId();
    if (m_database->setting(QStringLiteral("backup.installId")) != id) {
        m_database->setSetting(QStringLiteral("backup.installId"), id);
    }
    if (m_database->setting(QStringLiteral("backup.home")) != QDir::homePath()) {
        m_database->setSetting(QStringLiteral("backup.home"), QDir::homePath());
    }
}

bool AppCore::copyDatabaseTo(const QString &path, bool withTranscripts)
{
    stampBackup();
    const QString part = path + QStringLiteral(".part");
    if (DatabaseCopy::copyRunning(databasePath(), part) != DatabaseCopy::NoError) {
        return false;
    }
    if (withTranscripts && !TranscriptManager::writeToBackup(part, m_transcripts->backupItems(
                m_database->setting(QStringLiteral("backup.transcripts"), QStringLiteral("0")) == QLatin1String("1")))) {
        // The data itself is more important: a fresh copy without them
        if (DatabaseCopy::copyRunning(databasePath(), part) != DatabaseCopy::NoError) {
            return false;
        }
        emitMessage(tr("The backup was made without the transcripts"));
    }
    if (!DatabaseCopy::replaceFile(part, path)) {
        DatabaseCopy::removeWithJournals(part);
        return false;
    }
    return true;
}

QString AppCore::backupDirectory() const
{
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
            + QStringLiteral("/Sailcast-Backups");
}

double AppCore::lastBackup() const
{
    return m_database->setting(QStringLiteral("backup.last"), QStringLiteral("0")).toDouble() * 1000.0;
}

double AppCore::lastNextcloudBackup() const
{
    return m_database->setting(QStringLiteral("backup.lastNextcloud"), QStringLiteral("0")).toDouble() * 1000.0;
}

bool AppCore::nextcloudBackupPossible() const
{
    return syncConfigured()
            && m_database->setting(QStringLiteral("sync.backend")) == QLatin1String("nextcloud")
            && m_database->setting(QStringLiteral("backup.nextcloud"), QStringLiteral("1")) == QLatin1String("1");
}

// (467) The install id in a backup file, "" = none (before 464) or not readable. immutable: a copy
// says "write-ahead log" in its header, SQLite would lay files beside it
QString AppCore::backupOwner(const QString &path) const
{
    return CardBackups::ownerOf(path);      // (471)
}

// The backups of this phone, the newest first (names sort by date). One brought from another
// phone is not among them: it is not replaced, does not count for "the newest 5" and is not
// copied to the Nextcloud. Nor one without an id (before 464): it may be from another phone
QStringList AppCore::ownBackups()
{
    return DatabaseCopy::ownBackups(backupDirectory(), installId());
}

// (472) The copy is made in a worker: 120 MB kept the pages waiting for seconds
bool AppCore::requestBackup(const BackupRequest &request)
{
    const QString dir = backupDirectory();
    if (m_restoring) {
        return false;
    }
    if (!QDir().mkpath(dir)) {
        emitMessage(tr("Backup failed: %1").arg(dir));
        return false;
    }
    stampBackup();
    DatabaseCopy::Backup backup;
    backup.database = databasePath();
    backup.directory = dir;
    backup.day = today();
    backup.installId = installId();
    backup.transcripts = m_transcripts->backupItems(m_database->setting(QStringLiteral("backup.transcripts"),
                                                                        QStringLiteral("0")) == QLatin1String("1"));
    if (m_uploadStopped) {
        emit messageOver(uploadStoppedText());      // (473) does not hold any more
    }
    m_backupRequests.append(request);
    m_copier->backUp(backup);
    if (m_backupRequests.size() == 1) {
        emit backupRunningChanged();
    }
    return true;
}

void AppCore::onBackedUp(int error, const QString &path, bool withoutTranscripts)
{
    if (m_backupRequests.isEmpty()) {
        return;
    }
    const BackupRequest request = m_backupRequests.takeFirst();
    if (error == DatabaseCopy::NoError) {
        if (withoutTranscripts) {
            emitMessage(tr("The backup was made without the transcripts"));
        }
        m_uploadStopped = false;
        m_database->setSetting(QStringLiteral("backup.last"),
                               QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
        emit settingsChanged();
    } else {
        qWarning("Backup failed (%d)", error);
        emitMessage(tr("Backup failed: %1").arg(error == DatabaseCopy::NoSpace ? tr("not enough space") : path));
    }
    if (m_backupRequests.isEmpty()) {
        emit backupRunningChanged();
        packBackupsLater();     // (473) it stopped the packing
    }
    emit localBackupsChanged();
    if (request.kind == BackupRequest::Move) {
        if (error == DatabaseCopy::NoError) {
            moveBackupMade(path, request);
        }
        emit moveBackupChanged();
    }
    if (error != DatabaseCopy::NoError) {
        return;
    }
    if (request.kind == BackupRequest::Manual) {
        // Reported here, before the Nextcloud part (97): the page's message
        // came last and hid "the password is missing"
        emitMessage(nextcloudBackupPossible() ? tr("Backup saved – copying it to the Nextcloud …")
                                              : tr("Backup saved"));
    }
    if (request.kind == BackupRequest::Manual || request.kind == BackupRequest::Move) {
        uploadBackup(path, request.password, true);
    } else if (request.kind == BackupRequest::Automatic && nextcloudBackupDue()) {
        uploadBackup(path, QString(), false);
    }
}

QString AppCore::uploadStoppedText() const
{
    return tr("Stopped – the backup on this phone is kept");
}

// (473) Older backups, the two "before ..." and the copies made before a change of the schema are
// packed one after the other, in the background. Everything else goes first
void AppCore::packBackupsLater()
{
    if (!m_packTimer.isActive()) {
        m_packTimer.start(15000);
    }
}

void AppCore::packBackups()
{
    if (!m_databaseError.isEmpty()) {
        return;     // the copies may be needed as they are
    }
    if (m_restoring || backupRunning() || m_mergeCopying || m_mover->isRunning() || m_copier->isPacking()) {
        m_packTimer.start(30000);
        return;
    }
    DatabaseCopy::Pack pack;
    pack.directory = backupDirectory();
    pack.installId = installId();
    pack.database = databasePath();
    m_copier->pack(pack);
}

void AppCore::packCardBackups()
{
    if (m_restoring || m_mover->isRunning() || m_downloads->isWorking()) {
        m_cardPackTimer.start(60000);
        return;
    }
    QStringList mounts, ids, uuids;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    const QHash<QString, QString> known = m_cards->knownUuids();
    for (int i = 0; i < cards.size(); ++i) {
        const RemovableMedia::Card &c = cards.at(i);
        if (c.mounted && c.ready && !c.readOnly && c.kind == QLatin1String("card") && known.value(c.id) == c.uuid) {
            mounts.append(c.mountPoint);
            ids.append(c.id);
            uuids.append(c.uuid);
        }
    }
    m_cardBackups->packOlder(mounts, ids, uuids, installId());
}

void AppCore::setTransfer(QVariantMap *transfer, const QString &step, qint64 done, qint64 total)
{
    // A page draws it anew each time: five times a second are enough
    if (!step.isEmpty() && transfer->value(QStringLiteral("step")).toString() == step && done < total
            && m_transferClock.isValid() && m_transferClock.elapsed() < 200) {
        return;
    }
    m_transferClock.start();
    transfer->clear();
    transfer->insert(QStringLiteral("step"), step);
    transfer->insert(QStringLiteral("done"), double(done));
    transfer->insert(QStringLiteral("total"), double(total));
    if (transfer == &m_nextcloudUpload) {
        emit nextcloudUploadChanged();
    } else {
        emit nextcloudDownloadChanged();
    }
}

void AppCore::stopNextcloudUpload()
{
    m_webdav->stopUpload();
}

void AppCore::stopNextcloudDownload()
{
    m_webdav->stopFetch();
}

// Seconds, 0 = only the day is known
qint64 AppCore::backupMadeAt(const QString &path) const
{
    const QVariantMap about = CardBackups::describe(QFileInfo(BackupPack::existing(path)));
    return about.value(QStringLiteral("dayOnly")).toBool()
            ? 0 : qint64(about.value(QStringLiteral("modified")).toDouble() / 1000.0);
}

void AppCore::uploadBackup(const QString &path, const QString &password, bool manual)
{
    if (path.isEmpty() || !nextcloudBackupPossible()) {
        return;
    }
    if (m_webdav->isRunning() || m_cloudClean.active) {
        if (manual) {
            emitMessage(tr("A Nextcloud backup is already running"));
        }
        return;
    }
    // A password from the settings is kept for the session (97): without a
    // sync since the start (no update on start) the core had none, and the
    // automatic Nextcloud copy waited for one
    if (!password.isEmpty() && m_sync->password().isEmpty()) {
        m_sync->setPassword(password);
    }
    const QString pw = password.isEmpty() ? m_sync->password() : password;
    if (pw.isEmpty()) {
        if (manual) {
            emitMessage(tr("Nextcloud backup: the password is missing"));
        }
        return;
    }
    m_webdavManual = manual;
    setTransfer(&m_nextcloudUpload, QStringLiteral("pack"), 0, 0);
    m_webdav->upload(m_database->setting(QStringLiteral("sync.server")),
                     m_database->setting(QStringLiteral("sync.user")), pw,
                     path, QFileInfo(databasePath()).absolutePath() + QStringLiteral("/nextcloud-upload.db.gz"),
                     QStringLiteral("Sailcast-Backups"), 5, installId().left(6), backupMadeAt(path));
    emit backupUploadingChanged();
}

bool AppCore::backupUploading() const
{
    return m_webdav && m_webdav->isUploading();
}

// (471) --- Backups on the memory card, "Move to a new phone" ---

QString AppCore::cardBackupErrorText(const QString &code) const
{
    if (code == QLatin1String(CardBackups::NoCard)) {
        return tr("the memory card is not there or read-only");
    }
    if (code == QLatin1String(CardBackups::NoSpace)) {
        return tr("not enough space");
    }
    if (code == QLatin1String(CardBackups::NoAnswer)) {
        return tr("the memory card does not answer");
    }
    if (code == QLatin1String(CardBackups::Unreadable)) {
        return tr("the backup cannot be read");
    }
    return tr("the file could not be written");
}

void AppCore::listCardBackups()
{
    QStringList mounts;
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i).mounted && cards.at(i).ready) {
            mounts.append(cards.at(i).mountPoint);
        }
    }
    m_cardBackups->list(mounts);
}

void AppCore::fetchCardBackup(const QString &path)
{
    const QString hindrance = restoreHindrance();       // (472) before the loading, not after it
    if (!hindrance.isEmpty()) {
        emit cardBackupFetched(false, QString(), hindrance);
        return;
    }
    QDir().mkpath(backupDirectory());
    // Its own name, so it does not count among the local backups; restoreBackup removes it
    m_cardBackups->fetch(path, backupDirectory() + QStringLiteral("/card-download.db"));
}

// How many files there are and where; for the choice of the way
QVariantMap AppCore::movePhoneFiles()
{
    int count = 0, card = 0, music = 0, hidden = 0, missing = 0, protectedFiles = 0;
    qint64 bytes = 0;
    QHash<qint64, bool> ended;
    const QList<EpisodeRow> downloads = m_database->episodes(-1, -1, Database::Downloaded);
    for (int i = 0; i < downloads.size(); ++i) {
        const EpisodeRow &e = downloads.at(i);
        if (!e.downloaded || e.downloadPath.isEmpty()) {
            continue;
        }
        const QString place = storagePlace(e.downloadPath);
        qint64 size = 0;
        if (place == QLatin1String("card")) {
            if (!cardFileBytes(e.downloadPath, e.id, &size) || size < 0) {
                size = qMax<qint64>(0, e.fileSize);
            }
            ++card;
        } else {
            const QFileInfo info(e.downloadPath);
            if (!info.exists()) {
                ++missing;
                continue;
            }
            size = info.size();
            if (place == QLatin1String("music")) {
                ++music;
            } else {
                ++hidden;
            }
        }
        ++count;
        bytes += size;
        if (!ended.contains(e.podcastId)) {
            ended.insert(e.podcastId, m_database->podcast(e.podcastId).archived);
        }
        if (ended.value(e.podcastId) || isProtectedFromCleanup(e)) {
            ++protectedFiles;
        }
    }
    QVariantMap map;
    map.insert(QStringLiteral("count"), count);
    map.insert(QStringLiteral("bytes"), double(bytes));
    map.insert(QStringLiteral("card"), card);
    map.insert(QStringLiteral("music"), music);
    map.insert(QStringLiteral("hidden"), hidden);
    map.insert(QStringLiteral("missing"), missing);
    map.insert(QStringLiteral("protected"), protectedFiles);    // kept, or of an ended podcast
    return map;
}

QVariantMap AppCore::moveBackupState() const
{
    QVariantMap map;
    const double at = m_database->setting(QStringLiteral("move.backupAt")).toDouble();
    const QFileInfo local(BackupPack::existing(m_database->setting(QStringLiteral("move.backupPath"))));
    const bool there = at > 0 && local.isFile();
    map.insert(QStringLiteral("at"), there ? at * 1000.0 : 0.0);
    map.insert(QStringLiteral("name"), there ? local.fileName() : QString());
    map.insert(QStringLiteral("size"), there ? double(local.size()) : 0.0);
    map.insert(QStringLiteral("card"), there ? m_database->setting(QStringLiteral("move.backupCard")) : QString());
    map.insert(QStringLiteral("cardRunning"), m_cardBackupRunning);
    map.insert(QStringLiteral("cardError"), m_cardBackupError);
    return map;
}

bool AppCore::makeMoveBackup(bool toCard, const QString &password)
{
    if (m_removal.active) {
        emitMessage(tr("Wait until the podcast is removed"));
        return false;
    }
    if (m_mover->isRunning()) {
        emitMessage(tr("Not while downloads are being moved"));
        return false;
    }
    if (m_cardBackupRunning) {
        return false;
    }
    BackupRequest request;
    request.kind = BackupRequest::Move;
    request.password = password;
    request.toCard = toCard;
    return requestBackup(request);
}

void AppCore::moveBackupMade(const QString &path, const BackupRequest &request)
{
    m_database->setSetting(QStringLiteral("move.backupAt"),
                           QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
    m_database->setSetting(QStringLiteral("move.backupPath"), path);
    m_database->setSetting(QStringLiteral("move.backupCard"), QString());
    m_cardBackupError.clear();
    if (request.toCard) {
        const QString mount = chosenCardMount();
        const QString id = cardStateMap().value(QStringLiteral("id")).toString();
        if (mount.isEmpty()) {
            m_cardBackupError = cardBackupErrorText(QLatin1String(CardBackups::NoCard));
        } else {
            m_cardBackupRunning = true;
            m_cardBackups->copyTo(path, installId(), id, m_cards->knownUuids().value(id), mount, 5);
        }
    }
}

// The phone is not used any more: nothing by itself. Only settings, remembered for the way back
static const char *const RestSettings[][2] = {
    { "start.update", "1" }, { "sync.withUpdate", "1" }, { "backup.days", "7" }
};

bool AppCore::phoneResting() const
{
    return m_database->setting(QStringLiteral("move.resting")) == QLatin1String("1");
}

void AppCore::setPhoneResting(bool resting)
{
    if (resting != phoneResting()) {
        applyPhoneResting(resting);
        emit settingsChanged();
    }
}

void AppCore::applyPhoneResting(bool resting)
{
    for (size_t i = 0; i < sizeof(RestSettings) / sizeof(RestSettings[0]); ++i) {
        const QString key = QLatin1String(RestSettings[i][0]);
        const QString kept = QStringLiteral("move.before.") + key;
        if (resting) {
            m_database->setSetting(kept, m_database->setting(key, QLatin1String(RestSettings[i][1])));
            m_database->setSetting(key, QStringLiteral("0"));
        } else {
            // One that was switched on by hand meanwhile stays as it is
            if (m_database->setting(key) == QLatin1String("0")) {
                m_database->setSetting(key, m_database->setting(kept, QLatin1String(RestSettings[i][1])));
            }
            m_database->setSetting(kept, QString());
        }
    }
    m_database->setSetting(QStringLiteral("move.resting"), resting ? QStringLiteral("1") : QString());
}

void AppCore::backupNow(const QString &password)
{
    if (m_removal.active) {    // (391)
        emitMessage(tr("Wait until the podcast is removed"));
        return;
    }
    if (m_mover->isRunning()) {     // (472)
        emitMessage(tr("Not while downloads are being moved"));
        return;
    }
    BackupRequest request;
    request.kind = BackupRequest::Manual;
    request.password = password;
    requestBackup(request);
}

QVariantList AppCore::localBackups()
{
    QVariantList list;
    const QDir dir(backupDirectory());
    const QFileInfoList files = dir.entryInfoList(BackupPack::patterns()
                                                  << QStringLiteral("before-restore.db") << QStringLiteral("before-restore.db.gz")
                                                  << QStringLiteral("before-merge.db") << QStringLiteral("before-merge.db.gz"),
                                                  QDir::Files, QDir::Name | QDir::Reversed);
    for (int i = 0; i < files.size(); ++i) {
        const QFileInfo &f = files.at(i);
        QVariantMap map = CardBackups::describe(f);     // (472) when it was made
        const QString owner = map.value(QStringLiteral("owner")).toString();
        // (473) One from a Nextcloud packed by 472 says it only in its name
        const QString tag = owner.isEmpty() ? WebDavBackup::tagOf(f.fileName()) : QString();
        map.insert(QStringLiteral("path"), f.absoluteFilePath());
        map.insert(QStringLiteral("name"), f.fileName());
        map.insert(QStringLiteral("size"), double(f.size()));
        map.insert(QStringLiteral("undo"), f.fileName().startsWith(QLatin1String("before-")));
        map.insert(QStringLiteral("merge"), f.fileName().startsWith(QLatin1String("before-merge")));    // (473)
        map.insert(QStringLiteral("other"), (!owner.isEmpty() && owner != installId())      // (467) of another phone
                                            || (!tag.isEmpty() && tag != installId().left(6)));
        list.append(map);
    }
    list = BackupPack::withoutDoubles(list);        // (473) read while one is being packed
    // (472) The newest first, as the times in the list say ("-2" is not older); the ways back at the end
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap();
        const QVariantMap y = b.toMap();
        const bool undoX = x.value(QStringLiteral("undo")).toBool();
        const bool undoY = y.value(QStringLiteral("undo")).toBool();
        return undoX != undoY ? undoY
                              : x.value(QStringLiteral("modified")).toDouble() > y.value(QStringLiteral("modified")).toDouble();
    });
    return list;
}

void AppCore::listNextcloudBackups(const QString &password)
{
    if (!password.isEmpty() && m_sync->password().isEmpty()) {
        m_sync->setPassword(password);
    }
    const QString pw = password.isEmpty() ? m_sync->password() : password;
    if (pw.isEmpty()) {
        emit nextcloudBackupsListed(false, QVariantList(), tr("the password is missing"));
        return;
    }
    m_webdav->list(m_database->setting(QStringLiteral("sync.server")),
                   m_database->setting(QStringLiteral("sync.user")), pw, QStringLiteral("Sailcast-Backups"));
}

// (473) --- Older, unpacked copies in the Nextcloud ---
// Up to 471 a backup went there as it was (100 MB and more). Of this phone (its tag in the name) or
// without a tag (from before 471): those can be from another phone. One with another tag never counts

bool AppCore::isOldCloudCopy(const WebDavBackup::Entry &entry)
{
    const QString tag = WebDavBackup::tagOf(entry.name);
    return !WebDavBackup::isPackedName(entry.name) && (tag.isEmpty() || tag == installId().left(6));
}

QString AppCore::cloudAccount() const
{
    return m_database->setting(QStringLiteral("sync.user")) + QLatin1Char('@') + m_database->setting(QStringLiteral("sync.server"));
}

void AppCore::noteCloudEntries(const QList<WebDavBackup::Entry> &entries)
{
    m_cloudEntries = entries;
    int count = 0;
    qint64 bytes = 0;
    for (int i = 0; i < entries.size(); ++i) {
        if (isOldCloudCopy(entries.at(i))) {
            ++count;
            bytes += entries.at(i).size;
        }
    }
    const QString text = QStringLiteral("%1 %2 %3").arg(count).arg(bytes).arg(cloudAccount());
    if (m_database->setting(QStringLiteral("cloud.old")) != text) {
        m_database->setSetting(QStringLiteral("cloud.old"), text);
        emit nextcloudOldChanged();
    }
}

QVariantMap AppCore::nextcloudOld() const
{
    const QString text = m_database->setting(QStringLiteral("cloud.old"));
    const bool same = nextcloudBackupPossible() && text.section(QLatin1Char(' '), 2) == cloudAccount();
    QVariantMap map;
    map.insert(QStringLiteral("count"), same ? text.section(QLatin1Char(' '), 0, 0).toInt() : 0);
    map.insert(QStringLiteral("bytes"), same ? text.section(QLatin1Char(' '), 1, 1).toDouble() : 0.0);
    return map;
}

// (475) Once, right after the backups on the phone were packed: is there something large in the
// Nextcloud from before? Only over Wi-Fi; the password comes from the secret store (QML)
void AppCore::wantNextcloudLook()
{
    if (!m_packedOnce || m_hintLook || m_database->setting(QStringLiteral("cloud.oldLooked")) == QLatin1String("1")
            || !nextcloudBackupPossible() || syncPasswordStale() || !onWifi() || m_webdav->isRunning()
            || m_cloudClean.active) {
        return;
    }
    if (m_sync->password().isEmpty()) {
        emit nextcloudLookWanted();
    } else {
        lookForNextcloudOldOnce(QString());
    }
}

void AppCore::lookForNextcloudOldOnce(const QString &password)
{
    if (m_webdav->isRunning() || m_cloudClean.active || (password.isEmpty() && m_sync->password().isEmpty())) {
        return;
    }
    m_hintLook = true;
    listNextcloudBackups(password);
}

void AppCore::lookForNextcloudOld()
{
    if (nextcloudBackupPossible() && !m_sync->password().isEmpty() && !m_webdav->isRunning() && !m_cloudClean.active) {
        listNextcloudBackups(QString());
    }
}

QVariantList AppCore::nextcloudOldCopies()
{
    const QString tag = installId().left(6);
    // The backups of this phone by the name they have in the Nextcloud
    QHash<QString, QString> local;
    const QStringList own = ownBackups();
    for (int i = own.size() - 1; i >= 0; --i) {
        local.insert(WebDavBackup::uploadName(own.at(i), tag), own.at(i));
    }
    // Those from before 464 do not say which phone made them: only the same day and size count
    QHash<QString, QString> unnamed;
    const QFileInfoList files = QDir(backupDirectory()).entryInfoList(BackupPack::patterns(), QDir::Files);
    for (int i = 0; i < files.size(); ++i) {
        const QString path = files.at(i).absoluteFilePath();
        if (WebDavBackup::tagOf(path).isEmpty() && CardBackups::ownerOf(path).isEmpty()) {
            unnamed.insert(WebDavBackup::uploadName(path, tag), path);
        }
    }
    QHash<QString, qint64> sizes;
    for (int i = 0; i < m_cloudEntries.size(); ++i) {
        sizes.insert(m_cloudEntries.at(i).name, m_cloudEntries.at(i).size);
    }
    QVariantList list;
    for (int i = 0; i < m_cloudEntries.size(); ++i) {
        const WebDavBackup::Entry &e = m_cloudEntries.at(i);
        if (!isOldCloudCopy(e)) {
            continue;
        }
        const bool mine = !WebDavBackup::tagOf(e.name).isEmpty();
        const QString packed = WebDavBackup::uploadName(e.name, tag);
        QString path = local.value(packed);
        if (!mine && !path.isEmpty() && CardBackups::aboutFile(path).size != e.size) {
            path.clear();       // only the day is the same: it can be the backup of another phone
        }
        if (path.isEmpty() && unnamed.contains(packed) && CardBackups::aboutFile(unnamed.value(packed)).size == e.size) {
            path = unnamed.value(packed);
        }
        const bool there = sizes.value(packed) > 0 && (mine || !path.isEmpty());
        bool dayOnly = false;
        QVariantMap map;
        map.insert(QStringLiteral("name"), e.name);
        map.insert(QStringLiteral("size"), double(e.size));
        map.insert(QStringLiteral("modified"), double(DatabaseCopy::madeAt(e.name, 0, e.modified, &dayOnly)));
        map.insert(QStringLiteral("dayOnly"), dayOnly);
        map.insert(QStringLiteral("mine"), mine);
        // "packed": a packed copy is there already; "replace": it is sent first; "delete": the only one
        map.insert(QStringLiteral("action"), there ? QStringLiteral("packed")
                                             : !path.isEmpty() ? QStringLiteral("replace") : QStringLiteral("delete"));
        map.insert(QStringLiteral("path"), path);
        list.append(map);
    }
    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap();
        const QVariantMap y = b.toMap();
        const bool mineX = x.value(QStringLiteral("mine")).toBool();
        const bool mineY = y.value(QStringLiteral("mine")).toBool();
        return mineX != mineY ? mineX
                              : x.value(QStringLiteral("modified")).toDouble() > y.value(QStringLiteral("modified")).toDouble();
    });
    return list;
}

bool AppCore::startCloudClean(const QVariantList &chosen, const QString &password)
{
    const QString pw = password.isEmpty() ? m_sync->password() : password;
    QString hindrance;
    if (m_cloudClean.active || m_webdav->isRunning()) {
        hindrance = tr("A Nextcloud backup is already running");
    } else if (!nextcloudBackupPossible() || pw.isEmpty()) {
        hindrance = tr("Nextcloud backup: the password is missing");
    } else if (!onWifi()) {
        hindrance = tr("Only over Wi-Fi");
    } else if (m_restoring) {
        return false;
    }
    if (!hindrance.isEmpty()) {
        emitMessage(hindrance);
        return false;
    }
    m_cloudClean = CloudClean();
    m_cloudClean.active = true;
    m_cloudClean.password = pw;
    m_cloudClean.queue = chosen;
    m_cloudClean.total = chosen.size();
    nextCloudClean();
    return true;
}

void AppCore::nextCloudClean()
{
    if (m_cloudClean.stop || m_cloudClean.queue.isEmpty()) {
        endCloudClean(QString());
        return;
    }
    if (!onWifi()) {
        m_cloudClean.noWifi = true;
        endCloudClean(QString());
        return;
    }
    const QVariantMap wanted = m_cloudClean.queue.takeFirst().toMap();
    ++m_cloudClean.number;
    // What holds now: a copy that was to be replaced is not simply deleted because the backup on the
    // phone is gone meanwhile
    QVariantMap now;
    const QVariantList all = nextcloudOldCopies();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).toMap().value(QStringLiteral("name")) == wanted.value(QStringLiteral("name"))) {
            now = all.at(i).toMap();
        }
    }
    const QString action = now.value(QStringLiteral("action")).toString();
    if (now.isEmpty() || (action == QLatin1String("delete") && wanted.value(QStringLiteral("action")) != action)) {
        ++m_cloudClean.skipped;
        QTimer::singleShot(0, this, &AppCore::nextCloudClean);
        return;
    }
    m_cloudClean.name = now.value(QStringLiteral("name")).toString();
    m_cloudClean.bytes = qint64(now.value(QStringLiteral("size")).toDouble());
    if (action != QLatin1String("replace")) {
        removeCloudCopy();
        return;
    }
    const QString path = now.value(QStringLiteral("path")).toString();
    showCloudClean(QStringLiteral("send"), 0, 0);
    // Nothing is pruned: this is no new backup
    m_webdav->upload(m_database->setting(QStringLiteral("sync.server")),
                     m_database->setting(QStringLiteral("sync.user")), m_cloudClean.password,
                     path, QFileInfo(databasePath()).absolutePath() + QStringLiteral("/nextcloud-upload.db.gz"),
                     QStringLiteral("Sailcast-Backups"), 0, installId().left(6), backupMadeAt(path));
    emit backupUploadingChanged();
}

// The packed file was sent: the large one goes only when the server lists it with the right size
void AppCore::onCloudReplaced(bool ok, const QString &error)
{
    if (!ok) {
        endCloudClean(cloudCleanError(error));
    } else if (!m_webdav->uploadConfirmed()) {
        endCloudClean(cloudCleanError(tr("the packed copy is not complete on the server")));
    } else if (m_cloudClean.stop) {
        endCloudClean(QString());
    } else {
        removeCloudCopy();
    }
}

// (475) Without Wi-Fi the job says "Stopped – no Wi-Fi any more", not what Qt calls it
QString AppCore::cloudCleanError(const QString &error)
{
    if (!onWifi() || m_webdav->connectionLost()) {
        m_cloudClean.noWifi = true;
        return QString();
    }
    return error;
}

void AppCore::removeCloudCopy()
{
    showCloudClean(QStringLiteral("finish"), 0, 0);
    m_webdav->remove(m_database->setting(QStringLiteral("sync.server")), m_database->setting(QStringLiteral("sync.user")),
                     m_cloudClean.password, QStringLiteral("Sailcast-Backups"), m_cloudClean.name);
}

void AppCore::onCloudRemoved(bool ok, const QString &error)
{
    if (!m_cloudClean.active) {
        return;
    }
    if (!ok) {
        endCloudClean(cloudCleanError(error));
        return;
    }
    ++m_cloudClean.done;
    m_cloudClean.freed += m_cloudClean.bytes;
    QList<WebDavBackup::Entry> left = m_cloudEntries;
    for (int i = left.size() - 1; i >= 0; --i) {
        if (left.at(i).name == m_cloudClean.name) {
            left.removeAt(i);
        }
    }
    noteCloudEntries(left);
    nextCloudClean();
}

void AppCore::stopCloudClean()
{
    if (m_cloudClean.active) {
        m_cloudClean.stop = true;
        m_webdav->stopUpload();     // a deletion is finished first
    }
}

void AppCore::showCloudClean(const QString &step, qint64 done, qint64 total)
{
    const bool same = m_cloudCleanState.value(QStringLiteral("step")) == step
            && m_cloudCleanState.value(QStringLiteral("number")).toInt() == m_cloudClean.number;
    if (same && done < total && m_transferClock.isValid() && m_transferClock.elapsed() < 200) {
        return;
    }
    m_transferClock.start();
    m_cloudCleanState.clear();
    m_cloudCleanState.insert(QStringLiteral("running"), m_cloudClean.active);
    m_cloudCleanState.insert(QStringLiteral("step"), step);
    m_cloudCleanState.insert(QStringLiteral("number"), m_cloudClean.number);
    m_cloudCleanState.insert(QStringLiteral("count"), m_cloudClean.total);
    m_cloudCleanState.insert(QStringLiteral("name"), m_cloudClean.name);
    m_cloudCleanState.insert(QStringLiteral("done"), double(done));
    m_cloudCleanState.insert(QStringLiteral("total"), double(total));
    emit cloudCleanChanged();
}

void AppCore::endCloudClean(const QString &error)
{
    const CloudClean job = m_cloudClean;
    m_cloudClean = CloudClean();
    m_cloudCleanState.clear();
    emit cloudCleanChanged();
    QStringList text;
    if (!error.isEmpty()) {
        text.append(tr("Cleaning up the Nextcloud failed: %1").arg(error));
    } else if (job.noWifi) {
        text.append(tr("Stopped – no Wi-Fi any more"));
    } else if (job.stop) {
        text.append(tr("Stopped"));
    }
    if (job.done > 0) {
        text.append(tr("%n older copies cleaned up, %1 MB freed", "", job.done).arg(job.freed / 1048576));
    }
    if (job.skipped > 0) {
        text.append(tr("%n copies were left as they are", "", job.skipped));
    }
    if (!text.isEmpty()) {
        emitMessage(text.join(QLatin1Char('\n')));
    }
    emit cloudCleanEnded();
}

void AppCore::fetchNextcloudBackup(const QString &name, const QString &password)
{
    const QString pw = password.isEmpty() ? m_sync->password() : password;
    if (pw.isEmpty()) {
        emit nextcloudBackupFetched(false, QString(), tr("the password is missing"));
        return;
    }
    // (472) Before minutes of loading, not after them
    const QString hindrance = restoreHindrance();
    if (!hindrance.isEmpty()) {
        emit nextcloudBackupFetched(false, QString(), hindrance);
        return;
    }
    QDir().mkpath(backupDirectory());
    // Its own name, so it does not count among the local backups; restoreBackup removes it
    const QString path = backupDirectory() + QStringLiteral("/nextcloud-download.db")
            + (WebDavBackup::isPackedName(name) ? QStringLiteral(".gz") : QString());
    LocalFolders::removeFile(path);
    setTransfer(&m_nextcloudDownload, QStringLiteral("load"), 0, 0);
    m_webdav->fetch(m_database->setting(QStringLiteral("sync.server")),
                    m_database->setting(QStringLiteral("sync.user")), pw,
                    QStringLiteral("Sailcast-Backups"), name, path);
}

bool AppCore::nextcloudBackupDue() const
{
    const int days = m_database->setting(QStringLiteral("backup.days"), QStringLiteral("7")).toInt();
    // Once the sync password is known (it may not be at the first check after the start)
    return days > 0 && nextcloudBackupPossible() && !m_sync->password().isEmpty()
            && QDateTime::currentMSecsSinceEpoch() / 1000
               - m_database->setting(QStringLiteral("backup.lastNextcloud"), QStringLiteral("0")).toLongLong()
               >= qint64(days) * 86400 - 3600;
}

void AppCore::backupIfDue()
{
    // (391) later; (472) also after a move: it waits after each file until no copy is being made
    if (m_removal.active || m_restoring || m_mover->isRunning()) {
        QTimer::singleShot(30000, this, &AppCore::backupIfDue);
        return;
    }
    bool ok = false;
    const int days = m_database->setting(QStringLiteral("backup.days"), QStringLiteral("7")).toInt(&ok);
    if (!ok || days <= 0 || podcastCount() == 0) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch() / 1000;
    // An hour of slack: a daily backup at about the same time each day
    const qint64 interval = qint64(days) * 86400 - 3600;
    // (467) A backup of another phone was restored: the next one is due from then on
    const qint64 restoredAt = m_database->setting(QStringLiteral("restore.at"), QStringLiteral("0")).toLongLong();
    if (restoredAt <= now && now - restoredAt < interval) {     // in the future: the clock was wrong
        return;
    }
    if (now - m_database->setting(QStringLiteral("backup.last"), QStringLiteral("0")).toLongLong() >= interval) {
        if (!backupRunning()) {
            BackupRequest request;
            request.kind = BackupRequest::Automatic;        // the Nextcloud copy follows (onBackedUp)
            requestBackup(request);
        }
        return;
    }
    // The newest local backup; one the user stopped waits for the next backup or start (472)
    if (nextcloudBackupDue() && !m_uploadStopped && !m_webdav->isRunning() && !m_cloudClean.active) {
        uploadBackup(ownBackups().value(0), QString(), false);
    }
}

// All messages to the user without tokens from feed/media addresses (40)
void AppCore::emitMessage(const QString &text)
{
    if (m_quietMessages) {
        return;     // (419) one banner for many kept files
    }
    emit message(UrlMask::maskText(text));
}

QString AppCore::maskUrl(const QString &text) const
{
    return UrlMask::maskText(text);
}

QVariantMap AppCore::shareLink(int episodeId, int seconds) const
{
    QVariantMap map;
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || LocalFolders::isLocalUrl(e.url)) {      // (478) a file of the user
        return map;
    }
    // Never a token: a private feed's media address would give access to
    // the feed's content
    QString url = e.link.trimmed();
    if (url.isEmpty()) {
        url = m_database->podcast(e.podcastId).link.trimmed();
    }
    // (415) looksPrivate, not only the known token names: also a long token in
    // the path or a long parameter value (a private feed's media address)
    // (482) Nor the media address of a feed with a login (or one recognized as private)
    if (url.isEmpty() && !UrlMask::looksPrivate(e.url) && !sharedPrivately(m_database->podcast(e.podcastId))) {
        url = e.url;
    }
    if (url.isEmpty() || UrlMask::looksPrivate(url)) {
        return map;
    }
    QString title = e.podcastTitle.isEmpty() ? e.title
                                             : QStringLiteral("%1: %2").arg(e.podcastTitle, e.title);
    if (seconds > 0) {
        const QString clock = QStringLiteral("%1:%2:%3").arg(seconds / 3600)
                .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
                .arg(seconds % 60, 2, 10, QLatin1Char('0'));
        if (!url.contains(QLatin1Char('#'))) {
            url += QStringLiteral("#t=") + clock;
        }
        title = tr("%1 (from %2)").arg(title, clock);
    }
    map.insert(QStringLiteral("url"), url);
    map.insert(QStringLiteral("title"), title);
    return map;
}

// (471) Below a shared text: the page of the episode and the one of the podcast (without one the
// feed address), each once. The media address only when there is no page at all
QString AppCore::shareLinkLines(int episodeId, int seconds) const
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id) {
        return QString();
    }
    const PodcastRow p = m_database->podcast(e.podcastId);
    QString podcast;
    if (p.id && !sharedPrivately(p)) {
        podcast = p.link.trimmed();
        if (podcast.isEmpty() || UrlMask::looksPrivate(podcast)) {
            podcast = p.url;
        }
    }
    const auto plain = [](QString url) {
        while (url.endsWith(QLatin1Char('/'))) {
            url.chop(1);
        }
        return url;
    };
    const QString own = e.link.trimmed();
    QString episode = shareLink(episodeId, seconds).value(QStringLiteral("url")).toString();
    if (podcast.isEmpty() && own.isEmpty() && !p.link.trimmed().isEmpty()) {
        podcast = shareLink(episodeId, 0).value(QStringLiteral("url")).toString();      // its page, not the feed
    }
    if (!podcast.isEmpty() && plain(own.isEmpty() ? p.link.trimmed() : own) == plain(podcast)) {
        episode.clear();        // the page of the podcast
    }
    QString text;
    if (!episode.isEmpty()) {
        text += QStringLiteral("\n\n") + xr("Episode:") + QLatin1Char('\n') + episode;
    }
    if (!podcast.isEmpty()) {
        text += QStringLiteral("\n\n") + xr("Podcast:") + QLatin1Char('\n') + podcast;
    }
    return text;
}

void AppCore::startBrowserLogin(const QString &server)
{
    m_browserLogin->start(server);
}

void AppCore::cancelBrowserLogin()
{
    m_browserLogin->cancel();
}

bool AppCore::browserLoginActive() const
{
    return m_browserLogin->isActive();
}

// --- Folders (45) -------------------------------------------------------------

QVariantList AppCore::folders() const
{
    QVariantList list;
    const QList<FolderRow> rows = m_database->folders();
    for (int i = 0; i < rows.size(); ++i) {
        QVariantMap map;
        map.insert(QStringLiteral("folderId"), int(rows.at(i).id));
        map.insert(QStringLiteral("name"), rows.at(i).name);
        map.insert(QStringLiteral("manualUpdate"), rows.at(i).manualUpdate);
        map.insert(QStringLiteral("podcastCount"), rows.at(i).podcastCount);
        list.append(map);
    }
    return list;
}

int AppCore::createFolder(const QString &name)
{
    const qint64 id = m_database->createFolder(name);
    emit dataChanged();
    emit savedFoldersChanged();
    return int(id);
}

void AppCore::renameFolder(int folderId, const QString &name)
{
    m_database->renameFolder(folderId, name);
    emit dataChanged();
    emit savedFoldersChanged();
}

void AppCore::moveFolder(int folderId, int step)
{
    m_database->moveFolder(folderId, step);
    emit dataChanged();
    emit savedFoldersChanged();
}

void AppCore::setFolderManualUpdate(int folderId, bool manual)
{
    m_database->setFolderManualUpdate(folderId, manual);
    emit dataChanged();
}

bool AppCore::folderManualUpdate(int folderId) const
{
    const QList<FolderRow> rows = m_database->folders();
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).id == folderId) {
            return rows.at(i).manualUpdate;
        }
    }
    return false;
}

void AppCore::deleteFolder(int folderId)
{
    m_database->deleteFolder(folderId);
    emit dataChanged();
    emit savedFoldersChanged();
    emit listsChanged();        // (476) it may have been in a rule
}

QVariantList AppCore::podcastIdsInFolder(int folderId) const
{
    QVariantList list;
    const QList<qint64> ids = m_database->podcastIdsInFolder(folderId);
    for (int i = 0; i < ids.size(); ++i) {
        list.append(int(ids.at(i)));
    }
    return list;
}

QVariantList AppCore::podcastIdsWithChoice(const QString &name, const QString &onValue, bool globalOn) const
{
    const QHash<qint64, QString> own = m_database->podcastSettings(name);
    const QList<PodcastRow> podcasts = m_database->podcasts();
    QVariantList ids;
    // (392) "In the Music folder" is the download location now (location
    // before the old switch, own before global)
    if (name == QLatin1String("inMusic")) {
        for (int i = 0; i < podcasts.size(); ++i) {
            if (podcastLocation(podcasts.at(i).id) == QLatin1String("music")) {
                ids.append(int(podcasts.at(i).id));
            }
        }
        return ids;
    }
    for (int i = 0; i < podcasts.size(); ++i) {
        const QString value = own.value(podcasts.at(i).id);
        if (value == onValue || (value.isEmpty() && globalOn)) {
            ids.append(int(podcasts.at(i).id));
        }
    }
    return ids;
}

QVariantMap AppCore::podcastChoice(const QString &name, const QString &onValue, bool globalOn) const
{
    QVariantMap result;
    // (482) Without local folders: they have no downloads
    const QList<PodcastRow> podcasts = m_database->podcasts();
    QSet<int> local;
    for (int i = 0; i < podcasts.size(); ++i) {
        if (LocalFolders::isLocalUrl(podcasts.at(i).url)) {
            local.insert(int(podcasts.at(i).id));
        }
    }
    int on = 0;
    const QVariantList ids = podcastIdsWithChoice(name, onValue, globalOn);
    for (int i = 0; i < ids.size(); ++i) {
        on += local.contains(ids.at(i).toInt()) ? 0 : 1;
    }
    result.insert(QStringLiteral("on"), on);
    result.insert(QStringLiteral("total"), podcasts.size() - local.size());
    return result;
}

int AppCore::podcastsWithSetting(const QString &name) const
{
    const QHash<qint64, QString> own = m_database->podcastSettings(name);
    const QList<PodcastRow> podcasts = m_database->podcasts();
    int n = 0;
    for (int i = 0; i < podcasts.size(); ++i) {
        if (!own.value(podcasts.at(i).id).isEmpty()) {
            ++n;
        }
    }
    return n;
}

void AppCore::setPodcastFolder(int podcastId, int folderId)
{
    m_database->setPodcastFolder(podcastId, folderId);
    emit dataChanged();
    emit savedFoldersChanged();
}

void AppCore::markFolderPlayed(int folderId)
{
    const QList<qint64> ids = m_database->podcastIdsInFolder(folderId);
    int count = 0;
    for (int i = 0; i < ids.size(); ++i) {
        if (isLocalBook(int(ids.at(i)))) {
            continue;       // (482)
        }
        count += m_database->markAllPlayed(ids.at(i));
        if (!m_database->podcast(ids.at(i)).archiveFolder.isEmpty()) {
            m_metadataDirty.insert(ids.at(i));
            m_metadataTimer->start();
        }
    }
    afterMarkedPlayed();
    emit dataChanged();
    emitMessage(tr("%n episodes marked as played", "", count));
}

QString AppCore::otherFolderName() const
{
    return tr("Other podcasts");
}

// --- Bookmarks (47) -------------------------------------------------------------

QVariantList AppCore::bookmarks(int episodeId) const
{
    return bookmarkMaps(episodeId, false);
}

// (456) Bookmarks grouped by episode, filtered by podcast and by a search text
QVariantList AppCore::bookmarkRows(const QString &search, int podcastId, const QString &folderKey, bool byPodcast) const
{
    const QString needle = search.trimmed();
    // Whole notes only for a search (without one the list needs 300 characters)
    const QList<BookmarkRow> all = m_database->bookmarks(0, !needle.isEmpty());
    // Per episode: newest creation time and the positions (for "the place that plays now")
    QHash<qint64, qint64> newest;
    QHash<qint64, QList<int> > positions;
    for (int i = 0; i < all.size(); ++i) {
        const BookmarkRow &b = all.at(i);
        newest[b.episodeId] = qMax(newest.value(b.episodeId, 0), b.created);
        positions[b.episodeId].append(b.position);
    }
    // (458) The folder of each episode (one for the favorite and the bookmarks) and the order of
    // the folders: Podcasts page, own, none last
    const QHash<qint64, QString> keys = m_database->savedFolderKeys();
    const QList<Database::SavedFolder> folderOrder = m_database->savedFolders(false, 1);
    QHash<QString, int> rank;
    QHash<QString, QString> folderNames;
    for (int i = 0; i < folderOrder.size(); ++i) {
        rank.insert(folderOrder.at(i).key, i);
        folderNames.insert(folderOrder.at(i).key, folderOrder.at(i).name);
    }
    const QString wantFolder = folderKey == QLatin1String("none") ? QString() : folderKey;
    QList<BookmarkRow> rows;
    for (int i = 0; i < all.size(); ++i) {
        const BookmarkRow &b = all.at(i);
        if (podcastId > 0 && b.podcastId != podcastId) {
            continue;
        }
        if (!folderKey.isEmpty() && keys.value(b.episodeId) != wantFolder) {
            continue;
        }
        if (!needle.isEmpty() && !b.title.contains(needle, Qt::CaseInsensitive) && !b.note.contains(needle, Qt::CaseInsensitive)
                && !b.episodeTitle.contains(needle, Qt::CaseInsensitive) && !b.podcastTitle.contains(needle, Qt::CaseInsensitive)) {
            continue;
        }
        rows.append(b);
    }
    const int noRank = folderOrder.size();
    // (478) By podcast: A-Z in each folder, the newest episode first
    QHash<qint64, qint64> published;
    QHash<qint64, int> podcastRank;
    if (byPodcast) {
        for (int i = 0; i < rows.size(); ++i) {
            if (!published.contains(rows.at(i).episodeId)) {
                published.insert(rows.at(i).episodeId, m_database->episode(rows.at(i).episodeId).published);
            }
        }
        const QVariantList podcasts = bookmarkPodcasts();
        for (int i = 0; i < podcasts.size(); ++i) {
            podcastRank.insert(podcasts.at(i).toMap().value(QStringLiteral("podcastId")).toLongLong(), i);
        }
    }
    std::sort(rows.begin(), rows.end(), [&](const BookmarkRow &a, const BookmarkRow &b) {
        const int ra = rank.value(keys.value(a.episodeId), noRank);
        const int rb = rank.value(keys.value(b.episodeId), noRank);
        if (ra != rb) {
            return ra < rb;
        }
        if (byPodcast && a.podcastId != b.podcastId) {
            return podcastRank.value(a.podcastId) < podcastRank.value(b.podcastId);
        }
        if (byPodcast && a.episodeId != b.episodeId) {
            const qint64 pa = published.value(a.episodeId);
            const qint64 pb = published.value(b.episodeId);
            return pa != pb ? pa > pb : a.episodeId > b.episodeId;
        }
        if (a.episodeId != b.episodeId) {
            const qint64 na = newest.value(a.episodeId);
            const qint64 nb = newest.value(b.episodeId);
            return na != nb ? na > nb : a.episodeId > b.episodeId;
        }
        return a.position != b.position ? a.position < b.position : a.id < b.id;
    });
    QHash<qint64, int> shown;
    QSet<QString> shownFolders;
    for (int i = 0; i < rows.size(); ++i) {
        ++shown[rows.at(i).episodeId];
        shownFolders.insert(keys.value(rows.at(i).episodeId));
    }
    // Folder headers only when the list has two or more folders (one chosen: none)
    const bool grouped = shownFolders.size() >= 2;
    QVariantList list;
    for (int i = 0; i < rows.size(); ++i) {
        const BookmarkRow &b = rows.at(i);
        QVariantMap map;
        map.insert(QStringLiteral("bookmarkId"), int(b.id));
        map.insert(QStringLiteral("episodeId"), int(b.episodeId));
        map.insert(QStringLiteral("podcastId"), int(b.podcastId));
        map.insert(QStringLiteral("position"), b.position);
        // The list shows the first 300 characters (as bookmarks()); the dialog reads the whole note
        QString note = b.note;
        if (note.length() > 300) {
            int cut = 300;
            if (note.at(cut - 1).isHighSurrogate()) {
                --cut;          // not in the middle of a pair
            }
            note = note.left(cut) + QStringLiteral("\u2026");
        }
        map.insert(QStringLiteral("note"), note);
        map.insert(QStringLiteral("title"), b.title);
        map.insert(QStringLiteral("created"), double(b.created));
        map.insert(QStringLiteral("episodeTitle"), b.episodeTitle);
        map.insert(QStringLiteral("podcastTitle"), b.podcastTitle);
        map.insert(QStringLiteral("imageUrl"), b.imageUrl);
        int next = -1;
        const QList<int> &ps = positions.value(b.episodeId);
        for (int k = 0; k < ps.size(); ++k) {
            if (ps.at(k) > b.position && (next < 0 || ps.at(k) < next)) {
                next = ps.at(k);
            }
        }
        map.insert(QStringLiteral("nextPosition"), next);
        // The list shows an episode header before its first row (a JS array has no sections)
        const bool first = i == 0 || rows.at(i - 1).episodeId != b.episodeId;
        map.insert(QStringLiteral("firstOfEpisode"), first);
        map.insert(QStringLiteral("episodeCount"), shown.value(b.episodeId));       // in this list
        // (458) The folder header before the first episode of a folder
        const QString key = keys.value(b.episodeId);
        map.insert(QStringLiteral("folderKey"), key);
        map.insert(QStringLiteral("folderName"), folderNames.value(key));
        map.insert(QStringLiteral("firstOfFolder"), grouped && (i == 0 || keys.value(rows.at(i - 1).episodeId) != key));
        list.append(map);
    }
    return list;
}

QVariantList AppCore::bookmarkEpisodes(const QString &search, int podcastId, const QString &folderKey, bool byPodcast) const
{
    const QVariantList rows = bookmarkRows(search, podcastId, folderKey, byPodcast);
    QHash<QString, int> inFolder;
    QVariantList list;
    QVariantMap entry;
    QVariantList times;
    QVariantList named;
    const auto finish = [&]() {
        if (!entry.isEmpty()) {
            entry.insert(QStringLiteral("times"), times);
            entry.insert(QStringLiteral("named"), named);
            entry.insert(QStringLiteral("count"), times.size() + named.size());
            list.append(entry);
        }
        times.clear();
        named.clear();
    };
    for (int i = 0; i < rows.size(); ++i) {
        const QVariantMap row = rows.at(i).toMap();
        ++inFolder[row.value(QStringLiteral("folderKey")).toString()];
        if (row.value(QStringLiteral("firstOfEpisode")).toBool()) {
            finish();
            entry = row;
        }
        if (row.value(QStringLiteral("title")).toString().trimmed().isEmpty()
                && row.value(QStringLiteral("note")).toString().trimmed().isEmpty()) {
            times.append(row);
        } else {
            named.append(row);
        }
    }
    finish();
    for (int i = 0; i < list.size(); ++i) {
        QVariantMap map = list.at(i).toMap();
        map.insert(QStringLiteral("folderCount"), inFolder.value(map.value(QStringLiteral("folderKey")).toString()));
        list[i] = map;
    }
    return list;
}

QVariantList AppCore::bookmarkPodcasts() const
{
    const QList<BookmarkRow> all = m_database->bookmarks(0, false);
    QHash<qint64, int> counts;
    QHash<qint64, QString> titles;
    for (int i = 0; i < all.size(); ++i) {
        ++counts[all.at(i).podcastId];
        titles[all.at(i).podcastId] = all.at(i).podcastTitle;
    }
    QList<qint64> ids = counts.keys();
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(ids.begin(), ids.end(), [&](qint64 a, qint64 b) { return collator.compare(titles.value(a), titles.value(b)) < 0; });
    QVariantList list;
    for (int i = 0; i < ids.size(); ++i) {
        QVariantMap map;
        map.insert(QStringLiteral("podcastId"), int(ids.at(i)));
        map.insert(QStringLiteral("title"), titles.value(ids.at(i)));
        map.insert(QStringLiteral("count"), counts.value(ids.at(i)));
        list.append(map);
    }
    return list;
}

// (412) A note for editing: the whole text (the lists get 300 characters)
QString AppCore::bookmarkNote(int bookmarkId) const
{
    return m_database->bookmarkNote(bookmarkId);
}

QVariantList AppCore::bookmarkMaps(int episodeId, bool fullNotes) const
{
    QVariantList list;
    const QList<BookmarkRow> rows = m_database->bookmarks(episodeId, fullNotes);
    for (int i = 0; i < rows.size(); ++i) {
        const BookmarkRow &b = rows.at(i);
        QVariantMap map;
        map.insert(QStringLiteral("bookmarkId"), int(b.id));
        map.insert(QStringLiteral("episodeId"), int(b.episodeId));
        map.insert(QStringLiteral("position"), b.position);
        map.insert(QStringLiteral("note"), b.note);
        map.insert(QStringLiteral("title"), b.title);
        map.insert(QStringLiteral("created"), double(b.created));
        map.insert(QStringLiteral("episodeTitle"), b.episodeTitle);
        map.insert(QStringLiteral("podcastTitle"), b.podcastTitle);
        map.insert(QStringLiteral("imageUrl"), b.imageUrl);
        list.append(map);
    }
    return list;
}

// (436) --- Sharing bookmarks as text --------------------------------------
// "Podcast: Episode", the place(s) with name and note, the link where the
// episode has one that can be shared (shareLink: never a private feed's
// address; then only the text)

static QString shareClock(int seconds)
{
    return QStringLiteral("%1:%2:%3").arg(seconds / 3600)
            .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
            .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

// The place and its name; the note on a line of its own
QString AppCore::bookmarkLine(int position, const QString &title, const QString &note) const
{
    QString text = shareClock(position);
    if (!title.trimmed().isEmpty()) {
        text += QStringLiteral(" – ") + title.trimmed();
    }
    if (!note.trimmed().isEmpty()) {
        text += QLatin1Char('\n') + note.trimmed();
    }
    return text;
}

// (478) The same in every shared text about an episode: its title, the podcast, the date
QString AppCore::shareEpisodeBlock(const EpisodeRow &e) const
{
    QString text = e.title;
    if (!e.podcastTitle.isEmpty()) {
        text += QLatin1Char('\n') + xr("from %1").arg(e.podcastTitle);
    }
    if (e.published > 0 && !isBookFile(e)) {
        text += QLatin1Char('\n') + exportLocale().toString(QDateTime::fromMSecsSinceEpoch(e.published * 1000).date(),
                                                            xr("d MMM yyyy"));
    }
    return text;
}

// The last lines of every shared text (479, before with a switch for podcasts and folders only):
// for people who do not know the app or Sailfish OS
QString AppCore::shareFooter() const
{
    // (478) A short line sets it apart from the text
    return QStringLiteral("\n\n– – – – –\n\n") + xr("Shared with Sailcast, a podcast app for Sailfish OS:") + QLatin1Char('\n')
            + QStringLiteral("https://github.com/t-sappl/harbour-sailcast");
}

// (446) A podcast as text: title (and author), its web page, the feed address
// for podcast apps. Never a feed with a login or a personal link.
QVariantMap AppCore::podcastShareText(int podcastId, const QString &lang) const
{
    QVariantMap map;
    ExportLanguageScope language(this, lang, m_exportLang);
    const PodcastRow p = m_database->podcast(podcastId);
    if (!p.id || p.provisional || sharedPrivately(p)) {
        return map;
    }
    // (455) A sentence first (as the other apps do), then the podcast: title, author, a piece of the
    // description, category, web page and feed address
    QString text = xr("I'm listening to %1 right now. Maybe you'll like it too:").arg(p.title) + QStringLiteral("\n\n") + p.title;
    if (!p.author.trimmed().isEmpty()) {
        text += QLatin1Char('\n') + xr("by %1").arg(p.author.trimmed());
    }
    const QString about = HtmlExport::plainText(p.description, 200).trimmed();
    if (!about.isEmpty()) {
        text += QStringLiteral("\n\n") + about;
    }
    const QStringList categories = categoryLabelsIn(p.categories, m_discoverFyyd->cachedCategories(), true);
    if (!categories.isEmpty()) {
        text += QStringLiteral("\n\n") + xr("Category") + QStringLiteral(": ") + categories.join(QStringLiteral(", "));
    }
    const QString web = p.link.trimmed();
    if (!web.isEmpty() && !UrlMask::looksPrivate(web)) {
        text += QStringLiteral("\n\n") + xr("Web page:") + QLatin1Char('\n') + web;
    }
    text += QStringLiteral("\n\n") + xr("Feed address (for podcast apps):") + QLatin1Char('\n') + p.url;
    text += shareFooter();
    map.insert(QStringLiteral("subject"), p.title);
    map.insert(QStringLiteral("text"), text);
    return map;
}

// (446) A folder as text: the podcasts with title and web page, no feed
// addresses; feeds with a login or a personal link stay out.
QVariantMap AppCore::folderShareText(int folderId, const QString &lang) const
{
    QVariantMap map;
    ExportLanguageScope language(this, lang, m_exportLang);
    const QVariantMap info = folderShareInfo(folderId);
    if (info.isEmpty()) {
        return map;
    }
    QString body;
    int count = 0;
    const QList<PodcastRow> all = m_database->podcasts();
    for (int i = 0; i < all.size(); ++i) {
        const PodcastRow &p = all.at(i);
        if (p.folderId != folderId || p.provisional || sharedPrivately(p)) {
            continue;
        }
        ++count;
        body += QLatin1Char('\n') + p.title;
        const QString web = p.link.trimmed();
        if (!web.isEmpty() && !UrlMask::looksPrivate(web)) {
            body += QLatin1Char('\n') + web;
        }
        body += QLatin1Char('\n');
    }
    if (count == 0) {
        return map;
    }
    const QString name = info.value(QStringLiteral("name")).toString();
    map.insert(QStringLiteral("subject"), name);
    // (455) A sentence first, then the podcasts with their web pages
    QString text = xr("These are the podcasts in my folder %1:").arg(name) + QLatin1Char('\n') + body;
    text = text.trimmed() + shareFooter();
    map.insert(QStringLiteral("text"), text);
    return map;
}

// (479) An episode, also from a position: as the other shared texts. Empty without an address
QVariantMap AppCore::episodeShareText(int episodeId, int seconds) const
{
    QVariantMap map;
    const QVariantMap link = shareLink(episodeId, seconds);
    if (link.isEmpty()) {
        return map;
    }
    QString text = xr("This episode might interest you:") + QStringLiteral("\n\n")
            + shareEpisodeBlock(m_database->episode(episodeId));
    if (seconds > 0) {
        text += QStringLiteral("\n\n") + xr("Listen from %1").arg(shareClock(seconds));
    }
    text += shareLinkLines(episodeId, seconds) + shareFooter();
    map.insert(QStringLiteral("subject"), link.value(QStringLiteral("title")));
    map.insert(QStringLiteral("text"), text);
    return map;
}

QVariantMap AppCore::bookmarkShareText(int bookmarkId) const
{
    QVariantMap map;
    const QList<BookmarkRow> rows = m_database->bookmarks(0, true);
    for (int i = 0; i < rows.size(); ++i) {
        const BookmarkRow &b = rows.at(i);
        if (b.id != bookmarkId) {
            continue;
        }
        const QString head = b.podcastTitle.isEmpty() ? b.episodeTitle
                                                      : QStringLiteral("%1: %2").arg(b.podcastTitle, b.episodeTitle);
        // (455) A sentence first; (478) then the episode, then the place with name and note
        QString text = xr("I marked this spot:") + QStringLiteral("\n\n")
                + shareEpisodeBlock(m_database->episode(b.episodeId)) + QStringLiteral("\n\n")
                + bookmarkLine(b.position, b.title, b.note);
        text += shareLinkLines(int(b.episodeId), b.position) + shareFooter();
        map.insert(QStringLiteral("subject"), tr("%1 (from %2)").arg(head, shareClock(b.position)));
        map.insert(QStringLiteral("text"), text);
        break;
    }
    return map;
}

QVariantMap AppCore::episodeBookmarksShareText(int episodeId) const
{
    QVariantMap map;
    const QList<BookmarkRow> rows = m_database->bookmarks(episodeId, true);   // by position
    if (rows.isEmpty()) {
        return map;
    }
    const BookmarkRow &first = rows.first();
    const QString head = first.podcastTitle.isEmpty() ? first.episodeTitle
                                                      : QStringLiteral("%1: %2").arg(first.podcastTitle, first.episodeTitle);
    // (455) A sentence first; (478) then the episode, then the places by position, a paragraph each
    QString text = xr("I marked these spots:") + QStringLiteral("\n\n") + shareEpisodeBlock(m_database->episode(episodeId));
    for (int i = 0; i < rows.size(); ++i) {
        text += QStringLiteral("\n\n") + bookmarkLine(rows.at(i).position, rows.at(i).title, rows.at(i).note);
    }
    text += shareLinkLines(episodeId, 0) + shareFooter();
    map.insert(QStringLiteral("subject"), head);
    map.insert(QStringLiteral("text"), text);
    return map;
}


// (461) --- Saved page as Markdown text ------------------------------------------
// Format and rules: core/savedtext.h. The folders and the order are those of the Saved page
// (Podcasts page folders, own folders, no folder last); in a folder the podcasts A-Z, each
// with the newest episode first (readable and stable); the order of the app comes back
// through the times (fav=, bm=) when the file is read again.

QString AppCore::exportDurationText(qint64 seconds) const
{
    // (326, blind test) Rounded like the app (TimeFormat.length), not cut
    // off: the export said "5 h 3 min" where the app says "5 h 4 min"
    const qint64 minutes = (seconds + 30) / 60;
    return minutes < 60 ? xr("%1 min").arg(minutes)
                        : (minutes % 60 == 0 ? xr("%1 h").arg(minutes / 60)
                                             : xr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60));
}

// light: only what the counts need (no episode or podcast rows, no hashes, no sorting)
bool AppCore::buildSavedDoc(const QString &include, const QString &folderKey, SavedText::Doc *doc, QString *folderName, bool light, bool quotes) const
{
    const bool withFavorites = include != QLatin1String("bookmarks");
    const bool withBookmarks = include != QLatin1String("favorites");
    const QString wantKey = folderKey == QLatin1String("none") ? QString() : folderKey;
    const bool filtered = !folderKey.isEmpty();

    const QHash<qint64, QString> keys = m_database->savedFolderKeys();
    const QHash<qint64, qint64> favoriteTimes = withFavorites ? m_database->favoriteTimes() : QHash<qint64, qint64>();
    // (412) The whole notes: without fullNotes a note is cut after 300 characters
    QHash<qint64, QList<BookmarkRow> > bookmarks;
    if (withBookmarks) {
        const QList<BookmarkRow> all = m_database->bookmarks(0, true);
        for (int i = 0; i < all.size(); ++i) {
            bookmarks[all.at(i).episodeId].append(all.at(i));
        }
    }
    const QSet<qint64> movedIds = light ? QSet<qint64>() : m_database->savedFolderOverriddenIds();
    QHash<qint64, PodcastRow> podcastCache;
    QSet<qint64> ids;
    for (QHash<qint64, qint64>::const_iterator it = favoriteTimes.constBegin(); it != favoriteTimes.constEnd(); ++it) {
        ids.insert(it.key());
    }
    for (QHash<qint64, QList<BookmarkRow> >::const_iterator it = bookmarks.constBegin(); it != bookmarks.constEnd(); ++it) {
        ids.insert(it.key());
    }

    struct Entry {
        SavedText::Episode episode;
        qint64 published = 0;
        qint64 id = 0;
        qint64 podcastId = 0;
    };
    QHash<QString, QList<Entry> > byFolder;
    for (QSet<qint64>::const_iterator it = ids.constBegin(); it != ids.constEnd(); ++it) {
        const qint64 id = *it;
        const QString key = keys.value(id);
        if (filtered && key != wantKey) {
            continue;
        }
        if (light) {
            Entry lite;
            lite.id = id;
            lite.episode.favorite = favoriteTimes.contains(id);
            const QList<BookmarkRow> lrows = bookmarks.value(id);
            for (int i = 0; i < lrows.size(); ++i) {
                lite.episode.bookmarks.append(SavedText::Bookmark());
            }
            if (lite.episode.favorite || !lite.episode.bookmarks.isEmpty()) {
                byFolder[key].append(lite);
            }
            continue;
        }
        const EpisodeRow e = m_database->episode(id);
        if (!e.id) {
            continue;
        }
        if (!podcastCache.contains(e.podcastId)) {
            podcastCache.insert(e.podcastId, m_database->podcast(e.podcastId));
        }
        const PodcastRow &p = podcastCache[e.podcastId];
        Entry entry;
        entry.podcastId = e.podcastId;
        entry.id = id;
        entry.published = e.published;
        SavedText::Episode &ep = entry.episode;
        ep.title = e.title;
        // Never the feed address as the name (a podcast without a title is shown by its address):
        // the host only
        ep.podcast = e.podcastTitle;
        if (ep.podcast.trimmed() == p.url.trimmed() || UrlMask::looksPrivate(ep.podcast)) {
            ep.podcast = QUrl(p.url).host();
        }
        if (e.published > 0 && !isBookFile(e)) {
            ep.dateText = exportLocale().toString(QDateTime::fromMSecsSinceEpoch(e.published * 1000).date(), xr("d MMM yyyy"));
            ep.published = QDateTime::fromMSecsSinceEpoch(e.published * 1000).toUTC().date().toString(QStringLiteral("yyyy-MM-dd"));
        }
        if (e.duration > 0) {
            ep.durationText = exportDurationText(e.duration);
        }
        // Never the media address (a private feed's carries its key) and no link at all for a
        // feed with a login or a personal address
        if (!sharedPrivately(p)) {
            QString link = e.link.trimmed();
            if (link.isEmpty() || UrlMask::looksPrivate(link)) {
                link = p.link.trimmed();
            }
            if (!link.isEmpty() && !UrlMask::looksPrivate(link)) {
                ep.link = link;
            }
        }
        // (478) Folders of the user: nothing made of their paths
        const bool local = LocalFolders::isLocalUrl(p.url);
        ep.feedHash = local ? QString() : SavedText::feedHash(p.url);
        ep.guidHash = local ? QString() : SavedText::guidHash(e.guid);
        ep.mediaHash = local ? QString() : SavedText::mediaHash(e.url);
        ep.favorite = favoriteTimes.contains(id);
        ep.favTime = favoriteTimes.value(id);
        ep.moved = movedIds.contains(id);
        QList<BookmarkRow> rows = bookmarks.value(id);
        std::sort(rows.begin(), rows.end(), [](const BookmarkRow &a, const BookmarkRow &b) {
            return a.position != b.position ? a.position < b.position : a.id < b.id;
        });
        for (int i = 0; i < rows.size(); ++i) {
            SavedText::Bookmark bm;
            bm.seconds = rows.at(i).position;
            bm.name = rows.at(i).title;
            bm.note = rows.at(i).note;
            ep.bookmarks.append(bm);
            ep.bookmarkTime = qMax(ep.bookmarkTime, rows.at(i).created);
        }
        if (quotes && !ep.bookmarks.isEmpty()) {
            addQuotes(id, &ep);
        }
        if (!ep.favorite && ep.bookmarks.isEmpty()) {
            continue;
        }
        byFolder[key].append(entry);
    }

    SavedText::Doc result;
    const int scope = (withFavorites && withBookmarks) ? 2 : (withFavorites ? 0 : 1);
    const QList<Database::SavedFolder> order = m_database->savedFolders(false, scope);
    for (int f = 0; f < order.size(); ++f) {
        const Database::SavedFolder &sf = order.at(f);
        QList<Entry> entries = byFolder.value(sf.key);
        if (entries.isEmpty()) {
            continue;
        }
        if (!light) {
        std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
            const int c = Database::comparePodcastTitles(a.episode.podcast, b.episode.podcast);
            if (c != 0) {
                return c < 0;
            }
            if (a.podcastId != b.podcastId) {
                return a.podcastId < b.podcastId;       // two podcasts of the same title do not mix
            }
            return a.published != b.published ? a.published > b.published : a.id > b.id;
        });
        }
        SavedText::Folder folder;
        folder.name = sf.key.isEmpty() ? xr("No folder") : sf.name;
        folder.kind = sf.key.startsWith(QLatin1String("p:")) ? QStringLiteral("podcast")
                    : sf.key.startsWith(QLatin1String("f:")) ? QStringLiteral("own") : QStringLiteral("none");
        for (int i = 0; i < entries.size(); ++i) {
            folder.episodes.append(entries.at(i).episode);
        }
        result.folders.append(folder);
        if (filtered && folderName) {
            *folderName = folder.name;
        }
    }
    if (doc) {
        *doc = result;
    }
    return result.episodeCount() > 0;
}

void AppCore::readSavedQuotes()
{
    QHash<qint64, QList<int> > seconds;
    const QList<BookmarkRow> all = m_database->bookmarks(0, false);
    for (int i = 0; i < all.size(); ++i) {
        seconds[all.at(i).episodeId].append(int(all.at(i).position));
    }
    m_quotesNumber = m_transcripts->readParagraphs(seconds);
}

// (474) The paragraph of the transcript at each bookmark. Not when the note holds it already, and
// one paragraph only once
void AppCore::addQuotes(qint64 episodeId, SavedText::Episode *episode) const
{
    const TranscriptPtr transcript = m_quotes.contains(episodeId) ? m_quotes.value(episodeId) : m_transcripts->readNow(episodeId);
    if (!transcript || !transcript->timed) {
        return;
    }
    int last = -1;
    for (int i = 0; i < episode->bookmarks.size(); ++i) {
        SavedText::Bookmark &bm = episode->bookmarks[i];
        const int row = Transcript::blockAt(*transcript, TranscriptManager::spokenAt(bm.seconds));
        if (row < 0 || row == last) {
            continue;
        }
        const TranscriptBlock &b = transcript->blocks.at(row);
        if (qint64(bm.seconds) * 1000 > qMax(b.startMs, b.endMs) + 30000) {
            continue;       // long after the last words
        }
        last = row;
        if (SavedText::noteHolds(bm.note, b.text)) {
            continue;
        }
        bm.quote = b.text;
        bm.quoteSpeaker = b.speaker;
        bm.quoteSeconds = int(b.startMs / 1000);
    }
}

QString AppCore::renderSaved(const QString &include, const QString &folderKey, const QString &lang, bool withIds, bool quotes) const
{
    ExportLanguageScope language(this, lang, m_exportLang);
    SavedText::Doc doc;
    QString folderName;
    if (!buildSavedDoc(include, folderKey, &doc, &folderName, false, quotes)) {
        return QString();
    }
    SavedText::Header header;
    header.title = QStringLiteral("Sailcast \u2013 ") + xr("Saved") + (folderName.isEmpty() ? QString() : QStringLiteral(": ") + folderName)
            + QStringLiteral(" \u2013 ") + exportLocale().toString(QDate::currentDate(), xr("d MMM yyyy"));
    QStringList counts;
    counts << xr("%n episodes", "", doc.episodeCount());
    if (include != QLatin1String("bookmarks")) {
        counts << xr("%n favorites", "", doc.favoriteCount());
    }
    if (include != QLatin1String("favorites")) {
        counts << xr("%n bookmarks", "", doc.bookmarkCount());
    }
    header.counts = counts.join(QString::fromUtf8(" \xC2\xB7 "));
    header.appVersion = versionText().section(QLatin1Char(' '), 0, 0);
    header.readMarker = false;      // (462) a reading version without the comment line: it showed in mails
    return SavedText::render(doc, header, withIds);
}

QVariantMap AppCore::exportSavedCounts(const QString &include, const QString &folderKey) const
{
    SavedText::Doc doc;
    buildSavedDoc(include, folderKey, &doc, nullptr, true);
    QVariantMap map;
    map.insert(QStringLiteral("episodes"), doc.episodeCount());
    map.insert(QStringLiteral("favorites"), doc.favoriteCount());
    map.insert(QStringLiteral("bookmarks"), doc.bookmarkCount());
    return map;
}

// Downloads/sailcast-saved[-<folder>]-<date>[-notes].md|.txt, "-2", "-3" ... when it exists and is not replaced
QString AppCore::savedExportPath(const QString &folderKey, bool replace) const
{
    QString name = QStringLiteral("sailcast-saved");
    if (!folderKey.isEmpty()) {
        QString folder = QStringLiteral("no-folder");     // ASCII and the same in every language
        if (folderKey != QLatin1String("none")) {
            folder.clear();
            const QList<Database::SavedFolder> all = m_database->savedFolders(true, 2);
            for (int i = 0; i < all.size(); ++i) {
                if (all.at(i).key == folderKey) {
                    folder = all.at(i).name;
                }
            }
            if (folder.isEmpty()) {
                return QString();
            }
        }
        // Letters and digits of ASCII only: the name does not depend on the language or the script
        QString safe;
        for (int i = 0; i < folder.size() && safe.size() < 40; ++i) {
            const ushort u = folder.at(i).unicode();
            const bool plain = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9');
            if (plain) {
                safe += QChar(u);
            } else if (!safe.isEmpty() && !safe.endsWith(QLatin1Char('-'))) {
                safe += QLatin1Char('-');
            }
        }
        while (safe.endsWith(QLatin1Char('-'))) {
            safe.chop(1);
        }
        name += QLatin1Char('-') + (safe.isEmpty() ? QStringLiteral("folder") : safe);
    }
    name += QLatin1Char('-') + today();
    const QString stem = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + QLatin1Char('/') + name;
    const QString ext = QStringLiteral(".md");
    QDir().mkpath(QFileInfo(stem).path());
    QString path = stem + ext;
    if (replace || !QFileInfo::exists(path)) {
        return path;
    }
    for (int n = 2; n < 1000; ++n) {
        path = stem + QStringLiteral("-%1").arg(n) + ext;
        if (!QFileInfo::exists(path)) {
            return path;
        }
    }
    return path;
}

QVariantMap AppCore::exportSavedFileInfo(const QString &folderKey) const
{
    QVariantMap map;
    const QString path = savedExportPath(folderKey, true);
    if (path.isEmpty()) {
        return map;
    }
    map.insert(QStringLiteral("name"), QFileInfo(path).fileName());
    map.insert(QStringLiteral("exists"), QFileInfo::exists(path));
    map.insert(QStringLiteral("newName"), QFileInfo(savedExportPath(folderKey, false)).fileName());
    return map;
}

static bool writeUtf8File(const QString &path, const QString &text, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    file.write(text.toUtf8());
    if (!file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

QString AppCore::exportSavedToFile(const QString &include, const QString &folderKey, const QString &lang, bool replace, bool quotes)
{
    QString text = renderSaved(include, folderKey, lang, true, quotes);
    m_quotes.clear();
    if (quotes && text.toUtf8().size() > SavedText::MaxFileBytes) {
        // It could not be read back in
        text = renderSaved(include, folderKey, lang, true);
        emitMessage(tr("Saved without the quotes: the file would be too large"));
    }
    if (text.isEmpty()) {
        emitMessage(tr("Nothing saved in this selection"));
        return QString();
    }
    const QString path = savedExportPath(folderKey, replace);
    QString error;
    if (path.isEmpty()) {
        emitMessage(tr("Nothing saved in this selection"));
        return QString();
    }
    if (!writeUtf8File(path, text, &error)) {
        emitMessage(tr("Export failed: %1").arg(error));
        return QString();
    }
    return path;
}

QVariantMap AppCore::exportSavedText(const QString &include, const QString &folderKey, const QString &lang, bool quotes) const
{
    QVariantMap map;
    const QString text = renderSaved(include, folderKey, lang, false, quotes);
    m_quotes.clear();
    if (text.isEmpty()) {
        return map;
    }
    ExportLanguageScope language(this, lang, m_exportLang);
    map.insert(QStringLiteral("subject"), xr("Saved"));
    // Mail and message programs choke on very long texts: above 200 kB only the file
    const bool tooLarge = text.toUtf8().size() > 200 * 1000;
    map.insert(QStringLiteral("tooLarge"), tooLarge);
    map.insert(QStringLiteral("text"), tooLarge ? QString() : text);
    return map;
}

// (461) --- Reading a saved text again: the plan --------------------------------------
// Read only. The preview and the import make the same plan (the import plans again and takes no
// ids from the preview: a feed update may have changed things in between).
//
// Finding the episode: the podcasts with the same feed (hash of the address, also the ones only
// listened to without a subscription; none that are being removed), in them the GUID, then the media
// address, then title and date (+-2 days); only at last the same GUID in another podcast, and then
// only if it is the one hit and title or date fit (GUIDs like "1" exist in many feeds). An episode
// that is not found is skipped; no subscription is made from a file.

namespace {
QString normalizedName(const QString &name)
{
    return name.simplified().normalized(QString::NormalizationForm_C).toCaseFolded();
}

bool dateIsClose(qint64 published, const QDate &wanted)
{
    if (published <= 0 || !wanted.isValid()) {
        return false;
    }
    return qAbs(QDateTime::fromMSecsSinceEpoch(published * 1000).toUTC().date().daysTo(wanted)) <= 2;
}

struct SavedPodcastIndex {
    QList<EpisodeKey> episodes;
    QHash<QString, int> byGuid;
    QHash<QString, int> byMedia;
    QHash<QString, QList<int> > byTitle;
};
}

bool AppCore::planSavedImport(const SavedText::Doc &doc, SavedText::Plan *planOut) const
{
    using namespace SavedText;
    Plan plan;

    const QList<PodcastRow> podcasts = m_database->podcasts(true);
    QHash<QString, QList<PodcastRow> > byFeed;
    QHash<qint64, PodcastRow> podcastById;
    QSet<qint64> locked;
    for (int i = 0; i < podcasts.size(); ++i) {
        const PodcastRow &p = podcasts.at(i);
        podcastById.insert(p.id, p);
        // Not into a podcast whose episodes are being deleted (as mergeDuplicate)
        if ((m_removal.active && m_removal.podcastId == p.id) || m_removalWaiting.contains(int(p.id))) {
            locked.insert(p.id);
            continue;
        }
        const QString h = feedHash(p.url);
        if (!h.isEmpty()) {
            byFeed[h].append(p);
        }
    }
    for (QHash<QString, QList<PodcastRow> >::iterator it = byFeed.begin(); it != byFeed.end(); ++it) {
        std::sort(it.value().begin(), it.value().end(), [](const PodcastRow &a, const PodcastRow &b) { return a.id < b.id; });
    }

    QHash<qint64, SavedPodcastIndex> indexes;
    const auto indexOf = [this, &indexes](qint64 podcastId) -> const SavedPodcastIndex & {
        QHash<qint64, SavedPodcastIndex>::iterator it = indexes.find(podcastId);
        if (it == indexes.end()) {
            SavedPodcastIndex ix;
            ix.episodes = m_database->episodeKeys(podcastId);
            for (int i = 0; i < ix.episodes.size(); ++i) {
                const EpisodeKey &k = ix.episodes.at(i);
                const QString g = guidHash(k.guid);
                if (!g.isEmpty() && !ix.byGuid.contains(g)) {
                    ix.byGuid.insert(g, i);
                }
                const QString m = mediaHash(k.url);
                if (!m.isEmpty() && !ix.byMedia.contains(m)) {
                    ix.byMedia.insert(m, i);
                }
                ix.byTitle[normalizedName(k.title)].append(i);
            }
            it = indexes.insert(podcastId, ix);
        }
        return it.value();
    };
    // All episodes by GUID hash, only made when an episode is not found in its own podcast
    bool globalLoaded = false;
    QHash<QString, QList<EpisodeKey> > globalByGuid;
    QSet<qint64> notUpdated;

    QHash<qint64, QString> claimedBy;       // episode id -> signature of the first block that found it
    const auto findEpisode = [&](const Episode &ep) -> EpisodeKey {
        const QList<PodcastRow> candidates = ep.feedHash.isEmpty() ? QList<PodcastRow>() : byFeed.value(ep.feedHash);
        const QString titleKey = normalizedName(ep.title);
        const QDate wanted = ep.published.isEmpty() ? QDate() : QDate::fromString(ep.published, QStringLiteral("yyyy-MM-dd"));
        for (int i = 0; i < candidates.size() && !ep.guidHash.isEmpty(); ++i) {
            const SavedPodcastIndex &ix = indexOf(candidates.at(i).id);
            const int at = ix.byGuid.value(ep.guidHash, -1);
            if (at >= 0) {
                return ix.episodes.at(at);
            }
        }
        for (int i = 0; i < candidates.size() && !ep.mediaHash.isEmpty(); ++i) {
            const SavedPodcastIndex &ix = indexOf(candidates.at(i).id);
            const int at = ix.byMedia.value(ep.mediaHash, -1);
            if (at >= 0) {
                return ix.episodes.at(at);
            }
        }
        // Title and date: the nearest day; not an episode that another block of the file already found
        // by its GUID or media address (a daily show with the same title)
        const QString signature = ep.guidHash + QLatin1Char('|') + ep.mediaHash;
        EpisodeKey best;
        qint64 bestDistance = 0;
        for (int i = 0; i < candidates.size() && !titleKey.isEmpty(); ++i) {
            const SavedPodcastIndex &ix = indexOf(candidates.at(i).id);
            const QList<int> same = ix.byTitle.value(titleKey);
            for (int j = 0; j < same.size(); ++j) {
                const EpisodeKey &k = ix.episodes.at(same.at(j));
                if (claimedBy.contains(k.id) && claimedBy.value(k.id) != signature) {
                    continue;
                }
                qint64 distance = 0;
                if (wanted.isValid()) {
                    if (!dateIsClose(k.published, wanted)) {
                        continue;
                    }
                    distance = qAbs(QDateTime::fromMSecsSinceEpoch(k.published * 1000).toUTC().date().daysTo(wanted));
                } else if (same.size() != 1) {
                    continue;           // without a date in the file only a title that is there once counts
                }
                if (!best.id || distance < bestDistance) {
                    best = k;
                    bestDistance = distance;
                }
            }
        }
        if (best.id) {
            return best;
        }
        for (int i = 0; i < candidates.size(); ++i) {
            if (indexOf(candidates.at(i).id).episodes.isEmpty()) {
                notUpdated.insert(candidates.at(i).id);
            }
        }
        if (!ep.guidHash.isEmpty()) {
            if (!globalLoaded) {
                globalLoaded = true;
                const QList<EpisodeKey> all = m_database->episodeKeys(0);
                for (int i = 0; i < all.size(); ++i) {
                    if (!locked.contains(all.at(i).podcastId)) {
                        const QString g = guidHash(all.at(i).guid);
                        if (!g.isEmpty()) {
                            globalByGuid[g].append(all.at(i));
                        }
                    }
                }
            }
            const QList<EpisodeKey> hits = globalByGuid.value(ep.guidHash);
            if (hits.size() == 1 && (normalizedName(hits.at(0).title) == titleKey || dateIsClose(hits.at(0).published, wanted))) {
                return hits.at(0);
            }
        }
        return EpisodeKey();
    };

    // The folders of this phone by name
    QHash<QString, QString> podcastFolders, ownFolders;
    const QList<Database::SavedFolder> existing = m_database->savedFolders(true, 2);
    for (int i = 0; i < existing.size(); ++i) {
        const QString n = normalizedName(existing.at(i).name);
        if (existing.at(i).key.isEmpty() || n.isEmpty()) {
            continue;
        }
        QHash<QString, QString> &target = existing.at(i).own ? ownFolders : podcastFolders;
        if (!target.contains(n)) {
            target.insert(n, existing.at(i).key);
        }
    }
    QHash<QString, int> newFolderIndex;

    struct State {
        int action;
        QHash<int, BookmarkRow> existing;    // by position
        QHash<int, int> planned;             // position -> index in the bookmarks of the action
        bool favorite;
    };
    QHash<qint64, State> states;
    // Read once (one query each, not three per episode)
    const QHash<qint64, qint64> favoriteTimes = m_database->favoriteTimes();
    const QHash<qint64, QList<BookmarkRow> > allBookmarks = m_database->bookmarksByEpisode();
    const QSet<qint64> overriddenIds = m_database->savedFolderOverriddenIds();
    QSet<qint64> favoriteIds;
    for (QHash<qint64, qint64>::const_iterator it = favoriteTimes.constBegin(); it != favoriteTimes.constEnd(); ++it) {
        favoriteIds.insert(it.key());
    }

    for (int f = 0; f < doc.folders.size(); ++f) {
        const Folder &folder = doc.folders.at(f);
        for (int e = 0; e < folder.episodes.size(); ++e) {
            const Episode &ep = folder.episodes.at(e);
            ++plan.found;
            const EpisodeKey key = findEpisode(ep);
            if (!key.id) {
                ++plan.notOnPhone;
                if (plan.missingTitles.size() < 50) {
                    plan.missingTitles.append(ep.title);
                }
                continue;
            }
            if (!claimedBy.contains(key.id)) {
                claimedBy.insert(key.id, ep.guidHash + QLatin1Char('|') + ep.mediaHash);
            }
            const bool first = !states.contains(key.id);
            if (first) {
                State st;
                st.action = plan.episodes.size();
                st.favorite = favoriteIds.contains(key.id);
                const QList<BookmarkRow> rows = allBookmarks.value(key.id);
                for (int i = 0; i < rows.size(); ++i) {
                    if (!st.existing.contains(rows.at(i).position)) {
                        st.existing.insert(rows.at(i).position, rows.at(i));
                    }
                }
                states.insert(key.id, st);
                PlanEpisode pe;
                pe.episodeId = key.id;
                pe.podcastId = key.podcastId;
                plan.episodes.append(pe);
            }
            State &st = states[key.id];
            PlanEpisode &pe = plan.episodes[st.action];

            if (ep.favorite && !st.favorite && !pe.setFavorite) {
                pe.setFavorite = true;
                pe.favTime = ep.favTime;
                ++plan.favoritesNew;
            }
            for (int b = 0; b < ep.bookmarks.size(); ++b) {
                const Bookmark &bm = ep.bookmarks.at(b);
                const BookmarkRow old = st.existing.value(bm.seconds);
                const int seen = st.planned.value(bm.seconds, -2);       // -2 not yet, -1 nothing to do, else its index
                if (seen != -2) {
                    // Twice in the file (two exports one after the other): the fuller one wins
                    ++plan.bookmarksDuplicate;
                    if (old.id && seen == -1) {
                        if ((old.title.isEmpty() && !bm.name.isEmpty()) || (old.note.isEmpty() && !bm.note.isEmpty())) {
                            PlanBookmark later;
                            later.seconds = bm.seconds;
                            later.existingId = old.id;
                            later.fillName = old.title.isEmpty() && !bm.name.isEmpty();
                            later.fillNote = old.note.isEmpty() && !bm.note.isEmpty();
                            later.name = later.fillName ? bm.name : QString();
                            later.note = later.fillNote ? bm.note : QString();
                            ++plan.bookmarksCompleted;
                            st.planned.insert(bm.seconds, pe.bookmarks.size());
                            pe.bookmarks.append(later);
                        }
                    } else if (seen >= 0) {
                        PlanBookmark &pb = pe.bookmarks[seen];
                        if (pb.name.isEmpty() && !bm.name.isEmpty() && (!old.id || old.title.isEmpty())) {
                            pb.name = bm.name;
                            pb.fillName = old.id != 0;
                        }
                        if (pb.note.isEmpty() && !bm.note.isEmpty() && (!old.id || old.note.isEmpty())) {
                            pb.note = bm.note;
                            pb.fillNote = old.id != 0;
                        }
                    }
                    continue;
                }
                PlanBookmark pb;
                pb.seconds = bm.seconds;
                if (old.id) {
                    ++plan.bookmarksExisting;
                    pb.existingId = old.id;
                    pb.fillName = old.title.isEmpty() && !bm.name.isEmpty();
                    pb.fillNote = old.note.isEmpty() && !bm.note.isEmpty();
                    if (!pb.fillName && !pb.fillNote) {
                        st.planned.insert(bm.seconds, -1);          // seen, nothing to do
                        continue;
                    }
                    ++plan.bookmarksCompleted;
                    pb.name = pb.fillName ? bm.name : QString();
                    pb.note = pb.fillNote ? bm.note : QString();
                } else {
                    pb.name = bm.name;
                    pb.note = bm.note;
                    pb.created = ep.bookmarkTime;
                    ++plan.bookmarksNew;
                }
                st.planned.insert(bm.seconds, pe.bookmarks.size());
                pe.bookmarks.append(pb);
            }

            // The folder: only an episode moved by hand (mv=1), only the first time it is seen,
            // and only if this phone has no choice of its own for it
            if (!first || !ep.moved || (!ep.favorite && ep.bookmarks.isEmpty())) {
                continue;
            }
            const QString name = folder.name.trimmed().normalized(QString::NormalizationForm_C);
            const QString n = normalizedName(name);
            const bool isOwn = folder.kind == QLatin1String("own");
            if (folder.kind == QLatin1String("none")) {
                continue;               // "no folder" is not a mark that can be set by hand
            }
            if (n.isEmpty() || (!isOwn && folder.kind != QLatin1String("podcast"))) {
                ++plan.foldersIgnored;
                continue;
            }
            const qint64 defaultFolder = podcastById.value(key.podcastId).folderId;
            const QString defaultKey = defaultFolder > 0 ? QStringLiteral("p:") + QString::number(defaultFolder) : QString();
            const QString podcastKey = podcastFolders.value(n);
            const QString ownKey = ownFolders.value(n);
            // A folder that exists here: by kind first, then the other kind (a folder of the Podcasts page is never made)
            const QString existingKey = isOwn ? (!ownKey.isEmpty() ? ownKey : podcastKey)
                                              : (!podcastKey.isEmpty() ? podcastKey : ownKey);
            if (overriddenIds.contains(key.id)) {
                // The choice of this phone stays; only a different wish is counted
                if (existingKey.isEmpty() || existingKey != m_database->savedFolderKey(key.id)) {
                    ++plan.keepFolder;
                }
                continue;
            }
            if (!existingKey.isEmpty()) {
                if (existingKey != defaultKey) {        // the folder of its podcast needs no mark
                    pe.move = PlanEpisode::MoveToKey;
                    pe.key = existingKey;
                }
            } else if (!isOwn) {
                ++plan.foldersIgnored;
            } else if (newFolderIndex.contains(n)) {
                pe.move = PlanEpisode::MoveToNewFolder;
                pe.newFolder = newFolderIndex.value(n);
            } else if (plan.newFolders.size() >= MaxNewFolders || m_database->favoriteFolderNameProblem(name) != 0) {
                ++plan.foldersIgnored;
            } else {
                newFolderIndex.insert(n, plan.newFolders.size());
                pe.move = PlanEpisode::MoveToNewFolder;
                pe.newFolder = plan.newFolders.size();
                plan.newFolders.append(name);
            }
        }
    }
    plan.matched = plan.episodes.size();
    plan.notUpdatedPodcasts = notUpdated.size();
    // Entries that only stand for an episode of the file but change nothing are dropped
    QList<PlanEpisode> kept;
    for (int i = 0; i < plan.episodes.size(); ++i) {
        const PlanEpisode &pe = plan.episodes.at(i);
        if (pe.setFavorite || !pe.bookmarks.isEmpty() || pe.move != PlanEpisode::NoMove) {
            kept.append(pe);
        }
    }
    plan.episodes = kept;
    if (planOut) {
        *planOut = plan;
    }
    return true;
}

bool AppCore::loadSavedFile(const QString &path, SavedText::Doc *docOut, SavedText::ParseStats *statsOut, QVariantMap *mapOut) const
{
    QVariantMap &map = *mapOut;
    const QFileInfo info(path);
    map.insert(QStringLiteral("name"), info.fileName());
    map.insert(QStringLiteral("ok"), false);
    // (442) Sailjail hides the other folders completely: "not found" there is "not allowed"
    QFile file(path);
    const QString home = QDir::homePath() + QLatin1Char('/');
    const bool readablePlace = path.startsWith(home + QLatin1String("Downloads/"))
            || path.startsWith(home + QLatin1String("Music/"))
            || path.startsWith(home + QLatin1String("Videos/"))
            || path.startsWith(QLatin1String("/run/media/")) || path.startsWith(QLatin1String("/media/"));
    if (!info.isFile() && readablePlace) {
        map.insert(QStringLiteral("code"), QStringLiteral("notFound"));
        map.insert(QStringLiteral("error"), tr("File not found: %1").arg(path));
        return false;
    }
    if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
        map.insert(QStringLiteral("code"), QStringLiteral("sailjail"));
        map.insert(QStringLiteral("error"), tr("Sailcast may only read files in Downloads, Music, Videos and on the memory card. Move the file to Downloads and open it again."));
        return false;
    }
    if (info.size() > SavedText::MaxFileBytes) {
        map.insert(QStringLiteral("code"), QStringLiteral("tooLarge"));
        map.insert(QStringLiteral("error"), tr("The file is too large"));
        return false;
    }
    const QByteArray bytes = file.readAll();
    file.close();
    SavedText::Doc &doc = *docOut;
    SavedText::ParseStats &stats = *statsOut;
    if (!SavedText::parseBytes(bytes, &doc, &stats)) {
        QString code;
        QString text;
        switch (stats.error) {
        case SavedText::TooLarge:
            code = QStringLiteral("tooLarge");
            text = tr("The file is too large");
            break;
        case SavedText::NotText:
            code = QStringLiteral("notText");
            text = tr("This is not a text file in UTF-8");
            break;
        case SavedText::NewerVersion:
            code = QStringLiteral("newer");
            text = tr("This file was made by a newer version of Sailcast");
            break;
        case SavedText::ReadOnlyCopy:
            code = QStringLiteral("readOnly");
            text = tr("This file is for reading only. To import, use a file made with Save to Downloads folder.");
            break;
        default:
            code = QStringLiteral("notSailcast");
            text = tr("This is not a Sailcast file");
            break;
        }
        map.insert(QStringLiteral("code"), code);
        map.insert(QStringLiteral("error"), text);
        return false;
    }
    return true;
}

QVariantMap AppCore::importSavedPreview(const QString &path) const
{
    QVariantMap map;
    SavedText::Doc doc;
    SavedText::ParseStats stats;
    if (!loadSavedFile(path, &doc, &stats, &map)) {
        return map;
    }
    SavedText::Plan plan;
    planSavedImport(doc, &plan);
    map.insert(QStringLiteral("ok"), true);
    map.insert(QStringLiteral("code"), QString());
    map.insert(QStringLiteral("found"), plan.found);
    map.insert(QStringLiteral("matched"), plan.matched);
    map.insert(QStringLiteral("notOnPhone"), plan.notOnPhone);
    map.insert(QStringLiteral("missingTitles"), plan.missingTitles);
    map.insert(QStringLiteral("notUpdatedPodcasts"), plan.notUpdatedPodcasts);
    map.insert(QStringLiteral("favoritesNew"), plan.favoritesNew);
    map.insert(QStringLiteral("bookmarksNew"), plan.bookmarksNew);
    map.insert(QStringLiteral("bookmarksExisting"), plan.bookmarksExisting);
    map.insert(QStringLiteral("bookmarksCompleted"), plan.bookmarksCompleted);
    map.insert(QStringLiteral("newFolders"), plan.newFolders);
    map.insert(QStringLiteral("keepFolder"), plan.keepFolder);
    map.insert(QStringLiteral("foldersIgnored"), plan.foldersIgnored);
    map.insert(QStringLiteral("bookmarksDuplicate"), plan.bookmarksDuplicate);
    map.insert(QStringLiteral("notRead"), stats.notRead);
    map.insert(QStringLiteral("skippedBlocks"), stats.skippedBlocks);
    int moves = 0;
    for (int i = 0; i < plan.episodes.size(); ++i) {
        if (plan.episodes.at(i).move != SavedText::PlanEpisode::NoMove) {
            ++moves;
        }
    }
    map.insert(QStringLiteral("folderMoves"), moves);
    map.insert(QStringLiteral("changes"), plan.changesAnything());
    return map;
}

// (461) Carries a plan out: one transaction on the GUI connection, every return value checked, rollback
// on the first error (nothing is half done). Signals only after the commit.
bool AppCore::applySavedPlan(const SavedText::Plan &plan, QVariantMap *result)
{
    using namespace SavedText;
    QVariantMap &map = *result;
    int favorites = 0, bookmarks = 0, completed = 0, moved = 0;
    QList<qint64> newFolderIds;
    QString problem;
    bool begun = false;
    const auto failWith = [&](const QString &what) {
        problem = what;
        if (begun) {
            m_database->rollbackBatch();
        }
        map.insert(QStringLiteral("ok"), false);
        map.insert(QStringLiteral("code"), QStringLiteral("failed"));
        map.insert(QStringLiteral("error"), tr("Import failed: %1").arg(m_database->lastError().isEmpty() ? what : m_database->lastError()));
        return false;
    };
    if (!m_database->beginBatch()) {
        return failWith(QStringLiteral("begin"));
    }
    begun = true;
    for (int i = 0; i < plan.newFolders.size(); ++i) {
        const qint64 id = m_database->createFavoriteFolder(plan.newFolders.at(i));
        if (id <= 0) {
            return failWith(QStringLiteral("folder"));
        }
        newFolderIds.append(id);
    }
    for (int i = 0; i < plan.episodes.size(); ++i) {
        const PlanEpisode &pe = plan.episodes.at(i);
        if (pe.setFavorite) {
            if (m_database->setFavorite(pe.episodeId, true, pe.favTime)) {
                ++favorites;
            } else if (!m_database->isFavorite(pe.episodeId)) {
                return failWith(QStringLiteral("favorite"));
            }
        }
        for (int b = 0; b < pe.bookmarks.size(); ++b) {
            const PlanBookmark &pb = pe.bookmarks.at(b);
            qint64 id = pb.existingId;
            if (!id) {
                id = m_database->addBookmark(pe.episodeId, pb.seconds, pb.created);
                if (id <= 0) {
                    return failWith(QStringLiteral("bookmark"));
                }
                ++bookmarks;
            } else {
                ++completed;
            }
            if ((!pb.existingId || pb.fillName) && !pb.name.isEmpty() && !m_database->setBookmarkTitle(id, pb.name)) {
                return failWith(QStringLiteral("bookmark name"));
            }
            if ((!pb.existingId || pb.fillNote) && !pb.note.isEmpty() && !m_database->setBookmarkNote(id, pb.note)) {
                return failWith(QStringLiteral("bookmark note"));
            }
        }
        if (pe.move != PlanEpisode::NoMove) {
            QString key = pe.key;
            if (pe.move == PlanEpisode::MoveToNewFolder) {
                if (pe.newFolder < 0 || pe.newFolder >= newFolderIds.size()) {
                    return failWith(QStringLiteral("folder"));
                }
                key = QStringLiteral("f:") + QString::number(newFolderIds.at(pe.newFolder));
            }
            if (!m_database->moveSaved(pe.episodeId, key)) {
                return failWith(QStringLiteral("move"));
            }
            ++moved;
        }
    }
    if (!m_database->commitBatch()) {
        m_database->rollbackBatch();
        map.insert(QStringLiteral("ok"), false);
        map.insert(QStringLiteral("code"), QStringLiteral("failed"));
        map.insert(QStringLiteral("error"), tr("Import failed: %1").arg(m_database->lastError()));
        return false;
    }
    map.insert(QStringLiteral("favorites"), favorites);
    map.insert(QStringLiteral("bookmarks"), bookmarks);
    map.insert(QStringLiteral("completed"), completed);
    map.insert(QStringLiteral("foldersMade"), newFolderIds.size());
    map.insert(QStringLiteral("moved"), moved);

    // After the commit: archives of podcasts with bookmarks (once per podcast), then the lists
    QSet<qint64> podcastsDone;
    for (int i = 0; i < plan.episodes.size(); ++i) {
        const PlanEpisode &pe = plan.episodes.at(i);
        if (!pe.bookmarks.isEmpty() && pe.podcastId > 0 && !podcastsDone.contains(pe.podcastId)) {
            podcastsDone.insert(pe.podcastId);
            if (!m_database->podcast(pe.podcastId).archiveFolder.isEmpty()) {
                m_metadataDirty.insert(pe.podcastId);
                m_metadataTimer->start();
            }
        }
    }
    if (favorites > 0) {
        emit favoritesChanged(0);
    }
    if (bookmarks > 0 || completed > 0) {
        emit bookmarksChanged(0);
    }
    if (!newFolderIds.isEmpty() || moved > 0) {
        emit savedFoldersChanged();
    }
    emit dataChanged();
    return true;
}

QVariantMap AppCore::importSavedFile(const QString &path)
{
    QVariantMap map;
    SavedText::Doc doc;
    SavedText::ParseStats stats;
    if (!loadSavedFile(path, &doc, &stats, &map)) {
        return map;
    }
    SavedText::Plan plan;
    planSavedImport(doc, &plan);
    map.insert(QStringLiteral("ok"), true);
    map.insert(QStringLiteral("code"), QString());
    map.insert(QStringLiteral("notOnPhone"), plan.notOnPhone);
    map.insert(QStringLiteral("keepFolder"), plan.keepFolder);
    map.insert(QStringLiteral("foldersIgnored"), plan.foldersIgnored);
    map.insert(QStringLiteral("bookmarksDuplicate"), plan.bookmarksDuplicate);
    map.insert(QStringLiteral("changes"), plan.changesAnything());
    map.insert(QStringLiteral("favorites"), 0);
    map.insert(QStringLiteral("bookmarks"), 0);
    map.insert(QStringLiteral("completed"), 0);
    map.insert(QStringLiteral("foldersMade"), 0);
    map.insert(QStringLiteral("moved"), 0);
    if (plan.changesAnything()) {
        applySavedPlan(plan, &map);
    }
    return map;
}

// (236) A short piece of the description around the first hit, cut at
// word boundaries, with "…" where it was cut
static QString excerptAround(const QString &text, const QString &needle)
{
    const QString plain = text.simplified();
    const int at = plain.indexOf(needle, 0, Qt::CaseInsensitive);
    if (at < 0) {
        return plain.left(120);
    }
    const int before = 50;
    const int after = 80;
    int start = qMax(0, at - before);
    int end = qMin(plain.length(), at + needle.length() + after);
    if (start > 0) {
        const int space = plain.indexOf(QLatin1Char(' '), start);
        if (space >= 0 && space < at) {
            start = space + 1;
        }
    }
    if (end < plain.length()) {
        const int space = plain.lastIndexOf(QLatin1Char(' '), end);
        if (space > at + needle.length()) {
            end = space;
        }
    }
    return (start > 0 ? QStringLiteral("… ") : QString()) + plain.mid(start, end - start)
            + (end < plain.length() ? QStringLiteral(" …") : QString());
}

QVariantMap AppCore::searchLocal(const QString &term, bool inDescriptions) const
{
    QVariantMap result;
    const QString needle = term.trimmed();
    if (needle.length() < 2) {
        return result;
    }
    // Podcasts: title or author (QString: umlauts compared correctly)
    QVariantList podcasts;
    const QList<PodcastRow> rows = m_database->podcasts();
    for (int i = 0; i < rows.size() && podcasts.size() < 5; ++i) {
        const PodcastRow &p = rows.at(i);
        // (348) Loosely: "Sud Stream" finds "Sudstream"
        // (353) Every word in one of the fields, umlauts as ae/oe/ue/ss
        if (Database::matchesSearch(QStringList { p.title, p.author, p.feedTitle }, needle)) {
            QVariantMap map;
            map.insert(QStringLiteral("podcastId"), int(p.id));
            map.insert(QStringLiteral("title"), p.title);
            map.insert(QStringLiteral("author"), p.author);
            map.insert(QStringLiteral("coverUrl"), p.coverUrl);
            map.insert(QStringLiteral("unplayed"), p.unplayedCount);    // (348) podcast menu
            podcasts.append(map);
        }
    }
    result.insert(QStringLiteral("podcasts"), podcasts);

    // Episodes: titles over all podcasts
    QVariantList episodes;
    // (353) Word by word over the title and the podcast name ("ct4004 iphone")
    const QList<EpisodeRow> found = m_database->searchEpisodes(needle, 20);
    for (int i = 0; i < found.size(); ++i) {
        const EpisodeRow &e = found.at(i);
        QVariantMap map;
        map.insert(QStringLiteral("episodeId"), int(e.id));
        map.insert(QStringLiteral("title"), e.title);
        map.insert(QStringLiteral("podcastTitle"), e.podcastTitle);
        map.insert(QStringLiteral("imageUrl"), e.displayImageUrl);
        map.insert(QStringLiteral("published"), isBookFile(e) ? 0.0 : double(e.published) * 1000.0);
        map.insert(QStringLiteral("duration"), e.duration);
        map.insert(QStringLiteral("played"), e.played);
        map.insert(QStringLiteral("position"), e.position);
        episodes.append(map);
    }
    result.insert(QStringLiteral("episodes"), episodes);

    // (236) Episodes found only in their description, with an excerpt
    if (inDescriptions) {
        QVariantList described;
        const QList<QPair<EpisodeRow, QString>> hits = m_database->searchDescriptions(needle, 20);
        // (348) Found loosely in the title already: not again under "In descriptions"
        QSet<qint64> inTitle;
        for (int i = 0; i < found.size(); ++i) {
            inTitle.insert(found.at(i).id);
        }
        for (int i = 0; i < hits.size(); ++i) {
            const EpisodeRow &e = hits.at(i).first;
            if (inTitle.contains(e.id)) {
                continue;
            }
            QVariantMap map;
            map.insert(QStringLiteral("episodeId"), int(e.id));
            map.insert(QStringLiteral("title"), e.title);
            map.insert(QStringLiteral("podcastTitle"), e.podcastTitle);
            map.insert(QStringLiteral("imageUrl"), e.displayImageUrl);
            map.insert(QStringLiteral("published"), isBookFile(e) ? 0.0 : double(e.published) * 1000.0);
            map.insert(QStringLiteral("duration"), e.duration);
            map.insert(QStringLiteral("played"), e.played);
            map.insert(QStringLiteral("position"), e.position);
            map.insert(QStringLiteral("excerpt"), excerptAround(hits.at(i).second, needle));
            described.append(map);
        }
        result.insert(QStringLiteral("described"), described);
    }

    // Bookmarks: name, note or episode title
    QVariantList bookmarks;
    const QVariantList all = bookmarkMaps(0, true);    // (412) the search reads the whole notes
    for (int i = 0; i < all.size() && bookmarks.size() < 5; ++i) {
        const QVariantMap b = all.at(i).toMap();
        if (Database::matchesSearch(QStringList { b.value(QStringLiteral("title")).toString(),
                                                  b.value(QStringLiteral("note")).toString(),
                                                  b.value(QStringLiteral("episodeTitle")).toString(),
                                                  b.value(QStringLiteral("podcastTitle")).toString() }, needle)) {
            bookmarks.append(b);
        }
    }
    result.insert(QStringLiteral("bookmarks"), bookmarks);
    return result;
}

int AppCore::addBookmark(int episodeId, int seconds)
{
    const qint64 id = m_database->addBookmark(episodeId, seconds);
    if (id > 0) {
        bookmarkArchiveChanged(episodeId);
        emit bookmarksChanged(episodeId);
        emit episodeChanged(episodeId);     // star in the lists
    }
    return int(id);
}

void AppCore::editBookmark(int bookmarkId, const QString &title, const QString &note)
{
    m_database->setBookmarkTitle(bookmarkId, title);
    setBookmarkNote(bookmarkId, note);
}

void AppCore::setBookmarkNote(int bookmarkId, const QString &note)
{
    m_database->setBookmarkNote(bookmarkId, note);
    const QList<BookmarkRow> all = m_database->bookmarks(0);    // (412) preview is enough here
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).id == bookmarkId) {
            bookmarkArchiveChanged(all.at(i).episodeId);
        }
    }
    emit bookmarksChanged(0);
}

void AppCore::removeBookmark(int bookmarkId)
{
    const qint64 episodeId = m_database->removeBookmark(bookmarkId);
    bookmarkArchiveChanged(episodeId);
    emit bookmarksChanged(int(episodeId));
    if (episodeId > 0) {
        emit episodeChanged(int(episodeId));
    }
}

int AppCore::removeBookmarks(const QVariantList &bookmarkIds)
{
    if (m_restoring) {
        return 0;
    }
    int removed = 0;
    QSet<qint64> episodes;
    const bool batch = m_database->beginBatch();
    for (const QVariant &v : bookmarkIds) {
        const qint64 episodeId = m_database->removeBookmark(v.toInt());
        if (episodeId > 0) {
            episodes.insert(episodeId);
            ++removed;
        }
    }
    if (batch && !m_database->commitBatch()) {
        qWarning("Delete bookmarks: %s", qPrintable(m_database->lastError()));
        m_database->rollbackBatch();
        return 0;
    }
    if (removed == 0) {
        return 0;
    }
    for (qint64 episodeId : episodes) {
        bookmarkArchiveChanged(episodeId);
    }
    emit bookmarksChanged(0);
    for (qint64 episodeId : episodes) {
        emit episodeChanged(int(episodeId));
    }
    return removed;
}

QVariantList AppCore::bookmarkIdsOfEpisode(int episodeId) const
{
    QVariantList ids;
    if (episodeId > 0) {
        const QList<BookmarkRow> rows = m_database->bookmarks(episodeId, false);
        for (const BookmarkRow &b : rows) {
            ids.append(int(b.id));
        }
    }
    return ids;
}

QVariantList AppCore::bookmarkIdsOfPodcast(int podcastId) const
{
    QVariantList ids;
    const QList<BookmarkRow> rows = m_database->bookmarks(0, false);
    for (const BookmarkRow &b : rows) {
        if (b.podcastId == podcastId) {
            ids.append(int(b.id));
        }
    }
    return ids;
}

int AppCore::bookmarkCount() const
{
    return m_database->bookmarkCount();
}

// --- Favorites (445) ---------------------------------------------------------

bool AppCore::isFavorite(int episodeId) const
{
    return episodeId > 0 && m_database->isFavorite(episodeId);
}

void AppCore::setFavorite(int episodeId, bool on)
{
    if (episodeId <= 0) {
        return;
    }
    if (m_database->setFavorite(episodeId, on)) {
        emit favoritesChanged(episodeId);
        emit episodeChanged(episodeId);     // the heart in the lists, the line "not deleted automatically"
    }
}

int AppCore::removeFavorites(const QVariantList &episodeIds)
{
    if (m_restoring) {
        return 0;
    }
    QList<int> ids;
    const bool batch = m_database->beginBatch();
    for (const QVariant &v : episodeIds) {
        const int id = v.toInt();
        if (id > 0 && m_database->setFavorite(id, false)) {
            ids.append(id);
        }
    }
    if (batch && !m_database->commitBatch()) {
        qWarning("Remove favorites: %s", qPrintable(m_database->lastError()));
        m_database->rollbackBatch();
        return 0;
    }
    if (ids.isEmpty()) {
        return 0;
    }
    emit favoritesChanged(0);
    for (int id : ids) {
        emit episodeChanged(id);
    }
    return ids.size();
}

int AppCore::moveSavedSeveral(const QVariantList &episodeIds, const QString &key)
{
    if (m_restoring) {
        return 0;
    }
    int moved = 0;
    const bool batch = m_database->beginBatch();
    for (const QVariant &v : episodeIds) {
        if (m_database->moveSaved(v.toInt(), key)) {
            ++moved;
        }
    }
    if (batch && !m_database->commitBatch()) {
        qWarning("Move to folder: %s", qPrintable(m_database->lastError()));
        m_database->rollbackBatch();
        return 0;
    }
    if (moved > 0) {
        emit favoritesChanged(0);
        emit savedFoldersChanged();
    }
    return moved;
}

QVariantList AppCore::savedFolders(bool all, int scope) const
{
    QVariantList list;
    const QList<Database::SavedFolder> rows = m_database->savedFolders(all, scope);
    for (const Database::SavedFolder &f : rows) {
        QVariantMap map;
        map.insert(QStringLiteral("key"), f.key);
        map.insert(QStringLiteral("name"), f.name);
        map.insert(QStringLiteral("own"), f.own);
        map.insert(QStringLiteral("count"), f.count);
        list.append(map);
    }
    return list;
}

QString AppCore::savedFolderKey(int episodeId) const
{
    return m_database->savedFolderKey(episodeId);
}

bool AppCore::savedFolderOverridden(int episodeId) const
{
    return m_database->savedFolderOverridden(episodeId);
}

bool AppCore::moveSaved(int episodeId, const QString &key)
{
    if (!m_database->moveSaved(episodeId, key)) {
        return false;
    }
    emit favoritesChanged(episodeId);
    emit savedFoldersChanged();
    return true;
}

// The episodes of a folder of the Saved page, in the order of the list (favorites: latest mark
// first; bookmarks: newest bookmark first)
QList<qint64> AppCore::savedEpisodesIn(const QString &key, int scope) const
{
    const QString want = key == QLatin1String("none") ? QString() : key;
    const QHash<qint64, QString> keys = m_database->savedFolderKeys();
    QList<qint64> ids;
    if (scope == 1) {
        QSet<qint64> seen;
        const QList<BookmarkRow> rows = m_database->bookmarks(0, false);
        QList<BookmarkRow> byNewest = rows;
        std::sort(byNewest.begin(), byNewest.end(), [](const BookmarkRow &a, const BookmarkRow &b) {
            return a.created != b.created ? a.created > b.created : a.id > b.id;
        });
        for (const BookmarkRow &b : byNewest) {
            if (!seen.contains(b.episodeId)) {
                seen.insert(b.episodeId);
                if (key.isEmpty() || keys.value(b.episodeId) == want) {
                    ids.append(b.episodeId);
                }
            }
        }
    } else {
        const QList<qint64> favorites = m_database->favoriteIds();
        for (qint64 id : favorites) {
            if (key.isEmpty() || keys.value(id) == want) {
                ids.append(id);
            }
        }
    }
    return ids;
}

int AppCore::folderNotQueued(const QString &key, int scope) const
{
    int n = 0;
    const QList<qint64> ids = savedEpisodesIn(key, scope);
    for (qint64 id : ids) {
        if (!isQueued(int(id))) {
            ++n;
        }
    }
    return n;
}

int AppCore::queueAddFolder(const QString &key, int scope)
{
    int n = 0;
    const QList<qint64> ids = savedEpisodesIn(key, scope);
    for (qint64 id : ids) {
        if (!isQueued(int(id))) {
            queueAddPlaced(int(id), false);
            ++n;
        }
    }
    return n;
}

int AppCore::favoriteFolderNameProblem(const QString &name, int exceptOwnId) const
{
    return m_database->favoriteFolderNameProblem(name, exceptOwnId);
}

int AppCore::createFavoriteFolder(const QString &name)
{
    const qint64 id = m_database->createFavoriteFolder(name);
    if (id > 0) {
        emit favoritesChanged(0);
        emit savedFoldersChanged();
    }
    return int(id);
}

bool AppCore::renameFavoriteFolder(int id, const QString &name)
{
    if (!m_database->renameFavoriteFolder(id, name)) {
        return false;
    }
    emit favoritesChanged(0);
    emit savedFoldersChanged();
    return true;
}

void AppCore::moveFavoriteFolder(int id, int step)
{
    if (m_database->moveFavoriteFolder(id, step)) {
        emit favoritesChanged(0);
        emit savedFoldersChanged();
    }
}

void AppCore::deleteFavoriteFolder(int id)
{
    if (m_database->deleteFavoriteFolder(id)) {
        emit favoritesChanged(0);
        emit savedFoldersChanged();
    }
}

int AppCore::favoriteCount() const
{
    return m_database->favoriteCount();
}

int AppCore::favoriteCountOf(int podcastId) const
{
    int n = 0;
    const QList<qint64> ids = m_database->favoriteIds();
    for (int i = 0; i < ids.size(); ++i) {
        if (m_database->episode(ids.at(i)).podcastId == podcastId) {
            ++n;
        }
    }
    return n;
}

int AppCore::bookmarkCountOf(int podcastId) const
{
    return m_database->bookmarkCountOf(podcastId);
}

int AppCore::favoritesNotQueued() const
{
    int n = 0;
    const QList<qint64> ids = m_database->favoriteIds();
    for (int i = 0; i < ids.size(); ++i) {
        if (!isQueued(int(ids.at(i)))) {
            ++n;
        }
    }
    return n;
}

int AppCore::queueAddFavorites()
{
    int n = 0;
    const QList<qint64> ids = m_database->favoriteIds();
    for (int i = 0; i < ids.size(); ++i) {
        if (!isQueued(int(ids.at(i)))) {
            queueAddPlaced(int(ids.at(i)), false);
            ++n;
        }
    }
    return n;
}

// episodes.json of an archived podcast holds its bookmarks (49): written
// again after a while, like after listening
void AppCore::bookmarkArchiveChanged(qint64 episodeId)
{
    const qint64 podcastId = m_database->episode(episodeId).podcastId;
    if (podcastId > 0 && !m_database->podcast(podcastId).archiveFolder.isEmpty()) {
        m_metadataDirty.insert(podcastId);
        m_metadataTimer->start();
    }
}

void AppCore::markPodcastSeen(int podcastId)
{
    if (!m_database->podcast(podcastId).freshEpisodes) {
        return;
    }
    m_database->setSetting(QStringLiteral("podcast.%1.seenAt").arg(podcastId),
                           QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
    emit dataChanged();
}

// --- gpodder.net devices (51) ---------------------------------------------------

void AppCore::listDevices(const QString &server, const QString &user, const QString &password)
{
    m_devices->setAccount(server, user, password);
    m_devices->list();
}

void AppCore::chooseDevice(const QString &deviceId, bool existing)
{
    const QString id = deviceId.trimmed();
    if (id.isEmpty()) {
        return;
    }
    if (m_database->setting(QStringLiteral("sync.device")) != id) {
        // Another device has other subscriptions: start over with a first
        // sync (union, nothing is lost on either side)
        m_database->resetSyncState();
    }
    m_database->setSetting(QStringLiteral("sync.device"), id);
    m_database->setSetting(QStringLiteral("sync.deviceExisting"), existing ? QStringLiteral("1") : QStringLiteral("0"));
    emit settingsChanged();
}

void AppCore::synchronizeDevices(const QStringList &deviceIds, const QString &newDevice,
                                 const QStringList &stopIds)
{
    m_devices->synchronize(deviceIds, newDevice.trimmed(), stopIds);
}

QStringList AppCore::coverUrls() const
{
    QStringList urls;
    const QList<PodcastRow> rows = m_database->podcasts();
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows.at(i).coverUrl.isEmpty()) {
            urls.append(rows.at(i).coverUrl);
        }
    }
    return urls;
}

void AppCore::resetHints()
{
    m_database->removeSettings(QStringLiteral("hint."));
}

// (482) The numbers the countdowns name: what the action right after would mark
int AppCore::olderUnplayedCount(int episodeId) const
{
    return m_database->markOlderPlayedCount(episodeId);
}

QString AppCore::podcastTitleOfEpisode(int episodeId) const
{
    const qint64 podcastId = m_database->episode(episodeId).podcastId;
    return podcastId > 0 ? m_database->podcast(podcastId).title : QString();
}

int AppCore::unplayedCount(int podcastId, bool keepNewest) const
{
    return m_database->markAllPlayedCount(podcastId, keepNewest);
}

int AppCore::folderUnplayedCount(int folderId) const
{
    const QList<qint64> ids = m_database->podcastIdsInFolder(folderId);
    int count = 0;
    for (int i = 0; i < ids.size(); ++i) {
        if (!isLocalBook(int(ids.at(i)))) {
            count += m_database->markAllPlayedCount(ids.at(i), false);
        }
    }
    return count;
}

void AppCore::markOlderPlayed(int episodeId)
{
    const qint64 podcastId = m_database->episode(episodeId).podcastId;
    const int count = m_database->markOlderPlayed(episodeId);
    afterMarkedPlayed();
    if (podcastId > 0 && !m_database->podcast(podcastId).archiveFolder.isEmpty()) {
        m_metadataDirty.insert(podcastId);
        m_metadataTimer->start();
    }
    emit dataChanged();
    emitMessage(tr("%n episodes marked as played", "", count));
}

// --- App update (350) -------------------------------------------------------
// The GitHub build looks for a newer release once a day (setting
// "update.check", on by default) and offers the RPM for this architecture;
// the Jolla Store build (SAILCAST_STORE) has none of this. Kept in settings:
// update.json (the last answer of releases/latest), update.etag,
// update.lastCheck (seconds), update.dismissed (version whose hint line on
// the Podcasts page was closed with x).

bool AppCore::appUpdateSupported() const
{
#ifdef SAILCAST_STORE
    return false;
#else
    return true;
#endif
}

bool AppCore::appUpdateEnabled() const
{
    return appUpdateSupported() && m_database->setting(QStringLiteral("update.check"), QStringLiteral("1")) == QLatin1String("1");
}

double AppCore::appUpdateChecked() const
{
    return m_database->setting(QStringLiteral("update.lastCheck"), QStringLiteral("0")).toDouble();
}

bool AppCore::appUpdateHint() const
{
    return appUpdateEnabled()
            && (m_updState == QLatin1String("available") || m_updState == QLatin1String("ready")
                || m_updState == QLatin1String("downloading"))
            && m_database->setting(QStringLiteral("update.dismissed")) != m_updVersion;
}

#ifndef SAILCAST_STORE
// (365) "What's new" of an update on a German phone: the German block of
// the GitHub release text (tools/release_notes.py), else the English text
static QString localizedUpdateNotes(const UpdateInfo &info)
{
    return QLocale::system().language() == QLocale::German && !info.notesDe.isEmpty()
           ? info.notesDe : info.notes;
}
#endif

// (487) Before 1.8.1 the version was not stored: then the schema tells 1.8 (24) from anything older,
// which counts as 1.7.3. A new installation has nothing before.
void AppCore::rememberVersion(int openedSchema)
{
    const QString running = version().section(QLatin1Char(' '), 0, 0);
    QString last = m_database->setting(QStringLiteral("app.version"));
    if (last == running) {
        return;
    }
    if (last.isEmpty() && openedSchema > 0) {
        last = openedSchema < 24 ? QStringLiteral("1.7.3") : QStringLiteral("1.8");
    }
    m_database->setSetting(QStringLiteral("app.previousVersion"), last);
    m_database->setSetting(QStringLiteral("app.notesRead"), QString());
    m_database->setSetting(QStringLiteral("app.version"), running);
}

bool AppCore::isNewForUser(const QString &version) const
{
    const QString before = m_database->setting(QStringLiteral("app.previousVersion"));
    return !before.isEmpty()
            && ReleaseNotes::compareVersions(version, before) > 0
            && ReleaseNotes::compareVersions(version, versionText()) < 0
            && !m_database->setting(QStringLiteral("app.notesRead")).split(QLatin1Char('\n')).contains(version);
}

void AppCore::setNotesRead(const QString &version)
{
    QStringList read = m_database->setting(QStringLiteral("app.notesRead")).split(QLatin1Char('\n'), QString::SkipEmptyParts);
    if (!read.contains(version)) {
        read.append(version);
        m_database->setSetting(QStringLiteral("app.notesRead"), read.join(QLatin1Char('\n')));
    }
}

QVariantList AppCore::changelog() const
{
    // Installed next to the qml folder (harbour-sailcast.pro, INSTALLS)
    auto readSections = [](const QString &name) {
        QStringList candidates;
        candidates << QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("../share/harbour-sailcast/") + name)
                   << QStringLiteral("/usr/share/harbour-sailcast/") + name;
        QFile file;
        for (int i = 0; i < candidates.size() && !file.isOpen(); ++i) {
            file.setFileName(candidates.at(i));
            file.open(QIODevice::ReadOnly | QIODevice::Text);
        }
        return file.isOpen() ? ReleaseNotes::sections(QString::fromUtf8(file.readAll()))
                             : QList<ReleaseNotes::Section>();
    };
    QVariantList result;
    QList<ReleaseNotes::Section> sections = readSections(QStringLiteral("CHANGELOG.md"));
    // (364, Thomas 19 Nov) German phone: the German text of each version
    // from CHANGELOG.de.md; a version missing there stays English.
    // (Thomas 29 Nov) French the same from CHANGELOG.fr.md (from 1.6 on)
    const QLocale::Language language = QLocale::system().language();
    const QString translated = language == QLocale::German ? QStringLiteral("CHANGELOG.de.md")
                             : language == QLocale::French ? QStringLiteral("CHANGELOG.fr.md")
                             : QString();
    if (!translated.isEmpty()) {
        const QList<ReleaseNotes::Section> local = readSections(translated);
        for (int i = 0; i < sections.size(); ++i) {
            for (const ReleaseNotes::Section &t : local) {
                if (t.version == sections.at(i).version) {
                    sections[i] = t;
                    break;
                }
            }
        }
    }
    if (sections.isEmpty()) {
        return result;
    }
    const QString running = version();
    for (int i = 0; i < sections.size(); ++i) {
        const ReleaseNotes::Section &s = sections.at(i);
        // A section for a version still in work (newer than this build) is left out
        if (ReleaseNotes::compareVersions(s.version, running) > 0) {
            continue;
        }
        const QDate date = QDate::fromString(s.date, Qt::ISODate);
        QVariantMap entry;
        entry.insert(QStringLiteral("version"), s.version);
        entry.insert(QStringLiteral("dateText"), date.isValid() ? QLocale().toString(date, QLocale::ShortFormat) : QString());
        entry.insert(QStringLiteral("text"), s.text);
        // (351) Laid out line by line on the About page
        QVariantList blockList;
        static const char *const kinds[] = { "heading", "item", "subitem", "numbered", "paragraph", "blank" };
        for (const ReleaseNotes::Block &block : s.blocks) {
            QVariantMap b;
            b.insert(QStringLiteral("kind"), QString::fromLatin1(kinds[block.kind]));
            b.insert(QStringLiteral("text"), block.text);
            blockList << b;
        }
        entry.insert(QStringLiteral("blocks"), blockList);
        entry.insert(QStringLiteral("current"), ReleaseNotes::compareVersions(s.version, running) == 0);
        entry.insert(QStringLiteral("isNew"), isNewForUser(s.version));
        result << entry;
    }
    return result;
}

#ifdef SAILCAST_STORE
void AppCore::setupAppUpdate() {}
void AppCore::checkAppUpdate(bool) {}
void AppCore::setAppUpdateEnabled(bool) {}
void AppCore::downloadAppUpdate() {}
void AppCore::cancelAppUpdate() {}
void AppCore::installAppUpdate() {}
void AppCore::dismissAppUpdate() {}
#else
QString AppCore::updateDirectory() const
{
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

void AppCore::setUpdateState(const QString &state)
{
    m_updState = state;
    emit appUpdateChanged();
}

// The version compared with GitHub. For tests of the whole way (download,
// installer) before a newer release exists: start Sailcast from the
// terminal with SAILCAST_PRETEND_VERSION=1.4.0 (TEST-PROTOCOL 4.292)
static QString updateBaseVersion(const QString &running)
{
    const QString pretend = QString::fromLocal8Bit(qgetenv("SAILCAST_PRETEND_VERSION"));
    return UpdateChecker::parseVersion(pretend).isEmpty() ? running : pretend;
}

void AppCore::applyRelease(const QByteArray &json)
{
    if (m_updState == QLatin1String("downloading")) {
        return;
    }
    m_updInfo = UpdateChecker::parseRelease(json, UpdateChecker::architecture());
    const QString base = updateBaseVersion(version());
    if (!m_updInfo.valid || UpdateChecker::compareVersions(m_updInfo.version, base) <= 0) {
        // The release of the running version: its text is "What's new" on
        // the About page
        const bool same = m_updInfo.valid && UpdateChecker::compareVersions(m_updInfo.version, base) == 0;
        m_updVersion = same ? m_updInfo.version : QString();
        m_updNotes = same ? localizedUpdateNotes(m_updInfo) : QString();
        m_updSize = 0;
        setUpdateState(json.isEmpty() ? QStringLiteral("idle") : QStringLiteral("uptodate"));
        return;
    }
    m_updVersion = m_updInfo.version;
    m_updNotes = localizedUpdateNotes(m_updInfo);
    m_updSize = m_updInfo.assetSize;
    // Downloaded before (e.g. the installer refused: "Allow untrusted
    // software" was off): straight to "Install now"
    const QFileInfo file(QDir(updateDirectory()).filePath(m_updInfo.assetName));
    const bool have = file.exists() && (m_updInfo.assetSize <= 0 || file.size() == m_updInfo.assetSize);
    setUpdateState(have ? QStringLiteral("ready") : QStringLiteral("available"));
}

void AppCore::setupAppUpdate()
{
    m_updateChecker = new UpdateChecker(this);
    connect(m_updateChecker, &UpdateChecker::checkFinished, this,
            [this](bool notModified, const QByteArray &body, const QString &etag) {
        m_updChecking = false;
        m_database->setSetting(QStringLiteral("update.lastCheck"),
                               QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
        if (!notModified) {
            m_database->setSetting(QStringLiteral("update.json"), QString::fromUtf8(body));
            m_database->setSetting(QStringLiteral("update.etag"), etag);
        }
        applyRelease(m_database->setting(QStringLiteral("update.json")).toUtf8());
        emit appUpdateChanged();
    });
    connect(m_updateChecker, &UpdateChecker::checkFailed, this, [this](const QString &error) {
        qWarning() << "Update check failed:" << error;
        m_updChecking = false;
        // The daily check fails silently
        if (m_updManual) {
            m_updErrorKind = QStringLiteral("check");
        }
        emit appUpdateChanged();
    });
    connect(m_updateChecker, &UpdateChecker::downloadProgress, this, [this](qint64 received, qint64 total) {
        m_updReceived = received;
        if (total > 0 && total != m_updSize) {
            m_updSize = total;
            emit appUpdateChanged();    // (review 346) size unknown before
        }
        if (received - m_updEmitted >= 32 * 1024 || received == total) {
            m_updEmitted = received;
            emit appUpdateProgressChanged();
        }
    });
    connect(m_updateChecker, &UpdateChecker::downloadFinished, this, [this](const QString &path) {
        // (review 346) Only files Sailcast downloaded itself are cleaned up
        m_database->setSetting(QStringLiteral("update.file"), QFileInfo(path).fileName());
        setUpdateState(QStringLiteral("ready"));
    });
    connect(m_updateChecker, &UpdateChecker::downloadFailed, this, [this](const QString &error) {
        qWarning() << "Update download failed:" << error;
        m_updErrorKind = QStringLiteral("download");
        setUpdateState(QStringLiteral("available"));
    });

    if (appUpdateEnabled()) {
        // The last answer at once (offline too), then the daily check after the start
        applyRelease(m_database->setting(QStringLiteral("update.json")).toUtf8());
        QTimer::singleShot(8000, this, [this]() { checkAppUpdate(false); });
    }

    // Clean-up (review 346: only what Sailcast downloaded itself - a package
    // the user keeps in Downloads by hand stays): unfinished downloads (none
    // runs at the start), and the downloaded package once it is installed
    // (version <= running) or replaced by a newer release
    const QDir dir(updateDirectory());
    const QString base = updateBaseVersion(version());
    const QStringList obsolete = UpdateChecker::obsoletePackages(dir.entryList(QDir::Files), base);
    const QString own = m_database->setting(QStringLiteral("update.file"));
    for (int i = 0; i < obsolete.size(); ++i) {
        if (obsolete.at(i).endsWith(QLatin1String(".part")) || obsolete.at(i) == own) {
            LocalFolders::removeFile(dir.filePath(obsolete.at(i)));
        }
    }
    if (!own.isEmpty() && !obsolete.contains(own) && m_updInfo.valid && own != m_updInfo.assetName
            && UpdateChecker::isOwnPackage(own)) {
        LocalFolders::removeFile(dir.filePath(own));
    }
    if (!QFileInfo::exists(dir.filePath(own))) {
        m_database->setSetting(QStringLiteral("update.file"), QString());
    }
}

void AppCore::checkAppUpdate(bool manual)
{
    if (!m_updateChecker || m_updateChecker->busy() || m_updState == QLatin1String("downloading")) {
        return;
    }
    if (!manual) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch() / 1000;
        if (!appUpdateEnabled() || now - qint64(appUpdateChecked()) < 20 * 3600) {
            return;
        }
    }
    m_updManual = manual;
    m_updChecking = true;
    m_updErrorKind.clear();
    emit appUpdateChanged();
    // Without a stored answer the ETag would make GitHub answer "not modified"
    // with nothing to show
    const bool haveJson = !m_database->setting(QStringLiteral("update.json")).isEmpty();
    m_updateChecker->check(haveJson ? m_database->setting(QStringLiteral("update.etag")) : QString());
}

void AppCore::setAppUpdateEnabled(bool enabled)
{
    m_database->setSetting(QStringLiteral("update.check"), enabled ? QStringLiteral("1") : QStringLiteral("0"));
    if (enabled) {
        applyRelease(m_database->setting(QStringLiteral("update.json")).toUtf8());
        checkAppUpdate(true);
    } else {
        if (m_updState == QLatin1String("downloading")) {
            cancelAppUpdate();
        }
        m_updErrorKind.clear();
        // (review 346) Same as after a restart: "Automatic check is off"
        m_updVersion.clear();
        m_updNotes.clear();
        setUpdateState(QStringLiteral("idle"));
    }
}

void AppCore::downloadAppUpdate()
{
    if (!m_updateChecker || m_updState != QLatin1String("available") || !m_updInfo.valid) {
        return;
    }
    m_updErrorKind.clear();
    QDir().mkpath(updateDirectory());
    const QStorageInfo storage(updateDirectory());
    if (storage.isValid() && storage.bytesAvailable() < m_updInfo.assetSize + 20 * 1024 * 1024) {
        m_updErrorKind = QStringLiteral("space");
        emit appUpdateChanged();
        return;
    }
    m_updReceived = 0;
    m_updEmitted = 0;
    setUpdateState(QStringLiteral("downloading"));
    m_updateChecker->download(m_updInfo, updateDirectory());
}

void AppCore::cancelAppUpdate()
{
    if (m_updateChecker && m_updState == QLatin1String("downloading")) {
        m_updateChecker->cancelDownload();
        m_updReceived = 0;
        setUpdateState(QStringLiteral("available"));
    }
}

void AppCore::installAppUpdate()
{
    const QString path = QDir(updateDirectory()).filePath(m_updInfo.assetName);
    if (m_updState != QLatin1String("ready") || !QFileInfo::exists(path)) {
        applyRelease(m_database->setting(QStringLiteral("update.json")).toUtf8());
        return;
    }
    m_updErrorKind.clear();
    // Detached: the installer is handed the file even though Sailcast quits
    // (test 4.29x: with "Allow untrusted software" off and on)
    bool started = QProcess::startDetached(QStringLiteral("/usr/bin/xdg-open"), QStringList() << path);
    if (!started) {
        started = QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
    if (!started) {
        m_updErrorKind = QStringLiteral("install");
        emit appUpdateChanged();
        return;
    }
    QTimer::singleShot(500, qApp, &QCoreApplication::quit);
}

void AppCore::dismissAppUpdate()
{
    m_database->setSetting(QStringLiteral("update.dismissed"), m_updVersion);
    emit appUpdateChanged();
}
#endif

// --- Folders of the user as podcasts (478) -----------------------------------
// Sailcast only reads these folders. It never changes, moves or deletes anything in them.

QList<AppCore::LocalRoot> AppCore::localRoots() const
{
    QList<LocalRoot> roots;
    const QJsonArray array = QJsonDocument::fromJson(
            m_database->setting(QStringLiteral("local.roots")).toUtf8()).array();
    for (const QJsonValue &value : array) {
        const QJsonObject o = value.toObject();
        const QString path = o.value(QStringLiteral("path")).toString();
        if (!path.isEmpty()) {
            roots.append(LocalRoot { path, qint64(o.value(QStringLiteral("folder")).toDouble()),
                                     o.value(QStringLiteral("kind")).toString() == QLatin1String("podcast") });
        }
    }
    return roots;
}

void AppCore::setLocalRoots(const QList<LocalRoot> &roots)
{
    QJsonArray array;
    for (const LocalRoot &root : roots) {
        QJsonObject o;
        o.insert(QStringLiteral("path"), root.path);
        o.insert(QStringLiteral("folder"), double(root.folderId));
        if (root.show) {
            o.insert(QStringLiteral("kind"), QStringLiteral("podcast"));
        }
        array.append(o);
    }
    m_database->setSetting(QStringLiteral("local.roots"),
                           QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

QStringList AppCore::localIgnored() const
{
    return m_database->setting(QStringLiteral("local.ignored")).split(QLatin1Char('\n'), QString::SkipEmptyParts);
}

void AppCore::updateProtection()
{
    QStringList folders;
    const QList<LocalRoot> roots = localRoots();
    for (const LocalRoot &root : roots) {
        folders.append(root.path);
    }
    bool ok = false;
    const QList<Database::LocalPodcast> books = m_database->localBooks(&ok);
    if (!ok) {
        folders += LocalFolders::roots();       // not known now: what was protected stays so
    }
    for (const Database::LocalPodcast &book : books) {
        bool there = book.path.isEmpty();
        for (int i = 0; !there && i < folders.size(); ++i) {
            there = LocalFolders::isInside(book.path, folders.at(i));
        }
        if (!there) {
            folders.append(book.path);
        }
    }
    LocalFolders::setRoots(folders);
    m_localShows = m_database->localShows();
}

// Where Sailcast itself writes: such a folder may neither contain a folder of the user nor lie in
// it. (479) The archive folders (the current one and earlier ones) are not in this list: the user
// may have chosen all of Music, or once the home folder - they only block what really holds files
// of Sailcast (archivedFolderIn)
QStringList AppCore::ownFolders() const
{
    QStringList folders;
    folders << QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            << m_downloads->downloadDirectory() << musicRoot() << videoRoot();
    folders << backupDirectory()
            << QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/Sailcast");
    const QStringList onCard = QStringList(CardFolder::relative()) + CardFolder::previous();
    const QList<RemovableMedia::Card> cards = m_cards->snapshot();
    for (const RemovableMedia::Card &card : cards) {
        if (card.mounted && !card.mountPoint.isEmpty()) {
            for (const QString &relative : onCard) {
                folders << card.mountPoint + QLatin1Char('/') + relative;
            }
        }
    }
    folders.removeDuplicates();
    return folders;
}

// (479) What in or around `folder` belongs to an archive of Sailcast, empty = nothing: the current
// archive folder itself, a folder with more files of a podcast, or a folder with episodes.json
// (written by the archive, also on another phone). Downloads and kept files are in the database
QString AppCore::archivedFolderIn(const QString &folder) const
{
    const QString real = QFileInfo(folder).canonicalFilePath();
    auto reaches = [&](const QString &path) {
        return LocalFolders::isInside(path, folder) || (!real.isEmpty() && LocalFolders::isInside(path, real));
    };
    auto touches = [&](const QString &path) {
        return reaches(path) || LocalFolders::isInside(folder, path)
                || (!real.isEmpty() && LocalFolders::isInside(real, path));
    };
    const QString current = QDir::cleanPath(archiveRoot());
    if (reaches(current)) {
        return current;
    }
    const QHash<qint64, QString> extra = m_database->podcastSettings(QStringLiteral("extraFolders"));
    for (QHash<qint64, QString>::const_iterator it = extra.constBegin(); it != extra.constEnd(); ++it) {
        const QStringList paths = it.value().split(QLatin1Char('\n'), QString::SkipEmptyParts);
        for (const QString &path : paths) {
            if (touches(path) && QFileInfo(path).isDir()) {
                return path;
            }
        }
    }
    // Under an archive folder (also under an earlier one, which may be the whole home folder):
    // the folder itself, one above it up to the archive, or one in it has episodes.json
    const QStringList roots = QStringList(oldArchiveRoots()) << current;
    bool underArchive = false;
    for (const QString &root : roots) {
        if (root.isEmpty() || !touches(root)) {
            continue;
        }
        underArchive = true;
        QString up = QDir::cleanPath(folder);
        while (LocalFolders::isInside(up, root) && up.length() > QDir::cleanPath(root).length()) {
            if (QFileInfo::exists(up + QStringLiteral("/episodes.json"))) {
                return up;
            }
            up = QFileInfo(up).absolutePath();
        }
    }
    if (underArchive) {
        if (QFileInfo::exists(folder + QStringLiteral("/episodes.json"))) {
            return folder;
        }
        QDirIterator it(folder, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        for (int seen = 0; it.hasNext() && seen < 3000; ++seen) {
            const QString sub = it.next();
            if (QFileInfo::exists(sub + QStringLiteral("/episodes.json"))) {
                return sub;
            }
        }
    }
    return QString();
}

// The chosen folder must not hold files of the app: also not downloads left where another app
// had them, or in an earlier folder of the archive or the card
LocalFolders::Refusal AppCore::localFolderRefusal(const QString &folder, QString *blocker) const
{
    const QStringList own = ownFolders();
    const LocalFolders::Refusal refusal = LocalFolders::refusal(folder, own);
    if (refusal != LocalFolders::Ok) {
        if (refusal == LocalFolders::OwnFolder && blocker) {
            for (const QString &taken : own) {
                if (LocalFolders::refusal(folder, QStringList(taken)) == LocalFolders::OwnFolder) {
                    *blocker = taken;
                    break;
                }
            }
        }
        return refusal;
    }
    const QString real = QFileInfo(folder).canonicalFilePath();
    const QHash<QString, qint64> downloads = m_database->downloadPathOwners();
    for (QHash<QString, qint64>::const_iterator it = downloads.constBegin(); it != downloads.constEnd(); ++it) {
        if (LocalFolders::isInside(it.key(), folder) || LocalFolders::isInside(it.key(), real)) {
            if (blocker) {
                *blocker = QFileInfo(it.key()).absolutePath();
            }
            return LocalFolders::OwnFolder;
        }
    }
    const QString taken = archivedFolderIn(folder);
    if (!taken.isEmpty()) {
        if (blocker) {
            *blocker = taken;
        }
        return LocalFolders::OwnFolder;
    }
    return LocalFolders::Ok;
}

bool AppCore::isLocalPodcast(int podcastId) const
{
    return LocalFolders::isLocalUrl(m_database->podcast(podcastId).url);
}

bool AppCore::hasLocalFolders() const
{
    return !m_database->localBooks().isEmpty();
}

// A folder of the user is a book (files in their order) or a podcast (episodes by their date)
bool AppCore::isLocalBook(int podcastId) const
{
    return isLocalPodcast(podcastId) && !m_localShows.contains(podcastId);
}

bool AppCore::isBookFile(const EpisodeRow &e) const
{
    return LocalFolders::isLocalUrl(e.url) && !m_localShows.contains(e.podcastId);
}

// The folder is not there now (memory card out, moved, renamed)
bool AppCore::localAway(const QString &url)
{
    const QFileInfo folder(LocalFolders::toPath(url));
    return !folder.isDir() || !folder.isReadable();
}

void AppCore::setLocalBook(int podcastId, bool book)
{
    if (m_restoring || !isLocalPodcast(podcastId) || isLocalBook(podcastId) == book) {
        return;
    }
    if (!m_database->setLocalShow(podcastId, !book)) {
        qWarning("Local folder: kind of podcast %d not stored: %s", podcastId, qPrintable(m_database->lastError()));
    }
    m_localShows = m_database->localShows();
    // The order of a book is that of the folder: asked for until it could be read (card out)
    m_database->setSetting(QStringLiteral("podcast.%1.localUnsorted").arg(podcastId), book ? QStringLiteral("1") : QString());
    emit settingsChanged();
    emit dataChanged();
    rescanLocal(podcastId);
}

void AppCore::sortLocalBooks()
{
    const QHash<qint64, QString> unsorted = m_database->podcastSettings(QStringLiteral("localUnsorted"));
    for (QHash<qint64, QString>::const_iterator it = unsorted.constBegin(); it != unsorted.constEnd(); ++it) {
        if (it.value() == QLatin1String("1") && isLocalBook(int(it.key())) && !localAway(m_database->podcast(it.key()).url)) {
            rescanLocal(int(it.key()));
        }
    }
}

QHash<QString, LocalKnown> AppCore::knownLocalFiles() const
{
    QHash<QString, LocalKnown> known;
    const QList<Database::LocalPodcast> books = m_database->localBooks();
    for (const Database::LocalPodcast &book : books) {
        const QHash<QString, LocalKnown> files = m_database->knownFiles(book.id);
        for (QHash<QString, LocalKnown>::const_iterator it = files.constBegin(); it != files.constEnd(); ++it) {
            known.insert(book.path + QLatin1Char('/') + it.key(), it.value());
        }
    }
    return known;
}

static QString localFolderPath(const QString &path)
{
    QString folder = path.trimmed();
    if (folder.startsWith(QLatin1String("~/"))) {
        folder = QDir::homePath() + folder.mid(1);
    }
    return QDir::cleanPath(folder);
}

// The book page: the files in their order and where to go on
QVariantMap AppCore::localBook(int podcastId) const
{
    QVariantMap map;
    const PodcastRow p = m_database->podcast(podcastId);
    if (!p.id || !LocalFolders::isLocalUrl(p.url)) {
        return map;
    }
    const QList<EpisodeRow> rows = m_database->episodes(podcastId, -1, Database::AllEpisodes, true);
    const QSet<qint64> gone = m_database->goneFiles(podcastId);
    QVariantList files;
    qint64 total = 0;
    qint64 left = 0;
    int current = -1;           // where it was left last
    int lastPlayed = -1;        // the last file in the order that was heard
    int played = 0;
    for (int i = 0; i < rows.size(); ++i) {
        const EpisodeRow &e = rows.at(i);
        const bool missing = gone.contains(e.id);
        total += e.duration;
        left += e.played ? 0 : qMax(0, e.duration - e.position);
        played += e.played ? 1 : 0;
        if (e.played) {
            lastPlayed = i;
        } else if (e.position > 0 && !missing
                   && (current < 0 || e.positionUpdated > rows.at(current).positionUpdated)) {
            current = i;
        }
        QVariantMap file;
        file.insert(QStringLiteral("episodeId"), int(e.id));
        file.insert(QStringLiteral("title"), e.title);
        file.insert(QStringLiteral("duration"), e.duration);
        file.insert(QStringLiteral("position"), e.played ? 0 : e.position);
        file.insert(QStringLiteral("played"), e.played);
        file.insert(QStringLiteral("missing"), missing);
        files.append(file);
    }
    const auto firstOpen = [&](int from) {
        for (int i = from; i < rows.size(); ++i) {
            if (!rows.at(i).played && !gone.contains(rows.at(i).id)) {
                return i;
            }
        }
        return -1;
    };
    if (current < 0) {
        current = firstOpen(lastPlayed + 1);
    }
    if (current < 0) {
        current = firstOpen(0);
    }
    map.insert(QStringLiteral("files"), files);
    map.insert(QStringLiteral("seconds"), double(total));
    map.insert(QStringLiteral("left"), double(left));
    map.insert(QStringLiteral("playedFiles"), played);
    map.insert(QStringLiteral("current"), current);
    map.insert(QStringLiteral("currentId"), current < 0 ? 0 : int(rows.at(current).id));
    map.insert(QStringLiteral("currentPosition"), current < 0 ? 0 : rows.at(current).position);
    return map;
}

QVariantMap AppCore::bookPlace(int episodeId, int count) const
{
    QVariantMap map;
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !isBookFile(e)) {
        return map;
    }
    const QList<EpisodeRow> rows = m_database->episodes(e.podcastId, -1, Database::AllEpisodes, true);
    const QSet<qint64> gone = m_database->goneFiles(e.podcastId);
    int number = 0;
    qint64 left = 0;
    QVariantList next;
    for (int i = 0; i < rows.size(); ++i) {
        const EpisodeRow &row = rows.at(i);
        left += row.played ? 0 : qMax(0, row.duration - row.position);
        if (row.id == e.id) {
            number = i + 1;
        } else if (number > 0 && next.size() < count && !gone.contains(row.id)) {
            QVariantMap file;
            file.insert(QStringLiteral("episodeId"), int(row.id));
            file.insert(QStringLiteral("title"), row.title);
            file.insert(QStringLiteral("podcastTitle"), row.podcastTitle);
            file.insert(QStringLiteral("duration"), row.duration);
            file.insert(QStringLiteral("bookNumber"), i + 1);
            next.append(file);
        }
    }
    map.insert(QStringLiteral("number"), number);
    map.insert(QStringLiteral("files"), rows.size());
    map.insert(QStringLiteral("left"), double(left));
    map.insert(QStringLiteral("next"), next);
    return map;
}

void AppCore::markPlayedUpTo(int episodeId)
{
    const EpisodeRow e = m_database->episode(episodeId);
    if (!e.id || !LocalFolders::isLocalUrl(e.url)) {
        return;
    }
    m_database->markOlderPlayed(episodeId);     // the files before it (their number is the order)
    m_database->markPlayed(episodeId);
    afterMarkedPlayed();
    emit episodeChanged(episodeId);
    emit dataChanged();
}

// "Start the book over": every file unplayed, from its beginning
void AppCore::restartLocalBook(int podcastId)
{
    if (!isLocalPodcast(podcastId)) {
        return;
    }
    const QList<EpisodeRow> rows = m_database->episodes(podcastId, -1, Database::AllEpisodes, true);
    for (const EpisodeRow &e : rows) {
        if (e.played || e.position > 0) {
            m_database->markUnplayed(e.id);
            clearSkipped(int(e.id));
            emit episodeChanged(int(e.id));
        }
    }
    emit dataChanged();
}

// (481) A single folder of files: its parent names the group ("38C3" in "38C3/Talk"). Empty
// where the parent is no such name: home, the card, Music, Documents and the like
static QString parentFolderName(const QString &folder)
{
    const QString parent = QFileInfo(folder).absolutePath();
    QStringList general;
    general << QDir::homePath() << QStringLiteral("/");
    for (const QStandardPaths::StandardLocation place : { QStandardPaths::MusicLocation, QStandardPaths::DocumentsLocation,
                                                         QStandardPaths::DownloadLocation, QStandardPaths::MoviesLocation }) {
        general << QStandardPaths::writableLocation(place);
    }
    const QStringList mounts = RemovableMedia::mountRoots();
    const QString card = RemovableMedia::volumeOf(parent, mounts);
    if (general.contains(parent) || (!card.isEmpty() && card == parent)) {
        return QString();
    }
    static const char *const names[] = { "Music", "Documents", "Downloads", "Videos" };
    const bool onCardTop = !card.isEmpty() && QFileInfo(parent).absolutePath() == card;
    for (const char *name : names) {
        if (onCardTop && QDir(parent).dirName().compare(QLatin1String(name), Qt::CaseInsensitive) == 0) {
            return QString();
        }
    }
    return QDir(parent).dirName();
}

void AppCore::checkLocalFolder(const QString &path)
{
    const QString folder = localFolderPath(path);
    m_localCheckPath = path;
    m_localChecked = LocalRootScan();
    m_localCheck = 0;
    QString blocker;
    const LocalFolders::Refusal refusal = localFolderRefusal(folder, &blocker);
    if (refusal != LocalFolders::Ok) {
        QVariantMap result;
        result.insert(QStringLiteral("path"), path);
        result.insert(QStringLiteral("ok"), false);
        result.insert(QStringLiteral("error"),
                      refusal == LocalFolders::Missing ? tr("Sailcast cannot read this folder. It can read folders in Music, Documents, Downloads and Videos and on the memory card")
                      : refusal == LocalFolders::TooLarge ? tr("Choose a folder with audio files in it, not your whole home folder or memory card")
                      : tr("Sailcast keeps its own files in %1. Choose another folder").arg(blocker));
        emit localFolderChecked(result);
        return;
    }
    LocalScanner::Request request;
    request.path = folder;
    m_localCheck = m_localScanner->start(QList<LocalScanner::Request>() << request, knownLocalFiles());
}

bool AppCore::addLocalFolder(const QString &path, const QString &folderName, bool asBooks)
{
    const QString folder = localFolderPath(path);
    if (m_restoring || !m_localChecked.readable || m_localChecked.path != folder || m_localChecked.books.isEmpty()
            || localFolderRefusal(folder) != LocalFolders::Ok) {
        return false;
    }
    const QString name = folderName.trimmed();
    const qint64 folderId = name.isEmpty() ? 0 : m_database->createFolder(name);
    QList<LocalRoot> roots = localRoots();
    for (int i = roots.size() - 1; i >= 0; --i) {
        if (roots.at(i).path == folder) {
            roots.removeAt(i);
        }
    }
    roots.append(LocalRoot { folder, folderId, !asBooks });
    setLocalRoots(roots);
    updateProtection();
    // Removed earlier and chosen again now: back
    QStringList ignored = localIgnored();
    for (int i = ignored.size() - 1; i >= 0; --i) {
        if (LocalFolders::isInside(ignored.at(i), folder)) {
            ignored.removeAt(i);
        }
    }
    m_database->setSetting(QStringLiteral("local.ignored"), ignored.join(QLatin1Char('\n')));
    int added = 0;
    QSet<QString> there;
    for (const Database::LocalPodcast &other : m_database->localBooks()) {
        there.insert(other.path);
    }
    int fresh = 0;
    for (const LocalBook &book : m_localChecked.books) {
        fresh += there.contains(book.folder) ? 0 : 1;
        const qint64 id = m_database->addLocalBook(book.folder, book.title, folderId, !asBooks);
        if (id > 0) {
            if (m_database->isLocalShow(id) == asBooks) {
                m_database->setLocalShow(id, !asBooks);     // there already, chosen again as the other kind
            }
            noteLocalRead(id);
            applyLocalBook(id, book);
            ++added;
        }
    }
    m_localChecked = LocalRootScan();
    updateProtection();
    qInfo("Local folder added: %d books", added);
    if (added > 0 && fresh == 0) {
        emitMessage(tr("Nothing new: all of it is in Sailcast already"));   // (482)
    }
    emit dataChanged();
    emit savedFoldersChanged();
    return added > 0;
}

void AppCore::rescanLocal(int podcastId)
{
    if (m_restoring) {
        return;
    }
    const QList<Database::LocalPodcast> books = m_database->localBooks();
    const QList<LocalRoot> roots = localRoots();
    if (books.isEmpty() && roots.isEmpty()) {
        return;
    }
    QStringList rootPaths;
    for (const LocalRoot &root : roots) {
        rootPaths.append(root.path);
    }
    QList<LocalScanner::Request> requests;
    if (podcastId > 0) {
        for (const Database::LocalPodcast &book : books) {
            if (book.id == podcastId) {
                LocalScanner::Request request;
                request.path = book.path;
                request.single = true;
                request.directOnly = rootPaths.contains(book.path);     // its subfolders are other books
                requests.append(request);
            }
        }
    } else {
        if (m_localRescan) {
            return;         // one is running
        }
        for (const QString &path : rootPaths) {
            LocalScanner::Request request;
            request.path = path;
            requests.append(request);
        }
        // Books whose chosen folder is not listed (any more): each by itself
        for (const Database::LocalPodcast &book : books) {
            if (!rootPaths.contains(book.path) && !rootPaths.contains(QFileInfo(book.path).absolutePath())) {
                LocalScanner::Request request;
                request.path = book.path;
                request.single = true;
                requests.append(request);
            }
        }
    }
    if (requests.isEmpty()) {
        return;
    }
    const int number = m_localScanner->start(requests, knownLocalFiles());
    if (podcastId <= 0) {
        m_localRescan = number;
    }
}

void AppCore::onLocalScan(const LocalScanResultPtr &result)
{
    if (result->number == m_localCheck) {
        m_localCheck = 0;
        QVariantMap map;
        map.insert(QStringLiteral("path"), m_localCheckPath);
        const LocalRootScan found = result->roots.value(0);
        int files = 0;
        for (const LocalBook &book : found.books) {
            files += book.files.size();
        }
        QString error;
        if (!found.readable) {
            error = tr("This folder cannot be read");
        } else if (files == 0) {
            error = tr("No audio files in this folder");
        }
        // A book inside another one would be there twice, unless the outer one only holds
        // the files directly in it (a chosen folder)
        const QList<LocalRoot> roots = localRoots();
        const QList<Database::LocalPodcast> books = m_database->localBooks();
        for (int i = 0; error.isEmpty() && i < found.books.size(); ++i) {
            const LocalBook &book = found.books.at(i);
            for (const Database::LocalPodcast &other : books) {
                bool otherDirect = false;
                for (const LocalRoot &root : roots) {
                    otherDirect = otherDirect || root.path == other.path;
                }
                if (other.path != book.folder
                        && ((!otherDirect && LocalFolders::isInside(book.folder, other.path))
                            || (!book.directFilesOnly && LocalFolders::isInside(other.path, book.folder)))) {
                    error = tr("Part of this folder is added already");
                    break;
                }
            }
        }
        if (error.isEmpty()) {
            m_localChecked = found;
        }
        map.insert(QStringLiteral("ok"), error.isEmpty());
        map.insert(QStringLiteral("error"), error);
        map.insert(QStringLiteral("books"), found.books.size());
        map.insert(QStringLiteral("files"), files);
        // (482) How many of them are there already
        int known = 0;
        for (const LocalBook &book : found.books) {
            for (const Database::LocalPodcast &other : books) {
                if (other.path == book.folder) {
                    ++known;
                    break;
                }
            }
        }
        map.insert(QStringLiteral("known"), known);
        map.insert(QStringLiteral("name"), QDir(found.path).dirName());
        map.insert(QStringLiteral("newFolderName"), found.subfolders ? QDir(found.path).dirName()
                                                                      : parentFolderName(found.path));
        emit localFolderChecked(map);
        return;
    }
    if (result->number == m_localRescan) {
        m_localRescan = 0;
    }
    if (m_restoring) {
        return;
    }
    const QList<LocalRoot> roots = localRoots();
    const QStringList ignored = localIgnored();
    QHash<QString, qint64> ids;
    const QList<Database::LocalPodcast> books = m_database->localBooks();
    for (const Database::LocalPodcast &book : books) {
        ids.insert(book.path, book.id);
    }
    bool changed = false;
    QList<qint64> looked;
    QList<QPair<qint64, int> > news;        // podcast, new episodes
    for (const LocalRootScan &scan : result->roots) {
        if (!scan.readable) {
            if (scan.single && ids.value(scan.path, 0) > 0) {
                emit localBookScanned(int(ids.value(scan.path)), false);
            }
            continue;       // card out, folder gone: everything stays as it is
        }
        qint64 folderId = -1;
        bool show = false;
        for (const LocalRoot &root : roots) {
            if (root.path == scan.path) {
                folderId = root.folderId;
                show = root.show;
            }
        }
        for (const LocalBook &book : scan.books) {
            qint64 id = ids.value(book.folder, 0);
            // A new book in a chosen folder. Not for a scan asked for before the folder went
            if (!id && !scan.single && folderId >= 0 && !ignored.contains(book.folder)) {
                bool nested = false;    // inside a book that was added by itself
                for (QHash<QString, qint64>::const_iterator it = ids.constBegin(); it != ids.constEnd(); ++it) {
                    nested = nested || (it.key() != scan.path && LocalFolders::isInside(book.folder, it.key()));
                }
                if (!nested) {
                    bool there = false;
                    const QList<FolderRow> folders = m_database->folders();
                    for (const FolderRow &f : folders) {
                        there = there || f.id == folderId;
                    }
                    id = m_database->addLocalBook(book.folder, book.title, there ? folderId : 0, show);
                    changed = changed || id > 0;
                }
            }
            if (id > 0) {
                int added = 0;
                changed = applyLocalBook(id, book, &added) || changed;
                noteLocalRead(id);
                looked.append(id);
                if (added > 0) {
                    news.append(qMakePair(id, added));
                }
            }
        }
    }
    if (changed) {
        updateProtection();
        reloadQueue();
    }
    // Episodes found later are new ones, as from a feed (never those of a book)
    for (const QPair<qint64, int> &entry : news) {
        if (!isLocalBook(int(entry.first))) {
            m_database->setSetting(QStringLiteral("podcast.%1.newAt").arg(entry.first),
                                   QString::number(QDateTime::currentMSecsSinceEpoch() / 1000));
            applyListRules(entry.first, entry.second);
        }
    }
    // The lists show whether a folder is there
    QSet<qint64> away;
    for (const Database::LocalPodcast &book : books) {
        if (localAway(LocalFolders::toUrl(book.path))) {
            away.insert(book.id);
        }
    }
    changed = changed || away != m_localAway;
    m_localAway = away;
    if (changed) {
        emit dataChanged();
    }
    for (qint64 id : looked) {
        emit localBookScanned(int(id), true);       // the time of the last look
    }
}

void AppCore::noteLocalRead(qint64 podcastId)
{
    m_database->setSetting(QStringLiteral("podcast.%1.localRead").arg(podcastId), QString::number(Database::now()));
    if (!m_database->setting(QStringLiteral("podcast.%1.localUnsorted").arg(podcastId)).isEmpty()) {
        m_database->setSetting(QStringLiteral("podcast.%1.localUnsorted").arg(podcastId), QString());
    }
}

// true: something changed for the pages. added: episodes found in a folder known before
bool AppCore::applyLocalBook(qint64 podcastId, const LocalBook &book, int *added)
{
    if (m_removal.active && m_removal.podcastId == podcastId) {
        return false;
    }
    const PodcastRow row = m_database->podcast(podcastId);
    const QString before = row.coverUrl;
    const QString cover = localCover(podcastId, book);
    const Database::LocalSync sync = m_database->syncLocalBook(podcastId, book, cover);
    if (!sync.ok) {
        qWarning("Local folder: podcast %lld could not be stored: %s", (long long)podcastId,
                 qPrintable(m_database->lastError()));
        return false;
    }
    if (added) {
        *added = row.episodeCount > 0 ? sync.added : 0;
    }
    return sync.added || sync.removed || sync.renamed || sync.missing || before != cover;
}

// The picture in the folder, else the one inside the first file, kept in the app's own folder
QString AppCore::localCover(qint64 podcastId, const LocalBook &book)
{
    if (!book.picture.isEmpty()) {
        return QUrl::fromLocalFile(book.picture).toString(QUrl::FullyEncoded);
    }
    if (book.embeddedCover.isEmpty()) {
        return QString();
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/localcovers");
    const QString path = dir + QStringLiteral("/%1-%2.img").arg(podcastId).arg(book.embeddedCover.size());
    if (!QFileInfo::exists(path)) {
        QDir().mkpath(dir);
        removeLocalCovers(podcastId);
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(book.embeddedCover) != book.embeddedCover.size()
                || !file.commit()) {
            return QString();
        }
    }
    return QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
}

// Only the copies in the app's own folder
void AppCore::removeLocalCovers(qint64 podcastId)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/localcovers");
    const QStringList old = QDir(dir).entryList(QStringList() << QStringLiteral("%1-*.img").arg(podcastId), QDir::Files);
    for (const QString &file : old) {
        LocalFolders::removeFile(dir + QLatin1Char('/') + file);
    }
}

void AppCore::forgetLocalBook(qint64 podcastId)
{
    const QString path = LocalFolders::toPath(m_database->podcast(podcastId).url);
    if (path.isEmpty()) {
        return;
    }
    QStringList ignored = localIgnored();
    if (!ignored.contains(path)) {
        ignored.append(path);
        m_database->setSetting(QStringLiteral("local.ignored"), ignored.join(QLatin1Char('\n')));
    }
    removeLocalCovers(podcastId);
}

// A chosen folder whose last book was removed is forgotten, with what was ignored in it
void AppCore::pruneLocalRoots()
{
    QList<LocalRoot> roots = localRoots();
    if (roots.isEmpty()) {
        updateProtection();
        return;
    }
    const QList<Database::LocalPodcast> books = m_database->localBooks();
    QStringList ignored = localIgnored();
    for (int i = roots.size() - 1; i >= 0; --i) {
        const QString root = roots.at(i).path;
        bool used = false;
        for (const Database::LocalPodcast &book : books) {
            used = used || LocalFolders::isInside(book.path, root);
        }
        if (!used) {
            roots.removeAt(i);
            for (int j = ignored.size() - 1; j >= 0; --j) {
                if (LocalFolders::isInside(ignored.at(j), root)) {
                    ignored.removeAt(j);
                }
            }
        }
    }
    setLocalRoots(roots);
    m_database->setSetting(QStringLiteral("local.ignored"), ignored.join(QLatin1Char('\n')));
    updateProtection();
}
