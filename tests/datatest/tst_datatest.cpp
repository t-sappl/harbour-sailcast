// SPDX-License-Identifier: GPL-3.0-or-later
//
// Data side of points that were only checked on the device (TEST-PROTOCOL):
//
//  - I2/I3/I6/I9/I10  migration schema 17 -> 18 (copy "<db>.before-v17"), the show-notes scan
//  - U3               restore of a backup (importDatabase / restoreBackup) with an episode "in the player"
//  - U10              interrupted downloads: the list in the database survives a restart
//  - L3               import of a gPodder database (database.minidb), also an older one
//  - Q10-Q12, S1      "N downloads are not at the chosen place" (movePlans), playlist after a move
//
// Same set-up as archivetest: a temporary folder is the phone (HOME, XDG_*), AppCore is created as in
// the app, the memory card is a folder plus an entry that the test puts into RemovableMedia. The
// headers are included with "private" redefined to "public" (only here): no change to the app.
// Nothing here uses the network (the event loop only runs where a test waits for a signal).

#include <QtCore>
#include <QtGui>
#include <QtNetwork>
#include <QtQml>
#include <QtSql>
#include <QtTest>
#include <functional>
#include <memory>

#define private public
#include "appcore.h"
#include "appimport.h"
#include "archiver.h"
#include "cardfolder.h"
#include "database.h"
#include "downloadmanager.h"
#include "downloadmover.h"
#include "emptyfolders.h"
#include "feedtypes.h"
#include "folderextras.h"
#include "gpodderfiles.h"
#include "gpodderimport.h"
#include "notesscan.h"
#include "removablemedia.h"
#include "shownoteschapters.h"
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

// --- log lines of the app (qInfo "[NotesScan] done: ...") -----------------
QStringList s_log;
QtMessageHandler s_previousHandler = nullptr;

void logHandler(QtMsgType type, const QMessageLogContext &context, const QString &text)
{
    s_log << text;
    if (s_previousHandler) {
        s_previousHandler(type, context, text);
    }
}

// --- plain SQLite access to a database file, outside of the app's Database -------------
void withRaw(const QString &path, bool readOnly, const std::function<void(QSqlDatabase &)> &fn)
{
    const QString name = QStringLiteral("datatest-raw-%1").arg(QUuid::createUuid().toString());
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(path);
        if (readOnly) {
            db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        }
        if (!db.open()) {
            qWarning("raw open failed: %s", qPrintable(db.lastError().text()));
        } else {
            fn(db);
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
}

QStringList columnsOf(QSqlDatabase &db, const QString &table)
{
    QStringList columns;
    QSqlQuery q(db);
    q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table));
    while (q.next()) {
        columns << q.value(1).toString();
    }
    return columns;
}

int userVersionOf(const QString &path)
{
    int version = -1;
    withRaw(path, true, [&](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (q.exec(QStringLiteral("PRAGMA user_version")) && q.next()) {
            version = q.value(0).toInt();
        }
    });
    return version;
}

// Every row of every table (by rowid), one string per row; only the given columns of a table
// (so that a dump of schema 18 can be compared with one of schema 17)
QMap<QString, QStringList> dumpAll(QSqlDatabase &db, const QMap<QString, QStringList> &only = QMap<QString, QStringList>())
{
    QMap<QString, QStringList> dump;
    QSqlQuery tables(db);
    tables.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'"));
    QStringList names;
    while (tables.next()) {
        names << tables.value(0).toString();
    }
    for (int t = 0; t < names.size(); ++t) {
        const QString table = names.at(t);
        QStringList columns = only.contains(table) ? only.value(table) : columnsOf(db, table);
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral("SELECT %1 FROM \"%2\" ORDER BY rowid").arg(columns.join(QLatin1Char(',')), table))) {
            dump[table] = QStringList() << QStringLiteral("QUERY FAILED: ") + q.lastError().text();
            continue;
        }
        QStringList rows;
        while (q.next()) {
            QStringList cells;
            for (int c = 0; c < columns.size(); ++c) {
                cells << (q.value(c).isNull() ? QStringLiteral("<NULL>") : q.value(c).toString());
            }
            rows << cells.join(QLatin1Char('|'));
        }
        dump[table] = rows;
    }
    return dump;
}

QByteArray fileBytes(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

class DataTest : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    // I2/I3: migration 17 -> 18
    void migration_v17_copyAndNothingLost();
    void migration_copyIsMadeOnce();
    void migration_freshDatabaseHasNoCopy();
    void migration_newerSchemaIsRefused();
    // I3/I6/I9/I10: the show-notes scan after the migration
    void notesScan_chaptersFromNotesFeedChaptersStay();
    void notesScan_secondRunScansNothing();
    void notesScan_afterRestartScansNothing();
    void notesScan_feedChaptersArrivingMeanwhileAreKept();
    void notesScan_markPlayedKeepsChapters();
    void notesScan_confirmedLengthTrims();

    // U3: restore
    void restore_episodeNotInBackup_noStaleState();
    void restore_episodeInBackup_stays();
    void restore_foreignBackupWithSameIds_currentEpisode();
    void restore_keptMarksMatchRestoredData();
    void restore_queueAndListeningStateAreTheRestoredOnes();
    void restore_undoCopyBringsTheLaterStateBack();
    void restore_tooNewSchema_previousDataIsBack();
    void restore_refusedWhileDownloadRuns();

    // U10: interrupted downloads
    void resume_listSurvivesCleanExit();
    void resume_listSurvivesKill();
    void resume_cardMissing_entriesStay();
    void resume_cancelledOneIsForgotten();

    // L3: gPodder
    void gpodder_current_numbersAndState();
    void gpodder_old_withoutLaterColumns();
    void gpodder_olderWithoutPositionTime_mergedPosition();
    void gpodder_twiceDoesNotDuplicate();
    void gpodder_notGpodderOrMissing();
    void gpodder_sourceFileIsNotChanged();

    // (419) L4: the downloaded files of gPodder
    void gfiles_scan_withAndWithoutSubfolder();
    void gfiles_scan_unsafeNamesNeverLeaveTheFolder();
    void gfiles_scan_noHit_suggestsFolderBelow();
    void gfiles_copy_toPhone_sourceStays_resumable();
    void gfiles_copy_toMusicFolder();
    void gfiles_copy_toCard_andNotFitKeepsNewestUnheard();
    void gfiles_move_sameFileSystem_sourceFolderStays();
    void gfiles_move_notOfferedAcrossFileSystems();
    void gfiles_move_withinTheCard();
    void gfiles_archiveFlag_isKept();
    void gfiles_keepPlayedSwitch();
    void gfiles_sourceOwnedOrShared_neverTaken();
    void gfiles_existingMoveUnchanged();

    // (422) empty podcast folders, gPodder import messages
    void ef_classify();
    void ef_deleteDownloadRemovesFolder();
    void ef_scanCleansAndCounts();
    void ef_importEmptyFile();
    void gfiles_findBases_depthHiddenLinks();
    void gfiles_search_placesDuplicatesNotFound();
    void gfiles_search_unreadableDatabase();

    // Q10-Q12: "N downloads are not at the chosen place"
    void misplaced_cardChosenDownloadsOnPhone();
    void misplaced_cardMissing_blockedNotMovable();
    void misplaced_afterTheMove_gone();
    void misplaced_playedNothingToCountWhenAtTarget();

    // S1: playlist after a move
    void folders_otherPodcastDuringMove_writtenAfterMove();
    void folders_movedPodcastGetsPlaylistInNewFolder();

    // (434) 1.7.3: one feed in two spellings, back catalog, Podcatcher and PodQast
    void feedKey_spellings();
    void feedKey_duplicateFoundAndNotAddedTwice();
    void applyFeed_backCatalogIsNotNew();
    void appimport_detect();
    void podcatcher_import_andTwice();
    void podqast_import_favoritesQueueChapters();
    void appimport_placeholderGuidTakenOverByFeed();
    void appimport_redirectMatchedByTitle();
    void podqast_files_linkResolvedOnce();
    void podcatcher_files_baseFolderAndAlreadyHere();
    void appfiles_leaveInPlace_keptNeverCleanedUp();
    void appfiles_deleteOriginals_onlySecondCopies();
    // (436) Export file names, sharing a folder and bookmarks, "Show in New episodes"
    void export_fileNameNumberedOrReplaced();
    void folderShare_privateFeedsLeftOut();
    void bookmarkShare_textAndLink();
    void newChoice_hiddenFirstWithNewest();
    void opmlInfo_sailjailHintOutsideAllowedFolders();
    void mergePodcasts_favoritesAndDownloadFollow();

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
    QString mediaRoot() const { return m_root + QStringLiteral("/run/media/") + QLatin1String(UserName); }
    QString dbPath() const { return m_core->databasePath(); }

    Show addShow(const QString &title, int episodes);
    QString touch(const QString &path, const QByteArray &content = QByteArray("audio"));
    QString download(qint64 episodeId, const QString &folder, const QString &fileName, bool archiveFile = false);
    EpisodeRow row(qint64 episodeId) const { return db()->episode(episodeId); }
    void setLocation(qint64 podcastId, const QString &location);
    QString insertCard(const QString &name = QStringLiteral("SDCARD"));
    void removeCardEntries();
    void newCore();
    // Schema 17 as 1.6 wrote it: a database of the current code without the two columns of
    // schema 18, user_version 17 (see buildV17)
    void buildV17(const QString &path);
    // The core of a test on a database of schema 17 (as at the first start after the update)
    void bootOnV17();
    qint64 byGuid(const QString &guid) const;
    QSet<qint64> idSet(const QString &setting) const;
    void waitForScan(int *scanned = nullptr, int *found = nullptr);
    QString makeGpodder(const QString &path, bool old);
    struct GpEntry { QString guid; QString name; qint64 expected; int state; int archive; };
    QString makeGpodderFiles(const QString &path, const QString &url, const QString &folder, const QList<GpEntry> &entries);
    QString guidOf(qint64 podcastId, int index) const { return QStringLiteral("guid-%1-%2").arg(podcastId).arg(index); }
    QString urlOf(qint64 podcastId) const { return db()->podcast(podcastId).url; }
    QStringList messagesOf(QSignalSpy &spy) const;
    bool waitForMove(QSignalSpy &spy);
    QStringList playlists(const QString &folder) const;

    std::unique_ptr<QTemporaryDir> m_tmp;
    QString m_root;
    QString m_home;
    std::unique_ptr<AppCore> m_core;
    int m_showCounter = 0;
    QString m_v17Dump;
};

// ---------------------------------------------------------------------------
// Fixture
// ---------------------------------------------------------------------------

void DataTest::init()
{
    s_log.clear();
    s_previousHandler = qInstallMessageHandler(logHandler);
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
    newCore();
}

void DataTest::cleanup()
{
    m_core.reset();
    m_tmp.reset();
    qInstallMessageHandler(s_previousHandler);
    s_previousHandler = nullptr;
}

// A new AppCore in the current HOME, as at the start of the app
void DataTest::newCore()
{
    m_core.reset(new AppCore);
    QVERIFY2(m_core->m_databaseError.isEmpty(), qPrintable(m_core->m_databaseError));
    // The safety belt: nothing of a test may touch the real home folder
    QCOMPARE(QDir::homePath(), m_home);
    QVERIFY(inside(m_core->databasePath(), m_root));
    QVERIFY(inside(phoneDownloads(), m_root));
    // No card: the first scan is "done", nothing found
    m_core->m_cards->m_firstScan = false;
    m_core->m_cards->m_roots = QStringList() << mediaRoot();
}

DataTest::Show DataTest::addShow(const QString &title, int episodes)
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

QString DataTest::touch(const QString &path, const QByteArray &content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    file.open(QIODevice::WriteOnly);
    file.write(content);
    file.close();
    return path;
}

QString DataTest::download(qint64 episodeId, const QString &folder, const QString &fileName, bool archiveFile)
{
    const QString path = touch(joined(folder, fileName));
    db()->setDownloaded(episodeId, path);
    if (archiveFile) {
        db()->setArchiveFile(episodeId, fileName);
    }
    return path;
}

void DataTest::setLocation(qint64 podcastId, const QString &location)
{
    db()->setSetting(QStringLiteral("podcast.%1.location").arg(podcastId), location);
}

QString DataTest::insertCard(const QString &name)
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
    db()->setSetting(QStringLiteral("downloads.cardId"), card.id);
    return card.mountPoint;
}

void DataTest::removeCardEntries()
{
    m_core->m_cards->m_cards.clear();
}

qint64 DataTest::byGuid(const QString &guid) const
{
    QSqlQuery q(db()->handle());
    q.prepare(QStringLiteral("SELECT id FROM episodes WHERE guid = ?"));
    q.addBindValue(guid);
    return q.exec() && q.next() ? q.value(0).toLongLong() : -1;
}

QSet<qint64> DataTest::idSet(const QString &setting) const
{
    QSet<qint64> ids;
    const QStringList parts = db()->setting(setting).split(QLatin1Char(','), QString::SkipEmptyParts);
    for (int i = 0; i < parts.size(); ++i) {
        ids.insert(parts.at(i).toLongLong());
    }
    return ids;
}

QStringList DataTest::messagesOf(QSignalSpy &spy) const
{
    QStringList list;
    for (int i = 0; i < spy.size(); ++i) {
        list << spy.at(i).at(0).toString();
    }
    return list;
}

void DataTest::waitForScan(int *scanned, int *found)
{
    QSignalSpy finished(m_core->m_notesScan, SIGNAL(finished(int, int)));
    m_core->m_notesScan->start();
    QVERIFY2(finished.count() > 0 || finished.wait(10000), "the notes scan did not finish");
    if (scanned) {
        *scanned = finished.last().at(0).toInt();
    }
    if (found) {
        *found = finished.last().at(1).toInt();
    }
}

// ---------------------------------------------------------------------------
// The schema-17 fixture
// ---------------------------------------------------------------------------
//
// There is no database of the released 1.6 at hand, and the SchemaV1..V17 statements are private to
// database.cpp. The fixture is made with the app's own code (Database::open, applyFeed, ...) and then
// taken back to schema 17 exactly as schema 18 is defined (SchemaV18: two ALTER TABLE ADD COLUMN on
// episodes): both columns dropped, user_version 17. The test checks that these columns are really gone
// (and that "chapters" etc. are there), so the migration sees what a 1.6 database looks like. What this
// does NOT prove: that the bytes of a real 1.6 file (page size, free pages, WAL state) migrate the same.
//
// Episodes of the show "Fixture" (duration in seconds):
//   feed1   chapters from the feed (3) AND time stamps in the notes         1800
//   notes1  time stamps in the HTML notes (4 chapters)                      1800
//   plain   notes without times, played                                     1800
//   url1    podcast:chapters file named + time stamps in the notes           1800
//   notes2  time stamps in the plain description (3), length unknown           0
//   notes3  time stamps incl. 90:00 (5), length unknown                        0
void DataTest::buildV17(const QString &path)
{
    QFile::remove(path);
    QFile::remove(path + QStringLiteral("-wal"));
    QFile::remove(path + QStringLiteral("-shm"));
    {
        Database d;
        QVERIFY(d.open(path));
        const qint64 podcast = d.addPodcast(QStringLiteral("https://example.org/fixture.xml"), QStringLiteral("Fixture"), false);
        QVERIFY(podcast > 0);
        ParsedFeed feed;
        feed.title = QStringLiteral("Fixture");
        const auto episode = [&](const QString &guid, int duration) {
            ParsedEpisode e;
            e.guid = guid;
            e.title = guid;
            e.url = QStringLiteral("https://example.org/%1.mp3").arg(guid);
            e.mimeType = QStringLiteral("audio/mpeg");
            e.published = 1700000000 + feed.episodes.size() * 86400;
            e.duration = duration;
            return e;
        };
        const QString times = QStringLiteral("<p>00:00 Intro</p><p>05:00 Topic A</p><p>10:30 Topic B</p><p>20:00 Outro</p>");
        ParsedEpisode feed1 = episode(QStringLiteral("feed1"), 1800);
        for (int i = 0; i < 3; ++i) {
            ParsedChapter c;
            c.startMs = i * 60000;
            c.title = QStringLiteral("Feed chapter %1").arg(i + 1);
            feed1.chapters.append(c);
        }
        feed1.descriptionHtml = times;
        feed.episodes.append(feed1);
        ParsedEpisode notes1 = episode(QStringLiteral("notes1"), 1800);
        notes1.descriptionHtml = times;
        feed.episodes.append(notes1);
        ParsedEpisode plain = episode(QStringLiteral("plain"), 1800);
        plain.description = QStringLiteral("Just two people talking.");
        feed.episodes.append(plain);
        ParsedEpisode url1 = episode(QStringLiteral("url1"), 1800);
        url1.chaptersUrl = QStringLiteral("https://example.org/chapters.json");
        url1.descriptionHtml = times;
        feed.episodes.append(url1);
        ParsedEpisode notes2 = episode(QStringLiteral("notes2"), 0);
        notes2.description = QStringLiteral("00:00 Start\n03:00 Middle\n09:00 End");
        feed.episodes.append(notes2);
        ParsedEpisode notes3 = episode(QStringLiteral("notes3"), 0);
        notes3.descriptionHtml = QStringLiteral("<p>00:00 A one</p><p>10:00 B two</p><p>20:00 C three</p>"
                                                "<p>30:00 D four</p><p>90:00 E five</p>");
        feed.episodes.append(notes3);
        QVERIFY(d.applyFeed(podcast, feed, QString(), QString()) >= 0);
        // Listening state, playlist and settings: part of "nothing lost"
        const qint64 plainId = d.findEpisodeByGuid(podcast, QStringLiteral("plain"));
        const qint64 notes1Id = d.findEpisodeByGuid(podcast, QStringLiteral("notes1"));
        QVERIFY(d.markPlayed(plainId));
        QVERIFY(d.recordPlayback(notes1Id, 0, 120, 1800));
        QVERIFY(d.queueAdd(notes1Id, false));
        QVERIFY(d.setSetting(QStringLiteral("kept.byHand"), QString::number(plainId)));
        QVERIFY(d.setSetting(QStringLiteral("podcast.%1.location").arg(podcast), QStringLiteral("music")));
        d.close();
    }
    // Back to schema 17
    withRaw(path, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)")));
        q.finish();
        QVERIFY2(q.exec(QStringLiteral("ALTER TABLE episodes DROP COLUMN chapters_source")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("ALTER TABLE episodes DROP COLUMN notes_checked")), qPrintable(q.lastError().text()));
        // (434) and schema 19: the table favorites
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE favorites")), qPrintable(q.lastError().text()));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 17")));
        q.finish();
        q.exec(QStringLiteral("PRAGMA journal_mode=DELETE"));
        q.finish();
        const QStringList columns = columnsOf(raw, QStringLiteral("episodes"));
        QVERIFY(!columns.contains(QStringLiteral("chapters_source")));
        QVERIFY(!columns.contains(QStringLiteral("notes_checked")));
        QVERIFY(columns.contains(QStringLiteral("chapters_url")));
        QVERIFY(columns.contains(QStringLiteral("chapter_count")));
        QVERIFY(columnsOf(raw, QStringLiteral("queue")).contains(QStringLiteral("added_at")));    // schema 17 itself
    });
    QVERIFY(!QFile::exists(path + QStringLiteral("-wal")));
    QCOMPARE(userVersionOf(path), 17);
}

