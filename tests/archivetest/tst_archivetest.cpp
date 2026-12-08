// SPDX-License-Identifier: GPL-3.0-or-later
//
// (tests to 416b) "Classification and clean-up: nothing in the archive is deleted or
// moved" - the logic that led to findings in the device tests 4.374/4.375
// (DESIGN-INTERNAL "## 416", "## 416b"), as Qt tests.
//
//  - AppCore::isKept     archive = Music folder, separate, archive folder changed,
//                        memory card (cardKept, kept.byHand + old root, leftover archiveFile)
//  - AppCore::movePlans  target music / phone / card, kept files never move
//                        (case "Rigoletto"), foreign folders
//  - Archiver            musicFolderName / folderNameFor / cardFolderName
//  - DownloadManager::cleanup  nothing kept is deleted, also not on the card
//
// Set-up per test: a temporary folder is the phone (HOME, XDG_*), the Music
// folder is ~/Music/Podcasts, the archive folders are folders in it or on the
// "card". The card is <tmp>/run/media/tester/SDCARD plus an entry that is put
// into RemovableMedia by hand (what the scan would have found): no device,
// no /run/media, no event loop (the real scan started by AppCore never gets
// to deliver its result).
//
// The tests look at private members of AppCore, RemovableMedia and Archiver
// (the headers are included with "private" redefined to "public"): no change
// to the app for the tests.

#include <QtCore>
#include <QtGui>
#include <QtNetwork>
#include <QtQml>
#include <QtSql>
#include <QtTest>
#include <algorithm>
#include <functional>
#include <memory>

#define private public
#include "appcore.h"
#include "archiver.h"
#include "cardfolder.h"
#include "database.h"
#include "downloadmanager.h"
#include "feedtypes.h"
#include "removablemedia.h"
#undef private

namespace {

const char *const UserName = "tester";

QString joined(const QString &a, const QString &b)
{
    return QDir::cleanPath(a + QLatin1Char('/') + b);
}

bool inside(const QString &path, const QString &folder)
{
    return QDir::cleanPath(path).startsWith(QDir::cleanPath(folder) + QLatin1Char('/'));
}

} // namespace

class ArchiveTest : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    // AppCore::isKept
    void isKept_archiveEqualsMusic();
    void isKept_separateRoots();
    void isKept_archiveFolderChanged();
    void isKept_oldRootsDocumentation();
    void cardName_uuidIsShortened();
    void isKept_card_cardKept();
    void isKept_card_byHandInOldRoot();
    void isKept_card_leftoverArchiveFile();
    void isKept_card_archiveFolderOnCard();
    void isKept_keptKindOfCardKeep();

    // AppCore::movePlans
    void movePlans_toMusic();
    void movePlans_toPhone();
    void movePlans_toCard();
    void movePlans_cardFolderNameIsArchiveName();
    void movePlans_keptNeverMoved_data();
    void movePlans_keptNeverMoved();
    void movePlans_rigoletto();
    void movePlans_rigoletto_control();
    void movePlans_separate_leftInArchiveFolder();
    void movePlans_separate_leftInArchiveFolderOnCard();
    void movePlans_foreignFolders();
    void movePlans_foreignFoldersOnCard();

    // Archiver folder names
    void archiver_equalRoots_stableName();
    void archiver_equalRoots_foreignFolder();
    void archiver_equalRoots_ownFolderIsUsed();
    void archiver_equalRoots_sameTitleTwice();
    void archiver_separate_archiveNameIsSaved();
    void archiver_separate_foreignFolderAndDeleted();
    void archiver_separate_noArchiveName();
    void archiver_folderNameForNeverSaves();
    void archiver_separate_storedNameWins();
    void archiver_cardName_neverFollowsArchiveFolder();
    void archiver_cardName_archiveNameFirst();
    void archiver_ensureFolderName_keepsMusicName();
    void archiver_cliWithoutMusicRoot();

    // DownloadManager::cleanup
    void cleanup_deletesPlainDownloads();
    void cleanup_keptStays();
    void cleanup_keptOnCardStays();
    void cleanup_cardFilesNeverDeletedHere();
    void cleanup_cardMissing();
    void cleanup_archivedPodcast();
    void cleanup_items_reasonKept();
    void cleanup_leftoverArchiveFileProtects();
    void cleanup_appCoreDeletePlayed();
    void cleanup_automaticByDays();
    void cleanup_graceAfterTakeover();

private:
    // --- fixture ---------------------------------------------------------
    struct Show
    {
        qint64 id = 0;
        QList<qint64> episodes;
    };

    Database *db() const { return m_core->m_database; }
    QString phoneDownloads() const { return m_core->m_downloads->downloadDirectory(); }
    QString musicRoot() const { return m_core->musicRoot(); }
    QString videoRoot() const { return m_core->videoRoot(); }
    QString mediaRoot() const { return m_root + QStringLiteral("/run/media/") + QLatin1String(UserName); }

    Show addShow(const QString &title, int episodes);
    qint64 addVideoEpisode(const Show &show, int index);
    QString touch(const QString &path, const QByteArray &content = QByteArray("audio"));
    // A finished download: the file, the database row and (kept) the archive name
    QString download(qint64 episodeId, const QString &folder, const QString &fileName,
                     bool archiveFile = false);
    EpisodeRow row(qint64 episodeId) const { return db()->episode(episodeId); }
    bool kept(qint64 episodeId) const { return m_core->isKept(row(episodeId)); }
    void setLocation(qint64 podcastId, const QString &location);
    void setPlayed(qint64 episodeId, qint64 lastPlayedSecondsAgo = 3600);
    void setDownloadedAgo(qint64 episodeId, qint64 secondsAgo);
    // The memory card: folder + entry in RemovableMedia (the scan's result)
    QString insertCard(const QString &name = QStringLiteral("SDCARD"), bool chosen = true);
    void removeCardEntries();
    AppCore::MovePlan planOf(qint64 podcastId, const QString &location);
    static QStringList sourcesOf(const AppCore::MovePlan &plan);
    static QStringList sorted(QStringList list) { list.sort(); return list; }
    QString archiveName(const QString &folder) const { return joined(m_home, folder); }
    void setArchive(const QString &folder);

    // Archiver on its own (own database, no AppCore)
    struct Standalone
    {
        Database db;
        std::unique_ptr<Archiver> archiver;
    };
    std::unique_ptr<Standalone> makeArchiver(const QString &archiveRoot, const QString &musicRoot);
    qint64 standalonePodcast(Standalone &s, const QString &title);

    std::unique_ptr<QTemporaryDir> m_tmp;
    QString m_root;     // the temporary folder (everything of a test lies in it)
    QString m_home;     // the "phone": HOME
    std::unique_ptr<AppCore> m_core;
    int m_showCounter = 0;
};

// ---------------------------------------------------------------------------
// Fixture
// ---------------------------------------------------------------------------

