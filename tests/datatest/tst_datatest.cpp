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
#include "archiver.h"
#include "cardfolder.h"
#include "database.h"
#include "downloadmanager.h"
#include "downloadmover.h"
#include "feedtypes.h"
#include "folderextras.h"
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

    // Q10-Q12: "N downloads are not at the chosen place"
    void misplaced_cardChosenDownloadsOnPhone();
    void misplaced_cardMissing_blockedNotMovable();
    void misplaced_afterTheMove_gone();
    void misplaced_playedNothingToCountWhenAtTarget();

    // S1: playlist after a move
    void folders_otherPodcastDuringMove_writtenAfterMove();
    void folders_movedPodcastGetsPlaylistInNewFolder();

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
    // The migrated database: schema 18, all old data, the new columns at their defaults
    QCOMPARE(userVersionOf(path), 18);
    withRaw(path, true, [&](QSqlDatabase &raw) {
        const QStringList episodeColumns = columnsOf(raw, QStringLiteral("episodes"));
        QVERIFY(episodeColumns.contains(QStringLiteral("chapters_source")));
        QVERIFY(episodeColumns.contains(QStringLiteral("notes_checked")));
        QCOMPARE(dumpAll(raw, beforeColumns), before);      // every old cell of every table is unchanged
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
    QCOMPARE(userVersionOf(path), 18);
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
    QVERIFY(list.at(0).contains(QStringLiteral("Not a gPodder 4 database")));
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

QTEST_GUILESS_MAIN(DataTest)

#include "tst_datatest.moc"