void DataTest::bootOnV17()
{
    const QString path = dbPath();
    m_core.reset();
    buildV17(path);
    QVERIFY(!QTest::currentTestFailed());
    newCore();      // opens the database: the migration runs here, as at the first start after the update
}

// ===========================================================================
// I2 / I3: migration 17 -> 18
// ===========================================================================

// I2: "a copy *.before-v17 exists next to the database"; nothing is lost
void DataTest::migration_v17_copyAndNothingLost()
{
    const QString path = QDir(m_home).filePath(QStringLiteral("v17.db"));
    buildV17(path);
    QVERIFY(!QTest::currentTestFailed());
    QMap<QString, QStringList> before;
    QMap<QString, QStringList> beforeColumns;
    withRaw(path, true, [&](QSqlDatabase &raw) {
        before = dumpAll(raw);
        const QStringList tables = before.keys();
        for (int i = 0; i < tables.size(); ++i) {
            beforeColumns[tables.at(i)] = columnsOf(raw, tables.at(i));
        }
    });
    QVERIFY(before.value(QStringLiteral("episodes")).size() == 6);
    QVERIFY(before.value(QStringLiteral("chapters")).size() == 3);      // the feed chapters of feed1
    const QByteArray v17Bytes = fileBytes(path);

    {
        Database d;
        QVERIFY2(d.open(path), qPrintable(d.lastError()));
        QCOMPARE(d.stats().episodes, 6);
    }
    const QString copy = path + QStringLiteral(".before-v17");
    QVERIFY2(QFile::exists(copy), "no copy before the migration");
    // The copy is the old database: schema 17, no new columns, the same rows
    QCOMPARE(userVersionOf(copy), 17);
    withRaw(copy, true, [&](QSqlDatabase &raw) {
        QVERIFY(!columnsOf(raw, QStringLiteral("episodes")).contains(QStringLiteral("notes_checked")));
        QVERIFY(!columnsOf(raw, QStringLiteral("episodes")).contains(QStringLiteral("chapters_source")));
        QCOMPARE(dumpAll(raw), before);
    });
    QCOMPARE(fileBytes(copy).size(), v17Bytes.size());      // a copy of the file, not an export
    // The migrated database: schema 19, all old data, the new columns at their defaults
    QCOMPARE(userVersionOf(path), 19);
    withRaw(path, true, [&](QSqlDatabase &raw) {
        const QStringList episodeColumns = columnsOf(raw, QStringLiteral("episodes"));
        QVERIFY(episodeColumns.contains(QStringLiteral("chapters_source")));
        QVERIFY(episodeColumns.contains(QStringLiteral("notes_checked")));
        QMap<QString, QStringList> after = dumpAll(raw, beforeColumns);
        QVERIFY(after.contains(QStringLiteral("favorites")));      // (434) schema 19: new and empty
        QVERIFY(after.value(QStringLiteral("favorites")).isEmpty());
        after.remove(QStringLiteral("favorites"));
        QCOMPARE(after, before);      // every old cell of every table is unchanged
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM episodes WHERE chapters_source <> 0 OR notes_checked <> 0")));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toInt(), 0);        // nothing scanned yet: the scan has still to look at all
    });
}

void DataTest::migration_copyIsMadeOnce()
{
    const QString path = QDir(m_home).filePath(QStringLiteral("once.db"));
    buildV17(path);
    QVERIFY(!QTest::currentTestFailed());
    const QString copy = path + QStringLiteral(".before-v17");
    {
        Database d;
        QVERIFY(d.open(path));
    }
    const QByteArray first = fileBytes(copy);
    QVERIFY(!first.isEmpty());
    // The user goes on: new data in schema 18, the app is started again (and once more)
    {
        Database d;
        QVERIFY(d.open(path));
        QVERIFY(d.setSetting(QStringLiteral("later"), QStringLiteral("data")));
    }
    {
        Database d;
        QVERIFY(d.open(path));
        QCOMPARE(d.setting(QStringLiteral("later")), QStringLiteral("data"));
    }
    QCOMPARE(fileBytes(copy), first);       // the old copy is not overwritten by newer data
    QCOMPARE(userVersionOf(copy), 17);
    QVERIFY(!QFile::exists(path + QStringLiteral(".before-v18")));
}

void DataTest::migration_freshDatabaseHasNoCopy()
{
    const QString path = QDir(m_home).filePath(QStringLiteral("fresh.db"));
    {
        Database d;
        QVERIFY(d.open(path));
    }
    QCOMPARE(userVersionOf(path), 19);
    QVERIFY(QDir(m_home).entryList(QStringList() << QStringLiteral("fresh.db.before-*")).isEmpty());
}

// "database is from a newer Sailcast": refused, the file is not touched, no copy
void DataTest::migration_newerSchemaIsRefused()
{
    const QString path = QDir(m_home).filePath(QStringLiteral("newer.db"));
    {
        Database d;
        QVERIFY(d.open(path));
        d.close();
    }
    withRaw(path, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("PRAGMA journal_mode=DELETE"));
        q.finish();
        q.exec(QStringLiteral("PRAGMA user_version = 99"));
    });
    QMap<QString, QStringList> before;
    withRaw(path, true, [&](QSqlDatabase &raw) { before = dumpAll(raw); });
    {
        Database d;
        QVERIFY(!d.open(path));
        QVERIFY2(d.lastError().contains(QStringLiteral("newer")), qPrintable(d.lastError()));
        QVERIFY(!d.isOpen());
    }
    // Content and version are untouched. (open() has switched the file to WAL before it looks at the
    // version, so two header bytes differ: not a data change, and not compared.)
    QCOMPARE(userVersionOf(path), 99);
    withRaw(path, true, [&](QSqlDatabase &raw) { QCOMPARE(dumpAll(raw), before); });
    QVERIFY(QDir(m_home).entryList(QStringList() << QStringLiteral("newer.db.before-*")).isEmpty());
}

// ===========================================================================
// I3 / I6 / I9 / I10: the show-notes scan
// ===========================================================================

// I3 (the result of the log line), I6: chapters of the feed stay, the ones from the notes come
void DataTest::notesScan_chaptersFromNotesFeedChaptersStay()
{
    bootOnV17();
    QVERIFY(!QTest::currentTestFailed());
    const qint64 feed1 = byGuid(QStringLiteral("feed1"));
    const qint64 notes1 = byGuid(QStringLiteral("notes1"));
    const qint64 plain = byGuid(QStringLiteral("plain"));
    const qint64 url1 = byGuid(QStringLiteral("url1"));
    const qint64 notes2 = byGuid(QStringLiteral("notes2"));
    const qint64 notes3 = byGuid(QStringLiteral("notes3"));
    const QList<ParsedChapter> feedBefore = db()->chapters(feed1);
    QCOMPARE(feedBefore.size(), 3);
    QVERIFY(!row(feed1).chaptersFromNotes);
    QCOMPARE(row(notes1).chapterCount, 0);

    // What the app does 10 s after the start (here at once)
    int scanned = -1, found = -1;
    waitForScan(&scanned, &found);
    QVERIFY(!QTest::currentTestFailed());
    // 6 episodes; feed1 (own chapters) and url1 (podcast:chapters file) are not looked at
    QCOMPARE(scanned, 4);
    QCOMPARE(found, 3);         // notes1, notes2, notes3
    QVERIFY2(s_log.filter(QStringLiteral("[NotesScan] done: 4 episodes looked at, 3 with chapters")).size() == 1,
             qPrintable(s_log.join(QLatin1Char('\n'))));

    QCOMPARE(row(notes1).chapterCount, 4);
    QVERIFY(row(notes1).chaptersFromNotes);
    QCOMPARE(db()->chapters(notes1).at(1).title, QStringLiteral("Topic A"));
    QCOMPARE(db()->chapters(notes1).at(1).startMs, qint64(5 * 60 * 1000));
    QCOMPARE(row(notes2).chapterCount, 3);
    QCOMPARE(row(notes3).chapterCount, 5);
    QCOMPARE(row(plain).chapterCount, 0);
    QVERIFY(!row(plain).chaptersFromNotes);
    // I6: the chapters of the feed are exactly as they were, not those of the notes (which are in its notes too)
    QCOMPARE(row(feed1).chapterCount, 3);
    QVERIFY(!row(feed1).chaptersFromNotes);
    const QList<ParsedChapter> feedAfter = db()->chapters(feed1);
    QCOMPARE(feedAfter.size(), 3);
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(feedAfter.at(i).title, feedBefore.at(i).title);
        QCOMPARE(feedAfter.at(i).startMs, feedBefore.at(i).startMs);
    }
    // an episode with a podcast:chapters file waits for that file: no chapters from the notes
    QCOMPARE(row(url1).chapterCount, 0);
    QVERIFY(db()->chapters(url1).isEmpty());
}

// I9: a second run (and the one after a restart) looks at nothing, no chapters are lost
void DataTest::notesScan_secondRunScansNothing()
{
    bootOnV17();
    QVERIFY(!QTest::currentTestFailed());
    int scanned = 0, found = 0;
    waitForScan(&scanned, &found);
    QVERIFY(!QTest::currentTestFailed());
    QCOMPARE(scanned, 4);
    const QMap<QString, int> counts{{QStringLiteral("feed1"), 3}, {QStringLiteral("notes1"), 4},
                                    {QStringLiteral("notes2"), 3}, {QStringLiteral("notes3"), 5}};
    s_log.clear();
    waitForScan(&scanned, &found);
    QVERIFY(!QTest::currentTestFailed());
    QCOMPARE(scanned, 0);
    QCOMPARE(found, 0);
    QVERIFY2(s_log.filter(QStringLiteral("[NotesScan] done: 0 episodes looked at")).size() == 1,
             qPrintable(s_log.join(QLatin1Char('\n'))));
    for (QMap<QString, int>::const_iterator it = counts.constBegin(); it != counts.constEnd(); ++it) {
        QCOMPARE(row(byGuid(it.key())).chapterCount, it.value());
        QCOMPARE(db()->chapters(byGuid(it.key())).size(), it.value());
    }
}

void DataTest::notesScan_afterRestartScansNothing()
{
    bootOnV17();
    QVERIFY(!QTest::currentTestFailed());
    waitForScan();
    QVERIFY(!QTest::currentTestFailed());
    newCore();      // "Restart the app"
    int scanned = -1, found = -1;
    waitForScan(&scanned, &found);
    QVERIFY(!QTest::currentTestFailed());
    QCOMPARE(scanned, 0);
    QCOMPARE(found, 0);
    QCOMPARE(row(byGuid(QStringLiteral("notes1"))).chapterCount, 4);
    QCOMPARE(db()->chapters(byGuid(QStringLiteral("notes3"))).size(), 5);
}

// The guard in applyNotesChapters (I6): the chapters of a feed update that arrived between reading the
// rows and storing the result are not overwritten by the result of the notes
void DataTest::notesScan_feedChaptersArrivingMeanwhileAreKept()
{
    bootOnV17();
    QVERIFY(!QTest::currentTestFailed());
    bool ok = false;
    const QList<Database::NotesScanRow> rows = db()->episodesForNotesScan(0, 100, &ok);
    QVERIFY(ok);
    QCOMPARE(rows.size(), 4);
    const qint64 notes1 = byGuid(QStringLiteral("notes1"));
    // the result of the slice, computed from the rows read before
    QList<Database::NotesScanResult> results;
    for (int i = 0; i < rows.size(); ++i) {
        Database::NotesScanResult r;
        r.episodeId = rows.at(i).id;
        r.chapters = ShownotesChapters::parseEpisode(rows.at(i).description, rows.at(i).descriptionHtml, rows.at(i).duration);
        results.append(r);
    }
    // meanwhile a feed update gives notes1 chapters of its own
    ParsedFeed feed;
    ParsedEpisode e;
    e.guid = QStringLiteral("notes1");
    e.title = QStringLiteral("notes1");
    e.url = QStringLiteral("https://example.org/notes1.mp3");
    e.mimeType = QStringLiteral("audio/mpeg");
    e.published = 1700000000 + 86400;
    e.duration = 1800;
    e.descriptionHtml = QStringLiteral("<p>00:00 Intro</p><p>05:00 Topic A</p><p>10:30 Topic B</p><p>20:00 Outro</p>");
    for (int i = 0; i < 3; ++i) {
        ParsedChapter c;
        c.startMs = i * 1000;
        c.title = QStringLiteral("Own %1").arg(i);
        e.chapters.append(c);
    }
    feed.episodes.append(e);
    const qint64 podcast = db()->episode(notes1).podcastId;
    QVERIFY(db()->applyFeed(podcast, feed, QString(), QString()) >= 0);
    QCOMPARE(row(notes1).chapterCount, 3);
    QVERIFY(!row(notes1).chaptersFromNotes);

    QCOMPARE(db()->applyNotesChapters(results), 2);     // notes2, notes3; notes1 is left alone
    QCOMPARE(row(notes1).chapterCount, 3);
    QVERIFY(!row(notes1).chaptersFromNotes);
    QCOMPARE(db()->chapters(notes1).first().title, QStringLiteral("Own 0"));
}

// I10 (second half): "Mark an episode with chapters as played and unplayed: its chapters stay";
// also for an episode whose length is unknown (markPlayed then uses a made-up second)
void DataTest::notesScan_markPlayedKeepsChapters()
{
    bootOnV17();
    QVERIFY(!QTest::currentTestFailed());
    waitForScan();
    QVERIFY(!QTest::currentTestFailed());
    const qint64 withLength = byGuid(QStringLiteral("notes1"));
    const qint64 unknownLength = byGuid(QStringLiteral("notes3"));
    const qint64 feed1 = byGuid(QStringLiteral("feed1"));
    const QList<qint64> ids = QList<qint64>() << withLength << unknownLength << feed1;
    for (int i = 0; i < ids.size(); ++i) {
        const int count = row(ids.at(i)).chapterCount;
        QVERIFY(count >= 3);
        m_core->markPlayed(int(ids.at(i)));
        QVERIFY(row(ids.at(i)).played);
        QCOMPARE(row(ids.at(i)).chapterCount, count);
        QCOMPARE(db()->chapters(ids.at(i)).size(), count);
        m_core->markUnplayed(int(ids.at(i)));
        QVERIFY(!row(ids.at(i)).played);
        QCOMPARE(row(ids.at(i)).chapterCount, count);
        QCOMPARE(db()->chapters(ids.at(i)).size(), count);
    }
    QCOMPARE(row(unknownLength).duration, 0);   // the made-up second is not the length
    QVERIFY(row(unknownLength).chaptersFromNotes);
    // and a scan after it does not take them away or look again
    int scanned = -1;
    waitForScan(&scanned);
    QCOMPARE(scanned, 0);
    QCOMPARE(db()->chapters(unknownLength).size(), 5);
}

// I10 (first half): the player confirms a length shorter than the notes' times: chapters behind it go,
// fewer than 3 left = none; chapters of the feed are never touched
void DataTest::notesScan_confirmedLengthTrims()
{
    bootOnV17();
    QVERIFY(!QTest::currentTestFailed());
    waitForScan();
    QVERIFY(!QTest::currentTestFailed());
    const qint64 notes3 = byGuid(QStringLiteral("notes3"));     // 0, 10, 20, 30, 90 min
    const qint64 notes2 = byGuid(QStringLiteral("notes2"));     // 0, 3, 9 min
    const qint64 feed1 = byGuid(QStringLiteral("feed1"));
    m_core->confirmedLength(int(notes3), 40 * 60);
    QCOMPARE(row(notes3).chapterCount, 4);
    QCOMPARE(db()->chapters(notes3).size(), 4);
    QVERIFY(row(notes3).chaptersFromNotes);
    m_core->confirmedLength(int(notes2), 200);          // only 0:00 and 3:00 are inside: not "chapters" any more
    QCOMPARE(row(notes2).chapterCount, 0);
    QVERIFY(db()->chapters(notes2).isEmpty());
    QVERIFY(!row(notes2).chaptersFromNotes);
    m_core->confirmedLength(int(feed1), 30);            // chapters of the feed: never trimmed
    QCOMPARE(row(feed1).chapterCount, 3);
    QCOMPARE(db()->chapters(feed1).size(), 3);
    // the trimmed ones are not parsed again (notes_checked stays)
    int scanned = -1;
    waitForScan(&scanned);
    QCOMPARE(scanned, 0);
    QCOMPARE(row(notes2).chapterCount, 0);
}

// ===========================================================================
// U3: restore
// ===========================================================================
//
// Same phone: a backup is taken, later episodes (higher ids) come, the app "plays" one of them, then
// the backup is restored. Only the data side: what the player would be left with is AppCore's
// current episode (and the Archiver's copy of it), the playlist cache, the "kept" caches.

void DataTest::restore_episodeNotInBackup_noStaleState()
{
    const Show before = addShow(QStringLiteral("Before"), 2);
    const QString backup = m_core->makeBackup();
    QVERIFY(QFile::exists(backup));
    const Show later = addShow(QStringLiteral("Later"), 2);
    const int playing = int(later.episodes.at(1));
    m_core->setCurrentEpisode(playing);
    QCOMPARE(m_core->m_currentEpisode, playing);
    QCOMPARE(m_core->m_archiver->m_currentEpisode, qint64(playing));
    QVERIFY(db()->queueAdd(playing, false));
    m_core->reloadQueue();
    QVERIFY(m_core->m_queue.contains(playing));

    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QVERIFY(m_core->restoreBackup(backup));
    QVERIFY2(m_core->m_databaseError.isEmpty(), qPrintable(m_core->m_databaseError));
    QCOMPARE(db()->stats().podcasts, 1);
    QCOMPARE(row(playing).id, qint64(0));       // the episode is not in the backup
    QCOMPARE(m_core->m_currentEpisode, 0);
    QCOMPARE(m_core->m_archiver->m_currentEpisode, qint64(0));
    QVERIFY(!m_core->m_queue.contains(playing));
    // nothing refers to the episode that is gone
    QVERIFY(m_core->movePlans(0).size() == 1);
    QCOMPARE(m_core->movePlans(0).first().playing, 0);
    QVERIFY(messagesOf(messages).join(QLatin1Char('\n')).contains(QStringLiteral("Database taken over")));
    Q_UNUSED(before);
}

// control: an episode that is in the backup stays "current" (same phone: same ids)
void DataTest::restore_episodeInBackup_stays()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString backup = m_core->makeBackup();
    const int playing = int(s.episodes.at(1));
    m_core->setCurrentEpisode(playing);
    QVERIFY(m_core->restoreBackup(backup));
    QCOMPARE(m_core->m_currentEpisode, playing);
    QCOMPARE(row(playing).id, qint64(playing));
}