void ArchiveTest::init()
{
    m_tmp.reset(new QTemporaryDir);
    QVERIFY(m_tmp->isValid());
    m_root = QFileInfo(m_tmp->path()).canonicalFilePath();
    m_home = m_root + QStringLiteral("/home");
    QVERIFY(QDir().mkpath(m_home + QStringLiteral("/.config")));
    qputenv("HOME", m_home.toLocal8Bit());
    qputenv("XDG_CONFIG_HOME", (m_home + QStringLiteral("/.config")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (m_home + QStringLiteral("/.local/share")).toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (m_home + QStringLiteral("/.cache")).toLocal8Bit());
    qunsetenv("XDG_MUSIC_DIR");
    qunsetenv("XDG_VIDEOS_DIR");
    m_showCounter = 0;
    m_core.reset(new AppCore);
    // The safety belt: nothing of a test may touch the real home folder
    QVERIFY2(m_core->m_databaseError.isEmpty(), qPrintable(m_core->m_databaseError));
    QCOMPARE(QDir::homePath(), m_home);
    QVERIFY(inside(m_core->databasePath(), m_root));
    QVERIFY(inside(phoneDownloads(), m_root));
    QCOMPARE(musicRoot(), m_home + QStringLiteral("/Music/Podcasts"));
    QCOMPARE(videoRoot(), m_home + QStringLiteral("/Videos/Podcasts"));
    QVERIFY(!m_core->archiveSeparate());
    // No card: the first scan is "done", nothing found
    m_core->m_cards->m_firstScan = false;
    m_core->m_cards->m_roots = QStringList() << mediaRoot();
}

void ArchiveTest::cleanup()
{
    m_core.reset();
    m_tmp.reset();
}

ArchiveTest::Show ArchiveTest::addShow(const QString &title, int episodes)
{
    Show show;
    const QString url = QStringLiteral("https://example.org/%1/feed.xml").arg(++m_showCounter);
    show.id = db()->addPodcast(url, title, false);
    ParsedFeed feed;
    feed.title = title;
    for (int i = 0; i < episodes; ++i) {
        ParsedEpisode e;
        e.guid = QStringLiteral("guid-%1-%2").arg(show.id).arg(i);
        e.title = QStringLiteral("Episode %1").arg(i + 1);
        e.url = QStringLiteral("https://example.org/%1/%2.mp3").arg(show.id).arg(i);
        e.mimeType = QStringLiteral("audio/mpeg");
        e.published = 1700000000 + i * 86400;
        e.duration = 600;
        feed.episodes.append(e);
    }
    db()->applyFeed(show.id, feed, QString(), QString());
    for (int i = 0; i < episodes; ++i) {
        show.episodes.append(db()->findEpisodeByGuid(show.id, QStringLiteral("guid-%1-%2").arg(show.id).arg(i)));
    }
    return show;
}

qint64 ArchiveTest::addVideoEpisode(const Show &show, int index)
{
    QSqlQuery q(db()->handle());
    q.prepare(QStringLiteral("UPDATE episodes SET mime_type = 'video/mp4' WHERE id = ?"));
    q.addBindValue(show.episodes.at(index));
    q.exec();
    return show.episodes.at(index);
}

QString ArchiveTest::touch(const QString &path, const QByteArray &content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    file.open(QIODevice::WriteOnly);
    file.write(content);
    file.close();
    return path;
}

QString ArchiveTest::download(qint64 episodeId, const QString &folder, const QString &fileName, bool archiveFile)
{
    const QString path = touch(joined(folder, fileName));
    db()->setDownloaded(episodeId, path);
    if (archiveFile) {
        db()->setArchiveFile(episodeId, fileName);
    }
    setDownloadedAgo(episodeId, 60 * 86400);      // (424) an old download, unless a test says otherwise
    return path;
}

void ArchiveTest::setDownloadedAgo(qint64 episodeId, qint64 secondsAgo)
{
    QSqlQuery q(db()->handle());
    q.prepare(QStringLiteral("UPDATE episodes SET downloaded_at = ? WHERE id = ?"));
    q.addBindValue(Database::now() - secondsAgo);
    q.addBindValue(episodeId);
    QVERIFY(q.exec());
}

void ArchiveTest::setLocation(qint64 podcastId, const QString &location)
{
    db()->setSetting(QStringLiteral("podcast.%1.location").arg(podcastId), location);
}

void ArchiveTest::setPlayed(qint64 episodeId, qint64 lastPlayedSecondsAgo)
{
    db()->markPlayed(episodeId);
    QSqlQuery q(db()->handle());
    q.prepare(QStringLiteral("UPDATE episodes SET last_played = ? WHERE id = ?"));
    q.addBindValue(Database::now() - lastPlayedSecondsAgo);
    q.addBindValue(episodeId);
    QVERIFY(q.exec());
}

QString ArchiveTest::insertCard(const QString &name, bool chosen)
{
    RemovableMedia *cards = m_core->m_cards;
    cards->m_roots = QStringList() << mediaRoot();
    RemovableMedia::Card card;
    card.id = QStringLiteral("card:") + name;
    card.mountPoint = mediaRoot() + QLatin1Char('/') + name;
    card.label = name;
    card.fileSystem = QStringLiteral("ext4");
    card.kind = QStringLiteral("card");
    card.mounted = true;
    card.ready = true;
    card.bytesTotal = Q_INT64_C(32) * 1024 * 1024 * 1024;
    card.bytesFree = Q_INT64_C(16) * 1024 * 1024 * 1024;
    QDir().mkpath(card.mountPoint);
    cards->m_cards.append(card);
    cards->m_firstScan = false;
    if (chosen) {
        db()->setSetting(QStringLiteral("downloads.cardId"), card.id);
    }
    return card.mountPoint;
}

void ArchiveTest::removeCardEntries()
{
    m_core->m_cards->m_cards.clear();
}

AppCore::MovePlan ArchiveTest::planOf(qint64 podcastId, const QString &location)
{
    setLocation(podcastId, location);
    const QList<AppCore::MovePlan> plans = m_core->movePlans(podcastId);
    if (plans.size() != 1) {
        QTest::qFail("movePlans did not return exactly one plan", __FILE__, __LINE__);
        return AppCore::MovePlan();
    }
    return plans.first();
}

QStringList ArchiveTest::sourcesOf(const AppCore::MovePlan &plan)
{
    QStringList list;
    for (int i = 0; i < plan.items.size(); ++i) {
        list << plan.items.at(i).source;
    }
    list.sort();
    return list;
}

// The real way of changing the archive folder (remembers the old root)
void ArchiveTest::setArchive(const QString &folder)
{
    QVERIFY(m_core->setArchiveDirectory(folder));
}

std::unique_ptr<ArchiveTest::Standalone> ArchiveTest::makeArchiver(const QString &archiveRoot, const QString &musicRootPath)
{
    std::unique_ptr<Standalone> s(new Standalone);
    if (!s->db.open(m_root + QStringLiteral("/standalone-%1.db").arg(++m_showCounter))) {
        QTest::qFail("cannot open the test database", __FILE__, __LINE__);
        return s;
    }
    s->archiver.reset(new Archiver(&s->db, nullptr, nullptr));
    s->archiver->setArchiveRoot(archiveRoot);
    if (!musicRootPath.isNull()) {
        s->archiver->setMusicRoot(musicRootPath);
    }
    return s;
}

qint64 ArchiveTest::standalonePodcast(Standalone &s, const QString &title)
{
    return s.db.addPodcast(QStringLiteral("https://example.org/%1/feed.xml").arg(++m_showCounter), title, false);
}

// ---------------------------------------------------------------------------
// AppCore::isKept
// ---------------------------------------------------------------------------

// Archive folder = Music folder (the default): kept = named in the archive
// AND lying in it; a plain "Music folder" download has no archive name
void ArchiveTest::isKept_archiveEqualsMusic()
{
    const Show s = addShow(QStringLiteral("Show"), 6);
    QCOMPARE(m_core->archiveRoot(), musicRoot());
    QVERIFY(!m_core->archiveSeparate());

    const QString show = joined(musicRoot(), QStringLiteral("Show"));
    download(s.episodes.at(0), show, QStringLiteral("a.mp3"), true);       // kept / archived
    download(s.episodes.at(1), show, QStringLiteral("b.mp3"), false);      // plain download
    QVERIFY(kept(s.episodes.at(0)));
    QVERIFY(!kept(s.episodes.at(1)));

    // Not downloaded (the name is still there): not kept
    db()->setArchiveFile(s.episodes.at(2), QStringLiteral("c.mp3"));
    QVERIFY(!kept(s.episodes.at(2)));

    // A leftover archive name in the app's own download folder: not kept
    // (it is no archive folder, and no old root is known)
    download(s.episodes.at(3), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("d.mp3"), true);
    QVERIFY(!kept(s.episodes.at(3)));

    // Videos folder (245)
    download(s.episodes.at(4), joined(videoRoot(), QStringLiteral("Show")), QStringLiteral("e.mp4"), true);
    QVERIFY(kept(s.episodes.at(4)));
    download(s.episodes.at(5), joined(videoRoot(), QStringLiteral("Show")), QStringLiteral("f.mp4"), false);
    QVERIFY(!kept(s.episodes.at(5)));
}

// Own archive folder on the phone, apart from the Music folder
void ArchiveTest::isKept_separateRoots()
{
    const Show s = addShow(QStringLiteral("Show"), 5);
    const QString archive = archiveName(QStringLiteral("Music/Archiv"));
    setArchive(archive);
    QVERIFY(m_core->archiveSeparate());
    QCOMPARE(m_core->archiveRoot(), archive);
    QVERIFY(m_core->musicRoot() != archive);

    download(s.episodes.at(0), joined(archive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    download(s.episodes.at(1), joined(archive, QStringLiteral("Show")), QStringLiteral("b.mp3"), false);
    QVERIFY(kept(s.episodes.at(0)));
    QVERIFY(!kept(s.episodes.at(1)));       // no archive name: a normal download

    // The Music folder was the archive before ("old root"): a file with an archive name there stays kept
    download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("c.mp3"), true);
    QVERIFY(kept(s.episodes.at(2)));
    // ... a plain "Music folder" download there is not
    download(s.episodes.at(3), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("d.mp3"), false);
    QVERIFY(!kept(s.episodes.at(3)));

    // A folder whose name only begins like the archive folder is not inside it
    download(s.episodes.at(4), archive + QStringLiteral("-alt/Show"), QStringLiteral("e.mp3"), true);
    QVERIFY(!kept(s.episodes.at(4)));
}

// The archive folder was changed: what was kept in the old one stays kept (289)
void ArchiveTest::isKept_archiveFolderChanged()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    const QString first = archiveName(QStringLiteral("Music/ArchivA"));
    const QString second = archiveName(QStringLiteral("Music/ArchivB"));
    setArchive(first);
    download(s.episodes.at(0), joined(first, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    download(s.episodes.at(1), joined(first, QStringLiteral("Show")), QStringLiteral("b.mp3"), false);
    QVERIFY(kept(s.episodes.at(0)));

    setArchive(second);
    QCOMPARE(m_core->oldArchiveRoots(), QStringList() << musicRoot() << first);
    QVERIFY(kept(s.episodes.at(0)));        // in an old root, with its archive name
    QVERIFY(!kept(s.episodes.at(1)));       // plain download: never kept

    download(s.episodes.at(2), joined(second, QStringLiteral("Show")), QStringLiteral("c.mp3"), true);
    QVERIFY(kept(s.episodes.at(2)));

    // Back to the first one: it is not an "old root" any more, but the archive root
    setArchive(first);
    QVERIFY(!m_core->oldArchiveRoots().contains(first));
    QVERIFY(m_core->oldArchiveRoots().contains(second));
    QVERIFY(kept(s.episodes.at(0)));
    QVERIFY(kept(s.episodes.at(2)));        // second is an old root now

    // Back to the default: the Music folder is the archive root again
    setArchive(QString());
    QCOMPARE(m_core->archiveRoot(), musicRoot());
    QVERIFY(kept(s.episodes.at(0)));
    QVERIFY(kept(s.episodes.at(2)));
}

// (418) Very wide old roots (HOME) no longer protect the app's own download
// folder (a leftover archive name there made a plain download "kept" for good);
// real archive copies under the same root stay kept
void ArchiveTest::isKept_oldRootsDocumentation()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    db()->setSetting(QStringLiteral("archive.oldRoots"), m_home);       // e.g. /home/defaultuser
    const QString path = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")),
                                  QStringLiteral("a.mp3"), true);
    QVERIFY(inside(path, m_home));
    QVERIFY2(!kept(s.episodes.at(0)), "a leftover archive name in the app's download folder does not protect");
    download(s.episodes.at(1), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("b.mp3"), false);
    QVERIFY(!kept(s.episodes.at(1)));       // without an archive name never kept

    // A real archive copy under the wide old root stays kept (safe direction)
    download(s.episodes.at(2), archiveName(QStringLiteral("Archive/Show")), QStringLiteral("c.mp3"), true);
    QVERIFY(kept(s.episodes.at(2)));
    // The Music folder as old root (the default archive before a change): kept as before
    db()->setSetting(QStringLiteral("archive.oldRoots"), musicRoot());
    download(s.episodes.at(3), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("d.mp3"), true);
    QVERIFY(kept(s.episodes.at(3)));

    // The archive folder itself set to HOME: the app's download folder is still no archive
    setArchive(m_home);
    QVERIFY(!kept(s.episodes.at(0)));
    QVERIFY(kept(s.episodes.at(2)));
}

// (418) A card without a volume name is mounted under its UUID: shown short
void ArchiveTest::cardName_uuidIsShortened()
{
    insertCard(QStringLiteral("f2abfa4f-1c2d-4e5f-8a9b-0123456789ab"));
    insertCard(QStringLiteral("6B0C-17BB"), false);
    m_core->m_cards->m_cards[0].label.clear();
    m_core->m_cards->m_cards[1].label.clear();
    const QVariantList list = m_core->removableCards();
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("f2abfa4f"));
    QCOMPARE(list.at(1).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("6B0C-17BB"));
    QCOMPARE(m_core->cardChoice().value(QStringLiteral("name")).toString(), QStringLiteral("f2abfa4f"));
}