// A backup of ANOTHER phone: its ids are not ours, an id can exist there as a different episode.
// Found by this test (5 Dec), fixed in 417: importDatabase compares guid and feed address, not only the id.
void DataTest::restore_foreignBackupWithSameIds_currentEpisode()
{
    const Show s = addShow(QStringLiteral("Mine"), 5);
    const int playing = int(s.episodes.at(4));
    const QString playingGuid = row(playing).guid;
    const QString foreign = QDir(m_home).filePath(QStringLiteral("foreign.db"));
    {
        Database d;
        QVERIFY(d.open(foreign));
        const qint64 p = d.addPodcast(QStringLiteral("https://example.net/other.xml"), QStringLiteral("Other phone"), false);
        ParsedFeed feed;
        for (int i = 0; i < 8; ++i) {
            ParsedEpisode e;
            e.guid = QStringLiteral("other-%1").arg(i);
            e.title = QStringLiteral("Other %1").arg(i);
            e.url = QStringLiteral("https://example.net/%1.mp3").arg(i);
            e.published = 1700000000 + i;
            feed.episodes.append(e);
        }
        QVERIFY(d.applyFeed(p, feed, QString(), QString()) >= 0);
        d.close();
    }
    m_core->setCurrentEpisode(playing);
    m_core->importDatabase(foreign, false);
    QVERIFY2(m_core->m_databaseError.isEmpty(), qPrintable(m_core->m_databaseError));
    QCOMPARE(db()->stats().podcasts, 1);
    QVERIFY(row(playing).id == playing);                // the id exists there ...
    QVERIFY(row(playing).guid != playingGuid);          // ... as another episode
    QCOMPARE(m_core->m_currentEpisode, 0);
}

// "kept marks match the restored data"
void DataTest::restore_keptMarksMatchRestoredData()
{
    insertCard();
    const Show a = addShow(QStringLiteral("A"), 3);
    // ep0: kept by hand in Music; ep1: kept on the card; ep2: a plain download
    const QString keptFile = download(a.episodes.at(0), joined(musicRoot(), QStringLiteral("A")), QStringLiteral("kept.mp3"), true);
    m_core->setKeptByHand(a.episodes.at(0), true);
    const QString cardFile = download(a.episodes.at(1), joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/A")), QStringLiteral("card.mp3"));
    m_core->markCardKept(row(a.episodes.at(1)));
    download(a.episodes.at(2), joined(musicRoot(), QStringLiteral("A")), QStringLiteral("plain.mp3"));
    QVERIFY(m_core->isKept(row(a.episodes.at(0))));
    QVERIFY(m_core->isKept(row(a.episodes.at(1))));
    QVERIFY(!m_core->isKept(row(a.episodes.at(2))));
    const QString backup = m_core->makeBackup();

    // later: more marks, in the caches and in the database
    const Show b = addShow(QStringLiteral("B"), 2);
    download(b.episodes.at(0), joined(musicRoot(), QStringLiteral("B")), QStringLiteral("kept.mp3"), true);
    m_core->setKeptByHand(b.episodes.at(0), true);
    m_core->setKeptByHand(a.episodes.at(2), true);     // the plain download is kept by hand now
    db()->setArchiveFile(a.episodes.at(2), QStringLiteral("plain.mp3"));
    download(b.episodes.at(1), joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/B")), QStringLiteral("card.mp3"));
    m_core->markCardKept(row(b.episodes.at(1)));
    QCOMPARE(m_core->keptByHand().size(), 3);
    QCOMPARE(m_core->cardKept().size(), 2);
    QVERIFY(m_core->isKept(row(a.episodes.at(2))));

    QVERIFY(m_core->restoreBackup(backup));
    QVERIFY2(m_core->m_databaseError.isEmpty(), qPrintable(m_core->m_databaseError));
    QSet<qint64> wantedHand;
    wantedHand.insert(a.episodes.at(0));
    QSet<qint64> wantedCard;
    wantedCard.insert(a.episodes.at(1));
    QCOMPARE(m_core->keptByHand(), wantedHand);         // the caches are those of the restored data ...
    QCOMPARE(m_core->cardKept(), wantedCard);
    QCOMPARE(idSet(QStringLiteral("kept.byHand")), wantedHand);     // ... and so are the settings
    QCOMPARE(idSet(QStringLiteral("cards.kept")), wantedCard);
    QVERIFY(m_core->isKept(row(a.episodes.at(0))));
    QVERIFY(m_core->isKept(row(a.episodes.at(1))));
    QVERIFY(!m_core->isKept(row(a.episodes.at(2))));    // not kept in the backup: plain again
    QCOMPARE(row(a.episodes.at(2)).archiveFile, QString());
    QCOMPARE(row(a.episodes.at(0)).archiveFile, QStringLiteral("kept.mp3"));
    QCOMPARE(row(b.episodes.at(0)).id, qint64(0));
    // the files of the restored kept episodes are of course still there (a restore moves no files)
    QVERIFY(QFile::exists(keptFile));
    QVERIFY(QFile::exists(cardFile));
    // and the restored kept ones are not offered for a move; the plain one (kept only in the later state) is
    setLocation(a.id, QStringLiteral("phone"));
    const AppCore::MovePlan plan = m_core->movePlans(a.id).first();
    QStringList moving;
    for (int i = 0; i < plan.items.size(); ++i) {
        moving << plan.items.at(i).source;
    }
    QCOMPARE(moving, QStringList() << joined(musicRoot(), QStringLiteral("A/plain.mp3")));
}

void DataTest::restore_queueAndListeningStateAreTheRestoredOnes()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    QVERIFY(db()->recordPlayback(s.episodes.at(0), 0, 100, 600));
    QVERIFY(db()->markPlayed(s.episodes.at(1)));
    QVERIFY(db()->queueAdd(s.episodes.at(2), false));
    m_core->reloadQueue();
    const QString backup = m_core->makeBackup();
    // later state
    QVERIFY(db()->recordPlayback(s.episodes.at(0), 0, 500, 600));
    QVERIFY(db()->markUnplayed(s.episodes.at(1)));
    QVERIFY(db()->queueAdd(s.episodes.at(3), false));
    QVERIFY(db()->queueRemove(s.episodes.at(2)));
    m_core->reloadQueue();
    QVERIFY(m_core->m_queue.contains(int(s.episodes.at(3))));

    QVERIFY(m_core->restoreBackup(backup));
    QCOMPARE(row(s.episodes.at(0)).position, 100);
    QVERIFY(row(s.episodes.at(1)).played);
    QCOMPARE(m_core->m_queue, QSet<int>() << int(s.episodes.at(2)));
    QCOMPARE(db()->queueIds(), QList<qint64>() << s.episodes.at(2));
}

// "Restore" of the undo copy gives the state from before the restore back (also current episode logic)
void DataTest::restore_undoCopyBringsTheLaterStateBack()
{
    const Show first = addShow(QStringLiteral("First"), 2);
    const QString backup = m_core->makeBackup();
    const Show second = addShow(QStringLiteral("Second"), 2);
    QVERIFY(m_core->restoreBackup(backup));
    QCOMPARE(db()->stats().podcasts, 1);
    const QString undo = m_core->backupDirectory() + QStringLiteral("/before-restore.db");
    QVERIFY(QFile::exists(undo));
    m_core->setCurrentEpisode(int(first.episodes.at(0)));
    QVERIFY(m_core->restoreBackup(undo));
    QVERIFY2(m_core->m_databaseError.isEmpty(), qPrintable(m_core->m_databaseError));
    QCOMPARE(db()->stats().podcasts, 2);
    QCOMPARE(row(second.episodes.at(1)).id, second.episodes.at(1));
    QCOMPARE(m_core->m_currentEpisode, int(first.episodes.at(0)));
    QVERIFY(!QFile::exists(m_core->backupDirectory() + QStringLiteral("/restore-source.db")));
}

// A backup of a newer app cannot be opened: the previous data is back, no stale state
void DataTest::restore_tooNewSchema_previousDataIsBack()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    m_core->setKeptByHand(s.episodes.at(0), true);
    m_core->setCurrentEpisode(int(s.episodes.at(1)));
    const QString bad = QDir(m_home).filePath(QStringLiteral("newer-backup.db"));
    {
        Database d;
        QVERIFY(d.open(bad));
        d.close();
    }
    withRaw(bad, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("PRAGMA journal_mode=DELETE"));
        q.finish();
        q.exec(QStringLiteral("PRAGMA user_version = 99"));
    });
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->importDatabase(bad, true);
    const QString text = messagesOf(messages).join(QLatin1Char('\n'));
    QVERIFY2(text.contains(QStringLiteral("Import failed")) && text.contains(QStringLiteral("The previous data is back")),
             qPrintable(text));
    QVERIFY(db()->isOpen());
    QCOMPARE(db()->stats().podcasts, 1);
    QCOMPARE(db()->stats().episodes, 2);
    QCOMPARE(m_core->m_currentEpisode, int(s.episodes.at(1)));
    QVERIFY(m_core->keptByHand().contains(s.episodes.at(0)));
}

// A restore under a running download is refused (the ids would be those of the old database)
void DataTest::restore_refusedWhileDownloadRuns()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString backup = m_core->makeBackup();
    addShow(QStringLiteral("More"), 1);
    QVERIFY(m_core->startDownload(int(s.episodes.at(0))));     // queued in the DownloadManager
    QVERIFY(m_core->m_downloads->isBusy());
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QVERIFY(!m_core->restoreBackup(backup));
    QVERIFY(messagesOf(messages).join(QLatin1Char('\n')).contains(QStringLiteral("Please wait until updates and downloads")));
    QCOMPARE(db()->stats().podcasts, 2);        // nothing replaced
}

// ===========================================================================
// U10: interrupted downloads
// ===========================================================================
//
// "Kill the app": the database as it is on disk at that moment is copied (db, -wal, -shm) to the place of
// a second phone, whose AppCore starts on it; the first AppCore never gets to shut down for that copy.
// "Clean exit": the AppCore is destroyed (its destructor aborts the downloads with m_closing set) and a new one
// is made in the same HOME. In both cases resumeDownloads() (the app calls it 6 s after the start)
// is called by the test. The event loop does not run: the download manager queues the
// episodes but nothing reaches the network. Not testable on the desktop: "Wi-Fi only off on mobile data"
// (AppCore::onWifi() is always true with Qt 5.15; the old bearer API is only in the Qt 5.6 of the device).

void DataTest::resume_listSurvivesCleanExit()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    for (int i = 0; i < 3; ++i) {
        QVERIFY(m_core->startDownload(int(s.episodes.at(i))));
    }
    QSet<qint64> wanted;
    wanted << s.episodes.at(0) << s.episodes.at(1) << s.episodes.at(2);
    QCOMPARE(idSet(QStringLiteral("downloads.resume")), wanted);
    QCOMPARE(m_core->m_downloads->pendingIds().size(), 3);

    newCore();      // the app is closed and started again
    QCOMPARE(idSet(QStringLiteral("downloads.resume")), wanted);        // starting did not lose the list
    QVERIFY(m_core->m_downloads->pendingIds().isEmpty());
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->resumeDownloads();
    QSet<qint64> pending = m_core->m_downloads->pendingIds().toSet();
    QCOMPARE(pending, wanted);                      // all of them go on
    for (int i = 0; i < 3; ++i) {
        QVERIFY(m_core->m_downloadProgress.contains(int(s.episodes.at(i))));
    }
    QCOMPARE(idSet(QStringLiteral("downloads.resume")), wanted);        // and stay in the list until they are done
    QVERIFY2(messagesOf(messages).join(QLatin1Char('\n')).contains(QStringLiteral("3 interrupted downloads continue")),
             qPrintable(messagesOf(messages).join(QLatin1Char('\n'))));
}

void DataTest::resume_listSurvivesKill()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    QVERIFY(m_core->startDownload(int(s.episodes.at(0))));
    QVERIFY(m_core->startDownload(int(s.episodes.at(1))));
    QSet<qint64> wanted;
    wanted << s.episodes.at(0) << s.episodes.at(1);
    QCOMPARE(idSet(QStringLiteral("downloads.resume")), wanted);

    // the second phone: learn where its database lives, then put the copy there
    const QString oldHome = m_home;
    const QString oldDb = dbPath();
    m_home = m_root + QStringLiteral("/home2");
    QVERIFY(QDir().mkpath(m_home + QStringLiteral("/.config")));
    qputenv("HOME", m_home.toLocal8Bit());
    qputenv("XDG_CONFIG_HOME", (m_home + QStringLiteral("/.config")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (m_home + QStringLiteral("/.local/share")).toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (m_home + QStringLiteral("/.cache")).toLocal8Bit());
    QString newDb;
    {
        AppCore probe;
        newDb = probe.databasePath();
    }
    QVERIFY(newDb != oldDb);
    QFile::remove(newDb);
    QFile::remove(newDb + QStringLiteral("-wal"));
    QFile::remove(newDb + QStringLiteral("-shm"));
    const QStringList suffixes = QStringList() << QString() << QStringLiteral("-wal") << QStringLiteral("-shm");
    for (int i = 0; i < suffixes.size(); ++i) {
        if (QFile::exists(oldDb + suffixes.at(i))) {
            QVERIFY(QFile::copy(oldDb + suffixes.at(i), newDb + suffixes.at(i)));
        }
    }
    std::unique_ptr<AppCore> killed(std::move(m_core));     // never closed before the copy was taken; kept for the end
    newCore();
    QCOMPARE(m_core->m_database->stats().episodes, 2);
    QCOMPARE(idSet(QStringLiteral("downloads.resume")), wanted);
    m_core->resumeDownloads();
    QCOMPARE(m_core->m_downloads->pendingIds().toSet(), wanted);
    Q_UNUSED(oldHome);
}

// The card is not there (or any other refusal): the entry stays in the list for the next start;
// the others go on
void DataTest::resume_cardMissing_entriesStay()
{
    const Show onCard = addShow(QStringLiteral("OnCard"), 2);
    const Show onPhone = addShow(QStringLiteral("OnPhone"), 1);
    setLocation(onCard.id, QStringLiteral("card"));
    // the list as the app wrote it when it was killed
    m_core->m_resumable.insert(int(onCard.episodes.at(0)));
    m_core->m_resumable.insert(int(onCard.episodes.at(1)));
    m_core->m_resumable.insert(int(onPhone.episodes.at(0)));
    m_core->saveResumable();
    newCore();      // no card inserted
    m_core->resumeDownloads();
    QSet<qint64> wanted;
    wanted << onCard.episodes.at(0) << onCard.episodes.at(1) << onPhone.episodes.at(0);
    QCOMPARE(idSet(QStringLiteral("downloads.resume")), wanted);        // nothing was dropped
    QCOMPARE(m_core->m_downloads->pendingIds().toSet(), QSet<qint64>() << onPhone.episodes.at(0));
    // a card is inserted: still nothing is dropped (here its start is refused for lack of room: the test's
    // "card" is a folder, not a mount point, which DownloadManager::freeBytesAt needs - so a start on a card
    // cannot be tested; the refusal is "any other refusal", which must keep the entry too)
    insertCard();
    m_core->resumeDownloads();
    QCOMPARE(idSet(QStringLiteral("downloads.resume")), wanted);
    QCOMPARE(m_core->m_downloads->pendingIds().toSet(), QSet<qint64>() << onPhone.episodes.at(0));
}

// control: what the user cancels is not resumed
void DataTest::resume_cancelledOneIsForgotten()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    QVERIFY(m_core->startDownload(int(s.episodes.at(0))));
    QVERIFY(m_core->startDownload(int(s.episodes.at(1))));
    m_core->cancelDownload(int(s.episodes.at(0)));
    QTRY_COMPARE_WITH_TIMEOUT(idSet(QStringLiteral("downloads.resume")), QSet<qint64>() << s.episodes.at(1), 5000);
    newCore();
    m_core->resumeDownloads();
    QCOMPARE(m_core->m_downloads->pendingIds().toSet(), QSet<qint64>() << s.episodes.at(1));
}

// ===========================================================================
// L3: gPodder import
// ===========================================================================
//
// database.minidb of gpodder-sailfish: SQLite with PodcastChannel and PodcastEpisode (made by minidb).
// Written here from the column names the importer reads; "old" lacks the columns minidb added later.
// What this does not prove: that a file of the real gPodder has exactly these columns and value types
// (and the file picker of the device, which is the other half of L3, is QML).

QString DataTest::makeGpodder(const QString &path, bool old)
{
    QFile::remove(path);
    withRaw(path, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        const auto run = [&](const QString &sql) { QVERIFY2(q.exec(sql), qPrintable(sql + q.lastError().text())); };
        if (old) {
            run(QStringLiteral("CREATE TABLE PodcastChannel (id INTEGER PRIMARY KEY, url TEXT, title TEXT, link TEXT,"
                               " description TEXT, cover_url TEXT)"));
            run(QStringLiteral("CREATE TABLE PodcastEpisode (id INTEGER PRIMARY KEY, podcast_id INTEGER, guid TEXT, url TEXT,"
                               " title TEXT, description TEXT, link TEXT, mime_type TEXT, file_size INTEGER, published INTEGER,"
                               " total_time INTEGER, current_position INTEGER, is_new INTEGER)"));
        } else {
            run(QStringLiteral("CREATE TABLE PodcastChannel (id INTEGER PRIMARY KEY, url TEXT, title TEXT, link TEXT,"
                               " description TEXT, cover_url TEXT, section TEXT, auth_username TEXT, pause_subscription INTEGER)"));
            run(QStringLiteral("CREATE TABLE PodcastEpisode (id INTEGER PRIMARY KEY, podcast_id INTEGER, guid TEXT, url TEXT,"
                               " title TEXT, description TEXT, description_html TEXT, link TEXT, mime_type TEXT, file_size INTEGER,"
                               " published INTEGER, total_time INTEGER, current_position INTEGER, current_position_updated INTEGER,"
                               " last_playback INTEGER, is_new INTEGER, chapters TEXT, episode_art_url TEXT)"));
        }
        // Podcasts: 1 new (A), 2 already subscribed in Sailcast (B), 3 without an address (skipped)
        if (old) {
            run(QStringLiteral("INSERT INTO PodcastChannel VALUES (1, 'https://gpodder.example/a.xml', 'Show A', 'https://a.example', 'About A', 'https://a.example/c.jpg')"));
            run(QStringLiteral("INSERT INTO PodcastChannel VALUES (2, 'https://example.org/b.xml', 'Show B', '', '', '')"));
            run(QStringLiteral("INSERT INTO PodcastChannel VALUES (3, '', 'No address', '', '', '')"));
        } else {
            run(QStringLiteral("INSERT INTO PodcastChannel VALUES (1, 'https://gpodder.example/a.xml', 'Show A', 'https://a.example', 'About A', 'https://a.example/c.jpg', 'News', 'alice', 0)"));
            run(QStringLiteral("INSERT INTO PodcastChannel VALUES (2, 'https://example.org/b.xml', 'Show B', '', '', '', '', '', 1)"));
            run(QStringLiteral("INSERT INTO PodcastChannel VALUES (3, '', 'No address', '', '', '', '', '', 0)"));
        }
        // Episodes. A: a1 played (is_new 0), a2 in progress, a3 finished by its position (is_new 1, 2995 of 3000),
        // a4 unplayed (with 2 chapters, one without a title), a5 empty guid (the address is the guid).
        // B: b1 known in Sailcast (guid "b-known"): played in gPodder; b2 new, unplayed. Orphan: podcast 99.
        const QString chapters = QStringLiteral("[{\"start\":0,\"title\":\"One\"},{\"start\":62.5,\"title\":\"Two\",\"href\":\"https://x.example\"},{\"start\":90,\"title\":\"\"}]");
        struct E { int id; int podcast; const char *guid; const char *url; int total; int position; int isNew; };
        const E list[] = {
            {1, 1, "a1", "https://gpodder.example/a1.mp3", 3000, 0, 0},
            {2, 1, "a2", "https://gpodder.example/a2.mp3", 3000, 300, 1},
            {3, 1, "a3", "https://gpodder.example/a3.mp3", 3000, 2995, 1},
            {4, 1, "a4", "https://gpodder.example/a4.mp3", 3000, 0, 1},
            {5, 1, "", "https://gpodder.example/a5.mp3", 3000, 0, 1},
            {6, 2, "b-known", "https://example.org/b1.mp3", 1000, 0, 0},
            {7, 2, "b2", "https://example.org/b2.mp3", 1000, 0, 1},
            {8, 99, "orphan", "https://example.org/o.mp3", 1000, 0, 1},
        };
        for (unsigned i = 0; i < sizeof(list) / sizeof(list[0]); ++i) {
            const E &e = list[i];
            const QString common = QStringLiteral("%1, %2, '%3', '%4', 'T%1', 'plain notes'").arg(e.id).arg(e.podcast)
                    .arg(QLatin1String(e.guid), QLatin1String(e.url));
            if (old) {
                run(QStringLiteral("INSERT INTO PodcastEpisode VALUES (%1, '', 'audio/mpeg', 1234, %2, %3, %4, %5)")
                    .arg(common).arg(1700000000 + e.id * 100).arg(e.total).arg(e.position).arg(e.isNew));
            } else {
                run(QStringLiteral("INSERT INTO PodcastEpisode VALUES (%1, '<p>html</p>', '', 'audio/mpeg', 1234, %2, %3, %4, %5, %6, %7, '%8', '')")
                    .arg(common).arg(1700000000 + e.id * 100).arg(e.total).arg(e.position)
                    .arg(e.position > 0 ? 1700500000 + e.id : 0).arg(e.position > 0 ? 1700500000 + e.id : 0).arg(e.isNew)
                    .arg(e.id == 4 ? chapters : QStringLiteral("[]")));
            }
        }
    });
    return path;
}

void DataTest::gpodder_current_numbersAndState()
{
    // Show B is subscribed in Sailcast with one of its episodes, unplayed
    const qint64 b = db()->addPodcast(QStringLiteral("https://example.org/b.xml"), QStringLiteral("Show B"), false);
    ParsedFeed feed;
    ParsedEpisode known;
    known.guid = QStringLiteral("b-known");
    known.title = QStringLiteral("Known");
    known.url = QStringLiteral("https://example.org/b1.mp3");
    known.published = 1;
    feed.episodes.append(known);
    QVERIFY(db()->applyFeed(b, feed, QString(), QString()) >= 0);

    const QString file = makeGpodder(QDir(m_home).filePath(QStringLiteral("database.minidb")), false);
    QVERIFY(!QTest::currentTestFailed());
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->importGpodder(file);
    const QString text = messagesOf(messages).join(QLatin1Char('\n'));
    // 1 podcast new, 1 existing; episodes: a1..a5 + b2 added (6) + b-known merged (1) = 7;
    // played: a1, a3 (by position), b-known = 3; in progress: a2 = 1
    QVERIFY2(text.contains(QStringLiteral("gPodder: 1 podcasts added, 7 episodes, 3 played, 1 in progress")), qPrintable(text));

    const qint64 a = db()->findPodcast(QStringLiteral("https://gpodder.example/a.xml"));
    QVERIFY(a > 0);
    QCOMPARE(db()->podcast(a).title, QStringLiteral("Show A"));
    QCOMPARE(db()->stats().podcasts, 2);                    // "No address" is not taken over
    const auto ep = [&](const char *guid) { return db()->episode(db()->findEpisodeByGuid(a, QLatin1String(guid))); };
    QVERIFY(ep("a1").played);
    QCOMPARE(ep("a1").position, 0);
    QVERIFY(!ep("a2").played);
    QCOMPARE(ep("a2").position, 300);
    QVERIFY(ep("a2").inProgress());
    QVERIFY(ep("a3").played);               // 2995 of 3000: finished
    QCOMPARE(ep("a3").position, 0);
    QVERIFY(!ep("a4").played);
    QCOMPARE(ep("a4").position, 0);
    QCOMPARE(ep("a4").chapterCount, 2);     // the chapter without a title is dropped
    const QList<ParsedChapter> chapters = db()->chapters(ep("a4").id);
    QCOMPARE(chapters.size(), 2);
    QCOMPARE(chapters.at(1).startMs, qint64(62500));
    QCOMPARE(chapters.at(1).href, QStringLiteral("https://x.example"));
    QCOMPARE(ep("a2").duration, 3000);
    // the empty guid became the address
    const EpisodeRow noGuid = db()->episode(db()->findEpisodeByGuid(a, QStringLiteral("https://gpodder.example/a5.mp3")));
    QVERIFY(noGuid.id > 0);
    // the known episode of B: state merged, no second row
    const qint64 knownId = db()->findEpisodeByGuid(b, QStringLiteral("b-known"));
    QVERIFY(row(knownId).played);
    QCOMPARE(db()->episodes(b).size(), 2);  // b-known and b2; the orphan is nowhere
    QCOMPARE(byGuid(QStringLiteral("orphan")), qint64(-1));
    QVERIFY(!row(db()->findEpisodeByGuid(b, QStringLiteral("b2"))).played);
}

void DataTest::gpodder_old_withoutLaterColumns()
{
    const qint64 b = db()->addPodcast(QStringLiteral("https://example.org/b.xml"), QStringLiteral("Show B"), false);
    ParsedFeed feed;
    ParsedEpisode known;
    known.guid = QStringLiteral("b-known");
    known.title = QStringLiteral("Known");
    known.url = QStringLiteral("https://example.org/b1.mp3");
    known.published = 1;
    feed.episodes.append(known);
    QVERIFY(db()->applyFeed(b, feed, QString(), QString()) >= 0);

    const QString file = makeGpodder(QDir(m_home).filePath(QStringLiteral("old.minidb")), true);
    QVERIFY(!QTest::currentTestFailed());
    const GpodderImportResult r = GpodderImport::run(db(), file);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.podcastsAdded, 1);
    QCOMPARE(r.podcastsExisting, 1);
    QCOMPARE(r.episodesAdded, 6);
    QCOMPARE(r.episodesMerged, 1);
    QCOMPARE(r.played, 3);
    QCOMPARE(r.inProgress, 1);
    const qint64 a = db()->findPodcast(QStringLiteral("https://gpodder.example/a.xml"));
    QVERIFY(a > 0);
    QCOMPARE(db()->podcast(a).title, QStringLiteral("Show A"));
    const auto ep = [&](const char *guid) { return db()->episode(db()->findEpisodeByGuid(a, QLatin1String(guid))); };
    QCOMPARE(ep("a2").position, 300);
    QVERIFY(ep("a1").played);
    QVERIFY(ep("a3").played);
    QCOMPARE(ep("a4").chapterCount, 0);     // no chapters column in the old file
    QVERIFY(row(db()->findEpisodeByGuid(b, QStringLiteral("b-known"))).played);
}

// Found by this test (5 Dec), fixed in 417: an old file's "in progress" episode that Sailcast already knows
// was counted but its position not taken over (no current_position_updated: 0 > 0 is false). Now the position
// counts as newer than one Sailcast never stored a time for.
void DataTest::gpodder_olderWithoutPositionTime_mergedPosition()
{
    const qint64 b = db()->addPodcast(QStringLiteral("https://example.org/b.xml"), QStringLiteral("Show B"), false);
    ParsedFeed feed;
    ParsedEpisode known;
    known.guid = QStringLiteral("b-known");
    known.title = QStringLiteral("Known");
    known.url = QStringLiteral("https://example.org/b1.mp3");
    known.published = 1;
    feed.episodes.append(known);
    QVERIFY(db()->applyFeed(b, feed, QString(), QString()) >= 0);
    const QString file = QDir(m_home).filePath(QStringLiteral("old2.minidb"));
    withRaw(file, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("CREATE TABLE PodcastChannel (id INTEGER PRIMARY KEY, url TEXT, title TEXT)"));
        q.exec(QStringLiteral("CREATE TABLE PodcastEpisode (id INTEGER PRIMARY KEY, podcast_id INTEGER, guid TEXT, url TEXT,"
                              " title TEXT, total_time INTEGER, current_position INTEGER, is_new INTEGER)"));
        q.exec(QStringLiteral("INSERT INTO PodcastChannel VALUES (1, 'https://example.org/b.xml', 'Show B')"));
        q.exec(QStringLiteral("INSERT INTO PodcastEpisode VALUES (1, 1, 'b-known', 'https://example.org/b1.mp3', 'Known', 1000, 400, 1)"));
    });
    const GpodderImportResult r = GpodderImport::run(db(), file);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.episodesMerged, 1);
    QCOMPARE(r.inProgress, 1);              // the message says: one in progress ...
    const EpisodeRow merged = row(db()->findEpisodeByGuid(b, QStringLiteral("b-known")));
    QVERIFY(!merged.played);
    QCOMPARE(merged.position, 400);         // ... and it is stored
}

void DataTest::gpodder_twiceDoesNotDuplicate()
{
    const QString file = makeGpodder(QDir(m_home).filePath(QStringLiteral("database.minidb")), false);
    QVERIFY(!QTest::currentTestFailed());
    const GpodderImportResult first = GpodderImport::run(db(), file);
    QVERIFY2(first.ok, qPrintable(first.error));
    QCOMPARE(first.podcastsAdded, 2);
    QCOMPARE(first.episodesAdded, 7);
    const int episodes = db()->stats().episodes;
    const GpodderImportResult second = GpodderImport::run(db(), file);
    QVERIFY2(second.ok, qPrintable(second.error));
    QCOMPARE(second.podcastsAdded, 0);
    QCOMPARE(second.podcastsExisting, 2);
    QCOMPARE(second.episodesAdded, 0);
    QCOMPARE(second.episodesMerged, 7);
    QCOMPARE(db()->stats().episodes, episodes);
    QCOMPARE(db()->stats().podcasts, 2);
    const qint64 a = db()->findPodcast(QStringLiteral("https://gpodder.example/a.xml"));
    QCOMPARE(db()->episode(db()->findEpisodeByGuid(a, QStringLiteral("a2"))).position, 300);
}

void DataTest::gpodder_notGpodderOrMissing()
{
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    // an SQLite file that is not gPodder's
    const QString other = QDir(m_home).filePath(QStringLiteral("other.db"));
    withRaw(other, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("CREATE TABLE x (a)"));
    });
    m_core->importGpodder(other);
    m_core->importGpodder(QDir(m_home).filePath(QStringLiteral("missing.minidb")));
    // a text file
    const QString text = touch(QDir(m_home).filePath(QStringLiteral("text.minidb")), "not a database at all, just text, longer than 16 bytes");
    m_core->importGpodder(text);
    const QStringList list = messagesOf(messages);
    QCOMPARE(list.size(), 3);
    for (int i = 0; i < list.size(); ++i) {
        QVERIFY2(list.at(i).startsWith(QStringLiteral("Import failed")), qPrintable(list.at(i)));
    }
    QVERIFY(list.at(0).contains(QStringLiteral("Not a valid gPodder database")));   // (422) the friendly text
    QCOMPARE(db()->stats().podcasts, 0);
}

// "The file is opened read-only"
void DataTest::gpodder_sourceFileIsNotChanged()
{
    const QString file = makeGpodder(QDir(m_home).filePath(QStringLiteral("database.minidb")), false);
    QVERIFY(!QTest::currentTestFailed());
    const QByteArray before = fileBytes(file);
    QVERIFY(GpodderImport::run(db(), file).ok);
    QCOMPARE(fileBytes(file), before);
    QVERIFY(!QFile::exists(file + QStringLiteral("-journal")));
    QVERIFY(!QFile::exists(file + QStringLiteral("-wal")));
}

// ===========================================================================
// Q10-Q12: "N downloads are not at the chosen place"
// ===========================================================================
//
// The line on the podcast settings page is QML (PodcastSettingsPage.qml: misplacedInfo adds up
// misplacedDownloads(podcastId); the row is visible with count > 0 or blocked, tappable only with
// count > 0 of unblocked entries). Tested: what AppCore delivers to it, and the real move.

void DataTest::misplaced_cardChosenDownloadsOnPhone()
{
    insertCard();
    const Show s = addShow(QStringLiteral("Show"), 3);
    for (int i = 0; i < 3; ++i) {
        download(s.episodes.at(i), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("e%1.mp3").arg(i));
    }
    // location "phone" (the default): nothing is misplaced
    QVERIFY(m_core->misplacedDownloads(int(s.id)).isEmpty());
    // Q10: the location is the card now (not moved yet)
    setLocation(s.id, QStringLiteral("card"));
    const QVariantList list = m_core->misplacedDownloads(int(s.id));
    QCOMPARE(list.size(), 1);
    const QVariantMap entry = list.first().toMap();
    QCOMPARE(entry.value(QStringLiteral("podcastId")).toInt(), int(s.id));
    QCOMPARE(entry.value(QStringLiteral("count")).toInt(), 3);
    QCOMPARE(entry.value(QStringLiteral("blocked")).toString(), QString());      // tappable: the dialog can move them
    QCOMPARE(entry.value(QStringLiteral("target")).toString(), QStringLiteral("card"));
    QVERIFY(entry.value(QStringLiteral("bytes")).toDouble() > 0);
    // the dialog's own plan has the items
    QCOMPARE(m_core->movePlans(s.id).first().items.size(), 3);
}

// Q12: location "memory card", downloads on the phone, card out: counted, but blocked ("cardMissing"),
// so the row says moving is not possible and is not tappable; a move cannot be started
void DataTest::misplaced_cardMissing_blockedNotMovable()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString f0 = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("e0.mp3"));
    const QString f1 = download(s.episodes.at(1), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("e1.mp3"));
    setLocation(s.id, QStringLiteral("card"));
    // (no card at all, and a card that was there and is gone)
    for (int round = 0; round < 2; ++round) {
        if (round == 1) {
            insertCard();
            removeCardEntries();
        }
        const QVariantList list = m_core->misplacedDownloads(int(s.id));
        QCOMPARE(list.size(), 1);
        const QVariantMap entry = list.first().toMap();
        QCOMPARE(entry.value(QStringLiteral("count")).toInt(), 2);
        QCOMPARE(entry.value(QStringLiteral("blocked")).toString(), QStringLiteral("cardMissing"));
        QVERIFY(m_core->movePlans(s.id).first().items.isEmpty());
        QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
        QVERIFY(!m_core->startMove(QVariantList() << int(s.id)));
        QVERIFY(!m_core->m_mover->isRunning());
        QVERIFY(QFile::exists(f0) && QFile::exists(f1));
    }
}

// Q11: after the move the line is gone; the files are where the plan said
void DataTest::misplaced_afterTheMove_gone()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    QStringList sources;
    for (int i = 0; i < 3; ++i) {
        sources << download(s.episodes.at(i), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("e%1.mp3").arg(i));
    }
    setLocation(s.id, QStringLiteral("music"));
    QCOMPARE(m_core->misplacedDownloads(int(s.id)).size(), 1);
    QCOMPARE(m_core->misplacedDownloads(int(s.id)).first().toMap().value(QStringLiteral("count")).toInt(), 3);
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->startMove(QVariantList() << int(s.id)));
    QVERIFY2(waitForMove(finished), "the move did not finish");
    QVERIFY(m_core->misplacedDownloads(int(s.id)).isEmpty());
    QVERIFY(m_core->misplacedDownloads(0).isEmpty());
    for (int i = 0; i < 3; ++i) {
        const EpisodeRow e = row(s.episodes.at(i));
        QVERIFY(e.downloaded);
        QVERIFY2(inside(e.downloadPath, musicRoot()), qPrintable(e.downloadPath));
        QVERIFY(QFile::exists(e.downloadPath));
        QVERIFY(!QFile::exists(sources.at(i)));
    }
}

// control: downloads at the target, kept ones and the one in the player are no "misplaced" line
void DataTest::misplaced_playedNothingToCountWhenAtTarget()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    setLocation(s.id, QStringLiteral("phone"));
    download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    download(s.episodes.at(1), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("b.mp3"), true);     // kept, in Music
    m_core->setKeptByHand(s.episodes.at(1), true);
    QVERIFY(m_core->misplacedDownloads(int(s.id)).isEmpty());
    download(s.episodes.at(2), joined(musicRoot(), QStringLiteral("Show")), QStringLiteral("c.mp3"));
    QCOMPARE(m_core->misplacedDownloads(int(s.id)).size(), 1);      // would be moved to the phone ...
    m_core->setCurrentEpisode(int(s.episodes.at(2)));       // ... but it is in the player: not moved, not counted
    QVERIFY(m_core->misplacedDownloads(int(s.id)).isEmpty());
    QCOMPARE(m_core->movePlans(s.id).first().playing, 1);
}

// ===========================================================================
// S1: playlist after a move
// ===========================================================================
//
// What can be tested: the order of the work (a podcast whose folder changed during a move is written after the move),
// and that the playlist of the moved podcast lists the files in the new folder. NOT tested: the cover (folder.jpg is
// fetched over the network and scaled in a worker), the card's fsync timing, the log line "TIMING folders".

// The spy is made before startMove(): the end of the move is delivered by the event loop
bool DataTest::waitForMove(QSignalSpy &spy)
{
    return spy.count() > 0 || spy.wait(15000);
}

QStringList DataTest::playlists(const QString &folder) const
{
    return QDir(folder).entryList(QStringList() << QStringLiteral("*.m3u8"), QDir::Files);
}