// (392) Kept on the card (the own list cards.kept)
void ArchiveTest::isKept_card_cardKept()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString folder = joined(card, QStringLiteral("Podcasts/Show"));
    QVERIFY(m_core->m_downloads->isCardPath(folder));

    const QString a = download(s.episodes.at(0), folder, QStringLiteral("a.mp3"), false);
    QVERIFY(!kept(s.episodes.at(0)));
    m_core->markCardKept(row(s.episodes.at(0)));        // as "Keep" does on the card
    QVERIFY(QFile::exists(a));
    QVERIFY(kept(s.episodes.at(0)));
    QVERIFY(m_core->cardKept().contains(s.episodes.at(0)));

    // In the list, but the archive name is gone: not kept
    m_core->setCardKept(s.episodes.at(1), true);
    download(s.episodes.at(1), folder, QStringLiteral("b.mp3"), false);
    QVERIFY(!kept(s.episodes.at(1)));

    // Another card, other volume name: the same rule
    const QString other = insertCard(QStringLiteral("OTHER"), false);
    download(s.episodes.at(2), joined(other, QStringLiteral("Podcasts/Show")), QStringLiteral("c.mp3"), true);
    QVERIFY(!kept(s.episodes.at(2)));       // leftover name only
    m_core->setCardKept(s.episodes.at(2), true);
    QVERIFY(kept(s.episodes.at(2)));
}

// (416b, device test 5 Dec, episode 12875) Kept by hand into an archive
// folder on the card; the archive folder was changed afterwards
void ArchiveTest::isKept_card_byHandInOldRoot()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Rigoletto"), 4);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    QVERIFY(m_core->archiveOnCard());

    // 1: "Keep" by hand into the archive folder on the card (what keepEpisode records)
    const QString a = download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Rigoletto")), QStringLiteral("a.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(0), true);
    QVERIFY(kept(s.episodes.at(0)));        // in the archive root

    // Archive folder changed to the phone
    setArchive(archiveName(QStringLiteral("Music/Archiv")));
    QVERIFY(m_core->oldArchiveRoots().contains(cardArchive));
    QVERIFY(QFile::exists(a));
    QVERIFY2(kept(s.episodes.at(0)), "kept by hand in an old archive root on the card must stay kept");
    QVERIFY(!m_core->cardKept().contains(s.episodes.at(0)));       // that was the point: not in cardKept

    // 2: a subfolder of the old root, no matter how deep
    download(s.episodes.at(1), joined(cardArchive, QStringLiteral("Rigoletto/Teil 2")), QStringLiteral("b.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(1), true);
    QVERIFY(kept(s.episodes.at(1)));

    // 3: kept by hand, but on the card outside every old root: not kept
    download(s.episodes.at(2), joined(card, QStringLiteral("Podcasts/Rigoletto")), QStringLiteral("c.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(2), true);
    QVERIFY(!kept(s.episodes.at(2)));

    // 4: the folder of the old root with another name in front: not inside
    download(s.episodes.at(3), joined(card, QStringLiteral("Archiv-2/Rigoletto")), QStringLiteral("d.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(3), true);
    QVERIFY(!kept(s.episodes.at(3)));

    // "Stop keeping" takes the entry away: not kept any more
    m_core->setKeptByHand(s.episodes.at(0), false);
    QVERIFY(!kept(s.episodes.at(0)));
}

// (392, review) A card download with a leftover archiveFile must NOT be kept
void ArchiveTest::isKept_card_leftoverArchiveFile()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    setArchive(archiveName(QStringLiteral("Music/Archiv")));
    QVERIFY(m_core->oldArchiveRoots().contains(cardArchive));

    // In the old card root, with an archive name, but no mark (not cardKept, not byHand)
    download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    QVERIFY2(!kept(s.episodes.at(0)), "an archive name alone does not keep a file on the card");

    // On the card in the podcast folder: the same
    download(s.episodes.at(1), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("b.mp3"), true);
    QVERIFY(!kept(s.episodes.at(1)));

    // byHand without an archive name (the file was replaced by a new download): not kept
    download(s.episodes.at(2), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("c.mp3"), false);
    m_core->setKeptByHand(s.episodes.at(2), true);
    QVERIFY(!kept(s.episodes.at(2)));
}

// The archive folder is on the card now: files in it are kept by their name
void ArchiveTest::isKept_card_archiveFolderOnCard()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    download(s.episodes.at(1), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("b.mp3"), false);
    QVERIFY(kept(s.episodes.at(0)));
    QVERIFY(!kept(s.episodes.at(1)));
}

// keptKind: the Rigoletto file counts as kept by hand (undo possible)
void ArchiveTest::isKept_keptKindOfCardKeep()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(0), true);
    setArchive(archiveName(QStringLiteral("Music/Archiv")));
    QCOMPARE(m_core->keptKind(row(s.episodes.at(0))), int(AppCore::KeptByHandKind));
}

// ---------------------------------------------------------------------------
// AppCore::movePlans
// ---------------------------------------------------------------------------

void ArchiveTest::movePlans_toMusic()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    const QString onPhone = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    download(s.episodes.at(1), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("b.mp3"));            // there already
    download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("c.mp3"), true);      // kept, there
    const QString elsewhere = download(s.episodes.at(3), joined(m_home, QStringLiteral("Documents")), QStringLiteral("d.mp3"));

    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("music"));
    QCOMPARE(plan.target, QStringLiteral("music"));
    QCOMPARE(sourcesOf(plan), sorted(QStringList() << onPhone << elsewhere));
    QCOMPARE(plan.count, 2);
    QCOMPARE(plan.total, 3);        // all but the kept one
    QCOMPARE(plan.kept, 0);         // the kept one is at the target
    for (int i = 0; i < plan.items.size(); ++i) {
        QVERIFY2(inside(plan.items.at(i).target, musicRoot()), qPrintable(plan.items.at(i).target));
        QVERIFY(plan.items.at(i).rename);
    }
    QVERIFY(plan.blocked.isEmpty());
}