void DataTest::folders_otherPodcastDuringMove_writtenAfterMove()
{
    // A: its downloads are in Music already; B: moved from the phone to Music
    const Show a = addShow(QStringLiteral("Show A"), 1);
    const Show b = addShow(QStringLiteral("Show B"), 2);
    setLocation(a.id, QStringLiteral("music"));
    setLocation(b.id, QStringLiteral("music"));
    const QString folderA = joined(musicRoot(), QStringLiteral("Show A"));
    download(a.episodes.at(0), folderA, QStringLiteral("a0.mp3"));
    for (int i = 0; i < 2; ++i) {
        download(b.episodes.at(i), joined(phoneDownloads(), QStringLiteral("Show B")), QStringLiteral("b%1.mp3").arg(i));
    }
    // AppCore's start marked "all podcasts" and started the folder timer; for this test only what happens during
    // and after the move may start it (and its 60 s of quiet are shortened)
    m_core->m_metadataTimer->stop();
    m_core->m_extrasAll = false;
    m_core->m_extrasDirty.clear();
    m_core->m_metadataTimer->setInterval(50);
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->startMove(QVariantList() << int(b.id)));
    QVERIFY(m_core->m_mover->isRunning());
    // "a moment later": the download of A has just finished, the folder timer would fire - during the move
    m_core->markFoldersChanged(a.id);
    QVERIFY(m_core->m_foldersAfterMove);                // put off to the end of the move
    QVERIFY(m_core->m_extrasDirty.contains(a.id));
    QVERIFY(playlists(folderA).isEmpty());
    QVERIFY2(waitForMove(finished), "the move did not finish");
    // after the move the playlist and the cover work of A comes by itself
    QTRY_VERIFY_WITH_TIMEOUT(!playlists(folderA).isEmpty(), 10000);
    const QString list = QString::fromUtf8(fileBytes(joined(folderA, playlists(folderA).first())));
    QVERIFY2(list.startsWith(QStringLiteral("#EXTM3U")), qPrintable(list));
    QVERIFY(list.contains(QStringLiteral("# Sailcast")));
    QVERIFY(list.contains(QStringLiteral("a0.mp3")));
    QVERIFY(!m_core->m_extrasDirty.contains(a.id));
    // the steps go on until every queued podcast is done (the playlist is written in the last step of A)
    QTRY_VERIFY_WITH_TIMEOUT(m_core->m_extrasQueue.isEmpty() && !m_core->m_folderExtras->updateBusy(), 10000);
}

void DataTest::folders_movedPodcastGetsPlaylistInNewFolder()
{
    const Show b = addShow(QStringLiteral("Show B"), 2);
    setLocation(b.id, QStringLiteral("music"));
    for (int i = 0; i < 2; ++i) {
        download(b.episodes.at(i), joined(phoneDownloads(), QStringLiteral("Show B")), QStringLiteral("b%1.mp3").arg(i));
    }
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->startMove(QVariantList() << int(b.id)));
    QVERIFY2(waitForMove(finished), "the move did not finish");
    const QString moved = QFileInfo(row(b.episodes.at(0)).downloadPath).absolutePath();
    QVERIFY(inside(moved, musicRoot()));
    // the tail (one podcast per event loop pass) writes the playlist of the moved podcast
    QTRY_VERIFY_WITH_TIMEOUT(!playlists(moved).isEmpty() && m_core->m_tailPodcasts.isEmpty(), 10000);
    const QString list = QString::fromUtf8(fileBytes(joined(moved, playlists(moved).first())));
    QVERIFY2(list.startsWith(QStringLiteral("#EXTM3U")), qPrintable(list));
    for (int i = 0; i < 2; ++i) {
        QVERIFY2(list.contains(QFileInfo(row(b.episodes.at(i)).downloadPath).fileName()), qPrintable(list));
    }
    // the old folder on the phone is gone with its last file
    QTRY_VERIFY_WITH_TIMEOUT(!QDir(joined(phoneDownloads(), QStringLiteral("Show B"))).exists(), 10000);
}


// ===========================================================================
// L4 (419): the downloaded files of gPodder
// ===========================================================================
//
// The gPodder database is written here from the column names the scan reads
// (PodcastChannel.download_folder, PodcastEpisode.download_filename, state 1 = downloaded, archive, file_size).
// The folder is a normal folder: on the device Sailcast may read Downloads, Music, Videos and the card.

QString DataTest::makeGpodderFiles(const QString &path, const QString &url, const QString &folder, const QList<GpEntry> &entries)
{
    QFile::remove(path);
    withRaw(path, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        const auto run = [&](const QString &sql) { QVERIFY2(q.exec(sql), qPrintable(sql + q.lastError().text())); };
        run(QStringLiteral("CREATE TABLE PodcastChannel (id INTEGER PRIMARY KEY, url TEXT, title TEXT, download_folder TEXT)"));
        run(QStringLiteral("CREATE TABLE PodcastEpisode (id INTEGER PRIMARY KEY, podcast_id INTEGER, guid TEXT, url TEXT, title TEXT,"
                           " file_size INTEGER, state INTEGER, archive INTEGER, download_filename TEXT)"));
        run(QStringLiteral("INSERT INTO PodcastChannel VALUES (1, '%1', 'Show', '%2')").arg(url, folder));
        run(QStringLiteral("INSERT INTO PodcastChannel VALUES (2, 'https://unknown.example/feed.xml', 'Other', 'Other')"));
        int id = 0;
        for (int i = 0; i < entries.size(); ++i) {
            const GpEntry &e = entries.at(i);
            run(QStringLiteral("INSERT INTO PodcastEpisode VALUES (%1, 1, '%2', 'https://x.example/%3', 'T%1', %4, %5, %6, '%7')")
                .arg(++id).arg(e.guid).arg(id).arg(e.expected).arg(e.state).arg(e.archive).arg(e.name));
        }
        run(QStringLiteral("INSERT INTO PodcastEpisode VALUES (%1, 2, 'foreign', 'https://x.example/f', 'Foreign', 100, 1, 0, 'f.mp3')").arg(++id));
    });
    return path;
}

void DataTest::gfiles_scan_withAndWithoutSubfolder()
{
    const Show s = addShow(QStringLiteral("Show"), 6);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    touch(joined(base, QStringLiteral("Folder/a0.mp3")), QByteArray(100, 'a'));     // found in its folder
    touch(joined(base, QStringLiteral("a1.mp3")), QByteArray(100, 'b'));            // found flat
    touch(joined(base, QStringLiteral("Folder/a3.mp3")), QByteArray(50, 'c'));      // size differs
    touch(joined(base, QStringLiteral("Folder/a4.mp3")), QByteArray());             // empty = missing
    download(s.episodes.at(5), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("have.mp3"));
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 2), QStringLiteral("a2.mp3"), 100, 1, 0}       // no file
        << GpEntry{guidOf(s.id, 3), QStringLiteral("a3.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 4), QStringLiteral("a4.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 5), QStringLiteral("have.mp3"), 100, 1, 0}      // downloaded in Sailcast already
        << GpEntry{QStringLiteral("not-downloaded"), QStringLiteral("zz.mp3"), 100, 0, 0});   // state 0: not listed
    const GpodderFilesReport r = GpodderFiles::scan(db(), file, base);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.total, 7);           // six of Show and the one of the unknown podcast (state 1)
    QCOMPARE(r.found, 2);
    QCOMPARE(r.sizeDiffers, 1);
    QCOMPARE(r.missing, 2);
    QCOMPARE(r.alreadyHere, 1);
    QCOMPARE(r.unknown, 1);
    QCOMPARE(r.usable(), 3);
    QCOMPARE(r.usableBytes, qint64(250));
    QVERIFY(r.suggestedBase.isEmpty());
    const QVariantMap map = m_core->gpodderFilesReport(file, base);
    QVERIFY(map.value(QStringLiteral("ok")).toBool());
    QCOMPARE(map.value(QStringLiteral("usable")).toInt(), 3);
    QCOMPARE(map.value(QStringLiteral("missingTitles")).toStringList().size(), 2);
    // nothing changed
    QVERIFY(!row(s.episodes.at(0)).downloaded);
    QVERIFY(QFile::exists(joined(base, QStringLiteral("Folder/a0.mp3"))));
}

void DataTest::gfiles_scan_unsafeNamesNeverLeaveTheFolder()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    QDir().mkpath(joined(base, QStringLiteral("Folder")));
    touch(joined(m_home, QStringLiteral("Downloads/secret.mp3")), QByteArray(10, 's'));     // outside the folder
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("../.."), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("../secret.mp3"), 10, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("sub/x.mp3"), 10, 1, 0});
    const GpodderFilesReport r = GpodderFiles::scan(db(), file, base);
    QVERIFY(r.ok);
    QCOMPARE(r.usable(), 0);
    QCOMPARE(r.missing, 2);
    QVERIFY(GpodderFiles::safeName(QStringLiteral("Folder name – ä.mp3")));
    QVERIFY(!GpodderFiles::safeName(QStringLiteral("..")));
    QVERIFY(!GpodderFiles::safeName(QStringLiteral("a/b")));
    QVERIFY(!GpodderFiles::safeName(QString()));
}

// (421) The walk: hits by count, never into hidden folders or along links,
// not deeper than three levels, every folder once
void DataTest::gfiles_findBases_depthHiddenLinks()
{
    const QString r = joined(m_home, QStringLiteral("Root"));
    QDir().mkpath(joined(r, QStringLiteral("a/b/gpodder/F1")));
    QDir().mkpath(joined(r, QStringLiteral("a/b/gpodder/F2")));
    QDir().mkpath(joined(r, QStringLiteral("x/F1")));
    QDir().mkpath(joined(r, QStringLiteral(".hidden/gpodder/F1")));
    QDir().mkpath(joined(r, QStringLiteral("1/2/3/4/F1")));         // base 4 levels down
    QVERIFY(QFile::link(joined(r, QStringLiteral("a")), joined(r, QStringLiteral("link"))));
    const QSet<QString> folders = QSet<QString>() << QStringLiteral("F1") << QStringLiteral("F2");
    const QStringList bases = GpodderFiles::findBases(QStringList() << r, folders);
    QCOMPARE(bases, QStringList() << joined(r, QStringLiteral("a/b/gpodder")) << joined(r, QStringLiteral("x")));
    // the same root twice, and a root inside another: listed once
    QCOMPARE(GpodderFiles::findBases(QStringList() << r << r << joined(r, QStringLiteral("x")), folders), bases);
    QVERIFY(GpodderFiles::findBases(QStringList() << r, QSet<QString>()).isEmpty());
    // (review) a folder chosen by hand below a root gets its own depth: the deep one is found
    QCOMPARE(GpodderFiles::findBases(QStringList() << joined(r, QStringLiteral("1/2")) << r, folders),
             QStringList() << joined(r, QStringLiteral("a/b/gpodder")) << joined(r, QStringLiteral("1/2/3/4"))
                           << joined(r, QStringLiteral("x")));
    // cancelled: nothing
    std::atomic<bool> cancel(true);
    QVERIFY(GpodderFiles::findBases(QStringList() << r, folders, 3, 20000, &cancel).isEmpty());
}

// (421) Downloads, the card and a flat copy in Music: one place per folder,
// a place with only files of a place above left out, the rest "not found"
void DataTest::gfiles_search_placesDuplicatesNotFound()
{
    const Show s = addShow(QStringLiteral("Show"), 5);
    const QString card = insertCard(QStringLiteral("SD"));
    const QString downloads = joined(m_home, QStringLiteral("Downloads/gpodder"));
    touch(joined(downloads, QStringLiteral("Folder/a0.mp3")), QByteArray(100, 'a'));
    touch(joined(downloads, QStringLiteral("Folder/a1.mp3")), QByteArray(100, 'b'));
    touch(joined(card, QStringLiteral("Podcasts/gpodder/Folder/a1.mp3")), QByteArray(100, 'b'));
    touch(joined(card, QStringLiteral("Podcasts/gpodder/Folder/a2.mp3")), QByteArray(100, 'c'));
    touch(joined(card, QStringLiteral("old/Folder/a0.mp3")), QByteArray(100, 'a'));    // only a copy of above
    touch(joined(m_home, QStringLiteral("Music/a3.mp3")), QByteArray(100, 'd'));       // flat
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 2), QStringLiteral("a2.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 3), QStringLiteral("a3.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 4), QStringLiteral("a4.mp3"), 100, 1, 0});
    QSignalSpy changed(m_core.get(), SIGNAL(gpodderSearchChanged()));
    m_core->gpodderFilesSearch(file, QString());
    QVERIFY(m_core->gpodderSearch().value(QStringLiteral("running")).toBool());
    QTRY_VERIFY_WITH_TIMEOUT(m_core->gpodderSearch().value(QStringLiteral("done")).toBool(), 5000);
    const QVariantMap search = m_core->gpodderSearch();
    QVERIFY2(search.value(QStringLiteral("error")).toString().isEmpty(), qPrintable(search.value(QStringLiteral("error")).toString()));
    QCOMPARE(search.value(QStringLiteral("total")).toInt(), 6);         // with the foreign one
    QCOMPARE(search.value(QStringLiteral("unknown")).toInt(), 1);
    QCOMPARE(search.value(QStringLiteral("notFound")).toInt(), 1);      // a4
    const QVariantList locations = search.value(QStringLiteral("locations")).toList();
    QStringList places;
    for (int i = 0; i < locations.size(); ++i) {
        places << locations.at(i).toMap().value(QStringLiteral("place")).toString();
    }
    QCOMPARE(places, QStringList() << QStringLiteral("~/Downloads/gpodder")
                                   << QStringLiteral("Memory card: Podcasts/gpodder") << QStringLiteral("~/Music"));
    const QVariantMap onCard = locations.at(1).toMap();
    QCOMPARE(onCard.value(QStringLiteral("base")).toString(), joined(card, QStringLiteral("Podcasts/gpodder")));
    QCOMPARE(onCard.value(QStringLiteral("usable")).toInt(), 2);
    QCOMPARE(onCard.value(QStringLiteral("alsoAbove")).toInt(), 1);
    QCOMPARE(locations.at(0).toMap().value(QStringLiteral("alsoAbove")).toInt(), 0);
    // a folder chosen by hand is searched too (here: only files of places above)
    m_core->gpodderFilesSearch(file, joined(card, QStringLiteral("old")));
    QTRY_VERIFY_WITH_TIMEOUT(m_core->gpodderSearch().value(QStringLiteral("done")).toBool(), 5000);
    // (the fake card may be gone by now after a rescan: only "old" is checked)
    const QVariantList again = m_core->gpodderSearch().value(QStringLiteral("locations")).toList();
    QVERIFY(!again.isEmpty());
    for (int i = 0; i < again.size(); ++i) {
        QVERIFY(again.at(i).toMap().value(QStringLiteral("base")).toString() != joined(card, QStringLiteral("old")));
    }
    QVERIFY(changed.count() >= 4);
}

void DataTest::gfiles_search_unreadableDatabase()
{
    m_core->gpodderFilesSearch(QString(), QString());      // no file: empty, nothing old
    QVERIFY(m_core->gpodderSearch().isEmpty());
    m_core->gpodderFilesSearch(joined(m_home, QStringLiteral("none.minidb")), QString());
    const QVariantMap search = m_core->gpodderSearch();
    QVERIFY(search.value(QStringLiteral("done")).toBool());
    QVERIFY(!search.value(QStringLiteral("error")).toString().isEmpty());
    QVERIFY(search.value(QStringLiteral("locations")).toList().isEmpty());
}

void DataTest::gfiles_scan_noHit_suggestsFolderBelow()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString top = joined(m_home, QStringLiteral("Downloads"));
    touch(joined(top, QStringLiteral("backup/gpodder/Folder/a0.mp3")), QByteArray(100, 'a'));
    touch(joined(top, QStringLiteral("backup/gpodder/Folder/a1.mp3")), QByteArray(100, 'b'));
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 100, 1, 0});
    const GpodderFilesReport r = GpodderFiles::scan(db(), file, top);
    QCOMPARE(r.usable(), 0);
    QCOMPARE(r.suggestedBase, joined(top, QStringLiteral("backup/gpodder")));
    // the suggested folder finds both
    QCOMPARE(GpodderFiles::scan(db(), file, r.suggestedBase).usable(), 2);
    // a folder without a hit anywhere: no suggestion
    QDir().mkpath(joined(m_home, QStringLiteral("Empty/x")));
    QVERIFY(GpodderFiles::scan(db(), file, joined(m_home, QStringLiteral("Empty"))).suggestedBase.isEmpty());
}

void DataTest::gfiles_copy_toPhone_sourceStays_resumable()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    QStringList sources;
    for (int i = 0; i < 3; ++i) {
        sources << touch(joined(base, QStringLiteral("Folder/a%1.mp3").arg(i)), QByteArray(100 + i, 'a' + i));
    }
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 101, 1, 0}
        << GpEntry{guidOf(s.id, 2), QStringLiteral("a2.mp3"), 102, 1, 0});
    setLocation(s.id, QStringLiteral("phone"));
    const QVariantMap before = m_core->gpodderFilesReport(file, base);
    QCOMPARE(before.value(QStringLiteral("planned")).toInt(), 3);
    QCOMPARE(before.value(QStringLiteral("notFit")).toInt(), 0);
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->gpodderFilesStart(file, base, QStringLiteral("copy")));
    QVERIFY2(waitForMove(finished), "the copy did not finish");
    for (int i = 0; i < 3; ++i) {
        const EpisodeRow e = row(s.episodes.at(i));
        QVERIFY(e.downloaded);
        QVERIFY2(inside(e.downloadPath, phoneDownloads()), qPrintable(e.downloadPath));
        QCOMPARE(QFileInfo(e.downloadPath).size(), qint64(100 + i));
        QCOMPARE(fileBytes(e.downloadPath), fileBytes(sources.at(i)));
        QVERIFY(QFile::exists(sources.at(i)));          // a copy: the original stays
    }
    QVERIFY(!QFile::exists(sources.at(0) + QStringLiteral(".part")));
    // Again: everything is here already, nothing to do
    const QVariantMap after = m_core->gpodderFilesReport(file, base);
    QCOMPARE(after.value(QStringLiteral("alreadyHere")).toInt(), 3);
    QCOMPARE(after.value(QStringLiteral("usable")).toInt(), 0);
    QVERIFY(!m_core->gpodderFilesStart(file, base, QStringLiteral("copy")));
    // Resume: one episode loses its download (as after a stopped job), the others stay
    QVERIFY(QFile::remove(row(s.episodes.at(1)).downloadPath));
    db()->clearDownload(s.episodes.at(1));
    const QVariantMap resume = m_core->gpodderFilesReport(file, base);
    QCOMPARE(resume.value(QStringLiteral("usable")).toInt(), 1);
    QCOMPARE(resume.value(QStringLiteral("alreadyHere")).toInt(), 2);
}

void DataTest::gfiles_copy_toMusicFolder()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    for (int i = 0; i < 2; ++i) {
        touch(joined(base, QStringLiteral("Folder/a%1.mp3").arg(i)), QByteArray(50, 'x'));
    }
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 50, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 50, 1, 0});
    setLocation(s.id, QStringLiteral("music"));
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->gpodderFilesStart(file, base, QStringLiteral("copy")));
    QVERIFY2(waitForMove(finished), "the copy did not finish");
    for (int i = 0; i < 2; ++i) {
        QVERIFY2(inside(row(s.episodes.at(i)).downloadPath, musicRoot()), qPrintable(row(s.episodes.at(i)).downloadPath));
    }
    QVERIFY(QFile::exists(joined(base, QStringLiteral("Folder/a0.mp3"))));
}