void ArchiveTest::movePlans_toPhone()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    const QString inMusic = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    download(s.episodes.at(1), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("b.mp3"));      // there already
    download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("c.mp3"), true);     // kept in Music: "Keep" put it there on purpose
    download(s.episodes.at(3), joined(videoRoot(), QStringLiteral("Show")), QStringLiteral("d.mp3"), true);

    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("phone"));
    QCOMPARE(sourcesOf(plan), QStringList() << inMusic);
    QVERIFY(inside(plan.items.first().target, phoneDownloads()));
    QCOMPARE(plan.kept, 0);         // the special case: kept ones in Music are not counted for "phone"
    QCOMPARE(plan.count, 1);
}

void ArchiveTest::movePlans_toCard()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 6);
    const QString onPhone = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    const QString inMusic = download(s.episodes.at(1), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("b.mp3"));
    const QString podcastFolder = joined(card, CardFolder::relative() + QStringLiteral("/") + m_core->m_archiver->cardFolderName(db()->podcast(s.id)));
    download(s.episodes.at(2), podcastFolder, QStringLiteral("c.mp3"));            // there already
    download(s.episodes.at(3), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("d.mp3"), true);   // kept in Music: stays
    download(s.episodes.at(4), joined(card, QStringLiteral("Archiv/Show")), QStringLiteral("e.mp3"), false);  // elsewhere on the card: stays
    const QString video = download(s.episodes.at(5), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("f.mp4"));
    addVideoEpisode(s, 5);
    Q_UNUSED(video);

    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("card"));
    QCOMPARE(sourcesOf(plan), sorted(QStringList() << onPhone << inMusic));
    QVERIFY(plan.blocked.isEmpty());
    QCOMPARE(plan.kept, 1);         // d: kept, not at the target
    QCOMPARE(plan.videos, 1);       // videos are not moved to the card
    for (int i = 0; i < plan.items.size(); ++i) {
        QVERIFY2(inside(plan.items.at(i).target, podcastFolder), qPrintable(plan.items.at(i).target));
        QVERIFY(!plan.items.at(i).rename);
        QCOMPARE(plan.items.at(i).targetCard, QStringLiteral("card:SDCARD"));
    }
}

// 416 review: the folder on the card is the archive name, also when the Music
// folder of the podcast has another (saved) name and the roots are apart
void ArchiveTest::movePlans_cardFolderNameIsArchiveName()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 1);
    setArchive(archiveName(QStringLiteral("Music/Archiv")));
    QVERIFY(db()->setArchiveFolder(s.id, QStringLiteral("Archivname")));
    db()->setSetting(QStringLiteral("podcast.%1.musicFolder").arg(s.id), QStringLiteral("Musikname"));
    download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("card"));
    QCOMPARE(plan.items.size(), 1);
    QVERIFY2(inside(plan.items.first().target, joined(card, CardFolder::relative() + QStringLiteral("/Archivname"))),
             qPrintable(plan.items.first().target));
}

// Whatever the target: a kept file is never in the plan
void ArchiveTest::movePlans_keptNeverMoved_data()
{
    QTest::addColumn<QString>("target");
    QTest::newRow("music") << "music";
    QTest::newRow("phone") << "phone";
    QTest::newRow("card") << "card";
}

void ArchiveTest::movePlans_keptNeverMoved()
{
    QFETCH(QString, target);
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 9);
    const QString archive = archiveName(QStringLiteral("Music/Archiv"));
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    const QString oldArchive = archiveName(QStringLiteral("Music/Alt"));

    // 0: kept in the archive folder (set below), 1: kept in an old archive folder on the phone,
    // 2: kept on the card (cardKept), 3: kept by hand on the card in an old root,
    // 4: Videos folder, 5: kept in the Music folder (the archive folder before)
    setArchive(oldArchive);
    const QString p1 = download(s.episodes.at(1), joined(oldArchive, QStringLiteral("Show")), QStringLiteral("b.mp3"), true);
    setArchive(cardArchive);
    const QString p3 = download(s.episodes.at(3), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("d.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(3), true);
    setArchive(archive);
    const QString p0 = download(s.episodes.at(0), joined(archive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    const QString p2 = download(s.episodes.at(2), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("c.mp3"), true);
    m_core->setCardKept(s.episodes.at(2), true);
    const QString p4 = download(s.episodes.at(4), joined(videoRoot(), QStringLiteral("Show")), QStringLiteral("e.mp4"), true);
    const QString p5 = download(s.episodes.at(5), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("f.mp3"), true);
    // three plain downloads: the plan must have something to move (the test is no no-op)
    const QString plain1 = download(s.episodes.at(6), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("g.mp3"));
    const QString plain2 = download(s.episodes.at(7), joined(archive, QStringLiteral("Show")), QStringLiteral("h.mp3"));
    const QString plain3 = download(s.episodes.at(8), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("i.mp3"));
    for (int i = 0; i < 6; ++i) {
        QVERIFY2(kept(s.episodes.at(i)), qPrintable(QStringLiteral("episode %1 should be kept").arg(i)));
    }
    for (int i = 6; i < 9; ++i) {
        QVERIFY(!kept(s.episodes.at(i)));
    }

    const AppCore::MovePlan plan = planOf(s.id, target);
    const QStringList moved = sourcesOf(plan);
    const QStringList keptPaths = QStringList() << p0 << p1 << p2 << p3 << p4 << p5;
    for (int i = 0; i < keptPaths.size(); ++i) {
        QVERIFY2(!moved.contains(keptPaths.at(i)), qPrintable(QStringLiteral("kept file in the plan: ") + keptPaths.at(i)));
    }
    QCOMPARE(plan.total, 3);        // only the three plain ones are looked at
    // Where the plain ones go: "music": from the phone and from the archive folder;
    // "phone": everything that lies neither in the Music folder nor in the archive
    // root (416: a download that "Music folder" left in the archive folder is offered, too);
    // "card": all three
    QStringList expected;
    if (target == QLatin1String("music")) {
        expected << plain1 << plain2;
    } else if (target == QLatin1String("phone")) {
        expected << plain2 << plain3;
    } else {
        expected << plain1 << plain2 << plain3;
    }
    QCOMPARE(moved, sorted(expected));
    // the files themselves are untouched by planning
    for (int i = 0; i < keptPaths.size(); ++i) {
        QVERIFY(QFile::exists(keptPaths.at(i)));
    }
}

// The device test 5 Dec 20:41: "Keep" into an archive folder on the card,
// archive folder changed, podcast on "Music folder": "Move downloads"
// took the kept file (12875) from the card into the Music folder. Here the
// whole way: Keep through the app, change, plan.
void ArchiveTest::movePlans_rigoletto()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Rigoletto"), 3);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    const QString fromPhone = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Rigoletto")), QStringLiteral("2026-01-01 Akt 1.mp3"));
    // normal downloads of the same podcast on the card and on the phone
    const QString plainCard = download(s.episodes.at(1), joined(card, joined(CardFolder::relative(), QStringLiteral("Rigoletto"))), QStringLiteral("plain.mp3"));
    const QString plainPhone = download(s.episodes.at(2), joined(phoneDownloads(), QStringLiteral("Rigoletto")), QStringLiteral("plain2.mp3"));

    setArchive(cardArchive);
    m_core->keepEpisode(int(s.episodes.at(0)));         // moves the file into the archive folder on the card
    const EpisodeRow keptRow = row(s.episodes.at(0));
    QVERIFY2(inside(keptRow.downloadPath, cardArchive), qPrintable(keptRow.downloadPath));
    QVERIFY(QFile::exists(keptRow.downloadPath));
    QVERIFY(!QFile::exists(fromPhone));
    QVERIFY(m_core->keptByHand().contains(s.episodes.at(0)));
    QVERIFY(kept(s.episodes.at(0)));

    // The device test: the archive folder is changed to a folder on the phone
    setArchive(archiveName(QStringLiteral("Music/Archiv")));
    QVERIFY(kept(s.episodes.at(0)));

    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("music"));
    const QStringList moved = sourcesOf(plan);
    QVERIFY2(!moved.contains(keptRow.downloadPath), "the kept file on the card was offered for moving");
    QVERIFY(moved.contains(plainCard));
    QVERIFY(moved.contains(plainPhone));
    QCOMPARE(plan.kept, 1);         // counted, so that the page can say why
    QVERIFY(QFile::exists(keptRow.downloadPath));

    // The same for "phone" and "card"
    QVERIFY(!sourcesOf(planOf(s.id, QStringLiteral("phone"))).contains(keptRow.downloadPath));
    QVERIFY(!sourcesOf(planOf(s.id, QStringLiteral("card"))).contains(keptRow.downloadPath));
}

// The control of the case above: without the "kept by hand" mark the same
// file is a normal card download (392) and is offered
void ArchiveTest::movePlans_rigoletto_control()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Rigoletto"), 1);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    const QString path = download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Rigoletto")), QStringLiteral("a.mp3"), true);
    setArchive(archiveName(QStringLiteral("Music/Archiv")));
    QVERIFY(!kept(s.episodes.at(0)));
    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("music"));
    QCOMPARE(sourcesOf(plan), QStringList() << path);
}

// 416: a non-kept download that "Music folder" left in the archive folder
// (phone): offered for "music" and for "phone" (target "phone" = neither in
// the Music folder nor in the archive root; DESIGN-INTERNAL 416), the copy stays
void ArchiveTest::movePlans_separate_leftInArchiveFolder()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString archive = archiveName(QStringLiteral("Music/Archiv"));
    setArchive(archive);
    const QString plain = download(s.episodes.at(0), joined(archive, QStringLiteral("Show")), QStringLiteral("a.mp3"));
    download(s.episodes.at(1), joined(archive, QStringLiteral("Show")), QStringLiteral("b.mp3"), true);   // a copy: kept

    AppCore::MovePlan plan = planOf(s.id, QStringLiteral("music"));
    QCOMPARE(sourcesOf(plan), QStringList() << plain);
    QVERIFY(inside(plan.items.first().target, musicRoot()));
    plan = planOf(s.id, QStringLiteral("phone"));
    QCOMPARE(sourcesOf(plan), QStringList() << plain);
    QVERIFY(inside(plan.items.first().target, phoneDownloads()));
    QCOMPARE(plan.kept, 0);         // the kept one lies in Music (place "music") for "phone"
}

// The same with the archive folder on the card (X2 of test 4.375): the
// downloads without a name go to the Music folder, the copies stay
void ArchiveTest::movePlans_separate_leftInArchiveFolderOnCard()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 4);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    const QString plain1 = download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("a.mp3"));
    const QString plain2 = download(s.episodes.at(1), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("b.mp3"));
    const QString copy = download(s.episodes.at(2), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("c.mp3"), true);
    const QString copy2 = download(s.episodes.at(3), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("d.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(3), true);
    touch(joined(cardArchive, QStringLiteral("Show/episodes.json")), "{}");

    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("music"));
    QCOMPARE(sourcesOf(plan), sorted(QStringList() << plain1 << plain2));
    QCOMPARE(plan.kept, 2);
    for (int i = 0; i < plan.items.size(); ++i) {
        QVERIFY(inside(plan.items.at(i).target, musicRoot()));
    }
    QVERIFY(QFile::exists(copy));
    QVERIFY(QFile::exists(copy2));
    QVERIFY(QFile::exists(joined(cardArchive, QStringLiteral("Show/episodes.json"))));
}

// Files in folders that belong to nobody (and look like ours)
void ArchiveTest::movePlans_foreignFolders()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    const QString lookalike = download(s.episodes.at(0), musicRoot() + QStringLiteral("-alt/Show"), QStringLiteral("a.mp3"));
    const QString documents = download(s.episodes.at(1), joined(m_home, QStringLiteral("Documents")), QStringLiteral("b.mp3"));
    const QString otherMusic = download(s.episodes.at(2), joined(m_home, QStringLiteral("Music/Other/Show")), QStringLiteral("c.mp3"));
    const QString inMusic = download(s.episodes.at(3), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("d.mp3"));

    // "music": everything that is not in the Music folder (a folder that only begins like it is not in it)
    AppCore::MovePlan plan = planOf(s.id, QStringLiteral("music"));
    QCOMPARE(sourcesOf(plan), sorted(QStringList() << lookalike << documents << otherMusic));
    // "phone": the one in Music (not the foreign ones: they are on the phone)
    plan = planOf(s.id, QStringLiteral("phone"));
    QVERIFY(sourcesOf(plan).contains(inMusic));
    QVERIFY(!sourcesOf(plan).contains(otherMusic));
    QVERIFY(!sourcesOf(plan).contains(lookalike));
    QVERIFY(!sourcesOf(plan).contains(documents));
    // A file that is gone is not planned
    QFile::remove(documents);
    plan = planOf(s.id, QStringLiteral("music"));
    QVERIFY(!sourcesOf(plan).contains(documents));
}

// On the card: only the podcast folder of the chosen card (and its earlier names) is "ours"
void ArchiveTest::movePlans_foreignFoldersOnCard()
{
    const QString card = insertCard();
    const QString other = insertCard(QStringLiteral("OTHER"), false);
    const Show s = addShow(QStringLiteral("Show"), 4);
    download(s.episodes.at(0), joined(card, joined(CardFolder::relative(), QStringLiteral("Show"))), QStringLiteral("a.mp3"));
    download(s.episodes.at(1), joined(card, QStringLiteral("Hoerbuecher/Show")), QStringLiteral("b.mp3"));
    download(s.episodes.at(2), joined(other, joined(CardFolder::relative(), QStringLiteral("Show"))), QStringLiteral("c.mp3"));
    const QString phone = download(s.episodes.at(3), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("d.mp3"));

    // Target card: the one on the phone only; nothing on a card is touched
    // (the first has the folder of the card already; the others lie elsewhere)
    const AppCore::MovePlan plan = planOf(s.id, QStringLiteral("card"));
    QVERIFY2(sourcesOf(plan).size() == 1, qPrintable(sourcesOf(plan).join(QLatin1Char(' '))));
    QCOMPARE(sourcesOf(plan).first(), phone);
}

// ---------------------------------------------------------------------------
// Archiver
// ---------------------------------------------------------------------------

void ArchiveTest::archiver_equalRoots_stableName()
{
    const QString root = m_home + QStringLiteral("/Music/Podcasts");
    QDir().mkpath(root);
    std::unique_ptr<Standalone> s = makeArchiver(root, root);
    QVERIFY(!s->archiver->separateRoots());
    const qint64 id = standalonePodcast(*s, QStringLiteral("Mein Podcast"));
    PodcastRow podcast = s->db.podcast(id);
    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Mein Podcast"));
    QCOMPARE(s->db.setting(QStringLiteral("podcast.%1.musicFolder").arg(id)), QString());     // only looked at
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Mein Podcast"));
    QCOMPARE(s->db.setting(QStringLiteral("podcast.%1.musicFolder").arg(id)), QStringLiteral("Mein Podcast"));
    QCOMPARE(s->archiver->cardFolderName(podcast), QStringLiteral("Mein Podcast"));

    // The title changes (feed, own name): the folder name stays
    QSqlQuery q(s->db.handle());
    q.prepare(QStringLiteral("UPDATE podcasts SET title = 'Neuer Titel' WHERE id = ?"));
    q.addBindValue(id);
    QVERIFY(q.exec());
    podcast = s->db.podcast(id);
    QCOMPARE(podcast.title, QStringLiteral("Neuer Titel"));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Mein Podcast"));
    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Mein Podcast"));
    QCOMPARE(s->archiver->cardFolderName(podcast), QStringLiteral("Mein Podcast"));
    QCOMPARE(s->archiver->cardFolderNameFor(podcast), QStringLiteral("Mein Podcast"));
}