void DataTest::gfiles_copy_toCard_andNotFitKeepsNewestUnheard()
{
    const Show s = addShow(QStringLiteral("Show"), 4);      // published: episode 0 oldest ... 3 newest
    const QString card = insertCard();
    setLocation(s.id, QStringLiteral("card"));
    db()->markPlayed(s.episodes.at(3));                // the newest is heard
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    for (int i = 0; i < 4; ++i) {
        touch(joined(base, QStringLiteral("Folder/a%1.mp3").arg(i)), QByteArray(100, 'a'));
    }
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 2), QStringLiteral("a2.mp3"), 100, 1, 0}
        << GpEntry{guidOf(s.id, 3), QStringLiteral("a3.mp3"), 100, 1, 0});
    // Room for two of the four: the unheard ones, the newest first
    const qint64 reserve = m_core->m_downloads->reserveFor(card);
    m_core->m_cards->m_cards[0].bytesFree = reserve + 250;
    const QVariantMap report = m_core->gpodderFilesReport(file, base);
    QCOMPARE(report.value(QStringLiteral("planned")).toInt(), 2);
    QCOMPARE(report.value(QStringLiteral("notFit")).toInt(), 2);
    // (434) Move per file: phone -> card fills the card with every file, as a copy does
    QCOMPARE(report.value(QStringLiteral("movePlanned")).toInt(), 2);
    QCOMPARE(report.value(QStringLiteral("moveNotFit")).toInt(), 2);
    QCOMPARE(report.value(QStringLiteral("leave")).toInt(), 4);      // left where they are: no room needed
    // The plan (the mover itself asks the system whether the card is a mount: not possible in a test)
    const AppCore::GpodderFilesPlan plan = m_core->gpodderFilesPlan(GpodderFiles::scan(db(), file, base), false);
    QCOMPARE(plan.items.size(), 2);
    QCOMPARE(plan.items.at(0).episodeId, s.episodes.at(2));         // the newest unheard first
    QCOMPARE(plan.items.at(1).episodeId, s.episodes.at(1));
    for (int i = 0; i < 2; ++i) {
        const MoveItem &item = plan.items.at(i);
        QVERIFY2(inside(item.target, card), qPrintable(item.target));
        QVERIFY(item.adopt && item.keepSource && !item.rename && !item.cardRename);
        QCOMPARE(item.targetCard, QStringLiteral("card:SDCARD"));
        QVERIFY(item.sourceCard.isEmpty());
    }
    // The card is not there: nothing planned
    removeCardEntries();
    QCOMPARE(m_core->gpodderFilesReport(file, base).value(QStringLiteral("cardUnavailable")).toInt(), 4);
}

void DataTest::gfiles_move_sameFileSystem_sourceFolderStays()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    const QString a0 = touch(joined(base, QStringLiteral("Folder/a0.mp3")), QByteArray(60, 'a'));
    touch(joined(base, QStringLiteral("Folder/a1.mp3")), QByteArray(60, 'b'));
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 60, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 60, 1, 0});
    setLocation(s.id, QStringLiteral("phone"));
    QVERIFY(m_core->gpodderFilesReport(file, base).value(QStringLiteral("canMove")).toBool());
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->gpodderFilesStart(file, base, QStringLiteral("move")));
    QVERIFY2(waitForMove(finished), "the move did not finish");
    for (int i = 0; i < 2; ++i) {
        const EpisodeRow e = row(s.episodes.at(i));
        QVERIFY(e.downloaded);
        QVERIFY2(inside(e.downloadPath, phoneDownloads()), qPrintable(e.downloadPath));
        QVERIFY(QFile::exists(e.downloadPath));
        QVERIFY(!QFile::exists(joined(base, QStringLiteral("Folder/a%1.mp3").arg(i))));
    }
    QVERIFY(QDir(joined(base, QStringLiteral("Folder"))).exists());     // gPodder's folders are never cleaned up
    QVERIFY(!QFile::exists(a0));
}

// (434) Until 433 a move was all or nothing (only renames); now per file: phone -> card is a
// copy and then the source goes. The mover itself is not started (it asks the system whether the
// card is a mount: not possible in a test), the plan is checked.
void DataTest::gfiles_move_notOfferedAcrossFileSystems()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString card = insertCard();
    setLocation(s.id, QStringLiteral("card"));
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));        // on the phone, the target is the card
    const QString a0 = touch(joined(base, QStringLiteral("Folder/a0.mp3")), QByteArray(60, 'a'));
    touch(joined(base, QStringLiteral("Folder/a1.mp3")), QByteArray(60, 'b'));
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 60, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 60, 1, 0});
    const QVariantMap report = m_core->gpodderFilesReport(file, base);
    QVERIFY(report.value(QStringLiteral("canMove")).toBool());
    QCOMPARE(report.value(QStringLiteral("movePlanned")).toInt(), 2);
    QCOMPARE(report.value(QStringLiteral("moveCopied")).toInt(), 0);
    const AppCore::GpodderFilesPlan plan = m_core->gpodderFilesPlan(GpodderFiles::scan(db(), file, base), true);
    QCOMPARE(plan.items.size(), 2);
    for (int i = 0; i < plan.items.size(); ++i) {
        QVERIFY(!plan.items.at(i).keepSource && !plan.items.at(i).rename);      // copy, then the source goes
    }
    // a link is copied, not moved (the link would be moved as the link)
    QVERIFY(QFile::remove(a0));
    QVERIFY(QFile::link(joined(base, QStringLiteral("Folder/a1.mp3")), a0));
    const AppCore::GpodderFilesPlan linked = m_core->gpodderFilesPlan(GpodderFiles::scan(db(), file, base), true);
    QCOMPARE(linked.copiedInstead, 1);
    QVERIFY(QDir(card).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
    QVERIFY(!m_core->gpodderFilesStart(file, base, QStringLiteral("nonsense")));
}

void DataTest::gfiles_move_withinTheCard()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString card = insertCard();
    setLocation(s.id, QStringLiteral("card"));
    const QString base = joined(card, QStringLiteral("gpodder"));         // the files lie on the card already
    touch(joined(base, QStringLiteral("Folder/a0.mp3")), QByteArray(60, 'a'));
    touch(joined(base, QStringLiteral("Folder/a1.mp3")), QByteArray(60, 'b'));
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 60, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 60, 1, 0});
    QVERIFY(m_core->gpodderFilesReport(file, base).value(QStringLiteral("canMove")).toBool());
    // The plan (the mover asks the system whether the card is a mount: not possible in a test)
    const AppCore::GpodderFilesPlan plan = m_core->gpodderFilesPlan(GpodderFiles::scan(db(), file, base), true);
    QCOMPARE(plan.items.size(), 2);
    QVERIFY(plan.canMove);
    for (int i = 0; i < 2; ++i) {
        const MoveItem &item = plan.items.at(i);
        QVERIFY(item.adopt && !item.keepSource && item.cardRename && !item.rename);
        QCOMPARE(item.sourceCard, item.targetCard);
        QVERIFY2(inside(item.target, card) && !inside(item.target, base), qPrintable(item.target));
    }
    // Another card as the source: a copy only (no rename between cards)
    m_core->m_cards->m_cards[0].id = QStringLiteral("card:OTHER");
    QVERIFY(!m_core->gpodderFilesReport(file, base).value(QStringLiteral("canMove")).toBool());
}

void DataTest::gfiles_archiveFlag_isKept()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    touch(joined(base, QStringLiteral("Folder/a0.mp3")), QByteArray(60, 'a'));
    touch(joined(base, QStringLiteral("Folder/a1.mp3")), QByteArray(60, 'b'));
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 60, 1, 1}        // archive = keep in gPodder
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 60, 1, 0});
    setLocation(s.id, QStringLiteral("phone"));
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QCOMPARE(m_core->gpodderFilesReport(file, base).value(QStringLiteral("keepCount")).toInt(), 1);
    QVERIFY(m_core->gpodderFilesStart(file, base, QStringLiteral("copy")));
    QVERIFY2(waitForMove(finished), "the copy did not finish");
    QTRY_VERIFY_WITH_TIMEOUT(m_core->isKept(row(s.episodes.at(0))), 10000);
    QVERIFY(!m_core->isKept(row(s.episodes.at(1))));
    QVERIFY(row(s.episodes.at(0)).downloaded);
    QVERIFY(QFile::exists(joined(base, QStringLiteral("Folder/a0.mp3"))));       // gPodder's file stays
    // One banner for the job, none per kept file
    const QStringList texts = messagesOf(messages);
    for (int i = 0; i < texts.size(); ++i) {
        QVERIFY2(!texts.at(i).startsWith(QStringLiteral("Kept")) && !texts.at(i).startsWith(QStringLiteral("Cannot save")), qPrintable(texts.at(i)));
    }
}

// (424) "Keep played ones": the played episodes taken over are kept, the others not; off: none
void DataTest::gfiles_keepPlayedSwitch()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    touch(joined(base, QStringLiteral("Folder/a0.mp3")), QByteArray(60, 'a'));
    touch(joined(base, QStringLiteral("Folder/a1.mp3")), QByteArray(60, 'b'));
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("a0.mp3"), 60, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("a1.mp3"), 60, 1, 0});
    setLocation(s.id, QStringLiteral("phone"));
    db()->markPlayed(s.episodes.at(0));
    QCOMPARE(m_core->gpodderFilesReport(file, base).value(QStringLiteral("playedCount")).toInt(), 1);
    db()->setSetting(QStringLiteral("gpodder.keepPlayed"), QStringLiteral("1"));
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->gpodderFilesStart(file, base, QStringLiteral("copy")));
    QVERIFY2(waitForMove(finished), "the copy did not finish");
    QTRY_VERIFY_WITH_TIMEOUT(m_core->isKept(row(s.episodes.at(0))), 10000);
    QVERIFY(!m_core->isKept(row(s.episodes.at(1))));
    QVERIFY(row(s.episodes.at(0)).downloadedAt > 0);        // the clean-up counts from the takeover
}

// A file two episodes of the list point to (flat copy, equal names) or that is a download of Sailcast already
void DataTest::gfiles_sourceOwnedOrShared_neverTaken()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    const QString base = joined(m_home, QStringLiteral("Downloads/gpodder"));
    touch(joined(base, QStringLiteral("same.mp3")), QByteArray(60, 'a'));          // two entries, one flat file
    const QString own = download(s.episodes.at(2), joined(base, QStringLiteral("Folder")), QStringLiteral("own.mp3"));
    const Show t = addShow(QStringLiteral("Other"), 1);
    const QString file = makeGpodderFiles(joined(m_home, QStringLiteral("gp.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("same.mp3"), 60, 1, 0}
        << GpEntry{guidOf(s.id, 1), QStringLiteral("same.mp3"), 60, 1, 0});
    QCOMPARE(GpodderFiles::scan(db(), file, base).usable(), 2);
    const AppCore::GpodderFilesPlan plan = m_core->gpodderFilesPlan(GpodderFiles::scan(db(), file, base), false);
    QCOMPARE(plan.items.size(), 1);         // the second one is left out
    QCOMPARE(plan.skipped, 1);
    // A file that is the download of another episode: never adopted
    const QString file2 = makeGpodderFiles(joined(m_home, QStringLiteral("gp2.db")), urlOf(s.id), QStringLiteral("Folder"), QList<GpEntry>()
        << GpEntry{guidOf(s.id, 0), QStringLiteral("own.mp3"), 60, 1, 0});
    const AppCore::GpodderFilesPlan owned = m_core->gpodderFilesPlan(GpodderFiles::scan(db(), file2, base), true);
    QVERIFY(owned.items.isEmpty());
    QVERIFY(QFile::exists(own));
    QVERIFY(row(s.episodes.at(2)).downloaded);
    Q_UNUSED(t);
}

// The old way of moving downloads is as before: the source goes, the folder is cleaned
void DataTest::gfiles_existingMoveUnchanged()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString source = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("e0.mp3"));
    setLocation(s.id, QStringLiteral("music"));
    QSignalSpy finished(m_core.get(), SIGNAL(moveFinished(QString, int)));
    QVERIFY(m_core->startMove(QVariantList() << int(s.id)));
    QVERIFY2(waitForMove(finished), "the move did not finish");
    QVERIFY(!QFile::exists(source));
    QVERIFY(inside(row(s.episodes.at(0)).downloadPath, musicRoot()));
    QTRY_VERIFY_WITH_TIMEOUT(!QDir(joined(phoneDownloads(), QStringLiteral("Show"))).exists(), 10000);
}

// (422) What a podcast folder holds decides what happens to it
void DataTest::ef_classify()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto make = [&](const QString &name, const QStringList &files) -> QString {
        const QString dir = joined(tmp.path(), name);
        QDir().mkpath(dir);
        for (int i = 0; i < files.size(); ++i) {
            QFile f(joined(dir, files.at(i)));
            f.open(QIODevice::WriteOnly);
            f.write("x");
        }
        return dir;
    };
    QCOMPARE(EmptyFolders::classify(make(QStringLiteral("a"), QStringList())), EmptyFolders::Empty);
    QCOMPARE(EmptyFolders::classify(make(QStringLiteral("b"), QStringList() << QStringLiteral("folder.jpg")
                                         << QStringLiteral("b.m3u8"))), EmptyFolders::OwnOnly);
    QCOMPARE(EmptyFolders::classify(make(QStringLiteral("c"), QStringList() << QStringLiteral("episodes.json"))),
             EmptyFolders::ArchiveOnly);
    QCOMPARE(EmptyFolders::classify(make(QStringLiteral("d"), QStringList() << QStringLiteral("episodes.json")
                                         << QStringLiteral("cover.jpg") << QStringLiteral("feed.xml"))),
             EmptyFolders::OtherFiles);
    QCOMPARE(EmptyFolders::classify(make(QStringLiteral("e"), QStringList() << QStringLiteral("episodes.json")
                                         << QStringLiteral("2020-01-01 Show.MP3"))), EmptyFolders::Content);
    QCOMPARE(EmptyFolders::classify(make(QStringLiteral("f"), QStringList() << QStringLiteral("x.mp3.part"))),
             EmptyFolders::Content);
    QDir().mkpath(joined(make(QStringLiteral("g"), QStringList()), QStringLiteral("sub")));
    QCOMPARE(EmptyFolders::classify(joined(tmp.path(), QStringLiteral("g"))), EmptyFolders::Content);
    // A folder name that starts with "-" is no problem (no shell)
    QCOMPARE(EmptyFolders::classify(make(QStringLiteral("-Literatur wird Oper-"), QStringList())), EmptyFolders::Empty);
    // The scan: below the root only, the root itself never
    std::atomic<bool> cancel(false);
    const EmptyFolders::Scan scan = EmptyFolders::scan(QStringList() << tmp.path(), false, &cancel);
    QCOMPARE(scan.empty.size(), 2);
    QCOMPARE(scan.ownOnly.size(), 1);
    QCOMPARE(scan.archiveOnly.size(), 1);
    QCOMPARE(scan.otherFiles.size(), 1);
    const EmptyFolders::Scan cleaned = EmptyFolders::scan(QStringList() << tmp.path(), true, &cancel);
    QCOMPARE(cleaned.removedEmpty, 2);
    QVERIFY(QDir(tmp.path()).exists());
    QVERIFY(!QDir(joined(tmp.path(), QStringLiteral("a"))).exists());
}

// Deleting the last download of a podcast takes its folder along
void DataTest::ef_deleteDownloadRemovesFolder()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString folder = joined(phoneDownloads(), QStringLiteral("Show"));
    const QString a = download(s.episodes.at(0), folder, QStringLiteral("e0.mp3"));
    const QString b = download(s.episodes.at(1), folder, QStringLiteral("e1.mp3"));
    m_core->deleteDownload(int(s.episodes.at(0)));
    QVERIFY(!QFile::exists(a));
    QVERIFY(QDir(folder).exists());     // another file is still there
    m_core->deleteDownload(int(s.episodes.at(1)));
    QVERIFY(!QFile::exists(b));
    QVERIFY(!QDir(folder).exists());
    QVERIFY(QDir(phoneDownloads()).exists());   // never the root
}