// 210: a folder of another app with the same name is not used; once chosen,
// the name stays when the folder is gone
void ArchiveTest::archiver_equalRoots_foreignFolder()
{
    const QString root = m_home + QStringLiteral("/Music/Podcasts");
    const QString foreign = root + QStringLiteral("/Mein Podcast");
    QVERIFY(QDir().mkpath(foreign));
    touch(foreign + QStringLiteral("/song.mp3"));
    std::unique_ptr<Standalone> s = makeArchiver(root, root);
    const qint64 id = standalonePodcast(*s, QStringLiteral("Mein Podcast"));
    const PodcastRow podcast = s->db.podcast(id);

    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
    // The foreign folder goes away: the name stays (else the files would lie in two folders)
    QVERIFY(QFile::remove(foreign + QStringLiteral("/song.mp3")));
    QVERIFY(QDir().rmdir(foreign));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
    QCOMPARE(s->archiver->cardFolderName(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
}

// A folder with the episodes.json of Sailcast's own archive is ours
void ArchiveTest::archiver_equalRoots_ownFolderIsUsed()
{
    const QString root = m_home + QStringLiteral("/Music/Podcasts");
    touch(root + QStringLiteral("/Mein Podcast/episodes.json"), "{}");
    std::unique_ptr<Standalone> s = makeArchiver(root, root);
    const PodcastRow podcast = s->db.podcast(standalonePodcast(*s, QStringLiteral("Mein Podcast")));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Mein Podcast"));
}

// Two podcasts with the same title: the second one with its id (when the first has its archive name)
void ArchiveTest::archiver_equalRoots_sameTitleTwice()
{
    const QString root = m_home + QStringLiteral("/Music/Podcasts");
    std::unique_ptr<Standalone> s = makeArchiver(root, root);
    const qint64 first = standalonePodcast(*s, QStringLiteral("Doppelt"));
    const qint64 second = standalonePodcast(*s, QStringLiteral("Doppelt"));
    QVERIFY(s->db.setArchiveFolder(first, QStringLiteral("Doppelt")));
    QCOMPARE(s->archiver->musicFolderName(s->db.podcast(first)), QStringLiteral("Doppelt"));
    QCOMPARE(s->archiver->musicFolderName(s->db.podcast(second)), QStringLiteral("Doppelt (%1)").arg(second));
}

// 416b: with separate roots the Music name is saved at the first use
void ArchiveTest::archiver_separate_archiveNameIsSaved()
{
    const QString archive = m_home + QStringLiteral("/Music/Archiv");
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    QDir().mkpath(music);
    std::unique_ptr<Standalone> s = makeArchiver(archive, music);
    QVERIFY(s->archiver->separateRoots());
    const qint64 id = standalonePodcast(*s, QStringLiteral("Mein Podcast"));
    QVERIFY(s->db.setArchiveFolder(id, QStringLiteral("Literatur wird Oper")));
    const PodcastRow podcast = s->db.podcast(id);
    const QString key = QStringLiteral("podcast.%1.musicFolder").arg(id);
    QCOMPARE(s->db.setting(key), QString());

    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Literatur wird Oper"));
    QCOMPARE(s->db.setting(key), QString());        // only looked at
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Literatur wird Oper"));
    QCOMPARE(s->db.setting(key), QStringLiteral("Literatur wird Oper"));      // saved at the first use
}

// X14 of test 4.375: an empty foreign folder of the archive name in the Music
// root; deleted later: the name stays
void ArchiveTest::archiver_separate_foreignFolderAndDeleted()
{
    const QString archive = m_home + QStringLiteral("/Music/Archiv");
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    const QString foreign = music + QStringLiteral("/Literatur wird Oper");
    QVERIFY(QDir().mkpath(foreign));        // empty, from another app
    std::unique_ptr<Standalone> s = makeArchiver(archive, music);
    const qint64 id = standalonePodcast(*s, QStringLiteral("Literatur wird Oper"));
    QVERIFY(s->db.setArchiveFolder(id, QStringLiteral("Literatur wird Oper")));
    const PodcastRow podcast = s->db.podcast(id);

    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Literatur wird Oper (Sailcast)"));     // first download
    QVERIFY(QDir().rmdir(foreign));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Literatur wird Oper (Sailcast)"));     // second download: the same folder
    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Literatur wird Oper (Sailcast)"));

    // Without the stored name the state of the folders would decide (what 416 did)
    s->db.setSetting(QStringLiteral("podcast.%1.musicFolder").arg(id), QString());
    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Literatur wird Oper"));

    // The name of the folder on the card is not touched by all of it (archive name)
    QCOMPARE(s->archiver->cardFolderName(podcast), QStringLiteral("Literatur wird Oper"));
}

// Separate roots, no archive name yet: chosen once, kept, the same on the card
void ArchiveTest::archiver_separate_noArchiveName()
{
    const QString archive = m_home + QStringLiteral("/Music/Archiv");
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    QDir().mkpath(music + QStringLiteral("/Mein Podcast"));        // foreign
    std::unique_ptr<Standalone> s = makeArchiver(archive, music);
    const PodcastRow podcast = s->db.podcast(standalonePodcast(*s, QStringLiteral("Mein Podcast")));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
    QCOMPARE(s->archiver->cardFolderName(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
    QDir().rmdir(music + QStringLiteral("/Mein Podcast"));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
    QCOMPARE(s->archiver->cardFolderName(podcast), QStringLiteral("Mein Podcast (Sailcast)"));
}

void ArchiveTest::archiver_folderNameForNeverSaves()
{
    const QString archive = m_home + QStringLiteral("/Music/Archiv");
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    std::unique_ptr<Standalone> s = makeArchiver(archive, music);
    const qint64 id = standalonePodcast(*s, QStringLiteral("Show"));
    const PodcastRow podcast = s->db.podcast(id);
    s->archiver->folderNameFor(podcast);
    s->archiver->cardFolderNameFor(podcast);
    QCOMPARE(s->db.setting(QStringLiteral("podcast.%1.musicFolder").arg(id)), QString());
    QCOMPARE(s->db.podcast(id).archiveFolder, QString());
    s->archiver->setMusicRoot(archive);     // equal roots
    s->archiver->folderNameFor(podcast);
    QCOMPARE(s->db.setting(QStringLiteral("podcast.%1.musicFolder").arg(id)), QString());
}

// A stored name is first (416b), also against an archive name that changed
void ArchiveTest::archiver_separate_storedNameWins()
{
    const QString archive = m_home + QStringLiteral("/Music/Archiv");
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    std::unique_ptr<Standalone> s = makeArchiver(archive, music);
    const qint64 id = standalonePodcast(*s, QStringLiteral("Show"));
    s->db.setSetting(QStringLiteral("podcast.%1.musicFolder").arg(id), QStringLiteral("Eigener Name"));
    QVERIFY(s->db.setArchiveFolder(id, QStringLiteral("Archivname")));
    const PodcastRow podcast = s->db.podcast(id);
    QCOMPARE(s->archiver->folderNameFor(podcast), QStringLiteral("Eigener Name"));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Eigener Name"));
    // The card: the archive name first (rule of 415c)
    QCOMPARE(s->archiver->cardFolderName(podcast), QStringLiteral("Archivname"));
    QCOMPARE(s->archiver->cardFolderNameFor(podcast), QStringLiteral("Archivname"));
}

// The card folder never changes with the archive setting (review 416)
void ArchiveTest::archiver_cardName_neverFollowsArchiveFolder()
{
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    const QString archiveA = m_home + QStringLiteral("/Music/ArchivA");
    const QString archiveB = m_home + QStringLiteral("/Music/ArchivB");
    // Something of the same name lies in archive B (a foreign folder) and in A (ours)
    QDir().mkpath(archiveB + QStringLiteral("/Show"));
    touch(archiveA + QStringLiteral("/Show/episodes.json"), "{}");
    std::unique_ptr<Standalone> s = makeArchiver(music, music);     // default: equal
    const qint64 id = standalonePodcast(*s, QStringLiteral("Show"));
    const QString before = s->archiver->cardFolderName(s->db.podcast(id));
    QCOMPARE(before, QStringLiteral("Show"));

    s->archiver->setArchiveRoot(archiveA);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(id)), before);
    QCOMPARE(s->archiver->cardFolderNameFor(s->db.podcast(id)), before);
    s->archiver->setArchiveRoot(archiveB);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(id)), before);
    QCOMPARE(s->archiver->cardFolderNameFor(s->db.podcast(id)), before);
    s->archiver->setArchiveRoot(music);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(id)), before);

    // A podcast that is first looked at after the change, with a foreign folder
    // of its name in the Music root (the card name is chosen there, not in the archive)
    QDir().mkpath(music + QStringLiteral("/Zweiter"));
    QDir().mkpath(archiveB + QStringLiteral("/Dritter"));
    const qint64 second = standalonePodcast(*s, QStringLiteral("Zweiter"));
    const qint64 third = standalonePodcast(*s, QStringLiteral("Dritter"));
    s->archiver->setArchiveRoot(archiveB);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(second)), QStringLiteral("Zweiter (Sailcast)"));
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(third)), QStringLiteral("Dritter"));
    s->archiver->setArchiveRoot(archiveA);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(second)), QStringLiteral("Zweiter (Sailcast)"));
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(third)), QStringLiteral("Dritter"));
    s->archiver->setArchiveRoot(music);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(second)), QStringLiteral("Zweiter (Sailcast)"));
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(third)), QStringLiteral("Dritter"));
}

void ArchiveTest::archiver_cardName_archiveNameFirst()
{
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    const QString archive = m_home + QStringLiteral("/Music/Archiv");
    // A foreign folder of the archive name in the Music root: not relevant for the card
    QDir().mkpath(music + QStringLiteral("/Archivname"));
    std::unique_ptr<Standalone> s = makeArchiver(archive, music);
    const qint64 id = standalonePodcast(*s, QStringLiteral("Show"));
    QVERIFY(s->db.setArchiveFolder(id, QStringLiteral("Archivname")));
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(id)), QStringLiteral("Archivname"));
    s->archiver->setMusicRoot(archive);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(id)), QStringLiteral("Archivname"));
    s->archiver->setArchiveRoot(m_home + QStringLiteral("/Music/Anderswo"));
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(id)), QStringLiteral("Archivname"));
    // Not saved: the archive name is the name (nothing to keep)
    QCOMPARE(s->db.setting(QStringLiteral("podcast.%1.musicFolder").arg(id)), QString());
}

// 289/416: the archive takes the name the Music downloads use (one folder name for both)
void ArchiveTest::archiver_ensureFolderName_keepsMusicName()
{
    const QString archive = m_home + QStringLiteral("/Music/Archiv");
    const QString music = m_home + QStringLiteral("/Music/Podcasts");
    QDir().mkpath(music + QStringLiteral("/Show"));        // foreign
    std::unique_ptr<Standalone> s = makeArchiver(archive, music);
    const qint64 id = standalonePodcast(*s, QStringLiteral("Show"));
    const QString musicName = s->archiver->musicFolderName(s->db.podcast(id));
    QCOMPARE(musicName, QStringLiteral("Show (Sailcast)"));
    const QString cardBefore = s->archiver->cardFolderName(s->db.podcast(id));
    QCOMPARE(s->archiver->ensureFolderName(s->db.podcast(id)), musicName);
    QCOMPARE(s->db.podcast(id).archiveFolder, musicName);
    QCOMPARE(s->archiver->cardFolderName(s->db.podcast(id)), cardBefore);
    QCOMPARE(s->archiver->musicFolderName(s->db.podcast(id)), musicName);
}

// The CLI: no Music root, everything as before 416
void ArchiveTest::archiver_cliWithoutMusicRoot()
{
    const QString archive = m_home + QStringLiteral("/Archiv");
    std::unique_ptr<Standalone> s = makeArchiver(archive, QString());
    QVERIFY(!s->archiver->separateRoots());
    QCOMPARE(s->archiver->musicRoot(), archive);
    const PodcastRow podcast = s->db.podcast(standalonePodcast(*s, QStringLiteral("Show")));
    QCOMPARE(s->archiver->musicFolderName(podcast), QStringLiteral("Show"));
}

// ---------------------------------------------------------------------------
// DownloadManager::cleanup
// ---------------------------------------------------------------------------

// The control: what nothing keeps is deleted (else "nothing was deleted" proves nothing)
void ArchiveTest::cleanup_deletesPlainDownloads()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString a = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    const QString b = download(s.episodes.at(1), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("b.mp3"));
    download(s.episodes.at(2), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("c.mp3"));      // not played
    setPlayed(s.episodes.at(0));
    setPlayed(s.episodes.at(1));

    const CleanupResult r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), true);
    QCOMPARE(r.files, 2);
    QVERIFY(!QFile::exists(a));
    QVERIFY(!QFile::exists(b));
    QVERIFY(!row(s.episodes.at(0)).downloaded);
    QVERIFY(row(s.episodes.at(2)).downloaded);
}

// Kept (named in the archive) stays wherever it lies, in every constellation
void ArchiveTest::cleanup_keptStays()
{
    const Show s = addShow(QStringLiteral("Show"), 6);
    const QString archive = archiveName(QStringLiteral("Music/Archiv"));
    const QString old = archiveName(QStringLiteral("Music/Alt"));
    setArchive(old);
    const QString p1 = download(s.episodes.at(1), joined(old, QStringLiteral("Show")), QStringLiteral("b.mp3"), true);
    setArchive(archive);
    const QString p0 = download(s.episodes.at(0), joined(archive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    const QString p2 = download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("c.mp3"), true);
    const QString p3 = download(s.episodes.at(3), joined(videoRoot(), QStringLiteral("Show")), QStringLiteral("d.mp4"), true);
    const QString p4 = download(s.episodes.at(4), joined(archive, QStringLiteral("Show")), QStringLiteral("e.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(4), true);
    const QString plain = download(s.episodes.at(5), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("f.mp3"));
    for (int i = 0; i < 6; ++i) {
        setPlayed(s.episodes.at(i));
    }

    const CleanupResult r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), true);
    QCOMPARE(r.files, 1);
    QCOMPARE(r.keptInMusic, 5);
    const QStringList keptPaths = QStringList() << p0 << p1 << p2 << p3 << p4;
    for (int i = 0; i < keptPaths.size(); ++i) {
        QVERIFY2(QFile::exists(keptPaths.at(i)), qPrintable(keptPaths.at(i)));
        QVERIFY(row(s.episodes.at(i)).downloaded);
    }
    QVERIFY(!QFile::exists(plain));
}

// Also on the card, also when the user asked ("Delete played"): never the kept ones
void ArchiveTest::cleanup_keptOnCardStays()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 5);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    const QString byHand = download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(0), true);
    const QString inArchive = download(s.episodes.at(1), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("b.mp3"), true);
    const QString marked = download(s.episodes.at(2), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("c.mp3"));
    m_core->markCardKept(row(s.episodes.at(2)));
    const QString plain = download(s.episodes.at(3), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("d.mp3"));
    setArchive(archiveName(QStringLiteral("Music/Archiv")));     // the Rigoletto situation
    for (int i = 0; i < 4; ++i) {
        setPlayed(s.episodes.at(i));
    }

    const CleanupResult r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), true);
    QCOMPARE(r.files, 0);           // nothing deleted in this thread
    QCOMPARE(r.keptInMusic, 3);
    QCOMPARE(r.cardIds, QList<qint64>() << s.episodes.at(3));       // only the plain one is offered to the card worker
    QVERIFY(QFile::exists(byHand));
    QVERIFY(QFile::exists(inArchive));
    QVERIFY(QFile::exists(marked));
    QVERIFY(QFile::exists(plain));
    for (int i = 0; i < 4; ++i) {
        QVERIFY(row(s.episodes.at(i)).downloaded);
    }
}