// The pass over the folders: empty ones go, archive entries are only counted
void DataTest::ef_scanCleansAndCounts()
{
    const QString root = phoneDownloads();
    QDir().mkpath(joined(root, QStringLiteral("Empty Show")));
    // Archive entries: a podcast that is in Sailcast (goes on request), one that is not and an
    // archived one (both stay: the file is the only copy / the archive's own)
    const Show known = addShow(QStringLiteral("Archive Show"), 1);
    QVERIFY(db()->setArchiveFolder(known.id, QStringLiteral("Archive Show")));
    const Show archived = addShow(QStringLiteral("Archived Show"), 1);
    QVERIFY(db()->setArchiveFolder(archived.id, QStringLiteral("Archived Show")));
    QVERIFY(db()->setArchived(archived.id, true));
    const QStringList entries = QStringList() << QStringLiteral("Archive Show") << QStringLiteral("Archived Show")
                                              << QStringLiteral("Unknown Show") << QStringLiteral("Feed Show");
    for (int i = 0; i < entries.size(); ++i) {
        QDir().mkpath(joined(root, entries.at(i)));
        QFile f(joined(joined(root, entries.at(i)), QStringLiteral("episodes.json")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{}");
    }
    QFile feed(joined(joined(root, QStringLiteral("Feed Show")), QStringLiteral("feed.xml")));
    QVERIFY(feed.open(QIODevice::WriteOnly));
    feed.close();
    m_core->scanEmptyFolders(true);
    QTRY_VERIFY_WITH_TIMEOUT(m_core->emptyFolders().value(QStringLiteral("done")).toBool(), 10000);
    QVERIFY(!QDir(joined(root, QStringLiteral("Empty Show"))).exists());
    QVERIFY(QDir(joined(root, QStringLiteral("Archive Show"))).exists());
    QVERIFY(QDir(joined(root, QStringLiteral("Feed Show"))).exists());
    QCOMPARE(m_core->emptyFolders().value(QStringLiteral("archiveEntries")).toStringList(),
             QStringList() << QStringLiteral("Archive Show"));
    QCOMPARE(m_core->emptyFolders().value(QStringLiteral("archiveStays")).toInt(), 2);
    QCOMPARE(m_core->emptyFolders().value(QStringLiteral("otherFolders")).toInt(), 1);
    QCOMPARE(m_core->emptyFolders().value(QStringLiteral("removed")).toInt(), 1);
    // On request: only the entry of the podcast in Sailcast goes
    QCOMPARE(m_core->deleteArchiveEntries(), 1);
    QVERIFY(!QDir(joined(root, QStringLiteral("Archive Show"))).exists());
    QVERIFY(QDir(joined(root, QStringLiteral("Archived Show"))).exists());
    QVERIFY(QDir(joined(root, QStringLiteral("Unknown Show"))).exists());
    QVERIFY(QDir(joined(root, QStringLiteral("Feed Show"))).exists());
}

// The small leftover "database.minidb" is empty: a clear message, nothing imported
void DataTest::ef_importEmptyFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = joined(tmp.path(), QStringLiteral("database.minidb"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();
    QVERIFY(!m_core->importGpodder(path));
    QVERIFY(m_core->gpodderImportInfo().value(QStringLiteral("error")).toString().contains(QStringLiteral("Database.minidb")));
    QVERIFY(!m_core->gpodderImportInfo().value(QStringLiteral("imported")).toBool());
    // Not a database at all
    QFile g(path);
    QVERIFY(g.open(QIODevice::WriteOnly));
    g.write("not sqlite");
    g.close();
    QVERIFY(!m_core->importGpodder(path));
    QVERIFY(!m_core->gpodderImportInfo().value(QStringLiteral("imported")).toBool());
}

// (435, device test 12 Dec) Podcatcher stores the address a redirect led to (acast):
// the episode is found by title + date, both when it is in Sailcast already and when
// the podcast comes from the import and the feed is loaded afterwards
void DataTest::appimport_redirectMatchedByTitle()
{
    const QString folder = joined(m_home, QStringLiteral("Music/podcasts"));
    touch(joined(folder, QStringLiteral("c108.mp3")), QByteArray(6, 'x'));
    const QString file = QDir(m_home).filePath(QStringLiteral("acast.sql"));
    withRaw(file, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("CREATE TABLE channels (id INTEGER PRIMARY KEY, title TEXT, rssurl TEXT, description TEXT, logo TEXT)"));
        q.exec(QStringLiteral("CREATE TABLE episodes (id INTEGER PRIMARY KEY, channelid INTEGER, title TEXT, description TEXT,"
                              " published INTEGER, duration TEXT, downloadLink TEXT, downloadSize INTEGER, playLocation TEXT,"
                              " lastPlayed INTEGER, finished INTEGER)"));
        q.exec(QStringLiteral("INSERT INTO channels VALUES (1, 'His', 'https://feeds.acast.example/his', '', '')"));
        q.exec(QStringLiteral("INSERT INTO channels VALUES (2, 'New', 'https://feeds.acast.example/new', '', '')"));
        q.exec(QStringLiteral("INSERT INTO episodes VALUES (1, 1, 'His#250 - Emilie', '', 1794196800, '', "
                              "'https://stitcher2.acast.example/livestitches/c108.mp3?aid=6af0&chid=1', 6, '%1/c108.mp3', 0, 0)").arg(folder));
        q.exec(QStringLiteral("INSERT INTO episodes VALUES (2, 2, 'New#1', '', 1794196800, '', "
                              "'https://stitcher2.acast.example/livestitches/n1.mp3?aid=n1', 1, '', 0, 1)"));
    });
    // In Sailcast already, with the feed's address
    const qint64 his = db()->addPodcast(QStringLiteral("https://feeds.acast.example/his"), QStringLiteral("His"), false);
    ParsedFeed feed;
    ParsedEpisode e;
    e.guid = QStringLiteral("6af0");
    e.title = QStringLiteral("His#250 - Emilie");
    e.url = QStringLiteral("https://sphinx.acast.example/p/open/s/1/e/6af0/media.mp3");
    e.published = 1794193200;           // one hour apart
    feed.episodes.append(e);
    QVERIFY(db()->applyFeed(his, feed, QString(), QString()) >= 0);
    const qint64 real = db()->findEpisodeByGuid(his, QStringLiteral("6af0"));
    QVERIFY(real > 0);
    const GpodderImportResult r = AppImport::run(AppImport::Podcatcher, db(), file);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(db()->episodes(his).size(), 1);        // merged, not a second row
    const GpodderFilesReport report = AppImport::files(AppImport::Podcatcher, db(), file);
    QCOMPARE(report.found, 1);
    QCOMPARE(report.entries.first().episodeId, real);
    // A podcast from the import: the feed's episode takes the placeholder over by title
    const qint64 fresh = db()->findPodcast(QStringLiteral("https://feeds.acast.example/new"));
    QVERIFY(fresh > 0);
    const qint64 placeholder = db()->episodes(fresh).first().id;
    ParsedFeed feed2;
    ParsedEpisode n;
    n.guid = QStringLiteral("n1");
    n.title = QStringLiteral("New#1");
    n.url = QStringLiteral("https://sphinx.acast.example/p/open/s/2/e/n1/media.mp3");
    n.published = 1794196800 + 600;
    feed2.episodes.append(n);
    QVERIFY(db()->applyFeed(fresh, feed2, QString(), QString()) >= 0);
    QCOMPARE(db()->episodes(fresh).size(), 1);
    QCOMPARE(db()->findEpisodeByGuid(fresh, QStringLiteral("n1")), placeholder);
    QVERIFY(row(placeholder).played);
}

QTEST_GUILESS_MAIN(DataTest)

// ---------------------------------------------------------------- (434) 1.7.3

void DataTest::feedKey_spellings()
{
    const QString a = Database::feedKey(QStringLiteral("https://example.org/?feed%3Dpodcast"));
    QCOMPARE(Database::feedKey(QStringLiteral("https://example.org/?feed=podcast")), a);
    QCOMPARE(Database::feedKey(QStringLiteral("http://Example.org/?feed=podcast")), a);
    QCOMPARE(Database::feedKey(QStringLiteral("feed://example.org/?feed=podcast")), a);
    QCOMPARE(Database::feedKey(QStringLiteral("https://example.org/feed/")),
             Database::feedKey(QStringLiteral("https://example.org/feed")));
    // a real difference stays one: another path, another query, an encoded slash
    QVERIFY(Database::feedKey(QStringLiteral("https://example.org/a.xml")) != Database::feedKey(QStringLiteral("https://example.org/b.xml")));
    QVERIFY(Database::feedKey(QStringLiteral("https://example.org/?feed=a")) != Database::feedKey(QStringLiteral("https://example.org/?feed=b")));
    QVERIFY(Database::feedKey(QStringLiteral("https://example.org/a%2Fb")) != Database::feedKey(QStringLiteral("https://example.org/a/b")));
    QVERIFY(Database::feedKey(QString()).isEmpty());
}

void DataTest::feedKey_duplicateFoundAndNotAddedTwice()
{
    const qint64 id = db()->addPodcast(QStringLiteral("http://www.airplanegeeks.com/?feed=podcast"), QStringLiteral("Geeks"), false);
    QVERIFY(id > 0);
    QCOMPARE(db()->findPodcast(QStringLiteral("https://www.airplanegeeks.com/?feed%3Dpodcast")), id);
    // two rows written earlier (before 1.7.3): the start-up merge finds them as one
    QSqlQuery q(db()->handle());
    QVERIFY(q.exec(QStringLiteral("INSERT INTO podcasts (url, title, added) VALUES ('https://www.airplanegeeks.com/?feed%3Dpodcast', 'Geeks 2', 1)")));
    const auto groups = db()->caseDuplicates();
    QCOMPARE(groups.size(), 1);
}

void DataTest::applyFeed_backCatalogIsNotNew()
{
    const qint64 id = db()->addPodcast(QStringLiteral("https://example.org/back.xml"), QStringLiteral("Back"), false);
    const qint64 day = 86400;
    const qint64 newest = 1780000000;
    ParsedFeed feed;
    for (int i = 0; i < 3; ++i) {
        ParsedEpisode e;
        e.guid = QStringLiteral("e%1").arg(i);
        e.title = e.guid;
        e.url = QStringLiteral("https://example.org/%1.mp3").arg(e.guid);
        e.published = newest - i * day;
        feed.episodes.append(e);
    }
    QVERIFY(db()->applyFeed(id, feed, QString(), QString()) >= 0);     // first update: only the newest is new
    QVERIFY(db()->episode(db()->findEpisodeByGuid(id, QStringLiteral("e0"))).isNew);
    QVERIFY(!db()->episode(db()->findEpisodeByGuid(id, QStringLiteral("e1"))).isNew);
    // later: a new episode, one 20 days older than the newest stored, one from the back catalog
    const auto add = [&](const QString &guid, qint64 published) {
        ParsedEpisode e;
        e.guid = guid;
        e.title = guid;
        e.url = QStringLiteral("https://example.org/%1.mp3").arg(guid);
        e.published = published;
        feed.episodes.prepend(e);
    };
    add(QStringLiteral("fresh"), newest + day);
    add(QStringLiteral("late"), newest - 20 * day);
    add(QStringLiteral("old"), newest - 400 * day);
    add(QStringLiteral("nodate"), 0);
    QVERIFY(db()->applyFeed(id, feed, QString(), QString()) >= 0);
    QVERIFY(db()->episode(db()->findEpisodeByGuid(id, QStringLiteral("fresh"))).isNew);
    QVERIFY(db()->episode(db()->findEpisodeByGuid(id, QStringLiteral("late"))).isNew);
    QVERIFY(!db()->episode(db()->findEpisodeByGuid(id, QStringLiteral("old"))).isNew);
    QVERIFY(db()->episode(db()->findEpisodeByGuid(id, QStringLiteral("nodate"))).isNew);
    QVERIFY(db()->episode(db()->findEpisodeByGuid(id, QStringLiteral("e0"))).isNew);       // flags already set stay
}

namespace {

// Podcatcher's tables (as on the device, 11 Dec 2026); finished episodes have no file
QString makePodcatcher(const QString &path, const QString &folder)
{
    QFile::remove(path);
    withRaw(path, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("CREATE TABLE channels (id INTEGER PRIMARY KEY, title TEXT, rssurl TEXT, description TEXT, logo TEXT)"));
        q.exec(QStringLiteral("CREATE TABLE episodes (id INTEGER PRIMARY KEY, channelid INTEGER, title TEXT, description TEXT,"
                              " published INTEGER, duration TEXT, downloadLink TEXT, downloadSize INTEGER, playLocation TEXT,"
                              " lastPlayed INTEGER, finished INTEGER)"));
        q.exec(QStringLiteral("INSERT INTO channels VALUES (1, 'Catcher', 'https://catcher.example/feed?x%3D1', 'd', '')"));
        q.exec(QStringLiteral("INSERT INTO episodes VALUES (1, 1, 'Heard', '', 1700000000, '01:02:03', 'https://catcher.example/1.mp3', 100, '', 1700001000, 1)"));
        q.exec(QStringLiteral("INSERT INTO episodes VALUES (2, 1, 'Loaded', '', 1700100000, '10:00', 'https://catcher.example/2.mp3', 5, '%1/2.mp3', 0, 0)").arg(folder));
        q.exec(QStringLiteral("INSERT INTO episodes VALUES (3, 1, 'Begun', '', 1700200000, '', 'https://catcher.example/3.mp3', 7, '%1/3.mp3', 1700300000, 0)").arg(folder));
        q.exec(QStringLiteral("INSERT INTO episodes VALUES (4, -1, 'Orphan', '', 1, '', 'https://catcher.example/o.mp3', 1, '', 0, 0)"));
    });
    return path;
}

// PodQast (peewee): a subscribed and an unsubscribed podcast, a real and a hashed guid,
// position in ms, a favorite with and one without a file, an external audio row, the queue
QString makePodqast(const QString &path, const QString &folder)
{
    QFile::remove(path);
    withRaw(path, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("CREATE TABLE podcast (id INTEGER PRIMARY KEY, url TEXT, title TEXT, link TEXT, description TEXT,"
                              " logo_url TEXT, subscribed INTEGER)"));
        q.exec(QStringLiteral("CREATE TABLE podpost (id INTEGER PRIMARY KEY, podcast_id INTEGER, guid TEXT, href TEXT, title TEXT,"
                              " plainpart TEXT, length INTEGER, published INTEGER, duration INTEGER, position INTEGER,"
                              " listened INTEGER, favorite INTEGER, file_path TEXT, percentage REAL, isaudio INTEGER)"));
        q.exec(QStringLiteral("CREATE TABLE podpostchapter (id INTEGER PRIMARY KEY, podpost_id INTEGER, start_millis INTEGER, title TEXT, selected INTEGER)"));
        q.exec(QStringLiteral("CREATE TABLE queuedata (id INTEGER PRIMARY KEY, queue_as_json TEXT)"));
        q.exec(QStringLiteral("INSERT INTO podcast VALUES (1, 'https://pq.example/feed.xml', 'PQ', 'https://pq.example', 'd', '', 1)"));
        q.exec(QStringLiteral("INSERT INTO podcast VALUES (2, 'https://pq.example/other.xml', 'Not subscribed', '', '', '', 0)"));
        const QString hash = QString(64, QLatin1Char('a'));
        q.exec(QStringLiteral("INSERT INTO podpost VALUES (10, 1, 'g-heard', 'https://pq.example/10.mp3', 'Heard', '', 9, 1700000000, 600000, 0, 1, 0, NULL, 0, 0)"));
        q.exec(QStringLiteral("INSERT INTO podpost VALUES (11, 1, 'g-half', 'https://pq.example/11.mp3', 'Half', '', 9, 1700100000, 600000, 125500, 0, 0, NULL, 0, 0)"));
        q.exec(QStringLiteral("INSERT INTO podpost VALUES (12, 1, '%1', 'https://pq.example/12.mp3', 'Hashed', '', 9, 1700200000, 0, 0, 0, 1, NULL, 0, 0)").arg(hash));
        q.exec(QStringLiteral("INSERT INTO podpost VALUES (13, 1, 'g-file', 'https://pq.example/13.mp3', 'Fav file', '', 6, 1700300000, 0, 0, 0, 1, '%1/abc.mp3', 100, 0)").arg(folder));
        q.exec(QStringLiteral("INSERT INTO podpost VALUES (14, 1, 'g-ext', 'file:///music/x.mp3', 'External', '', 1, 1, 0, 0, 0, 0, NULL, 0, 1)"));
        q.exec(QStringLiteral("INSERT INTO podpost VALUES (15, 1, 'g-near-end', 'https://pq.example/15.mp3', 'Near end', '', 9, 1700400000, 600000, 590000, 0, 0, NULL, 0, 0)"));
        q.exec(QStringLiteral("INSERT INTO podpostchapter VALUES (1, 11, 0, 'Intro', 1)"));
        q.exec(QStringLiteral("INSERT INTO podpostchapter VALUES (2, 11, 61000, 'Main', 1)"));
        q.exec(QStringLiteral("INSERT INTO queuedata VALUES (1, '[11, 10, 13]')"));
    });
    return path;
}

} // namespace

void DataTest::appimport_detect()
{
    const QString catcher = makePodcatcher(QDir(m_home).filePath(QStringLiteral("podcatcher.sql")), m_home);
    const QString podqast = makePodqast(QDir(m_home).filePath(QStringLiteral("podqast.sqlite")), m_home);
    const QString gpodder = makeGpodder(QDir(m_home).filePath(QStringLiteral("Database.minidb")), false);
    QCOMPARE(int(AppImport::detect(catcher)), int(AppImport::Podcatcher));
    QCOMPARE(int(AppImport::detect(podqast)), int(AppImport::Podqast));
    QCOMPARE(int(AppImport::detect(gpodder)), int(AppImport::Unknown));
    QCOMPARE(int(AppImport::detect(QDir(m_home).filePath(QStringLiteral("none")))), int(AppImport::Unknown));
    const GpodderImportResult wrong = AppImport::run(AppImport::Podqast, db(), catcher);
    QVERIFY(!wrong.ok);
}

void DataTest::podcatcher_import_andTwice()
{
    const QString file = makePodcatcher(QDir(m_home).filePath(QStringLiteral("podcatcher.sql")), m_home);
    const GpodderImportResult r = AppImport::run(AppImport::Podcatcher, db(), file);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.podcastsAdded, 1);
    QCOMPARE(r.episodesAdded, 3);       // the orphan row is not taken
    QCOMPARE(r.played, 1);
    QCOMPARE(r.inProgress, 1);          // counted only: Podcatcher keeps no position
    const qint64 p = db()->findPodcast(QStringLiteral("https://catcher.example/feed?x=1"));
    QVERIFY(p > 0);
    const EpisodeRow heard = row(db()->findEpisodeByUrl(p, QStringLiteral("https://catcher.example/1.mp3")));
    QVERIFY(heard.played);
    QVERIFY(!heard.isNew);
    QCOMPARE(heard.duration, 3723);
    QCOMPARE(heard.guid, QStringLiteral("import:https://catcher.example/1.mp3"));
    QCOMPARE(row(db()->findEpisodeByUrl(p, QStringLiteral("https://catcher.example/2.mp3"))).duration, 600);
    // twice: nothing new
    const int episodes = db()->stats().episodes;
    const GpodderImportResult second = AppImport::run(AppImport::Podcatcher, db(), file);
    QVERIFY2(second.ok, qPrintable(second.error));
    QCOMPARE(second.podcastsAdded, 0);
    QCOMPARE(second.episodesAdded, 0);
    QCOMPARE(second.episodesMerged, 3);
    QCOMPARE(db()->stats().episodes, episodes);
}

void DataTest::podqast_import_favoritesQueueChapters()
{
    const QString file = makePodqast(QDir(m_home).filePath(QStringLiteral("podqast.sqlite")), m_home);
    const GpodderImportResult r = AppImport::run(AppImport::Podqast, db(), file);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.podcastsAdded, 1);
    QCOMPARE(r.notImported, 1);         // not subscribed
    QCOMPARE(r.episodesAdded, 5);       // not the external audio file
    QCOMPARE(r.played, 2);              // listened, and 10 s before the end
    QCOMPARE(r.inProgress, 1);
    QCOMPARE(r.favorites, 2);
    QCOMPARE(r.favoritesNoFile, 1);
    QCOMPARE(r.queued, 2);              // 11 and 13; 10 is played
    const qint64 p = db()->findPodcast(QStringLiteral("https://pq.example/feed.xml"));
    const EpisodeRow half = row(db()->findEpisodeByGuid(p, QStringLiteral("g-half")));
    QCOMPARE(half.position, 125);
    QCOMPARE(half.chapterCount, 2);
    QCOMPARE(half.duration, 600);
    QVERIFY(!half.played);
    const qint64 hashed = db()->findEpisodeByUrl(p, QStringLiteral("https://pq.example/12.mp3"));
    QCOMPARE(row(hashed).guid, QStringLiteral("import:https://pq.example/12.mp3"));
    QSqlQuery q(db()->handle());
    QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM favorites")));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 2);
    const QList<qint64> queue = db()->queueIds();
    QCOMPARE(queue.size(), 2);
    QCOMPARE(queue.at(0), half.id);     // PodQast's order
    // (434, review) listened on in Sailcast and the playlist sorted by hand
    QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET position = 400, position_updated = %1 WHERE id = %2")
                   .arg(Database::now()).arg(half.id)));
    QVERIFY(db()->queueMove(half.id, 1));
    const QList<qint64> sorted = db()->queueIds();
    // twice: no second favorite, no second queue entry, position and order kept
    const GpodderImportResult second = AppImport::run(AppImport::Podqast, db(), file);
    QVERIFY2(second.ok, qPrintable(second.error));
    QCOMPARE(second.episodesAdded, 0);
    QCOMPARE(second.queued, 0);
    QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM favorites")));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 2);
    QCOMPARE(db()->queueIds(), sorted);
    QCOMPARE(row(half.id).position, 400);
}