// Card files: no stat, no delete here, with or without "all"
void ArchiveTest::cleanup_cardFilesNeverDeletedHere()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString a = download(s.episodes.at(0), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("a.mp3"));
    const QString b = download(s.episodes.at(1), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("b.mp3"));
    setPlayed(s.episodes.at(0));
    setPlayed(s.episodes.at(1));

    CleanupResult r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), false);
    QCOMPARE(r.files, 0);
    QCOMPARE(r.cardFiles, 0);
    r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), true);
    QCOMPARE(r.files, 0);
    QCOMPARE(r.cardFiles, 2);
    QVERIFY(QFile::exists(a));
    QVERIFY(QFile::exists(b));
    QVERIFY(row(s.episodes.at(0)).downloaded);
    QVERIFY(row(s.episodes.at(1)).downloaded);
}

// The card is out: entries and the files that are there stay
void ArchiveTest::cleanup_cardMissing()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(0), true);
    download(s.episodes.at(1), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("b.mp3"));
    setPlayed(s.episodes.at(0));
    setPlayed(s.episodes.at(1));
    removeCardEntries();            // card out
    QFile::remove(row(s.episodes.at(0)).downloadPath);      // and the files are not reachable
    QFile::remove(row(s.episodes.at(1)).downloadPath);

    const CleanupResult r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), true);
    QCOMPARE(r.files, 0);
    QCOMPARE(r.cleared, 0);         // the entries stay noted
    QCOMPARE(r.keptCardMissing, 2);
    QVERIFY(row(s.episodes.at(0)).downloaded);
    QVERIFY(row(s.episodes.at(1)).downloaded);
    QVERIFY(row(s.episodes.at(0)).archiveFile == QStringLiteral("a.mp3"));
}

void ArchiveTest::cleanup_archivedPodcast()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString a = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    const QString b = download(s.episodes.at(1), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("b.mp3"));
    setPlayed(s.episodes.at(0));
    setPlayed(s.episodes.at(1));
    QVERIFY(db()->setArchived(s.id, true));

    const CleanupResult r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), true);
    QCOMPARE(r.files, 0);
    QCOMPARE(r.keptArchived, 2);
    QVERIFY(QFile::exists(a));
    QVERIFY(QFile::exists(b));
}

// The list that the page "Automatic clean-up" shows: Kept; nothing is touched
void ArchiveTest::cleanup_items_reasonKept()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    const QString a = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    const QString b = download(s.episodes.at(1), joined(cardArchive, QStringLiteral("Show")), QStringLiteral("b.mp3"), true);
    const QString c = download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("c.mp3"));
    for (int i = 0; i < 3; ++i) {
        setPlayed(s.episodes.at(i));
    }
    QList<CleanupItem> items;
    m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), false, true, &items);
    QHash<qint64, int> reasons;
    for (int i = 0; i < items.size(); ++i) {
        reasons.insert(items.at(i).episodeId, items.at(i).reason);
    }
    QCOMPARE(reasons.value(s.episodes.at(0)), int(CleanupItem::Kept));
    QCOMPARE(reasons.value(s.episodes.at(1)), int(CleanupItem::Card));        // on the card: protected anyway
    QCOMPARE(reasons.value(s.episodes.at(2)), int(CleanupItem::Delete));
    QVERIFY(QFile::exists(a) && QFile::exists(b) && QFile::exists(c));
}

// Documents the safe direction: cleanup goes by the archive name alone, so a
// leftover name protects (a download of 392 that is not "kept" for the move
// is still never deleted)
void ArchiveTest::cleanup_leftoverArchiveFileProtects()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString phone = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    const QString onCard = download(s.episodes.at(1), joined(card, QStringLiteral("Podcasts/Show")), QStringLiteral("b.mp3"), true);
    QVERIFY(!kept(s.episodes.at(0)));
    QVERIFY(!kept(s.episodes.at(1)));
    setPlayed(s.episodes.at(0));
    setPlayed(s.episodes.at(1));
    const CleanupResult r = m_core->m_downloads->cleanup(0, m_core->archiveRoot(), 0, QHash<qint64, int>(), true);
    QCOMPARE(r.files, 0);
    QCOMPARE(r.cardFiles, 0);
    QVERIFY(QFile::exists(phone));
    QVERIFY(QFile::exists(onCard));
}

// The way of the app: "Delete played downloads" (AppCore::cleanupDownloads(0))
void ArchiveTest::cleanup_appCoreDeletePlayed()
{
    const QString card = insertCard();
    const Show s = addShow(QStringLiteral("Rigoletto"), 5);
    const QString cardArchive = joined(card, QStringLiteral("Archiv"));
    setArchive(cardArchive);
    const QString byHand = download(s.episodes.at(0), joined(cardArchive, QStringLiteral("Rigoletto")), QStringLiteral("a.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(0), true);
    setArchive(archiveName(QStringLiteral("Music/Archiv")));
    const QString copy = download(s.episodes.at(1), joined(m_core->archiveRoot(), QStringLiteral("Rigoletto")), QStringLiteral("b.mp3"), true);
    const QString oldMusic = download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Rigoletto")), QStringLiteral("c.mp3"), true);
    const QString plain = download(s.episodes.at(3), joined(musicRoot(), QStringLiteral("Rigoletto")), QStringLiteral("d.mp3"));
    const QString plainCard = download(s.episodes.at(4), joined(card, QStringLiteral("Podcasts/Rigoletto")), QStringLiteral("e.mp3"));
    for (int i = 0; i < 5; ++i) {
        setPlayed(s.episodes.at(i));
    }

    QCOMPARE(m_core->cleanupDownloads(0), 1);       // only the plain one on the phone
    QVERIFY(QFile::exists(byHand));
    QVERIFY(QFile::exists(copy));
    QVERIFY(QFile::exists(oldMusic));
    QVERIFY(!QFile::exists(plain));
    QVERIFY(QFile::exists(plainCard));      // the card: only by the worker, not here
    for (int i = 0; i < 3; ++i) {
        QVERIFY(row(s.episodes.at(i)).downloaded);
        QVERIFY(!row(s.episodes.at(i)).archiveFile.isEmpty());
    }
}

// The automatic clean-up (days, no "all"): played long enough ago, never kept ones
void ArchiveTest::cleanup_automaticByDays()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    const QString old = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    const QString oldKept = download(s.episodes.at(1), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("b.mp3"), true);
    const QString recent = download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("c.mp3"));
    const QString oldPhone = download(s.episodes.at(3), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("d.mp3"));
    const qint64 tenDays = 10 * 86400;
    setPlayed(s.episodes.at(0), tenDays);
    setPlayed(s.episodes.at(1), tenDays);
    setPlayed(s.episodes.at(2), 3600);
    setPlayed(s.episodes.at(3), tenDays);

    const CleanupResult r = m_core->m_downloads->cleanup(7, m_core->archiveRoot(), 0, QHash<qint64, int>());
    QCOMPARE(r.files, 2);
    QVERIFY(!QFile::exists(old));
    QVERIFY(!QFile::exists(oldPhone));
    QVERIFY(QFile::exists(oldKept));
    QVERIFY(QFile::exists(recent));
}

// (424) A file taken over from another app is played long ago: the days count from the
// later of "played" and "taken over"; a play after the takeover counts from that play
void ArchiveTest::cleanup_graceAfterTakeover()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString taken = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    const QString takenOld = download(s.episodes.at(1), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("b.mp3"));
    const QString normal = download(s.episodes.at(2), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("c.mp3"));
    setPlayed(s.episodes.at(0), 200 * 86400);
    setPlayed(s.episodes.at(1), 200 * 86400);
    setPlayed(s.episodes.at(2), 10 * 86400);
    setDownloadedAgo(s.episodes.at(0), 3600);           // taken over an hour ago
    setDownloadedAgo(s.episodes.at(1), 9 * 86400);      // taken over nine days ago

    QList<CleanupItem> items;
    m_core->m_downloads->cleanup(7, m_core->archiveRoot(), 0, QHash<qint64, int>(), false, true, &items);
    qint64 due = 0;
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i).episodeId == s.episodes.at(0)) {
            due = items.at(i).dueAt;
        }
    }
    QVERIFY(due > Database::now() + 6 * 86400);          // about seven days from the takeover

    const CleanupResult r = m_core->m_downloads->cleanup(7, m_core->archiveRoot(), 0, QHash<qint64, int>());
    QCOMPARE(r.files, 2);
    QVERIFY(QFile::exists(taken));
    QVERIFY(!QFile::exists(takenOld));
    QVERIFY(!QFile::exists(normal));
}

QTEST_GUILESS_MAIN(ArchiveTest)

#include "tst_archivetest.moc"