void DataTest::appimport_placeholderGuidTakenOverByFeed()
{
    const QString file = makePodcatcher(QDir(m_home).filePath(QStringLiteral("podcatcher.sql")), m_home);
    QVERIFY(AppImport::run(AppImport::Podcatcher, db(), file).ok);
    const qint64 p = db()->findPodcast(QStringLiteral("https://catcher.example/feed?x=1"));
    const qint64 heardId = db()->findEpisodeByUrl(p, QStringLiteral("https://catcher.example/1.mp3"));
    ParsedFeed feed;
    ParsedEpisode e;
    e.guid = QStringLiteral("real-1");
    e.title = QStringLiteral("Heard");
    e.url = QStringLiteral("https://catcher.example/1.mp3");
    e.published = 1700000000;
    feed.episodes.append(e);
    QVERIFY(db()->applyFeed(p, feed, QString(), QString()) >= 0);
    QCOMPARE(db()->findEpisodeByGuid(p, QStringLiteral("real-1")), heardId);   // the same row
    QVERIFY(row(heardId).played);
    QCOMPARE(db()->episodes(p).size(), 3);
    // (434, review) another tracking parameter in the address: still the same row
    const qint64 secondId = db()->findEpisodeByUrl(p, QStringLiteral("https://catcher.example/2.mp3"));
    QVERIFY(secondId > 0);
    ParsedEpisode e2;
    e2.guid = QStringLiteral("real-2");
    e2.title = QStringLiteral("Two");
    e2.url = QStringLiteral("https://catcher.example/2.mp3?aid=xyz");
    e2.published = 1700000100;
    feed.episodes.append(e2);
    QVERIFY(db()->applyFeed(p, feed, QString(), QString()) >= 0);
    QCOMPARE(db()->findEpisodeByGuid(p, QStringLiteral("real-2")), secondId);
    QCOMPARE(db()->episodes(p).size(), 3);
}

void DataTest::podqast_files_linkResolvedOnce()
{
    const QString folder = joined(m_home, QStringLiteral("pq"));
    const QString real = touch(joined(folder, QStringLiteral("abc.mp3")), QByteArray(6, 'x'));
    const QString favorites = joined(m_home, QStringLiteral("Music/podqast/favorites"));
    QDir().mkpath(favorites);
    QVERIFY(QFile::link(real, joined(favorites, QStringLiteral("Fav file.mp3"))));
    const QString file = makePodqast(QDir(m_home).filePath(QStringLiteral("podqast.sqlite")), folder);
    QVERIFY(AppImport::run(AppImport::Podqast, db(), file).ok);
    // the database names the link: the real file is found
    withRaw(file, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("UPDATE podpost SET file_path = '%1' WHERE id = 13").arg(joined(favorites, QStringLiteral("Fav file.mp3")))));
    });
    const GpodderFilesReport report = AppImport::files(AppImport::Podqast, db(), file);
    QVERIFY2(report.ok, qPrintable(report.error));
    QCOMPARE(report.total, 1);
    QCOMPARE(report.found, 1);
    QCOMPARE(report.entries.at(0).source, QFileInfo(real).canonicalFilePath());
    QVERIFY(report.entries.at(0).archive);      // a favorite: kept
}

void DataTest::podcatcher_files_baseFolderAndAlreadyHere()
{
    // Podcatcher's own folder is not readable (Sailjail): the files were copied to Downloads
    const QString copied = joined(m_home, QStringLiteral("Downloads/podcatcher"));
    touch(joined(copied, QStringLiteral("2.mp3")), QByteArray(5, 'x'));
    touch(joined(copied, QStringLiteral("3.mp3")), QByteArray(9, 'x'));
    const QString file = makePodcatcher(QDir(m_home).filePath(QStringLiteral("podcatcher.sql")),
                                        QStringLiteral("/home/nobody/.local/share/podcatcher"));
    QVERIFY(AppImport::run(AppImport::Podcatcher, db(), file).ok);
    const GpodderFilesReport none = AppImport::files(AppImport::Podcatcher, db(), file);
    QCOMPARE(none.missing, 2);
    const GpodderFilesReport report = AppImport::files(AppImport::Podcatcher, db(), file, copied);
    QVERIFY2(report.ok, qPrintable(report.error));
    QCOMPARE(report.total, 2);
    QCOMPARE(report.found, 1);
    QCOMPARE(report.sizeDiffers, 1);    // 9 bytes, the database says 7
    QCOMPARE(report.usableBytes, qint64(14));
}

void DataTest::appfiles_leaveInPlace_keptNeverCleanedUp()
{
    // Podcatcher's files lie in ~/Music/podcasts (readable): taken over where they are
    const QString music = joined(m_home, QStringLiteral("Music/podcasts"));
    const QString two = touch(joined(music, QStringLiteral("2.mp3")), QByteArray(5, 'x'));
    touch(joined(music, QStringLiteral("3.mp3")), QByteArray(7, 'x'));
    const QString file = makePodcatcher(QDir(m_home).filePath(QStringLiteral("podcatcher.sql")), music);
    QVERIFY(m_core->importApp(QStringLiteral("podcatcher"), file).value(QStringLiteral("ok")).toBool());
    const QVariantMap report = m_core->appFilesReport(QStringLiteral("podcatcher"), QString());
    QCOMPARE(report.value(QStringLiteral("leave")).toInt(), 2);
    QCOMPARE(report.value(QStringLiteral("podcasts")).toList().size(), 1);
    const qint64 p = db()->findPodcast(QStringLiteral("https://catcher.example/feed?x=1"));
    // only one podcast chosen: the other id takes nothing
    QVERIFY(!m_core->appFilesStart(QStringLiteral("podcatcher"), QString(), QStringLiteral("leave"), QVariantList() << 999999));
    QVERIFY(m_core->appFilesStart(QStringLiteral("podcatcher"), QString(), QStringLiteral("leave"), QVariantList() << p));
    const qint64 id = db()->findEpisodeByUrl(p, QStringLiteral("https://catcher.example/2.mp3"));
    const EpisodeRow e = row(id);
    QVERIFY(e.downloaded);
    QCOMPARE(e.downloadPath, QFileInfo(two).canonicalFilePath());
    QVERIFY(m_core->isKept(e));
    // played and old: the clean-up leaves it (and the other app's file) alone
    QVERIFY(db()->markPlayed(id));
    m_core->cleanupDownloads(0);
    QVERIFY(QFile::exists(two));
    QVERIFY(row(id).downloaded);
    // a second run: nothing left to take over, the files are "in Sailcast"
    const QVariantMap again = m_core->appFilesReport(QStringLiteral("podcatcher"), QString());
    QCOMPARE(again.value(QStringLiteral("leave")).toInt(), 0);
    QCOMPARE(again.value(QStringLiteral("alreadyHere")).toInt(), 2);
    QCOMPARE(again.value(QStringLiteral("twice")).toInt(), 0);      // the same file, not a second copy
    QCOMPARE(m_core->appFilesDeleteOriginals(QStringLiteral("podcatcher"), QString()), 0);
    QVERIFY(QFile::exists(two));
}

void DataTest::appfiles_deleteOriginals_onlySecondCopies()
{
    const QString music = joined(m_home, QStringLiteral("Music/podcasts"));
    const QString two = touch(joined(music, QStringLiteral("2.mp3")), QByteArray(5, 'x'));
    const QString three = touch(joined(music, QStringLiteral("3.mp3")), QByteArray(7, 'x'));
    const QString file = makePodcatcher(QDir(m_home).filePath(QStringLiteral("podcatcher.sql")), music);
    QVERIFY(m_core->importApp(QStringLiteral("podcatcher"), file).value(QStringLiteral("ok")).toBool());
    const qint64 p = db()->findPodcast(QStringLiteral("https://catcher.example/feed?x=1"));
    // copied earlier into Sailcast's folder: one with the same size, one cut off
    const QString own = joined(m_home, QStringLiteral("sailcast"));
    const qint64 id2 = db()->findEpisodeByUrl(p, QStringLiteral("https://catcher.example/2.mp3"));
    const qint64 id3 = db()->findEpisodeByUrl(p, QStringLiteral("https://catcher.example/3.mp3"));
    QVERIFY(db()->setDownloaded(id2, touch(joined(own, QStringLiteral("a.mp3")), QByteArray(5, 'x'))));
    QVERIFY(db()->setDownloaded(id3, touch(joined(own, QStringLiteral("b.mp3")), QByteArray(3, 'x'))));
    const QVariantMap report = m_core->appFilesReport(QStringLiteral("podcatcher"), QString());
    QCOMPARE(report.value(QStringLiteral("twice")).toInt(), 1);
    QCOMPARE(report.value(QStringLiteral("twiceBytes")).toDouble(), 5.0);
    QCOMPARE(m_core->appFilesDeleteOriginals(QStringLiteral("podcatcher"), QString()), 1);
    QVERIFY(!QFile::exists(two));
    QVERIFY(QFile::exists(three));          // another size: never deleted
    QVERIFY(QFile::exists(row(id2).downloadPath));
}

// (436) Today's file there: a new export gets "-2", "-3"; "replace" writes over the first
void DataTest::export_fileNameNumberedOrReplaced()
{
    const Show a = addShow(QStringLiteral("My Show"), 1);
    QVariantMap info = m_core->exportFileInfo(QStringLiteral("podcastOpml"), int(a.id));
    QVERIFY(!info.value(QStringLiteral("exists")).toBool());
    const QString name = info.value(QStringLiteral("name")).toString();
    QVERIFY(name.endsWith(QStringLiteral(".opml")));
    QCOMPARE(info.value(QStringLiteral("newName")).toString(), name);
    const QString first = m_core->exportPodcastOpml(int(a.id), false);
    QVERIFY(QFile::exists(first));
    QCOMPARE(QFileInfo(first).fileName(), name);
    info = m_core->exportFileInfo(QStringLiteral("podcastOpml"), int(a.id));
    QVERIFY(info.value(QStringLiteral("exists")).toBool());
    const QString stem = name.left(name.size() - 5);
    QCOMPARE(info.value(QStringLiteral("newName")).toString(), stem + QStringLiteral("-2.opml"));
    const QString second = m_core->exportPodcastOpml(int(a.id), false);
    QCOMPARE(QFileInfo(second).fileName(), stem + QStringLiteral("-2.opml"));
    QCOMPARE(QFileInfo(m_core->exportPodcastOpml(int(a.id), false)).fileName(), stem + QStringLiteral("-3.opml"));
    QCOMPARE(m_core->exportPodcastOpml(int(a.id), true), first);       // replaced, no new file
    QVERIFY(!QFile::exists(QFileInfo(first).path() + QLatin1Char('/') + stem + QStringLiteral("-4.opml")));
    // The web page of all podcasts has its own name
    QVERIFY(m_core->exportFileInfo(QStringLiteral("html"), 0).value(QStringLiteral("name")).toString()
            .startsWith(QStringLiteral("sailcast-subscriptions-")));
    QVERIFY(m_core->exportFileInfo(QStringLiteral("nonsense"), 0).isEmpty());
}

// (436) A folder's OPML for others: never a feed with a login or a key
void DataTest::folderShare_privateFeedsLeftOut()
{
    const Show open = addShow(QStringLiteral("Open Show"), 1);
    const qint64 secret = db()->addPodcast(QStringLiteral("https://example.org/secret.xml?token=abc"),
                                           QStringLiteral("Secret Show"), false);
    const Show elsewhere = addShow(QStringLiteral("Other Folder Show"), 1);
    const qint64 folder = db()->createFolder(QStringLiteral("Krimi"));
    QVERIFY(folder > 0);
    QVERIFY(db()->setPodcastFolder(open.id, folder));
    QVERIFY(db()->setPodcastFolder(secret, folder));
    const QVariantMap info = m_core->folderShareInfo(int(folder));
    QCOMPARE(info.value(QStringLiteral("name")).toString(), QStringLiteral("Krimi"));
    QCOMPARE(info.value(QStringLiteral("podcasts")).toInt(), 2);
    QCOMPARE(info.value(QStringLiteral("private")).toInt(), 1);
    const QString path = m_core->exportFolderOpml(int(folder), false);
    QVERIFY(QFileInfo(path).fileName().startsWith(QStringLiteral("sailcast-Krimi-")));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(file.readAll());
    QVERIFY(text.contains(urlOf(open.id)));
    QVERIFY(!text.contains(QStringLiteral("secret.xml")));
    QVERIFY(!text.contains(urlOf(elsewhere.id)));
    QVERIFY(m_core->exportPodcastOpml(int(secret), false).isEmpty());     // (436, review) not alone either
    QVERIFY(m_core->folderShareInfo(0).isEmpty());
    QVERIFY(m_core->exportFolderOpml(int(folder) + 100, false).isEmpty());
}

// (436) One bookmark: place, name and note, the link from there; all of an
// episode: by position; a private feed: the text without any address
void DataTest::bookmarkShare_textAndLink()
{
    const Show a = addShow(QStringLiteral("Bookmark Show"), 1);
    const qint64 late = db()->addBookmark(a.episodes.first(), 1395);
    const qint64 early = db()->addBookmark(a.episodes.first(), 250);
    QVERIFY(db()->setBookmarkNote(late, QStringLiteral("good point")));
    QVERIFY(db()->setBookmarkTitle(early, QStringLiteral("Intro")));
    QVariantMap one = m_core->bookmarkShareText(int(late));
    const QString text = one.value(QStringLiteral("text")).toString();
    QVERIFY2(text.startsWith(QStringLiteral("Bookmark Show: Episode 1\n")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("0:23:15 – good point")), qPrintable(text));
    QVERIFY2(text.endsWith(QStringLiteral(".mp3#t=0:23:15")), qPrintable(text));
    QVERIFY(one.value(QStringLiteral("subject")).toString().contains(QStringLiteral("0:23:15")));
    const QString all = m_core->episodeBookmarksShareText(int(a.episodes.first())).value(QStringLiteral("text")).toString();
    QVERIFY2(all.indexOf(QStringLiteral("0:04:10 – Intro")) > 0, qPrintable(all));
    QVERIFY2(all.indexOf(QStringLiteral("0:04:10")) < all.indexOf(QStringLiteral("0:23:15")), qPrintable(all));
    QVERIFY2(!all.contains(QStringLiteral("#t=")), qPrintable(all));
    // A feed with a key: only the text
    const qint64 secret = db()->addPodcast(QStringLiteral("https://example.org/s.xml?token=abc"), QStringLiteral("Secret"), false);
    ParsedFeed feed;
    feed.title = QStringLiteral("Secret");
    ParsedEpisode e;
    e.guid = QStringLiteral("s1");
    e.title = QStringLiteral("Hidden one");
    e.url = QStringLiteral("https://example.org/s1.mp3?token=abc");
    e.published = 1700000000;
    feed.episodes << e;
    db()->applyFeed(secret, feed, QString(), QString());
    const qint64 se = db()->findEpisodeByGuid(secret, QStringLiteral("s1"));
    const qint64 sb = db()->addBookmark(se, 60);
    const QString secretText = m_core->bookmarkShareText(int(sb)).value(QStringLiteral("text")).toString();
    QVERIFY2(secretText.contains(QStringLiteral("0:01:00")), qPrintable(secretText));
    QVERIFY2(!secretText.contains(QStringLiteral("http")), qPrintable(secretText));
    QVERIFY(m_core->bookmarkShareText(999999).isEmpty());
}

// (436) "Show in New episodes": hidden ones first, each part by title, with the newest date
// (444, review 1.7.3) Two duplicate subscriptions merged: the favorite of the old episode and the
// download taken over by the remaining one are not lost (the old id is told for the kept marks)
void DataTest::mergePodcasts_favoritesAndDownloadFollow()
{
    const Show from = addShow(QStringLiteral("Old"), 2);
    const Show into = addShow(QStringLiteral("New"), 2);
    QSqlQuery q(db()->handle());
    // the first episode of both is the same one (same guid)
    QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET guid = 'same-1' WHERE id IN (%1, %2)")
                   .arg(from.episodes.at(0)).arg(into.episodes.at(0))));
    QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET download_state = 2, download_path = '/tmp/x.mp3' WHERE id = %1")
                   .arg(from.episodes.at(0))));
    QVERIFY(q.exec(QStringLiteral("INSERT INTO favorites (episode_id, added) VALUES (%1, 5)").arg(from.episodes.at(0))));
    QVERIFY(db()->mergePodcasts(from.id, into.id));
    QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM favorites WHERE episode_id = %1").arg(into.episodes.at(0))));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 1);
    const auto moved = db()->lastMergeDownloads();
    QCOMPARE(moved.size(), 1);
    QCOMPARE(moved.at(0).first, from.episodes.at(0));
    QCOMPARE(moved.at(0).second, into.episodes.at(0));
}

// (442) An OPML file outside Downloads/Music/Videos/card: Sailjail hides the folder, the answer
// is the hint "move it to Downloads", not "not found"; in Downloads a missing file is "not found"
void DataTest::opmlInfo_sailjailHintOutsideAllowedFolders()
{
    const QString home = QDir::homePath();
    const QVariantMap outside = m_core->opmlInfo(home + QStringLiteral("/Documents/none-here.opml"));
    QCOMPARE(outside.value(QStringLiteral("ok")).toBool(), false);
    QVERIFY(outside.value(QStringLiteral("error")).toString().contains(QStringLiteral("Downloads")));
    QVERIFY(!outside.value(QStringLiteral("error")).toString().contains(QStringLiteral("not found")));
    const QVariantMap inside = m_core->opmlInfo(home + QStringLiteral("/Downloads/none-here.opml"));
    QCOMPARE(inside.value(QStringLiteral("ok")).toBool(), false);
    QVERIFY(inside.value(QStringLiteral("error")).toString().contains(QStringLiteral("not found")));
}

void DataTest::newChoice_hiddenFirstWithNewest()
{
    const Show b = addShow(QStringLiteral("Bravo"), 2);
    const Show a = addShow(QStringLiteral("Alpha"), 1);
    const Show z = addShow(QStringLiteral("Zulu"), 1);
    const Show y = addShow(QStringLiteral("Yankee"), 1);
    QVERIFY(db()->setHiddenFromNew(QList<qint64>() << z.id << y.id));
    const QVariantList list = m_core->newChoicePodcasts(true);
    QStringList order;
    for (int i = 0; i < list.size(); ++i) {
        order << list.at(i).toMap().value(QStringLiteral("title")).toString();
    }
    QCOMPARE(order, QStringList() << QStringLiteral("Yankee") << QStringLiteral("Zulu")
                                  << QStringLiteral("Alpha") << QStringLiteral("Bravo"));
    QVERIFY(list.at(0).toMap().value(QStringLiteral("hidden")).toBool());
    QVERIFY(!list.at(2).toMap().value(QStringLiteral("hidden")).toBool());
    // Bravo's newest episode: the second (published a day later), in ms
    QCOMPARE(qint64(list.at(3).toMap().value(QStringLiteral("newest")).toDouble()), qint64(1700000000 + 86400) * 1000);
    Q_UNUSED(a)
    Q_UNUSED(b)
}

#include "tst_datatest.moc"
