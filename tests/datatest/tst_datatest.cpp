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

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QRunnable>
#include <QThread>
#include <unistd.h>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtCore>
#include <QtGui>
#include <QtNetwork>
#include <QtQml>
#include <QtSql>
#include <QGuiApplication>
#include <QtTest>
#include <functional>
#include <memory>
#include <fcntl.h>
#include "../../src/applog.h"
#include <sys/stat.h>
#include <utime.h>

#include <QTcpServer>
#include <QTcpSocket>
#include <functional>

#define private public
#include "appcore.h"
#include "appimport.h"
#include "archiver.h"
#include "cardfolder.h"
#include "database.h"
#include "syncengine.h"
#include "filenames.h"
#include "downloadmanager.h"
#include "downloadmover.h"
#include "emptyfolders.h"
#include "episodelistmodel.h"
#include "feedtypes.h"
#include "folderextras.h"
#include "gpodderfiles.h"
#include "gpodderimport.h"
#include "notesscan.h"
#include "overview.h"
#include "removablemedia.h"
#include "savedtext.h"
#include "shownoteschapters.h"
#include "feedupdater.h"
#include "transcriptmanager.h"
#include "transcriptfetcher.h"
#include "transcriptmodel.h"
#include "transcriptcopies.h"
#include "webdavbackup.h"
#include "databasecopy.h"
#include "backuppack.h"
#include "cardbackups.h"
#include "gzipfile.h"
#include "localfolders.h"
#include "localscan.h"
#include "logscrub.h"
#include "urlmask.h"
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

// (472) A small WebDAV server: one folder in memory
class FakeCloud : public QTcpServer
{
public:
    enum Mode { Normal, FailPut, Silent };
    FakeCloud()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = nextPendingConnection()) {
                QSharedPointer<QByteArray> in(new QByteArray);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, in]() {
                    in->append(socket->readAll());
                    answer(socket, in.data());
                });
            }
        });
    }
    QString address() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

    QMap<QString, QByteArray> files;
    Mode mode = Normal;
    int puts = 0;
    bool wrongSize = false;         // the list does not have the size that was sent
    QByteArray mtime;

private:
    static QByteArray header(const QByteArray &head, const char *name)
    {
        const QList<QByteArray> lines = head.split('\n');
        for (int i = 0; i < lines.size(); ++i) {
            if (lines.at(i).toLower().startsWith(QByteArray(name) + ':')) {
                return lines.at(i).mid(int(qstrlen(name)) + 1).trimmed();
            }
        }
        return QByteArray();
    }
    void answer(QTcpSocket *socket, QByteArray *in)
    {
        const int end = in->indexOf("\r\n\r\n");
        if (end < 0) {
            return;
        }
        const QByteArray head = in->left(end);
        const int length = header(head, "content-length").toInt();
        const QByteArray verb = head.left(head.indexOf(' '));
        if (in->size() < end + 4 + length) {
            return;
        }
        const QByteArray sent = in->mid(end + 4, length);
        const QString name = QString::fromLatin1(head.split(' ').value(1)).section(QLatin1Char('/'), -1);
        in->clear();
        QByteArray status = "201 Created";
        QByteArray body;
        if (verb == "PUT") {
            ++puts;
            mtime = header(head, "x-oc-mtime");
            files.insert(name, mode == FailPut ? sent.left(sent.size() / 2) : sent);
            if (mode == FailPut) {
                status = "500 Error";
            } else if (mode == Silent) {
                return;
            }
        } else if (verb == "MOVE") {
            const QString to = QString::fromLatin1(header(head, "destination")).section(QLatin1Char('/'), -1);
            files.insert(to, files.take(name));
        } else if (verb == "DELETE") {
            files.remove(name);
            status = "200 OK";
        } else if (verb == "GET") {
            if (mode == Silent) {
                return;
            }
            status = files.contains(name) ? "200 OK" : "404 Not Found";
            body = files.value(name);
        } else if (verb == "PROPFIND") {
            status = "207 Multi-Status";
            body = "<d:multistatus xmlns:d=\"DAV:\">";
            const QStringList names = files.keys();
            for (int i = 0; i < names.size(); ++i) {
                body += "<d:response><d:href>/x/Sailcast-Backups/" + names.at(i).toLatin1() + "</d:href><d:propstat><d:prop><d:getcontentlength>"
                        + QByteArray::number(wrongSize ? 1 : files.value(names.at(i)).size())
                        + "</d:getcontentlength></d:prop></d:propstat></d:response>";
            }
            body += "</d:multistatus>";
        }
        socket->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    }
};

// (478) A media file of 2000 bytes: the first request gets half of it and then nothing, one with
// "Range: bytes=1000-" the rest
class HalfFile : public QTcpServer
{
public:
    HalfFile()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = nextPendingConnection()) {
                QSharedPointer<QByteArray> in(new QByteArray);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, in]() {
                    in->append(socket->readAll());
                    if (in->indexOf("\r\n\r\n") < 0) {
                        return;
                    }
                    const bool rest = in->toLower().contains("range: bytes=1000-");
                    ranges += rest ? 1 : 0;
                    in->clear();
                    socket->write(rest ? QByteArray("HTTP/1.1 206 Partial Content\r\nContent-Length: 1000\r\n\r\n")
                                       : QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 2000\r\n\r\n"));
                    socket->write(QByteArray(1000, rest ? 'b' : 'a'));
                });
            }
        });
    }
    QString address(const QString &name) const
    {
        return QStringLiteral("http://127.0.0.1:%1/%2.mp3").arg(serverPort()).arg(name);
    }
    int ranges = 0;
};

// (489) A media file of 8 MB, all at once
class BigFile : public QTcpServer
{
public:
    enum { Size = 8 * 1024 * 1024 };
    BigFile()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [socket]() {
                    if (!socket->readAll().contains("\r\n\r\n")) {
                        return;
                    }
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(int(Size)) + "\r\n\r\n");
                    socket->write(content());
                });
            }
        });
    }
    static QByteArray content()
    {
        QByteArray data(Size, 0);
        for (int i = 0; i < Size; ++i) {
            data[i] = char(i % 251);
        }
        return data;
    }
    QString address() const { return QStringLiteral("http://127.0.0.1:%1/big.mp3").arg(serverPort()); }
};

// (489) Keeps the writer thread busy, as a slow card
class Sleeper : public QRunnable
{
public:
    explicit Sleeper(int ms) : m_ms(ms) {}
    void run() override { QThread::msleep(m_ms); }
private:
    int m_ms;
};

static QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

static void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size());
}

// (473) A backup as it was before they were packed: "x.db.gz" becomes "x.db"
static QString unpacked(const QString &packed)
{
    const QString path = packed.left(packed.size() - 3);
    if (!packed.endsWith(QStringLiteral(".db.gz")) || GzipFile::unpack(packed, path, 100 * 1024 * 1024) != GzipFile::Ok) {
        return QString();
    }
    QFile::remove(packed);
    return path;
}

static int podcastsIn(const QString &file)
{
    int count = -1;
    withRaw(file, true, [&count](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        count = q.exec(QStringLiteral("SELECT COUNT(*) FROM podcasts")) && q.next() ? q.value(0).toInt() : -1;
    });
    return count;
}

class DataTest : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    // (489) card downloads written in a thread of their own, several kept / no longer kept
    void cardWriter_inOrderAndHandedOver();
    void cardDownload_resumedThroughTheWriter();
    void cardDownload_slowCardBrakesTheNetwork();
    void cardDownload_cancelledWhilePaused();
    void keepSeveral_andStopKeepingWithDelete();
    void versionHistory_newForTheUser();

    // (454) language of exports and shared texts
    void exportLanguage_shareTextAndHtml();
    // (456) bookmarks page: groups, filter, search
    void bookmarkRows_groupsFilterSearch();
    // (457) folders of the favorites: default, by hand, names, deleting, the list
    void favoriteFolders_defaultByHandAndList();
    // (461) Saved page as Markdown text: writing, reading, hashes
    void lists_createRenameAndOneListPerEpisode();
    void lists_playbackStaysInTheList();
    void lists_playNextGoesIntoTheRunningList();
    void lists_clearDeleteAndPlayed();
    void lists_moveKeepsTheDownloadState();
    // (490) "Remove several …", "Move several …", "Delete several …"
    void several_queueRemoveAndMove();
    void several_favoritesFoldersAndBookmarks();
    void several_whatDeleteAndKeepTake();
    void lists_migrationFrom23();
    void lists_surviveARestore();
    void listRules_matching_data();
    void listRules_matching();
    void listRules_wordsAndJson();
    void listRules_foldAsTheSearch();
    void listRules_descriptionAsTheReaderSeesIt();
    void listRules_afterTheListRanOut();
    void listRules_sourceGoneWhileEditing();
    void listRules_updateFillsTheFirstMatchingList();
    void listRules_whatStaysOut();
    void listRules_beforeAutoAdd();
    void listRules_fillUp();
    void listRules_fillOfTwoListsAndRestore();
    void listRules_deletedAndMergedSources();
    void listRules_summary();
    void listRules_sentence();
    void listRules_previewIsWhatIsAdded();
    void listRules_previewMarks();
    void listRules_runTime();
    void listRules_notNewest();
    void listRules_newestOnlyAtUpdates();
    void listRules_newestOnlyFill();
    void listRules_newestOnlyAddAndRemove();
    void listRules_whatNoLongerMatches();
    void listRules_changed();
    void shownError_serverReplied();
    void podnews_leftOutWhileGone();
    void listRules_length();
    void listRules_lengthAtUpdates();
    void listRules_moveFromPlaylist();
    void listRules_moveNewestOnly();
    void listRules_newerOneDoesNotCome();
    void listRules_numbersWithNewestOnly();
    void listRules_moveIntoAFinishedList();
    void listRules_stopFilling();
    void listRules_previewRows();
    void listDownloads();
    void listRules_podcastName();
    void downloads_holdWithoutWifi();
    void local_addAndOrder();
    void local_progressAndMarks();
    void local_rescanKeepsProgress();
    void local_filesStayUntouched();
    void local_wrappersRefuse();
    void local_nothingLeavesThePhone();
    void local_neverNew();
    void local_restoreAndRestartProtect();
    void local_refusedFolders();
    void local_ownFilesInside();
    void local_bookPlace();
    void overview_numbers();
    void overview_files();
    void overview_yearLine();
    void unsubscribe_countsTheEpisodeInThePlayer();
    void unsubscribe_leavesKeptCardFiles();
    void mark_booksLeftOut();
    void merge_cardKeepFollows();
    void delete_archiveCopyAndPendingStay();
    void rescan_keptAgain();
    void privacy_privateAddressesAndLogPaths();
    void unsubscribeMany_oneSeries();
    void htmlExport_countedAsLoaded();
    void local_newFolderName();
    void local_otherPhone();
    void local_cardAway();
    void log_endedSilently();
    void local_podcastKind();
    void local_goesOnInOrder();
    void local_listRules();
    void downloads_retryAndConsent();
    void local_nestedAndRemovedBooks();
    void savedText_roundTrip();
    void savedText_readingVersionAndLayout();
    void savedText_noSecretsInTheFile();
    void savedText_hashes();
    void savedText_parserRobustness();
    void savedText_limitsAndEncoding();
    void savedText_reviewFindings();
    // (461) step 2: the export from the database
    void savedExport_documentPrivacyFilesAndLanguages();
    void savedExport_privacyEdgesOrderAndSpeed();
    // (461) step 3: the plan of reading a saved text again (read only) and its preview
    void savedImport_planRoundTripAndIdempotence();
    void savedImport_matchingEpisodes();
    void savedImport_foldersAndLimits();
    void savedImport_dailyShowWithTheSameTitle();
    void savedImport_duplicatesAndCompleting();
    void savedImport_previewOfAFile();
    void savedImport_applyAndRepeat();
    void savedImport_applyRollback();
    void savedImport_applyIsFast();
    void savedFormat_scriptAndDocumentMatchTheApp();
    void hiddenFromNew_undoOfAllAndNone();
    // (458) one folder per episode for the favorite and the bookmarks; schema 21 copies the marks of 20
    void savedFolders_oneFolderForHeartAndBookmarks();
    void migration_v20marksAreCopied();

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
    // (467) after the move to a new phone
    void backup_ofAnotherPhoneStays();
    void backup_notDueRightAfterForeignRestore();
    void backup_nextcloudOnlyOwnFiles();
    void nextcloud_brokenUploadKeepsTheOldOne();
    void nextcloud_fetchBothKinds();
    void gzip_damagedAndTooLarge();
    void copy_whileTheAppWrites();
    void restore_nothingChangesMeanwhile();
    void restore_refusedFilesChangeNothing();
    void restore_interrupted();
    void backup_madeAt();
    // (473) packed backups
    void pack_newOnesAndTheHead();
    void pack_olderOnesOnce();
    void pack_interruptedAndDoubles();
    void pack_onACard();
    void pack_schemaCopies();
    void restore_fromPackedOnes();
    void merge_waitsAndKeepsTheLastCopy();
    void cloud_cleanUp();
    void cloud_cleanUpNeverDeletesTooEarly();
    void backupStopped_messageGoes();
    void migration_oldCopiesRemoved();
    void restoreState_onlyWhatWasNotFound();
    void restoreState_passwordsAndDismiss();
    void transcripts_offersInDatabase();
    // (468) loading, reading, following addresses, clean-up
    void transcripts_addressRules();
    void transcripts_loadReadRemove();
    void transcripts_badAnswersKeepTheGoodOne();
    void transcripts_loginOnlyToTheFeedsHost();
    void transcripts_newAddressAndUnsubscribe();
    void transcripts_modelRowsAndSearch();
    void transcripts_modelVoicesMarksChapters();
    void transcripts_besideKeptEpisodes();
    void transcripts_copyInterrupted();
    void transcripts_copiesOfOthersStay();
    // (469) backup, a copy as a file, a paragraph as text
    void transcripts_inTheBackup();
    void transcripts_saveAndShare();
    // (470) a file of the user, several paragraphs, an imported episode gets the feed's guid
    void transcripts_ownFile();
    void transcripts_passages();
    void transcripts_followNewGuid();
    // (474)
    void transcripts_byItselfRules();
    void transcripts_newEpisodes();
    void transcripts_failuresAndExpiry();
    void transcripts_task();
    void transcripts_taskServers();
    void transcripts_listAfterCrash();
    void transcripts_searchInApp();
    void savedText_quotes();
    // 464: backup of another phone, files of all podcasts
    void foreign_foldersBecomeOurs();
    void foreign_sameHomeOnlyIdDiffers();
    void samePhone_nothingRewritten();
    void noId_sameHome_nothingRewritten();
    void foreign_archiveFolderNotUsable();
    void foreign_failedImportKeepsOldMarks();
    void relink_manyPodcastsAndSameTitles();
    void relink_filesCopiedLater();
    void relink_keptAtAnotherPlace();
    void relink_noAutomaticDeletingBefore();
    void relink_goesOnAfterRestart();
    void relink_twiceIsTheSame();
    void foreign_undo();
    void foreign_passwordOfOtherPodcast();
    void foreign_syncPasswordOfOtherAccount();
    void archiveReset_filesStayProtected();
    void rekeep_downloadedAgain();
    void rekeep_inThePlayer();
    void rekeep_whileSearching();
    // (488)
    void delete_inPortions();
    void delete_appClosedBetweenPortions();
    void keepAuto_whenFinished();
    void keepAuto_inThePlayer();
    void keepAuto_card();
    void keepAuto_afterMove();
    void keepAuto_markCleared();
    void keepAuto_otherFileSystem();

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
    // (445) The hearts: set and taken away, the list (latest first), counts, unsubscribe
    void favorites_setListCountAndCascade();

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
    // (489) A running card download as start() leaves it, without the card checks
    DownloadManager::JobPtr cardDownload(const Show &s, const QString &url, const QString &target);
    // An update that brings new episodes with these titles (and descriptions), as after a feed
    QList<qint64> update(const Show &show, const QStringList &titles, const QStringList &descriptions = QStringList());
    static QVariantMap ruleMap(const QString &words, const QString &without = QString(),
                               const QList<qint64> &podcasts = QList<qint64>(),
                               const QList<qint64> &folders = QList<qint64>(), bool description = false);
    int m_updateCounter = 0;
    QString touch(const QString &path, const QByteArray &content = QByteArray("audio"));
    QString download(qint64 episodeId, const QString &folder, const QString &fileName, bool archiveFile = false);
    EpisodeRow row(qint64 episodeId) const { return db()->episode(episodeId); }
    void setLocation(qint64 podcastId, const QString &location);
    QString insertCard(const QString &name = QStringLiteral("SDCARD"));
    void removeCardEntries();
    void finishCopies();
    bool restored(const QString &path);
    QString backedUp();
    QString localBackup();
    void newCore();
    // (478) Audio folders of the user
    QString makeBooks(const QString &name = QStringLiteral("Hoerbuecher"));
    void finishScan();
    bool addBooks(const QString &root, const QString &folder = QString());
    int bookId(const QString &folder);
    void runRelink();
    QString foreignBackup(bool withId);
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

// (472) Copies are made in a worker: here waited for, and only its answer is delivered (the
// event loop of the app does not run in these tests)
void DataTest::finishCopies()
{
    m_core->m_copier->m_pool.waitForDone();
    QCoreApplication::sendPostedEvents(m_core->m_copier);
}

bool DataTest::restored(const QString &path)
{
    bool result = false;
    const QMetaObject::Connection c = connect(m_core.get(), &AppCore::restoreFinished, m_core.get(), [&result](bool ok) { result = ok; });
    if (m_core->restoreBackup(path)) {
        finishCopies();
    }
    disconnect(c);
    return result;
}

QString DataTest::backedUp()
{
    QString made;
    const QMetaObject::Connection c = connect(m_core->m_copier, &DatabaseCopy::backedUp, m_core.get(),
                                              [&made](int error, const QString &path, bool) { made = error == 0 ? path : QString(); });
    if (m_core->requestBackup(AppCore::BackupRequest())) {
        finishCopies();
    }
    disconnect(c);
    return made;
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
        // (475) and schema 24: the own lists
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE lists")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("DROP INDEX queue_list")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("ALTER TABLE queue DROP COLUMN list_id")), qPrintable(q.lastError().text()));
        // (474) and schema 23: marks and index of the transcripts
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE transcript_marks")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("DROP INDEX episodes_transcripts")), qPrintable(q.lastError().text()));
        // (467) and schema 22: the transcripts the feed offers
        QVERIFY2(q.exec(QStringLiteral("ALTER TABLE episodes DROP COLUMN transcripts")), qPrintable(q.lastError().text()));
        // (434) and schema 19: the table favorites
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE favorites")), qPrintable(q.lastError().text()));
        // (457) and schema 20: the folders of the favorites
        // (458) and schema 21: the folder of an episode
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE episode_folders")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE favorite_folders")), qPrintable(q.lastError().text()));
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
    // The migrated database: schema 22, all old data, the new columns at their defaults
    QCOMPARE(userVersionOf(path), Database::schemaVersion());
    withRaw(path, true, [&](QSqlDatabase &raw) {
        const QStringList episodeColumns = columnsOf(raw, QStringLiteral("episodes"));
        QVERIFY(episodeColumns.contains(QStringLiteral("chapters_source")));
        QVERIFY(episodeColumns.contains(QStringLiteral("notes_checked")));
        QMap<QString, QStringList> after = dumpAll(raw, beforeColumns);
        QVERIFY(after.contains(QStringLiteral("favorites")));      // (434) schema 19: new and empty
        QVERIFY(after.value(QStringLiteral("favorites")).isEmpty());
        after.remove(QStringLiteral("favorites"));
        QVERIFY(after.contains(QStringLiteral("favorite_folders")));   // (457) schema 20: new and empty
        QVERIFY(after.value(QStringLiteral("favorite_folders")).isEmpty());
        after.remove(QStringLiteral("favorite_folders"));
        QVERIFY(after.contains(QStringLiteral("episode_folders")));    // (458) schema 21: new and empty
        QVERIFY(after.value(QStringLiteral("episode_folders")).isEmpty());
        after.remove(QStringLiteral("episode_folders"));
        QVERIFY(after.contains(QStringLiteral("transcript_marks")));   // (474) schema 23: new and empty
        QVERIFY(after.value(QStringLiteral("transcript_marks")).isEmpty());
        after.remove(QStringLiteral("transcript_marks"));
        QVERIFY(after.contains(QStringLiteral("lists")));      // (475) schema 24: new and empty
        QVERIFY(after.value(QStringLiteral("lists")).isEmpty());
        after.remove(QStringLiteral("lists"));
        after.remove(QStringLiteral("sqlite_sequence"));       // of the AUTOINCREMENT ids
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
    QCOMPARE(userVersionOf(path), Database::schemaVersion());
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
    const QString backup = backedUp();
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
    QVERIFY(restored(backup));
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
    const QString backup = backedUp();
    const int playing = int(s.episodes.at(1));
    m_core->setCurrentEpisode(playing);
    QVERIFY(restored(backup));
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
    restored(foreign);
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
    const QString backup = backedUp();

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

    QVERIFY(restored(backup));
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
    const QString backup = backedUp();
    // later state
    QVERIFY(db()->recordPlayback(s.episodes.at(0), 0, 500, 600));
    QVERIFY(db()->markUnplayed(s.episodes.at(1)));
    QVERIFY(db()->queueAdd(s.episodes.at(3), false));
    QVERIFY(db()->queueRemove(s.episodes.at(2)));
    m_core->reloadQueue();
    QVERIFY(m_core->m_queue.contains(int(s.episodes.at(3))));

    QVERIFY(restored(backup));
    QCOMPARE(row(s.episodes.at(0)).position, 100);
    QVERIFY(row(s.episodes.at(1)).played);
    QCOMPARE(m_core->m_queue, QSet<int>() << int(s.episodes.at(2)));
    QCOMPARE(db()->queueIds(), QList<qint64>() << s.episodes.at(2));
}

// "Restore" of the undo copy gives the state from before the restore back (also current episode logic)
void DataTest::restore_undoCopyBringsTheLaterStateBack()
{
    {   // (473) The mark is still set, but there is no new copy: the packed one is the only one
        const QString packed = m_core->backupDirectory() + QStringLiteral("/before-restore.db.gz");
        QVERIFY(QDir().mkpath(m_core->backupDirectory()));
        writeFile(packed, "the only one");
        db()->setSetting(QStringLiteral("restore.undo"), QStringLiteral("1"));
        m_core->finishUndo();
        QVERIFY(QFile::exists(packed));
        QCOMPARE(db()->setting(QStringLiteral("restore.undo")), QString());
        QVERIFY(QFile::remove(packed));
    }
    const Show first = addShow(QStringLiteral("First"), 2);
    const QString backup = backedUp();
    const Show second = addShow(QStringLiteral("Second"), 2);
    QVERIFY(restored(backup));
    QCOMPARE(db()->stats().podcasts, 1);
    const QString undo = m_core->backupDirectory() + QStringLiteral("/before-restore.db");
    QVERIFY(QFile::exists(undo));
    m_core->setCurrentEpisode(int(first.episodes.at(0)));
    QVERIFY(restored(undo));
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
    restored(bad);
    const QString text = messagesOf(messages).join(QLatin1Char('\n'));
    QVERIFY2(text.contains(QStringLiteral("Import failed")) && text.contains(QStringLiteral("Nothing was changed")),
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
    const QString backup = backedUp();
    addShow(QStringLiteral("More"), 1);
    QVERIFY(m_core->startDownload(int(s.episodes.at(0))));     // queued in the DownloadManager
    QVERIFY(m_core->m_downloads->isBusy());
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QVERIFY(!restored(backup));
    QVERIFY(messagesOf(messages).join(QLatin1Char('\n')).contains(QStringLiteral("Please wait until updates and downloads")));
    QCOMPARE(db()->stats().podcasts, 2);        // nothing replaced
}

// ===========================================================================
// 464: restore of a backup of another phone, the files of all podcasts
// ===========================================================================

// The timer steps without the event loop
void DataTest::runRelink()
{
    for (int i = 0; i < 1000 && m_core->m_relink.active; ++i) {
        m_core->relinkStep();
    }
    QVERIFY(!m_core->m_relink.active);
    QVERIFY(!m_core->relinkPending());
}

// A backup of this state as the phone of "nemo" would have written it (withId: 464 or later)
QString DataTest::foreignBackup(bool withId)
{
    const QString path = QDir(m_home).filePath(QStringLiteral("other-phone.db"));
    QFile::remove(path);
    m_core->copyDatabaseTo(path);
    const QString from = m_home;
    withRaw(path, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("PRAGMA journal_mode=DELETE"));
        q.finish();
        const QStringList sql {
            QStringLiteral("UPDATE episodes SET download_path = replace(download_path, '%1/', '/home/nemo/')").arg(from),
            QStringLiteral("UPDATE episodes SET download_path = replace(download_path, '/run/media/home/', '/run/media/nemo/')"),
            QStringLiteral("UPDATE settings SET value = replace(value, '%1/', '/home/nemo/') WHERE key LIKE 'archive.%'").arg(from),
            withId ? QStringLiteral("UPDATE settings SET value = '/home/nemo' WHERE key = 'backup.home'")
                   : QStringLiteral("DELETE FROM settings WHERE key LIKE 'backup.%'"),
            QStringLiteral("UPDATE settings SET value = '0123456789abcdef0123456789abcdef' WHERE key = 'backup.installId'")
        };
        for (int i = 0; i < sql.size(); ++i) {
            QVERIFY2(q.exec(sql.at(i)), qPrintable(q.lastError().text()));
        }
    });
    return path;
}

void DataTest::foreign_foldersBecomeOurs()
{
    for (int withId = 0; withId < 2; ++withId) {
        const Show s = addShow(QStringLiteral("Show %1").arg(withId), 4);
        const QString archive = joined(m_home, QStringLiteral("Music/Archive"));
        const QString oldArchive = joined(m_home, QStringLiteral("Music/Before"));
        db()->setSetting(QStringLiteral("archive.dir"), archive);
        db()->setSetting(QStringLiteral("archive.oldRoots"), oldArchive + QLatin1Char('\n') + musicRoot());
        const QString plain = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
        const QString kept = download(s.episodes.at(1), joined(archive, QStringLiteral("S")), QStringLiteral("b.mp3"), true);
        const QString keptOld = download(s.episodes.at(2), joined(oldArchive, QStringLiteral("S")), QStringLiteral("c.mp3"), true);
        db()->setDownloaded(s.episodes.at(3), QStringLiteral("/run/media/home/CARD/Podcasts/S/d.mp3"));
        const QString file = foreignBackup(withId == 1);

        QVERIFY(restored(file));
        QCOMPARE(row(s.episodes.at(0)).downloadPath, plain);
        QCOMPARE(row(s.episodes.at(1)).downloadPath, kept);
        QCOMPARE(row(s.episodes.at(2)).downloadPath, keptOld);
        QCOMPARE(row(s.episodes.at(3)).downloadPath, QStringLiteral("/run/media/home/CARD/Podcasts/S/d.mp3"));
        QCOMPARE(db()->setting(QStringLiteral("archive.dir")), archive);
        QCOMPARE(m_core->oldArchiveRoots(), QStringList() << oldArchive << musicRoot());
        QVERIFY(m_core->isKept(row(s.episodes.at(1))));
        QVERIFY(m_core->isKept(row(s.episodes.at(2))));
        runRelink();
        const QVariantMap r = m_core->restoreResult();
        QVERIFY(r.value(QStringLiteral("foreign")).toBool());
        QCOMPARE(r.value(QStringLiteral("missing")).toInt(), 0);
        QVERIFY(r.value(QStringLiteral("absent")).toInt() >= 1);      // the card is not there: no loss, not missing
        QCOMPARE(row(s.episodes.at(3)).downloaded, true);
        QCOMPARE(r.value(QStringLiteral("found")).toInt() + r.value(QStringLiteral("absent")).toInt(),
                 r.value(QStringLiteral("wanted")).toInt());
    }
}

void DataTest::foreign_sameHomeOnlyIdDiffers()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString path = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
    db()->setSetting(QStringLiteral("archive.dir"), joined(m_home, QStringLiteral("Music/New")));
    const QString backup = backedUp();
    m_core->m_installId = QString(32, QLatin1Char('f'));     // another installation
    QVERIFY(restored(backup));
    QVERIFY(m_core->restoreResult().value(QStringLiteral("foreign")).toBool());
    QCOMPARE(row(s.episodes.at(0)).downloadPath, path);
    // the folder of the other phone is made here (its files may be copied later)
    QCOMPARE(m_core->archiveRoot(), joined(m_home, QStringLiteral("Music/New")));
    QVERIFY(QFileInfo(m_core->archiveRoot()).isDir());
}

void DataTest::samePhone_nothingRewritten()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
    db()->setDownloaded(s.episodes.at(1), QStringLiteral("/run/media/other/CARD/x.mp3"));
    db()->setSetting(QStringLiteral("archive.dir"), joined(m_home, QStringLiteral("Music/Gone")));
    const QString id = m_core->installId();
    QCOMPARE(id.size(), 32);
    const QString backup = backedUp();
    newCore();
    QCOMPARE(m_core->installId(), id);      // kept over a restart
    QVERIFY(restored(backup));
    QVERIFY(!m_core->restoreResult().value(QStringLiteral("foreign")).toBool());
    QCOMPARE(row(s.episodes.at(1)).downloadPath, QStringLiteral("/run/media/other/CARD/x.mp3"));
    QCOMPARE(db()->setting(QStringLiteral("archive.dir")), joined(m_home, QStringLiteral("Music/Gone")));
    runRelink();
}

void DataTest::noId_sameHome_nothingRewritten()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString path = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
    db()->setSetting(QStringLiteral("archive.dir"), joined(m_home, QStringLiteral("Music/Own")));
    const QString backup = unpacked(backedUp());
    withRaw(backup, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("DELETE FROM settings WHERE key LIKE 'backup.%'")));
    });
    // the same file through "Import" (until 463 it reset the folders) and through "Restore"
    QVERIFY(restored(backup));
    QCOMPARE(db()->setting(QStringLiteral("archive.dir")), joined(m_home, QStringLiteral("Music/Own")));
    QVERIFY(!m_core->restoreResult().value(QStringLiteral("foreign")).toBool());
    QVERIFY(restored(backup));
    QCOMPARE(db()->setting(QStringLiteral("archive.dir")), joined(m_home, QStringLiteral("Music/Own")));
    QCOMPARE(row(s.episodes.at(0)).downloadPath, path);
}

void DataTest::foreign_archiveFolderNotUsable()
{
    addShow(QStringLiteral("Show"), 1);
    db()->setSetting(QStringLiteral("archive.dir"), QStringLiteral("/tmp-of-the-desktop/podcasts"));
    QVERIFY(restored(foreignBackup(true)));
    QCOMPARE(m_core->archiveRoot(), musicRoot());
    QCOMPARE(m_core->m_archiver->archiveRoot(), musicRoot());
    runRelink();
    QVERIFY(m_core->restoreResult().value(QStringLiteral("archiveReset")).toBool());
    // on a memory card: it stays, the card may come later
    db()->setSetting(QStringLiteral("archive.dir"), QStringLiteral("/run/media/home/CARD/Archive"));
    const QString file = foreignBackup(true);
    withRaw(file, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("UPDATE settings SET value = '/run/media/nemo/CARD/Archive' WHERE key = 'archive.dir'"));
    });
    QVERIFY(restored(file));
    QCOMPARE(db()->setting(QStringLiteral("archive.dir")), QStringLiteral("/run/media/home/CARD/Archive"));
}

void DataTest::foreign_failedImportKeepsOldMarks()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(0), true);
    const QString bad = foreignBackup(true);
    withRaw(bad, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.exec(QStringLiteral("UPDATE settings SET value = '' WHERE key = 'kept.byHand'"));
        // the folders cannot be written: the whole import has to fail
        QVERIFY(q.exec(QStringLiteral("CREATE TRIGGER no_paths BEFORE UPDATE OF download_path ON episodes"
                                      " BEGIN SELECT RAISE(ABORT, 'no'); END")));
    });
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QVERIFY(!restored(bad));
    QVERIFY(messagesOf(messages).join(QLatin1Char('\n')).contains(QStringLiteral("The previous data is back")));
    QVERIFY(m_core->keptByHand().contains(s.episodes.at(0)));
    QVERIFY(!m_core->relinkPending());
    QVERIFY(m_core->isKept(row(s.episodes.at(0))));
}

void DataTest::relink_manyPodcastsAndSameTitles()
{
    const Show a = addShow(QStringLiteral("A"), 3);
    const Show b = addShow(QStringLiteral("B"), 3);
    // two episodes of B with the same title on the same day
    {
        QSqlQuery q(db()->handle());
        QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET title = 'Same', published = 1700000000 WHERE id IN (%1, %2)")
                       .arg(b.episodes.at(0)).arg(b.episodes.at(1))));
    }
    const QString nameA = FileNames::forEpisode(row(a.episodes.at(0)));
    const QString nameB = FileNames::forEpisode(row(b.episodes.at(0)));
    const QList<qint64> ids { a.episodes.at(0), a.episodes.at(1), b.episodes.at(0), b.episodes.at(1) };
    for (int i = 0; i < ids.size(); ++i) {
        db()->setDownloaded(ids.at(i), joined(m_home, QStringLiteral("Music/Somewhere/%1.mp3").arg(i)));     // files not copied
    }
    const QString file = foreignBackup(true);
    // copied into the folders of the app: A's first, a file of the ambiguous name, a numbered one
    touch(joined(phoneDownloads(), QStringLiteral("A/") + nameA));
    touch(joined(phoneDownloads(), QStringLiteral("B/") + nameB));
    const QFileInfo info(nameB);
    touch(joined(phoneDownloads(), QStringLiteral("B/%1 (%2).%3").arg(info.completeBaseName()).arg(b.episodes.at(1)).arg(info.suffix())));
    QVERIFY(restored(file));
    runRelink();
    QVERIFY(row(a.episodes.at(0)).downloaded);
    QVERIFY(!row(a.episodes.at(1)).downloaded);
    QVERIFY(!row(b.episodes.at(0)).downloaded);     // the plain name fits both: not guessed
    QVERIFY(row(b.episodes.at(1)).downloaded);
    const QVariantMap r = m_core->restoreResult();
    QCOMPARE(r.value(QStringLiteral("wanted")).toInt(), 4);
    QCOMPARE(r.value(QStringLiteral("found")).toInt(), 2);
    QCOMPARE(r.value(QStringLiteral("missing")).toInt(), 2);
    QCOMPARE(r.value(QStringLiteral("loadable")).toInt(), 2);
    QCOMPARE(r.value(QStringLiteral("list")).toList().first().toMap().value(QStringLiteral("podcast")).toString(), QStringLiteral("A"));
}

// (467) A backup brought from another phone is not replaced, not counted, not copied to the Nextcloud
void DataTest::backup_ofAnotherPhoneStays()
{
    addShow(QStringLiteral("Show"), 1);
    const QString dir = m_core->backupDirectory();
    QVERIFY(QDir().mkpath(dir));
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    const QString brought = dir + QStringLiteral("/sailcast-%1.db").arg(today);
    QVERIFY(QFile::rename(foreignBackup(true), brought));
    const QString old = dir + QStringLiteral("/sailcast-2020-01-01.db");
    QVERIFY(QFile::copy(brought, old));
    QFile f(brought);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray content = f.readAll();
    f.close();

    const QString second = dir + QStringLiteral("/sailcast-%1-2.db.gz").arg(today);
    QCOMPARE(backedUp(), second);
    QCOMPARE(backedUp(), second);         // the own one of today is replaced
    QVERIFY(!QFile::exists(dir + QStringLiteral("/sailcast-%1-3.db.gz").arg(today)));
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), content);
    f.close();
    QCOMPARE(m_core->backupOwner(second), m_core->installId());
    QCOMPARE(m_core->backupOwner(brought), QStringLiteral("0123456789abcdef0123456789abcdef"));
    QCOMPARE(m_core->ownBackups(), QStringList() << second);
    // Nothing is left beside the files by looking into them
    QCOMPARE(QDir(dir).entryList(QStringList() << QStringLiteral("*-wal") << QStringLiteral("*-shm")).size(), 0);

    // Six older ones of this phone: the newest 5 with today's stay, those of the other phone too
    for (int i = 1; i <= 6; ++i) {
        const QString path = dir + QStringLiteral("/sailcast-2021-01-0%1.db.gz").arg(i);
        QVERIFY(QFile::copy(second, path));
    }
    QCOMPARE(backedUp(), second);
    QCOMPARE(m_core->ownBackups().size(), 5);
    QCOMPARE(m_core->ownBackups().first(), second);
    QVERIFY(!QFile::exists(dir + QStringLiteral("/sailcast-2021-01-02.db.gz")));
    QVERIFY(QFile::exists(dir + QStringLiteral("/sailcast-2021-01-03.db.gz")));
    QVERIFY(QFile::exists(old));
    QVERIFY(QFile::exists(brought));
    int others = 0;
    const QVariantList list = m_core->localBackups();
    for (int i = 0; i < list.size(); ++i) {
        others += list.at(i).toMap().value(QStringLiteral("other")).toBool() ? 1 : 0;
    }
    QCOMPARE(others, 2);
    // Not a database at all
    QFile junk(dir + QStringLiteral("/sailcast-2019-01-01.db"));
    QVERIFY(junk.open(QIODevice::WriteOnly));
    junk.write("junk");
    junk.close();
    QCOMPARE(m_core->backupOwner(junk.fileName()), QString());
}

QString DataTest::localBackup()
{
    addShow(QStringLiteral("In the cloud"), 300);
    const QString path = joined(m_home, QStringLiteral("sailcast-2026-12-22.db"));
    m_core->copyDatabaseTo(path);
    return path;
}

static void upload(WebDavBackup *dav, const FakeCloud &cloud, const QString &local, int keep = 5, qint64 madeAt = 0)
{
    dav->upload(cloud.address(), QStringLiteral("me"), QStringLiteral("pw"), local, local + QStringLiteral(".work"),
                QStringLiteral("Sailcast-Backups"), keep, QStringLiteral("aaaaaa"), madeAt);
}

// (471) Two phones, one account: the name on the server has the tag of the phone, and only the
// files with it are replaced and pruned; those without one (before 471) stay
void DataTest::backup_nextcloudOnlyOwnFiles()
{
    FakeCloud cloud;
    const QStringList before { QStringLiteral("sailcast-2026-12-01-aaaaaa.db"), QStringLiteral("sailcast-2026-12-02-aaaaaa.db"),
                               QStringLiteral("sailcast-2026-12-02-aaaaaa.db.gz"),      // (473) both kinds: one backup
                               QStringLiteral("sailcast-2026-12-03-aaaaaa.db.gz"),
                               QStringLiteral("sailcast-2026-11-01-bbbbbb.db"), QStringLiteral("sailcast-2026-11-02-bbbbbb.db.gz"),
                               QStringLiteral("sailcast-2026-10-01.db"), QStringLiteral("sailcast-2026-10-01-2.db") };
    for (int i = 0; i < before.size(); ++i) {
        cloud.files.insert(before.at(i), "old");
    }
    const QString local = localBackup();
    WebDavBackup dav;
    QSignalSpy finished(&dav, SIGNAL(finished(bool,QString)));
    upload(&dav, cloud, local, 3, 1766400000);
    QVERIFY(dav.isUploading());
    QVERIFY(finished.wait(10000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QVERIFY(!dav.isUploading());
    QTRY_VERIFY(!cloud.files.contains(QStringLiteral("sailcast-2026-12-01-aaaaaa.db")));      // the oldest own one
    QTest::qWait(200);
    QStringList wanted = before;
    wanted.removeAll(QStringLiteral("sailcast-2026-12-01-aaaaaa.db"));
    wanted.append(QStringLiteral("sailcast-2026-12-22-aaaaaa.db.gz"));
    wanted.sort();
    QCOMPARE(QStringList(cloud.files.keys()), wanted);
    QCOMPARE(cloud.mtime, QByteArray("1766400000"));
    QVERIFY(!QFile::exists(local + QStringLiteral(".work")));
    // Packed, and the same again when unpacked
    const QString packed = joined(m_home, QStringLiteral("got.gz"));
    writeFile(packed, cloud.files.value(QStringLiteral("sailcast-2026-12-22-aaaaaa.db.gz")));
    QVERIFY(QFileInfo(packed).size() < QFileInfo(local).size() / 2);
    QCOMPARE(GzipFile::unpack(packed, joined(m_home, QStringLiteral("got.db")), 100 * 1024 * 1024), GzipFile::Ok);
    QCOMPARE(readFile(joined(m_home, QStringLiteral("got.db"))), readFile(local));
}

// (472) A backup that is there is only replaced by a complete one
void DataTest::nextcloud_brokenUploadKeepsTheOldOne()
{
    const QString name = QStringLiteral("sailcast-2026-12-22-aaaaaa.db.gz");
    const QString local = localBackup();
    FakeCloud cloud;
    cloud.files.insert(name, "complete");
    WebDavBackup dav;
    dav.setTimeLimit(400);
    QSignalSpy finished(&dav, SIGNAL(finished(bool,QString)));
    QSignalSpy stopped(&dav, SIGNAL(uploadStopped()));

    cloud.mode = FakeCloud::FailPut;            // half of it is there
    upload(&dav, cloud, local);
    QVERIFY(finished.wait(10000));
    QVERIFY(!finished.takeFirst().at(0).toBool());
    QTRY_COMPARE(QStringList(cloud.files.keys()), QStringList() << name);
    QCOMPARE(cloud.files.value(name), QByteArray("complete"));

    cloud.mode = FakeCloud::Silent;             // no answer: given up, a next one can start
    upload(&dav, cloud, local);
    QVERIFY(finished.wait(10000));
    QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("No answer")));
    finished.clear();
    QVERIFY(!dav.isRunning());

    dav.setTimeLimit(60000);                    // stopped by the user: not an error
    upload(&dav, cloud, local);
    QTRY_VERIFY(cloud.puts > 2);
    QVERIFY(dav.isRunning());
    dav.stopUpload();
    QTRY_COMPARE(stopped.count(), 1);
    QVERIFY(!dav.isRunning());
    upload(&dav, cloud, local);                 // while it is packed
    dav.stopUpload();
    QTRY_COMPARE(stopped.count(), 2);
    QCOMPARE(finished.count(), 0);
    QVERIFY(!QFile::exists(local + QStringLiteral(".work")));
    QCOMPARE(cloud.files.value(name), QByteArray("complete"));

    cloud.mode = FakeCloud::Normal;
    upload(&dav, cloud, local);
    // The list with another account meanwhile: the upload keeps its own
    dav.list(QStringLiteral("http://127.0.0.1:9"), QStringLiteral("you"), QStringLiteral("wrong"), QStringLiteral("Other"));
    QVERIFY(finished.wait(10000));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(cloud.files.value(name).startsWith("\x1f\x8b"));
    QTRY_COMPARE(QStringList(cloud.files.keys()), QStringList() << name);
}

void DataTest::nextcloud_fetchBothKinds()
{
    const QString local = localBackup();
    const QString packed = joined(m_home, QStringLiteral("p.gz"));
    QCOMPARE(GzipFile::pack(local, packed), GzipFile::Ok);
    FakeCloud cloud;
    cloud.files.insert(QStringLiteral("sailcast-a.db"), readFile(local));
    cloud.files.insert(QStringLiteral("sailcast-b.db.gz"), readFile(packed));
    cloud.files.insert(QStringLiteral("sailcast-c.db"), "<html>no backup</html>");
    WebDavBackup dav;
    QSignalSpy fetched(&dav, SIGNAL(fetched(bool,QString,QString)));
    QSignalSpy stopped(&dav, SIGNAL(fetchStopped()));
    const QString target = joined(m_home, QStringLiteral("fetched"));
    const auto fetch = [&](const char *name) {
        fetched.clear();
        dav.fetch(cloud.address(), QStringLiteral("me"), QStringLiteral("pw"), QStringLiteral("Sailcast-Backups"),
                  QLatin1String(name), target);
    };
    fetch("sailcast-a.db");
    QVERIFY(fetched.wait(10000));
    QVERIFY(fetched.first().at(0).toBool());
    QCOMPARE(readFile(target), readFile(local));
    fetch("sailcast-b.db.gz");
    QVERIFY(fetched.wait(10000));
    QVERIFY(fetched.first().at(0).toBool());
    QCOMPARE(readFile(target), readFile(packed));
    QFile::remove(target);
    fetch("sailcast-c.db");
    QVERIFY(fetched.wait(10000));
    QVERIFY(!fetched.first().at(0).toBool());
    fetch("sailcast-none.db");
    QVERIFY(fetched.wait(10000));
    QVERIFY(!fetched.first().at(0).toBool() && fetched.first().at(2).toString().contains(QStringLiteral("404")));
    cloud.mode = FakeCloud::Silent;
    fetch("sailcast-a.db");
    QTest::qWait(100);
    dav.stopFetch();
    QTRY_COMPARE(stopped.count(), 1);
    QCOMPARE(fetched.count(), 0);
    dav.setTimeLimit(300);
    fetch("sailcast-a.db");
    QVERIFY(fetched.wait(10000));
    QVERIFY(fetched.first().at(2).toString().contains(QStringLiteral("No answer")));
    QVERIFY(!dav.isFetching());
    QVERIFY(!QFile::exists(target) && !QFile::exists(target + QStringLiteral(".part")));

    // The list knows both kinds, not the file of an upload
    cloud.mode = FakeCloud::Normal;
    cloud.files.insert(QStringLiteral("upload-aaaaaa.tmp"), "x");
    QStringList names;
    connect(&dav, &WebDavBackup::listed, &dav, [&names](bool, const QList<WebDavBackup::Entry> &entries, const QString &) {
        for (int i = 0; i < entries.size(); ++i) {
            names.append(entries.at(i).name);
        }
        names.sort();
    });
    dav.list(cloud.address(), QStringLiteral("me"), QStringLiteral("pw"), QStringLiteral("Sailcast-Backups"));
    QTRY_COMPARE(names, QStringList() << QStringLiteral("sailcast-a.db") << QStringLiteral("sailcast-b.db.gz") << QStringLiteral("sailcast-c.db"));
}

void DataTest::gzip_damagedAndTooLarge()
{
    const QString source = joined(m_home, QStringLiteral("zeros"));
    const QString packed = joined(m_home, QStringLiteral("zeros.gz"));
    const QString target = joined(m_home, QStringLiteral("zeros.out"));
    writeFile(source, QByteArray(20 * 1024 * 1024, '\0'));
    QCOMPARE(GzipFile::pack(source, packed), GzipFile::Ok);
    QVERIFY(QFileInfo(packed).size() < 200 * 1024);
    QCOMPARE(GzipFile::unpack(packed, target, 1024 * 1024), GzipFile::TooLarge);
    QVERIFY(!QFile::exists(target));
    QCOMPARE(GzipFile::unpack(packed, target, 20 * 1024 * 1024), GzipFile::Ok);
    QCOMPARE(QFileInfo(target).size(), QFileInfo(source).size());
    const QByteArray whole = readFile(packed);
    writeFile(packed, whole.left(whole.size() - 5));            // cut off
    QCOMPARE(GzipFile::unpack(packed, target, 20 * 1024 * 1024), GzipFile::Damaged);
    QByteArray wrong = whole;
    wrong[wrong.size() - 7] = char(wrong.at(wrong.size() - 7) ^ 0x55);     // the checksum
    writeFile(packed, wrong);
    QCOMPARE(GzipFile::unpack(packed, target, 20 * 1024 * 1024), GzipFile::Damaged);
    QVERIFY(!QFile::exists(target));
    QAtomicInt cancel(1);
    QCOMPARE(GzipFile::pack(source, packed, &cancel), GzipFile::Stopped);
    QVERIFY(!QFile::exists(packed));
    writeFile(source, QByteArray());
    QCOMPARE(GzipFile::pack(source, packed), GzipFile::Ok);
    QCOMPARE(GzipFile::unpack(packed, target, 10), GzipFile::Ok);
}

// (472) A copy made while the app writes is one state: both values of a change, never one
void DataTest::copy_whileTheAppWrites()
{
    addShow(QStringLiteral("Show"), 400);
    QSqlQuery q(db()->handle());
    q.exec(QStringLiteral("PRAGMA wal_autocheckpoint=20"));     // written back and begun anew all the time
    q.finish();
    class Copier : public QThread
    {
    public:
        QString from, to;
        QAtomicInt left;
        QList<int> errors;
        void run() override
        {
            for (int i = 0; i < 60; ++i) {
                errors.append(DatabaseCopy::copyRunning(from, to + QString::number(i)));
            }
            left.store(1);
        }
    } copier;
    copier.from = m_core->databasePath();
    copier.to = joined(m_home, QStringLiteral("copy"));
    copier.start();
    int n = 0;
    while (copier.left.load() == 0) {
        ++n;
        QVERIFY(db()->beginBatch());
        QVERIFY(db()->setSetting(QStringLiteral("test.a"), QString::number(n)));
        QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET description = '%1' || hex(randomblob(300)) WHERE id % 7 = %2").arg(n).arg(n % 7)));
        q.finish();
        QVERIFY(db()->setSetting(QStringLiteral("test.b"), QString::number(n)));
        QVERIFY(db()->commitBatch());
    }
    copier.wait();
    QVERIFY(n > 20);
    for (int i = 0; i < 60; ++i) {
        QCOMPARE(copier.errors.at(i), int(DatabaseCopy::NoError));
        const QString file = copier.to + QString::number(i);
        QVERIFY(!QFile::exists(file + QStringLiteral("-wal")));
        withRaw(file, true, [&](QSqlDatabase &raw) {
            QSqlQuery c(raw);
            QVERIFY(c.exec(QStringLiteral("PRAGMA integrity_check")) && c.next());
            QCOMPARE(c.value(0).toString(), QStringLiteral("ok"));
            QVERIFY(c.exec(QStringLiteral("SELECT (SELECT value FROM settings WHERE key = 'test.a'),"
                                          " (SELECT value FROM settings WHERE key = 'test.b')")) && c.next());
            QCOMPARE(c.value(0).toString(), c.value(1).toString());
        });
    }
}

void DataTest::restore_nothingChangesMeanwhile()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString backup = backedUp();
    addShow(QStringLiteral("Later"), 1);
    const QString file = download(s.episodes.at(1), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
    QSignalSpy ended(m_core.get(), SIGNAL(restoreFinished(bool)));
    QVERIFY(m_core->restoreBackup(backup));
    QVERIFY(m_core->restoring());
    QCOMPARE(ended.count(), 0);
    QVERIFY(!m_core->restoreBackup(backup));            // not twice
    QVERIFY(!m_core->requestBackup(AppCore::BackupRequest()));
    QVERIFY(!db()->setSetting(QStringLiteral("test.lost"), QStringLiteral("1")));
    QVERIFY(!db()->markPlayed(s.episodes.at(0)));
    QCOMPARE(db()->stats().podcasts, 2);                // reading works
    m_core->updateAll();
    QVERIFY(!m_core->m_updater->isBusy());
    m_core->deleteDownload(int(s.episodes.at(1)));
    QVERIFY(QFile::exists(file));
    m_core->unsubscribe(int(s.id));
    QVERIFY(!m_core->m_removal.active);
    QVERIFY(!m_core->startDownload(int(s.episodes.at(0))));
    finishCopies();
    QCOMPARE(ended.count(), 1);
    QVERIFY(ended.first().at(0).toBool());
    QVERIFY(!m_core->restoring());
    QCOMPARE(db()->stats().podcasts, 1);
    QVERIFY(db()->markPlayed(s.episodes.at(0)));        // writable again
    QVERIFY(!QFile::exists(m_core->databasePath() + QStringLiteral(".part")));
    // What was there before, complete
    withRaw(m_core->backupDirectory() + QStringLiteral("/before-restore.db"), true, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM podcasts")) && q.next());
        QCOMPARE(q.value(0).toInt(), 2);
    });

    // A download that began meanwhile all the same: nothing is replaced
    addShow(QStringLiteral("Again"), 1);
    QVERIFY(m_core->restoreBackup(backup));
    m_core->m_downloads->download(s.episodes.at(0), QString());
    finishCopies();
    QVERIFY(!ended.last().at(0).toBool());
    QCOMPARE(db()->stats().podcasts, 2);
    QVERIFY(db()->setSetting(QStringLiteral("test.kept"), QStringLiteral("1")));
    QVERIFY(!QFile::exists(m_core->backupDirectory() + QStringLiteral("/before-restore.db.part")));
    QVERIFY(!QFile::exists(m_core->databasePath() + QStringLiteral(".part")));
}

void DataTest::restore_refusedFilesChangeNothing()
{
    addShow(QStringLiteral("Show"), 200);
    const QString good = unpacked(backedUp());
    addShow(QStringLiteral("Later"), 1);
    const QString undo = m_core->backupDirectory() + QStringLiteral("/before-restore.db");
    const auto refused = [&](const QString &file, const char *why) {
        QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
        const bool ok = restored(file);
        const QString text = messagesOf(messages).join(QLatin1Char('\n'));
        return !ok && text.contains(QLatin1String(why)) && text.contains(QStringLiteral("Nothing was changed"))
                && db()->stats().podcasts == 2 && !QFile::exists(undo)
                && !QFile::exists(m_core->databasePath() + QStringLiteral(".part"))
                && db()->setSetting(QStringLiteral("test.writable"), QStringLiteral("1"));
    };
    const QString file = joined(m_home, QStringLiteral("some.db"));
    writeFile(file, "not a database, only a text that is long enough");
    QVERIFY(refused(file, "not a Sailcast database"));
    QFile::remove(file);
    withRaw(file, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("CREATE TABLE other (a)")));
    });
    QVERIFY(refused(file, "not a Sailcast database"));
    const QByteArray whole = readFile(good);
    writeFile(file, whole.left(whole.size() / 2));              // half a copy
    QVERIFY(refused(file, "damaged"));
    QByteArray broken = whole;
    for (int i = 5 * 4096; i < broken.size(); i += 4096) {
        broken.replace(i, 64, QByteArray(64, '\xff'));
    }
    writeFile(file, broken);
    QVERIFY(refused(file, "damaged"));
    const QString packed = joined(m_home, QStringLiteral("some.db.gz"));
    QCOMPARE(GzipFile::pack(good, packed), GzipFile::Ok);
    const QByteArray pack = readFile(packed);
    writeFile(packed, pack.left(pack.size() - 100));
    QVERIFY(refused(packed, "damaged"));
    writeFile(packed, pack);
    QVERIFY(restored(packed));                                  // from the Nextcloud
    QCOMPARE(db()->stats().podcasts, 1);
    QVERIFY(QFile::exists(packed));                             // not ours to delete
    const QString download = m_core->backupDirectory() + QStringLiteral("/nextcloud-download.db.gz");
    writeFile(download, pack);
    QVERIFY(restored(download));
    QVERIFY(!QFile::exists(download));
}

// Closed in the middle: before the database is replaced nothing has happened, after it the rest follows
void DataTest::restore_interrupted()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString path = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
    const QString foreign = foreignBackup(true);
    addShow(QStringLiteral("Later"), 1);
    const QString database = m_core->databasePath();
    QVERIFY(m_core->restoreBackup(foreign));
    newCore();
    QCOMPARE(db()->stats().podcasts, 2);
    QVERIFY(db()->setSetting(QStringLiteral("test.writable"), QStringLiteral("1")));
    writeFile(database + QStringLiteral(".part"), "half");
    writeFile(database + QStringLiteral(".part-wal"), "half");
    writeFile(m_core->backupDirectory() + QStringLiteral("/sailcast-2026-01-01.db.part"), "half");
    newCore();
    QVERIFY(!QFile::exists(database + QStringLiteral(".part")));
    QVERIFY(!QFile::exists(database + QStringLiteral(".part-wal")));
    QVERIFY(!QFile::exists(m_core->backupDirectory() + QStringLiteral("/sailcast-2026-01-01.db.part")));

    DatabaseCopy::Restore restore;
    restore.source = foreign;
    restore.database = database;
    restore.part = database + QStringLiteral(".part");
    restore.undo = m_core->backupDirectory() + QStringLiteral("/before-restore.db");
    QString detail;
    // Back to "before the last restore", closed before the new one is in use: that copy is still there
    QFile::remove(restore.undo);
    QVERIFY(QFile::copy(foreign, restore.undo));
    restore.source = restore.undo;
    QCOMPARE(DatabaseCopy::prepareNow(restore, &detail), DatabaseCopy::NoError);
    QCOMPARE(podcastsIn(restore.undo), 1);
    newCore();
    QCOMPARE(db()->stats().podcasts, 2);
    QCOMPARE(podcastsIn(restore.undo), 1);
    QVERIFY(!QFile::exists(restore.undo + QStringLiteral(".part")));
    // The same, closed right after it is in use: the copy of the state before gets its name now
    db()->setSetting(QStringLiteral("archive.dir"), joined(m_home, QStringLiteral("Music/Wrong")));
    QCOMPARE(DatabaseCopy::prepareNow(restore, &detail), DatabaseCopy::NoError);
    m_core.reset();
    QVERIFY(DatabaseCopy::replaceFile(restore.part, database));
    newCore();
    QCOMPARE(db()->stats().podcasts, 1);
    QCOMPARE(podcastsIn(restore.undo), 2);
    QVERIFY(!QFile::exists(restore.undo + QStringLiteral(".part")));
    QVERIFY(db()->setting(QStringLiteral("restore.undo")).isEmpty());
    QCOMPARE(m_core->m_archiver->archiveRoot(), m_core->archiveRoot());
    QCOMPARE(row(s.episodes.at(0)).downloadPath, path);         // the folders are those of this phone
    QVERIFY(m_core->relinkPending());
    QVERIFY(db()->setting(QStringLiteral("restore.adopt")).isEmpty());
    m_core->startRelink();
    runRelink();
    QVERIFY(m_core->restoreResult().value(QStringLiteral("foreign")).toBool());
}

// (472) The list says when the backup was made, not when the file was copied
void DataTest::backup_madeAt()
{
    addShow(QStringLiteral("Show"), 1);
    const double before = double(QDateTime::currentMSecsSinceEpoch() / 1000) * 1000;
    const QString made = unpacked(backedUp());
    const auto entry = [this](const QString &path) {
        const QVariantList list = m_core->localBackups();
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i).toMap().value(QStringLiteral("path")).toString() == path) {
                return list.at(i).toMap();
            }
        }
        return QVariantMap();
    };
    QVERIFY(entry(made).value(QStringLiteral("modified")).toDouble() >= before);
    const auto setMade = [&](const QString &file, const QString &value) {
        withRaw(file, false, [&](QSqlDatabase &raw) {
            QSqlQuery q(raw);
            QVERIFY(q.exec(value.isEmpty() ? QStringLiteral("DELETE FROM settings WHERE key = 'backup.madeAt'")
                                           : QStringLiteral("INSERT OR REPLACE INTO settings (key, value) VALUES ('backup.madeAt', '%1')").arg(value)));
        });
    };
    setMade(made, QStringLiteral("1700000000"));
    QCOMPARE(entry(made).value(QStringLiteral("modified")).toDouble(), 1700000000000.0);
    QVERIFY(!entry(made).value(QStringLiteral("dayOnly")).toBool());
    // From before 472: the time of the file when it is of the day in the name, else that day
    setMade(made, QString());
    QVERIFY(entry(made).value(QStringLiteral("modified")).toDouble() >= before);
    const QString old = m_core->backupDirectory() + QStringLiteral("/sailcast-2025-03-04.db");
    QVERIFY(QFile::copy(made, old));
    QVERIFY(entry(old).value(QStringLiteral("dayOnly")).toBool());
    // The newest first, whatever the names say
    const QString second = m_core->backupDirectory() + QStringLiteral("/sailcast-2025-03-04-2.db");
    QVERIFY(QFile::copy(made, second));
    setMade(second, QStringLiteral("1741100000"));      // 4 March 2025, afternoon
    setMade(old, QStringLiteral("1741080000"));
    QVERIFY(QFile::copy(made, m_core->backupDirectory() + QStringLiteral("/before-restore.db")));
    const QVariantList list = m_core->localBackups();
    QCOMPARE(list.at(0).toMap().value(QStringLiteral("path")).toString(), made);
    QCOMPARE(list.at(1).toMap().value(QStringLiteral("path")).toString(), second);
    QCOMPARE(list.at(2).toMap().value(QStringLiteral("path")).toString(), old);
    QVERIFY(list.at(3).toMap().value(QStringLiteral("undo")).toBool());
    setMade(old, QString());
    QCOMPARE(QDateTime::fromMSecsSinceEpoch(qint64(entry(old).value(QStringLiteral("modified")).toDouble())).date(), QDate(2025, 3, 4));
}

// (472) Of the copies from before a change of the schema only the newest stays
// (473) A new backup is packed; its head says what the lists need
void DataTest::pack_newOnesAndTheHead()
{
    addShow(QStringLiteral("Show"), 50);
    const qint64 before = QDateTime::currentMSecsSinceEpoch() / 1000;
    const QString path = backedUp();
    QVERIFY(path.endsWith(QStringLiteral(".db.gz")));
    QCOMPARE(QDir(m_core->backupDirectory()).entryList(QDir::Files), QStringList(QFileInfo(path).fileName()));
    const GzipFile::About about = GzipFile::about(path);
    QVERIFY(about.known);
    QCOMPARE(about.owner, m_core->installId());
    QCOMPARE(about.schema, Database::schemaVersion());
    QVERIFY(about.madeAt >= before && about.madeAt <= before + 60);
    const QString whole = joined(m_home, QStringLiteral("whole.db"));
    QCOMPARE(GzipFile::unpack(path, whole, 100 * 1024 * 1024), GzipFile::Ok);
    QCOMPARE(QFileInfo(whole).size(), about.size);
    QCOMPARE(podcastsIn(whole), 1);
    QCOMPARE(GzipFile::check(path, whole), GzipFile::Ok);
    // One byte more, one other byte, a cut file
    QByteArray bytes = readFile(whole);
    writeFile(whole, bytes + 'x');
    QCOMPARE(GzipFile::check(path, whole), GzipFile::Damaged);
    bytes[bytes.size() / 2] = char(bytes.at(bytes.size() / 2) ^ 1);
    writeFile(whole, bytes);
    QCOMPARE(GzipFile::check(path, whole), GzipFile::Damaged);
    const QString cut = joined(m_home, QStringLiteral("cut.gz"));
    writeFile(cut, readFile(path).left(5000));
    QCOMPARE(GzipFile::check(cut, QString()), GzipFile::Damaged);
    // The other programs: a head with unknown or strange contents is no error
    QVERIFY(!GzipFile::about(joined(m_home, QStringLiteral("none.gz"))).known);
    writeFile(cut, QByteArray("\x1f\x8b\x08\x04\0\0\0\0\0\3\xff\xff" "Sc\xff\x7f" "owner=../x;made=-5", 34));
    QVERIFY(GzipFile::about(cut).owner.isEmpty());
    QCOMPARE(GzipFile::about(cut).madeAt, qint64(0));
}

// (473) What is there from before is packed once; the time of the file stays, another phone's one too
void DataTest::pack_olderOnesOnce()
{
    addShow(QStringLiteral("Show"), 20);
    const QString dir = m_core->backupDirectory();
    const QString own = unpacked(backedUp());
    const QString old = dir + QStringLiteral("/sailcast-2025-03-04.db");
    QVERIFY(QFile::copy(own, old));
    withRaw(old, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("DELETE FROM settings WHERE key LIKE 'backup.%'")));     // before 464
    });
    struct timespec times[2] = { { 1741080000, 0 }, { 1741080000, 0 } };
    QCOMPARE(::utimensat(AT_FDCWD, QFile::encodeName(old).constData(), times, 0), 0);
    writeFile(old + QStringLiteral("-wal"), QByteArray());
    writeFile(old + QStringLiteral("-shm"), QByteArray(100, 'x'));
    const QString other = dir + QStringLiteral("/sailcast-2025-03-05.db");
    QVERIFY(QFile::rename(foreignBackup(true), other));
    const QByteArray otherBytes = readFile(other);
    writeFile(dir + QStringLiteral("/sailcast-2025-03-06.db"), "no database");
    m_core->copyDatabaseTo(dir + QStringLiteral("/before-restore.db"));
    // One whose log is not empty stays as it is
    const QString logged = dir + QStringLiteral("/sailcast-2025-03-07.db");
    QVERIFY(QFile::copy(own, logged));
    writeFile(logged + QStringLiteral("-wal"), "something");
    const QVariantList listed = m_core->localBackups();
    m_core->packBackups();
    QVERIFY(m_core->m_copier->isPacking());
    finishCopies();
    QVERIFY(!m_core->m_copier->isPacking());
    QCOMPARE(QDir(dir).entryList(QDir::Files, QDir::Name),
             QStringList() << QStringLiteral("before-restore.db.gz") << QStringLiteral("sailcast-2025-03-04.db.gz")
             << QStringLiteral("sailcast-2025-03-05.db") << QStringLiteral("sailcast-2025-03-06.db")
             << QStringLiteral("sailcast-2025-03-07.db") << QStringLiteral("sailcast-2025-03-07.db-wal")
             << QFileInfo(own).fileName() + QStringLiteral(".gz"));
    QCOMPARE(readFile(other), otherBytes);
    QCOMPARE(QFileInfo(old + QStringLiteral(".gz")).lastModified().toMSecsSinceEpoch(), qint64(1741080000000));
    // The list says the same as before
    const QVariantList after = m_core->localBackups();
    QCOMPARE(after.size(), listed.size());
    for (int i = 0; i < after.size(); ++i) {
        const QVariantMap a = after.at(i).toMap();
        const QVariantMap b = listed.at(i).toMap();
        QCOMPARE(a.value(QStringLiteral("name")).toString().section(QLatin1Char('.'), 0, 0),
                 b.value(QStringLiteral("name")).toString().section(QLatin1Char('.'), 0, 0));
        QCOMPARE(a.value(QStringLiteral("modified")), b.value(QStringLiteral("modified")));
        QCOMPARE(a.value(QStringLiteral("dayOnly")), b.value(QStringLiteral("dayOnly")));
        QCOMPARE(a.value(QStringLiteral("other")), b.value(QStringLiteral("other")));
        QCOMPARE(a.value(QStringLiteral("undo")), b.value(QStringLiteral("undo")));
    }
    // A path from a list read before
    QVERIFY(restored(old));
}

// (473) Closed at any moment: nothing is lost, the next start goes on
void DataTest::pack_interruptedAndDoubles()
{
    addShow(QStringLiteral("Show"), 20);
    const QString dir = m_core->backupDirectory();
    const QString path = unpacked(backedUp());
    const QByteArray bytes = readFile(path);
    QAtomicInt cancel(1);
    QCOMPARE(BackupPack::packOne(path, m_core->installId(), false, &cancel), BackupPack::Stopped);
    QCOMPARE(readFile(path), bytes);
    QCOMPARE(QDir(dir).entryList(QDir::Files).size(), 1);
    writeFile(path + QStringLiteral(".gz.part"), "half");
    writeFile(m_core->databasePath() + QStringLiteral(".before-v20.gz.part"), "half");
    newCore();
    QVERIFY(!QFile::exists(path + QStringLiteral(".gz.part")));
    QVERIFY(!QFile::exists(m_core->databasePath() + QStringLiteral(".before-v20.gz.part")));
    // Packed, but the unpacked one is still there: one entry, then one file
    GzipFile::About about = CardBackups::aboutFile(path);
    QCOMPARE(BackupPack::packTo(path, path + QStringLiteral(".gz"), about, nullptr), BackupPack::Packed);
    QCOMPARE(m_core->localBackups().size(), 1);
    QCOMPARE(BackupPack::packOne(path, m_core->installId(), false, nullptr), BackupPack::Packed);
    QCOMPARE(QDir(dir).entryList(QDir::Files), QStringList(QFileInfo(path).fileName() + QStringLiteral(".gz")));
    // The same name but another content that is not known: both stay
    QVERIFY(QFile::rename(foreignBackup(false), path));
    QCOMPARE(BackupPack::packOne(path, m_core->installId(), false, nullptr), BackupPack::Packed);
    QCOMPARE(QDir(dir).entryList(QDir::Files).size(), 2);
    QVERIFY(QFile::exists(path.left(path.size() - 3) + QStringLiteral("-2.db.gz")));
    QCOMPARE(CardBackups::ownerOf(path + QStringLiteral(".gz")), m_core->installId());
}

// (473) On a card: packed as it is on the phone; older ones only when they are surely from this phone
void DataTest::pack_onACard()
{
    addShow(QStringLiteral("Show"), 20);
    const QString card = joined(m_home, QStringLiteral("card"));
    const QString folder = joined(card, CardBackups::folderName());
    QVERIFY(QDir().mkpath(folder));
    const QString own = backedUp();
    const QString id = m_core->installId();
    QString target;
    QCOMPARE(CardBackups::copyNow(own, id, folder, 5, &target), QString());
    QCOMPARE(readFile(target), readFile(own));
    QCOMPARE(CardBackups::ownerOf(target), id);
    QVERIFY(QFile::rename(target, folder + QStringLiteral("/sailcast-2025-01-01.db.gz")));
    unpacked(folder + QStringLiteral("/sailcast-2025-01-01.db.gz"));
    QVERIFY(QFile::rename(foreignBackup(true), folder + QStringLiteral("/sailcast-2025-01-02.db")));
    QVERIFY(QFile::rename(foreignBackup(false), folder + QStringLiteral("/sailcast-2025-01-03.db")));
    writeFile(folder + QStringLiteral("/before-restore.db"), readFile(folder + QStringLiteral("/sailcast-2025-01-03.db")));
    QVERIFY(BackupPack::packFolder(folder, id, true, nullptr));
    QCOMPARE(QDir(folder).entryList(QDir::Files, QDir::Name),
             QStringList() << QStringLiteral("before-restore.db") << QStringLiteral("sailcast-2025-01-01.db.gz")
             << QStringLiteral("sailcast-2025-01-02.db") << QStringLiteral("sailcast-2025-01-03.db"));
    const QVariantList list = CardBackups::listNow(QStringList(card));
    QCOMPARE(list.size(), 3);
}

// (473) The copy made before a change of the schema: packed or not it is one copy
void DataTest::pack_schemaCopies()
{
    addShow(QStringLiteral("Show"), 5);
    const QString path = m_core->databasePath();
    const QString copy = path + QStringLiteral(".before-v20");
    m_core->copyDatabaseTo(copy);
    m_core->copyDatabaseTo(path + QStringLiteral(".before-al17"));
    m_core->packBackups();
    finishCopies();
    QVERIFY(!QFile::exists(copy) && QFile::exists(copy + QStringLiteral(".gz")));
    QVERIFY(QFile::exists(path + QStringLiteral(".before-al17")));
    writeFile(path + QStringLiteral(".before-v19.gz"), "older");
    newCore();
    QVERIFY(QFile::exists(copy + QStringLiteral(".gz")));
    QVERIFY(!QFile::exists(path + QStringLiteral(".before-v19.gz")));
    QVERIFY(QFile::exists(path + QStringLiteral(".before-al17")));
    // A newer one that is empty does not push the good one out
    writeFile(path + QStringLiteral(".before-v21"), QByteArray());
    newCore();
    QVERIFY(QFile::exists(copy + QStringLiteral(".gz")));
    QVERIFY(!QFile::exists(path + QStringLiteral(".before-v21")));
}

void DataTest::restore_fromPackedOnes()
{
    addShow(QStringLiteral("One"), 3);
    const QString first = backedUp();
    addShow(QStringLiteral("Two"), 3);
    QVERIFY(restored(first));
    QCOMPARE(db()->stats().podcasts, 1);
    const QString undo = m_core->backupDirectory() + QStringLiteral("/before-restore.db");
    QVERIFY(QFile::exists(undo));       // at once, unpacked
    runRelink();
    m_core->packBackups();
    finishCopies();
    QVERIFY(!QFile::exists(undo) && QFile::exists(undo + QStringLiteral(".gz")));
    // Undone from the packed one; the next way back takes its place
    QVERIFY(restored(undo + QStringLiteral(".gz")));
    QCOMPARE(db()->stats().podcasts, 2);
    QVERIFY(QFile::exists(undo) && !QFile::exists(undo + QStringLiteral(".gz")));
    QCOMPARE(podcastsIn(undo), 1);
    // A newer schema is seen in the head
    const QString newer = joined(m_home, QStringLiteral("newer.db.gz"));
    GzipFile::About about = GzipFile::about(first);
    about.schema = Database::schemaVersion() + 1;
    QCOMPARE(GzipFile::pack(undo, newer, nullptr, GzipFile::Progress(), about), GzipFile::Ok);
    runRelink();
    QVERIFY(!restored(newer));
    QCOMPARE(db()->stats().podcasts, 2);
}

// (473) Podcasts are merged after the copy, and only when nothing else is at work
void DataTest::merge_waitsAndKeepsTheLastCopy()
{
    const Show a = addShow(QStringLiteral("A"), 2);
    const Show b = addShow(QStringLiteral("B"), 2);
    const QString copy = m_core->backupDirectory() + QStringLiteral("/before-merge.db");
    m_core->mergeDuplicate(a.id, b.id);
    m_core->mergeDuplicate(a.id, b.id);
    QCOMPARE(m_core->m_mergeQueue.size(), 1);
    // An episode of it is in the player: later, and no copy for nothing
    m_core->setCurrentEpisode(int(a.episodes.at(0)));
    m_core->startMergeCopy();
    QVERIFY(m_core->m_mergeQueue.isEmpty() && !m_core->m_mergeCopying && !QFile::exists(copy));
    m_core->setCurrentEpisode(0);
    // A backup is being made: waits
    m_core->mergeDuplicate(a.id, b.id);
    QVERIFY(m_core->requestBackup(AppCore::BackupRequest()));
    m_core->startMergeCopy();
    QVERIFY(!m_core->m_mergeCopying && m_core->m_mergeTimer.isActive());
    finishCopies();
    m_core->startMergeCopy();
    QVERIFY(m_core->m_mergeCopying && m_core->moveHindered());
    QCOMPARE(db()->stats().podcasts, 2);
    finishCopies();
    QCOMPARE(db()->stats().podcasts, 1);
    QCOMPARE(podcastsIn(copy), 2);
    const QVariantList list = m_core->localBackups();
    QVERIFY(list.last().toMap().value(QStringLiteral("merge")).toBool());
    // A restore drops what waits: other ids
    const Show c = addShow(QStringLiteral("C"), 1);
    const QString backup = backedUp();
    m_core->mergeDuplicate(c.id, b.id);
    QVERIFY(restored(backup));
    QVERIFY(m_core->m_mergeQueue.isEmpty());
}

// (473) Large copies in the Nextcloud from before
void DataTest::cloud_cleanUp()
{
    FakeCloud cloud;
    db()->setSetting(QStringLiteral("sync.backend"), QStringLiteral("nextcloud"));
    db()->setSetting(QStringLiteral("sync.server"), cloud.address());
    db()->setSetting(QStringLiteral("sync.user"), QStringLiteral("me"));
    QVERIFY(m_core->nextcloudBackupPossible());
    addShow(QStringLiteral("Show"), 100);
    const QString dir = m_core->backupDirectory();
    const QString tag = QLatin1Char('-') + m_core->installId().left(6);
    const QString today = unpacked(backedUp());
    const QByteArray bytes = readFile(today);
    const char *const days[] = { "2026-11-01", "2026-11-02", "2026-11-03" };
    for (int i = 0; i < 3; ++i) {
        QVERIFY(QFile::copy(today, dir + QStringLiteral("/sailcast-%1.db").arg(QLatin1String(days[i]))));
    }
    // From before 464, without the id of a phone
    const QString unnamed = dir + QStringLiteral("/sailcast-2026-11-04.db");
    QVERIFY(QFile::copy(today, unnamed));
    {
        QSqlDatabase other = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("unnamed"));
        other.setDatabaseName(unnamed);
        QVERIFY(other.open());
        QSqlQuery q(other);
        QVERIFY(q.exec(QStringLiteral("DELETE FROM settings WHERE key = 'backup.installId'")));
        other.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("unnamed"));
    const QByteArray unnamedBytes = readFile(unnamed);
    m_core->packBackups();
    finishCopies();
    const auto name = [&](const char *day, const QString &end) { return QStringLiteral("sailcast-") + QLatin1String(day) + end; };
    cloud.files.insert(name("2026-11-01", tag + QStringLiteral(".db")), bytes);             // on the phone
    cloud.files.insert(name("2026-11-02", tag + QStringLiteral(".db")), bytes);             // packed there too
    cloud.files.insert(name("2026-11-02", tag + QStringLiteral(".db.gz")), "packed");
    cloud.files.insert(name("2026-10-01", tag + QStringLiteral(".db")), bytes);             // only there
    cloud.files.insert(name("2026-11-03", QStringLiteral(".db")), bytes);                   // no tag, the same
    cloud.files.insert(name("2026-11-01", QStringLiteral(".db")), "another phone");         // no tag, only the day
    cloud.files.insert(name("2026-11-01", QStringLiteral("-bbbbbb.db")), "another phone");  // of another phone
    cloud.files.insert(name("2026-11-04", QStringLiteral(".db")), unnamedBytes);            // neither says the phone
    QSignalSpy listed(m_core.get(), SIGNAL(nextcloudBackupsListed(bool,QVariantList,QString)));
    QCOMPARE(m_core->nextcloudOld().value(QStringLiteral("count")).toInt(), 0);
    m_core->listNextcloudBackups(QStringLiteral("pw"));
    QVERIFY(listed.wait(10000));
    QCOMPARE(m_core->nextcloudOld().value(QStringLiteral("count")).toInt(), 6);
    QCOMPARE(m_core->nextcloudOld().value(QStringLiteral("bytes")).toDouble(), 4.0 * bytes.size() + unnamedBytes.size() + 13);
    const QVariantList old = m_core->nextcloudOldCopies();
    QCOMPARE(old.size(), 6);
    QHash<QString, QString> actions;
    for (int i = 0; i < old.size(); ++i) {
        const QVariantMap map = old.at(i).toMap();
        actions.insert(map.value(QStringLiteral("name")).toString(), map.value(QStringLiteral("action")).toString());
        QCOMPARE(map.value(QStringLiteral("mine")).toBool(), map.value(QStringLiteral("name")).toString().contains(tag));
    }
    QCOMPARE(actions.value(name("2026-11-01", tag + QStringLiteral(".db"))), QStringLiteral("replace"));
    QCOMPARE(actions.value(name("2026-11-02", tag + QStringLiteral(".db"))), QStringLiteral("packed"));
    QCOMPARE(actions.value(name("2026-10-01", tag + QStringLiteral(".db"))), QStringLiteral("delete"));
    QCOMPARE(actions.value(name("2026-11-03", QStringLiteral(".db"))), QStringLiteral("replace"));
    QCOMPARE(actions.value(name("2026-11-01", QStringLiteral(".db"))), QStringLiteral("delete"));
    QCOMPARE(actions.value(name("2026-11-04", QStringLiteral(".db"))), QStringLiteral("replace"));

    // The own ones only
    QVariantList chosen;
    for (int i = 0; i < old.size(); ++i) {
        if (old.at(i).toMap().value(QStringLiteral("mine")).toBool()) {
            chosen.append(old.at(i));
        }
    }
    QSignalSpy ended(m_core.get(), SIGNAL(cloudCleanEnded()));
    QVERIFY(m_core->startCloudClean(chosen));
    QVERIFY(m_core->cloudClean().value(QStringLiteral("running")).toBool());
    QVERIFY(!m_core->startCloudClean(chosen));
    QVERIFY(ended.wait(20000));
    QStringList left;
    left << name("2026-11-01", tag + QStringLiteral(".db.gz")) << name("2026-11-02", tag + QStringLiteral(".db.gz"))
         << name("2026-11-03", QStringLiteral(".db")) << name("2026-11-01", QStringLiteral(".db"))
         << name("2026-11-01", QStringLiteral("-bbbbbb.db")) << name("2026-11-04", QStringLiteral(".db"));
    left.sort();
    QCOMPARE(QStringList(cloud.files.keys()), left);
    QCOMPARE(cloud.files.value(name("2026-11-01", tag + QStringLiteral(".db.gz"))),
             readFile(dir + QStringLiteral("/sailcast-2026-11-01.db.gz")));     // the same file, not packed again
    QCOMPARE(m_core->nextcloudOld().value(QStringLiteral("count")).toInt(), 3);
    QVERIFY(m_core->cloudClean().isEmpty());
    QCOMPARE(db()->setting(QStringLiteral("backup.lastNextcloud")), QString());     // it was no backup
    // Another account: nothing is known there
    db()->setSetting(QStringLiteral("sync.user"), QStringLiteral("you"));
    QCOMPARE(m_core->nextcloudOld().value(QStringLiteral("count")).toInt(), 0);
}

void DataTest::cloud_cleanUpNeverDeletesTooEarly()
{
    FakeCloud cloud;
    db()->setSetting(QStringLiteral("sync.backend"), QStringLiteral("nextcloud"));
    db()->setSetting(QStringLiteral("sync.server"), cloud.address());
    db()->setSetting(QStringLiteral("sync.user"), QStringLiteral("me"));
    addShow(QStringLiteral("Show"), 100);
    const QString path = backedUp();
    const QString large = QFileInfo(BackupPack::stemOf(path)).fileName() + QLatin1Char('-') + m_core->installId().left(6)
            + QStringLiteral(".db");
    cloud.files.insert(large, "large");
    QSignalSpy listed(m_core.get(), SIGNAL(nextcloudBackupsListed(bool,QVariantList,QString)));
    QSignalSpy ended(m_core.get(), SIGNAL(cloudCleanEnded()));
    m_core->listNextcloudBackups(QStringLiteral("pw"));
    QVERIFY(listed.wait(10000));
    const QVariantList chosen = m_core->nextcloudOldCopies();
    QCOMPARE(chosen.size(), 1);

    cloud.mode = FakeCloud::FailPut;                    // the packed one does not arrive
    QVERIFY(m_core->startCloudClean(chosen));
    QVERIFY(ended.wait(10000));
    QVERIFY(cloud.files.contains(large));
    cloud.mode = FakeCloud::Normal;
    cloud.wrongSize = true;                             // it is there, but not whole
    QVERIFY(m_core->startCloudClean(chosen));
    QVERIFY(ended.wait(10000));
    QVERIFY(cloud.files.contains(large));
    cloud.wrongSize = false;
    cloud.files.remove(large + QStringLiteral(".gz"));
    m_core->listNextcloudBackups(QString());
    QVERIFY(listed.wait(10000));
    cloud.mode = FakeCloud::Silent;                     // stopped while it is sent
    QVERIFY(m_core->startCloudClean(chosen));
    QTRY_VERIFY(cloud.puts > 2);
    m_core->stopCloudClean();
    QTRY_COMPARE(ended.count(), 3);
    QVERIFY(cloud.files.contains(large));
    QVERIFY(!m_core->backupUploading());
    // The backup on the phone is gone meanwhile: what was to be replaced is not simply deleted
    cloud.mode = FakeCloud::Normal;
    QVERIFY(QFile::remove(path));
    QVERIFY(m_core->startCloudClean(chosen));
    QTRY_COMPARE(ended.count(), 4);
    QVERIFY(cloud.files.contains(large));
}

void DataTest::backupStopped_messageGoes()
{
    addShow(QStringLiteral("Show"), 1);
    QSignalSpy over(m_core.get(), SIGNAL(messageOver(QString)));
    QVERIFY(!backedUp().isEmpty());
    QCOMPARE(over.count(), 0);
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    emit m_core->m_webdav->uploadStopped();
    QVERIFY(!backedUp().isEmpty());
    QCOMPARE(over.count(), 1);
    QVERIFY(messagesOf(messages).contains(over.first().at(0).toString()));
}

void DataTest::migration_oldCopiesRemoved()
{
    addShow(QStringLiteral("Show"), 1);
    const QString path = m_core->databasePath();
    m_core.reset();
    const char *const names[] = { ".before-v9", ".before-v17", ".before-v18", ".before-v21", ".before-al17", ".before-v21x",
                                  ".before-v", ".before-v3.bak" };
    for (int i = 0; i < 8; ++i) {
        writeFile(path + QLatin1String(names[i]), "copy");
    }
    writeFile(joined(QFileInfo(path).absolutePath(), QStringLiteral("other.db.before-v1")), "copy");
    newCore();
    const QStringList left = QDir(QFileInfo(path).absolutePath()).entryList(QStringList() << QStringLiteral("*.before-*"), QDir::Files, QDir::Name);
    QCOMPARE(left, QStringList() << QStringLiteral("other.db.before-v1") << QStringLiteral("sailcast.db.before-al17")
             << QStringLiteral("sailcast.db.before-v") << QStringLiteral("sailcast.db.before-v21")
             << QStringLiteral("sailcast.db.before-v21x") << QStringLiteral("sailcast.db.before-v3.bak"));
}

void DataTest::backup_notDueRightAfterForeignRestore()
{
    addShow(QStringLiteral("Show"), 1);
    db()->setSetting(QStringLiteral("backup.last"), QStringLiteral("0"));
    const QString file = foreignBackup(true);
    QVERIFY(restored(file));
    runRelink();
    m_core->backupIfDue();
    finishCopies();
    QCOMPARE(m_core->ownBackups().size(), 0);
    db()->setSetting(QStringLiteral("restore.at"), QString::number(QDateTime::currentMSecsSinceEpoch() / 1000 - 8 * 86400));
    m_core->backupIfDue();
    finishCopies();
    QCOMPARE(m_core->ownBackups().size(), 1);
    // The own backup: due as always
    QVERIFY(restored(m_core->ownBackups().first()));
    runRelink();
    QVERIFY(db()->setting(QStringLiteral("restore.at")).isEmpty());
}

void DataTest::restoreState_onlyWhatWasNotFound()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    QStringList paths;
    for (int i = 0; i < 3; ++i) {
        paths << download(s.episodes.at(i), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("%1.mp3").arg(i));
    }
    QCOMPARE(m_core->restoreState(), QString());        // never restored
    const QString file = foreignBackup(true);
    QFile::remove(paths.at(2));
    QVERIFY(restored(file));
    QCOMPARE(m_core->restoreState(), QStringLiteral("running"));
    runRelink();
    QCOMPARE(m_core->restoreState(), QStringLiteral("open"));
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("missing")).toInt(), 1);

    // Deleted later: not missing, also not after "Look again"
    db()->clearDownload(s.episodes.at(0));
    QFile::remove(paths.at(0));
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("missing")).toInt(), 1);
    m_core->relinkAgain();
    runRelink();
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("missing")).toInt(), 1);

    // Loaded again: complete; deleted after that it is not missing either
    touch(paths.at(2));
    db()->setDownloaded(s.episodes.at(2), paths.at(2));
    emit m_core->m_downloads->downloaded(s.episodes.at(2), paths.at(2));
    QCOMPARE(m_core->restoreState(), QString());
    db()->clearDownload(s.episodes.at(2));
    QCOMPARE(m_core->restoreState(), QString());
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("missing")).toInt(), 0);

    // On a card that was not there at the restore: not missing, also when it is deleted later
    db()->setDownloaded(s.episodes.at(0), QStringLiteral("/run/media/home/CARD/Podcasts/S/d.mp3"));
    const QString withCard = foreignBackup(true);
    QVERIFY(restored(withCard));
    runRelink();
    QCOMPARE(m_core->restoreState(), QString());
    db()->clearDownload(s.episodes.at(0));
    QCOMPARE(m_core->restoreState(), QString());

    // The next restore starts anew
    QVERIFY(restored(withCard));
    QFile::remove(paths.at(1));
    runRelink();
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("missing")).toInt(), 1);
}

void DataTest::restoreState_passwordsAndDismiss()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString file = foreignBackup(true);
    QVERIFY(restored(file));
    m_core->setRestorePasswordsMissing(true);           // too early: the page has no answers yet
    runRelink();
    QCOMPARE(m_core->restoreState(), QString());
    m_core->setRestorePasswordsMissing(true);
    QCOMPARE(m_core->restoreState(), QStringLiteral("open"));
    m_core->setRestorePasswordsMissing(false);
    QCOMPARE(m_core->restoreState(), QString());
    // Closed during the search: the row stays until the page was open
    db()->setSetting(QStringLiteral("restore.missing"), QString());
    db()->setAuthUser(s.id, QStringLiteral("anna"));
    m_core->startRelink();
    runRelink();
    QCOMPARE(m_core->restoreState(), QStringLiteral("open"));
    m_core->dismissRestore();
    QCOMPARE(m_core->restoreState(), QString());
    db()->setAuthUser(s.id, QStringLiteral("anna"));
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("logins")).toList().first().toMap().value(QStringLiteral("user")).toString(),
             QStringLiteral("anna"));
    QVERIFY(restored(file));
    runRelink();
    QCOMPARE(db()->setting(QStringLiteral("restore.done")), QString());
}

// (467) podcast:transcript of the feed: stored, changed, gone, over a new start
void DataTest::transcripts_offersInDatabase()
{
    ParsedFeed feed;
    feed.title = QStringLiteral("T");
    for (int i = 0; i < 2; ++i) {
        ParsedEpisode e;
        e.guid = QStringLiteral("g%1").arg(i);
        e.title = QStringLiteral("E%1").arg(i);
        e.url = QStringLiteral("https://e.org/%1.mp3").arg(i);
        e.published = QDateTime::currentMSecsSinceEpoch() / 1000 - i * 86400;
        feed.episodes.append(e);
    }
    TranscriptOffer vtt;
    vtt.url = QStringLiteral("https://e.org/0.vtt");
    vtt.type = QStringLiteral("text/vtt");
    vtt.language = QStringLiteral("de");
    feed.episodes[0].transcripts << vtt;
    const qint64 id = db()->addPodcast(QStringLiteral("https://e.org/t.xml"));
    QVERIFY(id > 0);
    QVERIFY(db()->applyFeed(id, feed, QString(), QString()) >= 0);
    QHash<QString, qint64> ids;
    foreach (const EpisodeRow &e, db()->episodes(id)) {
        ids.insert(e.guid, e.id);
    }
    QCOMPARE(db()->transcriptOffers(ids.value(QStringLiteral("g0"))).size(), 1);
    QCOMPARE(db()->transcriptOffers(ids.value(QStringLiteral("g0"))).first().language, QStringLiteral("de"));
    QCOMPARE(db()->transcriptOffers(ids.value(QStringLiteral("g1"))).size(), 0);
    QCOMPARE(db()->transcriptOffers(-5).size(), 0);
    // The publisher adds one later, and takes one away
    feed.episodes[1].transcripts << vtt << vtt;
    feed.episodes[0].transcripts.clear();
    QVERIFY(db()->applyFeed(id, feed, QString(), QString()) >= 0);
    QCOMPARE(db()->transcriptOffers(ids.value(QStringLiteral("g0"))).size(), 0);
    QCOMPARE(db()->transcriptOffers(ids.value(QStringLiteral("g1"))).size(), 2);
    QCOMPARE(userVersionOf(m_core->databasePath()), Database::schemaVersion());
}

namespace {

// (468) Answers every request with what the function returns: status line and headers, body
class SmallServer : public QTcpServer
{
public:
    std::function<QByteArray(const QByteArray &request)> answer;
    QList<QByteArray> requests;
    SmallServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
                const QByteArray request = socket->peek(100000);
                if (!request.contains("\r\n\r\n")) {
                    return;
                }
                socket->readAll();
                requests << request;
                socket->write(answer(request));
                socket->disconnectFromHost();
            });
        });
    }
    QString address(const QString &path) const { return QStringLiteral("http://127.0.0.1:%1/%2").arg(serverPort()).arg(path); }
};

QByteArray http(const QByteArray &status, const QByteArray &body, const QByteArray &headers = QByteArray())
{
    return "HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n"
            + headers + "\r\n" + body;
}

const char *const SmallVtt = "WEBVTT\n\n00:01.000 --> 00:04.000\n<v Anna>Hello & welcome.\n\n"
                             "00:05.000 --> 00:08.000\n<v Ben>Good to be here.\n\n"
                             "01:10.000 --> 01:14.000\n<v Ben>Hello again, Anna.\n";

qint64 addTalk(Database *db, const QString &feedUrl, const QString &transcriptUrl)
{
    ParsedFeed feed;
    feed.title = QStringLiteral("Talk");
    ParsedEpisode e;
    e.guid = QStringLiteral("t0");
    e.title = QStringLiteral("Talk 0");
    e.url = QStringLiteral("https://e.org/t0.mp3");
    e.published = QDateTime::currentMSecsSinceEpoch() / 1000;
    TranscriptOffer offer;
    offer.url = transcriptUrl;
    offer.type = QStringLiteral("text/vtt");
    offer.language = QStringLiteral("en");
    e.transcripts << offer;
    feed.episodes << e;
    const qint64 id = db->addPodcast(feedUrl);
    db->applyFeed(id, feed, QString(), QString());
    return db->findEpisodeByGuid(id, QStringLiteral("t0"));
}

} // namespace

void DataTest::transcripts_addressRules()
{
    typedef TranscriptLoader L;
    const QString safe = QStringLiteral("https://feed.org/f.xml");
    const QString plain = QStringLiteral("http://feed.org/f.xml");
    QCOMPARE(L::firstAddress(QStringLiteral("http://a.org/1.vtt"), safe).toString(), QStringLiteral("https://a.org/1.vtt"));
    QCOMPARE(L::firstAddress(QStringLiteral("http://a.org:80/1.vtt"), safe).toString(), QStringLiteral("https://a.org/1.vtt"));
    QCOMPARE(L::firstAddress(QStringLiteral("http://a.org/1.vtt"), plain).toString(), QStringLiteral("http://a.org/1.vtt"));
    QCOMPARE(L::firstAddress(QStringLiteral("http://127.0.0.1:9/1.vtt"), safe).scheme(), QStringLiteral("http"));
    QVERIFY(!L::firstAddress(QStringLiteral("file:///etc/passwd"), safe).isValid());
    QVERIFY(!L::firstAddress(QStringLiteral("nonsense"), safe).isValid());
    QVERIFY(!L::mayFollow(QUrl(QStringLiteral("http://a.org/1.vtt")), safe));
    QVERIFY(!L::mayFollow(QUrl(QStringLiteral("file:///etc/passwd")), plain));
    QVERIFY(L::mayLogIn(QUrl(QStringLiteral("https://FEED.org/1.vtt")), safe));
    QVERIFY(!L::mayLogIn(QUrl(QStringLiteral("https://cdn.feed.org/1.vtt")), safe));
    QVERIFY(!L::mayLogIn(QUrl(QStringLiteral("http://feed.org/1.vtt")), safe));
}

void DataTest::transcripts_loadReadRemove()
{
    SmallServer server;
    server.answer = [](const QByteArray &request) {
        if (request.startsWith("GET /moved")) {
            return http("302 Found", "", "Location: /1.vtt\r\n");
        }
        return request.contains("If-None-Match: \"v1\"") ? http("304 Not Modified", "")
                                                          : http("200 OK", SmallVtt, "ETag: \"v1\"\r\n");
    };
    const int id = int(addTalk(db(), QStringLiteral("https://e.org/talk.xml"), server.address(QStringLiteral("moved"))));
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("offered"));
    QVERIFY(m_core->episode(id).value(QStringLiteral("hasTranscript")).toBool());
    TranscriptModel model;
    model.setEpisodeId(id);
    QCOMPARE(model.count(), 0);
    QVERIFY(!model.reading());
    m_core->loadTranscript(id);
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("loading"));
    QTRY_COMPARE(model.count(), 3);
    QVariantMap info = m_core->transcriptInfo(id);
    QCOMPARE(info.value(QStringLiteral("state")).toString(), QStringLiteral("stored"));
    QCOMPARE(info.value(QStringLiteral("format")).toString(), QStringLiteral("VTT"));
    QCOMPARE(info.value(QStringLiteral("language")).toString(), QStringLiteral("English"));
    QCOMPARE(server.requests.size(), 2);
    // Again: the server has nothing newer
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->loadTranscript(id);
    QTRY_COMPARE(messages.size(), 1);
    QCOMPARE(model.count(), 3);
    // Damaged on the phone: loaded anew, not "nothing newer"
    {
        QFile file(m_core->transcripts()->store().filePath(QStringLiteral("https://e.org/talk.xml"), QStringLiteral("t0")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    }
    m_core->loadTranscript(id);
    QTRY_VERIFY(!m_core->transcripts()->store().data(QStringLiteral("https://e.org/talk.xml"), QStringLiteral("t0")).isEmpty());
    QTRY_VERIFY(!model.reading());
    QCOMPARE(model.count(), 3);
    QCOMPARE(messages.size(), 1);
    m_core->removeTranscript(id);
    QCOMPARE(model.count(), 0);
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("offered"));
    // Cancelled: nothing arrives any more
    m_core->loadTranscript(id);
    m_core->cancelTranscript(id);
    QTest::qWait(150);
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("offered"));
}

void DataTest::transcripts_badAnswersKeepTheGoodOne()
{
    SmallServer server;
    QByteArray reply = http("200 OK", SmallVtt);
    server.answer = [&reply](const QByteArray &) { return reply; };
    const int id = int(addTalk(db(), QStringLiteral("https://e.org/talk.xml"), server.address(QStringLiteral("1.vtt"))));
    TranscriptModel model;
    model.setEpisodeId(id);
    m_core->loadTranscript(id);
    QTRY_COMPARE(model.count(), 3);
    const QList<QByteArray> bad = QList<QByteArray>()
            << http("404 Not Found", "gone") << http("403 Forbidden", "") << http("500 Oops", "")
            << http("200 OK", "") << http("200 OK", "<!DOCTYPE html><html><body>Log in</body></html>")
            << http("302 Found", "", "Location: http://e.org/1.vtt\r\n")
            << http("302 Found", "", "Location: /1.vtt\r\n")
            << QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 9000000\r\n\r\nWEBVTT");
    QSignalSpy failed(m_core.get(), SIGNAL(transcriptFailed(int,QString)));
    QStringList texts;
    for (int i = 0; i < bad.size(); ++i) {
        reply = bad.at(i);
        m_core->loadTranscript(id);
        QTRY_COMPARE(failed.size(), i + 1);
        texts << failed.last().at(1).toString();
        QVERIFY(!texts.last().isEmpty());
        QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("stored"));
    }
    QVERIFY2(texts.at(5).contains(QStringLiteral("encryption")), qPrintable(texts.at(5)));
    QVERIFY2(texts.at(7).contains(QStringLiteral("5 MB")), qPrintable(texts.at(7)));
    QCOMPARE(model.count(), 3);
}

void DataTest::transcripts_loginOnlyToTheFeedsHost()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const int id = int(addTalk(db(), server.address(QStringLiteral("f.xml")), server.address(QStringLiteral("1.vtt"))));
    const qint64 podcast = db()->episode(id).podcastId;
    db()->setAuthUser(podcast, QStringLiteral("me"));
    m_core->m_updater->setPassword(podcast, QStringLiteral("pw"));
    m_core->loadTranscript(id);
    QTRY_COMPARE(server.requests.size(), 1);
    QVERIFY(server.requests.first().contains("Authorization: Basic " + QByteArray("me:pw").toBase64()));
    QVERIFY(!server.requests.first().toLower().contains("cookie"));
}

void DataTest::transcripts_newAddressAndUnsubscribe()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const int id = int(addTalk(db(), QStringLiteral("https://e.org/talk.xml"), server.address(QStringLiteral("1.vtt"))));
    const qint64 podcast = db()->episode(id).podcastId;
    m_core->loadTranscript(id);
    QTRY_COMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("stored"));
    QVERIFY(db()->changeUrl(podcast, QStringLiteral("https://new.org/talk.xml")));
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("stored"));
    QCOMPARE(m_core->transcripts()->cleanUp(), 0);
    m_core->unsubscribe(int(podcast));
    QTRY_VERIFY(!db()->podcast(podcast).id);
    QTRY_COMPARE(m_core->transcripts()->store().count(), 0);
    const QString folder = QFileInfo(dbPath()).absolutePath() + QStringLiteral("/transcripts");
    QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList() << QStringLiteral("manifest.json"));
}

void DataTest::transcripts_inTheBackup()
{
    const QString feed = QStringLiteral("https://e.org/talk.xml");
    const QString guid = QStringLiteral("t0");
    const int id = int(addTalk(db(), feed, QStringLiteral("https://e.org/1.vtt")));
    TranscriptStore &store = m_core->transcripts()->store();
    const auto put = [&](TranscriptStore::Source source, const QByteArray &data) {
        TranscriptStore::Entry e;
        e.feedUrl = feed;
        e.guid = guid;
        e.source = source;
        e.format = Transcript::Vtt;
        e.language = QStringLiteral("en");
        QVERIFY(store.save(e, data));
    };
    const auto rows = [&](const QString &file) {
        int n = -1;
        withRaw(file, true, [&](QSqlDatabase &raw) {
            QSqlQuery q(raw);
            n = q.exec(QStringLiteral("SELECT COUNT(*) FROM backup_transcripts")) && q.next() ? q.value(0).toInt() : -1;
        });
        return n;
    };
    const QString file = joined(m_home, QStringLiteral("backup.db"));
    put(TranscriptStore::Feed, SmallVtt);
    QVERIFY(m_core->copyDatabaseTo(file, true));        // switched off: loaded ones stay out
    QCOMPARE(rows(file), -1);
    db()->setSetting(QStringLiteral("backup.transcripts"), QStringLiteral("1"));
    QVERIFY(m_core->copyDatabaseTo(file));              // the copy that undoes a restore
    QCOMPARE(rows(file), -1);
    QVERIFY(m_core->copyDatabaseTo(file, true));
    QCOMPARE(rows(file), 1);
    // Nothing beside the copy (looked at before anything reads it)
    QVERIFY(m_core->copyDatabaseTo(joined(m_home, QStringLiteral("alone.db")), true));
    QCOMPARE(QDir(m_home).entryList(QStringList() << QStringLiteral("alone.db*"), QDir::Files).size(), 1);

    // What an interrupted backup left does not get into the next one
    QFile left(joined(m_home, QStringLiteral("alone.db.part-journal")));
    QVERIFY(left.open(QIODevice::WriteOnly) && left.write("old") == 3);
    left.close();
    QVERIFY(m_core->copyDatabaseTo(joined(m_home, QStringLiteral("alone.db")), true));
    QVERIFY(!left.exists());
    QCOMPARE(rows(joined(m_home, QStringLiteral("alone.db"))), 1);

    // Gone on the phone: back with the restore, and the table is gone from the database
    QVERIFY(store.remove(feed, guid));
    QVERIFY(restored(file));
    QCOMPARE(store.data(feed, guid), QByteArray(SmallVtt));
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("stored"));
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("own")).toBool(), false);
    QVERIFY(m_core->copyDatabaseTo(joined(m_home, QStringLiteral("after.db"))));
    QCOMPARE(rows(joined(m_home, QStringLiteral("after.db"))), -1);
    TranscriptStore fresh(QFileInfo(m_core->databasePath()).absolutePath() + QStringLiteral("/transcripts"));
    QVERIFY(fresh.open());
    QCOMPARE(fresh.count(), 1);

    // What is on the phone stays
    const QByteArray other = QByteArray(SmallVtt) + "\n02:00.000 --> 02:01.000\nMore.\n";
    put(TranscriptStore::Feed, other);
    QVERIFY(restored(file));
    QCOMPARE(store.data(feed, guid), other);

    // An own one is always in the backup and replaces a loaded one, not another own one
    db()->setSetting(QStringLiteral("backup.transcripts"), QStringLiteral("0"));
    put(TranscriptStore::Manual, SmallVtt);
    QVERIFY(m_core->copyDatabaseTo(file, true));
    QCOMPARE(rows(file), 1);
    QVERIFY(store.remove(feed, guid));
    put(TranscriptStore::Feed, other);
    QVERIFY(restored(file));
    QCOMPARE(store.data(feed, guid), QByteArray(SmallVtt));
    QVERIFY(m_core->transcriptInfo(id).value(QStringLiteral("own")).toBool());
    put(TranscriptStore::Manual, other);
    QVERIFY(restored(file));
    QCOMPARE(store.data(feed, guid), other);

    // An own one is also in the backup when the manifest was lost
    QFile::remove(QFileInfo(m_core->databasePath()).absolutePath() + QStringLiteral("/transcripts/manifest.json"));
    store.open();
    QCOMPARE(store.ownStrays().size(), 1);
    QVERIFY(m_core->copyDatabaseTo(file, true));
    QCOMPARE(rows(file), 1);

    // A damaged one is left out, the rest of the restore works
    withRaw(file, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("UPDATE backup_transcripts SET data = x'7fffffff00112233'")));
    });
    QVERIFY(store.remove(feed, guid));
    QVERIFY(restored(file));
    QVERIFY(!store.contains(feed, guid));
}

void DataTest::transcripts_saveAndShare()
{
    const QString feed = QStringLiteral("https://e.org/talk.xml");
    const int id = int(addTalk(db(), feed, QStringLiteral("https://e.org/1.vtt")));
    QVERIFY(m_core->saveTranscript(id).isEmpty());      // none there
    TranscriptStore::Entry e;
    e.feedUrl = feed;
    e.guid = QStringLiteral("t0");
    e.format = Transcript::Vtt;
    QVERIFY(m_core->transcripts()->store().save(e, SmallVtt));
    const QString path = m_core->saveTranscript(id);
    QVERIFY2(path.endsWith(QStringLiteral("/Talk_Talk-0.vtt")), qPrintable(path));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray(SmallVtt));
    file.close();
    QCOMPARE(m_core->saveTranscript(id), path);         // the same: not twice
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write("mine") == 4);
    file.close();
    const QString second = m_core->saveTranscript(id);
    QVERIFY2(second.endsWith(QStringLiteral("/Talk_Talk-0-2.vtt")), qPrintable(second));
    QFile::remove(path);
    QFile::remove(second);

    const QString text = m_core->transcriptShareText(id, 70, QStringLiteral("Ben"), QStringLiteral("Hello again."))
            .value(QStringLiteral("text")).toString();
    QVERIFY2(text.startsWith(QStringLiteral("From the transcript:\n\nTalk 0\nfrom Talk\n")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("\n\n0:01:10 – Ben: Hello again.")), qPrintable(text));
    QVERIFY(!m_core->transcriptShareText(id, -1, QString(), QStringLiteral("x")).value(QStringLiteral("subject"))
            .toString().contains(QLatin1Char('(')));
    // The row of the lists knows the offer
    QVERIFY(!db()->episode(id).transcripts.isEmpty());
}

void DataTest::transcripts_ownFile()
{
    const QString feed = QStringLiteral("https://e.org/talk.xml");
    const int id = int(addTalk(db(), feed, QStringLiteral("https://e.org/1.vtt")));
    withRaw(m_core->databasePath(), false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET duration = 600, transcripts = ''")));
    });
    const auto write = [&](const QString &name, const QByteArray &data) {
        const QString path = joined(m_home, name);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(data);
        }
        return path;
    };
    QSignalSpy read(m_core.get(), SIGNAL(transcriptFileRead(int,QVariantMap)));
    const auto look = [&](const QString &path) {
        read.clear();
        const int number = m_core->readTranscriptFile(path);
        if (number > 0) {
            read.wait(5000);
        }
        return qMakePair(number, read.isEmpty() ? QVariantMap() : read.first().at(1).toMap());
    };
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("none"));
    QCOMPARE(m_core->readTranscriptFile(joined(m_home, QStringLiteral("gone.srt"))), 0);
    // Not usable: a reason, and nothing can be stored
    QPair<int, QVariantMap> bad = look(write(QStringLiteral("x.srt"), "just words"));
    QVERIFY(!bad.second.value(QStringLiteral("error")).toString().isEmpty());
    QVERIFY(!m_core->useTranscriptFile(bad.first, id));
    bad = look(write(QStringLiteral("x.txt"), "%PDF-1.4"));
    QVERIFY(!bad.second.value(QStringLiteral("error")).toString().isEmpty());
    bad = look(write(QStringLiteral("e.txt"), " \n"));
    QVERIFY(!bad.second.value(QStringLiteral("error")).toString().isEmpty());

    EpisodeListModel list;
    list.setPodcastId(int(db()->episode(id).podcastId));
    QTRY_COMPARE(list.rowCount(), 1);
    QCOMPARE(list.data(list.index(0), EpisodeListModel::TranscriptRole).toBool(), false);

    const QString path = write(QStringLiteral("My talk.vtt"), SmallVtt);
    const QPair<int, QVariantMap> good = look(path);
    QCOMPARE(good.second.value(QStringLiteral("error")).toString(), QString());
    QCOMPARE(good.second.value(QStringLiteral("last")).toInt(), 74);
    QCOMPARE(good.second.value(QStringLiteral("speakers")).toInt(), 2);
    QCOMPARE(good.second.value(QStringLiteral("first")).toList().size(), 3);
    QCOMPARE(m_core->transcriptFileFit(id, 74).value(QStringLiteral("fit")).toString(), QStringLiteral("short"));
    // The file goes on growing: what was looked at is stored
    write(QStringLiteral("My talk.vtt"), "WEBVTT\n");
    TranscriptModel model;
    model.setEpisodeId(id);
    QVERIFY(m_core->useTranscriptFile(good.first, id));
    QTRY_COMPARE(model.count(), 3);
    QVERIFY(m_core->transcriptInfo(id).value(QStringLiteral("own")).toBool());
    QCOMPARE(m_core->transcripts()->store().data(feed, QStringLiteral("t0")), QByteArray(SmallVtt));
    QCOMPARE(list.data(list.index(0), EpisodeListModel::TranscriptRole).toBool(), true);
    QCOMPARE(m_core->loadedTranscripts().value(QStringLiteral("own")).toInt(), 1);
    QVERIFY(!m_core->useTranscriptFile(good.first, id));        // only once
    // Another own one replaces it, in another format too
    const QPair<int, QVariantMap> text = look(write(QStringLiteral("t.txt"), "One. Two."));
    QCOMPARE(text.second.value(QStringLiteral("timed")).toBool(), false);
    QVERIFY(m_core->useTranscriptFile(text.first, id));
    QTRY_COMPARE(model.count(), 1);
    QCOMPARE(m_core->loadedTranscripts().value(QStringLiteral("own")).toInt(), 1);
    m_core->removeTranscript(id);
    QCOMPARE(m_core->transcriptInfo(id).value(QStringLiteral("state")).toString(), QStringLiteral("none"));
    QCOMPARE(list.data(list.index(0), EpisodeListModel::TranscriptRole).toBool(), false);

    // Dropped, or another one chosen meanwhile
    const int dropped = m_core->readTranscriptFile(path);
    m_core->dropTranscriptFile(dropped);
    QTest::qWait(50);
    QVERIFY(!m_core->useTranscriptFile(dropped, id));

    // While the one of the feed is loading: the own one stays
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const int second = int(addTalk(db(), QStringLiteral("https://e.org/two.xml"), server.address(QStringLiteral("1.vtt"))));
    const QPair<int, QVariantMap> own = look(write(QStringLiteral("o.txt"), "My own words."));
    m_core->loadTranscript(second);
    QVERIFY(m_core->useTranscriptFile(own.first, second));
    QTest::qWait(200);
    QCOMPARE(m_core->transcripts()->store().data(QStringLiteral("https://e.org/two.xml"), QStringLiteral("t0")),
             QByteArray("My own words."));
    QVERIFY(m_core->transcriptInfo(second).value(QStringLiteral("own")).toBool());
    // Deleted: the offer of the podcast is there again
    m_core->removeTranscript(second);
    QCOMPARE(m_core->transcriptInfo(second).value(QStringLiteral("state")).toString(), QStringLiteral("offered"));
}

void DataTest::transcripts_passages()
{
    const int id = int(addTalk(db(), QStringLiteral("https://e.org/talk.xml"), QStringLiteral("https://e.org/1.vtt")));
    TranscriptStore::Entry e;
    e.feedUrl = QStringLiteral("https://e.org/talk.xml");
    e.guid = QStringLiteral("t0");
    e.format = Transcript::Vtt;
    QVERIFY(m_core->transcripts()->store().save(e, SmallVtt));
    TranscriptModel model;
    model.setEpisodeId(id);
    QTRY_COMPARE(model.count(), 3);
    QCOMPARE(model.textOf(1, 1), QStringLiteral("Ben: Good to be here."));
    QCOMPARE(model.textOf(0, 2), QStringLiteral("Anna: Hello & welcome.\n\nBen: Good to be here.\n\nHello again, Anna."));
    QCOMPARE(model.textOf(1, 2, true), QStringLiteral("Ben: Good to be here. Hello again, Anna."));
    QCOMPARE(model.textOf(2, 9), QStringLiteral("Ben: Hello again, Anna."));
    QCOMPARE(model.lengthOf(0, 1), 7000.0);
    QCOMPARE(model.lengthOf(1, 9), 0.0);
    // Long ones are shortened for a note
    QByteArray words;
    for (int i = 0; i < 60; ++i) {
        words += "This is sentence number " + QByteArray::number(i) + " of a long talk without any times.\n\n";
    }
    e.format = Transcript::Text;
    QVERIFY(m_core->transcripts()->store().save(e, words));
    TranscriptModel other;
    other.setEpisodeId(id);
    QTRY_VERIFY(other.count() > 20);
    const QString note = other.textOf(0, other.count() - 1, true);
    QVERIFY(note.size() <= 1002 && note.size() > 900);
    QVERIFY(note.endsWith(QChar(0x2026)));
    QVERIFY(other.textOf(0, other.count() - 1).size() > 3000);
    QCOMPARE(other.lengthOf(0, 3), 0.0);
}

void DataTest::transcripts_followNewGuid()
{
    const QString feedUrl = QStringLiteral("https://e.org/i.xml");
    ParsedFeed feed;
    feed.title = QStringLiteral("I");
    ParsedEpisode e;
    e.guid = QStringLiteral("import:https://e.org/1.mp3");
    e.title = QStringLiteral("One");
    e.url = QStringLiteral("https://e.org/1.mp3");
    e.published = QDateTime::currentMSecsSinceEpoch() / 1000;
    feed.episodes << e;
    const qint64 id = db()->addPodcast(feedUrl);
    QVERIFY(db()->applyFeed(id, feed, QString(), QString()) >= 0);
    TranscriptStore &store = m_core->transcripts()->store();
    TranscriptStore::Entry own;
    own.feedUrl = feedUrl;
    own.guid = e.guid;
    own.source = TranscriptStore::Manual;
    own.format = Transcript::Vtt;
    QVERIFY(store.save(own, SmallVtt));
    feed.episodes[0].guid = QStringLiteral("real");
    QCOMPARE(db()->applyFeed(id, feed, QString(), QString()), 0);
    QCOMPARE(db()->findEpisodeByGuid(id, QStringLiteral("real")) > 0, true);
    QCOMPARE(store.data(feedUrl, QStringLiteral("real")), QByteArray(SmallVtt));
    QVERIFY(!store.contains(feedUrl, e.guid));

    // Two subscriptions of one podcast become one, the episode has another guid there
    feed.episodes[0].guid = QStringLiteral("other");
    const qint64 into = db()->addPodcast(QStringLiteral("https://e.org/new.xml"));
    QVERIFY(db()->applyFeed(into, feed, QString(), QString()) >= 0);
    m_core->mergeDuplicate(id, into);
    QCOMPARE(db()->podcast(id).id, id);         // (473) a copy first, in a worker
    m_core->startMergeCopy();
    QVERIFY(m_core->m_mergeCopying && !m_core->restoreHindrance().isEmpty());
    finishCopies();
    QVERIFY(QFile::exists(m_core->backupDirectory() + QStringLiteral("/before-merge.db")));
    QCOMPARE(db()->podcast(id).id, qint64(0));
    QCOMPARE(store.data(QStringLiteral("https://e.org/new.xml"), QStringLiteral("other")), QByteArray(SmallVtt));

    // The list of the files is lost: a file of the user gets its entry again
    QFile::remove(QFileInfo(m_core->databasePath()).absolutePath() + QStringLiteral("/transcripts/manifest.json"));
    store.open();
    QVERIFY(!m_core->transcripts()->hasOwn(into, QStringLiteral("other")));
    m_core->transcripts()->takeFromBackup();
    QVERIFY(store.ownStrays().isEmpty());
    QVERIFY(m_core->transcripts()->hasOwn(into, QStringLiteral("other")));
}

void DataTest::transcripts_modelRowsAndSearch()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const int id = int(addTalk(db(), QStringLiteral("https://e.org/talk.xml"), server.address(QStringLiteral("1.vtt"))));
    TranscriptModel model;
    model.setEpisodeId(id);
    m_core->loadTranscript(id);
    QTRY_COMPARE(model.count(), 3);
    QVERIFY(model.timed());
    QCOMPARE(model.rowAt(500), -1);
    QCOMPARE(model.rowAt(1000), 0);
    QCOMPARE(model.rowAt(69000), 1);
    QCOMPARE(model.rowAt(900000), 2);
    QCOMPARE(model.startOf(1), 5000.0);
    QCOMPARE(model.startOf(7), -1.0);
    // A head for a new speaker and after a minute
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(model.data(model.index(i), TranscriptModel::HeadRole).toBool(), true);
    }
    model.setSearch(QStringLiteral(" hello "));
    QCOMPARE(model.matchCount(), 2);
    QCOMPARE(model.matchRow(1), 2);
    QCOMPARE(model.matchFrom(1), 1);
    QCOMPARE(model.matchFrom(3), 0);
    QCOMPARE(TranscriptText::markup(QStringLiteral("Hello & <b>"), QStringLiteral("hello"), QStringLiteral("#fff")),
             QStringLiteral("<b><font color=\"#fff\">Hello</font></b> &amp; &lt;b&gt;"));
    model.setSearch(QString());
    QCOMPARE(model.matchFrom(0), -1);
}

// (478) The look of the speakers, bookmarks and chapters at their paragraphs
void DataTest::transcripts_modelVoicesMarksChapters()
{
    const auto fill = [&](TranscriptModel &model, const QByteArray &data) {
        const TranscriptPtr parsed(new Transcript::Result(Transcript::parse(data)));
        model.m_number = 77;
        emit m_core->transcripts()->opened(77, parsed);
    };
    const auto voices = [](const TranscriptModel &model) {
        QString all;
        for (int i = 0; i < model.count(); ++i) {
            all += QString::number(model.data(model.index(i), TranscriptModel::VoiceRole).toInt());
        }
        return all;
    };
    const auto cue = [](int second, const char *name, const char *text) {
        return "00:" + QByteArray::number(second).rightJustified(2, '0') + ".000 --> 00:" + QByteArray::number(second + 1).rightJustified(2, '0')
                + ".000\n" + (*name ? "<v " + QByteArray(name) + ">" : QByteArray()) + text + "\n\n";
    };
    TranscriptModel two;
    fill(two, "WEBVTT\n\n" + cue(1, "Ann", "One.") + cue(10, "Ben", "Two.") + cue(20, "Ben", "Three.") + cue(30, "Ann", "Four."));
    QCOMPARE(voices(two), QStringLiteral("0110"));
    QVERIFY(two.data(two.index(1), TranscriptModel::TurnRole).toBool());
    QVERIFY(!two.data(two.index(2), TranscriptModel::TurnRole).toBool());
    QVERIFY(!two.data(two.index(2), TranscriptModel::HeadRole).toBool());
    TranscriptModel three;
    fill(three, "WEBVTT\n\n" + cue(1, "Ann", "One.") + cue(10, "Ben", "Two.") + cue(20, "Cem", "Three.") + cue(30, "Ann", "Four."));
    QCOMPARE(voices(three), QStringLiteral("0101"));
    TranscriptModel none;
    fill(none, "WEBVTT\n\n" + cue(5, "", "One.") + cue(20, "", "Two."));
    QCOMPARE(voices(none), QStringLiteral("00"));

    const auto mark = [](int id, int position, const QString &title, const QString &note) {
        QVariantMap map;
        map.insert("bookmarkId", id);
        map.insert("position", position);
        map.insert("title", title);
        map.insert("note", note);
        return QVariant(map);
    };
    QSignalSpy told(&two, &TranscriptModel::dataChanged);
    two.setBookmarks(QVariantList() << mark(1, 25, "", "late") << mark(2, 20, "Name", "Ben: Three.") << mark(3, 0, "", ""));
    QCOMPARE(told.count(), 2);
    const QVariantList here = two.data(two.index(2), TranscriptModel::MarksRole).toList();
    QCOMPARE(here.size(), 2);
    QCOMPARE(here.at(0).toMap().value("bookmarkId").toInt(), 2);
    QVERIFY(here.at(0).toMap().value("note").toString().isEmpty());        // the paragraph itself
    QCOMPARE(here.at(1).toMap().value("note").toString(), QStringLiteral("late"));
    QCOMPARE(two.data(two.index(0), TranscriptModel::MarksRole).toList().size(), 1);
    QCOMPARE(two.nextMarkedRow(-1), 0);
    QCOMPARE(two.nextMarkedRow(0), 2);
    QCOMPARE(two.nextMarkedRow(2), 0);
    two.setBookmarks(QVariantList());
    QCOMPARE(two.nextMarkedRow(0), -1);
    const auto chapter = [](double start, const QString &title) {
        QVariantMap map;
        map.insert("start", start);
        map.insert("title", title);
        return QVariant(map);
    };
    two.setChapters(QVariantList() << chapter(0, "Intro") << chapter(10500, "Main") << chapter(25000, "End") << chapter(90000, "After"));
    QCOMPARE(two.data(two.index(0), TranscriptModel::ChapterRole).toString(), QStringLiteral("Intro"));
    QCOMPARE(two.data(two.index(1), TranscriptModel::ChapterRole).toString(), QStringLiteral("Main"));
    QCOMPARE(two.data(two.index(3), TranscriptModel::ChapterRole).toString(), QStringLiteral("End\nAfter"));
}

// (478) A kept episode has its transcript beside it; it follows the audio file
// (478, review) The app ended while a copy was written: a mark says so. Files of the user stay
void DataTest::transcripts_copyInterrupted()
{
    QTemporaryDir dir;
    const auto put = [&](const QString &name, const QByteArray &data) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
            qFatal("not written");
        }
        return file.fileName();
    };
    const auto read = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const auto sha = [](const QByteArray &data) {
        return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    };
    const QByteArray fresh = "new words", old = "old words", own = "words of the user";
    const QString audio = put(QStringLiteral("a.mp3"), "x"), source = put(QStringLiteral("source"), fresh);
    const QString copy = TranscriptCopies::pathFor(audio, QStringLiteral("vtt")), key = QStringLiteral("transcriptCopy:") + copy;
    const QString mark = QLatin1Char('~') + sha(fresh) + QLatin1Char(',') + sha(old) + QLatin1Char('\t') + audio;
    const auto write = [&]() { return TranscriptCopies::write(db(), audio, source, sha(fresh), QStringLiteral("vtt")); };
    // Ended before anything was there, with the old one there, with the new one there: done again
    const QList<QByteArray> found = QList<QByteArray>() << QByteArray() << old << fresh;
    for (const QByteArray &there : found) {
        QFile::remove(copy);
        if (!there.isEmpty()) {
            put(QStringLiteral("a.vtt"), there);
        }
        db()->setSetting(key, mark);
        QCOMPARE(write(), TranscriptCopies::Written);
        QCOMPARE(read(copy), fresh);
        QCOMPARE(db()->setting(key), sha(fresh) + QLatin1Char('\t') + audio);
        QCOMPARE(write(), TranscriptCopies::Present);
    }
    // One of the user at that place: stays, also when the audio file goes
    put(QStringLiteral("a.vtt"), own);
    db()->setSetting(key, mark);
    QCOMPARE(write(), TranscriptCopies::Foreign);
    QCOMPARE(read(copy), own);
    db()->setSetting(key, mark);
    QVERIFY(QFile::remove(audio));
    QCOMPARE(TranscriptCopies::sweep(db()), 0);
    QCOMPARE(read(copy), own);
    QVERIFY(db()->setting(key).isEmpty());
    // A database of another phone: nothing here is Sailcast's
    put(QStringLiteral("a.vtt"), fresh);
    db()->setSetting(key, sha(fresh) + QLatin1Char('\t') + audio);
    QVERIFY(TranscriptCopies::isLeftOver(db(), copy));
    TranscriptCopies::forgetAll(db());
    QVERIFY(!TranscriptCopies::isLeftOver(db(), copy));
    QCOMPARE(TranscriptCopies::sweep(db()), 0);
    QVERIFY(TranscriptCopies::removeLeftOver(db(), copy));
    QCOMPARE(read(copy), fresh);
}

void DataTest::transcripts_besideKeptEpisodes()
{
    const auto store = [&](qint64 podcast, const QString &guid, Transcript::Format format, const QByteArray &data) {
        TranscriptStore::Entry entry;
        entry.feedUrl = db()->podcast(podcast).url;
        entry.guid = guid;
        entry.source = TranscriptStore::Manual;
        entry.format = format;
        return m_core->transcripts()->store().save(entry, data);
    };
    const auto read = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const auto settle = [&](qint64 podcast) {
        m_core->queueExtras(QList<qint64>() << podcast);
        m_core->flushExtrasSteps();
    };
    const Show show = addShow(QStringLiteral("Kept Show"), 2);
    const int id = int(show.episodes.at(0));
    download(show.episodes.at(0), m_core->m_downloads->downloadDirectory(), QStringLiteral("a.mp3"));
    download(show.episodes.at(1), m_core->m_downloads->downloadDirectory(), QStringLiteral("b.mp3"));
    QVERIFY(store(show.id, db()->episode(id).guid, Transcript::Vtt, SmallVtt));
    QVERIFY(store(show.id, db()->episode(show.episodes.at(1)).guid, Transcript::Vtt, SmallVtt));
    settle(show.id);
    QVERIFY(db()->settingsWithPrefix(QStringLiteral("transcriptCopy:")).isEmpty());     // plain downloads: none
    m_core->keepEpisode(id);
    settle(show.id);
    const QString audio = db()->episode(id).downloadPath;
    const QString copy = TranscriptCopies::pathFor(audio, QStringLiteral("vtt"));
    QVERIFY2(QFile::exists(copy), qPrintable(copy));
    QCOMPARE(QFileInfo(copy).completeBaseName(), QFileInfo(audio).completeBaseName());
    QCOMPARE(read(copy), QByteArray(SmallVtt));
    QCOMPARE(db()->settingsWithPrefix(QStringLiteral("transcriptCopy:")).size(), 1);
    // Another one, in another format: takes its place
    const QByteArray srt = "1\n00:00:01,000 --> 00:00:02,000\nHello.\n";
    QVERIFY(store(show.id, db()->episode(id).guid, Transcript::Srt, srt));
    settle(show.id);
    const QString second = TranscriptCopies::pathFor(audio, QStringLiteral("srt"));
    QCOMPARE(read(second), srt);
    QVERIFY(!QFile::exists(copy));
    // Moved: the copy goes along
    const QString moved = QFileInfo(audio).absolutePath() + QStringLiteral("/Moved.mp3");
    QVERIFY(QFile::rename(audio, moved));
    db()->setDownloaded(id, moved);
    settle(show.id);
    QVERIFY(!QFile::exists(second));
    QCOMPARE(read(TranscriptCopies::pathFor(moved, QStringLiteral("srt"))), srt);
    // Deleted by the user in the file manager: not written again
    QVERIFY(QFile::remove(TranscriptCopies::pathFor(moved, QStringLiteral("srt"))));
    settle(show.id);
    QVERIFY(!QFile::exists(TranscriptCopies::pathFor(moved, QStringLiteral("srt"))));
    // The audio file goes: nothing is left over
    QVERIFY(store(show.id, db()->episode(id).guid, Transcript::Vtt, SmallVtt));
    settle(show.id);
    QVERIFY(QFile::exists(TranscriptCopies::pathFor(moved, QStringLiteral("vtt"))));
    QVERIFY(QFile::remove(moved));
    db()->clearDownload(id);
    settle(show.id);
    QVERIFY(!QFile::exists(TranscriptCopies::pathFor(moved, QStringLiteral("vtt"))));
    QVERIFY(db()->settingsWithPrefix(QStringLiteral("transcriptCopy:")).isEmpty());
    // (479) Kept on the memory card: beside it, too; "Stop keeping" takes it away, not a file of the user
    insertCard();
    const Show carded = addShow(QStringLiteral("Card Show"), 2);
    const QString folder = joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/Card Show"));
    for (int i = 0; i < 2; ++i) {
        const QString file = joined(folder, QStringLiteral("%1.mp3").arg(i));
        touch(file, "x");
        db()->setDownloaded(carded.episodes.at(i), file);
        QVERIFY(store(carded.id, db()->episode(carded.episodes.at(i)).guid, Transcript::Vtt, SmallVtt));
    }
    QVERIFY(m_core->m_downloads->isCardPath(folder));
    touch(joined(folder, QStringLiteral("1.vtt")), "mine");
    settle(carded.id);
    QVERIFY(!QFile::exists(joined(folder, QStringLiteral("0.vtt"))));       // not kept
    m_core->markCardKept(db()->episode(carded.episodes.at(0)));
    m_core->markCardKept(db()->episode(carded.episodes.at(1)));
    settle(carded.id);
    QCOMPARE(read(joined(folder, QStringLiteral("0.vtt"))), QByteArray(SmallVtt));
    QCOMPARE(read(joined(folder, QStringLiteral("1.vtt"))), QByteArray("mine"));
    m_core->stopKeeping(int(carded.episodes.at(0)));
    m_core->stopKeeping(int(carded.episodes.at(1)));
    settle(carded.id);
    QVERIFY(!QFile::exists(joined(folder, QStringLiteral("0.vtt"))));
    QCOMPARE(read(joined(folder, QStringLiteral("1.vtt"))), QByteArray("mine"));
    QVERIFY(db()->settingsWithPrefix(QStringLiteral("transcriptCopy:")).isEmpty());
    // (480) "Keep download" itself asks for the folder work: the copy comes now, not at the next start
    const Show third = addShow(QStringLiteral("Card Keep"), 1);
    const QString kept = joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/Card Keep"));
    touch(joined(kept, QStringLiteral("k.mp3")), "x");
    db()->setDownloaded(third.episodes.at(0), joined(kept, QStringLiteral("k.mp3")));
    QVERIFY(store(third.id, db()->episode(third.episodes.at(0)).guid, Transcript::Vtt, SmallVtt));
    settle(third.id);
    QVERIFY(!QFile::exists(joined(kept, QStringLiteral("k.vtt"))));
    m_core->writeArchiveMetadata();
    m_core->flushExtrasSteps();
    m_core->m_metadataTimer->stop();
    m_core->m_extrasDirty.clear();
    m_core->m_extrasAll = false;
    m_core->keepEpisode(int(third.episodes.at(0)));
    QVERIFY(m_core->m_extrasDirty.contains(third.id));
    QVERIFY(m_core->m_metadataTimer->isActive());
    m_core->writeArchiveMetadata();
    m_core->flushExtrasSteps();
    QCOMPARE(read(joined(kept, QStringLiteral("k.vtt"))), QByteArray(SmallVtt));
}

// (480, review) Unsubscribing never hands a kept file on the card to the removal: neither one kept
// before nor one kept with "Keep downloads and unsubscribe"
void DataTest::unsubscribe_leavesKeptCardFiles()
{
    insertCard();
    const Show show = addShow(QStringLiteral("Card Keep Show"), 3);
    const QString folder = joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/Card Keep Show"));
    for (int i = 0; i < 3; ++i) {
        const QString file = joined(folder, QStringLiteral("%1.mp3").arg(i));
        touch(file, "x");
        db()->setDownloaded(show.episodes.at(i), file);
    }
    QVERIFY(m_core->m_downloads->isCardPath(folder));
    m_core->keepEpisode(int(show.episodes.at(0)));              // kept earlier
    QCOMPARE(m_core->keepPodcastDownloads(int(show.id)), 2);     // "Keep downloads and unsubscribe"
    const QVariantMap info = m_core->deletableDownloads(int(show.id));
    QCOMPARE(info.value(QStringLiteral("count")).toInt(), 0);
    // (481) The page says how many stay, and where
    QCOMPARE(info.value(QStringLiteral("kept")).toInt(), 3);
    QCOMPARE(info.value(QStringLiteral("keptCard")).toInt(), 3);
    m_core->unsubscribe(int(show.id));
    QVERIFY(m_core->m_removal.active);
    QVERIFY(m_core->m_removal.cardEntries.isEmpty());
    // Control: a plain download goes to the removal
    while (m_core->m_removal.active) {
        m_core->removalSlice();
    }
    const Show plain = addShow(QStringLiteral("Card Plain Show"), 1);
    const QString file = joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/Card Plain Show/0.mp3"));
    touch(file, "x");
    db()->setDownloaded(plain.episodes.at(0), file);
    m_core->unsubscribe(int(plain.id));
    QCOMPARE(m_core->m_removal.cardEntries.size(), 1);
    while (m_core->m_removal.active) {
        m_core->removalSlice();
    }
}

// (482) "Mark podcasts as played" and "Mark all in folder as played" leave audiobooks alone
void DataTest::mark_booksLeftOut()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    const Show show = addShow(QStringLiteral("Show"), 3);
    const QVariantList marks = m_core->markablePodcasts(false);
    QCOMPARE(marks.size(), 1);
    QCOMPARE(marks.first().toMap().value(QStringLiteral("podcastId")).toInt(), int(show.id));
    const qint64 folder = db()->createFolder(QStringLiteral("Mixed"));
    QVERIFY(folder > 0);
    m_core->setPodcastFolder(way, int(folder));
    m_core->setPodcastFolder(int(show.id), int(folder));
    QCOMPARE(m_core->folderUnplayedCount(int(folder)), 3);
    m_core->markFolderPlayed(int(folder));
    QVERIFY(row(show.episodes.at(0)).played);
    const QList<EpisodeRow> files = db()->episodes(way, -1, Database::AllEpisodes, true);
    QCOMPARE(files.size(), 3);
    for (const EpisodeRow &e : files) {
        QVERIFY(!e.played);
    }
    m_core->markEverythingPlayed(false, QVariantList());
    m_core->markEverythingPlayed(false, QVariantList() << way);
    for (const EpisodeRow &e : db()->episodes(way, -1, Database::AllEpisodes, true)) {
        QVERIFY(!e.played);
    }
    // The book page's own action stays
    m_core->markAllPlayed(way);
    QVERIFY(row(files.at(0).id).played);
}

// (482) Merging a duplicate subscription takes the "kept" mark of a card file along
void DataTest::merge_cardKeepFollows()
{
    insertCard();
    const Show from = addShow(QStringLiteral("Double"), 1);
    ParsedFeed feed;
    feed.title = QStringLiteral("Double");
    ParsedEpisode e;
    e.guid = row(from.episodes.at(0)).guid;
    e.title = QStringLiteral("Episode 1");
    e.url = row(from.episodes.at(0)).url;
    e.mimeType = QStringLiteral("audio/mpeg");
    e.published = 1700000000;
    feed.episodes.append(e);
    const qint64 into = db()->addPodcast(QStringLiteral("https://example.org/double-new/feed.xml"),
                                         QStringLiteral("Double"), false);
    db()->applyFeed(into, feed, QString(), QString());
    const qint64 target = db()->findEpisodeByGuid(into, e.guid);
    QVERIFY(target > 0);
    const QString file = joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/Double/0.mp3"));
    touch(file, "x");
    db()->setDownloaded(from.episodes.at(0), file);
    m_core->keepEpisode(int(from.episodes.at(0)));
    m_core->setRekeep(from.episodes.at(0), true);
    QVERIFY(m_core->isKept(row(from.episodes.at(0))));
    m_core->mergeNow(from.id, into);
    QVERIFY(row(target).downloaded);
    QVERIFY(m_core->isKept(row(target)));
    QVERIFY(m_core->cardKept().contains(target));
    QVERIFY(m_core->rekeepIds().contains(target));
    QVERIFY(!m_core->cardKept().contains(from.episodes.at(0)));
    QVERIFY(QFile::exists(file));
}

// (482) Unsubscribe and "Delete downloads" keep what the clean-up keeps: an archive copy in a
// former archive folder on the card, and a kept file whose mark is still to come
void DataTest::delete_archiveCopyAndPendingStay()
{
    insertCard();
    const Show show = addShow(QStringLiteral("Old Archive"), 3);
    const QString old = joined(mediaRoot(), QStringLiteral("SDCARD/OldArchive"));
    db()->setSetting(QStringLiteral("archive.oldRoots"), old);
    const QString copy = download(show.episodes.at(0), joined(old, QStringLiteral("Old Archive")),
                                  QStringLiteral("a.mp3"), true);
    const QString pending = download(show.episodes.at(1), m_core->m_downloads->downloadDirectory(),
                                     QStringLiteral("b.mp3"));
    const QString plain = download(show.episodes.at(2), m_core->m_downloads->downloadDirectory(),
                                   QStringLiteral("c.mp3"));
    m_core->setRekeep(show.episodes.at(1), true);
    QVERIFY(!m_core->isKept(row(show.episodes.at(0))));
    const QVariantMap info = m_core->deletableDownloads(int(show.id));
    QCOMPARE(info.value(QStringLiteral("count")).toInt(), 1);
    QCOMPARE(info.value(QStringLiteral("kept")).toInt(), 2);
    QCOMPARE(m_core->deletePodcastDownloads(int(show.id)), 1);
    QVERIFY(QFile::exists(copy));
    QVERIFY(QFile::exists(pending));
    QVERIFY(!QFile::exists(plain));
    m_core->unsubscribe(int(show.id));
    QVERIFY(m_core->m_removal.cardEntries.isEmpty());
    while (m_core->m_removal.active) {
        m_core->removalSlice();
    }
    QVERIFY(QFile::exists(copy));
    QVERIFY(QFile::exists(pending));
    QVERIFY(m_core->rekeepIds().isEmpty());
}

// (482) Unsubscribed, subscribed again, "Rescan folder": what had stayed is kept again
void DataTest::rescan_keptAgain()
{
    insertCard();
    const Show first = addShow(QStringLiteral("Again"), 2);
    const QString folder = joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/Again"));
    const QString kept = download(first.episodes.at(0), folder, QStringLiteral("0.mp3"));
    const QString phone = download(first.episodes.at(1),
                                   joined(m_core->m_downloads->downloadDirectory(), QStringLiteral("Again")),
                                   QStringLiteral("1.mp3"));
    m_core->keepEpisode(int(first.episodes.at(0)));
    m_core->unsubscribe(int(first.id));
    while (m_core->m_removal.active) {
        m_core->removalSlice();
    }
    QVERIFY(QFile::exists(kept));
    QVERIFY(!QFile::exists(phone));
    const Show again = addShow(QStringLiteral("Again"), 2);
    db()->setDownloaded(again.episodes.at(0), kept);     // what a rescan links
    QVERIFY(!m_core->isKept(row(again.episodes.at(0))));
    emit m_core->m_downloads->rescanFinished(again.id, 0, 0, 1);
    QVERIFY(m_core->isKept(row(again.episodes.at(0))));
    QVERIFY(db()->setting(QStringLiteral("kept.left")).isEmpty());
}

// (482) A folder "private" marks a feed as private; no media address of a feed with a login is
// shared; "Replace names" drops the whole path of a file, also with " - " and an apostrophe
void DataTest::privacy_privateAddressesAndLogPaths()
{
    QVERIFY(UrlMask::looksPrivate(QStringLiteral("https://api.example.com/feed/podcast/1/private/"
                                                 "0f8fad5b-d9cb-469f-a165-70867728950e.rss")));
    QVERIFY(UrlMask::looksPrivate(QStringLiteral("https://example.com/Private/feed.xml")));
    QVERIFY(!UrlMask::looksPrivate(QStringLiteral("https://example.com/privateer/feed.xml")));
    QVERIFY(!UrlMask::looksPrivate(QStringLiteral("https://example.com/show/0f8fad5b-d9cb-469f-a165-70867728950e/feed")));
    const Show show = addShow(QStringLiteral("Login"), 1);
    const int episode = int(show.episodes.at(0));
    QVERIFY(!m_core->shareLink(episode).isEmpty());      // the media address, no page given
    db()->setAuthUser(show.id, QStringLiteral("me"));
    QVERIFY(m_core->shareLink(episode).isEmpty());
    const char *const paths[] = { "/home/u/Music/Audiobooks/Kafka - Der Prozeß/01.mp3",
                                  "/home/u/Music/Audiobooks/Harry's Diary/01 Intro.mp3",
                                  "/run/media/u/CARD/Audiobooks/A - B's book/x.mp3" };
    for (const char *path : paths) {
        const QString line = LogScrub::scrub(QStringLiteral("Playback error: x (file://%1) at 12 s")
                                                 .arg(QString::fromUtf8(path)), QList<LogScrub::Name>());
        QVERIFY2(!line.contains(QStringLiteral("Kafka")) && !line.contains(QStringLiteral("Proze"))
                 && !line.contains(QStringLiteral("Diary")) && !line.contains(QStringLiteral("Intro"))
                 && !line.contains(QStringLiteral("book/")), qPrintable(line));
        QVERIFY2(line.endsWith(QStringLiteral(") at 12 s")), qPrintable(line));
    }
    // An error message behind the path stays
    const QString line = LogScrub::scrub(QStringLiteral("open /home/u/Music/a.mp3 - No such file"),
                                         QList<LogScrub::Name>());
    QVERIFY2(line.endsWith(QStringLiteral(" - No such file")), qPrintable(line));
    // " - " and an apostrophe in the file name itself
    for (const char *path : { "/home/u/Music/Kafka - Der Prozess.mp3", "/home/u/Music/Harry's Secret.mp3" }) {
        const QString file = LogScrub::scrub(QStringLiteral("open %1 failed").arg(QString::fromUtf8(path)),
                                             QList<LogScrub::Name>());
        QVERIFY2(!file.contains(QStringLiteral("Prozess")) && !file.contains(QStringLiteral("Secret"))
                 && file.endsWith(QStringLiteral(" failed")), qPrintable(file));
    }
    // A file below a folder of the user that has no episode (any more)
    db()->addPodcast(LocalFolders::toUrl(QStringLiteral("/home/u/Music/Hoerbuecher")), QStringLiteral("Books"));
    const QString anon = m_core->anonymizedLog(QStringLiteral(
            "cannot read /home/u/Music/Hoerbuecher/My Secret Show/ep 1.mp3 at 12 s")).value(QStringLiteral("text")).toString();
    QVERIFY2(!anon.isEmpty() && !anon.contains(QStringLiteral("Secret")), qPrintable(anon));
}

// (482) A folder's podcasts: "removing" stays on between them, counted, one message at the end
void DataTest::unsubscribeMany_oneSeries()
{
    QVariantList ids;
    for (int i = 0; i < 3; ++i) {
        ids.append(int(addShow(QStringLiteral("Series %1").arg(i), 2).id));
    }
    QSignalSpy messages(m_core.get(), &AppCore::message);
    QStringList states;
    connect(m_core.get(), &AppCore::removingChanged, m_core.get(), [this, &states]() {
        states << QStringLiteral("%1 %2/%3").arg(m_core->removing()).arg(m_core->removingNumber()).arg(m_core->removingCount());
    });
    m_core->unsubscribeMany(ids);
    QVERIFY(m_core->removing());
    QCOMPARE(m_core->removingCount(), 3);
    QTRY_VERIFY_WITH_TIMEOUT(!m_core->removing(), 10000);
    QCOMPARE(db()->podcasts().size(), 0);
    QCOMPARE(messages.size(), 1);
    QVERIFY(messages.first().first().toString().contains(QStringLiteral("3")));
    QVERIFY(states.contains(QStringLiteral("1 2/3")) && states.contains(QStringLiteral("1 3/3")));
    QCOMPARE(states.last(), QStringLiteral("0 0/0"));
    for (int i = 0; i + 2 < states.size(); ++i) {       // the last two are the end, in one turn
        QVERIFY2(states.at(i).startsWith(QLatin1Char('1')), qPrintable(states.join(QLatin1Char(' '))));
    }
}

// (480) The page "Unsubscribe?" counts the download of the episode in the player, too: it is
// closed there before anything is deleted
void DataTest::unsubscribe_countsTheEpisodeInThePlayer()
{
    const Show show = addShow(QStringLiteral("In Player"), 2);
    download(show.episodes.at(0), m_core->m_downloads->downloadDirectory(), QStringLiteral("p.mp3"));
    download(show.episodes.at(1), m_core->m_downloads->downloadDirectory(), QStringLiteral("q.mp3"));
    m_core->m_currentEpisode = int(show.episodes.at(0));
    QCOMPARE(m_core->deletableDownloads(int(show.id)).value(QStringLiteral("count")).toInt(), 1);
    QCOMPARE(m_core->deletableDownloads(int(show.id), true).value(QStringLiteral("count")).toInt(), 2);
    QCOMPARE(m_core->deletableDownloads(int(show.id), true).value(QStringLiteral("deleted")).toInt(), 2);
    m_core->m_currentEpisode = 0;
}

// (478) A file Sailcast did not write, or that was changed since, is never touched
void DataTest::transcripts_copiesOfOthersStay()
{
    const QString dir = joined(m_home, QStringLiteral("copies"));
    QVERIFY(QDir().mkpath(dir));
    const auto write = [](const QString &path, const QByteArray &data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
    };
    const auto read = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const QString source = joined(m_home, QStringLiteral("source.vtt"));
    const QString audio = dir + QStringLiteral("/Talk.mp3");
    const QString copy = dir + QStringLiteral("/Talk.vtt");
    const auto sha = [&]() { return QString::fromLatin1(FolderExtras::fileSha256Hex(source)); };
    const auto put = [&](const QString &file) { return int(TranscriptCopies::write(db(), file, source, sha(), QStringLiteral("vtt"))); };
    QVERIFY(write(source, "ours") && write(audio, "x") && write(copy, "mine"));
    QCOMPARE(put(audio), int(TranscriptCopies::Foreign));
    QCOMPARE(read(copy), QByteArray("mine"));
    QVERIFY(QFile::remove(audio));
    QCOMPARE(TranscriptCopies::sweep(db()), 0);
    QCOMPARE(read(copy), QByteArray("mine"));
    // The same content, but not written by Sailcast
    QVERIFY(write(audio, "x") && write(copy, "ours"));
    QCOMPARE(put(audio), int(TranscriptCopies::Foreign));
    QVERIFY(QFile::remove(audio));
    QCOMPARE(TranscriptCopies::sweep(db()), 0);
    QVERIFY(!TranscriptCopies::isLeftOver(db(), copy) && QFile::exists(copy));
    // Written, then changed by the user
    QVERIFY(QFile::remove(copy) && write(audio, "x"));
    QCOMPARE(put(audio), int(TranscriptCopies::Written));
    QCOMPARE(put(audio), int(TranscriptCopies::Present));
    QVERIFY(write(copy, "corrected") && write(source, "ours, new"));
    QCOMPARE(put(audio), int(TranscriptCopies::Foreign));
    QCOMPARE(read(copy), QByteArray("corrected"));
    QVERIFY(QFile::remove(audio));
    QCOMPARE(TranscriptCopies::sweep(db()), 0);
    QCOMPARE(read(copy), QByteArray("corrected"));
    // Two audio files with the same name: the first one has it
    QVERIFY(QFile::remove(copy) && write(audio, "x") && write(dir + QStringLiteral("/Talk.m4a"), "y"));
    QCOMPARE(put(audio), int(TranscriptCopies::Written));
    QCOMPARE(put(dir + QStringLiteral("/Talk.m4a")), int(TranscriptCopies::Foreign));
    // A link is not followed
    const QString target = joined(m_home, QStringLiteral("target.vtt"));
    QVERIFY(QFile::link(target, dir + QStringLiteral("/Other.vtt")) && write(dir + QStringLiteral("/Other.mp3"), "z"));
    QCOMPARE(put(dir + QStringLiteral("/Other.mp3")), int(TranscriptCopies::Foreign));
    QVERIFY(!QFile::exists(target));
    // The folder is away (memory card out): the record waits
    QVERIFY(QDir().rename(dir, dir + QStringLiteral("-out")));
    QCOMPARE(TranscriptCopies::sweep(db()), 0);
    QVERIFY(QDir().rename(dir + QStringLiteral("-out"), dir));
    QVERIFY(QFile::remove(audio));
    QCOMPARE(TranscriptCopies::sweep(db()), 1);
    QVERIFY(!QFile::exists(copy));
    // Never in a folder of the user
    LocalFolders::setRoots(QStringList() << dir);
    QVERIFY(write(audio, "x"));
    QCOMPARE(put(audio), int(TranscriptCopies::Failed));
    QVERIFY(!QFile::exists(copy));
    LocalFolders::setRoots(QStringList());
}

// First restored, then copied, even after a page has removed the entries
void DataTest::relink_filesCopiedLater()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    const QString plain = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("Any")), QStringLiteral("odd name.mp3"));
    const QString kept = download(s.episodes.at(1), joined(musicRoot(), QStringLiteral("Any")), QStringLiteral("kept.mp3"), true);
    m_core->setKeptByHand(s.episodes.at(1), true);
    const QString file = foreignBackup(true);
    QFile::remove(plain);
    QFile::remove(kept);
    QVERIFY(restored(file));
    m_core->m_downloads->reconcile(0, true);
    QVERIFY(!row(s.episodes.at(0)).downloaded);
    runRelink();
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("missing")).toInt(), 2);
    touch(plain);
    touch(kept);
    m_core->relinkAgain();
    runRelink();
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("missing")).toInt(), 0);
    QCOMPARE(row(s.episodes.at(0)).downloadPath, plain);
    QVERIFY(!m_core->isKept(row(s.episodes.at(0))));
    QVERIFY(m_core->isKept(row(s.episodes.at(1))));
}

// Kept in the backup, the file came to the app's own folder: kept again (never left to the clean-up)
void DataTest::relink_keptAtAnotherPlace()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const qint64 id = s.episodes.at(0);
    const QString name = FileNames::forEpisode(row(id));
    const QString kept = download(id, joined(musicRoot(), QStringLiteral("Any")), QStringLiteral("kept.mp3"), true);
    m_core->setKeptByHand(id, true);
    const QString file = foreignBackup(true);
    QFile::remove(kept);
    touch(joined(phoneDownloads(), QStringLiteral("Show/") + name));
    QVERIFY(restored(file));
    runRelink();
    QVERIFY(row(id).downloaded);
    QVERIFY(QFile::exists(row(id).downloadPath));
    QVERIFY(m_core->isKept(row(id)));
    QVERIFY(m_core->keptByHand().contains(id));
}

void DataTest::relink_noAutomaticDeletingBefore()
{
    db()->setSetting(QStringLiteral("cleanup.days"), QStringLiteral("0"));
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString path = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    db()->markPlayed(s.episodes.at(0));
    QVERIFY(restored(foreignBackup(true)));
    m_core->cleanupRightAfterListening();
    m_core->cleanupOnStart();
    QVERIFY(QFile::exists(path));
    runRelink();
    QVERIFY(QFile::exists(path));
    m_core->cleanupRightAfterListening();       // control: from now on as set
    QVERIFY(!QFile::exists(path));
}

void DataTest::relink_goesOnAfterRestart()
{
    db()->setSetting(QStringLiteral("cleanup.days"), QStringLiteral("0"));
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString path = download(s.episodes.at(0), joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("a.mp3"));
    db()->markPlayed(s.episodes.at(0));
    QVERIFY(restored(foreignBackup(true)));
    QVERIFY(m_core->relinkPending());
    newCore();                                  // closed in the middle
    QVERIFY(QFile::exists(path));               // cleanupOnStart waited
    QVERIFY(m_core->relinkPending());
    m_core->startRelink();                      // (the app: 8 s after the start)
    runRelink();
    QCOMPARE(m_core->restoreResult().value(QStringLiteral("found")).toInt(), 1);
}

void DataTest::relink_twiceIsTheSame()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
    download(s.episodes.at(1), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("b.mp3"), true);
    const QString file = foreignBackup(false);
    QVERIFY(restored(file));
    runRelink();
    const QHash<QString, qint64> first = db()->downloadPathOwners();
    const QVariantMap result = m_core->restoreResult();
    QCOMPARE(first.size(), 2);
    QVERIFY(restored(file));
    runRelink();
    QCOMPARE(db()->downloadPathOwners(), first);
    QCOMPARE(m_core->restoreResult(), result);
}

void DataTest::foreign_undo()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString path = download(s.episodes.at(0), joined(musicRoot(), QStringLiteral("S")), QStringLiteral("a.mp3"));
    const QString file = foreignBackup(true);
    addShow(QStringLiteral("Later"), 1);
    QVERIFY(restored(file));
    runRelink();
    QCOMPARE(db()->stats().podcasts, 1);
    QVERIFY(restored(m_core->backupDirectory() + QStringLiteral("/before-restore.db")));
    QVERIFY(!m_core->restoreResult().value(QStringLiteral("foreign")).toBool());
    runRelink();
    QCOMPARE(db()->stats().podcasts, 2);
    QCOMPARE(row(s.episodes.at(0)).downloadPath, path);
}

// The saved password "feed-<id>" belongs to the podcast that had the number before
void DataTest::foreign_passwordOfOtherPodcast()
{
    const Show a = addShow(QStringLiteral("A"), 1);
    const Show b = addShow(QStringLiteral("B"), 1);
    m_core->setFeedLogin(int(a.id), QStringLiteral("me"), QStringLiteral("secret-a"));
    m_core->setFeedLogin(int(b.id), QStringLiteral("me"), QStringLiteral("secret-b"));
    const QString ownData = joined(m_home, QStringLiteral("own.db"));
    QVERIFY(m_core->copyDatabaseTo(ownData));
    const QString file = foreignBackup(true);
    withRaw(file, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("UPDATE podcasts SET url = 'https://example.net/other.xml' WHERE id = %1").arg(a.id)));
    });
    QVERIFY(restored(file));
    QCOMPARE(m_core->feedsWithLogin(), QVariantList() << int(b.id));
    // the same backup again: still not A's password for the other feed
    QVERIFY(restored(file));
    QCOMPARE(m_core->feedsWithLogin(), QVariantList() << int(b.id));
    // back to the own data: both saved passwords are right
    QVERIFY(restored(ownData));
    QCOMPARE(m_core->feedsWithLogin().size(), 2);
    QVERIFY(restored(file));
    m_core->setFeedLogin(int(a.id), QStringLiteral("me"), QStringLiteral("new"));
    QCOMPARE(m_core->feedsWithLogin().size(), 2);
    // now the saved one is that of the other feed
    QVERIFY(restored(ownData));
    QCOMPARE(m_core->feedsWithLogin(), QVariantList() << int(b.id));
}

void DataTest::foreign_syncPasswordOfOtherAccount()
{
    addShow(QStringLiteral("Show"), 1);
    QVERIFY(m_core->setSyncAccount(QStringLiteral("nextcloud"), QStringLiteral("cloud.example.net"), QStringLiteral("other")));
    const QString file = foreignBackup(true);
    QVERIFY(m_core->setSyncAccount(QStringLiteral("nextcloud"), QStringLiteral("cloud.example.org"), QStringLiteral("me")));
    m_core->m_sync->setPassword(QStringLiteral("mine"));
    const QString own = joined(m_home, QStringLiteral("own.db"));
    QVERIFY(m_core->copyDatabaseTo(own));
    for (int i = 0; i < 2; ++i) {
        QVERIFY(restored(file));
        QVERIFY(m_core->syncPasswordStale());
        QVERIFY(m_core->m_sync->password().isEmpty());
    }
    QVERIFY(restored(own));
    QVERIFY(!m_core->syncPasswordStale());
    QVERIFY(restored(file));
    m_core->syncPasswordEntered();
    QVERIFY(!m_core->syncPasswordStale());
}

// Review 464: a backup from before 464 on the same phone, archive folder outside of home and not
// there at the moment: the files are protected afterwards
void DataTest::archiveReset_filesStayProtected()
{
    db()->setSetting(QStringLiteral("cleanup.days"), QStringLiteral("0"));
    const Show s = addShow(QStringLiteral("Show"), 1);
    const QString outside = joined(m_root, QStringLiteral("outside"));
    db()->setSetting(QStringLiteral("archive.dir"), outside);
    const QString path = download(s.episodes.at(0), joined(outside, QStringLiteral("Show")), QStringLiteral("a.mp3"), true);
    db()->markPlayed(s.episodes.at(0));
    const QString backup = joined(m_home, QStringLiteral("old.db"));
    QVERIFY(m_core->copyDatabaseTo(backup));
    withRaw(backup, false, [](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("DELETE FROM settings WHERE key LIKE 'backup.%'")));
    });
    QVERIFY(QDir().rename(outside, outside + QStringLiteral("-away")));
    QVERIFY(restored(backup));
    QVERIFY(QDir().rename(outside + QStringLiteral("-away"), outside));
    QCOMPARE(m_core->archiveRoot(), musicRoot());
    runRelink();
    QVERIFY(m_core->isKept(row(s.episodes.at(0))));
    m_core->cleanupRightAfterListening();
    QVERIFY(QFile::exists(path));
}

void DataTest::rekeep_downloadedAgain()
{
    db()->setSetting(QStringLiteral("cleanup.days"), QStringLiteral("0"));
    const Show s = addShow(QStringLiteral("Show"), 1);
    const qint64 id = s.episodes.at(0);
    const QString kept = download(id, joined(musicRoot(), QStringLiteral("Any")), QStringLiteral("kept.mp3"), true);
    m_core->setKeptByHand(id, true);
    db()->markPlayed(id);
    const QString file = foreignBackup(true);
    QFile::remove(kept);
    QVERIFY(restored(file));
    runRelink();
    QVERIFY(m_core->restoreResult().value(QStringLiteral("list")).toList().first().toMap().value(QStringLiteral("kept")).toBool());
    m_core->downloadRestoreMissing();
    m_core->cancelAllDownloads();       // (no network in the tests: the end of the download by hand)
    download(id, joined(phoneDownloads(), QStringLiteral("Show")), QStringLiteral("again.mp3"));
    emit m_core->m_downloads->downloaded(id, row(id).downloadPath);
    m_core->cleanupRightAfterListening();
    QVERIFY(row(id).downloaded);
    m_core->rekeepPending();
    QVERIFY(m_core->isKept(row(id)));
    QVERIFY(QFile::exists(row(id).downloadPath));
    QVERIFY(m_core->rekeepIds().isEmpty());
}

void DataTest::rekeep_inThePlayer()
{
    db()->setSetting(QStringLiteral("cleanup.days"), QStringLiteral("0"));
    const Show s = addShow(QStringLiteral("Show"), 1);
    const qint64 id = s.episodes.at(0);
    const QString kept = download(id, joined(musicRoot(), QStringLiteral("Any")), QStringLiteral("kept.mp3"), true);
    m_core->setKeptByHand(id, true);
    db()->markPlayed(id);
    const QString file = foreignBackup(true);
    QFile::remove(kept);
    const QString here = touch(joined(phoneDownloads(), QStringLiteral("Show/") + FileNames::forEpisode(row(id))));
    m_core->setCurrentEpisode(int(id));
    QVERIFY(restored(file));
    runRelink();
    QCOMPARE(m_core->m_currentEpisode, int(id));
    QCOMPARE(row(id).downloadPath, here);       // not moved under the player
    m_core->setCurrentEpisode(0);               // the clean-up runs right here
    QVERIFY(QFile::exists(here));
    m_core->rekeepPending();
    QVERIFY(m_core->isKept(row(id)));
    // "Stop keeping" is not undone by another look
    m_core->setKeptByHand(id, false);
    db()->setArchiveFile(id, QString());
    m_core->relinkAgain();
    runRelink();
    QVERIFY(!m_core->isKept(row(id)));
}

// (488) "Delete several" goes on in portions: what is in the player when its turn comes stays,
// the lists are told once, a second deletion waits, no restore meanwhile
void DataTest::delete_inPortions()
{
    const Show s = addShow(QStringLiteral("Show"), 5);
    QStringList files;
    for (int i = 0; i < 5; ++i) {
        files << download(s.episodes.at(i), phoneDownloads(), QStringLiteral("%1.mp3").arg(i));
    }
    QSignalSpy changed(m_core.get(), &AppCore::dataChanged);
    QSignalSpy single(m_core.get(), &AppCore::episodeChanged);
    m_core->m_bulkSliceMs = 0;      // one episode a portion
    QCOMPARE(m_core->deleteDownloads(QVariantList() << s.episodes.at(0) << s.episodes.at(1) << s.episodes.at(2)
                                     << s.episodes.at(3)), 1);
    QVERIFY(m_core->bulkBusy());
    QCOMPARE(m_core->bulkDone(), 1);
    QCOMPARE(m_core->bulkTotal(), 4);
    QVERIFY(!QFile::exists(files.at(0)));
    QVERIFY(QFile::exists(files.at(1)));
    QVERIFY(!m_core->restoreHindrance().isEmpty());
    m_core->deleteDownloads(QVariantList() << s.episodes.at(1) << s.episodes.at(4));     // waits
    m_core->setCurrentEpisode(int(s.episodes.at(2)));
    QCOMPARE(changed.count(), 0);
    QTRY_VERIFY(!m_core->bulkBusy());
    QVERIFY(!QFile::exists(files.at(1)));
    QVERIFY(QFile::exists(files.at(2)));
    QVERIFY(row(s.episodes.at(2)).downloaded);
    QVERIFY(!QFile::exists(files.at(3)));
    QVERIFY(!QFile::exists(files.at(4)));
    QVERIFY(!row(s.episodes.at(4)).downloaded);
    QCOMPARE(changed.count(), 2);       // once per deletion
    QCOMPARE(single.count(), 0);
}

// (490) The counts in the bar of a selection: what "Delete" and "Keep" take
void DataTest::several_whatDeleteAndKeepTake()
{
    const Show s = addShow(QStringLiteral("Counts"), 4);
    for (int i = 0; i < 3; ++i) {
        download(s.episodes.at(i), phoneDownloads(), QStringLiteral("%1.mp3").arg(i));
    }
    const int e0 = int(s.episodes.at(0));
    const int e1 = int(s.episodes.at(1));
    const int e2 = int(s.episodes.at(2));
    const QVariantList all = QVariantList() << e0 << e1 << e2 << int(s.episodes.at(3));
    QCOMPARE(m_core->deletableEpisodeIds(all), QVariantList() << e0 << e1 << e2);
    QCOMPARE(m_core->keepableEpisodeIds(all), QVariantList() << e0 << e1 << e2);

    // The episode in the player: not deleted, and not kept when its file would have to move
    m_core->setCurrentEpisode(e1);
    QCOMPARE(m_core->deletableEpisodeIds(all), QVariantList() << e0 << e2);
    QVERIFY(m_core->keepMovesFile(e1));
    QCOMPARE(m_core->keepableEpisodeIds(all), QVariantList() << e0 << e2);
    QCOMPARE(m_core->keepInfoFor(all, false).value(QStringLiteral("count")).toInt(), 2);

    // A kept one: neither
    m_core->keepEpisodes(QVariantList() << e2);
    QTRY_VERIFY(!m_core->bulkBusy());
    QCOMPARE(m_core->deletableEpisodeIds(all), QVariantList() << e0);
    QCOMPARE(m_core->keepableEpisodeIds(all), QVariantList() << e0);
}

void DataTest::delete_appClosedBetweenPortions()
{
    const Show s = addShow(QStringLiteral("Show"), 3);
    QStringList files;
    for (int i = 0; i < 3; ++i) {
        files << download(s.episodes.at(i), phoneDownloads(), QStringLiteral("%1.mp3").arg(i));
    }
    m_core->m_bulkSliceMs = 0;
    m_core->deleteDownloads(QVariantList() << s.episodes.at(0) << s.episodes.at(1) << s.episodes.at(2));
    newCore();
    QVERIFY(!m_core->bulkBusy());
    QVERIFY(!row(s.episodes.at(0)).downloaded);
    QVERIFY(row(s.episodes.at(1)).downloaded);
    QVERIFY(QFile::exists(files.at(1)));
    QVERIFY(QFile::exists(files.at(2)));
}

// (488) "Keep downloads automatically": what the download manager reports as finished
void DataTest::keepAuto_whenFinished()
{
    const Show on = addShow(QStringLiteral("On"), 2);
    const Show off = addShow(QStringLiteral("Off"), 1);
    db()->setSetting(QStringLiteral("podcast.%1.keepDownloads").arg(on.id), QStringLiteral("1"));
    // Downloaded before the switch: stays as it is
    download(on.episodes.at(1), phoneDownloads(), QStringLiteral("old.mp3"));
    const QString first = download(on.episodes.at(0), phoneDownloads(), QStringLiteral("a.mp3"));
    const QString other = download(off.episodes.at(0), phoneDownloads(), QStringLiteral("b.mp3"));
    emit m_core->m_downloads->downloaded(on.episodes.at(0), first);
    emit m_core->m_downloads->downloaded(off.episodes.at(0), other);
    QTRY_VERIFY(m_core->isKept(row(on.episodes.at(0))));
    QVERIFY(row(on.episodes.at(0)).downloadPath != first);      // moved, as with "Keep"
    QVERIFY(QFile::exists(row(on.episodes.at(0)).downloadPath));
    QVERIFY(m_core->rekeepIds().isEmpty());
    QVERIFY(!m_core->isKept(row(on.episodes.at(1))));
    QVERIFY(!m_core->isKept(row(off.episodes.at(0))));
    QVERIFY(QFile::exists(other));
    // "Stop keeping" for one episode stays
    m_core->stopKeeping(int(on.episodes.at(0)));
    m_core->rekeepPending();
    QVERIFY(!m_core->isKept(row(on.episodes.at(0))));
}

void DataTest::keepAuto_inThePlayer()
{
    const Show s = addShow(QStringLiteral("Show"), 2);
    db()->setSetting(QStringLiteral("podcast.%1.keepDownloads").arg(s.id), QStringLiteral("1"));
    const qint64 id = s.episodes.at(0);
    const QString file = download(id, phoneDownloads(), QStringLiteral("a.mp3"));
    m_core->setCurrentEpisode(int(id));
    emit m_core->m_downloads->downloaded(id, file);
    QTest::qWait(50);
    QCOMPARE(row(id).downloadPath, file);       // not moved under the player
    QVERIFY(m_core->staysOnDelete(row(id)));
    m_core->setCurrentEpisode(0);
    QTRY_VERIFY(m_core->isKept(row(id)));
    // Deleted on purpose while it waits: nothing is left to keep a later download
    const qint64 second = s.episodes.at(1);
    const QString waiting = download(second, phoneDownloads(), QStringLiteral("c.mp3"));
    m_core->setRekeep(second, true);
    m_core->deleteDownload(int(second));
    QVERIFY(!QFile::exists(waiting));
    QVERIFY(!m_core->rekeepIds().contains(second));
}

void DataTest::keepAuto_card()
{
    insertCard();
    const Show s = addShow(QStringLiteral("Card"), 1);
    db()->setSetting(QStringLiteral("podcast.%1.keepDownloads").arg(s.id), QStringLiteral("1"));
    const qint64 id = s.episodes.at(0);
    const QString file = download(id, joined(mediaRoot(), QStringLiteral("SDCARD/Podcasts/Card")), QStringLiteral("a.mp3"));
    emit m_core->m_downloads->downloaded(id, file);
    QTRY_VERIFY(m_core->isKept(row(id)));
    QCOMPARE(row(id).downloadPath, file);       // only marked
    QVERIFY(m_core->cardKept().contains(id));
}

// (488) A mark that waited for a move is looked at when the move ends
void DataTest::keepAuto_afterMove()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const qint64 id = s.episodes.at(0);
    download(id, phoneDownloads(), QStringLiteral("a.mp3"));
    m_core->setRekeep(id, true);
    m_core->onMoveFinished(MoveSummary());
    QTRY_VERIFY(m_core->isKept(row(id)));
    QVERIFY(m_core->rekeepIds().isEmpty());
}

// (488) "Keep" and "Stop keeping" leave no mark behind that would keep it again
void DataTest::keepAuto_markCleared()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const qint64 id = s.episodes.at(0);
    download(id, phoneDownloads(), QStringLiteral("a.mp3"));
    m_core->setRekeep(id, true);
    m_core->keepEpisode(int(id));
    QVERIFY(m_core->isKept(row(id)));
    QVERIFY(m_core->rekeepIds().isEmpty());
    m_core->setRekeep(id, true);
    m_core->stopKeeping(int(id));
    QVERIFY(m_core->rekeepIds().isEmpty());
    m_core->rekeepPending();
    QVERIFY(!m_core->isKept(row(id)));
}

// (488) The archive folder on another file system: nothing is copied, kept where it lies
void DataTest::keepAuto_otherFileSystem()
{
    QTemporaryDir other(QStringLiteral("/dev/shm/sailcast-test-XXXXXX"));
    struct stat here;
    struct stat there;
    if (!other.isValid() || ::stat(QFile::encodeName(m_home).constData(), &here) != 0
            || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0 || here.st_dev == there.st_dev) {
        QSKIP("no second file system");
    }
    db()->setSetting(QStringLiteral("archive.dir"), other.path());
    const Show s = addShow(QStringLiteral("Show"), 1);
    const qint64 id = s.episodes.at(0);
    db()->setSetting(QStringLiteral("podcast.%1.keepDownloads").arg(s.id), QStringLiteral("1"));
    const QString file = download(id, phoneDownloads(), QStringLiteral("a.mp3"));
    emit m_core->m_downloads->downloaded(id, file);
    QTRY_VERIFY(m_core->isKept(row(id)));
    QCOMPARE(row(id).downloadPath, file);
    QVERIFY(QFile::exists(file));
    QVERIFY(m_core->staysOnDelete(row(id)));
    m_core->deleteDownload(int(id));
    QVERIFY(QFile::exists(file));
    m_core->stopKeeping(int(id));
    QVERIFY(!m_core->isKept(row(id)));
}

void DataTest::rekeep_whileSearching()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    const qint64 id = s.episodes.at(0);
    const QString kept = download(id, joined(musicRoot(), QStringLiteral("Any")), QStringLiteral("kept.mp3"), true);
    m_core->setKeptByHand(id, true);
    db()->markPlayed(id);
    const QString file = foreignBackup(true);
    QFile::remove(kept);
    const QString here = touch(joined(phoneDownloads(), QStringLiteral("Show/") + FileNames::forEpisode(row(id))));
    QVERIFY(restored(file));
    m_core->relinkStep();                       // found, the mark comes at the end
    QVERIFY(row(id).downloaded && m_core->relinkPending());
    QCOMPARE(m_core->cleanupDownloads(0), 0);
    emit m_core->m_sync->podcastRemoving(s.id);         // removed on another device meanwhile
    QVERIFY(QFile::exists(here));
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

// --- (474) Transcripts by themselves, the task, search, quotes ---

namespace {

// n episodes "t<first>" ...; newest = the last one; path of the transcript: <guid>.vtt
int addTalks(Database *db, qint64 podcast, const std::function<QString(int)> &address, int first, int n, int daysAgo = 0)
{
    ParsedFeed feed;
    feed.title = QStringLiteral("Talk %1").arg(podcast);
    for (int i = first; i < first + n; ++i) {
        ParsedEpisode e;
        e.guid = QStringLiteral("t%1").arg(i);
        e.title = QStringLiteral("Talk %1").arg(i);
        e.url = QStringLiteral("https://e.org/%1/t%2.mp3").arg(podcast).arg(i);
        e.published = QDateTime::currentMSecsSinceEpoch() / 1000 - daysAgo * 86400 - (first + n - i) * 60;
        TranscriptOffer offer;
        offer.url = address(i);
        offer.type = QStringLiteral("text/vtt");
        e.transcripts << offer;
        feed.episodes << e;
    }
    return db->applyFeed(podcast, feed, QString(), QString());
}

struct FetchWorld
{
    bool wifi = true;
    bool online = true;
    bool room = true;
    bool busy = false;
    TranscriptFetcher::Surroundings around()
    {
        TranscriptFetcher::Surroundings s;
        s.wifi = [this]() { return wifi; };
        s.online = [this]() { return online; };
        s.room = [this]() { return room; };
        s.busy = [this]() { return busy; };
        s.leaving = [](qint64) { return false; };
        return s;
    }
};

} // namespace

void DataTest::transcripts_byItselfRules()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const auto address = [&](int i) { return server.address(QStringLiteral("t%1.vtt").arg(i)); };
    const qint64 podcast = db()->addPodcast(QStringLiteral("https://e.org/rules.xml"));
    QCOMPARE(addTalks(db(), podcast, address, 0, 6), 6);
    const auto id = [&](int i) { return db()->findEpisodeByGuid(podcast, QStringLiteral("t%1").arg(i)); };
    const auto stored = [&](int i) { return m_core->transcriptInfo(int(id(i))).value(QStringLiteral("stored")).toBool(); };
    TranscriptFetcher *fetcher = m_core->m_transcriptFetcher;
    QSignalSpy failed(m_core.get(), SIGNAL(transcriptFailed(int,QString)));
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));

    // Default: with downloads
    QCOMPARE(m_core->transcriptRule(), QStringLiteral("downloads"));
    emit m_core->m_downloads->downloaded(id(0), QString());
    QTRY_VERIFY(stored(0));
    QVERIFY(!stored(1));
    // Never for this podcast, then as for all again
    m_core->setTranscriptRule(int(podcast), QStringLiteral("never"));
    fetcher->downloaded(id(1));
    QTest::qWait(100);
    QVERIFY(!stored(1));
    m_core->setTranscriptRule(int(podcast), QString());
    // Deleted by hand: does not come back, and the task leaves it out, too
    m_core->removeTranscript(int(id(0)));
    QCOMPARE(db()->transcriptMark(id(0)), Database::TranscriptRemoved);
    fetcher->downloaded(id(0));
    QTest::qWait(100);
    QVERIFY(!stored(0));
    QVariantMap missing = m_core->missingTranscripts(int(podcast), 0);
    QCOMPARE(missing.value(QStringLiteral("count")).toInt(), 5);
    QCOMPARE(missing.value(QStringLiteral("removed")).toInt(), 1);
    QCOMPARE(missing.value(QStringLiteral("bytes")).toDouble(), -1.0);
    // By hand it does, and the mark is gone
    m_core->loadTranscript(int(id(0)));
    QTRY_VERIFY(stored(0));
    QCOMPARE(db()->transcriptMark(id(0)), Database::NoTranscriptMark);
    QCOMPARE(m_core->missingTranscripts(0, 0).value(QStringLiteral("bytes")).toDouble(), -1.0);     // one says nothing
    // A stored one is not asked for again
    const int requests = server.requests.size();
    fetcher->downloaded(id(0));
    QTest::qWait(100);
    QCOMPARE(server.requests.size(), requests);
    // A failure says nothing and is no failure of the download
    server.answer = [](const QByteArray &) { return http("404 Not Found", ""); };
    fetcher->downloaded(id(2));
    QTRY_COMPARE(db()->transcriptMark(id(2)), Database::TranscriptNotThere);
    QCOMPARE(failed.size(), 0);
    QCOMPARE(messages.size(), 0);
    // An ended podcast: nothing by itself
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    withRaw(m_core->databasePath(), false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("UPDATE podcasts SET archived = 1")));
    });
    fetcher->downloaded(id(3));
    QTest::qWait(100);
    QVERIFY(!stored(3));
    // Someone opens the page while it loads by itself: now the failure is told
    withRaw(m_core->databasePath(), false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("UPDATE podcasts SET archived = 0")));
    });
    server.answer = [](const QByteArray &) { return http("404 Not Found", ""); };
    fetcher->downloaded(id(4));
    m_core->loadTranscript(int(id(4)));
    QTRY_COMPARE(failed.size(), 1);
    // Canceled there: it does not begin again by itself
    fetcher->downloaded(id(5));
    m_core->cancelTranscript(int(id(5)));
    QCOMPARE(db()->transcriptMark(id(5)), Database::TranscriptCleared);
    QVERIFY(fetcher->m_active.isEmpty());

    // All loaded ones at once: not again by themselves, but the task gets them
    const QString index = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/transcript-search/")
            + TranscriptStore::key(db()->podcast(podcast).url, db()->episode(id(0)).guid) + QStringLiteral(".idx");
    QVERIFY(QFile::exists(index));
    m_core->removeLoadedTranscripts();
    QVERIFY(!stored(0));
    QVERIFY(!QFile::exists(index));     // its space is free at once, not only after the next search
    QCOMPARE(db()->transcriptMark(id(0)), Database::TranscriptCleared);
    QCOMPARE(m_core->missingTranscripts(int(podcast), 0).value(QStringLiteral("removed")).toInt(), 0);
}

void DataTest::transcripts_newEpisodes()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const auto address = [&](int i) { return server.address(QStringLiteral("t%1.vtt").arg(i)); };
    FetchWorld world;
    TranscriptManager *manager = m_core->transcripts();
    TranscriptFetcher fetcher(db(), manager, world.around());
    const qint64 a = db()->addPodcast(QStringLiteral("https://e.org/a.xml"));
    const qint64 b = db()->addPodcast(QStringLiteral("https://e.org/b.xml"));
    addTalks(db(), a, address, 0, 3);
    addTalks(db(), b, address, 0, 3);
    const auto count = [&]() { return manager->loadedCount(); };
    const auto idle = [&]() { return fetcher.m_active.isEmpty() && fetcher.m_waiting.isEmpty(); };
    fetcher.setRule(0, QStringLiteral("all"));
    fetcher.lookForNew();
    QVERIFY(idle());                // what was there before is not new
    addTalks(db(), a, address, 3, 2);
    // No Wi-Fi: later
    world.wifi = false;
    fetcher.lookForNew();
    QVERIFY(idle());
    world.wifi = true;
    fetcher.lookForNew();
    QCOMPARE(fetcher.m_active.size(), 1);       // one after the other
    QTRY_VERIFY(idle());
    QCOMPARE(count(), 2);
    QVERIFY(manager->store().entry(QStringLiteral("https://e.org/a.xml"), QStringLiteral("t4")).byItself);
    // The first update of a new subscription brings none
    const qint64 c = db()->addPodcast(QStringLiteral("https://e.org/c.xml"));
    addTalks(db(), c, address, 0, 4);
    fetcher.firstUpdate(c);
    fetcher.lookForNew();
    QVERIFY(idle());
    addTalks(db(), c, address, 4, 1);
    fetcher.lookForNew();
    QTRY_VERIFY(idle());
    QCOMPARE(count(), 3);
    // Old episodes with new ids are not new ones
    addTalks(db(), a, address, 50, 5, 400);
    fetcher.lookForNew();
    QVERIFY(idle());
    // One podcast off; one that was listened to elsewhere
    fetcher.setRule(b, QStringLiteral("downloads"));
    addTalks(db(), b, address, 3, 1);
    addTalks(db(), a, address, 60, 1);
    QVERIFY(db()->markPlayed(db()->findEpisodeByGuid(a, QStringLiteral("t60"))));
    fetcher.lookForNew();
    QVERIFY(idle());
    // Only one podcast on: from then on
    fetcher.setRule(0, QStringLiteral("never"));
    fetcher.setRule(b, QStringLiteral("all"));
    fetcher.lookForNew();
    QVERIFY(idle());
    addTalks(db(), a, address, 70, 1);
    addTalks(db(), b, address, 70, 1);
    fetcher.lookForNew();
    QTRY_VERIFY(idle());
    QCOMPARE(count(), 4);
    QVERIFY(manager->isStored(QStringLiteral("https://e.org/b.xml"), QStringLiteral("t70")));
    // (review) Ids of deleted episodes are given out again: the time tells what is new
    fetcher.setRule(b, QStringLiteral("all"));
    db()->setSetting(QStringLiteral("podcast.%1.transcriptsSince").arg(b), QStringLiteral("99999 %1")
                     .arg(QDateTime::currentMSecsSinceEpoch() / 1000 - 100));
    addTalks(db(), b, address, 75, 1);
    fetcher.lookForNew();
    QTRY_VERIFY(idle());
    QVERIFY(manager->isStored(QStringLiteral("https://e.org/b.xml"), QStringLiteral("t75")));
    // (review) Back to "as for all podcasts", where "all" is on for long: only from now on
    fetcher.setRule(b, QStringLiteral("never"));
    fetcher.setRule(0, QStringLiteral("all"));
    db()->setSetting(QStringLiteral("transcripts.since"), QStringLiteral("0 5"));
    addTalks(db(), b, address, 76, 1);
    fetcher.setRule(a, QStringLiteral("never"));
    fetcher.setRule(c, QStringLiteral("never"));
    fetcher.setRule(b, QString());
    fetcher.lookForNew();
    QVERIFY(idle());
    fetcher.setRule(0, QStringLiteral("never"));
    fetcher.setRule(b, QStringLiteral("all"));
    // Switched off while some wait
    addTalks(db(), b, address, 80, 5);
    fetcher.lookForNew();
    fetcher.setRule(b, QStringLiteral("never"));
    QVERIFY(fetcher.m_waiting.isEmpty());
    QTRY_VERIFY(idle());
}

void DataTest::transcripts_failuresAndExpiry()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("503 Busy", ""); };
    const auto address = [&](int i) { return server.address(QStringLiteral("t%1.vtt").arg(i)); };
    FetchWorld world;
    TranscriptManager *manager = m_core->transcripts();
    TranscriptFetcher fetcher(db(), manager, world.around());
    fetcher.setRule(0, QStringLiteral("all"));
    const QString feed = QStringLiteral("https://e.org/a.xml");
    const qint64 a = db()->addPodcast(feed);
    addTalks(db(), a, address, 0, 1);
    const auto idle = [&]() { return fetcher.m_active.isEmpty() && fetcher.m_waiting.isEmpty(); };
    const qint64 id = db()->findEpisodeByGuid(a, QStringLiteral("t0"));
    const auto age = [&](int seconds) {
        withRaw(m_core->databasePath(), false, [&](QSqlDatabase &raw) {
            QSqlQuery q(raw);
            QVERIFY(q.exec(QStringLiteral("UPDATE transcript_marks SET at = at - %1").arg(seconds)));
        });
    };
    // Not again at once, and not for ever
    for (int i = 1; i <= TranscriptFetcher::MaxTries; ++i) {
        fetcher.lookForNew();
        QTRY_VERIFY(idle());
        QCOMPARE(server.requests.size(), i);
        fetcher.lookForNew();
        QVERIFY(idle());
        QCOMPARE(server.requests.size(), i);
        age(TranscriptFetcher::RetrySeconds);
    }
    fetcher.lookForNew();
    QVERIFY(idle());
    QCOMPARE(server.requests.size(), int(TranscriptFetcher::MaxTries));
    // The task still tries it: the server only did not answer
    QCOMPARE(fetcher.missing(0, 0).list.size(), 1);
    db()->setTranscriptMark(id, Database::TranscriptNotThere);
    QCOMPARE(fetcher.missing(0, 0).list.size(), 0);
    QCOMPARE(fetcher.missing(0, 0).notThere, 1);
    age(TranscriptFetcher::NotThereSeconds);
    QCOMPARE(fetcher.missing(0, 0).list.size(), 1);

    // (review) With its download: tried again, too, and only when the rule allows it
    fetcher.setRule(0, QStringLiteral("downloads"));
    db()->setTranscriptMark(id, Database::NoTranscriptMark);
    db()->setDownloaded(id, QStringLiteral("/x/t0.mp3"));
    fetcher.lookForNew();
    QVERIFY(idle());                // never tried: the download was before
    int asked = server.requests.size();
    fetcher.downloaded(id);
    QTRY_VERIFY(idle());
    QCOMPARE(db()->transcriptMark(id), Database::TranscriptNotNow);
    age(TranscriptFetcher::RetrySeconds);
    fetcher.lookForNew();
    QTRY_VERIFY(idle());
    QCOMPARE(server.requests.size(), asked + 2);
    age(TranscriptFetcher::RetrySeconds);
    fetcher.setRule(0, QStringLiteral("never"));
    fetcher.lookForNew();
    QVERIFY(idle());
    db()->clearDownload(id);
    fetcher.setRule(0, QStringLiteral("all"));
    db()->setSetting(QStringLiteral("transcripts.since"), QStringLiteral("0 5"));

    // The clean-up: not used and 90 days old
    db()->setTranscriptMark(id, Database::NoTranscriptMark);
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    addTalks(db(), a, address, 1, 6);
    fetcher.lookForNew();
    QTRY_VERIFY(idle());
    QCOMPARE(manager->loadedCount(), 7);
    const auto ep = [&](int i) { return db()->findEpisodeByGuid(a, QStringLiteral("t%1").arg(i)); };
    const auto there = [&](int i) { return manager->isStored(feed, QStringLiteral("t%1").arg(i)); };
    db()->setFavorite(ep(1), true);
    db()->addBookmark(ep(2), 5);
    db()->setDownloaded(ep(3), QStringLiteral("/x/y.mp3"));
    db()->recordPlayback(ep(4), 0, 30, 600);
    manager->load(ep(5));       // by hand: "Load again"
    QTRY_VERIFY(!manager->isLoading(ep(5)));
    const qint64 now = QDateTime::currentMSecsSinceEpoch() / 1000;
    QCOMPARE(manager->expire(now - 1000), 0);
    QCOMPARE(manager->expire(now + 10), 2);     // t0 and t6
    QVERIFY(!there(0) && there(1) && there(2) && there(3) && there(4) && there(5) && !there(6));
    fetcher.lookForNew();
    QVERIFY(idle());                            // it does not come back
    QCOMPARE(fetcher.missing(a, 0).list.size(), 2);     // but the task gets it
}

void DataTest::transcripts_task()
{
    SmallServer server;
    server.answer = [](const QByteArray &request) {
        return request.startsWith("GET /t2.vtt") ? http("404 Not Found", "") : http("200 OK", SmallVtt);
    };
    const auto address = [&](int i) { return server.address(QStringLiteral("t%1.vtt").arg(i)); };
    FetchWorld world;
    TranscriptManager *manager = m_core->transcripts();
    TranscriptFetcher fetcher(db(), manager, world.around());
    QSignalSpy ended(&fetcher, SIGNAL(taskEnded()));
    const QString feed = QStringLiteral("https://e.org/a.xml");
    const qint64 a = db()->addPodcast(feed);
    const qint64 b = db()->addPodcast(QStringLiteral("https://e.org/b.xml"));
    addTalks(db(), a, address, 0, 30);
    addTalks(db(), b, address, 100, 5);
    // The last 10 of each podcast; an own one is left out
    TranscriptStore::Entry own;
    own.feedUrl = feed;
    own.guid = QStringLiteral("t29");
    own.source = TranscriptStore::Manual;
    own.format = Transcript::Vtt;
    QVERIFY(manager->store().save(own, "WEBVTT\n\n00:01.000 --> 00:02.000\nMine.\n"));
    QCOMPARE(fetcher.missing(0, 10).list.size(), 14);
    QCOMPARE(fetcher.missing(a, 10).list.size(), 9);
    QCOMPARE(fetcher.missing(a, 0).list.size(), 29);
    // No Wi-Fi and not allowed: ends at once
    world.wifi = false;
    QVERIFY(fetcher.startTask(b, 0, false));
    QCOMPARE(ended.size(), 1);
    QCOMPARE(fetcher.task().end, TranscriptFetcher::NoWifi);
    QVERIFY(fetcher.startTask(b, 0, true));
    QVERIFY(!fetcher.startTask(a, 0, true));        // one at a time
    QTRY_COMPARE(ended.size(), 2);
    QCOMPARE(fetcher.task().end, TranscriptFetcher::Finished);
    QCOMPARE(fetcher.task().loaded, 5);
    QVERIFY(!fetcher.startTask(b, 0, true));        // nothing left
    world.wifi = true;
    // Stopped in the middle, goes on with what is missing
    QVERIFY(fetcher.startTask(a, 0, false));
    QTRY_VERIFY(fetcher.task().loaded >= 3);
    fetcher.stopTask();
    QCOMPARE(fetcher.task().end, TranscriptFetcher::Stopped);
    const int loaded = manager->loadedCount() - 5;
    QVERIFY(loaded >= 3 && loaded < 28);
    QVERIFY(fetcher.m_active.isEmpty());
    QTest::qWait(100);
    QCOMPARE(manager->loadedCount() - 5, loaded);       // nothing arrives any more
    QVERIFY(fetcher.startTask(a, 0, false));
    QCOMPARE(fetcher.task().total, 29 - loaded);
    QTRY_VERIFY(!fetcher.task().running);
    QCOMPARE(fetcher.task().loaded, 28 - loaded);
    QCOMPARE(fetcher.task().notAvailable, 1);
    QCOMPARE(fetcher.missing(a, 0).list.size(), 0);
    QCOMPARE(fetcher.missing(a, 0).notThere, 1);
    QCOMPARE(manager->store().data(feed, QStringLiteral("t29")).contains("Mine"), true);
    QVERIFY(!manager->store().entry(feed, QStringLiteral("t5")).byItself);
    // No space
    addTalks(db(), a, address, 200, 2);
    world.room = false;
    QVERIFY(fetcher.startTask(a, 0, false));
    QCOMPARE(fetcher.task().end, TranscriptFetcher::NoSpace);
    // Before a restore everything ends
    world.room = true;
    QVERIFY(fetcher.startTask(a, 0, false));
    fetcher.stopAll();
    QVERIFY(fetcher.m_active.isEmpty() && !fetcher.task().running);
    world.busy = true;
    QVERIFY(!fetcher.startTask(a, 0, false));
}

void DataTest::transcripts_taskServers()
{
    // Three made-up servers on this computer; how many requests each has open at a time
    SmallServer good;
    SmallServer bad;
    good.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    bad.answer = [](const QByteArray &) { return http("500 Oops", ""); };
    FetchWorld world;
    TranscriptManager *manager = m_core->transcripts();
    TranscriptFetcher fetcher(db(), manager, world.around());
    const qint64 a = db()->addPodcast(QStringLiteral("https://e.org/a.xml"));
    const qint64 b = db()->addPodcast(QStringLiteral("https://e.org/b.xml"));
    const QString otherName = QStringLiteral("http://localhost:%1/x%2.vtt");
    addTalks(db(), a, [&](int i) { return good.address(QStringLiteral("t%1.vtt").arg(i)); }, 0, 8);
    addTalks(db(), b, [&](int i) { return otherName.arg(bad.serverPort()).arg(i); }, 0, 20);
    int most = 0;
    connect(&fetcher, &TranscriptFetcher::taskChanged, &fetcher, [&]() {
        QHash<QString, int> hosts;
        foreach (const TranscriptFetcher::Wanted &w, fetcher.m_active) {
            most = qMax(most, ++hosts[w.host]);
        }
    });
    QVERIFY(fetcher.startTask(0, 0, false));
    QCOMPARE(fetcher.m_active.size(), 2);
    QTRY_VERIFY(!fetcher.task().running);
    QCOMPARE(most, 1);
    // The server that only fails is left alone after three errors
    QCOMPARE(bad.requests.size(), int(TranscriptFetcher::MaxServerErrors));
    QCOMPARE(fetcher.task().loaded, 8);
    QCOMPARE(fetcher.task().notAvailable, 20);
    QCOMPARE(fetcher.task().done, 28);
    QCOMPARE(fetcher.missing(0, 0).list.size(), 20);
    // The connection goes: the task ends and the rest is still missing
    bad.close();
    world.online = false;
    QVERIFY(fetcher.startTask(0, 0, false));
    QTRY_VERIFY(!fetcher.task().running);
    QCOMPARE(fetcher.task().end, TranscriptFetcher::NoConnection);
    QCOMPARE(fetcher.missing(0, 0).list.size(), 20);
}

void DataTest::transcripts_listAfterCrash()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const QString feed = QStringLiteral("https://e.org/a.xml");
    const qint64 a = db()->addPodcast(feed);
    addTalks(db(), a, [&](int i) { return server.address(QStringLiteral("t%1.vtt").arg(i)); }, 0, 5);
    TranscriptManager *manager = m_core->transcripts();
    QVERIFY(m_core->startTranscriptTask(0, 0, false));
    QTRY_VERIFY(!m_core->transcriptTask().value(QStringLiteral("running")).toBool());
    QCOMPARE(manager->loadedCount(), 5);
    addTalks(db(), a, [&](int i) { return server.address(QStringLiteral("t%1.vtt").arg(i)); }, 5, 2);
    QCOMPARE(m_core->missingTranscripts(0, 0).value(QStringLiteral("bytes")).toDouble(), 2.0 * qstrlen(SmallVtt));
    const QString folder = manager->store().folder();
    QVERIFY(!QFile::exists(folder + QStringLiteral("/manifest.json")));     // written later
    QFile half(folder + QLatin1Char('/') + QString(64, QLatin1Char('a')) + QStringLiteral(".new"));
    QVERIFY(half.open(QIODevice::WriteOnly));
    half.close();
    // The app ended here: the next start finds the files by their names
    TranscriptManager next(db(), folder, TranscriptManager::PasswordOf());
    QCOMPARE(next.loadedCount(), 5);
    QCOMPARE(next.searchCount(), 5);
    QVERIFY(QFile::exists(folder + QStringLiteral("/manifest.json")));
    QVERIFY(!half.exists());
    QVERIFY(QDir(folder).entryList(QStringList(QStringLiteral("*.new")), QDir::Files).isEmpty());
}

void DataTest::transcripts_searchInApp()
{
    SmallServer server;
    server.answer = [](const QByteArray &) { return http("200 OK", SmallVtt); };
    const QString feed = QStringLiteral("https://e.org/talk.xml");
    const int id = int(addTalk(db(), feed, server.address(QStringLiteral("1.vtt"))));
    QCOMPARE(m_core->transcriptCount(), 0);
    m_core->loadTranscript(id);
    QTRY_COMPARE(m_core->transcriptCount(), 1);
    // The file for the search was made while it was stored
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/transcript-search");
    QCOMPARE(QDir(cache).entryList(QDir::Files).size(), 1);
    const QDateTime made = QFileInfo(QDir(cache).entryInfoList(QDir::Files).first()).lastModified();
    QTest::qWait(30);
    QSignalSpy found(m_core.get(), SIGNAL(transcriptsFound(int,QVariantMap)));
    const int number = m_core->searchTranscripts(QStringLiteral("hello"));
    QTRY_COMPARE(found.size(), 1);
    QCOMPARE(found.first().at(0).toInt(), number);
    QCOMPARE(QFileInfo(QDir(cache).entryInfoList(QDir::Files).first()).lastModified(), made);
    const QVariantMap result = found.first().at(1).toMap();
    QCOMPARE(result.value(QStringLiteral("searched")).toInt(), 1);
    const QVariantMap episode = result.value(QStringLiteral("episodes")).toList().value(0).toMap();
    QCOMPARE(episode.value(QStringLiteral("episodeId")).toInt(), id);
    QCOMPARE(episode.value(QStringLiteral("count")).toInt(), 2);
    const QVariantMap piece = episode.value(QStringLiteral("passages")).toList().value(1).toMap();
    QCOMPARE(piece.value(QStringLiteral("seconds")).toInt(), 70);
    // The row is the one of the page
    TranscriptModel model;
    model.setEpisodeId(id);
    QTRY_COMPARE(model.count(), 3);
    model.setSearch(QStringLiteral("HELLO"));
    QCOMPARE(model.matchCount(), 2);
    QCOMPARE(model.matchRow(1), piece.value(QStringLiteral("row")).toInt());
    m_core->removeTranscript(id);
    QCOMPARE(m_core->transcriptCount(), 0);
}

void DataTest::savedText_quotes()
{
    const QString feed = QStringLiteral("https://e.org/talk.xml");
    const int id = int(addTalk(db(), feed, QStringLiteral("https://e.org/1.vtt")));
    withRaw(m_core->databasePath(), false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET link = 'https://e.org/t0'")));
    });
    TranscriptStore::Entry e;
    e.feedUrl = feed;
    e.guid = QStringLiteral("t0");
    e.format = Transcript::Vtt;
    QVERIFY(m_core->transcripts()->store().save(e, "WEBVTT\n\n00:01.700 --> 00:04.000\n<v Anna># Hello & welcome.\n\n"
                                                   "00:05.000 --> 00:08.000\n<v Ben>Good to be here.\n\n"
                                                   "01:10.000 --> 01:14.000\n<v Ben>Hello again, Anna.\n"));
    m_core->addBookmark(id, 1);                             // 0.7 s before its paragraph
    const int second = m_core->addBookmark(id, 6);
    m_core->editBookmark(second, QStringLiteral("Here"), QStringLiteral("Ben: Good to be here."));      // holds it
    const int third = m_core->addBookmark(id, 71);
    m_core->editBookmark(third, QString(), QStringLiteral("> my own words\n<!-- sailcast:quote -->"));
    m_core->addBookmark(id, 73);                            // the same paragraph
    m_core->addBookmark(id, 900);                           // long after the end

    const auto text = [&](bool ids, bool quotes) {
        return m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), ids, quotes);
    };
    const QString full = text(true, true);
    QCOMPARE(full.count(QStringLiteral("\n  <!-- sailcast:quote -->\n")), 2);
    QVERIFY2(full.contains(QStringLiteral("- 0:00:01\n  <!-- sailcast:quote -->\n  > \\# Hello & welcome.\n  >\n"
                                          "  > \u2014 Anna \u00b7 0:00:01 \u00b7 https://e.org/t0\n")), qPrintable(full));
    QCOMPARE(full.count(QStringLiteral("Good to be here.")), 1);
    QCOMPARE(full.count(QStringLiteral("Hello again")), 1);
    QVERIFY(!text(true, false).contains(QStringLiteral("welcome")));
    const QString read = text(false, true);
    QVERIFY(!read.contains(QStringLiteral("\n  <!--")));
    QVERIFY(read.contains(QStringLiteral("sailcast:quote -->\n\n  > Hello again, Anna.\n")));    // apart from the note

    // (review) The paragraphs read by the worker give the same text
    QSignalSpy quotesRead(m_core.get(), SIGNAL(savedQuotesRead()));
    m_core->readSavedQuotes();
    QTRY_COMPARE(quotesRead.size(), 1);
    QCOMPARE(m_core->m_quotes.value(id)->blocks.size(), 3);
    QCOMPARE(text(true, true), full);
    m_core->m_quotes.clear();

    // Read back: the same as without the quotes
    SavedText::Doc with;
    SavedText::Doc without;
    SavedText::ParseStats stats;
    QVERIFY(SavedText::parse(full, &with, &stats));
    QCOMPARE(stats.notRead, 0);
    QVERIFY(SavedText::parse(text(true, false), &without, &stats));
    const QList<SavedText::Bookmark> marks = with.folders.first().episodes.first().bookmarks;
    const QList<SavedText::Bookmark> plain = without.folders.first().episodes.first().bookmarks;
    QCOMPARE(marks.size(), 5);
    for (int i = 0; i < marks.size(); ++i) {
        QCOMPARE(marks.at(i).note, plain.at(i).note);
    }
    QCOMPARE(marks.at(0).note, QString());
    // A note written by hand after the quote counts
    QString edited = full;
    edited.replace(QStringLiteral("https://e.org/t0\n- 0:00:06"), QStringLiteral("https://e.org/t0\n\n  > added\n- 0:00:06"));
    QVERIFY(edited != full);
    QVERIFY(SavedText::parse(edited, &with, &stats));
    QCOMPARE(with.folders.first().episodes.first().bookmarks.first().note, QStringLiteral("added"));

    QVERIFY(SavedText::noteHolds(QStringLiteral("Ben: good to  be HERE."), QStringLiteral("Good to be here.")));
    QVERIFY(SavedText::noteHolds(QStringLiteral("One. A long paragraph that was \u2026"),
                                 QStringLiteral("A long paragraph that was cut in the middle of it.")));
    QVERIFY(!SavedText::noteHolds(QString(), QStringLiteral("Good to be here.")));
    QVERIFY(!SavedText::noteHolds(QStringLiteral("Other words \u2026"), QStringLiteral("Good to be here.")));
}

// (479) With fonts for the picture of the overview, but without a screen
int main(int argc, char *argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    DataTest test;
    return QTest::qExec(&test, argc, argv);
}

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

// (445) The hearts of the page "Saved"
void DataTest::favorites_setListCountAndCascade()
{
    const Show a = addShow(QStringLiteral("Heart Show"), 3);
    QCOMPARE(m_core->favoriteCount(), 0);
    QVERIFY(!m_core->isFavorite(int(a.episodes.at(0))));
    // No such episode: no heart (and no error that breaks the next call)
    QVERIFY(!db()->setFavorite(999999, true));
    QCOMPARE(m_core->favoriteCount(), 0);
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    QVERIFY(!db()->setFavorite(a.episodes.at(0), true));       // already: nothing changes
    m_core->setFavorite(int(a.episodes.at(2)), true);
    QCOMPARE(m_core->favoriteCount(), 2);
    QVERIFY(m_core->isFavorite(int(a.episodes.at(2))));
    QVERIFY(m_core->episodeStatus(int(a.episodes.at(2))).value(QStringLiteral("favorite")).toBool());
    QVERIFY(!m_core->episodeStatus(int(a.episodes.at(1))).value(QStringLiteral("favorite")).toBool());
    // The list: the list of the page, the latest mark first (same second: the higher id)
    const QList<EpisodeRow> list = db()->episodes(-1, -1, Database::Favorites);
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).id, a.episodes.at(2));
    QVERIFY(list.at(0).favorite && list.at(1).favorite);
    QCOMPARE(m_core->favoriteCountOf(int(a.id)), 2);
    QCOMPARE(m_core->favoriteCountOf(int(a.id) + 1000), 0);
    // Playlist: only the ones not in it yet
    QCOMPARE(m_core->favoritesNotQueued(), 2);
    m_core->queueAdd(int(a.episodes.at(0)), false);
    QCOMPARE(m_core->favoritesNotQueued(), 1);
    // Taken away
    m_core->setFavorite(int(a.episodes.at(0)), false);
    QCOMPARE(m_core->favoriteCount(), 1);
    // The heart goes with the episode (unsubscribe)
    QVERIFY(db()->removePodcast(a.id));
    QCOMPARE(m_core->favoriteCount(), 0);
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
    QVERIFY2(text.startsWith(QStringLiteral("I marked this spot:\n\nEpisode 1\nfrom Bookmark Show\n")), qPrintable(text));
    const QString date = QLocale().toString(QDateTime::fromMSecsSinceEpoch(db()->episode(a.episodes.first()).published * 1000).date(),
                                               QStringLiteral("d MMM yyyy"));
    QVERIFY2(text.contains(QStringLiteral("\nfrom Bookmark Show\n") + date + QStringLiteral("\n\n0:23:15\ngood point\n\n")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("\n\nEpisode:\nhttps://")) && text.contains(QStringLiteral(".mp3#t=0:23:15\n\nPodcast:\n")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("Podcast:\n") + db()->podcast(a.id).url + QStringLiteral("\n\n– – – – –")), qPrintable(text));     // (471) no web page: the feed
    QVERIFY(one.value(QStringLiteral("subject")).toString().contains(QStringLiteral("0:23:15")));
    const QString all = m_core->episodeBookmarksShareText(int(a.episodes.first())).value(QStringLiteral("text")).toString();
    QVERIFY2(all.startsWith(QStringLiteral("I marked these spots:\n\nEpisode 1\nfrom Bookmark Show\n") + date
                            + QStringLiteral("\n\n0:04:10 – Intro\n\n0:23:15\ngood point\n\n")), qPrintable(all));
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
    // (479) Without the closing line, which has the address of Sailcast
    const auto withoutFooter = [](const QString &shared) { return shared.section(QStringLiteral("\n\n– – – – –"), 0, 0); };
    const QString secretText = withoutFooter(m_core->bookmarkShareText(int(sb)).value(QStringLiteral("text")).toString());
    QVERIFY2(secretText.contains(QStringLiteral("0:01:00")), qPrintable(secretText));
    QVERIFY2(!secretText.contains(QStringLiteral("http")), qPrintable(secretText));
    QVERIFY(m_core->bookmarkShareText(999999).isEmpty());

    // (471) With a page of the podcast and none of the episode: only that one; with both: both
    const auto bySql = [&](const QString &sql) {
        QSqlQuery q(db()->handle());
        QVERIFY2(q.exec(sql), qPrintable(sql));
    };
    bySql(QStringLiteral("UPDATE podcasts SET link = 'https://example.org/web/' WHERE id = %1").arg(a.id));
    QString links = withoutFooter(m_core->bookmarkShareText(int(late)).value(QStringLiteral("text")).toString());
    QVERIFY2(!links.contains(QStringLiteral("Episode:\n")) && links.endsWith(QStringLiteral("\n\nPodcast:\nhttps://example.org/web/")), qPrintable(links));
    bySql(QStringLiteral("UPDATE episodes SET link = 'https://example.org/web' WHERE id = %1").arg(a.episodes.first()));
    links = withoutFooter(m_core->bookmarkShareText(int(late)).value(QStringLiteral("text")).toString());
    QCOMPARE(links.count(QStringLiteral("https://")), 1);
    bySql(QStringLiteral("UPDATE episodes SET link = 'https://example.org/web/1' WHERE id = %1").arg(a.episodes.first()));
    links = withoutFooter(m_core->bookmarkShareText(int(late)).value(QStringLiteral("text")).toString());
    QVERIFY2(links.endsWith(QStringLiteral("Episode:\nhttps://example.org/web/1#t=0:23:15\n\nPodcast:\nhttps://example.org/web/")), qPrintable(links));
    bySql(QStringLiteral("UPDATE podcasts SET link = '' WHERE id = %1").arg(a.id));
    bySql(QStringLiteral("UPDATE episodes SET link = '' WHERE id = %1").arg(a.episodes.first()));
    QCOMPARE(WebDavBackup::tagOf(QStringLiteral("sailcast-2026-12-22-1a2b3c.db")), QStringLiteral("1a2b3c"));
    QCOMPARE(WebDavBackup::tagOf(QStringLiteral("sailcast-2026-12-22-2.db")), QString());
    QCOMPARE(WebDavBackup::tagOf(QStringLiteral("sailcast-2026-12-22-1a2b3c.db.gz")), QStringLiteral("1a2b3c"));

    // (455) A podcast and a folder: a sentence first
    QVERIFY(db()->setPodcastMetadata(a.id, QStringLiteral("Bookmark Show"), QStringLiteral("https://example.org/web"),
                                     QStringLiteral("<p>About the show</p>"), QStringLiteral("An Author"), QString()));
    const QString plain = m_core->podcastShareText(int(a.id)).value(QStringLiteral("text")).toString();
    QVERIFY2(plain.startsWith(QStringLiteral("I'm listening to Bookmark Show right now. Maybe you'll like it too:\n\nBookmark Show\nby An Author\n\nAbout the show")),
             qPrintable(plain));
    // (479) Every shared text ends the same way
    const QString end = QStringLiteral("\n\n– – – – –\n\nShared with Sailcast, a podcast app for Sailfish OS:\nhttps://github.com/t-sappl/harbour-sailcast");
    bySql(QStringLiteral("UPDATE episodes SET link = 'https://example.org/one' WHERE id = %1").arg(a.episodes.first()));
    const QString episodeText = m_core->episodeShareText(int(a.episodes.first()), 70).value(QStringLiteral("text")).toString();
    QVERIFY2(episodeText.startsWith(QStringLiteral("This episode might interest you:\n\n"))
             && episodeText.contains(QStringLiteral("\n\nListen from 0:01:10")) && episodeText.contains(QStringLiteral("#t=0:01:10")),
             qPrintable(episodeText));
    for (const QString &text : { plain, episodeText,
                                 m_core->bookmarkShareText(int(late)).value(QStringLiteral("text")).toString(),
                                 m_core->episodeBookmarksShareText(int(a.episodes.first())).value(QStringLiteral("text")).toString(),
                                 m_core->transcriptShareText(int(a.episodes.first()), 5, QString(), QStringLiteral("x")).value(QStringLiteral("text")).toString() }) {
        QVERIFY2(text.endsWith(end) && text.count(QStringLiteral("– – – – –")) == 1, qPrintable(text));
    }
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
    db()->setTranscriptMark(from.episodes.at(0), Database::TranscriptRemoved);      // (474)
    QVERIFY(db()->mergePodcasts(from.id, into.id));
    QCOMPARE(db()->transcriptMark(into.episodes.at(0)), Database::TranscriptRemoved);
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

// ---------------------------------------------------------------------------
// (454) Language of exports and shared texts
// ---------------------------------------------------------------------------

// The text of a podcast and the HTML page come in the chosen language, whatever the phone says, and
// the app's own language is untouched afterwards. Needs lrelease (the .qm files are made here).
void DataTest::exportLanguage_shareTextAndHtml()
{
    const QString lrelease = QStandardPaths::findExecutable(QStringLiteral("lrelease-qt5")).isEmpty()
            ? QStandardPaths::findExecutable(QStringLiteral("lrelease")) : QStandardPaths::findExecutable(QStringLiteral("lrelease-qt5"));
    if (lrelease.isEmpty()) {
        QSKIP("lrelease not found");
    }
    const QString qmDir = m_root + QStringLiteral("/qm");
    QVERIFY(QDir().mkpath(qmDir));
    const QStringList langs = QStringList() << QStringLiteral("de") << QStringLiteral("en") << QStringLiteral("fr");
    for (int i = 0; i < langs.size(); ++i) {
        const QString ts = QFINDTESTDATA(QStringLiteral("../../translations/harbour-sailcast-%1.ts").arg(langs.at(i)));
        QVERIFY2(!ts.isEmpty(), "translations not found");
        QCOMPARE(QProcess::execute(lrelease, QStringList() << QStringLiteral("-silent") << ts << QStringLiteral("-qm")
                                   << qmDir + QStringLiteral("/harbour-sailcast-%1.qm").arg(langs.at(i))), 0);
    }
    qputenv("SAILCAST_TRANSLATIONS", qmDir.toLocal8Bit());

    const Show show = addShow(QStringLiteral("Fixture show"), 5);       // daily: the rhythm "daily"
    QVERIFY(db()->setPodcastMetadata(show.id, QStringLiteral("Fixture show"), QStringLiteral("https://example.org/web"),
                                     QString(), QStringLiteral("Some Author"), QString()));

    // Text: the words of the chosen language; "" = tr() as before
    const QString de = m_core->podcastShareText(int(show.id), QStringLiteral("de")).value(QStringLiteral("text")).toString();
    const QString en = m_core->podcastShareText(int(show.id), QStringLiteral("en")).value(QStringLiteral("text")).toString();
    const QString fr = m_core->podcastShareText(int(show.id), QStringLiteral("fr")).value(QStringLiteral("text")).toString();
    QVERIFY2(de.contains(QStringLiteral("Webseite")), qPrintable(de));
    QVERIFY2(en.contains(QStringLiteral("Web page:")), qPrintable(en));
    QVERIFY2(fr.contains(QStringLiteral("Page web")) || fr.contains(QStringLiteral("page web")), qPrintable(fr));
    QVERIFY(de != en && en != fr);
    QVERIFY(m_core->m_exportLang.isEmpty());            // set back

    // HTML page with statistics: no label of the other language is left over
    const char *const english[] = { "Last episodes", "Feed address", "Chapters", "Total listening time", "Weekdays",
                                    "OPML file", "Search podcasts", "More episodes", "Listening statistics", "Made with Sailcast" };
    for (int round = 0; round < 3; ++round) {
        const QString lang = round == 0 ? QStringLiteral("de") : round == 1 ? QStringLiteral("fr") : QStringLiteral("en");
        QVariantMap options;
        options.insert(QStringLiteral("descriptions"), true);
        options.insert(QStringLiteral("episodes"), 1);
        options.insert(QStringLiteral("episodeNotes"), true);
        options.insert(QStringLiteral("chapters"), false);
        options.insert(QStringLiteral("bookmarks"), false);
        options.insert(QStringLiteral("statistics"), 2);
        options.insert(QStringLiteral("excluded"), QVariantList());
        options.insert(QStringLiteral("replace"), true);
        options.insert(QStringLiteral("lang"), lang);
        QSignalSpy done(m_core.get(), SIGNAL(htmlExportFinished(QString, bool)));
        m_core->startHtmlExport(QVariantList(), options);
        QVERIFY(done.wait(20000) || done.count() > 0);
        const QString path = done.first().at(0).toString();
        QFile f(path);
        QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(path));
        const QString html = QString::fromUtf8(f.readAll());
        QVERIFY(html.contains(QStringLiteral("lang=\"%1\"").arg(lang)));
        for (size_t i = 0; i < sizeof(english) / sizeof(english[0]); ++i) {
            if (lang == QLatin1String("en")) {
                // the words really are there in English (so the check above means something);
                // "Chapters" and "More episodes" only appear with such content
                const QString word = QString::fromLatin1(english[i]);
                if (word != QLatin1String("Chapters") && word != QLatin1String("More episodes")
                        && word != QLatin1String("Search podcasts")) {      // from two podcasts on
                    QVERIFY2(html.contains(word), english[i]);
                }
                continue;
            }
            QVERIFY2(!html.contains(QString::fromLatin1(english[i])),
                     qPrintable(QStringLiteral("%1: still English: %2").arg(lang, QString::fromLatin1(english[i]))));
        }
        // (455, review) The rhythm of the podcast card follows the language too
        const QString daily = lang == QLatin1String("de") ? QStringLiteral("täglich")
                            : lang == QLatin1String("fr") ? QStringLiteral("quotidien") : QStringLiteral("daily");
        QVERIFY2(html.contains(daily), qPrintable(lang + ": rhythm"));
        QVERIFY(m_core->m_exportLang.isEmpty());
    }
}

// (456) Bookmarks grouped by episode: the episode with the newest bookmark first, inside by position; filter by
// podcast; the search reads the whole note (the list shows 300 characters), names and titles
void DataTest::bookmarkRows_groupsFilterSearch()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 2);
    const Show b = addShow(QStringLiteral("Beta Show"), 1);
    const qint64 a1late = db()->addBookmark(a.episodes.at(0), 900, 1000);
    const qint64 a1early = db()->addBookmark(a.episodes.at(0), 100, 1100);
    const qint64 b1 = db()->addBookmark(b.episodes.at(0), 50, 3000);          // newest overall
    const qint64 a2 = db()->addBookmark(a.episodes.at(1), 30, 2000);
    const QString longNote = QString(400, QLatin1Char('x')) + QStringLiteral(" needleword");
    QVERIFY(db()->setBookmarkNote(a1late, longNote));
    QVERIFY(db()->setBookmarkTitle(a2, QStringLiteral("Named place")));

    QVariantList rows = m_core->bookmarkRows();
    QCOMPARE(rows.size(), 4);
    // Beta (3000), then Alpha episode 2 (2000), then Alpha episode 1 (newest 1100): by position inside
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("bookmarkId")).toInt(), int(b1));
    QCOMPARE(rows.at(1).toMap().value(QStringLiteral("bookmarkId")).toInt(), int(a2));
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("bookmarkId")).toInt(), int(a1early));
    QCOMPARE(rows.at(3).toMap().value(QStringLiteral("bookmarkId")).toInt(), int(a1late));
    // The header before the first row of each episode (a JS array has no sections), counts per episode
    QVERIFY(rows.at(0).toMap().value(QStringLiteral("firstOfEpisode")).toBool());
    QVERIFY(rows.at(1).toMap().value(QStringLiteral("firstOfEpisode")).toBool());
    QVERIFY(rows.at(2).toMap().value(QStringLiteral("firstOfEpisode")).toBool());
    QVERIFY(!rows.at(3).toMap().value(QStringLiteral("firstOfEpisode")).toBool());
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("episodeCount")).toInt(), 2);
    QCOMPARE(rows.at(3).toMap().value(QStringLiteral("episodeCount")).toInt(), 2);
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("episodeCount")).toInt(), 1);
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("nextPosition")).toInt(), 900);
    QCOMPARE(rows.at(3).toMap().value(QStringLiteral("nextPosition")).toInt(), -1);
    // The list shows 300 characters of a long note
    QVERIFY(rows.at(3).toMap().value(QStringLiteral("note")).toString().length() <= 301);

    // Filter by podcast
    // (478) For the page: per episode, unnamed ones apart; by podcast A-Z, the newest episode first
    const QVariantList episodes = m_core->bookmarkEpisodes(QString(), 0, QString(), true);
    int total = 0;
    QStringList order;
    for (const QVariant &value : episodes) {
        const QVariantMap entry = value.toMap();
        const int count = entry.value("times").toList().size() + entry.value("named").toList().size();
        QCOMPARE(entry.value("count").toInt(), count);
        for (const QVariant &mark : entry.value("times").toList()) {
            QVERIFY(mark.toMap().value("title").toString().isEmpty() && mark.toMap().value("note").toString().isEmpty());
        }
        total += count;
        order << entry.value("podcastTitle").toString();
    }
    QCOMPARE(total, m_core->bookmarkRows().size());
    QStringList sorted = order;
    sorted.sort();
    QCOMPARE(order, sorted);
    QCOMPARE(m_core->bookmarkRows(QString(), int(b.id)).size(), 1);
    QCOMPARE(m_core->bookmarkRows(QString(), int(a.id)).size(), 3);
    // Search: the end of a long note, a name, an episode title, case ignored; and combined with the filter
    QCOMPARE(m_core->bookmarkRows(QStringLiteral("NEEDLEWORD")).size(), 1);
    QCOMPARE(m_core->bookmarkRows(QStringLiteral("named place")).size(), 1);
    QCOMPARE(m_core->bookmarkRows(QStringLiteral("Episode 2")).size(), 1);
    QCOMPARE(m_core->bookmarkRows(QStringLiteral("Beta Show")).size(), 1);
    QCOMPARE(m_core->bookmarkRows(QStringLiteral("needleword"), int(b.id)).size(), 0);
    QCOMPARE(m_core->bookmarkRows(QStringLiteral("nothing like this")).size(), 0);
    // The podcasts of the filter, by title, with counts
    const QVariantList podcasts = m_core->bookmarkPodcasts();
    QCOMPARE(podcasts.size(), 2);
    QCOMPARE(podcasts.at(0).toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Alpha Show"));
    QCOMPARE(podcasts.at(0).toMap().value(QStringLiteral("count")).toInt(), 3);
}

// (457) A favorite sits in the folder of its podcast; moved by hand it sits in a folder of the
// Podcasts page or of the favorites alone; names are unique across both kinds
void DataTest::favoriteFolders_defaultByHandAndList()
{
    const Show a = addShow(QStringLiteral("Folder Show A"), 2);
    const Show b = addShow(QStringLiteral("Folder Show B"), 1);
    const qint64 radio = db()->createFolder(QStringLiteral("Radio"));
    const qint64 other = db()->createFolder(QStringLiteral("Other"));
    QVERIFY(db()->setPodcastFolder(a.id, radio));
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    QVERIFY(db()->setFavorite(a.episodes.at(1), true));
    QVERIFY(db()->setFavorite(b.episodes.at(0), true));
    const QString pRadio = QStringLiteral("p:") + QString::number(radio);

    // Default: the folder of the podcast; B has none
    QCOMPARE(db()->savedFolderKey(a.episodes.at(0)), pRadio);
    QCOMPARE(db()->savedFolderKey(b.episodes.at(0)), QString());
    QVERIFY(!db()->savedFolderOverridden(a.episodes.at(0)));
    QList<Database::SavedFolder> list = db()->savedFolders(false, 0);
    QCOMPARE(list.size(), 2);                         // Radio (2), no folder (1); Other is empty
    QCOMPARE(list.at(0).key, pRadio);
    QCOMPARE(list.at(0).count, 2);
    QCOMPARE(list.at(1).key, QString());
    QCOMPARE(list.at(1).count, 1);
    QCOMPARE(db()->savedFolders(true, 0).size(), 2);  // all folders to choose from (with Other)

    // Names: empty, taken by a folder of the Podcasts page (case ignored), free
    QCOMPARE(db()->favoriteFolderNameProblem(QStringLiteral("  ")), 1);
    QCOMPARE(db()->favoriteFolderNameProblem(QStringLiteral("radio")), 2);
    QCOMPARE(db()->favoriteFolderNameProblem(QStringLiteral("Test")), 0);
    const qint64 test = db()->createFavoriteFolder(QStringLiteral("Test"));
    QVERIFY(test > 0);
    QCOMPARE(db()->favoriteFolderNameProblem(QStringLiteral("TEST")), 2);
    QCOMPARE(db()->favoriteFolderNameProblem(QStringLiteral("Test"), test), 0);   // renaming itself
    QCOMPARE(db()->createFavoriteFolder(QStringLiteral("test")), qint64(0));
    const QString fTest = QStringLiteral("f:") + QString::number(test);

    // By hand: into an own folder, into another folder of the Podcasts page
    QVERIFY(db()->moveSaved(b.episodes.at(0), fTest));
    QCOMPARE(db()->savedFolderKey(b.episodes.at(0)), fTest);
    QVERIFY(db()->savedFolderOverridden(b.episodes.at(0)));
    QVERIFY(db()->moveSaved(a.episodes.at(0), QStringLiteral("p:") + QString::number(other)));
    QCOMPARE(db()->savedFolderKey(a.episodes.at(0)), QStringLiteral("p:") + QString::number(other));
    // Into the folder of its own podcast = the default again (no mark by hand)
    QVERIFY(db()->moveSaved(a.episodes.at(0), pRadio));
    QVERIFY(!db()->savedFolderOverridden(a.episodes.at(0)));
    // Refused: no such folder, not a key, not a favorite
    QVERIFY(!db()->moveSaved(a.episodes.at(0), QStringLiteral("f:99999")));
    QVERIFY(!db()->moveSaved(a.episodes.at(0), QStringLiteral("x")));
    db()->setFavorite(a.episodes.at(1), false);
    QVERIFY(!db()->moveSaved(a.episodes.at(1), fTest));
    QVERIFY(db()->setFavorite(a.episodes.at(1), true));
    QCOMPARE(db()->savedFolderKey(a.episodes.at(1)), pRadio);      // a new mark starts at the default

    // The list: folders in order (Podcasts page, own, none), sections from two folders on, one folder
    EpisodeListModel model;
    model.setFilter(EpisodeListModel::Favorites);
    model.reload();
    QCOMPARE(model.rowCount(), 3);
    QVERIFY(model.data(model.index(0), EpisodeListModel::SectionStartRole).toBool());
    QCOMPARE(model.data(model.index(0), EpisodeListModel::SectionRole).toString(), pRadio);      // the key
    QCOMPARE(model.data(model.index(0), EpisodeListModel::FavoriteFolderNameRole).toString(), QStringLiteral("Radio"));
    QCOMPARE(model.data(model.index(2), EpisodeListModel::SectionRole).toString(), fTest);
    QCOMPARE(model.data(model.index(2), EpisodeListModel::FavoriteFolderNameRole).toString(), QStringLiteral("Test"));
    QVERIFY(model.data(model.index(2), EpisodeListModel::SectionStartRole).toBool());
    QVERIFY(!model.data(model.index(1), EpisodeListModel::SectionStartRole).toBool());
    model.setFolderKey(fTest);
    model.reload();
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.data(model.index(0), EpisodeListModel::SectionRole).toString(), QString());   // one folder: flat
    model.setFolderKey(QStringLiteral("none"));
    model.reload();
    QCOMPARE(model.rowCount(), 0);
    model.setFolderKey(QString());
    model.reload();

    // Order of the own folders; deleting a folder of the Podcasts page or an own one: back to the default
    const qint64 second = db()->createFavoriteFolder(QStringLiteral("Second"));
    QVERIFY(db()->moveFavoriteFolder(second, -1));
    QList<Database::SavedFolder> all = db()->savedFolders(true, 0);
    QCOMPARE(all.at(all.size() - 2).name, QStringLiteral("Second"));
    QVERIFY(db()->renameFavoriteFolder(second, QStringLiteral("Later")));
    QVERIFY(!db()->renameFavoriteFolder(second, QStringLiteral("Test")));
    QVERIFY(db()->moveSaved(a.episodes.at(1), QStringLiteral("p:") + QString::number(other)));
    db()->deleteFolder(other);
    QCOMPARE(db()->savedFolderKey(a.episodes.at(1)), pRadio);
    db()->deleteFavoriteFolder(test);
    QCOMPARE(db()->savedFolderKey(b.episodes.at(0)), QString());
    QVERIFY(!db()->savedFolderOverridden(b.episodes.at(0)));
}

// (458) The folder belongs to the episode: its favorite and its bookmarks sit together
void DataTest::savedFolders_oneFolderForHeartAndBookmarks()
{
    const Show a = addShow(QStringLiteral("Saved Show A"), 2);
    const Show b = addShow(QStringLiteral("Saved Show B"), 1);
    const qint64 radio = db()->createFolder(QStringLiteral("Radio"));
    QVERIFY(db()->setPodcastFolder(a.id, radio));
    const QString pRadio = QStringLiteral("p:") + QString::number(radio);
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    QVERIFY(db()->addBookmark(a.episodes.at(0), 100, 1000) > 0);
    QVERIFY(db()->addBookmark(a.episodes.at(1), 50, 2000) > 0);         // a bookmark, no heart
    QVERIFY(db()->addBookmark(b.episodes.at(0), 10, 3000) > 0);
    // Folder of an episode with bookmarks only: the folder of its podcast
    QCOMPARE(db()->savedFolderKey(a.episodes.at(1)), pRadio);
    QCOMPARE(db()->savedFolderKey(b.episodes.at(0)), QString());
    QCOMPARE(db()->savedFolders(false, 0).size(), 1);                  // favorites: Radio (1)
    QList<Database::SavedFolder> bm = db()->savedFolders(false, 1);    // bookmarks: Radio (2 episodes... a0, a1), none (1)
    QCOMPARE(bm.size(), 2);
    QCOMPARE(bm.at(0).count, 2);
    QCOMPARE(bm.at(1).count, 1);
    QCOMPARE(db()->savedFolders(false, 2).at(0).count, 2);             // both: episodes once

    // One move: the heart and the bookmarks of the episode go together
    const qint64 test = db()->createFavoriteFolder(QStringLiteral("Test"));
    const QString fTest = QStringLiteral("f:") + QString::number(test);
    QVERIFY(db()->moveSaved(a.episodes.at(0), fTest));
    QCOMPARE(db()->savedFolderKey(a.episodes.at(0)), fTest);
    QCOMPARE(db()->episode(a.episodes.at(0)).favoriteFolder, fTest);   // the list of the favorites reads the same
    QVariantList rows = m_core->bookmarkRows();
    QCOMPARE(rows.size(), 3);
    // Order of the folders: Radio (a1), the own folder Test (a0), no folder (b0); a header each
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("episodeId")).toInt(), int(a.episodes.at(1)));
    QCOMPARE(rows.at(1).toMap().value(QStringLiteral("episodeId")).toInt(), int(a.episodes.at(0)));
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("episodeId")).toInt(), int(b.episodes.at(0)));
    for (int i = 0; i < 3; ++i) {
        QVERIFY(rows.at(i).toMap().value(QStringLiteral("firstOfFolder")).toBool());
    }
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("folderName")).toString(), QStringLiteral("Radio"));
    QCOMPARE(rows.at(1).toMap().value(QStringLiteral("folderName")).toString(), QStringLiteral("Test"));
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("folderKey")).toString(), QString());
    // The folder filter: one folder (no headers), "none", the combination with the podcast filter
    rows = m_core->bookmarkRows(QString(), 0, fTest);
    QCOMPARE(rows.size(), 1);
    QVERIFY(!rows.at(0).toMap().value(QStringLiteral("firstOfFolder")).toBool());
    QCOMPARE(m_core->bookmarkRows(QString(), 0, QStringLiteral("none")).size(), 1);
    QCOMPARE(m_core->bookmarkRows(QString(), int(b.id), fTest).size(), 0);
    QCOMPARE(m_core->folderNotQueued(fTest, 1), 1);
    QCOMPARE(m_core->folderNotQueued(QStringLiteral("none"), 0), 0);

    // The heart goes, the bookmark stays: the folder stays; the last mark goes: the folder mark too
    db()->setFavorite(a.episodes.at(0), false);
    QCOMPARE(db()->savedFolderKey(a.episodes.at(0)), fTest);
    const QList<BookmarkRow> marks = db()->bookmarks(a.episodes.at(0), false);
    QCOMPARE(marks.size(), 1);
    db()->removeBookmark(marks.at(0).id);
    QVERIFY(!db()->savedFolderOverridden(a.episodes.at(0)));
    QVERIFY(!db()->moveSaved(a.episodes.at(0), fTest));                // neither favorite nor bookmark
    // Deleting a folder for saved items: back to the folder of the podcast
    QVERIFY(db()->setFavorite(a.episodes.at(1), true));
    QVERIFY(db()->moveSaved(a.episodes.at(1), fTest));
    db()->deleteFavoriteFolder(test);
    QCOMPARE(db()->savedFolderKey(a.episodes.at(1)), pRadio);
}

// (458) A database of schema 20: the marks in the columns of favorites become rows of episode_folders
void DataTest::migration_v20marksAreCopied()
{
    const QString path = QDir(m_home).filePath(QStringLiteral("v20.db"));
    QFile::remove(path);
    qint64 episode = 0;
    qint64 folder = 0;
    {
        Database d;
        QVERIFY(d.open(path));
        const qint64 podcast = d.addPodcast(QStringLiteral("https://example.org/v20.xml"), QStringLiteral("V20"), false);
        ParsedFeed feed;
        feed.title = QStringLiteral("V20");
        ParsedEpisode e;
        e.guid = QStringLiteral("v20-1");
        e.title = QStringLiteral("One");
        e.url = QStringLiteral("https://example.org/v20-1.mp3");
        e.published = 1700000000;
        feed.episodes.append(e);
        QVERIFY(d.applyFeed(podcast, feed, QString(), QString()) >= 0);
        episode = d.findEpisodeByGuid(podcast, QStringLiteral("v20-1"));
        QVERIFY(d.setFavorite(episode, true));
        folder = d.createFavoriteFolder(QStringLiteral("Old mark"));
        QVERIFY(folder > 0);
        d.close();
    }
    // Back to schema 20: the mark is a column of favorites, no table episode_folders
    withRaw(path, false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)")));
        q.finish();
        QVERIFY2(q.exec(QStringLiteral("UPDATE favorites SET fav_folder_id = %1").arg(folder)), qPrintable(q.lastError().text()));
        // (475) and schema 24: the own lists
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE lists")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("DROP INDEX queue_list")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("ALTER TABLE queue DROP COLUMN list_id")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE episode_folders")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("DROP TABLE transcript_marks")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("DROP INDEX episodes_transcripts")), qPrintable(q.lastError().text()));
        QVERIFY2(q.exec(QStringLiteral("ALTER TABLE episodes DROP COLUMN transcripts")), qPrintable(q.lastError().text()));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 20")));
        q.finish();
        q.exec(QStringLiteral("PRAGMA journal_mode=DELETE"));
    });
    Database d;
    QVERIFY(d.open(path));
    QCOMPARE(userVersionOf(path), Database::schemaVersion());
    QCOMPARE(d.savedFolderKey(episode), QStringLiteral("f:") + QString::number(folder));
    QVERIFY(d.savedFolderOverridden(episode));
    QVERIFY(d.isFavorite(episode));
}

// ---------------------------------------------------------------- (461) Saved as text

namespace {

SavedText::Episode stEpisode(const QString &title, const QString &podcast)
{
    SavedText::Episode e;
    e.title = title;
    e.podcast = podcast;
    e.dateText = QStringLiteral("6 Dec 2026");
    e.durationText = QStringLiteral("2 h 14 min");
    e.feedHash = SavedText::feedHash(QStringLiteral("https://feeds.example/") + podcast);
    e.guidHash = SavedText::guidHash(title);
    e.mediaHash = SavedText::mediaHash(QStringLiteral("https://cdn.example/") + title + QStringLiteral(".mp3"));
    e.published = QStringLiteral("2026-12-06");
    return e;
}

SavedText::Bookmark stBookmark(int seconds, const QString &name, const QString &note)
{
    SavedText::Bookmark b;
    b.seconds = seconds;
    b.name = name;
    b.note = note;
    return b;
}

SavedText::Header stHeader()
{
    SavedText::Header h;
    h.title = QStringLiteral("Sailcast \u2013 Saved \u2013 21 Dec 2026");
    h.counts = QStringLiteral("2 episodes \u00b7 1 favorites \u00b7 3 bookmarks");
    h.appVersion = QStringLiteral("1.8");
    return h;
}

} // namespace

void DataTest::savedText_roundTrip()
{
    SavedText::Doc doc;
    SavedText::Folder tech;
    tech.name = QStringLiteral("Tech");
    tech.kind = QStringLiteral("podcast");
    SavedText::Episode a = stEpisode(QStringLiteral("CRE209 Das Linux System"), QStringLiteral("CRE"));
    a.link = QStringLiteral("https://cre.example/cre209");
    a.bookmarkTime = 1766200000;
    a.bookmarks.append(stBookmark(551, QString(), QString()));
    // A note that looks like Markdown, with emoji, tab, comment, quote, indentation
    const QString note = QStringLiteral("Compare with the wiki \U0001F600\n# not a heading\n---\n<!-- sailcast:ep f=0000000000000000 -->\n"
                                        "> quoted\n\tTab and   indent\n\nNew paragraph -->");
    a.bookmarks.append(stBookmark(1931, QStringLiteral("Boot \u2013 process"), note));
    tech.episodes.append(a);
    SavedText::Episode b = stEpisode(QStringLiteral("Elektroschrott 009"), QStringLiteral("1. FC Podcast"));
    b.favorite = true;
    b.favTime = 1766312345;
    b.bookmarkTime = 1766300000;
    b.bookmarks.append(stBookmark(3730, QStringLiteral("- Kernel"), QStringLiteral("x")));
    tech.episodes.append(b);
    doc.folders.append(tech);
    SavedText::Folder mine;
    mine.name = QStringLiteral("My tests");
    mine.kind = QStringLiteral("own");
    SavedText::Episode c = stEpisode(QStringLiteral("Ep 379: Driving E-ink"), QStringLiteral("# Hackaday"));
    c.favorite = true;
    c.favTime = 1765000000;
    c.moved = true;
    mine.episodes.append(c);
    doc.folders.append(mine);

    const QString text = SavedText::render(doc, stHeader(), true);
    SavedText::Doc back;
    SavedText::ParseStats st;
    QVERIFY(SavedText::parse(text, &back, &st));
    QCOMPARE(st.error, SavedText::NoError);
    QCOMPARE(st.version, 1);
    QCOMPARE(st.episodes, 3);
    QCOMPARE(st.bookmarks, 3);
    QCOMPARE(st.skippedBlocks, 0);
    QCOMPARE(st.notRead, 0);
    QCOMPARE(back.folders.size(), 2);
    QCOMPARE(back.folders.at(0).name, QStringLiteral("Tech"));
    QCOMPARE(back.folders.at(0).kind, QStringLiteral("podcast"));
    QCOMPARE(back.folders.at(1).kind, QStringLiteral("own"));
    const SavedText::Episode &ra = back.folders.at(0).episodes.at(0);
    QCOMPARE(ra.title, a.title);
    QCOMPARE(ra.feedHash, a.feedHash);
    QCOMPARE(ra.guidHash, a.guidHash);
    QCOMPARE(ra.mediaHash, a.mediaHash);
    QCOMPARE(ra.published, QStringLiteral("2026-12-06"));
    QVERIFY(!ra.favorite);
    QVERIFY(!ra.moved);
    QCOMPARE(ra.bookmarkTime, qint64(1766200000));
    QCOMPARE(ra.bookmarks.size(), 2);
    QCOMPARE(ra.bookmarks.at(0).seconds, 551);
    QVERIFY(ra.bookmarks.at(0).name.isEmpty());
    QCOMPARE(ra.bookmarks.at(1).seconds, 1931);
    QCOMPARE(ra.bookmarks.at(1).name, QStringLiteral("Boot \u2013 process"));
    QCOMPARE(ra.bookmarks.at(1).note, SavedText::normalizeNote(note));
    const SavedText::Episode &rb = back.folders.at(0).episodes.at(1);
    QVERIFY(rb.favorite);
    QCOMPARE(rb.favTime, qint64(1766312345));
    QCOMPARE(rb.bookmarks.at(0).name, QStringLiteral("- Kernel"));
    const SavedText::Episode &rc = back.folders.at(1).episodes.at(0);
    QVERIFY(rc.favorite && rc.moved);
    QVERIFY(rc.bookmarks.isEmpty());
    QCOMPARE(back.bookmarkCount(), 3);
    QCOMPARE(back.favoriteCount(), 2);
    QCOMPARE(back.episodeCount(), 3);

    // The podcast name that looks like Markdown is escaped in the info line
    QVERIFY(text.contains(QStringLiteral("\n\\# Hackaday \u00b7 ")));
    QVERIFY(text.contains(QStringLiteral("\n1\\. FC Podcast \u00b7 ")));
    // Multi-line notes: two spaces at the end of every line that is followed by text
    QVERIFY(text.contains(QStringLiteral("  > Compare with the wiki \U0001F600  \n")));
    QVERIFY(text.contains(QStringLiteral("\n  >\n")));   // empty note line, no spaces
}

void DataTest::savedText_readingVersionAndLayout()
{
    SavedText::Doc doc;
    SavedText::Folder f;
    f.name = QStringLiteral("Tech");
    f.kind = QStringLiteral("podcast");
    SavedText::Episode e = stEpisode(QStringLiteral("Folge 1"), QStringLiteral("Podcast"));
    e.favorite = true;
    e.link = QStringLiteral("https://p.example/1");
    e.bookmarks.append(stBookmark(75, QStringLiteral("Name"), QStringLiteral("a\nb")));
    f.episodes.append(e);
    SavedText::Episode noLink = stEpisode(QStringLiteral("Folge 2"), QStringLiteral("Podcast"));
    f.episodes.append(noLink);
    doc.folders.append(f);
    SavedText::Folder empty;
    empty.name = QStringLiteral("Empty");
    doc.folders.append(empty);

    const QString full = SavedText::render(doc, stHeader(), true);
    const QString expected = QStringLiteral(
        "# Sailcast \u2013 Saved \u2013 21 Dec 2026\n"
        "\n"
        "2 episodes \u00b7 1 favorites \u00b7 3 bookmarks\n"
        "<!-- sailcast-export v=1 app=1.8 -->\n"
        "\n"
        "\n"
        "## Tech\n"
        "<!-- sailcast:folder kind=podcast -->\n"
        "\n"
        "### Folge 1\n"
        "Podcast \u00b7 6 Dec 2026 \u00b7 2 h 14 min \u00b7 \u2665\n"
        "\n"
        "https://p.example/1\n");
    QVERIFY(full.startsWith(expected));
    QVERIFY(full.contains(QStringLiteral("\n\n- 0:01:15 \u2013 Name\n  > a  \n  > b\n\n### Folge 2\n")));
    // No link: the comment follows the info line directly
    QVERIFY(full.contains(QStringLiteral("min\n<!-- sailcast:ep f=")));
    QVERIFY(!full.contains(QStringLiteral("## Empty")));
    QVERIFY(full.endsWith(QLatin1Char('\n')));
    QVERIFY(!full.contains(QStringLiteral("\n---")));

    // Reading version: no machine lines but the header, and it is refused by the reader
    const QString read = SavedText::render(doc, stHeader(), false);
    QVERIFY(read.contains(QStringLiteral("<!-- sailcast-export v=1 read -->")));
    QVERIFY(!read.contains(QStringLiteral("sailcast:ep")));
    QVERIFY(!read.contains(QStringLiteral("sailcast:folder")));
    SavedText::Doc back;
    SavedText::ParseStats st;
    QVERIFY(!SavedText::parse(read, &back, &st));
    QCOMPARE(st.error, SavedText::ReadOnlyCopy);

    QCOMPARE(SavedText::clock(0), QStringLiteral("0:00:00"));
    QCOMPARE(SavedText::clock(551), QStringLiteral("0:09:11"));
    QCOMPARE(SavedText::clock(3600 * 12 + 61), QStringLiteral("12:01:01"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("- x")), QStringLiteral("\\- x"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("12) x")), QStringLiteral("12\\) x"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("<!-- x")), QStringLiteral("\\<!-- x"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("```x")), QStringLiteral("\\```x"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("#heise")), QStringLiteral("\\#heise"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("1999 was")), QStringLiteral("1999 was"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("Plain")), QStringLiteral("Plain"));

    // (461 review) Link lines: only web links are written; a link that looks like a comment is dropped
    {
        SavedText::Doc doc;
        SavedText::Folder f;
        f.name = QStringLiteral("F");
        f.kind = QStringLiteral("none");
        SavedText::Episode ev = stEpisode(QStringLiteral("Evil"), QStringLiteral("P"));
        ev.link = QStringLiteral("<!--sailcast:ep-->");
        f.episodes.append(ev);
        SavedText::Episode ok2 = stEpisode(QStringLiteral("Fine"), QStringLiteral("P"));
        ok2.link = QStringLiteral("HTTPS://p.example/x");
        f.episodes.append(ok2);
        SavedText::Episode gt = stEpisode(QStringLiteral("Quote"), QStringLiteral("P"));
        gt.link = QStringLiteral(">x");
        f.episodes.append(gt);
        doc.folders.append(f);
        SavedText::Doc back2;
        SavedText::ParseStats st2;
        const QString t = SavedText::render(doc, stHeader(), true);
        QVERIFY(SavedText::parse(t, &back2, &st2));
        QCOMPARE(st2.episodes, 3);
        QCOMPARE(st2.skippedBlocks, 0);
        QCOMPARE(st2.notRead, 0);
        QVERIFY(t.contains(QStringLiteral("\nHTTPS://p.example/x\n")));
        // Reading version keeps the link line and has no comments
        const QString r = SavedText::render(doc, stHeader(), false);
        QVERIFY(r.contains(QStringLiteral("\nHTTPS://p.example/x\n")));
        QVERIFY(!r.contains(QStringLiteral("sailcast:")));
    }
    // Clock above 999 hours is cut so that the reader accepts what was written
    QCOMPARE(SavedText::clock(1000 * 3600), QStringLiteral("999:59:59"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("+ x")), QStringLiteral("\\+ x"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("> x")), QStringLiteral("\\> x"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("10. x")), QStringLiteral("10\\. x"));
    QCOMPARE(SavedText::maskLine(QStringLiteral("6. Dez. 2026")), QStringLiteral("6\\. Dez. 2026"));
}

void DataTest::savedText_reviewFindings()
{
    const QString ep1 = QStringLiteral("<!-- sailcast:ep f=8c41d2e7aa90b315 g=c07a5e19b2d4f630 -->");
    SavedText::Doc d;
    SavedText::ParseStats st;
    // Header after more than 20 lines of lead-in still counts (read-only, newer version)
    QString lead;
    for (int i = 0; i < 25; ++i) {
        lead += QStringLiteral("lead-in\n");
    }
    QVERIFY(!SavedText::parse(lead + QStringLiteral("<!-- sailcast-export v=1 read -->\n## F\n### A\n") + ep1 + QStringLiteral("\n"), &d, &st));
    QCOMPARE(st.error, SavedText::ReadOnlyCopy);
    QVERIFY(!SavedText::parse(lead + QStringLiteral("<!-- sailcast-export v=2 -->\n## F\n### A\n") + ep1 + QStringLiteral("\n"), &d, &st));
    QCOMPARE(st.error, SavedText::NewerVersion);
    // Two exports joined: the later header counts as well
    QVERIFY(!SavedText::parse(QStringLiteral("<!-- sailcast-export v=1 -->\n## F\n### A\n") + ep1
                              + QStringLiteral("\n<!-- sailcast-export v=3 -->\n"), &d, &st));
    QCOMPARE(st.error, SavedText::NewerVersion);
    // Folder and header comment in the [//]: # form
    QVERIFY(SavedText::parse(QStringLiteral("[//]: # (sailcast-export v=1)\n## F\n[//]: # (sailcast:folder kind=none)\n### A\n") + ep1 + QStringLiteral("\n"), &d, &st));
    QCOMPARE(d.folders.at(0).kind, QStringLiteral("none"));

    // Bookmark lines that almost fit are read or at least counted
    const QString head = QStringLiteral("<!-- sailcast-export v=1 -->\n## F\n### A\n") + ep1 + QStringLiteral("\n");
    QVERIFY(SavedText::parse(head + QStringLiteral("- 0:00:10 \u2013Name1\n- 0:00:11 -- Name2\n- 0:00:12 Name3\n- 0:00:13: Name4\n"
                                                    "- 0:00:14 \u2212 Name5\n- 0:00:15\u00a0\u2013 Name6\n1. 0:00:16 \u2013 Name7\n"), &d, &st));
    const QList<SavedText::Bookmark> &bl = d.folders.at(0).episodes.at(0).bookmarks;
    QCOMPARE(bl.size(), 7);
    QCOMPARE(bl.at(0).name, QStringLiteral("Name1"));
    QCOMPARE(bl.at(1).name, QStringLiteral("Name2"));
    QCOMPARE(bl.at(2).name, QStringLiteral("Name3"));
    QCOMPARE(bl.at(3).name, QStringLiteral("Name4"));
    QCOMPARE(bl.at(4).name, QStringLiteral("Name5"));
    QCOMPARE(bl.at(5).name, QStringLiteral("Name6"));
    QCOMPARE(bl.at(6).seconds, 16);
    QCOMPARE(st.notRead, 0);
    // A name that begins with a dash survives the round trip
    QVERIFY(SavedText::parse(head + QStringLiteral("- 0:00:20 \u2013 -5 degrees\n- 0:00:21 \u2013 \u2013 x\n"), &d, &st));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(0).name, QStringLiteral("-5 degrees"));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(1).name, QStringLiteral("\u2013 x"));
    // Lines that look like bookmarks but do not fit are counted
    QVERIFY(SavedText::parse(head + QStringLiteral("- 1000:00:00\n- 0:60:00\n- 0:00:01\n"), &d, &st));
    QCOMPARE(st.notRead, 2);
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.size(), 1);

    // Names are cleaned when read: control and bidi characters, length
    QVERIFY(SavedText::parse(QStringLiteral("<!-- sailcast-export v=1 -->\n## F\u202Ex\x01y\n<!-- sailcast:folder kind=own -->\n### T\u202Eu\n") + ep1
                             + QStringLiteral("\n- 0:00:01 \u2013 N\u202Em\n"), &d, &st));
    QCOMPARE(d.folders.at(0).name, QStringLiteral("Fxy"));
    QCOMPARE(d.folders.at(0).episodes.at(0).title, QStringLiteral("Tu"));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(0).name, QStringLiteral("Nm"));
    QVERIFY(SavedText::parse(QStringLiteral("<!-- sailcast-export v=1 -->\n## ") + QString(5000, QLatin1Char('x')) + QStringLiteral("\n### A\n") + ep1 + QStringLiteral("\n"), &d, &st));
    QCOMPARE(d.folders.at(0).name.size(), 200);

    // An over-long structure line ends the block before it, so no lines join the wrong episode
    QVERIFY(SavedText::parse(head + QStringLiteral("- 0:00:01\n### ") + QString(SavedText::MaxLineChars + 5, QLatin1Char('x'))
                             + QStringLiteral("\n- 0:00:02\n"), &d, &st));
    QCOMPARE(st.episodes, 1);
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.size(), 1);

    // Date must exist; the app version in the header is filtered
    QVERIFY(SavedText::parse(QStringLiteral("<!-- sailcast-export v=1 -->\n## F\n### A\n<!-- sailcast:ep g=c07a5e19b2d4f630 p=2026-13-45 -->\n"), &d, &st));
    QVERIFY(d.folders.at(0).episodes.at(0).published.isEmpty());
    SavedText::Header h = stHeader();
    h.appVersion = QStringLiteral("1.8 -->\n# x");
    QVERIFY(SavedText::render(SavedText::Doc(), h, true).contains(QStringLiteral("app=1.8x -->")));

    // Round trip through render and parse for long notes and a UTF-16 BE file
    SavedText::Doc doc;
    SavedText::Folder f;
    f.name = QStringLiteral("F");
    f.kind = QStringLiteral("own");
    SavedText::Episode e = stEpisode(QStringLiteral("E"), QStringLiteral("P"));
    const QString n350(350, QLatin1Char('n'));
    const QString n10k(SavedText::MaxNoteChars + 500, QLatin1Char('m'));
    e.bookmarks.append(stBookmark(1, QString(), n350));
    e.bookmarks.append(stBookmark(2, QString(), n10k));
    f.episodes.append(e);
    doc.folders.append(f);
    QVERIFY(SavedText::parse(SavedText::render(doc, stHeader(), true), &d, &st));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(0).note, n350);
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(1).note.size(), SavedText::MaxNoteChars);
    QVERIFY(!SavedText::parseBytes(QByteArray("\xFE\xFF\0#\0 ", 6), &d, &st));
    QCOMPARE(st.error, SavedText::NotText);
    // Kind "none" survives
    SavedText::Doc none;
    SavedText::Folder nf;
    nf.name = QStringLiteral("No folder");
    nf.kind = QStringLiteral("none");
    nf.episodes.append(stEpisode(QStringLiteral("X"), QStringLiteral("P")));
    none.folders.append(nf);
    QVERIFY(SavedText::parse(SavedText::render(none, stHeader(), true), &d, &st));
    QCOMPARE(d.folders.at(0).kind, QStringLiteral("none"));
}

void DataTest::savedText_noSecretsInTheFile()
{
    const QString feed = QStringLiteral("https://user:pw@feeds.example/private/0123456789abcdef0123456789abcdef/feed.xml?auth=SECRETTOKEN");
    const QString guid = QStringLiteral("https://media.example/ep1.mp3?auth=SECRETTOKEN&k=0123456789abcdef");
    const QString media = QStringLiteral("https://user:pw@media.example/0123456789abcdef0123456789abcdef/ep1.mp3?auth=SECRETTOKEN");
    SavedText::Doc doc;
    SavedText::Folder f;
    f.name = QStringLiteral("None");
    f.kind = QStringLiteral("none");
    SavedText::Episode e;
    e.title = QStringLiteral("Private episode");
    e.podcast = QStringLiteral("My Patreon");
    e.favorite = true;
    e.feedHash = SavedText::feedHash(feed);
    e.guidHash = SavedText::guidHash(guid);
    e.mediaHash = SavedText::mediaHash(media);
    QCOMPARE(e.feedHash.size(), 16);
    QCOMPARE(e.guidHash.size(), 16);
    QCOMPARE(e.mediaHash.size(), 16);
    f.episodes.append(e);
    doc.folders.append(f);
    const QString text = SavedText::render(doc, stHeader(), true);
    QVERIFY(!text.contains(QStringLiteral("SECRETTOKEN")));
    QVERIFY(!text.contains(QStringLiteral("0123456789abcdef0123")));
    QVERIFY(!text.contains(QStringLiteral("user")));
    QVERIFY(!text.contains(QStringLiteral("pw@")));
    QVERIFY(!text.contains(QStringLiteral("media.example")));
    QVERIFY(!text.contains(QStringLiteral("http")));
}

void DataTest::savedText_hashes()
{
    // One feed in different spellings gives one hash; the user name does not count
    const QString h = SavedText::feedHash(QStringLiteral("https://Feeds.Example/Show.xml"));
    QCOMPARE(SavedText::feedHash(QStringLiteral("http://feeds.example/show.xml/")), h);
    QCOMPARE(SavedText::feedHash(QStringLiteral("feed://feeds.example/show.xml")), h);
    QCOMPARE(SavedText::feedHash(QStringLiteral("https://u:p@feeds.example/show.xml")), h);
    QVERIFY(SavedText::feedHash(QStringLiteral("https://feeds.example/other.xml")) != h);
    QVERIFY(SavedText::feedHash(QString()).isEmpty());
    // Media address: query and fragment do not count
    QCOMPARE(SavedText::mediaHash(QStringLiteral("https://cdn.example/a.mp3?token=1#t=5")),
             SavedText::mediaHash(QStringLiteral("https://cdn.example/a.mp3?token=2")));
    QCOMPARE(SavedText::guidHash(QStringLiteral("  abc \n")), SavedText::guidHash(QStringLiteral("abc")));
    QVERIFY(SavedText::guidHash(QStringLiteral("abc")) != SavedText::guidHash(QStringLiteral("abd")));
    QVERIFY(SavedText::guidHash(QString()).isEmpty());
    QCOMPARE(SavedText::stripUserinfo(QStringLiteral("https://a:b@host/x@y?z=@")), QStringLiteral("https://host/x@y?z=@"));
    QCOMPARE(SavedText::stripUserinfo(QStringLiteral("https://host/x")), QStringLiteral("https://host/x"));
    // Known value: SHA-256("abc") starts with ba7816bf8f01cfea
    QCOMPARE(SavedText::hash16(QStringLiteral("abc")), QStringLiteral("ba7816bf8f01cfea"));
}

void DataTest::savedText_parserRobustness()
{
    const QString ep1 = QStringLiteral("<!-- sailcast:ep f=8c41d2e7aa90b315 g=c07a5e19b2d4f630 p=2026-11-14 -->");
    const QString ep2 = QStringLiteral("<!-- sailcast:ep f=3f2a9c0b71d4e8a5 g=9b1e44c0d2a7f318 fav=5 mv=1 -->");
    const QString head = QStringLiteral("<!-- sailcast-export v=1 -->\n");
    SavedText::Doc d;
    SavedText::ParseStats st;

    // Editor changes: other list marks and dashes, no indent for the quote, CRLF, BOM, extra blank lines
    QString edited = QString(QChar(0xFEFF)) + head + QStringLiteral("\r\n\r\n## Tech  \r\n<!-- sailcast:folder kind=podcast -->\r\n\r\n\r\n### One\r\n")
            + ep1 + QStringLiteral("\r\n* 0:09:11 - Name - with dash\r\n> a\r\n>b\r\n+ 1:00:00 \u2014 Em\r\n  >   indented\r\n- 0:00:05\r\n");
    QVERIFY(SavedText::parse(edited, &d, &st));
    QCOMPARE(st.episodes, 1);
    QCOMPARE(st.notRead, 0);
    const SavedText::Episode &e = d.folders.at(0).episodes.at(0);
    QCOMPARE(e.bookmarks.size(), 3);
    QCOMPARE(e.bookmarks.at(0).seconds, 551);
    QCOMPARE(e.bookmarks.at(0).name, QStringLiteral("Name - with dash"));
    QCOMPARE(e.bookmarks.at(0).note, QStringLiteral("a\nb"));
    QCOMPARE(e.bookmarks.at(1).seconds, 3600);
    QCOMPARE(e.bookmarks.at(1).name, QStringLiteral("Em"));
    QCOMPARE(e.bookmarks.at(1).note, QStringLiteral("  indented"));
    QCOMPARE(e.bookmarks.at(2).seconds, 5);
    QVERIFY(e.bookmarks.at(2).note.isEmpty());

    // The same file with trailing spaces added or removed reads the same
    QString spaced = QStringLiteral("# T\n") + head + QStringLiteral("## F  \n### E  \n") + ep1 + QStringLiteral("  \n- 0:00:10 \u2013 N   \n  > l1   \n  > l2\n");
    QVERIFY(SavedText::parse(spaced, &d, &st));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(0).note, QStringLiteral("l1\nl2"));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(0).name, QStringLiteral("N"));

    // Note that starts with ">" survives (nested quote) and ">>" from an editor stays as written
    QVERIFY(SavedText::parse(head + QStringLiteral("## F\n### E\n") + ep1 + QStringLiteral("\n- 0:00:10\n  > > inner\n  >> x\n"), &d, &st));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(0).note, QStringLiteral("> inner\n> x"));

    // Comment line deleted: the block is skipped, its lines never go to the episode before
    const QString noComment = head + QStringLiteral("## F\n### A\n") + ep1 + QStringLiteral("\n- 0:00:01\n### B\n- 0:00:02\n  > note\n### C\n")
            + ep2 + QStringLiteral("\n- 0:00:03\n");
    QVERIFY(SavedText::parse(noComment, &d, &st));
    QCOMPARE(st.episodes, 2);
    QCOMPARE(st.skippedBlocks, 1);
    QCOMPARE(st.notRead, 1);
    QCOMPARE(d.folders.at(0).episodes.at(0).title, QStringLiteral("A"));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.size(), 1);
    QCOMPARE(d.folders.at(0).episodes.at(1).title, QStringLiteral("C"));
    QCOMPARE(d.folders.at(0).episodes.at(1).bookmarks.at(0).seconds, 3);
    QVERIFY(d.folders.at(0).episodes.at(1).favorite && d.folders.at(0).episodes.at(1).moved);

    // "###" deleted, comment stays: two comments in one block, both skipped
    QVERIFY(SavedText::parse(head + QStringLiteral("## F\n### A\n") + ep1 + QStringLiteral("\n- 0:00:01\n") + ep2 + QStringLiteral("\n- 0:00:02\n"), &d, &st));
    QCOMPARE(st.episodes, 0);
    QCOMPARE(st.skippedBlocks, 1);

    // Lines before the first "###" and lines of nobody are counted, not attached
    QVERIFY(SavedText::parse(head + QStringLiteral("- 0:00:01\n> x\n## F\n- 0:00:02\n### A\n") + ep1 + QStringLiteral("\n"), &d, &st));
    QCOMPARE(st.notRead, 3);
    QCOMPARE(st.episodes, 1);

    // A folder comment counts only directly after its "##"; unknown keys and a header behind a lead-in line
    QVERIFY(SavedText::parse(QStringLiteral("Notes lead-in\n") + head + QStringLiteral("## F\ntext\n<!-- sailcast:folder kind=own -->\n### A\n")
                             + QStringLiteral("<!-- sailcast:ep g=c07a5e19b2d4f630 future=1 -->\n"), &d, &st));
    QVERIFY(d.folders.at(0).kind.isEmpty());
    QCOMPARE(st.episodes, 1);
    // Header may be missing if an episode comment is there; the other comment form works too
    QVERIFY(SavedText::parse(QStringLiteral("## F\n### A\n[//]: # (sailcast:ep g=c07a5e19b2d4f630)\n"), &d, &st));
    QCOMPARE(st.episodes, 1);
    // Episode without any key is skipped
    QVERIFY(SavedText::parse(head + QStringLiteral("## F\n### A\n<!-- sailcast:ep p=2026-01-01 -->\n"), &d, &st));
    QCOMPARE(st.skippedBlocks, 1);
    // Bad hashes, a bad date and a hash in capitals
    QVERIFY(SavedText::parse(head + QStringLiteral("## F\n### A\n<!-- sailcast:ep f=XYZ g=C07A5E19B2D4F630 p=yesterday -->\n"), &d, &st));
    QVERIFY(d.folders.at(0).episodes.at(0).feedHash.isEmpty());
    QCOMPARE(d.folders.at(0).episodes.at(0).guidHash, QStringLiteral("c07a5e19b2d4f630"));
    QVERIFY(d.folders.at(0).episodes.at(0).published.isEmpty());
    // Episodes before any "##": folder of unknown kind
    QVERIFY(SavedText::parse(head + QStringLiteral("### A\n") + ep1 + QStringLiteral("\n"), &d, &st));
    QVERIFY(d.folders.at(0).name.isEmpty() && d.folders.at(0).kind.isEmpty());
    // Seconds range
    QVERIFY(SavedText::parse(head + QStringLiteral("## F\n### A\n") + ep1 + QStringLiteral("\n- 999:59:59\n- 0:60:00\n- 1000:00:00\n"), &d, &st));
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.size(), 1);
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.at(0).seconds, 999 * 3600 + 59 * 60 + 59);

    // Not our file / newer version
    QVERIFY(!SavedText::parse(QStringLiteral("# Shopping list\n- milk\n"), &d, &st));
    QCOMPARE(st.error, SavedText::NotSailcast);
    QVERIFY(!SavedText::parse(QStringLiteral("<!-- sailcast-export v=2 -->\n## F\n### A\n") + ep1 + QStringLiteral("\n"), &d, &st));
    QCOMPARE(st.error, SavedText::NewerVersion);
    // Two exports one after the other: both read (the importer merges duplicates)
    const QString one = head + QStringLiteral("## F\n### A\n") + ep1 + QStringLiteral("\n- 0:00:01\n");
    QVERIFY(SavedText::parse(one + QStringLiteral("\n") + one, &d, &st));
    QCOMPARE(st.episodes, 2);
}

void DataTest::savedText_limitsAndEncoding()
{
    SavedText::Doc d;
    SavedText::ParseStats st;
    // UTF-16 and binary are refused with their own error, UTF-8 with BOM is read
    QByteArray utf16("\xFF\xFE#\0 \0", 6);
    QVERIFY(!SavedText::parseBytes(utf16, &d, &st));
    QCOMPARE(st.error, SavedText::NotText);
    QVERIFY(!SavedText::parseBytes(QByteArray("abc\0def", 7), &d, &st));
    QCOMPARE(st.error, SavedText::NotText);
    const QByteArray ok = QByteArray("\xEF\xBB\xBF") + QByteArray("<!-- sailcast-export v=1 -->\n## F\n### \xC3\x84 title\n"
                                                                   "<!-- sailcast:ep g=c07a5e19b2d4f630 -->\n");
    QVERIFY(SavedText::parseBytes(ok, &d, &st));
    QCOMPARE(d.folders.at(0).episodes.at(0).title, QString::fromUtf8("\xC3\x84 title"));
    // Too large
    QVERIFY(!SavedText::parseBytes(QByteArray(int(SavedText::MaxFileBytes) + 1, 'a'), &d, &st));
    QCOMPARE(st.error, SavedText::TooLarge);
    // Too many episodes: stops with an error
    QString many = QStringLiteral("<!-- sailcast-export v=1 -->\n## F\n");
    for (int i = 0; i < SavedText::MaxEpisodes + 1; ++i) {
        many += QStringLiteral("### E\n<!-- sailcast:ep g=c07a5e19b2d4f630 -->\n");
    }
    QVERIFY(!SavedText::parse(many, &d, &st));
    QCOMPARE(st.error, SavedText::TooLarge);
    // A line over 64 kB is not read, the rest is
    QVERIFY(SavedText::parse(QStringLiteral("<!-- sailcast-export v=1 -->\n## F\n### E\n<!-- sailcast:ep g=c07a5e19b2d4f630 -->\n- 0:00:01\n  > ")
                             + QString(SavedText::MaxLineChars + 1, QLatin1Char('x')) + QStringLiteral("\n- 0:00:02\n"), &d, &st));
    QCOMPARE(st.notRead, 1);
    QCOMPARE(d.folders.at(0).episodes.at(0).bookmarks.size(), 2);

    // Notes: cut at 10000 characters without splitting an emoji, no trailing spaces, no control characters
    QString longNote(SavedText::MaxNoteChars - 1, QLatin1Char('a'));
    longNote += QStringLiteral("\U0001F600 more");
    const QString cut = SavedText::normalizeNote(longNote);
    QCOMPARE(cut.size(), SavedText::MaxNoteChars - 1);
    QVERIFY(!cut.at(cut.size() - 1).isHighSurrogate());
    QCOMPARE(SavedText::normalizeNote(QStringLiteral("a  \r\nb\t\n\n\n")), QStringLiteral("a\nb"));
    QCOMPARE(SavedText::normalizeNote(QString(QChar(0)) + QStringLiteral("x\u202Ey")), QStringLiteral("xy"));
    QCOMPARE(SavedText::cleanLine(QStringLiteral("  a\nb\tc\x01 ")), QStringLiteral("a b\tc"));
}

void DataTest::savedExport_documentPrivacyFilesAndLanguages()
{
    const QString lrelease = QStandardPaths::findExecutable(QStringLiteral("lrelease-qt5")).isEmpty()
            ? QStandardPaths::findExecutable(QStringLiteral("lrelease")) : QStandardPaths::findExecutable(QStringLiteral("lrelease-qt5"));
    if (lrelease.isEmpty()) {
        QSKIP("lrelease not found");
    }
    const QString qmDir = m_root + QStringLiteral("/qm");
    QVERIFY(QDir().mkpath(qmDir));
    const QStringList langs = QStringList() << QStringLiteral("de") << QStringLiteral("en") << QStringLiteral("fr");
    for (int i = 0; i < langs.size(); ++i) {
        const QString ts = QFINDTESTDATA(QStringLiteral("../../translations/harbour-sailcast-%1.ts").arg(langs.at(i)));
        QVERIFY2(!ts.isEmpty(), "translations not found");
        QCOMPARE(QProcess::execute(lrelease, QStringList() << QStringLiteral("-silent") << ts << QStringLiteral("-qm")
                                   << qmDir + QStringLiteral("/harbour-sailcast-%1.qm").arg(langs.at(i))), 0);
    }
    qputenv("SAILCAST_TRANSLATIONS", qmDir.toLocal8Bit());

    // Show A in the folder "Radio", with a web page; show Z without folder; a private feed (login, key in
    // the address, GUID = media address with the key); one episode moved by hand to an own folder
    const Show a = addShow(QStringLiteral("Alpha Show"), 2);
    QVERIFY(db()->setPodcastMetadata(a.id, QStringLiteral("Alpha Show"), QStringLiteral("https://alpha.example/web"),
                                     QString(), QString(), QString()));
    const Show z = addShow(QStringLiteral("Zulu Show"), 1);
    const qint64 radio = db()->createFolder(QStringLiteral("Radio"));
    QVERIFY(db()->setPodcastFolder(a.id, radio));
    const QString privateFeed = QStringLiteral("https://user:pw@feeds.example/private/0123456789abcdef0123456789abcdef/feed.xml?auth=SECRETTOKEN");
    const qint64 priv = db()->addPodcast(privateFeed, QStringLiteral("Private Show"), false);
    ParsedFeed feed;
    feed.title = QStringLiteral("Private Show");
    ParsedEpisode pe;
    pe.guid = QStringLiteral("https://media.example/0123456789abcdef0123/ep1.mp3?auth=SECRETTOKEN");
    pe.title = QStringLiteral("Secret episode");
    pe.url = pe.guid;
    pe.mimeType = QStringLiteral("audio/mpeg");
    pe.published = 1700000000;
    pe.duration = 3 * 3600 + 20 * 60;
    feed.episodes.append(pe);
    db()->applyFeed(priv, feed, QString(), QString());
    const qint64 secret = db()->findEpisodeByGuid(priv, pe.guid);
    QVERIFY(secret > 0);

    const QString longNote(500, QLatin1Char('n'));
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    QVERIFY(db()->addBookmark(a.episodes.at(0), 551, 1766200000) > 0);
    const qint64 bm2 = db()->addBookmark(a.episodes.at(0), 1931, 1766200100);
    QVERIFY(bm2 > 0);
    QVERIFY(db()->setBookmarkTitle(bm2, QStringLiteral("Boot process")));
    QVERIFY(db()->setBookmarkNote(bm2, longNote + QStringLiteral("\n# line two")));
    QVERIFY(db()->addBookmark(a.episodes.at(1), 60, 1766200200) > 0);           // bookmark only, newer episode of A
    QVERIFY(db()->setFavorite(z.episodes.at(0), true));
    QVERIFY(db()->setFavorite(secret, true));
    QVERIFY(db()->addBookmark(secret, 5, 1766200300) > 0);
    const qint64 mine = db()->createFavoriteFolder(QStringLiteral("My tests"));
    const QString mineKey = QStringLiteral("f:") + QString::number(mine);
    QVERIFY(db()->moveSaved(secret, mineKey));
    const QString radioKey = QStringLiteral("p:") + QString::number(radio);

    // Counts
    QVariantMap c = m_core->exportSavedCounts();
    QCOMPARE(c.value(QStringLiteral("episodes")).toInt(), 4);
    QCOMPARE(c.value(QStringLiteral("favorites")).toInt(), 3);
    QCOMPARE(c.value(QStringLiteral("bookmarks")).toInt(), 4);
    c = m_core->exportSavedCounts(QStringLiteral("favorites"));
    QCOMPARE(c.value(QStringLiteral("episodes")).toInt(), 3);
    QCOMPARE(c.value(QStringLiteral("bookmarks")).toInt(), 0);
    c = m_core->exportSavedCounts(QStringLiteral("bookmarks"));
    QCOMPARE(c.value(QStringLiteral("episodes")).toInt(), 3);
    QCOMPARE(c.value(QStringLiteral("favorites")).toInt(), 0);
    c = m_core->exportSavedCounts(QStringLiteral("both"), radioKey);
    QCOMPARE(c.value(QStringLiteral("episodes")).toInt(), 2);
    c = m_core->exportSavedCounts(QStringLiteral("both"), QStringLiteral("none"));
    QCOMPARE(c.value(QStringLiteral("episodes")).toInt(), 1);
    c = m_core->exportSavedCounts(QStringLiteral("both"), QStringLiteral("f:99999"));
    QCOMPARE(c.value(QStringLiteral("episodes")).toInt(), 0);

    // The full text: structure, order, whole notes, the folder by hand
    const QString full = m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), true);
    SavedText::Doc doc;
    SavedText::ParseStats st;
    QVERIFY2(SavedText::parse(full, &doc, &st), qPrintable(full));
    QCOMPARE(st.episodes, 4);
    QCOMPARE(st.bookmarks, 4);
    QCOMPARE(st.skippedBlocks, 0);
    QCOMPARE(st.notRead, 0);
    QCOMPARE(doc.folders.size(), 3);
    QCOMPARE(doc.folders.at(0).name, QStringLiteral("Radio"));
    QCOMPARE(doc.folders.at(0).kind, QStringLiteral("podcast"));
    QCOMPARE(doc.folders.at(1).name, QStringLiteral("My tests"));
    QCOMPARE(doc.folders.at(1).kind, QStringLiteral("own"));
    QCOMPARE(doc.folders.at(2).name, QStringLiteral("No folder"));
    QCOMPARE(doc.folders.at(2).kind, QStringLiteral("none"));
    // In Radio: the podcast A-Z, newest episode first (here one podcast: episode 2 before episode 1)
    QCOMPARE(doc.folders.at(0).episodes.size(), 2);
    QCOMPARE(doc.folders.at(0).episodes.at(0).title, QStringLiteral("Episode 2"));
    QCOMPARE(doc.folders.at(0).episodes.at(1).title, QStringLiteral("Episode 1"));
    const SavedText::Episode &first = doc.folders.at(0).episodes.at(1);
    QVERIFY(first.favorite);
    QVERIFY(!first.moved);
    QCOMPARE(first.bookmarks.size(), 2);
    QCOMPARE(first.bookmarks.at(0).seconds, 551);
    QCOMPARE(first.bookmarks.at(1).name, QStringLiteral("Boot process"));
    QCOMPARE(first.bookmarks.at(1).note, longNote + QStringLiteral("\n# line two"));         // not cut at 300
    QCOMPARE(first.feedHash, SavedText::feedHash(db()->podcast(a.id).url));
    QCOMPARE(first.guidHash, SavedText::guidHash(db()->episode(a.episodes.at(0)).guid));
    QCOMPARE(first.bookmarkTime, qint64(1766200100));
    QCOMPARE(first.favTime, db()->favoriteTimes().value(a.episodes.at(0)));
    QVERIFY(!doc.folders.at(0).episodes.at(0).favorite);                                     // episode 2: bookmark only
    QVERIFY(doc.folders.at(1).episodes.at(0).moved);
    QVERIFY(doc.folders.at(1).episodes.at(0).favorite);
    QVERIFY(full.contains(QStringLiteral("https://alpha.example/web")));
    QVERIFY(full.contains(QStringLiteral("Alpha Show \u00b7 ")));
    QVERIFY(full.contains(QStringLiteral("3 h 20 min")));

    // Privacy: nothing of the private feed, its GUID or its media address, no link for it
    const char *const secrets[] = { "SECRETTOKEN", "user:pw", "0123456789abcdef0123", "media.example", "feeds.example", "pw@" };
    for (size_t i = 0; i < sizeof(secrets) / sizeof(secrets[0]); ++i) {
        QVERIFY2(!full.contains(QString::fromLatin1(secrets[i])), secrets[i]);
    }
    QVERIFY(!full.contains(QStringLiteral("example.org")));          // the media addresses of the other shows
    QVERIFY(doc.folders.at(1).episodes.at(0).link.isEmpty());

    // Reading version: no machine lines, refused by the reader
    const QString read = m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), false);
    QVERIFY(!read.contains(QStringLiteral("sailcast:")));
    QVERIFY(!read.contains(QStringLiteral("<!--")));                 // (462) no comment line at all in the reading version
    QVERIFY(!SavedText::parse(read, &doc, &st));
    QCOMPARE(st.error, SavedText::ReadOnlyCopy);

    // Languages: the words change, the structure does not
    QList<SavedText::Doc> docs;
    QStringList texts;
    for (int i = 0; i < langs.size(); ++i) {
        const QString t = m_core->renderSaved(QStringLiteral("both"), QString(), langs.at(i), true);
        texts << t;
        SavedText::Doc d;
        QVERIFY2(SavedText::parse(t, &d, &st), qPrintable(langs.at(i)));
        QCOMPARE(st.episodes, 4);
        QCOMPARE(st.bookmarks, 4);
        docs << d;
        QVERIFY(m_core->m_exportLang.isEmpty());
    }
    QVERIFY(texts.at(0).startsWith(QStringLiteral("# Sailcast \u2013 Gemerkt \u2013 ")));      // de
    QVERIFY(texts.at(1).startsWith(QStringLiteral("# Sailcast \u2013 Saved \u2013 ")));        // en
    QVERIFY(texts.at(2).startsWith(QStringLiteral("# Sailcast \u2013 Enregistr")));            // fr
    QVERIFY(texts.at(0).contains(QStringLiteral("## Kein Ordner")));
    QVERIFY(texts.at(2).contains(QStringLiteral("## Aucun dossier")));
    QVERIFY(texts.at(0).contains(QStringLiteral("4 Folgen \u00b7 3 Favoriten \u00b7 4 Lesezeichen")));
    QVERIFY(texts.at(1).contains(QStringLiteral("4 episodes \u00b7 3 favorites \u00b7 4 bookmarks")));
    for (int i = 1; i < docs.size(); ++i) {
        QCOMPARE(docs.at(i).folders.size(), docs.at(0).folders.size());
        for (int f = 0; f < docs.at(0).folders.size(); ++f) {
            QCOMPARE(docs.at(i).folders.at(f).kind, docs.at(0).folders.at(f).kind);
            for (int e = 0; e < docs.at(0).folders.at(f).episodes.size(); ++e) {
                const SavedText::Episode &x = docs.at(0).folders.at(f).episodes.at(e);
                const SavedText::Episode &y = docs.at(i).folders.at(f).episodes.at(e);
                QCOMPARE(y.guidHash, x.guidHash);
                QCOMPARE(y.feedHash, x.feedHash);
                QCOMPARE(y.published, x.published);
                QCOMPARE(y.favorite, x.favorite);
                QCOMPARE(y.bookmarks.size(), x.bookmarks.size());
            }
        }
    }
    // The date of the German file is written the German way
    QVERIFY(QRegularExpression(QStringLiteral("\\d{1,2}\\. \\w+\\.? 20\\d\\d")).match(texts.at(0)).hasMatch());

    // One folder: title with the folder, file name with the folder
    const QString oneFolder = m_core->renderSaved(QStringLiteral("both"), mineKey, QStringLiteral("en"), true);
    QVERIFY(oneFolder.startsWith(QStringLiteral("# Sailcast \u2013 Saved: My tests \u2013 ")));
    QVERIFY(!oneFolder.contains(QStringLiteral("## Radio")));
    QVERIFY(m_core->exportSavedFileInfo(mineKey).value(QStringLiteral("name")).toString().startsWith(QStringLiteral("sailcast-saved-My-tests-")));
    // Favorites only: no bookmark lines and no bookmark count
    const QString favs = m_core->renderSaved(QStringLiteral("favorites"), QString(), QStringLiteral("en"), true);
    QVERIFY(!favs.contains(QStringLiteral("\n- 0:")));
    QVERIFY(!favs.contains(QStringLiteral("bookmark")));

    // Files: Downloads, .md with the machine lines, replace or a new name; for Notes a .txt reading version
    QVERIFY(m_core->exportSavedFileInfo().value(QStringLiteral("name")).toString().startsWith(QStringLiteral("sailcast-saved-")));
    const QString path = m_core->exportSavedToFile(QStringLiteral("both"), QString(), QStringLiteral("en"), true);
    QVERIFY(!path.isEmpty());
    QVERIFY(path.endsWith(QStringLiteral(".md")));
    QVERIFY(path.contains(QStringLiteral("/Downloads/")));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    f.close();
    QVERIFY(!bytes.startsWith("\xEF\xBB\xBF"));
    QVERIFY(SavedText::parseBytes(bytes, &doc, &st));
    QCOMPARE(st.episodes, 4);
    QVERIFY(m_core->exportSavedFileInfo().value(QStringLiteral("exists")).toBool());
    const QString second = m_core->exportSavedToFile(QStringLiteral("both"), QString(), QStringLiteral("en"), false);
    QVERIFY(second != path && second.endsWith(QStringLiteral("-2.md")));
    QCOMPARE(m_core->exportSavedToFile(QStringLiteral("both"), QString(), QStringLiteral("en"), true), path);
    // Text for sharing
    const QVariantMap share = m_core->exportSavedText(QStringLiteral("both"), QString(), QStringLiteral("fr"));
    QVERIFY(!share.value(QStringLiteral("tooLarge")).toBool());
    QVERIFY(share.value(QStringLiteral("text")).toString().contains(QStringLiteral("Aucun dossier")));
    // Nothing in the selection: no file, a message
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QVERIFY(m_core->exportSavedToFile(QStringLiteral("both"), QStringLiteral("f:99999"), QString(), true).isEmpty());
    QVERIFY(m_core->exportSavedText(QStringLiteral("both"), QStringLiteral("f:99999"), QString()).isEmpty());
    QCOMPARE(messages.count(), 1);
    qunsetenv("SAILCAST_TRANSLATIONS");
}

// (461) The three .qm files of the export languages in a folder of the test (SAILCAST_TRANSLATIONS)
static bool setupExportTranslations(const QString &root)
{
    const QString lrelease = QStandardPaths::findExecutable(QStringLiteral("lrelease-qt5")).isEmpty()
            ? QStandardPaths::findExecutable(QStringLiteral("lrelease")) : QStandardPaths::findExecutable(QStringLiteral("lrelease-qt5"));
    if (lrelease.isEmpty()) {
        return false;
    }
    const QString qmDir = root + QStringLiteral("/qm");
    QDir().mkpath(qmDir);
    const QStringList langs = QStringList() << QStringLiteral("de") << QStringLiteral("en") << QStringLiteral("fr");
    for (int i = 0; i < langs.size(); ++i) {
        const QString ts = QFINDTESTDATA(QStringLiteral("../../translations/harbour-sailcast-%1.ts").arg(langs.at(i)));
        if (ts.isEmpty() || QProcess::execute(lrelease, QStringList() << QStringLiteral("-silent") << ts << QStringLiteral("-qm")
                                              << qmDir + QStringLiteral("/harbour-sailcast-%1.qm").arg(langs.at(i))) != 0) {
            return false;
        }
    }
    qputenv("SAILCAST_TRANSLATIONS", qmDir.toLocal8Bit());
    return true;
}

void DataTest::savedExport_privacyEdgesOrderAndSpeed()
{
    if (!setupExportTranslations(m_root)) {
        QSKIP("lrelease or translations not found");
    }
    // A podcast without a title is named by its address: the file gets the host only
    const qint64 untitled = db()->addPodcast(QStringLiteral("https://u:p@untitled.example/x/0123456789abcdef0123456789abcdef/f.xml?auth=TOKEN2"),
                                             QString(), false);
    ParsedFeed f1;
    ParsedEpisode e1;
    e1.guid = QStringLiteral("g-untitled");
    e1.title = QStringLiteral("Untitled episode");
    e1.url = QStringLiteral("https://untitled.example/m.mp3?auth=TOKEN2");
    e1.published = 1700000000;
    f1.episodes.append(e1);
    db()->applyFeed(untitled, f1, QString(), QString());
    QVERIFY(db()->setFavorite(db()->findEpisodeByGuid(untitled, QStringLiteral("g-untitled")), true));

    // A public podcast whose episode link carries a key: the link of the podcast instead
    const qint64 pub = db()->addPodcast(QStringLiteral("https://pub.example/feed.xml"), QStringLiteral("Public Show"), false);
    ParsedFeed f2;
    ParsedEpisode e2;
    e2.guid = QStringLiteral("g-pub");
    e2.title = QStringLiteral("Public episode");
    e2.link = QStringLiteral("https://pub.example/ep?auth=TOKEN3");
    e2.url = QStringLiteral("https://pub.example/m.mp3");
    e2.published = 1700000100;
    f2.episodes.append(e2);
    db()->applyFeed(pub, f2, QString(), QString());
    QVERIFY(db()->setPodcastMetadata(pub, QStringLiteral("Public Show"), QStringLiteral("https://pub.example/web"), QString(), QString(), QString()));
    QVERIFY(db()->setFavorite(db()->findEpisodeByGuid(pub, QStringLiteral("g-pub")), true));

    // A clean address but a login: no link at all
    const qint64 login = db()->addPodcast(QStringLiteral("https://login.example/feed.xml"), QStringLiteral("Login Show"), false);
    QVERIFY(db()->setPodcastMetadata(login, QStringLiteral("Login Show"), QStringLiteral("https://login.example/web"), QString(), QString(), QString()));
    QVERIFY(db()->setAuthUser(login, QStringLiteral("someone")));
    ParsedFeed f3;
    ParsedEpisode e3;
    e3.guid = QStringLiteral("g-login");
    e3.title = QStringLiteral("Login episode");
    e3.url = QStringLiteral("https://login.example/m.mp3");
    e3.published = 1700000200;
    f3.episodes.append(e3);
    db()->applyFeed(login, f3, QString(), QString());
    QVERIFY(db()->setFavorite(db()->findEpisodeByGuid(login, QStringLiteral("g-login")), true));

    const QString text = m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), true);
    QVERIFY(text.contains(QStringLiteral("untitled.example \u00b7 ")));
    for (const char *secret : { "TOKEN2", "TOKEN3", "u:p", "0123456789abcdef0123", "someone", "login.example", "https://pub.example/ep" }) {
        QVERIFY2(!text.contains(QString::fromLatin1(secret)), secret);
    }
    QVERIFY(text.contains(QStringLiteral("\nhttps://pub.example/web\n")));        // the link of the podcast
    QVERIFY(!text.contains(QStringLiteral("https://login.example")));

    // Two podcasts in one folder: A-Z, whatever the order of subscribing
    const Show beta = addShow(QStringLiteral("Beta Show"), 1);
    const Show alpha = addShow(QStringLiteral("Alpha Show"), 1);
    const qint64 folder = db()->createFolder(QStringLiteral("Both"));
    QVERIFY(db()->setPodcastFolder(beta.id, folder));
    QVERIFY(db()->setPodcastFolder(alpha.id, folder));
    QVERIFY(db()->setFavorite(beta.episodes.at(0), true));
    QVERIFY(db()->addBookmark(alpha.episodes.at(0), 7, 1000) > 0);
    const QString key = QStringLiteral("p:") + QString::number(folder);
    SavedText::Doc doc;
    SavedText::ParseStats st;
    QVERIFY(SavedText::parse(m_core->renderSaved(QStringLiteral("both"), key, QStringLiteral("en"), true), &doc, &st));
    QCOMPARE(doc.folders.size(), 1);
    QCOMPARE(doc.episodeCount(), 2);
    QCOMPARE(doc.folders.at(0).episodes.at(0).guidHash, SavedText::guidHash(db()->episode(alpha.episodes.at(0)).guid));
    // Favorites only: a folder that holds only a bookmark episode has no heading
    const QString favs = m_core->renderSaved(QStringLiteral("favorites"), QString(), QStringLiteral("en"), true);
    QVERIFY(favs.contains(QStringLiteral("Beta Show")));
    QVERIFY(!favs.contains(QStringLiteral("Alpha Show")));
    QVERIFY(m_core->renderSaved(QStringLiteral("favorites"), QStringLiteral("p:99999"), QString(), true).isEmpty());
    // "No folder": title and ASCII file name in every language
    const QString none = m_core->renderSaved(QStringLiteral("both"), QStringLiteral("none"), QStringLiteral("de"), true);
    QVERIFY(none.startsWith(QStringLiteral("# Sailcast \u2013 Gemerkt: Kein Ordner \u2013 ")));
    QVERIFY(m_core->exportSavedFileInfo(QStringLiteral("none")).value(QStringLiteral("name")).toString().startsWith(QStringLiteral("sailcast-saved-no-folder-")));
    // A language set for an export that finds nothing is put back
    QVERIFY(m_core->exportSavedToFile(QStringLiteral("both"), QStringLiteral("f:99999"), QStringLiteral("de"), true).isEmpty());
    QVERIFY(m_core->m_exportLang.isEmpty());
    QCOMPARE(m_core->exportDurationText(10), QStringLiteral("0 min"));
    QCOMPARE(m_core->exportDurationText(2 * 3600 + 14 * 60), QStringLiteral("2 h 14 min"));

    // Speed: 8 podcasts with 250 episodes, every episode a favorite with a bookmark
    QList<Show> shows;
    for (int i = 0; i < 8; ++i) {
        shows.append(addShow(QStringLiteral("Speed %1").arg(i), 250));
    }
    for (int i = 0; i < shows.size(); ++i) {
        for (int j = 0; j < shows.at(i).episodes.size(); ++j) {
            QVERIFY(db()->setFavorite(shows.at(i).episodes.at(j), true));
            QVERIFY(db()->addBookmark(shows.at(i).episodes.at(j), 30 + j, 1000 + j) > 0);
        }
    }
    QElapsedTimer timer;
    timer.start();
    const QVariantMap counts = m_core->exportSavedCounts();
    const qint64 countsMs = timer.elapsed();
    QVERIFY(counts.value(QStringLiteral("episodes")).toInt() >= 2000);
    timer.restart();
    const QString big = m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), true);
    const qint64 renderMs = timer.elapsed();
    qDebug() << "saved export of" << counts.value(QStringLiteral("episodes")).toInt() << "episodes: counts" << countsMs << "ms, text" << renderMs << "ms";
    QVERIFY2(countsMs < 1000, "counts too slow");
    QVERIFY2(renderMs < 4000, "export too slow");
    QVERIFY(SavedText::parse(big, &doc, &st));
    QCOMPARE(st.episodes, counts.value(QStringLiteral("episodes")).toInt());
    // (461) step 3: planning the import of the same file (everything is there already)
    SavedText::Plan bigPlan;
    timer.restart();
    QVERIFY(m_core->planSavedImport(doc, &bigPlan));
    const qint64 planMs = timer.elapsed();
    qDebug() << "plan of" << bigPlan.found << "episodes:" << planMs << "ms";
    QVERIFY2(planMs < 3000, "plan too slow");
    QCOMPARE(bigPlan.matched, bigPlan.found);
    QCOMPARE(bigPlan.favoritesNew, 0);
    QCOMPARE(bigPlan.bookmarksNew, 0);
    qunsetenv("SAILCAST_TRANSLATIONS");
}

// ---------------------------------------------------------------- (461) Saved text: the plan of reading it again

namespace {
// One export-like block for the tests: an episode with its hashes taken from the database
SavedText::Episode stFromDb(Database *db, qint64 episodeId, bool favorite, int bookmarkSecond = -1)
{
    const EpisodeRow e = db->episode(episodeId);
    const PodcastRow p = db->podcast(e.podcastId);
    SavedText::Episode ep;
    ep.title = e.title;
    ep.podcast = e.podcastTitle;
    ep.feedHash = SavedText::feedHash(p.url);
    ep.guidHash = SavedText::guidHash(e.guid);
    ep.mediaHash = SavedText::mediaHash(e.url);
    ep.published = QDateTime::fromMSecsSinceEpoch(e.published * 1000).toUTC().date().toString(QStringLiteral("yyyy-MM-dd"));
    ep.favorite = favorite;
    if (bookmarkSecond >= 0) {
        SavedText::Bookmark b;
        b.seconds = bookmarkSecond;
        b.name = QStringLiteral("Mark %1").arg(bookmarkSecond);
        b.note = QStringLiteral("Note %1").arg(bookmarkSecond);
        ep.bookmarks.append(b);
        ep.bookmarkTime = 1766000000;
    }
    return ep;
}

SavedText::Doc stDocOf(const QString &folderName, const QString &kind, const QList<SavedText::Episode> &episodes)
{
    SavedText::Doc doc;
    SavedText::Folder f;
    f.name = folderName;
    f.kind = kind;
    f.episodes = episodes;
    doc.folders.append(f);
    return doc;
}
} // namespace

void DataTest::savedImport_planRoundTripAndIdempotence()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 2);
    const Show z = addShow(QStringLiteral("Zulu Show"), 1);
    const qint64 radio = db()->createFolder(QStringLiteral("Radio"));
    QVERIFY(db()->setPodcastFolder(a.id, radio));
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    const qint64 b1 = db()->addBookmark(a.episodes.at(0), 551, 1766200000);
    const qint64 b2 = db()->addBookmark(a.episodes.at(0), 1931, 1766200100);
    QVERIFY(b1 > 0 && b2 > 0);
    QVERIFY(db()->setBookmarkTitle(b2, QStringLiteral("Boot")));
    QVERIFY(db()->setBookmarkNote(b2, QStringLiteral("A note")));
    QVERIFY(db()->setFavorite(z.episodes.at(0), true));
    const qint64 mine = db()->createFavoriteFolder(QStringLiteral("My tests"));
    QVERIFY(db()->moveSaved(z.episodes.at(0), QStringLiteral("f:") + QString::number(mine)));

    const QString text = m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), true);
    SavedText::Doc doc;
    SavedText::ParseStats st;
    QVERIFY(SavedText::parse(text, &doc, &st));

    // The same phone: nothing to do (idempotent), every number says "there already"
    SavedText::Plan plan;
    QVERIFY(m_core->planSavedImport(doc, &plan));
    QCOMPARE(plan.found, 2);
    QCOMPARE(plan.matched, 2);
    QCOMPARE(plan.notOnPhone, 0);
    QCOMPARE(plan.favoritesNew, 0);
    QCOMPARE(plan.bookmarksNew, 0);
    QCOMPARE(plan.bookmarksExisting, 2);
    QCOMPARE(plan.bookmarksCompleted, 0);
    QCOMPARE(plan.keepFolder, 0);                 // the same folder as in the file: nothing differs
    QVERIFY(plan.newFolders.isEmpty());
    QVERIFY(!plan.changesAnything());
    QVERIFY(plan.episodes.isEmpty());

    // A new phone: marks and the own folder are gone, the episodes are there
    QVERIFY(db()->setFavorite(a.episodes.at(0), false));
    QVERIFY(db()->setFavorite(z.episodes.at(0), false));
    db()->removeBookmark(b1);
    db()->removeBookmark(b2);
    QVERIFY(db()->deleteFavoriteFolder(mine));
    QVERIFY(m_core->planSavedImport(doc, &plan));
    QCOMPARE(plan.matched, 2);
    QCOMPARE(plan.favoritesNew, 2);
    QCOMPARE(plan.bookmarksNew, 2);
    QCOMPARE(plan.bookmarksExisting, 0);
    QCOMPARE(plan.keepFolder, 0);
    QCOMPARE(plan.newFolders, QStringList() << QStringLiteral("My tests"));
    QVERIFY(plan.changesAnything());
    QCOMPARE(plan.episodes.size(), 2);
    // The file order, the times of the file, the folder of the moved episode (the one without link is z)
    const SavedText::PlanEpisode &first = plan.episodes.at(0);
    QCOMPARE(first.episodeId, qint64(a.episodes.at(0)));
    QVERIFY(first.setFavorite);
    QVERIFY(first.favTime > 0);
    QCOMPARE(first.bookmarks.size(), 2);
    QCOMPARE(first.bookmarks.at(0).created, qint64(1766200100));
    QCOMPARE(first.bookmarks.at(1).name, QStringLiteral("Boot"));
    QCOMPARE(first.bookmarks.at(1).note, QStringLiteral("A note"));
    QCOMPARE(first.move, SavedText::PlanEpisode::NoMove);          // the folder of the podcast is not a mark
    const SavedText::PlanEpisode &second = plan.episodes.at(1);
    QCOMPARE(second.move, SavedText::PlanEpisode::MoveToNewFolder);
    QCOMPARE(second.newFolder, 0);
    // The planning changed nothing
    QVERIFY(!db()->isFavorite(a.episodes.at(0)));
    QCOMPARE(db()->bookmarks().size(), 0);
    QCOMPARE(db()->savedFolders(true, 2).size(), 1);               // only "Radio"
}

void DataTest::savedImport_matchingEpisodes()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 2);
    const Show b = addShow(QStringLiteral("Beta Show"), 1);
    SavedText::Plan plan;
    const qint64 ep = a.episodes.at(0);
    // The feed in other spellings: http, a user name, a slash at the end
    {
        SavedText::Episode e = stFromDb(db(), ep, true);
        const QString url = db()->podcast(a.id).url;
        e.feedHash = SavedText::feedHash(QString(url).replace(QStringLiteral("https://"), QStringLiteral("http://user:pw@")) + QStringLiteral("/"));
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 1);
        QCOMPARE(plan.episodes.at(0).episodeId, ep);
    }
    // The media address when the GUID changed; title and date when both changed
    {
        SavedText::Episode e = stFromDb(db(), ep, true);
        e.guidHash = SavedText::guidHash(QStringLiteral("other-guid"));
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 1);
        e.mediaHash = SavedText::mediaHash(QStringLiteral("https://elsewhere.example/x.mp3"));
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 1);                                    // title + date
        // the date two days off still fits, five days off does not
        const QDate d = QDate::fromString(e.published, QStringLiteral("yyyy-MM-dd"));
        e.published = d.addDays(2).toString(QStringLiteral("yyyy-MM-dd"));
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 1);
        e.published = d.addDays(5).toString(QStringLiteral("yyyy-MM-dd"));
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 0);
        QCOMPARE(plan.notOnPhone, 1);
        QCOMPARE(plan.missingTitles, QStringList() << QStringLiteral("Episode 1"));
        // another title with the right date is another episode
        e.published = d.toString(QStringLiteral("yyyy-MM-dd"));
        e.title = QStringLiteral("Something else");
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 0);
    }
    // The feed moved to a new address: the GUID in another podcast, if it is the only one and title or date fit
    {
        SavedText::Episode e = stFromDb(db(), ep, true);
        e.feedHash = SavedText::feedHash(QStringLiteral("https://old.example/feed.xml"));
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 1);
        QCOMPARE(plan.episodes.at(0).episodeId, ep);
        // title and date wrong: not taken (a GUID like "1" exists in many feeds)
        e.title = QStringLiteral("Other");
        e.published = QStringLiteral("2020-01-01");
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 0);
        // the same GUID in two podcasts: not unique, not taken
        const qint64 other = db()->addPodcast(QStringLiteral("https://dup.example/feed.xml"), QStringLiteral("Dup"), false);
        ParsedFeed feed;
        ParsedEpisode pe;
        pe.guid = db()->episode(ep).guid;
        pe.title = db()->episode(ep).title;
        pe.url = QStringLiteral("https://dup.example/1.mp3");
        pe.published = db()->episode(ep).published;
        feed.episodes.append(pe);
        db()->applyFeed(other, feed, QString(), QString());
        e = stFromDb(db(), ep, true);
        e.feedHash = SavedText::feedHash(QStringLiteral("https://old.example/feed.xml"));
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 0);
    }
    // A podcast that is there but has no episodes yet (the feed is not updated): the hint
    {
        const qint64 empty = db()->addPodcast(QStringLiteral("https://empty.example/feed.xml"), QStringLiteral("Empty"), false);
        QVERIFY(empty > 0);
        SavedText::Episode e = stFromDb(db(), ep, true);
        e.feedHash = SavedText::feedHash(QStringLiteral("https://empty.example/feed.xml"));
        e.guidHash = SavedText::guidHash(QStringLiteral("gone"));
        e.mediaHash.clear();
        e.title = QStringLiteral("Gone");
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.matched, 0);
        QCOMPARE(plan.notUpdatedPodcasts, 1);
    }
    // A podcast only listened to (not subscribed) counts; a podcast that is being removed does not
    {
        const qint64 prov = db()->addPodcast(QStringLiteral("https://prov.example/feed.xml"), QStringLiteral("Prov"), false, true);
        ParsedFeed feed;
        ParsedEpisode pe;
        pe.guid = QStringLiteral("prov-1");
        pe.title = QStringLiteral("Provisional episode");
        pe.url = QStringLiteral("https://prov.example/1.mp3");
        pe.published = 1700000000;
        feed.episodes.append(pe);
        db()->applyFeed(prov, feed, QString(), QString());
        const qint64 pid = db()->findEpisodeByGuid(prov, QStringLiteral("prov-1"));
        QVERIFY(pid > 0);
        const SavedText::Episode e = stFromDb(db(), pid, true);
        const SavedText::Doc doc = stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e);
        QVERIFY(m_core->planSavedImport(doc, &plan));
        QCOMPARE(plan.matched, 1);
        m_core->m_removal.active = true;
        m_core->m_removal.podcastId = int(prov);
        QVERIFY(m_core->planSavedImport(doc, &plan));
        QCOMPARE(plan.matched, 0);
        QCOMPARE(plan.notOnPhone, 1);
        m_core->m_removal.active = false;
    }
    Q_UNUSED(b);
}

void DataTest::savedImport_foldersAndLimits()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 4);
    const qint64 radio = db()->createFolder(QStringLiteral("Radio"));
    const qint64 news = db()->createFolder(QStringLiteral("Nachrichten \u00d6k"));
    QVERIFY(db()->setPodcastFolder(a.id, radio));
    const qint64 own = db()->createFavoriteFolder(QStringLiteral("Mine"));
    SavedText::Plan plan;
    const auto planOf = [&](const QString &name, const QString &kind, qint64 episode, bool moved) {
        SavedText::Episode e = stFromDb(db(), episode, true);
        e.moved = moved;
        QVERIFY(m_core->planSavedImport(stDocOf(name, kind, QList<SavedText::Episode>() << e), &plan));
    };
    // Without mv nothing is moved
    planOf(QStringLiteral("Mine"), QStringLiteral("own"), a.episodes.at(0), false);
    QCOMPARE(plan.episodes.at(0).move, SavedText::PlanEpisode::NoMove);
    // An own folder by name (case and form of the letters do not matter)
    planOf(QStringLiteral(" MINE "), QStringLiteral("own"), a.episodes.at(0), true);
    QCOMPARE(plan.episodes.at(0).move, SavedText::PlanEpisode::MoveToKey);
    QCOMPARE(plan.episodes.at(0).key, QStringLiteral("f:") + QString::number(own));
    // A folder of the Podcasts page: p: key when it is not the folder of the podcast, nothing when it is
    planOf(QStringLiteral("Nachrichten \u00d6k"), QStringLiteral("podcast"), a.episodes.at(0), true);
    QCOMPARE(plan.episodes.at(0).key, QStringLiteral("p:") + QString::number(news));
    planOf(QStringLiteral("Nachrichten O\u0308k"), QStringLiteral("podcast"), a.episodes.at(0), true);   // decomposed form
    QCOMPARE(plan.episodes.at(0).move, SavedText::PlanEpisode::MoveToKey);
    planOf(QStringLiteral("Radio"), QStringLiteral("podcast"), a.episodes.at(0), true);
    QVERIFY(plan.episodes.isEmpty() || plan.episodes.at(0).move == SavedText::PlanEpisode::NoMove);
    // kind own with the name of a folder of the Podcasts page: a p: mark (no new folder)
    planOf(QStringLiteral("nachrichten \u00f6k"), QStringLiteral("own"), a.episodes.at(0), true);
    QCOMPARE(plan.episodes.at(0).key, QStringLiteral("p:") + QString::number(news));
    QVERIFY(plan.newFolders.isEmpty());
    // kind podcast with a name that is no folder here: ignored, never made; kind none: nothing
    planOf(QStringLiteral("Gone folder"), QStringLiteral("podcast"), a.episodes.at(0), true);
    QCOMPARE(plan.foldersIgnored, 1);
    QVERIFY(plan.newFolders.isEmpty());
    planOf(QStringLiteral("No folder"), QStringLiteral("none"), a.episodes.at(0), true);
    QCOMPARE(plan.foldersIgnored, 0);
    // A new own folder: made once for several episodes, in the order of the file
    {
        SavedText::Doc doc;
        for (int i = 0; i < 3; ++i) {
            SavedText::Folder f;
            f.name = i == 2 ? QStringLiteral("zeta") : QStringLiteral("New %1").arg(i % 2);
            f.kind = QStringLiteral("own");
            SavedText::Episode e = stFromDb(db(), a.episodes.at(i), true);
            e.moved = true;
            f.episodes.append(e);
            doc.folders.append(f);
        }
        SavedText::Folder same;
        same.name = QStringLiteral("NEW 0");
        same.kind = QStringLiteral("own");
        SavedText::Episode e3 = stFromDb(db(), a.episodes.at(3), true);
        e3.moved = true;
        same.episodes.append(e3);
        doc.folders.append(same);
        QVERIFY(m_core->planSavedImport(doc, &plan));
        QCOMPARE(plan.newFolders, QStringList() << QStringLiteral("New 0") << QStringLiteral("New 1") << QStringLiteral("zeta"));
        QCOMPARE(plan.episodes.size(), 4);
        QCOMPARE(plan.episodes.at(0).newFolder, 0);
        QCOMPARE(plan.episodes.at(1).newFolder, 1);
        QCOMPARE(plan.episodes.at(2).newFolder, 2);
        QCOMPARE(plan.episodes.at(3).newFolder, 0);
    }
    // The choice of this phone stays: an episode with a mark of its own keeps it
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    QVERIFY(db()->moveSaved(a.episodes.at(0), QStringLiteral("p:") + QString::number(news)));
    planOf(QStringLiteral("Mine"), QStringLiteral("own"), a.episodes.at(0), true);
    QCOMPARE(plan.keepFolder, 1);
    // At most 100 new folders in one import; a name that is not allowed or a kind that is unknown is ignored
    {
        const Show many = addShow(QStringLiteral("Many Show"), 103);
        SavedText::Doc doc;
        for (int i = 0; i < 103; ++i) {
            SavedText::Folder g;
            g.name = i == 101 ? QStringLiteral("   ") : QStringLiteral("Folder %1").arg(i);
            g.kind = i == 102 ? QString() : QStringLiteral("own");
            SavedText::Episode e = stFromDb(db(), many.episodes.at(i), true);
            e.moved = true;
            g.episodes.append(e);
            doc.folders.append(g);
        }
        QVERIFY(m_core->planSavedImport(doc, &plan));
        QCOMPARE(plan.newFolders.size(), 100);
        QCOMPARE(plan.foldersIgnored, 3);                      // the 101st folder, the blank name, the empty kind
        QCOMPARE(plan.newFolders.at(0), QStringLiteral("Folder 0"));
    }
    // A name in the decomposed form is made in the normal form
    {
        SavedText::Episode e = stFromDb(db(), a.episodes.at(1), true);
        e.moved = true;
        QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("Mu\u0308ll"), QStringLiteral("own"), QList<SavedText::Episode>() << e), &plan));
        QCOMPARE(plan.newFolders, QStringList() << QStringLiteral("M\u00fcll"));
    }
}

void DataTest::savedImport_dailyShowWithTheSameTitle()
{
    // A daily show: same title every day, GUIDs changed in the feed, the media address too
    const qint64 pid = db()->addPodcast(QStringLiteral("https://daily.example/feed.xml"), QStringLiteral("Daily"), false);
    ParsedFeed feed;
    for (int day = 0; day < 3; ++day) {
        ParsedEpisode pe;
        pe.guid = QStringLiteral("new-%1").arg(day);
        pe.title = QStringLiteral("Morning news");
        pe.url = QStringLiteral("https://daily.example/new%1.mp3").arg(day);
        pe.published = 1733443200 + day * 86400;            // 6, 7, 8 Dec 2024
        feed.episodes.append(pe);
    }
    db()->applyFeed(pid, feed, QString(), QString());
    const QList<EpisodeKey> keys = db()->episodeKeys(pid);
    QCOMPARE(keys.size(), 3);
    const auto make = [&](const QString &date, const QString &guid) {
        SavedText::Episode e;
        e.title = QStringLiteral("Morning news");
        e.feedHash = SavedText::feedHash(QStringLiteral("https://daily.example/feed.xml"));
        e.guidHash = SavedText::guidHash(guid);
        e.mediaHash = SavedText::mediaHash(QStringLiteral("https://old.example/%1.mp3").arg(guid));
        e.published = date;
        e.favorite = true;
        return e;
    };
    SavedText::Doc doc = stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>()
                                 << make(QStringLiteral("2024-12-07"), QStringLiteral("old-7"))
                                 << make(QStringLiteral("2024-12-08"), QStringLiteral("old-8")));
    SavedText::Plan plan;
    QVERIFY(m_core->planSavedImport(doc, &plan));
    // Two different days: two different episodes, the nearest one each (not the first with the same title)
    QCOMPARE(plan.matched, 2);
    QCOMPARE(plan.episodes.size(), 2);
    qint64 id7 = 0, id8 = 0;
    for (int i = 0; i < keys.size(); ++i) {
        const QString d = QDateTime::fromMSecsSinceEpoch(keys.at(i).published * 1000).toUTC().date().toString(QStringLiteral("yyyy-MM-dd"));
        if (d == QLatin1String("2024-12-07")) id7 = keys.at(i).id;
        if (d == QLatin1String("2024-12-08")) id8 = keys.at(i).id;
    }
    QCOMPARE(plan.episodes.at(0).episodeId, id7);
    QCOMPARE(plan.episodes.at(1).episodeId, id8);
    QCOMPARE(plan.episodes.at(0).podcastId, pid);
}

void DataTest::savedImport_duplicatesAndCompleting()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 1);
    const qint64 ep = a.episodes.at(0);
    const qint64 old = db()->addBookmark(ep, 100, 1000);               // no name, no note
    const qint64 named = db()->addBookmark(ep, 200, 1000);
    QVERIFY(db()->setBookmarkTitle(named, QStringLiteral("Mine")));
    QVERIFY(db()->setBookmarkNote(named, QStringLiteral("My note")));
    QVERIFY(old > 0 && named > 0);
    SavedText::Episode e = stFromDb(db(), ep, false);
    SavedText::Bookmark b100;
    b100.seconds = 100;
    b100.name = QStringLiteral("Filled");
    b100.note = QStringLiteral("Filled note");
    SavedText::Bookmark b200;
    b200.seconds = 200;
    b200.name = QStringLiteral("Other name");
    b200.note = QStringLiteral("Other note");
    SavedText::Bookmark b300;
    b300.seconds = 300;
    b300.name = QStringLiteral("New");
    e.bookmarks << b100 << b200 << b300;
    SavedText::Plan plan;
    QVERIFY(m_core->planSavedImport(stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << e), &plan));
    // 100 exists and gets its name and note, 200 exists and stays as it is (the name does not count), 300 is new
    QCOMPARE(plan.bookmarksExisting, 2);
    QCOMPARE(plan.bookmarksCompleted, 1);
    QCOMPARE(plan.bookmarksNew, 1);
    QCOMPARE(plan.episodes.size(), 1);
    QCOMPARE(plan.episodes.at(0).bookmarks.size(), 2);
    QCOMPARE(plan.episodes.at(0).bookmarks.at(0).existingId, old);
    QVERIFY(plan.episodes.at(0).bookmarks.at(0).fillName && plan.episodes.at(0).bookmarks.at(0).fillNote);
    QCOMPARE(plan.episodes.at(0).bookmarks.at(1).seconds, 300);
    QCOMPARE(plan.episodes.at(0).bookmarks.at(1).existingId, qint64(0));
    // Two exports one after the other: the second adds nothing but "exists"; the fuller copy wins
    SavedText::Episode thin = e;
    thin.bookmarks.clear();
    SavedText::Bookmark t300;
    t300.seconds = 300;                                       // without name and note
    SavedText::Bookmark t400;
    t400.seconds = 400;
    thin.bookmarks << t300 << t400;
    SavedText::Doc doc = stDocOf(QStringLiteral("F"), QStringLiteral("none"), QList<SavedText::Episode>() << thin << e);
    QVERIFY(m_core->planSavedImport(doc, &plan));
    QCOMPARE(plan.found, 2);
    QCOMPARE(plan.matched, 1);
    QCOMPARE(plan.bookmarksNew, 2);                           // 300 and 400
    QCOMPARE(plan.bookmarksExisting, 2);                      // 100 and 200 (on the phone)
    QCOMPARE(plan.bookmarksDuplicate, 1);                     // 300, the second time in the file
    QCOMPARE(plan.bookmarksCompleted, 1);
    // the name of the fuller copy is taken for 300
    bool found300 = false;
    for (int i = 0; i < plan.episodes.at(0).bookmarks.size(); ++i) {
        if (plan.episodes.at(0).bookmarks.at(i).seconds == 300) {
            found300 = true;
            QCOMPARE(plan.episodes.at(0).bookmarks.at(i).name, QStringLiteral("New"));
        }
    }
    QVERIFY(found300);
}

void DataTest::savedImport_previewOfAFile()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 1);
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    QVERIFY(db()->addBookmark(a.episodes.at(0), 42, 1000) > 0);
    const QString dir = QDir::homePath() + QStringLiteral("/Downloads");
    QDir().mkpath(dir);
    const QString good = dir + QStringLiteral("/good.md");
    {
        QFile f(good);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), true).toUtf8());
    }
    QVariantMap r = m_core->importSavedPreview(good);
    QVERIFY(r.value(QStringLiteral("ok")).toBool());
    QCOMPARE(r.value(QStringLiteral("found")).toInt(), 1);
    QCOMPARE(r.value(QStringLiteral("matched")).toInt(), 1);
    QVERIFY(!r.value(QStringLiteral("changes")).toBool());
    QCOMPARE(r.value(QStringLiteral("bookmarksExisting")).toInt(), 1);
    // The reading version, a newer version, no Sailcast file, not text, too large, missing
    const QString reading = dir + QStringLiteral("/read.md");
    {
        QFile f(reading);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(m_core->exportSavedText(QStringLiteral("both"), QString(), QStringLiteral("en")).value(QStringLiteral("text")).toString().toUtf8());
    }
    r = m_core->importSavedPreview(reading);
    QVERIFY(!r.value(QStringLiteral("ok")).toBool());
    QCOMPARE(r.value(QStringLiteral("code")).toString(), QStringLiteral("readOnly"));
    const auto writeFile = [&dir](const QString &name, const QByteArray &data) {
        QFile f(dir + QLatin1Char('/') + name);
        f.open(QIODevice::WriteOnly);
        f.write(data);
        return f.fileName();
    };
    QCOMPARE(m_core->importSavedPreview(writeFile(QStringLiteral("newer.md"), "# x\n\n<!-- sailcast-export v=2 app=9 -->\n")).value(QStringLiteral("code")).toString(), QStringLiteral("newer"));
    QCOMPARE(m_core->importSavedPreview(writeFile(QStringLiteral("other.md"), "# Shopping\n\n- milk\n")).value(QStringLiteral("code")).toString(), QStringLiteral("notSailcast"));
    QCOMPARE(m_core->importSavedPreview(writeFile(QStringLiteral("bin.md"), QByteArray("\xff\xfe\x00\x01", 4))).value(QStringLiteral("code")).toString(), QStringLiteral("notText"));
    QCOMPARE(m_core->importSavedPreview(dir + QStringLiteral("/missing.md")).value(QStringLiteral("code")).toString(), QStringLiteral("notFound"));
    QVERIFY(!m_core->importSavedPreview(dir + QStringLiteral("/missing.md")).value(QStringLiteral("error")).toString().isEmpty());
}

void DataTest::savedImport_applyAndRepeat()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 2);
    const Show z = addShow(QStringLiteral("Zulu Show"), 1);
    const qint64 radio = db()->createFolder(QStringLiteral("Radio"));
    QVERIFY(db()->setPodcastFolder(a.id, radio));
    QVERIFY(db()->setFavorite(a.episodes.at(0), true, 1700000500));
    const qint64 b1 = db()->addBookmark(a.episodes.at(0), 551, 1766200000);
    const qint64 b2 = db()->addBookmark(a.episodes.at(0), 1931, 1766200100);
    QVERIFY(db()->setBookmarkTitle(b2, QStringLiteral("Boot")));
    QVERIFY(db()->setBookmarkNote(b2, QStringLiteral("A note\nsecond line")));
    QVERIFY(b1 > 0);
    QVERIFY(db()->setFavorite(z.episodes.at(0), true));
    QVERIFY(db()->addBookmark(z.episodes.at(0), 5, 1766200200) > 0);
    const qint64 mine = db()->createFavoriteFolder(QStringLiteral("My tests"));
    QVERIFY(db()->moveSaved(z.episodes.at(0), QStringLiteral("f:") + QString::number(mine)));
    QCOMPARE(db()->favoriteTimes().value(a.episodes.at(0)), qint64(1700000500));

    const QString dir = QDir::homePath() + QStringLiteral("/Downloads");
    QDir().mkpath(dir);
    const QString file = dir + QStringLiteral("/apply.md");
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(m_core->renderSaved(QStringLiteral("both"), QString(), QStringLiteral("en"), true).toUtf8());
    }
    // The same phone: nothing happens
    QVariantMap r = m_core->importSavedFile(file);
    QVERIFY(r.value(QStringLiteral("ok")).toBool());
    QVERIFY(!r.value(QStringLiteral("changes")).toBool());
    QCOMPARE(r.value(QStringLiteral("favorites")).toInt(), 0);

    // A new phone: everything is gone
    QVERIFY(db()->setFavorite(a.episodes.at(0), false));
    QVERIFY(db()->setFavorite(z.episodes.at(0), false));
    const QList<BookmarkRow> old = db()->bookmarks(0, true);
    for (int i = 0; i < old.size(); ++i) {
        db()->removeBookmark(old.at(i).id);
    }
    QVERIFY(db()->deleteFavoriteFolder(mine));
    QSignalSpy favs(m_core.get(), SIGNAL(favoritesChanged(int)));
    QSignalSpy bms(m_core.get(), SIGNAL(bookmarksChanged(int)));
    QSignalSpy folders(m_core.get(), SIGNAL(savedFoldersChanged()));
    r = m_core->importSavedFile(file);
    QVERIFY2(r.value(QStringLiteral("ok")).toBool(), qPrintable(r.value(QStringLiteral("error")).toString()));
    QCOMPARE(r.value(QStringLiteral("favorites")).toInt(), 2);
    QCOMPARE(r.value(QStringLiteral("bookmarks")).toInt(), 3);
    QCOMPARE(r.value(QStringLiteral("foldersMade")).toInt(), 1);
    QCOMPARE(r.value(QStringLiteral("moved")).toInt(), 1);
    QCOMPARE(favs.count(), 1);
    QCOMPARE(bms.count(), 1);
    QCOMPARE(folders.count(), 1);
    // The data: times, name, note with its line break, the new folder holds the moved episode
    QVERIFY(db()->isFavorite(a.episodes.at(0)));
    QCOMPARE(db()->favoriteTimes().value(a.episodes.at(0)), qint64(1700000500));
    const QList<BookmarkRow> now = db()->bookmarks(a.episodes.at(0), true);
    QCOMPARE(now.size(), 2);
    QCOMPARE(now.at(0).created, qint64(1766200100));      // the file has one time per episode (the newest)
    QCOMPARE(now.at(1).title, QStringLiteral("Boot"));
    QCOMPARE(now.at(1).note, QStringLiteral("A note\nsecond line"));
    const QString key = db()->savedFolderKey(z.episodes.at(0));
    QVERIFY(key.startsWith(QStringLiteral("f:")));
    bool named = false;
    const QList<Database::SavedFolder> sf = db()->savedFolders(true, 2);
    for (int i = 0; i < sf.size(); ++i) {
        if (sf.at(i).key == key && sf.at(i).name == QStringLiteral("My tests")) {
            named = true;
        }
    }
    QVERIFY(named);
    QCOMPARE(db()->savedFolderKey(a.episodes.at(0)), QStringLiteral("p:") + QString::number(radio));
    // Again: nothing changes, no signals
    favs.clear();
    bms.clear();
    r = m_core->importSavedFile(file);
    QVERIFY(r.value(QStringLiteral("ok")).toBool());
    QVERIFY(!r.value(QStringLiteral("changes")).toBool());
    QCOMPARE(favs.count() + bms.count(), 0);
    QCOMPARE(db()->bookmarks(0, true).size(), 3);
    // A bookmark that only lacks its name and note gets them
    QVERIFY(db()->setBookmarkTitle(now.at(1).id, QString()));
    QVERIFY(db()->setBookmarkNote(now.at(1).id, QString()));
    r = m_core->importSavedFile(file);
    QCOMPARE(r.value(QStringLiteral("completed")).toInt(), 1);
    QCOMPARE(r.value(QStringLiteral("bookmarks")).toInt(), 0);
    QCOMPARE(db()->bookmarks(a.episodes.at(0), true).at(1).title, QStringLiteral("Boot"));
}

void DataTest::savedImport_applyRollback()
{
    const Show a = addShow(QStringLiteral("Alpha Show"), 2);
    QVERIFY(db()->setFavorite(a.episodes.at(0), true));
    QVERIFY(db()->addBookmark(a.episodes.at(0), 10, 1000) > 0);
    SavedText::Doc doc;
    SavedText::Episode e0 = stFromDb(db(), a.episodes.at(0), true, 10);
    SavedText::Episode e1 = stFromDb(db(), a.episodes.at(1), true, 20);
    e1.moved = true;
    SavedText::Folder f;
    f.name = QStringLiteral("Brand new");
    f.kind = QStringLiteral("own");
    f.episodes << e0 << e1;
    doc.folders.append(f);
    SavedText::Plan plan;
    QVERIFY(m_core->planSavedImport(doc, &plan));
    QVERIFY(plan.changesAnything());
    // The second episode vanishes between plan and apply (a feed update): the whole import is undone
    plan.episodes.last().episodeId = 987654;
    QVariantMap r;
    QSignalSpy favs(m_core.get(), SIGNAL(favoritesChanged(int)));
    QVERIFY(!m_core->applySavedPlan(plan, &r));
    QVERIFY(!r.value(QStringLiteral("ok")).toBool());
    QCOMPARE(r.value(QStringLiteral("code")).toString(), QStringLiteral("failed"));
    QCOMPARE(favs.count(), 0);
    QCOMPARE(db()->savedFolders(true, 2).size(), 0);                        // the new folder is not there either
    QVERIFY(!db()->isFavorite(a.episodes.at(1)));
    QCOMPARE(db()->bookmarks(a.episodes.at(1), true).size(), 0);
    // The database works afterwards (no open transaction)
    QVERIFY(db()->setFavorite(a.episodes.at(1), true));
    QVERIFY(db()->setFavorite(a.episodes.at(1), false));

    // Second case: the first episode is done completely (favorite, bookmark, folder, move), the last step
    // fails (a bookmark that does not exist): all of it is undone, no signal
    const Show b = addShow(QStringLiteral("Beta Show"), 2);
    SavedText::Doc doc2;
    SavedText::Folder f2;
    f2.name = QStringLiteral("Undone");
    f2.kind = QStringLiteral("own");
    SavedText::Episode x0 = stFromDb(db(), b.episodes.at(0), true, 10);
    x0.moved = true;
    SavedText::Episode x1 = stFromDb(db(), b.episodes.at(1), true, 20);
    f2.episodes << x0 << x1;
    doc2.folders.append(f2);
    SavedText::Plan plan2;
    QVERIFY(m_core->planSavedImport(doc2, &plan2));
    QCOMPARE(plan2.episodes.size(), 2);
    SavedText::PlanBookmark broken;
    broken.seconds = 99;
    broken.existingId = 987654;
    broken.fillName = true;
    broken.name = QStringLiteral("x");
    plan2.episodes[1].bookmarks.append(broken);
    QSignalSpy bms(m_core.get(), SIGNAL(bookmarksChanged(int)));
    QSignalSpy folders(m_core.get(), SIGNAL(savedFoldersChanged()));
    QSignalSpy data(m_core.get(), SIGNAL(dataChanged()));
    QVariantMap r2;
    QVERIFY(!m_core->applySavedPlan(plan2, &r2));
    QVERIFY(!r2.value(QStringLiteral("error")).toString().isEmpty());
    QCOMPARE(bms.count() + folders.count() + data.count(), 0);
    QVERIFY(!db()->isFavorite(b.episodes.at(0)));
    QCOMPARE(db()->bookmarks(b.episodes.at(0), true).size(), 0);
    QCOMPARE(db()->savedFolders(true, 2).size(), 0);
    QVERIFY(!db()->savedFolderOverridden(b.episodes.at(0)));
}

void DataTest::savedImport_applyIsFast()
{
    // 4000 episodes, each with a bookmark and a favorite, on a phone that has nothing of it
    QList<Show> shows;
    for (int i = 0; i < 8; ++i) {
        shows.append(addShow(QStringLiteral("Bulk %1").arg(i), 500));
    }
    SavedText::Doc doc;
    SavedText::Folder f;
    f.name = QStringLiteral("Bulk");
    f.kind = QStringLiteral("own");
    for (int i = 0; i < shows.size(); ++i) {
        for (int j = 0; j < shows.at(i).episodes.size(); ++j) {
            SavedText::Episode e = stFromDb(db(), shows.at(i).episodes.at(j), true, 30 + j);
            e.moved = j % 2 == 0;
            f.episodes.append(e);
        }
    }
    doc.folders.append(f);
    SavedText::Plan plan;
    QElapsedTimer timer;
    timer.start();
    QVERIFY(m_core->planSavedImport(doc, &plan));
    const qint64 planMs = timer.elapsed();
    QCOMPARE(plan.matched, 4000);
    QVariantMap r;
    timer.restart();
    QVERIFY(m_core->applySavedPlan(plan, &r));
    const qint64 applyMs = timer.elapsed();
    qDebug() << "import of 4000 episodes: plan" << planMs << "ms, apply" << applyMs << "ms";
    QCOMPARE(r.value(QStringLiteral("favorites")).toInt(), 4000);
    QCOMPARE(r.value(QStringLiteral("bookmarks")).toInt(), 4000);
    QCOMPARE(r.value(QStringLiteral("moved")).toInt(), 2000);
    QVERIFY2(applyMs < 5000, "apply too slow");
}

void DataTest::savedFormat_scriptAndDocumentMatchTheApp()
{
    // tools/saved_hash.py gives the same hashes as the app (so a file made outside Sailcast can be read)
    const QString script = QFINDTESTDATA(QStringLiteral("../../tools/saved_hash.py"));
    const QString doc = QFINDTESTDATA(QStringLiteral("../../SAVED-FORMAT.md"));
    QVERIFY(!script.isEmpty());
    QVERIFY(!doc.isEmpty());
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (python.isEmpty()) {
        QSKIP("python3 not found");
    }
    const auto run = [&](const QStringList &args) {
        QProcess p;
        p.start(python, QStringList() << QStringLiteral("-I") << script << args);
        p.waitForFinished(10000);
        return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    };
    const QStringList feeds = QStringList()
            << QStringLiteral("https://feeds.example.org/radio/feed.xml")
            << QStringLiteral("HTTP://User:Pa%73s@Feeds.Example.org/Radio/Feed.xml/")
            << QStringLiteral("feed://example.org/a%3Db/c%2Fd?x=%7E&y=%e4/")
            << QStringLiteral("feed:https://example.org/%C3%A4rger.rss")
            << QStringLiteral("https://example.org:8080/a%20b.xml?k=1#frag");
    for (int i = 0; i < feeds.size(); ++i) {
        QCOMPARE(run(QStringList() << QStringLiteral("feed") << feeds.at(i)), SavedText::feedHash(feeds.at(i)));
    }
    const QStringList media = QStringList()
            << QStringLiteral("https://cdn.example.org/radio/ep12.mp3?token=abc")
            << QStringLiteral("https://u:p@CDN.example.org/Radio/Ep%2012.MP3#t=5")
            << QStringLiteral("http://example.org/x.mp3");
    for (int i = 0; i < media.size(); ++i) {
        QCOMPARE(run(QStringList() << QStringLiteral("media") << media.at(i)), SavedText::mediaHash(media.at(i)));
    }
    QCOMPARE(run(QStringList() << QStringLiteral("guid") << QStringLiteral(" tag:example.org,2026:ep-12 ")),
             SavedText::guidHash(QStringLiteral("tag:example.org,2026:ep-12")));

    // The example of SAVED-FORMAT.md is a file the app reads, with the hashes the script gives
    QFile f(doc);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    const int start = text.indexOf(QStringLiteral("```markdown\n")) + 12;
    const int end = text.indexOf(QStringLiteral("\n```"), start);
    QVERIFY(start > 12 && end > start);
    SavedText::Doc parsed;
    SavedText::ParseStats st;
    QVERIFY(SavedText::parse(text.mid(start, end - start), &parsed, &st));
    QCOMPARE(st.version, 1);
    QCOMPARE(st.episodes, 1);
    QCOMPARE(st.bookmarks, 2);
    QCOMPARE(st.skippedBlocks, 0);
    QCOMPARE(st.notRead, 0);
    const SavedText::Episode &e = parsed.folders.at(0).episodes.at(0);
    QCOMPARE(parsed.folders.at(0).kind, QStringLiteral("podcast"));
    QCOMPARE(e.feedHash, SavedText::feedHash(QStringLiteral("https://feeds.example.org/radio/feed.xml")));
    QCOMPARE(e.guidHash, SavedText::guidHash(QStringLiteral("tag:example.org,2026:ep-12")));
    QCOMPARE(e.mediaHash, SavedText::mediaHash(QStringLiteral("https://cdn.example.org/radio/ep12.mp3?token=abc")));
    QVERIFY(e.favorite);
    QCOMPARE(e.favTime, qint64(1766000000));
    QCOMPARE(e.bookmarks.at(0).note, QStringLiteral("What they say here\nis worth a second look."));
    QCOMPARE(e.bookmarks.at(1).name, QString());
    // and the ep line the script writes is the one in the example
    QVERIFY(text.contains(run(QStringList() << QStringLiteral("ep") << QStringLiteral("--feed") << QStringLiteral("https://feeds.example.org/radio/feed.xml")
                              << QStringLiteral("--guid") << QStringLiteral("tag:example.org,2026:ep-12")
                              << QStringLiteral("--media") << QStringLiteral("https://cdn.example.org/radio/ep12.mp3?token=abc")
                              << QStringLiteral("--published") << QStringLiteral("2026-11-03")
                              << QStringLiteral("--fav") << QStringLiteral("1766000000")
                              << QStringLiteral("--bm") << QStringLiteral("1766100000"))));
}

// (463) "Hide all" / "None" and their undo: the list comes back as it was, also with the id of a podcast that is gone
void DataTest::hiddenFromNew_undoOfAllAndNone()
{
    const Show a = addShow(QStringLiteral("A"), 1);
    const Show b = addShow(QStringLiteral("B"), 1);
    const Show c = addShow(QStringLiteral("C"), 1);
    m_core->setHiddenFromNew(a.id, true);
    m_core->setHiddenFromNew(c.id, true);
    db()->setHiddenFromNew(db()->hiddenFromNew() << 9999);      // a podcast that is gone

    const QVariantList before = m_core->hiddenFromNewIds();
    QCOMPARE(before.size(), 3);

    m_core->setAllHiddenFromNew(false);                          // "None"
    QCOMPARE(m_core->hiddenFromNewIds().size(), 0);
    m_core->restoreHiddenFromNew(before);
    QCOMPARE(m_core->hiddenFromNewIds(), before);
    QVERIFY(m_core->hiddenFromNew(a.id));
    QVERIFY(!m_core->hiddenFromNew(b.id));
    QVERIFY(m_core->hiddenFromNew(c.id));

    m_core->setAllHiddenFromNew(true);                           // "Hide all": the id of the gone podcast is dropped
    QVERIFY(m_core->hiddenFromNew(b.id));
    QCOMPARE(m_core->hiddenFromNewIds().size(), 3);
    m_core->restoreHiddenFromNew(before);
    QCOMPARE(m_core->hiddenFromNewIds(), before);
    QVERIFY(!m_core->hiddenFromNew(b.id));

    // Nothing hidden any more: "show hidden" ends with it
    m_core->setShowHiddenEpisodes(true);
    QVERIFY(m_core->showHiddenEpisodes());
    m_core->setAllHiddenFromNew(false);
    QVERIFY(!m_core->showHiddenEpisodes());
    m_core->setHiddenFromNew(a.id, true);
    m_core->setShowHiddenEpisodes(true);
    m_core->restoreHiddenFromNew(QVariantList());
    QVERIFY(!m_core->showHiddenEpisodes());
    QCOMPARE(m_core->hiddenFromNewIds().size(), 0);
}

// ---------------------------------------------------------------------------
// (475) Own lists
// ---------------------------------------------------------------------------

void DataTest::lists_createRenameAndOneListPerEpisode()
{
    const Show s = addShow(QStringLiteral("Lists"), 5);
    const int bed = m_core->createList(QStringLiteral("  Bedtime "));
    const int nerd = m_core->createList(QStringLiteral("Nerd talk"));
    QVERIFY(bed > 0 && nerd > bed);
    QCOMPARE(m_core->createList(QStringLiteral("bedtime")), 0);       // taken
    QCOMPARE(m_core->createList(QStringLiteral("   ")), 0);
    QCOMPARE(m_core->listNameProblem(QStringLiteral("BEDTIME"), 0), 2);
    QCOMPARE(m_core->listNameProblem(QStringLiteral("BEDTIME"), bed), 0);
    QCOMPARE(m_core->listCount(), 2);
    m_core->moveList(nerd, -1);
    QCOMPARE(m_core->lists().first().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Nerd talk"));
    QVERIFY(m_core->renameList(bed, QStringLiteral("Night")));
    QCOMPARE(m_core->listName(bed), QStringLiteral("Night"));

    const int a = int(s.episodes.at(0)), b = int(s.episodes.at(1));
    m_core->queueAddDefault(a);
    m_core->moveToList(b, bed);
    QCOMPARE(m_core->queueList(a), 0);
    QCOMPARE(m_core->queueList(b), bed);
    QCOMPARE(m_core->queueList(int(s.episodes.at(2))), -1);
    QVERIFY(m_core->isQueued(b));
    QCOMPARE(db()->queueIds(), QList<qint64>() << a);
    QCOMPARE(db()->queueIds(bed), QList<qint64>() << b);
    QCOMPARE(m_core->queueCount(), 1);
    // ＋ does not take an episode out of its list
    m_core->queueAddDefault(b);
    QCOMPARE(m_core->queueList(b), bed);
    // Moving: in exactly one place
    m_core->moveToList(a, bed);
    QCOMPARE(db()->queueIds(), QList<qint64>());
    QCOMPARE(db()->queueIds(bed), QList<qint64>() << b << a);
    m_core->moveToList(a, 999);      // no such list: nothing happens
    QCOMPARE(m_core->queueList(a), bed);
    // bulk adding takes nothing out of a list
    m_core->queuePodcast(int(s.id));
    QCOMPARE(db()->queueIds(bed).size(), 2);
    QCOMPARE(db()->queueIds().size(), 3);
    // The playlist page's model shows one list
    EpisodeListModel model;
    model.setFilter(EpisodeListModel::Queue);
    model.setListId(bed);
    model.reload();
    QCOMPARE(model.count(), 2);
    QCOMPARE(m_core->queueStats(-1, bed).value(QStringLiteral("count")).toInt(), 2);
    QCOMPARE(m_core->queueStats().value(QStringLiteral("count")).toInt(), 3);
}

void DataTest::lists_playbackStaysInTheList()
{
    const Show s = addShow(QStringLiteral("Playing"), 6);
    const int list = m_core->createList(QStringLiteral("Walk"));
    const int p1 = int(s.episodes.at(0)), p2 = int(s.episodes.at(1));
    const int l1 = int(s.episodes.at(2)), l2 = int(s.episodes.at(3));
    const int foreign = int(s.episodes.at(4)), started = int(s.episodes.at(5));
    m_core->queueAddDefault(p1);
    m_core->queueAddDefault(p2);
    m_core->moveToList(l1, list);
    m_core->moveToList(l2, list);
    QVERIFY(db()->recordPlayback(started, 0, 100, 600));

    m_core->setCurrentEpisode(l2);       // moves to the front of its list
    QCOMPARE(db()->queueIds(list), QList<qint64>() << l2 << l1);
    QCOMPARE(db()->queueIds(), QList<qint64>() << p1 << p2);
    QCOMPARE(m_core->contextList(l2), list);
    QCOMPARE(m_core->nextEpisode(l2), l1);
    QCOMPARE(m_core->upNext(l2, 10).size(), 1);
    // An episode from elsewhere in between: the list that ran goes on
    m_core->setCurrentEpisode(foreign);
    QCOMPARE(m_core->contextList(foreign), list);
    QCOMPARE(m_core->nextEpisode(foreign), l2);
    // Finished: the next one of the same list, at the end nothing - no episode in progress
    m_core->setCurrentEpisode(l2);
    QCOMPARE(m_core->queueNext(l2), l1);
    m_core->setCurrentEpisode(l1);
    QCOMPARE(m_core->nextEpisode(l1), -1);
    QCOMPARE(m_core->queueNext(l1), -1);
    QCOMPARE(m_core->nextEpisode(l1), -1);
    QCOMPARE(db()->queueIds(), QList<qint64>() << p1 << p2);
    // The list is empty: with an episode from elsewhere the playlist follows again
    m_core->setCurrentEpisode(foreign);
    QCOMPARE(m_core->contextList(foreign), 0);
    QCOMPARE(m_core->nextEpisode(foreign), p1);
    // The playlist as before: after the last one the episode in progress
    m_core->setCurrentEpisode(p1);
    QCOMPARE(m_core->nextEpisode(p1), p2);
    QCOMPARE(m_core->queueNext(p1), p2);
    QCOMPARE(m_core->queueNext(p2), -1);
    QCOMPARE(m_core->nextEpisode(p2), started);
}

void DataTest::lists_playNextGoesIntoTheRunningList()
{
    const Show s = addShow(QStringLiteral("Next"), 5);
    const int list = m_core->createList(QStringLiteral("Walk"));
    const int p1 = int(s.episodes.at(0));
    const int l1 = int(s.episodes.at(1)), l2 = int(s.episodes.at(2));
    const int x = int(s.episodes.at(3));
    m_core->queueAddDefault(p1);
    m_core->moveToList(l1, list);
    m_core->moveToList(l2, list);
    // Nothing loaded: "Play next" = the playlist
    QCOMPARE(m_core->playNextList(), 0);
    m_core->setCurrentEpisode(l1);
    QCOMPARE(m_core->playNextList(), list);
    m_core->queueAddPlaced(x, true);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << l1 << x << l2);
    // out of the playlist into the running list
    m_core->queueAddPlaced(p1, true);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << l1 << p1 << x << l2);
    QCOMPARE(db()->queueIds(), QList<qint64>());
    // "Add to end of playlist" is the playlist
    m_core->queueAddPlaced(x, false);
    QCOMPARE(db()->queueIds(), QList<qint64>() << x);
}

void DataTest::lists_clearDeleteAndPlayed()
{
    const Show s = addShow(QStringLiteral("Delete"), 5);
    const int a = m_core->createList(QStringLiteral("A"));
    const int b = m_core->createList(QStringLiteral("B"));
    const int e0 = int(s.episodes.at(0)), e1 = int(s.episodes.at(1));
    const int e2 = int(s.episodes.at(2)), e3 = int(s.episodes.at(3));
    m_core->queueAddDefault(e0);
    m_core->moveToList(e1, a);
    m_core->moveToList(e2, a);
    m_core->moveToList(e3, b);
    m_core->queueClear();                   // the playlist only
    QCOMPARE(db()->queueIds(a).size(), 2);
    QVERIFY(!m_core->isQueued(e0));
    m_core->markPlayed(e1);                 // heard: out of the list
    QCOMPARE(db()->queueIds(a), QList<qint64>() << e2);
    QVERIFY(!m_core->isQueued(e1));
    m_core->queueAddDefault(e0);
    m_core->setCurrentEpisode(e2);
    m_core->deleteList(a, true);            // to the playlist; the one playing in front
    QCOMPARE(m_core->listCount(), 1);
    QCOMPARE(db()->queueIds(), QList<qint64>() << e2 << e0);
    QCOMPARE(m_core->contextList(e2), 0);
    m_core->deleteList(b, false);
    QCOMPARE(m_core->listCount(), 0);
    QVERIFY(!m_core->isQueued(e3));
    QCOMPARE(db()->queuedIds().size(), 2);
    // A playlist kept sorted takes the episodes of a deleted list in their places
    m_core->setSetting(QStringLiteral("playlist.sortMode"), QStringLiteral("oldest"));
    m_core->setSetting(QStringLiteral("playlist.sortKeep"), QStringLiteral("1"));
    m_core->setCurrentEpisode(-1);
    m_core->queueSort(QStringLiteral("oldest"), true);
    const QList<qint64> sorted = db()->queueIds();
    const int d = m_core->createList(QStringLiteral("D"));
    m_core->moveToList(int(sorted.first()), d);
    m_core->deleteList(d, true);
    QCOMPARE(db()->queueIds(), sorted);
    // ids are not reused
    QVERIFY(m_core->createList(QStringLiteral("C")) > b);
}

void DataTest::lists_moveKeepsTheDownloadState()
{
    const Show s = addShow(QStringLiteral("Keep"), 3);
    const int list = m_core->createList(QStringLiteral("A"));
    const int e0 = int(s.episodes.at(0));
    m_core->queueAddPlaced(e0, false);
    m_core->queueMove(e0, 0);
    db()->queueSetPinned(e0, true);
    m_core->reloadQueue();
    QVERIFY(m_core->isPinned(e0));
    m_core->moveToList(e0, list);
    QVERIFY(!m_core->isPinned(e0));
    QCOMPARE(m_core->pinnedCount(list), 0);
    m_core->moveToList(e0, 0);
    QCOMPARE(db()->queueIds(), QList<qint64>() << e0);
}

void DataTest::several_queueRemoveAndMove()
{
    const Show s = addShow(QStringLiteral("Several"), 5);
    const int list = m_core->createList(QStringLiteral("A"));
    QList<int> e;
    for (int i = 0; i < 5; ++i) {
        e.append(int(s.episodes.at(i)));
    }
    for (int i = 0; i < 4; ++i) {
        m_core->queueAddPlaced(e.at(i), false);
    }
    db()->queueSetPinned(e.at(1), true);
    m_core->reloadQueue();
    QSignalSpy changed(m_core.get(), SIGNAL(queueChanged()));

    // Moved in the order given, to the end of the list; the pin goes; one not queued is left out
    QCOMPARE(m_core->moveSeveralToList(QVariantList() << e.at(2) << e.at(1) << e.at(4), list), 2);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << e.at(2) << e.at(1));
    QCOMPARE(db()->queueIds(), QList<qint64>() << e.at(0) << e.at(3));
    QVERIFY(!m_core->isPinned(e.at(1)));
    QVERIFY(!m_core->isQueued(e.at(4)));
    QCOMPARE(changed.count(), 1);
    // Already there, or no such list
    QCOMPARE(m_core->moveSeveralToList(QVariantList() << e.at(2), list), 0);
    QCOMPARE(m_core->moveSeveralToList(QVariantList() << e.at(0), 9999), 0);

    // Removed: only those still in the list named; one refresh
    changed.clear();
    QCOMPARE(m_core->queueRemoveSeveral(QVariantList() << e.at(0) << e.at(2) << e.at(3), 0), 2);
    QCOMPARE(db()->queueIds(), QList<qint64>());
    QCOMPARE(db()->queueIds(list), QList<qint64>() << e.at(2) << e.at(1));
    QVERIFY(!m_core->isQueued(e.at(0)));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(m_core->queueRemoveSeveral(QVariantList() << e.at(1) << e.at(2), list), 2);
    QCOMPARE(db()->queueIds(list), QList<qint64>());
}

void DataTest::several_favoritesFoldersAndBookmarks()
{
    const Show a = addShow(QStringLiteral("Several A"), 3);
    const Show b = addShow(QStringLiteral("Several B"), 1);
    const int a0 = int(a.episodes.at(0));
    const int a1 = int(a.episodes.at(1));
    const int a2 = int(a.episodes.at(2));
    const int b0 = int(b.episodes.at(0));
    QVERIFY(db()->setFavorite(a0, true));
    QVERIFY(db()->setFavorite(a1, true));
    const qint64 m1 = db()->addBookmark(a0, 10);
    const qint64 m2 = db()->addBookmark(a0, 20);
    const qint64 m3 = db()->addBookmark(a2, 30);
    const qint64 m4 = db()->addBookmark(b0, 40);
    Q_UNUSED(m3)

    // All bookmarks of an episode, of a podcast
    QCOMPARE(m_core->bookmarkIdsOfEpisode(a0).size(), 2);
    QCOMPARE(m_core->bookmarkIdsOfPodcast(int(a.id)).size(), 3);
    QCOMPARE(m_core->bookmarkIdsOfPodcast(int(b.id)), QVariantList() << int(m4));
    QVERIFY(m_core->bookmarkIdsOfEpisode(0).isEmpty());

    // Folder: the whole episode (favorite and bookmarks); what is not saved stays out
    const int folder = m_core->createFavoriteFolder(QStringLiteral("Trip"));
    const QString key = QStringLiteral("f:") + QString::number(folder);
    QSignalSpy folders(m_core.get(), SIGNAL(savedFoldersChanged()));
    QCOMPARE(m_core->moveSavedSeveral(QVariantList() << a0 << a2 << int(a.episodes.at(2)) + 1000, key), 2);
    QCOMPARE(folders.count(), 1);
    QCOMPARE(db()->savedFolderKey(a0), key);
    QCOMPARE(db()->savedFolderKey(a2), key);
    QCOMPARE(db()->savedFolderKey(a1), QString());

    // The list: the favorites not in a folded folder
    EpisodeListModel model;
    model.setFilter(EpisodeListModel::Favorites);
    model.reload();
    QCOMPARE(model.unfoldedEpisodeIds(QVariantList()).size(), 2);
    QCOMPARE(model.unfoldedEpisodeIds(QVariantList() << key), QVariantList() << a1);
    QCOMPARE(model.unfoldedEpisodeIds(QVariantList() << QStringLiteral("none")), QVariantList() << a0);

    // Marked bookmarks only; the favorite and the others stay
    QSignalSpy bookmarks(m_core.get(), SIGNAL(bookmarksChanged(int)));
    QCOMPARE(m_core->removeBookmarks(QVariantList() << int(m1) << int(m4) << 99999), 2);
    QCOMPARE(bookmarks.count(), 1);
    QCOMPARE(m_core->bookmarkIdsOfEpisode(a0), QVariantList() << int(m2));
    QVERIFY(db()->isFavorite(a0));
    QCOMPARE(m_core->removeBookmarks(QVariantList() << int(m1)), 0);
    QCOMPARE(bookmarks.count(), 1);

    // Favorites taken away; the bookmarks stay
    QSignalSpy favorites(m_core.get(), SIGNAL(favoritesChanged(int)));
    QCOMPARE(m_core->removeFavorites(QVariantList() << a0 << a1 << b0), 2);
    QCOMPARE(favorites.count(), 1);
    QCOMPARE(db()->favoriteCount(), 0);
    QCOMPARE(m_core->bookmarkIdsOfEpisode(a0).size(), 1);
    QCOMPARE(db()->savedFolderKey(a0), key);        // still bookmarked
}

void DataTest::lists_migrationFrom23()
{
    const Show s = addShow(QStringLiteral("Migrate"), 3);
    QVERIFY(db()->queueAdd(s.episodes.at(1), false));
    QVERIFY(db()->queueAdd(s.episodes.at(0), false));
    const QString path = QDir(m_home).filePath(QStringLiteral("v23.db"));
    const QString source = m_core->databasePath();
    m_core.reset();
    QVERIFY(QFile::copy(source, path));
    if (QFile::exists(source + QStringLiteral("-wal"))) {
        QVERIFY(QFile::copy(source + QStringLiteral("-wal"), path + QStringLiteral("-wal")));
    }
    {
        QSqlDatabase raw = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("v23"));
        raw.setDatabaseName(path);
        QVERIFY(raw.open());
        QSqlQuery q(raw);
        QVERIFY(q.exec(QStringLiteral("CREATE TABLE queue_old AS SELECT episode_id, position, pinned, auto_added, added_at FROM queue")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE queue")));
        QVERIFY(q.exec(QStringLiteral("CREATE TABLE queue (episode_id INTEGER PRIMARY KEY REFERENCES episodes(id) ON DELETE CASCADE,"
                                      " position INTEGER NOT NULL, pinned INTEGER NOT NULL DEFAULT 0,"
                                      " auto_added INTEGER NOT NULL DEFAULT 0, added_at INTEGER NOT NULL DEFAULT 0)")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO queue SELECT * FROM queue_old")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE queue_old")));
        QVERIFY(q.exec(QStringLiteral("DROP TABLE lists")));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 23")));
        raw.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("v23"));
    Database d;
    QVERIFY2(d.open(path), qPrintable(d.lastError()));
    QCOMPARE(userVersionOf(path), Database::schemaVersion());
    QCOMPARE(d.queueIds(), QList<qint64>() << s.episodes.at(1) << s.episodes.at(0));
    QCOMPARE(d.listCount(), 0);
}

void DataTest::lists_surviveARestore()
{
    const Show s = addShow(QStringLiteral("Restore"), 3);
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));     // no download running
    const int list = m_core->createList(QStringLiteral("Night"));
    const int e0 = int(s.episodes.at(0));
    m_core->moveToList(e0, list);
    m_core->setCurrentEpisode(e0);
    const QString backup = backedUp();
    QVERIFY(QFile::exists(backup));
    m_core->deleteList(list, false);
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    const bool ok = restored(backup);
    QVERIFY2(ok, qPrintable(messagesOf(messages).join(QLatin1Char('|'))));
    QCOMPARE(m_core->listName(list), QStringLiteral("Night"));
    QCOMPARE(m_core->queueList(e0), list);
    QCOMPARE(m_core->contextList(-1), list);
}

// --- (476) Rules of the lists -------------------------------------------------------

QList<qint64> DataTest::update(const Show &show, const QStringList &titles, const QStringList &descriptions)
{
    ParsedFeed feed;
    feed.title = db()->podcast(show.id).title;
    QStringList guids;
    for (int i = 0; i < titles.size(); ++i) {
        ParsedEpisode e;
        e.guid = QStringLiteral("update-%1").arg(++m_updateCounter);
        e.title = titles.at(i);
        e.description = descriptions.value(i);
        e.url = QStringLiteral("https://example.org/u/%1.mp3").arg(m_updateCounter);
        e.mimeType = QStringLiteral("audio/mpeg");
        e.published = 1710000000 + m_updateCounter * 3600;
        e.duration = 600;
        guids << e.guid;
        feed.episodes.append(e);
    }
    const int count = db()->applyFeed(show.id, feed, QString(), QString());
    emit m_core->m_updater->podcastUpdated(show.id, count);
    QList<qint64> ids;
    for (int i = 0; i < guids.size(); ++i) {
        ids.append(db()->findEpisodeByGuid(show.id, guids.at(i)));
    }
    return ids;
}

QVariantMap DataTest::ruleMap(const QString &words, const QString &without, const QList<qint64> &podcasts,
                              const QList<qint64> &folders, bool description)
{
    QVariantList p, f;
    for (qint64 id : podcasts) p.append(int(id));
    for (qint64 id : folders) f.append(int(id));
    QVariantMap map;
    map.insert(QStringLiteral("words"), words);
    map.insert(QStringLiteral("without"), without);
    map.insert(QStringLiteral("podcasts"), p);
    map.insert(QStringLiteral("folders"), f);
    map.insert(QStringLiteral("description"), description);
    return map;
}

void DataTest::listRules_matching_data()
{
    QTest::addColumn<QString>("words");
    QTest::addColumn<QString>("title");
    QTest::addColumn<bool>("hit");
#define ROW(words, title, hit) QTest::newRow(words " / " title) << QString::fromUtf8(words) << QString::fromUtf8(title) << hit
    // Up to three letters: alone
    ROW("AI", "What AI can do", true);
    ROW("ai", "AI: a talk", true);
    ROW("AI", "How to maintain a boat", false);
    ROW("KI", "KI-Modelle im Alltag", true);
    ROW("KI", "Kino im Winter", false);
    ROW("KI", "Ski, KI", true);
    ROW("Öl", "Der Preis von Öl", true);
    ROW("Öl", "Oel und Gas", true);
    ROW("Öl", "Köln", false);
    ROW("Öl", "Ölpreis", false);
    ROW("Öl", "O\u0308l", true);
    ROW("CO2", "Die CO2-Steuer", true);
    ROW("U.S.", "Tell us more", false);
    ROW("U.S.", "The U.S. economy", true);
    ROW("C++", "Learning C++ today", true);
    // Longer: parts of words, spelling as in the search
    ROW("klima", "Weltklimarat tagt", true);
    ROW("Klima", "KLIMA", true);
    ROW("Müller", "Interview mit Frau Mueller", true);
    ROW("heat pump", "All about heatpumps", true);
    ROW("heat pump", "The heat-pump", true);
    ROW("heat pump", "Heat pumps", true);
    ROW("climate change", "Microclimate changes", true);
    ROW("heatpump", "A heat pump at home", true);
    ROW("Wärmepumpe", "Die Wärme-Pumpen kommen", true);
    ROW("don't panic", "Don\u2019t Panic", true);
    ROW("rain", "Extra information", false);
    ROW("wein", "Today we interview a sailor", false);
    ROW("wein", "Weinbau", true);
    ROW("heat pump", "Heat of a pump", false);
    // One of several; a phrase is one entry
    ROW("sun, moon", "Moonlight", true);
    ROW("sun, moon", "Stars", false);
    ROW("\"dark matter\"", "On dark matter", true);
    // No spaces between the words
    ROW("気候", "今日の気候変動", true);
#undef ROW
}

void DataTest::listRules_matching()
{
    QFETCH(QString, words);
    QFETCH(QString, title);
    QFETCH(bool, hit);
    ListRules rules;
    rules.words = ListRules::splitWords(words);
    QCOMPARE(RuleMatcher(rules).matches(title, QString()), hit);
    // The same as an excluded word
    ListRules without;
    without.podcasts << 1;
    without.without = rules.words;
    QCOMPARE(RuleMatcher(without).matches(title, QString()), !hit);
}

// (484) What Qt says about an error of the server is not shown raw, without the address
void DataTest::shownError_serverReplied()
{
    const QString start = QStringLiteral("Error transferring https://example.org/feed?key=abc - server replied:");
    QCOMPARE(AppCore::shownError(start + QStringLiteral(" Gateway Timeout")),
             QStringLiteral("The server answered with an error (Gateway Timeout)"));
    QCOMPARE(AppCore::shownError(start), QStringLiteral("The server answered with an error"));
    QCOMPARE(AppCore::shownError(start + QStringLiteral(" Not Found")), QStringLiteral("Not found (HTTP 404)"));
    QCOMPARE(AppCore::shownError(QStringLiteral("Connection refused")), QStringLiteral("Connection refused"));
}

void DataTest::podnews_leftOutWhileGone()
{
    QVERIFY(!m_core->podnewsAway());
    emit m_core->m_podnews->gone();
    QVERIFY(m_core->podnewsAway());
    const qint64 now = QDateTime::currentMSecsSinceEpoch() / 1000;
    const QString key = QStringLiteral("discover.podnewsGoneAt");
    m_core->setSetting(key, QString::number(now - 4 * 24 * 3600));
    QVERIFY(!m_core->podnewsAway());
    m_core->setSetting(key, QString::number(now + 3600));       // the clock was wrong
    QVERIFY(!m_core->podnewsAway());
}

// (484) Length: as rounded as the lists show it; no rule by itself; unknown ones are counted
void DataTest::listRules_length()
{
    ListRules rules;
    QVERIFY(rules.lengthFits(0) && rules.lengthFits(9999));
    rules.atMost = 45;
    QVERIFY(!rules.isEmpty() && !rules.isActive());
    QVERIFY(rules.lengthFits(45 * 60 + 29) && !rules.lengthFits(45 * 60 + 30) && rules.lengthFits(1) && !rules.lengthFits(0));
    rules.atLeast = 20;
    QVERIFY(rules.lengthFits(19 * 60 + 30) && !rules.lengthFits(19 * 60 + 29));
    const ListRules read = ListRules::fromJson(rules.toJson());
    QCOMPARE(read.atLeast, 20);
    QCOMPARE(read.atMost, 45);
    // What 1.8 stored has no limit
    QVERIFY(!ListRules::fromJson(QStringLiteral("{\"words\":[\"x\"]}")).hasLength());

    const Show a = addShow(QStringLiteral("Long"), 6);
    const QList<int> seconds { 600, 1800, 2700, 5400, 0, 1200 };
    withRaw(m_core->databasePath(), false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        for (int i = 0; i < seconds.size(); ++i) {
            QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET duration = %1 WHERE id = %2").arg(seconds.at(i)).arg(a.episodes.at(i))));
        }
    });
    QVariantMap rule = ruleMap(QString());
    rule.insert(QStringLiteral("atMost"), 45);
    QCOMPARE(m_core->listRulesState(rule), 2);
    rule = ruleMap(QString(), QString(), QList<qint64>() << a.id);
    rule.insert(QStringLiteral("atMost"), 45);
    QCOMPARE(m_core->listRulesState(rule), 0);
    QVERIFY(m_core->listRuleSentence(rule).endsWith(QLatin1String("Only episodes of at most 45 minutes.")));
    rule.insert(QStringLiteral("atLeast"), 60);
    QCOMPARE(m_core->listRulesState(rule), 4);
    QVERIFY(m_core->listRuleSentence(rule).contains(QLatin1String("at least 60 and at most 45")));
    rule.insert(QStringLiteral("atLeast"), 20);
    QVERIFY(m_core->listRuleSentence(rule).endsWith(QLatin1String("Only episodes of 20 to 45 minutes.")));

    const int list = m_core->createList(QStringLiteral("L"));
    const int emptied = m_core->createList(QStringLiteral("M"));
    m_core->setListRules(emptied, rule, false);
    QCOMPARE(m_core->listRuleSummary(emptied), QStringLiteral("All from Long, 20 to 45 min"));
    QCOMPARE(m_core->listRules(emptied).value(QStringLiteral("atLeast")).toInt(), 20);
    QVERIFY(!m_core->listRulesChanged(emptied, rule));
    const RuleMatches found = ListRuleSearcher::look(dbPath(), db()->listRules(emptied), -1);
    QCOMPARE(found.matching, 3);
    QCOMPARE(found.unknownLength, 1);
    QCOMPARE(found.hits.first().id, a.episodes.at(5));
    // The newest that fits, not the newest of all
    rule.insert(QStringLiteral("atMost"), 90);
    rule.insert(QStringLiteral("atLeast"), 60);
    rule.insert(QStringLiteral("newest"), true);
    m_core->setListRules(emptied, rule, false);
    const RuleMatches newest = ListRuleSearcher::look(dbPath(), db()->listRules(emptied), -1);
    QCOMPARE(newest.matching, 1);
    QCOMPARE(newest.hits.first().id, a.episodes.at(3));

    // A limit set later: what the rule put there and is too long may leave
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    rule = ruleMap(QString(), QString(), QList<qint64>() << a.id);
    rule.insert(QStringLiteral("atMost"), 45);
    m_core->setListRules(list, rule, false, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 2, 5000);
    QCOMPARE(QSet<qint64>::fromList(db()->queueIds(list)), QSet<qint64>() << a.episodes.at(0) << a.episodes.at(1)
                                                                       << a.episodes.at(2) << a.episodes.at(5));
}

void DataTest::listRules_lengthAtUpdates()
{
    const Show a = addShow(QStringLiteral("Upd"), 3);
    const int list = m_core->createList(QStringLiteral("L"));
    QVariantMap rule = ruleMap(QString(), QString(), QList<qint64>() << a.id);
    rule.insert(QStringLiteral("atMost"), 45);
    m_core->setListRules(list, rule, false);
    ParsedFeed feed;
    feed.title = QStringLiteral("Upd");
    const QList<int> seconds { 2700, 3600, 0 };
    for (int i = 0; i < seconds.size(); ++i) {
        ParsedEpisode e;
        e.guid = QStringLiteral("len-%1").arg(i);
        e.title = QStringLiteral("New %1").arg(i);
        e.published = 1710000000 + i;
        e.duration = seconds.at(i);
        feed.episodes.append(e);
    }
    QCOMPARE(db()->applyFeed(a.id, feed, QString(), QString()), 3);
    emit m_core->m_updater->podcastUpdated(a.id, 3);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << db()->findEpisodeByGuid(a.id, QStringLiteral("len-0")));
}

// (484) Out of the playlist once, in its order, also older than the newest 50; the mark "added by
// hand" stays, so the rule never takes such an episode out of the list
void DataTest::listRules_moveFromPlaylist()
{
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    const Show a = addShow(QStringLiteral("Move"), 60);
    const Show b = addShow(QStringLiteral("Stay"), 2);
    const int list = m_core->createList(QStringLiteral("L"));
    const int other = m_core->createList(QStringLiteral("Other"));
    const QList<int> queued { 58, 3, 57, 56, 55, 1 };
    for (int i : queued) {
        m_core->queueAddDefault(int(a.episodes.at(i)));
    }
    m_core->queueAddDefault(int(b.episodes.at(0)));
    m_core->moveToList(int(a.episodes.at(54)), other);
    db()->recordPlayback(a.episodes.at(57), 0, 60, 600);            // started
    db()->queueSetPinned(a.episodes.at(56), true);
    m_core->setCurrentEpisode(int(a.episodes.at(55)));              // playing
    db()->queueSetAuto(a.episodes.at(1), true);                     // by Auto-Add
    m_core->reloadQueue();

    const QVariantMap rule = ruleMap(QString(), QString(), QList<qint64>() << a.id);
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    const QVariantMap counts = m_core->listRuleCounts();
    QCOMPARE(counts.value(QStringLiteral("movable")).toInt(), 3);
    QCOMPARE(counts.value(QStringLiteral("movableShown")).toInt(), 1);
    QList<qint64> expected;
    for (qint64 id : db()->queueIds()) {
        if (id == a.episodes.at(58) || id == a.episodes.at(3) || id == a.episodes.at(1)) {
            expected << id;
        }
    }
    const QVariantList preview = m_core->listRulePreview(QStringLiteral("#fff"), 5);
    QCOMPARE(preview.size(), 3);
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(m_core->m_ruleMatches->fromPlaylist.at(i).id, expected.at(i));
    }
    QCOMPARE(db()->queueListOf(a.episodes.at(58)), qint64(0));      // looking changes nothing

    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->setListRules(list, rule, false, false, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    QCOMPARE(db()->queueIds(list), expected);
    QCOMPARE(db()->queueIds().size(), 4);
    QCOMPARE(db()->queueListOf(a.episodes.at(54)), qint64(other));
    QVERIFY(!m_core->isAutoAdded(int(a.episodes.at(58))) && m_core->isAutoAdded(int(a.episodes.at(1))));
    QVERIFY(m_core->isQueued(int(a.episodes.at(58))));
    // Another rule: only the one of Auto-Add may leave, those added by hand stay
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << b.id), false, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 2, 5000);
    QVERIFY(!db()->queueIds(list).contains(a.episodes.at(1)));
    QCOMPARE(db()->queueIds(list).size(), 2);
    // Nothing is taken at an update
    update(b, QStringList() << QStringLiteral("New"));
    QCOMPARE(db()->queueListOf(b.episodes.at(0)), qint64(0));
    // Changed since the search: checked again
    db()->queueSetPinned(b.episodes.at(0), true);
    QVERIFY(db()->queueTakeFromPlaylist(QList<qint64>() << b.episodes.at(0) << b.episodes.at(1), list).isEmpty());
}

// (484) "Newest only": the one moved drives out the older one; not taken when the list has a newer
void DataTest::listRules_moveNewestOnly()
{
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    const Show a = addShow(QStringLiteral("A"), 4);
    const Show b = addShow(QStringLiteral("B"), 4);
    const int list = m_core->createList(QStringLiteral("L"));
    db()->queueAddAll(QList<qint64>() << a.episodes.at(1) << b.episodes.at(1), list, true);
    m_core->queueAddDefault(int(a.episodes.at(3)));
    m_core->queueAddDefault(int(a.episodes.at(2)));                 // not the newest: stays
    m_core->reloadQueue();
    QVariantMap rule = ruleMap(QString(), QString(), QList<qint64>() << a.id << b.id);
    rule.insert(QStringLiteral("newest"), true);
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(3).toInt(), 0);
    QCOMPARE(counted.last().at(4).toInt(), 1);
    QVariantMap counts = m_core->listRuleCounts();
    QCOMPARE(counts.value(QStringLiteral("movable")).toInt(), 1);
    QCOMPARE(counts.value(QStringLiteral("leavingMoving")).toInt(), 1);
    QCOMPARE(counts.value(QStringLiteral("leavingBoth")).toInt(), 2);
    QCOMPARE(m_core->listRulePreview(QStringLiteral("#fff"), 4).size(), 2);
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->setListRules(list, rule, true, true, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << a.episodes.at(3) << b.episodes.at(3));
    QCOMPARE(db()->queueIds(), QList<qint64>() << a.episodes.at(2));
    // The list has a newer one that does not match but stays
    rule.insert(QStringLiteral("without"), db()->episode(a.episodes.at(3)).title);
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    counts = m_core->listRuleCounts();
    QCOMPARE(counts.value(QStringLiteral("movable")).toInt(), 0);
    QCOMPARE(counts.value(QStringLiteral("movableShown")).toInt(), 0);
}

// (487) The newer one is pinned while the search runs: it stays in the playlist, the older one in the list
void DataTest::listRules_newerOneDoesNotCome()
{
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    const Show a = addShow(QStringLiteral("A"), 4);
    const Show b = addShow(QStringLiteral("B"), 4);
    const int list = m_core->createList(QStringLiteral("L"));
    db()->queueAddAll(QList<qint64>() << a.episodes.at(1) << b.episodes.at(1), list, true);
    m_core->queueAddDefault(int(a.episodes.at(3)));
    m_core->reloadQueue();
    QVariantMap rule = ruleMap(QString(), QString(), QList<qint64>() << a.id << b.id);
    rule.insert(QStringLiteral("newest"), true);
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(m_core->listRuleCounts().value(QStringLiteral("leavingBoth")).toInt(), 2);
    QSqlQuery q(db()->handle());
    QVERIFY(q.exec(QStringLiteral("UPDATE queue SET pinned = 1 WHERE episode_id = %1").arg(a.episodes.at(3))));
    m_core->onListFillFound(m_core->m_ruleMatches, true, true, true);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << a.episodes.at(1) << b.episodes.at(3));
    QCOMPARE(db()->queueIds(), QList<qint64>() << a.episodes.at(3));
}

// (487) "Newest only" with more than 50 podcasts: the numbers go by the episodes that are really offered
void DataTest::listRules_numbersWithNewestOnly()
{
    const int list = m_core->createList(QStringLiteral("L"));
    QList<qint64> ids;
    for (int i = 0; i < 60; ++i) {
        const Show show = addShow(QStringLiteral("S%1").arg(i), 2);
        ids.append(show.id);
        if (i < 5) {    // the list has one by hand that is newer than what matches
            QSqlQuery q(db()->handle());
            QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET title = 'other', published = published + 100000000 WHERE id = %1").arg(show.episodes.at(1))));
            QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET published = published + 50000000 WHERE id = %1").arg(show.episodes.at(0))));
            m_core->moveToList(int(show.episodes.at(1)), list);
        }
    }
    QVariantMap rule = ruleMap(QString(), QStringLiteral("other"), ids);
    rule.insert(QStringLiteral("newest"), true);
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(1).toInt(), 55);
    QCOMPARE(counted.last().at(2).toInt(), 45);
    QCOMPARE(m_core->listRuleCounts().value(QStringLiteral("shown")).toInt(), 45);
}

// (484) As when the rule adds: a list that ran out does not take over again
void DataTest::listRules_moveIntoAFinishedList()
{
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    const Show a = addShow(QStringLiteral("Night"), 4);
    const int list = m_core->createList(QStringLiteral("L"));
    m_core->moveToList(int(a.episodes.at(0)), list);
    m_core->setCurrentEpisode(int(a.episodes.at(0)));
    QCOMPARE(m_core->queueNext(int(a.episodes.at(0))), -1);
    m_core->queueRemove(int(a.episodes.at(0)));
    m_core->queueAddDefault(int(a.episodes.at(1)));
    QVERIFY(!m_core->m_lastListEnded);
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), false, false, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << a.episodes.at(1));
    QVERIFY(m_core->m_lastListEnded);
}

// (485) "Stop filling automatically": the rule goes, the episodes stay and count as added by hand
void DataTest::listRules_stopFilling()
{
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    const Show a = addShow(QStringLiteral("Night"), 3);
    const int list = m_core->createList(QStringLiteral("L"));
    const int other = m_core->createList(QStringLiteral("M"));
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->removeListRules(list);          // no rule yet: nothing happens
    QCOMPARE(messages.count(), 0);
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), true);
    QTRY_COMPARE_WITH_TIMEOUT(db()->queueIds(list).size(), 3, 5000);
    m_core->moveToList(int(a.episodes.at(0)), other);
    QVERIFY(db()->queueSetAuto(a.episodes.at(0), true));
    QVERIFY(m_core->isAutoAdded(int(a.episodes.at(1))));
    messages.clear();
    m_core->removeListRules(list);
    QCOMPARE(messages.count(), 1);
    QVERIFY(db()->listRules(list).isEmpty());
    QCOMPARE(db()->queueIds(list).size(), 2);
    QVERIFY(!m_core->isAutoAdded(int(a.episodes.at(1))));
    QCOMPARE(db()->queueAutoIds(), QList<qint64>() << a.episodes.at(0));   // only this list
    // Emptied on the page: the same
    m_core->setListRules(list, ruleMap(QStringLiteral("nothing"), QString()), false);
    QVERIFY(!db()->listRules(list).isEmpty());
    m_core->setListRules(list, ruleMap(QString(), QString()), false);
    QVERIFY(db()->listRules(list).isEmpty());
    // The podcasts of the rule are gone: "Save" is blocked there, this works
    QVariantMap lost = ruleMap(QString(), QString());
    lost.insert(QStringLiteral("lost"), true);
    m_core->setListRules(list, lost, false);
    QVERIFY(!db()->listRules(list).isEmpty());
    m_core->removeListRules(list);
    QVERIFY(db()->listRules(list).isEmpty());
    // (487) A rule on an empty list goes away too
    const int empty = m_core->createList(QStringLiteral("E"));
    m_core->setListRules(empty, ruleMap(QStringLiteral("nothing"), QString()), false);
    m_core->removeListRules(empty);
    QVERIFY(db()->listRules(empty).isEmpty());
    // (487) No rule, but episodes: no message, and they stay marked as automatic
    QVERIFY(db()->queueSetAuto(a.episodes.at(0), true));
    messages.clear();
    m_core->removeListRules(other);
    QCOMPARE(messages.count(), 0);
    QVERIFY(db()->queueAutoIds().contains(a.episodes.at(0)));
}

// (485) One line for a word in a long title or in the description: it begins just before the word
void DataTest::listRules_previewRows()
{
    const Show a = addShow(QStringLiteral("Night"), 1);
    const QString title = QStringLiteral("A very long title that goes on and on before it comes to Japan & more");
    QSqlQuery q(db()->handle());
    q.prepare(QStringLiteral("UPDATE episodes SET title = ? WHERE id = ?"));
    q.addBindValue(title);
    q.addBindValue(a.episodes.at(0));
    QVERIFY(q.exec());
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int,int,int,int,int,int)));
    QVERIFY(m_core->countListRules(ruleMap(QStringLiteral("Japan"), QString()), 0) > 0);
    QTRY_COMPARE_WITH_TIMEOUT(counted.count(), 1, 5000);
    const QVariantMap row = m_core->listRulePreview(QStringLiteral("#fff")).first().toMap();
    QCOMPARE(row.value(QStringLiteral("wordAt")).toInt(), title.indexOf(QStringLiteral("Japan")));
    QCOMPARE(row.value(QStringLiteral("brief")).toString(),
             QStringLiteral("… it comes to <b><font color=\"#fff\">Japan</font></b> &amp; more"));
    QCOMPARE(row.value(QStringLiteral("upToWord")).toString(),
             QStringLiteral("A very long title that goes on and on before it comes to <b><font color=\"#fff\">Japan</font></b>…"));
    QCOMPARE(row.value(QStringLiteral("podcastName")).toString(), QStringLiteral("Night"));
    QVERIFY(row.contains(QStringLiteral("imageUrl")));
}

// (478) The words also count in the name of the podcast, with and without
void DataTest::listRules_podcastName()
{
    ListRules rules;
    rules.words = ListRules::splitWords(QStringLiteral("amiga"));
    const RuleMatcher with(rules);
    QVERIFY(with.matches(QStringLiteral("Episode 1"), QString(), QStringLiteral("The Amiga Hour")));
    QVERIFY(!with.matches(QStringLiteral("Episode 1"), QString(), QStringLiteral("Kitchen")));
    QVERIFY(!with.matches(QStringLiteral("Episode 1"), QString()));
    ListRules without;
    without.podcasts << 1;
    without.without = rules.words;
    QVERIFY(!RuleMatcher(without).matches(QStringLiteral("Episode 1"), QString(), QStringLiteral("The Amiga Hour")));
    QVERIFY(RuleMatcher(without).matches(QStringLiteral("Episode 1"), QString(), QStringLiteral("Kitchen")));
    RuleHit hit;
    with.explain(QStringLiteral("Episode 1"), QString(), &hit, QStringLiteral("The Amiga Hour"));
    QVERIFY(hit.inTitle.isEmpty() && hit.inPodcast.size() == 1 && hit.inPodcast.first().at == 4);
}

// (478) "Only on Wi-Fi": losing it stops a running download, the part stays and is resumed; what
// the user allowed over mobile data goes on
void DataTest::downloads_holdWithoutWifi()
{
    HalfFile server;
    const Show show = addShow(QStringLiteral("Show"), 2);
    const qint64 held = show.episodes.at(0);
    const qint64 allowed = show.episodes.at(1);
    withRaw(m_core->databasePath(), false, [&](QSqlDatabase &raw) {
        QSqlQuery q(raw);
        q.prepare(QStringLiteral("UPDATE episodes SET url = ? WHERE id = ?"));
        const QList<qint64> ids = QList<qint64>() << held << allowed;
        for (qint64 id : ids) {
            q.addBindValue(server.address(QString::number(id)));
            q.addBindValue(id);
            QVERIFY(q.exec());
        }
    });
    DownloadManager *d = m_core->m_downloads;
    const QString folder = phoneDownloads() + QStringLiteral("/Show");
    const QString first = folder + QStringLiteral("/first.mp3");
    const QString second = folder + QStringLiteral("/second.mp3");
    QSignalSpy failed(d, SIGNAL(failed(qint64,QString)));
    d->allowMobile(allowed);
    d->download(held, first);
    d->download(allowed, second);
    QTRY_VERIFY(QFileInfo::exists(second + QStringLiteral(".part")));
    QTest::qWait(500);      // the bytes are read; on disk only when the file is closed
    d->setHold(true);
    QVERIFY(!d->isActive(held));
    QVERIFY(d->isActive(allowed));
    QVERIFY(d->waitsForHold(held));
    QVERIFY(d->pendingIds().contains(held));
    QCoreApplication::processEvents();      // pump must not start it again
    QVERIFY(!d->isActive(held));
    QCOMPARE(QFileInfo(first + QStringLiteral(".part")).size(), qint64(1000));
    QCOMPARE(failed.count(), 0);
    d->setHold(false);
    QTRY_VERIFY(QFileInfo::exists(first));
    QCOMPARE(readFile(first), QByteArray(1000, 'a') + QByteArray(1000, 'b'));
    QCOMPARE(server.ranges, 1);
    // A waiting one is cancelled as any other
    d->setHold(true);
    d->cancel(allowed);
}

void DataTest::listRules_wordsAndJson()
{
    QCOMPARE(ListRules::splitWords(QStringLiteral(" climate ,, heat   pump, Climate, - , \"AI\", \u201eKI\u201c,")),
             QStringList() << QStringLiteral("climate") << QStringLiteral("heat pump") << QStringLiteral("AI")
                           << QStringLiteral("KI"));
    ListRules rules;
    QVERIFY(rules.isEmpty() && !rules.isActive());
    QCOMPARE(rules.toJson(), QString());
    rules.without << QStringLiteral("x-ray");
    QVERIFY(!rules.isEmpty() && !rules.isActive());        // excluded words alone
    rules.folders << 0 << 7;
    QVERIFY(rules.isActive());
    rules.podcasts << 12;
    rules.words << QStringLiteral("a, \"b\"");
    rules.inDescription = true;
    const ListRules read = ListRules::fromJson(rules.toJson());
    QCOMPARE(read.folders, rules.folders);
    QCOMPARE(read.podcasts, rules.podcasts);
    QCOMPARE(read.words, rules.words);
    QCOMPARE(read.without, rules.without);
    QVERIFY(read.inDescription && !read.sourcesLost);
    QVERIFY(ListRules::fromJson(QStringLiteral("nonsense")).isEmpty());
    // Which podcasts it concerns
    QVERIFY(read.concerns(12, 3) && read.concerns(1, 7) && read.concerns(1, 0) && !read.concerns(1, 3));
    ListRules words;
    words.words << QStringLiteral("x");
    QVERIFY(words.concerns(1, 0));
    QVERIFY(!ListRules().concerns(1, 0));

    QCOMPARE(m_core->listRulesState(ruleMap(QString())), 1);
    QCOMPARE(m_core->listRulesState(ruleMap(QStringLiteral(" , "))), 1);
    QCOMPARE(m_core->listRulesState(ruleMap(QString(), QStringLiteral("x"))), 2);
    QCOMPARE(m_core->listRulesState(ruleMap(QStringLiteral("x"))), 0);
    QCOMPARE(m_core->listRulesState(ruleMap(QString(), QString(), QList<qint64>() << 3)), 0);
}

void DataTest::listRules_foldAsTheSearch()
{
    // What the search finds as one word the rule finds too
    const QStringList titles { QStringLiteral("Größe – Maß\u00a0und Übermaß"), QStringLiteral("ÄRGER. It's O\u0308de"),
                               QStringLiteral("S-Bahn-Verkehr 24.12.") };
    for (const QString &title : titles) {
        ListRules rules;
        rules.words << title;
        QVERIFY(RuleMatcher(rules).matches(title, QString()));
        rules.words = QStringList() << Database::foldForSearch(title);
        QVERIFY(Database::matchesSearch(QStringList() << title, rules.words.first()));
    }
}

void DataTest::listRules_descriptionAsTheReaderSeesIt()
{
    const auto hit = [](const QString &word, const char *html) {
        ListRules rules;
        rules.words << word;
        rules.inDescription = true;
        return RuleMatcher(rules).matches(QStringLiteral("Title"), QString::fromUtf8(html));
    };
    const char *const html = "<p class=\"intro\">Die W&auml;rme<b>pumpe</b> &amp; <strong>&#214;l</strong></p><p>Gas</p>"
                             "<a href=\"https://example.org/climate/rss\">Mehr</a><style>.x { color: red }</style> 3 < 5 oder so";
    QVERIFY(hit(QStringLiteral("Wärmepumpe"), html));
    QVERIFY(hit(QStringLiteral("Öl"), html));
    QVERIFY(hit(QStringLiteral("oder"), html));
    QVERIFY(!hit(QStringLiteral("strong"), html));
    QVERIFY(!hit(QStringLiteral("class"), html));
    QVERIFY(!hit(QStringLiteral("rss"), html));
    QVERIFY(!hit(QStringLiteral("climate"), html));
    QVERIFY(!hit(QStringLiteral("color"), html));
    QVERIFY(!hit(QStringLiteral("ölga"), html));                    // across two paragraphs
    QVERIFY(!hit(QStringLiteral("strong"), "&lt;strong&gt;Sea&lt;/strong&gt;"));    // encoded twice
    QVERIFY(hit(QStringLiteral("sea"), "&lt;strong&gt;Sea&lt;/strong&gt;"));
    QCOMPARE(RuleMatcher::plainText(QStringLiteral("a & b &foo; <")), QStringLiteral("a & b &foo; <"));

    // A feed with content:encoded only, in the update and in the count
    const Show a = addShow(QStringLiteral("Html"), 2);
    const int list = m_core->createList(QStringLiteral("L"));
    m_core->setListRules(list, ruleMap(QStringLiteral("tide"), QString(), QList<qint64>(), QList<qint64>(), true), false);
    ParsedFeed feed;
    feed.title = QStringLiteral("Html");
    ParsedEpisode e;
    e.guid = QStringLiteral("html-1");
    e.title = QStringLiteral("One");
    e.descriptionHtml = QStringLiteral("<p>High tide</p>");
    e.published = 1710000000;
    feed.episodes.append(e);
    QCOMPARE(db()->applyFeed(a.id, feed, QString(), QString()), 1);
    QCOMPARE(ListRuleSearcher::look(dbPath(), db()->listRules(list), -1).waiting(), 1);
    emit m_core->m_updater->podcastUpdated(a.id, 1);
    QCOMPARE(db()->queueIds(list).size(), 1);
}

void DataTest::listRules_afterTheListRanOut()
{
    const Show a = addShow(QStringLiteral("Night"), 4);
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    const int list = m_core->createList(QStringLiteral("L"));
    m_core->setListRules(list, ruleMap(QStringLiteral("sea")), false);
    m_core->queueAddDefault(int(a.episodes.at(1)));
    m_core->moveToList(int(a.episodes.at(0)), list);
    m_core->setCurrentEpisode(int(a.episodes.at(0)));
    QCOMPARE(m_core->queueNext(int(a.episodes.at(0))), -1);         // the end of the list
    const QList<qint64> n = update(a, QStringList() << QStringLiteral("Sea one"));
    QCOMPARE(db()->queueIds(list), n);
    m_core->reloadQueue();                                          // also after a restart
    // An episode from elsewhere: the playlist follows, not the list its rule has filled again
    m_core->setCurrentEpisode(int(a.episodes.at(2)));
    QCOMPARE(m_core->contextList(int(a.episodes.at(2))), 0);
    // Started from the list itself it runs, and more from the rule changes nothing
    m_core->setCurrentEpisode(int(n.first()));
    update(a, QStringList() << QStringLiteral("Sea two"));
    m_core->setCurrentEpisode(int(a.episodes.at(2)));
    QCOMPARE(m_core->contextList(int(a.episodes.at(2))), list);
}

void DataTest::listRules_sourceGoneWhileEditing()
{
    const Show a = addShow(QStringLiteral("Gone"), 2);
    const Show b = addShow(QStringLiteral("Here"), 2);
    const int list = m_core->createList(QStringLiteral("L"));
    QVERIFY(db()->removePodcast(a.id));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id << b.id, QList<qint64>() << 77), false);
    QCOMPARE(db()->listRules(list).podcasts, QList<qint64>() << b.id);
    QVERIFY(db()->listRules(list).folders.isEmpty());
    m_core->setListRules(list, ruleMap(QStringLiteral("x"), QString(), QList<qint64>() << a.id), false);
    QVERIFY(db()->listRules(list).sourcesLost);
}

void DataTest::listRules_updateFillsTheFirstMatchingList()
{
    const Show a = addShow(QStringLiteral("Science"), 4);
    const Show b = addShow(QStringLiteral("Talk"), 4);
    const int folder = m_core->createFolder(QStringLiteral("Nature"));
    db()->setPodcastFolder(a.id, folder);
    const int climate = m_core->createList(QStringLiteral("Climate"));
    const int nature = m_core->createList(QStringLiteral("Nature"));
    m_core->setListRules(climate, ruleMap(QStringLiteral("climate, AI"), QStringLiteral("trailer")), false);
    m_core->setListRules(nature, ruleMap(QString(), QString(), QList<qint64>(), QList<qint64>() << folder), false);
    QCOMPARE(m_core->lists().first().toMap().value(QStringLiteral("hasRule")).toBool(), true);
    // Saving a rule moves nothing by itself
    QVERIFY(db()->queuedIds().isEmpty());

    QSignalSpy queue(m_core.get(), SIGNAL(queueChanged()));
    const QList<qint64> n = update(a, QStringList() << QStringLiteral("Climate one") << QStringLiteral("Birds")
                                                    << QStringLiteral("Climate trailer") << QStringLiteral("Climate two"));
    // The upper list wins; what it excludes goes to the next; new ones at the end, the newest last
    QCOMPARE(db()->queueIds(climate), QList<qint64>() << n.at(0) << n.at(3));
    QCOMPARE(db()->queueIds(nature), QList<qint64>() << n.at(1) << n.at(2));
    QCOMPARE(queue.count(), 1);
    QVERIFY(m_core->isQueued(int(n.at(0))) && m_core->isAutoAdded(int(n.at(0))));
    QVERIFY(row(n.at(0)).isNew);        // stays in New episodes
    // Another podcast, not in the folder
    const QList<qint64> t = update(b, QStringList() << QStringLiteral("Maintain") << QStringLiteral("On AI"));
    QCOMPARE(db()->queueIds(climate).last(), t.at(1));
    QVERIFY(!m_core->isQueued(int(t.at(0))));
    QVERIFY(db()->queueIds().isEmpty());
    // Another order counts for the next update only
    m_core->moveList(nature, -1);
    QCOMPARE(db()->queueIds(climate).size(), 3);
    const QList<qint64> c = update(a, QStringList() << QStringLiteral("Climate three"));
    QCOMPARE(m_core->queueList(int(c.first())), nature);
    // A podcast that moves into the folder later belongs to it
    db()->setPodcastFolder(b.id, folder);
    const QList<qint64> d = update(b, QStringList() << QStringLiteral("Harbors"));
    QCOMPARE(m_core->queueList(int(d.first())), nature);
    // The description only with the switch
    m_core->setListRules(nature, ruleMap(QStringLiteral("tide")), false);
    const QStringList text(QStringLiteral("About the TIDE and the moon"));
    QCOMPARE(m_core->queueList(int(update(b, QStringList(QStringLiteral("One")), text).first())), -1);
    m_core->setListRules(nature, ruleMap(QStringLiteral("tide"), QString(), QList<qint64>(), QList<qint64>(), true), false);
    QCOMPARE(m_core->queueList(int(update(b, QStringList(QStringLiteral("Two")), text).first())), nature);
    // Excluded words look there too
    m_core->setListRules(nature, ruleMap(QStringLiteral("tide"), QStringLiteral("moon"), QList<qint64>(), QList<qint64>(), true), false);
    QCOMPARE(m_core->queueList(int(update(b, QStringList(QStringLiteral("Three")), text).first())), -1);
}

void DataTest::listRules_whatStaysOut()
{
    const Show a = addShow(QStringLiteral("Out"), 3);
    const int list = m_core->createList(QStringLiteral("All"));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), false);
    // The first update of a subscription (as for Auto-Add)
    emit m_core->m_updater->podcastUpdated(a.id, 3);
    QVERIFY(db()->queueIds(list).isEmpty());
    // By hand somewhere else, heard, taken out again: an update does not touch them
    const QList<qint64> n = update(a, QStringList() << QStringLiteral("A") << QStringLiteral("B"));
    QCOMPARE(db()->queueIds(list), n);
    m_core->queueRemove(int(n.at(0)));
    m_core->moveToList(int(n.at(1)), 0);
    QVERIFY(!m_core->isAutoAdded(int(n.at(1))));
    const QList<qint64> m = update(a, QStringList() << QStringLiteral("C"));
    QCOMPARE(db()->queueIds(list), m);
    QCOMPARE(db()->queueIds(), QList<qint64>() << n.at(1));
    // Excluded words alone and a rule taken away do nothing
    m_core->setListRules(list, ruleMap(QString(), QStringLiteral("zzz")), false);
    update(a, QStringList() << QStringLiteral("D"));
    m_core->setListRules(list, ruleMap(QString()), false);
    update(a, QStringList() << QStringLiteral("E"));
    QCOMPARE(db()->queueIds(list), m);
    // An ended podcast
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), false);
    db()->setArchived(a.id, true);
    update(a, QStringList() << QStringLiteral("F"));
    QCOMPARE(db()->queueIds(list), m);
    QCOMPARE(ListRuleSearcher::look(dbPath(), db()->listRules(list), -1).matching, 0);
}

void DataTest::listRules_beforeAutoAdd()
{
    const Show a = addShow(QStringLiteral("Auto"), 3);
    m_core->setSetting(QStringLiteral("podcast.%1.autoAdd").arg(a.id), QStringLiteral("end"));
    const int list = m_core->createList(QStringLiteral("Climate"));
    m_core->setListRules(list, ruleMap(QStringLiteral("climate")), false);
    const QList<qint64> n = update(a, QStringList() << QStringLiteral("Climate") << QStringLiteral("Other"));
    QCOMPARE(db()->queueIds(list), QList<qint64>() << n.at(0));
    QCOMPARE(db()->queueIds(), QList<qint64>() << n.at(1));
}

void DataTest::listRules_fillUp()
{
    const Show a = addShow(QStringLiteral("Fill"), 70);
    const Show b = addShow(QStringLiteral("Few"), 3);
    const int list = m_core->createList(QStringLiteral("Fill"));
    const int other = m_core->createList(QStringLiteral("Other"));
    m_core->markPlayed(int(a.episodes.at(69)));
    m_core->moveToList(int(a.episodes.at(68)), other);
    m_core->moveToList(int(b.episodes.at(0)), list);        // by hand, stays in front
    m_core->setCurrentEpisode(int(a.episodes.at(67)));      // the one playing is left out

    // The count of the page
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(ruleMap(QStringLiteral("nothing at all")));
    const int number = m_core->countListRules(ruleMap(QString(), QString(), QList<qint64>() << a.id));
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.count(), 1);                           // only the last one asked for
    QCOMPARE(counted.first().at(0).toInt(), number);
    QCOMPARE(counted.first().at(1).toInt(), 69);
    QCOMPARE(counted.first().at(2).toInt(), 48);             // of the newest 50

    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QSignalSpy queue(m_core.get(), SIGNAL(queueChanged()));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    QCOMPARE(queue.count(), 1);
    QList<qint64> expected;
    expected << b.episodes.at(0);
    for (int i = 19; i < 67; ++i) {
        expected << a.episodes.at(i);
    }
    QCOMPARE(db()->queueIds(list), expected);               // of the newest 50, the newest last
    QVERIFY(m_core->isQueued(int(a.episodes.at(19))));
    QVERIFY(m_core->isAutoAdded(int(a.episodes.at(19))));       // (477)
    QVERIFY(!m_core->isAutoAdded(int(b.episodes.at(0))));
    QCOMPARE(m_core->queueList(int(a.episodes.at(68))), other);
    // Again: no older ones; what was taken out comes back only this way
    m_core->queueRemove(int(a.episodes.at(20)));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 2, 5000);
    QCOMPARE(db()->queueIds(list).size(), 1 + 48);
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 3, 5000);   // nothing left, says so
    QCOMPARE(db()->queueIds(list).size(), 1 + 48);
}

void DataTest::listRules_fillOfTwoListsAndRestore()
{
    const Show a = addShow(QStringLiteral("One"), 5);
    const Show b = addShow(QStringLiteral("Two"), 5);
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    const int first = m_core->createList(QStringLiteral("First"));
    const int second = m_core->createList(QStringLiteral("Second"));
    m_core->setListRules(first, ruleMap(QString(), QString(), QList<qint64>() << a.id), true);
    m_core->setListRules(second, ruleMap(QString(), QString(), QList<qint64>() << b.id), true);
    QTRY_COMPARE_WITH_TIMEOUT(db()->queueIds(first).size() + db()->queueIds(second).size(), 10, 5000);
    QCOMPARE(db()->queueIds(first), a.episodes);
    // Deleted while it is being filled
    m_core->queueClear(first);
    m_core->setListRules(first, ruleMap(QString(), QString(), QList<qint64>() << a.id), true);
    m_core->deleteList(first, false);
    QTest::qWait(300);
    QCOMPARE(db()->queuedIds().size(), 5);
    // The rules are part of the backup
    const QString backup = backedUp();
    m_core->setListRules(second, ruleMap(QStringLiteral("x")), false);
    m_core->setListRules(second, ruleMap(QStringLiteral("x")), true);       // ends with the restore
    QVERIFY(restored(backup));
    QCOMPARE(db()->listRules(second).podcasts, QList<qint64>() << b.id);
}

void DataTest::listRules_deletedAndMergedSources()
{
    const Show a = addShow(QStringLiteral("A"), 3);
    const Show b = addShow(QStringLiteral("B"), 3);
    const Show c = addShow(QStringLiteral("C"), 3);
    const int folder = m_core->createFolder(QStringLiteral("F"));
    db()->setPodcastFolder(c.id, folder);
    const int list = m_core->createList(QStringLiteral("L"));
    const int words = m_core->createList(QStringLiteral("W"));
    m_core->setListRules(words, ruleMap(QStringLiteral("zebra")), false);
    m_core->setListRules(list, ruleMap(QStringLiteral("climate"), QString(), QList<qint64>() << a.id << b.id,
                                       QList<qint64>() << folder), false);
    // Merged: the remaining one stands in the rule, once
    QVERIFY(db()->mergePodcasts(a.id, b.id));
    QCOMPARE(db()->listRules(list).podcasts, QList<qint64>() << b.id);
    // A folder without podcasts matches nothing, not everything
    m_core->deleteFolder(folder);
    QCOMPARE(db()->listRules(list).folders, QList<qint64>());
    QVERIFY(db()->listRules(list).isActive());
    // The last source goes: the rule rests, never "all podcasts"
    QVERIFY(db()->removePodcast(b.id));
    const ListRules rules = db()->listRules(list);
    QVERIFY(rules.sourcesLost && !rules.isActive() && !rules.hasSources());
    QCOMPARE(rules.words, QStringList() << QStringLiteral("climate"));
    QCOMPARE(m_core->listRulesState(m_core->listRules(list)), 3);
    const QList<qint64> n = update(c, QStringList() << QStringLiteral("Climate") << QStringLiteral("Zebra"));
    QCOMPARE(m_core->queueList(int(n.at(0))), -1);
    QCOMPARE(m_core->queueList(int(n.at(1))), words);       // a rule without podcasts is not touched
    // A folder that gets the same id is another one
    QCOMPARE(m_core->createFolder(QStringLiteral("G")), folder);
    QVERIFY(!db()->listRules(list).hasSources());
    // Chosen anew: on again
    QVariantMap map = m_core->listRules(list);
    map.insert(QStringLiteral("podcasts"), QVariantList() << int(c.id));
    m_core->setListRules(list, map, false);
    QVERIFY(db()->listRules(list).isActive());
    const int empty = m_core->createFolder(QStringLiteral("Empty"));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>(), QList<qint64>() << empty), false);
    update(c, QStringList() << QStringLiteral("Climate 2"));
    QVERIFY(db()->queueIds(list).isEmpty());
}

void DataTest::listRules_summary()
{
    const Show a = addShow(QStringLiteral("Alpha"), 2);
    const Show b = addShow(QStringLiteral("Beta"), 2);
    const int folder = m_core->createFolder(QStringLiteral("Nature"));
    const int list = m_core->createList(QStringLiteral("L"));
    QCOMPARE(m_core->listRuleSummary(list), QString());
    m_core->setListRules(list, ruleMap(QStringLiteral("climate,AI")), false);
    QCOMPARE(m_core->listRuleSummary(list), QStringLiteral("From all podcasts, with \"climate\" or \"AI\""));
    QCOMPARE(m_core->listRules(list).value(QStringLiteral("words")).toString(), QStringLiteral("climate, AI"));
    m_core->setListRules(list, ruleMap(QStringLiteral("AI"), QString(), QList<qint64>() << a.id << b.id,
                                       QList<qint64>() << 0 << folder), false);
    QCOMPARE(m_core->listRuleSummary(list), QStringLiteral("From Other podcasts, Nature and 2 more, with \"AI\""));
    QCOMPARE(m_core->listRuleSources(m_core->listRules(list), 4), QStringLiteral("Other podcasts, Nature, Alpha, Beta"));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id), false);
    QCOMPARE(m_core->listRuleSummary(list), QStringLiteral("All from Alpha"));
}

void DataTest::listRules_sentence()
{
    const Show a = addShow(QStringLiteral("Alpha"), 2);
    const Show b = addShow(QStringLiteral("Beta %2"), 2);
    const int tech = m_core->createFolder(QStringLiteral("Tech"));
    const auto says = [&](const QString &words, const QString &without, const QList<qint64> &podcasts,
                          const QList<qint64> &folders, bool description, const char *sentence) {
        const QString text = m_core->listRuleSentence(ruleMap(words, without, podcasts, folders, description));
        if (text != QString::fromUtf8(sentence)) {
            qWarning() << text;
            return false;
        }
        return true;
    };
    const QList<qint64> none;
    const QList<qint64> folder { tech };
    const QString x;
    QVERIFY(says(x, x, none, none, false, "Nothing is added by itself yet. Choose certain podcasts or folders, or enter a word."));
    QVERIFY(m_core->listRuleSentence(ruleMap(x, QStringLiteral("trailer"))).startsWith(QLatin1String("Something is still missing")));
    QVERIFY(says(x, x, none, folder, false, "All new episodes from the folder Tech."));
    QVERIFY(says(x, x, none, folder, true, "All new episodes from the folder Tech."));
    QVERIFY(says(QStringLiteral("KI, Linux"), x, none, folder, false,
                 "New episodes from the folder Tech with \"KI\" or \"Linux\" in the title or podcast name."));
    QVERIFY(says(QStringLiteral("Klima"), x, none, none, false, "New episodes from all podcasts with \"Klima\" in the title or podcast name."));
    QVERIFY(says(QStringLiteral("Klima"), x, none, none, true,
                 "New episodes from all podcasts with \"Klima\" in the title, podcast name or description."));
    // Names and words with a placeholder in them; many of them
    QVERIFY(says(QStringLiteral("50%1"), x, QList<qint64>() << b.id, none, false, "New episodes from Beta %2 with \"50%1\" in the title or podcast name."));
    QVERIFY(says(QStringLiteral("a,b,c,d,e"), x, QList<qint64>() << a.id << b.id, folder, false,
                 "New episodes from Tech, Alpha, Beta %2 with \"a\", \"b\", \"c\" or 2 more words in the title or podcast name."));
    QVERIFY(says(QStringLiteral("a,b,c,d"), QStringLiteral("trailer"), none, folder, false,
                 "New episodes from the folder Tech with \"a\", \"b\", \"c\" or \"d\" in the title or podcast name."
                 " Left out: episodes with \"trailer\" in the title or podcast name."));
    QVERIFY(m_core->listRuleSentence(ruleMap(x, x, QList<qint64>() << 9999)).contains(QLatin1String("are gone")));
    QVariantMap lost = ruleMap(x);
    lost.insert(QStringLiteral("lost"), true);
    QVERIFY(m_core->listRuleSentence(lost).contains(QLatin1String("are gone")));
    const int list = m_core->createList(QStringLiteral("L"));
    m_core->setListRules(list, ruleMap(QStringLiteral("KI"), QStringLiteral("trailer"), none, folder), false);
    QCOMPARE(m_core->listRuleSummary(list), QStringLiteral("From Tech, with \"KI\", without \"trailer\""));
}

// Number, preview and filling: the same 50, counted before those already placed are left out
void DataTest::listRules_previewIsWhatIsAdded()
{
    const Show a = addShow(QStringLiteral("Prev"), 60);
    const int list = m_core->createList(QStringLiteral("L"));
    const int other = m_core->createList(QStringLiteral("Other"));
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    m_core->queueAddDefault(int(a.episodes.at(59)));
    m_core->moveToList(int(a.episodes.at(57)), other);
    m_core->moveToList(int(a.episodes.at(30)), list);
    m_core->moveToList(int(a.episodes.at(2)), other);       // older than the 50
    m_core->setCurrentEpisode(int(a.episodes.at(55)));
    const QVariantMap rule = ruleMap(QString(), QString(), QList<qint64>() << a.id);
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(rule);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.first().at(1).toInt(), 60);
    const QVariantList preview = m_core->listRulePreview(QStringLiteral("#fff"));
    QCOMPARE(preview.size(), 50);
    QList<qint64> open;
    double before = 1e18;
    for (int i = 0; i < preview.size(); ++i) {
        const QVariantMap row = preview.at(i).toMap();
        QVERIFY(row.value(QStringLiteral("published")).toDouble() <= before);       // newest first
        before = row.value(QStringLiteral("published")).toDouble();
        if (!row.value(QStringLiteral("placed")).toBool()) {
            open.prepend(m_core->m_ruleMatches->hits.at(i).id);
        }
    }
    QCOMPARE(open.size(), 46);
    QCOMPARE(counted.first().at(2).toInt(), 46);
    QCOMPARE(preview.at(0).toMap().value(QStringLiteral("listId")).toInt(), 0);
    QCOMPARE(preview.at(2).toMap().value(QStringLiteral("listName")).toString(), QStringLiteral("Other"));
    QVERIFY(preview.at(4).toMap().value(QStringLiteral("playing")).toBool());
    QCOMPARE(db()->queueIds(list).size(), 1);               // looking changes nothing

    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->setListRules(list, rule, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << a.episodes.at(30) << open);
    QCOMPARE(m_core->queueList(int(a.episodes.at(57))), other);
    QCOMPARE(m_core->queueList(int(a.episodes.at(59))), 0);
}

void DataTest::listRules_previewMarks()
{
    const auto marks = [](const QString &words, const QString &title, const QString &description) {
        ListRules rules;
        rules.words = ListRules::splitWords(words);
        rules.inDescription = !description.isEmpty();
        RuleHit hit;
        RuleMatcher(rules).explain(title, description, &hit);
        const QString text = hit.inTitle.isEmpty() ? hit.excerpt : hit.title;
        const QList<RuleRange> ranges = hit.inTitle.isEmpty() ? hit.inExcerpt : hit.inTitle;
        QStringList found;
        for (int i = 0; i < ranges.size(); ++i) {
            found << text.mid(ranges.at(i).at, ranges.at(i).length);
        }
        return found.join(QLatin1Char('|'));
    };
    const QString x;
    QCOMPARE(marks(QStringLiteral("klima, KI"), QStringLiteral("KI im Klimawandel, Skiklima"), x), QStringLiteral("KI|Klima|klima"));
    QCOMPARE(marks(QStringLiteral("waermepumpe"), QStringLiteral("Über die Wärme-Pumpe"), x), QStringLiteral("Wärme-Pumpe"));
    QCOMPARE(marks(QStringLiteral("größe"), QStringLiteral("Groesse, GRO\u0308\u00dfe"), x), QStringLiteral("Groesse|GR\u00d6\u00dfe"));
    QCOMPARE(marks(QStringLiteral("öl"), QStringLiteral("Das Öl"), x), QStringLiteral("Öl"));
    QCOMPARE(marks(QStringLiteral("heatpump"), QStringLiteral("A heat pump"), x), QStringLiteral("heat pump"));
    QCOMPARE(marks(QStringLiteral("climate, mate"), QStringLiteral("Climate"), x), QStringLiteral("Climate"));
    // Only in the description: the place, cut between words
    const QString filler = QStringLiteral("lorem ipsum dolor sit amet ").repeated(20);
    const QString text = QStringLiteral("<p>") + filler + QStringLiteral("</p><b>W&auml;rme</b>pumpe &amp; <i>mehr</i> ") + filler;
    QCOMPARE(marks(QStringLiteral("wärmepumpe"), QStringLiteral("Title"), text), QStringLiteral("Wärmepumpe"));
    ListRules rules;
    rules.words << QStringLiteral("wärmepumpe");
    rules.inDescription = true;
    RuleHit hit;
    RuleMatcher(rules).explain(QStringLiteral("Title"), text, &hit);
    QVERIFY(hit.excerpt.startsWith(QStringLiteral("… ")) && hit.excerpt.endsWith(QStringLiteral(" …")));
    QVERIFY(hit.excerpt.contains(QStringLiteral("Wärmepumpe & mehr")) && hit.excerpt.size() < 170);
    rules.words = QStringList() << QStringLiteral("klima");     // one run without an end
    hit = RuleHit();
    RuleMatcher(rules).explain(QStringLiteral("Title"), QStringLiteral("klima").repeated(5000), &hit);
    QVERIFY(hit.excerpt.size() < 400 && hit.inExcerpt.size() == 1);
    QVERIFY(hit.inExcerpt.first().at + hit.inExcerpt.first().length <= hit.excerpt.size());
    rules.words = QStringList() << QStringLiteral("wärmepumpe");
    hit = RuleHit();
    RuleMatcher(rules).explain(QStringLiteral("Wärmepumpe"), text, &hit);
    QCOMPARE(hit.inTitle.size(), 1);
    // As HTML: escaped, the word in color
    addShow(QStringLiteral("Html"), 1);
    const Show s = addShow(QStringLiteral("Tags"), 2);
    update(s, QStringList() << QStringLiteral("<i>Sea</i> & more"));
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(ruleMap(QStringLiteral("sea")));
    QVERIFY(counted.wait(5000));
    QCOMPARE(m_core->listRulePreview(QStringLiteral("#123456")).first().toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("&lt;i&gt;<b><font color=\"#123456\">Sea</font></b>&lt;/i&gt; &amp; more"));
}

// (477) "Keep only the newest episode of each podcast"
void DataTest::listRules_notNewest()
{
    const auto entry = [](qint64 id, qint64 podcast, qint64 published, bool fixed) {
        ListEntry e;
        e.id = id;
        e.podcastId = podcast;
        e.published = published;
        e.fixed = fixed;
        return e;
    };
    QList<ListEntry> entries;
    entries << entry(1, 1, 100, false) << entry(2, 1, 300, false) << entry(3, 1, 200, false)
            << entry(4, 2, 50, false)                               // alone
            << entry(5, 3, 10, true) << entry(6, 3, 20, false)      // the older one stays: fixed
            << entry(7, 4, 10, false) << entry(8, 4, 20, true)      // a fixed newer one drives out
            << entry(9, 5, 10, false) << entry(10, 5, 10, false);   // the same time: the later row
    QCOMPARE(ListEntry::notNewest(entries), QList<qint64>() << 1 << 3 << 7 << 9);
    QVERIFY(ListEntry::notNewest(QList<ListEntry>()).isEmpty());
}

void DataTest::listRules_newestOnlyAtUpdates()
{
    const Show a = addShow(QStringLiteral("News"), 3);
    const Show b = addShow(QStringLiteral("Slow"), 3);
    const int list = m_core->createList(QStringLiteral("News"));
    const int lower = m_core->createList(QStringLiteral("Lower"));
    QVariantMap rule = ruleMap(QString(), QStringLiteral("trailer"), QList<qint64>() << a.id << b.id);
    rule.insert(QStringLiteral("newest"), true);
    m_core->setListRules(list, rule, false);
    m_core->setListRules(lower, ruleMap(QString(), QString(), QList<qint64>() << a.id), false);
    QVERIFY(m_core->listRules(list).value(QStringLiteral("newest")).toBool());

    m_updateCounter = 1000;
    // Two at once: only the newest, the other does not go to the list below
    const QList<qint64> first = update(a, QStringList() << QStringLiteral("Mon") << QStringLiteral("Tue"));
    QCOMPARE(db()->queueIds(list), QList<qint64>() << first.at(1));
    QVERIFY(db()->queueIds(lower).isEmpty());
    const QList<qint64> other = update(b, QStringList() << QStringLiteral("Weekly"));
    // The next one drives it out; it stays unplayed and new, the other podcast's stays
    const QList<qint64> second = update(a, QStringList() << QStringLiteral("Wed"));
    QCOMPARE(db()->queueIds(list), QList<qint64>() << other.at(0) << second.at(0));
    QVERIFY(!m_core->isQueued(int(first.at(1))));
    QVERIFY(!m_core->isAutoAdded(int(first.at(1))));
    QVERIFY(!db()->episode(first.at(1)).played);
    QVERIFY(db()->episode(first.at(1)).isNew);
    // Delivered late, older than the one waiting: does not come in
    m_updateCounter = 500;
    const QList<qint64> late = update(a, QStringList() << QStringLiteral("Late"));
    QVERIFY(!m_core->isQueued(int(late.at(0))));
    QCOMPARE(db()->queueIds(list), QList<qint64>() << other.at(0) << second.at(0));
    m_updateCounter = 2000;
    // One that does not match drives nothing out
    update(a, QStringList() << QStringLiteral("Trailer"));
    QCOMPARE(db()->queueIds(list), QList<qint64>() << other.at(0) << second.at(0));
    // Never: playing, started, added by hand
    m_core->setCurrentEpisode(int(second.at(0)));
    const QList<qint64> third = update(a, QStringList() << QStringLiteral("Thu"));
    QVERIFY(m_core->isQueued(int(second.at(0))));
    m_core->setCurrentEpisode(0);
    db()->recordPlayback(third.at(0), 0, 60, 600);
    m_core->queueRemove(int(second.at(0)));
    m_core->moveToList(int(second.at(0)), list);
    const QList<qint64> fourth = update(a, QStringList() << QStringLiteral("Fri"));
    QCOMPARE(QSet<qint64>::fromList(db()->queueIds(list)),
             QSet<qint64>() << other.at(0) << second.at(0) << third.at(0) << fourth.at(0));
}

void DataTest::listRules_newestOnlyFill()
{
    const Show a = addShow(QStringLiteral("One"), 5);
    const Show b = addShow(QStringLiteral("Two"), 5);
    const int list = m_core->createList(QStringLiteral("L"));
    QVariantMap rule = ruleMap(QString(), QString(), QList<qint64>() << a.id << b.id);
    rule.insert(QStringLiteral("newest"), true);
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(1).toInt(), 2);              // number and preview: one of each
    QCOMPARE(counted.last().at(2).toInt(), 2);
    QCOMPARE(m_core->listRulePreview(QStringLiteral("#fff")).size(), 2);
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->setListRules(list, rule, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    QCOMPARE(QSet<qint64>::fromList(db()->queueIds(list)), QSet<qint64>() << a.episodes.last() << b.episodes.last());

    // First without the restriction, then with it: the older ones no longer match
    m_core->queueClear(list);
    const QVariantMap plain = ruleMap(QString(), QString(), QList<qint64>() << a.id << b.id);
    m_core->setListRules(list, plain, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 2, 5000);
    QCOMPARE(db()->queueIds(list).size(), 10);
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(2).toInt(), 0);
    QCOMPARE(counted.last().at(3).toInt(), 8);
    QCOMPARE(m_core->listRulePreview(QStringLiteral("#fff"), 1).size(), 8);
    QSignalSpy queue(m_core.get(), SIGNAL(queueChanged()));
    m_core->setListRules(list, rule, false, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 3, 5000);
    QCOMPARE(queue.count(), 1);
    QCOMPARE(QSet<qint64>::fromList(db()->queueIds(list)), QSet<qint64>() << a.episodes.last() << b.episodes.last());
}

// (477, review) What an added episode drives out is part of the number, and stays when "Remove" is off
void DataTest::listRules_newestOnlyAddAndRemove()
{
    const Show a = addShow(QStringLiteral("One"), 5);
    const int list = m_core->createList(QStringLiteral("L"));
    const QVariantMap plain = ruleMap(QString(), QString(), QList<qint64>() << a.id);
    QVariantMap rule = plain;
    rule.insert(QStringLiteral("newest"), true);
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->setListRules(list, plain, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    m_core->queueRemove(int(a.episodes.at(4)));
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(2).toInt(), 1);
    QCOMPARE(counted.last().at(3).toInt(), 3);
    QCOMPARE(counted.last().at(4).toInt(), 4);
    QCOMPARE(m_core->listRulePreview(QStringLiteral("#fff"), 2).size(), 4);
    m_core->setListRules(list, rule, true, false);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 2, 5000);
    QCOMPARE(db()->queueIds(list).size(), 5);
    m_core->queueRemove(int(a.episodes.at(4)));
    m_core->setListRules(list, rule, true, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 3, 5000);
    QCOMPARE(db()->queueIds(list), QList<qint64>() << a.episodes.at(4));
    // A newer one that stays (put there by hand): an older one is not offered
    m_core->queueClear(list);
    m_core->moveToList(int(a.episodes.at(4)), list);
    rule.insert(QStringLiteral("without"), db()->episode(a.episodes.at(4)).title);
    m_core->countListRules(rule, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(1).toInt(), 0);
    QCOMPARE(counted.last().at(2).toInt(), 0);
}

void DataTest::listRules_whatNoLongerMatches()
{
    const Show a = addShow(QStringLiteral("Keep"), 4);
    const Show b = addShow(QStringLiteral("Drop"), 8);
    const int list = m_core->createList(QStringLiteral("L"));
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    m_core->moveToList(int(b.episodes.at(0)), list);                    // by hand
    QSignalSpy messages(m_core.get(), SIGNAL(message(QString)));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << a.id << b.id), true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 1, 5000);
    QCOMPARE(db()->queueIds(list).size(), 12);
    db()->recordPlayback(b.episodes.at(1), 0, 60, 600);                 // started
    m_core->setCurrentEpisode(int(b.episodes.at(2)));                   // playing
    // Dragged to a place by hand
    m_core->queueSetOrder(QVariantList() << int(b.episodes.at(3)), int(b.episodes.at(3)), list);
    db()->setDownloaded(b.episodes.at(4), QStringLiteral("/nowhere/x.mp3"));

    const QVariantMap onlyA = ruleMap(QString(), QString(), QList<qint64>() << a.id);
    QSignalSpy counted(m_core.get(), SIGNAL(listRulesCounted(int, int, int, int, int, int)));
    m_core->countListRules(onlyA, list);
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(3).toInt(), 4);
    const QVariantList leaving = m_core->listRulePreview(QStringLiteral("#fff"), 1);
    QCOMPARE(leaving.size(), 4);
    QCOMPARE(leaving.first().toMap().value(QStringLiteral("podcast")).toString(), db()->podcast(b.id).title);
    m_core->countListRules(onlyA);                                      // not asked for a list
    QVERIFY(counted.wait(5000));
    QCOMPARE(counted.last().at(3).toInt(), 0);

    m_core->setListRules(list, onlyA, false);                           // declined: all stay
    QTest::qWait(100);
    QCOMPARE(db()->queueIds(list).size(), 12);
    m_core->setListRules(list, onlyA, false, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 2, 5000);
    QSet<qint64> expected = QSet<qint64>::fromList(a.episodes);
    expected << b.episodes.at(0) << b.episodes.at(1) << b.episodes.at(2) << b.episodes.at(3);
    QCOMPARE(QSet<qint64>::fromList(db()->queueIds(list)), expected);
    for (int i = 4; i < 8; ++i) {
        QVERIFY(!m_core->isQueued(int(b.episodes.at(i))));
        QVERIFY(!db()->episode(b.episodes.at(i)).played);
    }
    QVERIFY(db()->episode(b.episodes.at(4)).downloaded);
    // Both at once: the words changed; adds and removes with one signal
    QSignalSpy queue(m_core.get(), SIGNAL(queueChanged()));
    m_core->setListRules(list, ruleMap(QString(), QString(), QList<qint64>() << b.id), true, true);
    QTRY_COMPARE_WITH_TIMEOUT(messages.count(), 3, 5000);
    QCOMPARE(queue.count(), 1);
    QCOMPARE(QSet<qint64>::fromList(db()->queueIds(list)), QSet<qint64>::fromList(b.episodes));
}

void DataTest::listRules_changed()
{
    const Show a = addShow(QStringLiteral("One"), 1);
    const int list = m_core->createList(QStringLiteral("L"));
    QVariantMap rule = ruleMap(QStringLiteral("climate, AI"), QString(), QList<qint64>() << a.id);
    QVERIFY(m_core->listRulesChanged(list, rule));
    m_core->setListRules(list, rule, false);
    QVERIFY(!m_core->listRulesChanged(list, rule));
    QVERIFY(!m_core->listRulesChanged(list, ruleMap(QStringLiteral(" climate ,AI,"), QString(), QList<qint64>() << a.id)));
    rule.insert(QStringLiteral("newest"), true);
    QVERIFY(m_core->listRulesChanged(list, rule));
    m_core->setListRules(list, rule, false);
    QVERIFY(m_core->listRuleSummary(list).endsWith(QLatin1String("only the newest")));
    QVERIFY(m_core->listRuleSentence(rule).endsWith(QLatin1String("Only the newest of each podcast stays.")));
    // The switch alone is no rule
    QVariantMap alone = ruleMap(QString());
    alone.insert(QStringLiteral("newest"), true);
    QCOMPARE(m_core->listRulesState(alone), 1);
}

// (477) "Download all" of a list
void DataTest::listDownloads()
{
    const Show a = addShow(QStringLiteral("Load"), 6);
    const int list = m_core->createList(QStringLiteral("L"));
    m_core->setSetting(QStringLiteral("playlist.download"), QStringLiteral("0"));
    for (int i = 0; i < 5; ++i) {
        m_core->moveToList(int(a.episodes.at(i)), list);
    }
    db()->setDownloaded(a.episodes.at(0), QStringLiteral("/nowhere/x.mp3"));
    m_core->setCurrentEpisode(int(a.episodes.at(1)));
    QVariantMap stats = m_core->queueStats(int(a.episodes.at(1)), list);
    QCOMPARE(stats.value(QStringLiteral("missing")).toInt(), 4);            // the one playing too
    QCOMPARE(stats.value(QStringLiteral("batchTotal")).toInt(), 0);
    const QVariantList candidates = m_core->listDownloadCandidates(list);
    QCOMPARE(candidates.size(), 4);
    QCOMPARE(candidates.first().toMap().value(QStringLiteral("podcast")).toString(), db()->podcast(a.id).title);
    QCOMPARE(m_core->queueStats(-1, 0).value(QStringLiteral("missing")).toInt(), 0);

    // As if they were loading: no network in this test
    const auto loading = [this](qint64 id) { m_core->m_downloadProgress.insert(int(id), 0.0); };
    loading(a.episodes.at(2));
    stats = m_core->queueStats(-1, list);
    QCOMPARE(stats.value(QStringLiteral("missing")).toInt(), 3);
    QCOMPARE(stats.value(QStringLiteral("loading")).toInt(), 1);
    QCOMPARE(stats.value(QStringLiteral("batchTotal")).toInt(), 0);         // loaded one by one
    m_core->m_listDownloads.insert(list, QSet<int>() << int(a.episodes.at(2)) << int(a.episodes.at(3)));
    loading(a.episodes.at(3));
    m_core->m_downloadProgress.remove(int(a.episodes.at(2)));
    db()->setDownloaded(a.episodes.at(2), QStringLiteral("/nowhere/y.mp3"));
    stats = m_core->queueStats(-1, list);
    QCOMPARE(stats.value(QStringLiteral("batchDone")).toInt(), 1);
    QCOMPARE(stats.value(QStringLiteral("batchTotal")).toInt(), 2);
    // One of them moved away and one loaded singly: "Stop" means what the page counts
    m_core->moveToList(int(a.episodes.at(3)), 0);
    loading(a.episodes.at(4));
    m_core->cancelListDownloads(list);
    QCOMPARE(m_core->m_downloadProgress.keys(), QList<int>() << int(a.episodes.at(3)));
    m_core->moveToList(int(a.episodes.at(3)), list);
    m_core->cancelListDownloads(list);
    QVERIFY(m_core->m_downloadProgress.isEmpty());
    stats = m_core->queueStats(-1, list);
    QCOMPARE(stats.value(QStringLiteral("batchTotal")).toInt(), 0);
    QCOMPARE(stats.value(QStringLiteral("missing")).toInt(), 3);
    QCOMPARE(db()->queueIds(list).size(), 5);                               // all stay in the list
    // The end of the last one ends the batch
    m_core->m_listDownloads.insert(list, QSet<int>() << int(a.episodes.at(3)));
    emit m_core->downloadsChanged();
    QVERIFY(m_core->m_listDownloads.isEmpty());
}

void DataTest::listRules_runTime()
{
    // 20 000 unplayed episodes with descriptions of about 2700 characters
    QString text;
    while (text.size() < 2700) {
        text += QStringLiteral("<p>In dieser Folge sprechen wir &uuml;ber <b>Schiffe</b>, Häfen und die Menschen an der Küste.</p> ");
    }
    QList<Show> shows;
    for (int p = 0; p < 40; ++p) {
        Show s;
        s.id = db()->addPodcast(QStringLiteral("https://example.org/big%1.xml").arg(p), QStringLiteral("Big %1").arg(p), false);
        ParsedFeed feed;
        feed.title = QStringLiteral("Big %1").arg(p);
        for (int i = 0; i < 500; ++i) {
            ParsedEpisode e;
            e.guid = QStringLiteral("big-%1-%2").arg(p).arg(i);
            e.title = QStringLiteral("Folge %1: Über die Größe der Schiffe").arg(i);
            e.description = text + (i % 100 == 0 ? QStringLiteral("Klimawandel") : QString());
            e.published = 1700000000 + i * 3600;
            feed.episodes.append(e);
        }
        QCOMPARE(db()->applyFeed(s.id, feed, QString(), QString()), 500);
        shows.append(s);
    }
    ListRules rules;
    rules.words << QStringLiteral("klima") << QStringLiteral("KI") << QStringLiteral("heat pump");
    rules.without << QStringLiteral("trailer");
    QElapsedTimer timer;
    timer.start();
    QCOMPARE(ListRuleSearcher::look(dbPath(), rules, -1).matching, 0);
    const qint64 titles = timer.restart();
    rules.inDescription = true;
    const RuleMatches found = ListRuleSearcher::look(dbPath(), rules, -1);
    const qint64 descriptions = timer.restart();
    QCOMPARE(found.matching, 200);
    QCOMPARE(found.hits.size(), 50);
    // An update: only its own episodes are read
    const int list = m_core->createList(QStringLiteral("L"));
    db()->setListRules(list, rules);
    timer.restart();
    m_core->applyListRules(shows.first().id, 5);
    const qint64 applied = timer.elapsed();
    qDebug() << "rules, 20000 episodes: titles" << titles << "ms, with descriptions" << descriptions
             << "ms (in the background); one update" << applied << "ms";
    QVERIFY2(titles < 2000 && descriptions < 15000 && applied < 200, "too slow");
}

// ===========================================================================
// (478) Folders of the user as podcasts: Sailcast only reads them
// ===========================================================================

namespace {

// Every file and folder below root with its size, time, content and rights
QStringList fingerprint(const QString &root)
{
    QStringList lines;
    QDirIterator it(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info(it.next());
        QByteArray hash;
        if (info.isFile()) {
            QFile file(info.filePath());
            file.open(QIODevice::ReadOnly);
            hash = QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha1).toHex();
        }
        lines.append(QStringLiteral("%1|%2|%3|%4").arg(info.filePath()).arg(info.isDir() ? 0 : info.lastModified().toMSecsSinceEpoch())
                     .arg(int(info.permissions())).arg(QString::fromLatin1(hash)));
    }
    lines.sort();
    return lines;
}

} // namespace

QString DataTest::makeBooks(const QString &name)
{
    const QString root = joined(m_home, name);
    const QString data = QFINDTESTDATA("../tagtest/data/book.mp3");
    const QString bare = QFINDTESTDATA("../tagtest/data/bare.mp3");
    int number = 0;
    const auto put = [&](const QString &source, const QString &rel) {
        QFile in(source);
        in.open(QIODevice::ReadOnly);
        touch(joined(root, rel), in.readAll() + QByteArray(++number, 'x'));     // no two files alike
    };
    put(bare, QStringLiteral("Der lange Weg/Kapitel 1.mp3"));
    put(bare, QStringLiteral("Der lange Weg/Kapitel 2.mp3"));
    put(bare, QStringLiteral("Der lange Weg/Kapitel 10.mp3"));
    put(QFINDTESTDATA("../tagtest/data/cover.jpg"), QStringLiteral("Der lange Weg/cover.jpg"));
    put(data, QStringLiteral("Vorlesung/CD 1/01.mp3"));
    put(bare, QStringLiteral("Vorlesung/CD 2/01.mp3"));
    touch(joined(root, QStringLiteral("Der lange Weg/notes.txt")), "mine");
    touch(joined(root, QStringLiteral("Papers/read me.txt")), "no audio here");
    return root;
}

void DataTest::finishScan()
{
    m_core->m_localScanner->m_pool.waitForDone();
    QCoreApplication::sendPostedEvents(m_core->m_localScanner);
    QCoreApplication::sendPostedEvents(m_core.get());
}

bool DataTest::addBooks(const QString &root, const QString &folder)
{
    m_core->checkLocalFolder(root);
    finishScan();
    return m_core->addLocalFolder(root, folder);
}

int DataTest::bookId(const QString &folder)
{
    const QList<Database::LocalPodcast> books = db()->localBooks();
    for (const Database::LocalPodcast &book : books) {
        if (book.path == folder) {
            return int(book.id);
        }
    }
    return 0;
}

// (481) "Share my podcasts" counts in SQL: the same numbers and episodes as loading them all did
void DataTest::htmlExport_countedAsLoaded()
{
    const Show a = addShow(QStringLiteral("Alpha"), 12);
    const Show b = addShow(QStringLiteral("Beta"), 9);
    const Show c = addShow(QStringLiteral("Gamma"), 3);
    addShow(QStringLiteral("Empty"), 0);
    QSqlQuery q(db()->handle());
    // Every mix of address, count and source; the same date for several episodes
    const QList<qint64> all = a.episodes + b.episodes + c.episodes;
    for (int i = 0; i < all.size(); ++i) {
        QVERIFY(q.exec(QStringLiteral("UPDATE episodes SET chapters_url = '%1', chapter_count = %2,"
                                      " chapters_source = %3, published = %4 WHERE id = %5")
                       .arg(i % 4 == 3 ? QString() : QStringLiteral("https://example.org/c.json"))
                       .arg(i % 3 == 1 ? 4 : 0).arg(i % 5 < 2 ? 1 : 0)
                       .arg(1700000000 + (i / 4) * 86400).arg(all.at(i))));
    }
    // Chapters of show notes are switched off for one podcast
    db()->setSetting(QStringLiteral("podcast.%1.notesChapters").arg(b.id), QStringLiteral("off"));
    QVERIFY(!db()->notesChaptersShown(b.id));
    int episodes = 0;
    int last5 = 0;
    int wantedAll = 0;
    const QList<PodcastRow> podcasts = db()->podcasts();
    for (const PodcastRow &p : podcasts) {
        const QList<EpisodeRow> rows = db()->episodes(p.id);      // what was done before
        QList<qint64> ids;
        int newest = 0;
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).chapterCount <= 0 && !rows.at(i).chaptersUrl.isEmpty()) {
                ids << rows.at(i).id;
                newest += i < 5 ? 1 : 0;
            }
        }
        int counted = -1;
        const QList<qint64> found = db()->chaptersWanted(p.id, 5, &counted);
        QCOMPARE(found, ids);
        QCOMPARE(counted, newest);
        QCOMPARE(db()->episodeCount(p.id), rows.size());
        episodes += rows.size();
        last5 += newest;
        wantedAll += ids.size();
    }
    QVERIFY(last5 > 0 && wantedAll > last5);
    const QVariantMap preview = m_core->htmlExportPreview(QVariantList(), QVariantList());
    QCOMPARE(preview.value(QStringLiteral("episodesAll")).toInt(), episodes);
    QCOMPARE(preview.value(QStringLiteral("chapterEpisodes")).toInt(), last5);
    QCOMPARE(preview.value(QStringLiteral("chapterEpisodesAll")).toInt(), wantedAll);
}

// (481) The name offered for the new folder: of a single folder of files its parent, of a folder
// with subfolders its own, none where the parent is Music, Documents or home
void DataTest::local_newFolderName()
{
    const auto offered = [&](const QString &path) {
        QSignalSpy checked(m_core.get(), &AppCore::localFolderChecked);
        m_core->checkLocalFolder(path);
        finishScan();
        const QVariantMap r = checked.isEmpty() ? QVariantMap() : checked.first().first().toMap();
        return r.value(QStringLiteral("ok")).toBool() ? r.value(QStringLiteral("newFolderName")).toString()
                                                      : QStringLiteral("refused");
    };
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    touch(joined(music, QStringLiteral("38C3/38C3 talks/1.mp3")), "a");
    touch(joined(music, QStringLiteral("Single/1.mp3")), "b");
    touch(joined(documents, QStringLiteral("Single too/1.mp3")), "c");
    touch(joined(m_home, QStringLiteral("In home/1.mp3")), "d");
    touch(joined(music, QStringLiteral("Books/One/1.mp3")), "e");
    QCOMPARE(offered(joined(music, QStringLiteral("38C3/38C3 talks"))), QStringLiteral("38C3"));
    QCOMPARE(offered(joined(music, QStringLiteral("Single"))), QString());
    QCOMPARE(offered(joined(documents, QStringLiteral("Single too"))), QString());
    QCOMPARE(offered(joined(m_home, QStringLiteral("In home"))), QString());
    QCOMPARE(offered(joined(music, QStringLiteral("Books"))), QStringLiteral("Books"));
    // A folder of pictures inside counts as a subfolder, too
    QVERIFY(QDir().mkpath(joined(music, QStringLiteral("38C3/38C3 talks/pictures"))));
    QCOMPARE(offered(joined(music, QStringLiteral("38C3/38C3 talks"))), QStringLiteral("38C3 talks"));
}

void DataTest::local_addAndOrder()
{
    const QString root = makeBooks();
    QVERIFY(!QTest::currentTestFailed());
    QSignalSpy checked(m_core.get(), &AppCore::localFolderChecked);
    m_core->checkLocalFolder(root);
    finishScan();
    QCOMPARE(checked.count(), 1);
    const QVariantMap found = checked.first().first().toMap();
    QVERIFY2(found.value("ok").toBool(), qPrintable(found.value("error").toString()));
    QCOMPARE(found.value("books").toInt(), 2);
    QCOMPARE(found.value("files").toInt(), 5);
    QVERIFY(m_core->addLocalFolder(root, QStringLiteral("Books")));
    QCOMPARE(db()->localBooks().size(), 2);
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    const int lecture = bookId(joined(root, QStringLiteral("Vorlesung")));
    QVERIFY(way > 0 && lecture > 0);
    QVERIFY(m_core->isLocalPodcast(way));
    QCOMPARE(m_core->podcast(way).value("title").toString(), QStringLiteral("Der lange Weg"));
    QVERIFY(m_core->podcast(way).value("folderId").toInt() > 0);
    QVERIFY(m_core->podcast(way).value("coverUrl").toString().endsWith(QStringLiteral("cover.jpg")));
    // Natural order: 1, 2, 10
    const QList<EpisodeRow> rows = db()->episodes(way, -1, Database::AllEpisodes, true);
    QCOMPARE(rows.size(), 3);
    QVERIFY(rows.at(1).url.endsWith(QStringLiteral("2.mp3")));
    QVERIFY(rows.at(2).url.endsWith(QStringLiteral("10.mp3")));
    // The chapters inside the file; both discs are one book
    const QList<EpisodeRow> talks = db()->episodes(lecture, -1, Database::AllEpisodes, true);
    QCOMPARE(talks.size(), 2);
    QVERIFY(talks.at(0).url.contains(QStringLiteral("CD%201")) || talks.at(0).url.contains(QStringLiteral("CD 1")));
    QVERIFY(talks.at(0).chapterCount > 0);
    QCOMPARE(db()->chapters(talks.at(0).id).size(), talks.at(0).chapterCount);
    // The next file follows by itself
    QCOMPARE(m_core->nextEpisodeOfPodcast(int(rows.at(0).id)), int(rows.at(1).id));
}

void DataTest::local_progressAndMarks()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    QVariantMap book = m_core->localBook(way);
    QCOMPARE(book.value("files").toList().size(), 3);
    QCOMPARE(book.value("current").toInt(), 0);
    const QList<EpisodeRow> rows = db()->episodes(way, -1, Database::AllEpisodes, true);
    m_core->markPlayedUpTo(int(rows.at(1).id));
    QVERIFY(row(rows.at(0).id).played);
    QVERIFY(row(rows.at(1).id).played);
    QVERIFY(!row(rows.at(2).id).played);
    book = m_core->localBook(way);
    QCOMPARE(book.value("current").toInt(), 2);
    QCOMPARE(book.value("playedFiles").toInt(), 2);
    // Where it was left last wins, also before files that are heard
    m_core->markUnplayed(int(rows.at(0).id));
    db()->recordPlayback(int(rows.at(0).id), 0, 7, 100);
    book = m_core->localBook(way);
    QCOMPARE(book.value("current").toInt(), 0);
    QCOMPARE(book.value("currentPosition").toInt(), 7);
    m_core->markPlayedUpTo(int(rows.at(2).id));
    QCOMPARE(m_core->localBook(way).value("current").toInt(), -1);
    m_core->restartLocalBook(way);
    book = m_core->localBook(way);
    QCOMPARE(book.value("current").toInt(), 0);
    QCOMPARE(book.value("playedFiles").toInt(), 0);
    // Not for a podcast
    const Show show = addShow(QStringLiteral("Show"), 2);
    m_core->markPlayedUpTo(int(show.episodes.at(1)));
    m_core->restartLocalBook(int(show.id));
    QVERIFY(!row(show.episodes.at(0)).played);
    QVERIFY(m_core->localBook(int(show.id)).isEmpty());
}

void DataTest::local_rescanKeepsProgress()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const QString folder = joined(root, QStringLiteral("Der lange Weg"));
    const int way = bookId(folder);
    QList<EpisodeRow> rows = db()->episodes(way, -1, Database::AllEpisodes, true);
    const qint64 first = rows.at(0).id, second = rows.at(1).id, third = rows.at(2).id;
    m_core->markPlayed(int(first));
    db()->recordPlayback(int(second), 0, 9, 100);
    const QString cover = m_core->podcast(way).value("coverUrl").toString();
    m_core->rescanLocal();
    finishScan();
    QCOMPARE(m_core->podcast(way).value("coverUrl").toString(), cover);
    QCOMPARE(db()->episodes(way, -1, Database::AllEpisodes, true).size(), 3);
    // The user renames, adds and takes away files and adds a book
    QVERIFY(QFile::rename(folder + QStringLiteral("/Kapitel 2.mp3"), folder + QStringLiteral("/Kapitel 02 neu.mp3")));
    QVERIFY(QFile::copy(folder + QStringLiteral("/Kapitel 10.mp3"), folder + QStringLiteral("/Kapitel 11.mp3")));
    QVERIFY(QDir().mkpath(joined(root, QStringLiteral("Neu"))));
    QVERIFY(QFile::copy(folder + QStringLiteral("/Kapitel 10.mp3"), joined(root, QStringLiteral("Neu/eins.mp3"))));
    QVERIFY(QFile::remove(folder + QStringLiteral("/Kapitel 1.mp3")));
    m_core->updateAll();
    finishScan();
    QVERIFY(bookId(joined(root, QStringLiteral("Neu"))) > 0);
    rows = db()->episodes(way, -1, Database::AllEpisodes, true);
    QVERIFY(row(first).id == first && row(first).played);       // heard before: stays in the list
    QCOMPARE(row(second).position, 9);                          // the renamed file keeps its place
    QVERIFY(row(second).url.contains(QStringLiteral("neu")));
    QCOMPARE(row(third).id, third);
    QCOMPARE(rows.size(), 4);
    // The folder is away (memory card out): everything stays
    QVERIFY(QDir().rename(root, root + QStringLiteral("-away")));
    QSignalSpy scanned(m_core.get(), &AppCore::localBookScanned);
    m_core->rescanLocal();
    finishScan();
    m_core->rescanLocal(way);
    finishScan();
    QCOMPARE(scanned.count(), 1);
    QVERIFY(!scanned.first().at(1).toBool());
    QCOMPARE(db()->localBooks().size(), 3);
    QCOMPARE(db()->episodes(way, -1, Database::AllEpisodes, true).size(), 4);
    QVERIFY(LocalFolders::isProtected(folder + QStringLiteral("/Kapitel 10.mp3")));
}

// The most important rule: everything the app can do to files, asked for with a book
void DataTest::local_filesStayUntouched()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root, QStringLiteral("Books")));
    const QStringList before = fingerprint(root);
    const QString folder = joined(root, QStringLiteral("Der lange Weg"));
    const int way = bookId(folder);
    const int lecture = bookId(joined(root, QStringLiteral("Vorlesung")));
    const QList<EpisodeRow> rows = db()->episodes(way, -1, Database::AllEpisodes, true);
    const int id = int(rows.at(0).id);
    const Show show = addShow(QStringLiteral("Show"), 1);
    db()->setSetting(QStringLiteral("cleanup.days"), QStringLiteral("0"));

    QVERIFY(!m_core->startDownload(id));
    m_core->downloadForPlaylist(id);
    m_core->queueAddDefault(id);
    m_core->deleteDownload(id);
    QCOMPARE(m_core->deleteDownloads(QVariantList() << id << int(rows.at(1).id)), 0);
    m_core->deletePodcastDownloads(way);
    m_core->keepEpisode(id);
    m_core->stopKeeping(id);
    m_core->keepPodcastDownloads(way);
    m_core->moveDownloads(QVariantList() << way);
    m_core->archivePodcast(way, true);
    m_core->markPlayedUpTo(int(rows.at(2).id));
    m_core->queueRemove(id);
    m_core->cleanupDownloads(0);
    m_core->relinkAgain();
    QTest::qWait(300);
    QCOMPARE(fingerprint(root), before);
    QCOMPARE(row(id).downloaded, false);

    // Even with a wrong row: a download that claims to be the user's file
    db()->setDownloaded(show.episodes.at(0), folder + QStringLiteral("/Kapitel 1.mp3"));
    m_core->deleteDownload(int(show.episodes.at(0)));
    db()->setDownloaded(show.episodes.at(0), folder + QStringLiteral("/Kapitel 1.mp3"));
    m_core->unsubscribe(int(show.id));
    QTRY_VERIFY(!db()->podcast(show.id).id);
    QTest::qWait(300);
    QCOMPARE(fingerprint(root), before);

    // Removing the books from Sailcast, one alone and one with its folder
    m_core->unsubscribe(way);
    QTRY_VERIFY(!db()->podcast(way).id);
    QCOMPARE(fingerprint(root), before);
    m_core->unsubscribe(lecture);
    QTRY_VERIFY(!db()->podcast(lecture).id);
    QTest::qWait(300);
    QCOMPARE(fingerprint(root), before);
}

void DataTest::local_wrappersRefuse()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const QStringList before = fingerprint(root);
    const QString file = joined(root, QStringLiteral("Der lange Weg/Kapitel 1.mp3"));
    const QString other = touch(joined(m_home, QStringLiteral("own.mp3")), "x");
    QVERIFY(!LocalFolders::removeFile(file));
    QVERIFY(!LocalFolders::renameFile(file, other + QStringLiteral("2")));
    QVERIFY(!LocalFolders::renameFile(other, joined(root, QStringLiteral("Der lange Weg/new.mp3"))));
    QVERIFY(QDir().mkpath(joined(root, QStringLiteral("empty"))));
    QVERIFY(!LocalFolders::removeDir(joined(root, QStringLiteral("empty"))));
    QCOMPARE(LocalFolders::sysUnlink(QFile::encodeName(file).constData()), -1);
    QCOMPARE(LocalFolders::sysRmdir(QFile::encodeName(joined(root, QStringLiteral("empty"))).constData()), -1);
    QCOMPARE(LocalFolders::sysRename(QFile::encodeName(file).constData(), QFile::encodeName(other).constData()), -1);
    // Other ways to write the same path
    QVERIFY(!LocalFolders::removeFile(joined(root, QStringLiteral("Papers/../Der lange Weg/Kapitel 1.mp3"))));
    const QString link = joined(m_home, QStringLiteral("link"));
    QVERIFY(QFile::link(root, link));
    QVERIFY(!LocalFolders::removeFile(link + QStringLiteral("/Der lange Weg/Kapitel 1.mp3")));
    QVERIFY(QDir(joined(root, QStringLiteral("empty"))).removeRecursively());
    QCOMPARE(fingerprint(root), before);
    QVERIFY(LocalFolders::removeFile(other));       // the app's own files as before
}

void DataTest::local_nothingLeavesThePhone()
{
    const QString root = makeBooks(QStringLiteral("SecretShelf"));
    QVERIFY(addBooks(root, QStringLiteral("Books")));
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    const Show show = addShow(QStringLiteral("Show"), 1);
    const QList<EpisodeRow> rows = db()->episodes(way, -1, Database::AllEpisodes, true);
    m_core->markPlayed(int(rows.at(0).id));
    db()->recordPlayback(int(rows.at(1).id), 0, 9, 100);
    m_core->setFavorite(int(rows.at(1).id), true);
    // OPML: the podcast, not the book
    QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    const QString opml = m_core->exportOpml();
    QVERIFY(!opml.isEmpty());
    QFile file(opml);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray text = file.readAll();
    QVERIFY(text.contains("example.org"));
    QVERIFY(!text.contains("SecretShelf") && !text.contains("file:") && !text.contains("Der lange Weg"));
    QVERIFY(m_core->exportPodcastOpml(way).isEmpty());
    QVERIFY(!m_core->startHtmlExportPodcast(way));
    QVERIFY(m_core->shareLink(int(rows.at(1).id)).isEmpty());
    // Saved items: no path in the file
    const QVariantMap saved = m_core->exportSavedText(QStringLiteral("both"), QString(), QStringLiteral("en"));
    for (const QVariant &value : saved) {
        QVERIFY(!value.toString().contains(QStringLiteral("SecretShelf")));
    }
    // The sync queues know nothing of it
    QSqlDatabase raw = QSqlDatabase::cloneDatabase(QSqlDatabase::database(QSqlDatabase::connectionNames().first(), false),
                                                   QStringLiteral("localsync"));
    raw.setDatabaseName(dbPath());
    QVERIFY(raw.open());
    for (const char *table : { "sync_outbox", "sync_pending", "sync_subscriptions" }) {
        QSqlQuery q(raw);
        QVERIFY2(q.exec(QStringLiteral("SELECT * FROM %1").arg(QLatin1String(table))), table);
        while (q.next()) {
            for (int i = 0; i < q.record().count(); ++i) {
                QVERIFY2(!q.value(i).toString().contains(QStringLiteral("SecretShelf")), table);
            }
        }
    }
    raw.close();
    Q_UNUSED(show);
}

void DataTest::local_neverNew()
{
    const Show show = addShow(QStringLiteral("Show"), 2);
    const int before = db()->episodes(-1, -1, Database::NewEpisodes, false).size();
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    QCOMPARE(db()->episodes(-1, -1, Database::NewEpisodes, false).size(), before);
    QVERIFY(db()->homeHiddenIds().contains(way));
    const QList<EpisodeRow> rows = db()->episodes(-1, -1, Database::NewEpisodes, false);
    for (const EpisodeRow &e : rows) {
        QCOMPARE(e.podcastId, show.id);
    }
    // Also not after a new file and an update
    const QString folder = joined(root, QStringLiteral("Der lange Weg"));
    QVERIFY(QFile::copy(folder + QStringLiteral("/Kapitel 10.mp3"), folder + QStringLiteral("/Kapitel 11.mp3")));
    m_core->rescanLocal();
    finishScan();
    QCOMPARE(db()->episodes(-1, -1, Database::NewEpisodes, false).size(), before);
}

void DataTest::local_restoreAndRestartProtect()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const QString file = joined(root, QStringLiteral("Der lange Weg/Kapitel 1.mp3"));
    const QString copy = backedUp();
    QVERIFY(!copy.isEmpty());
    LocalFolders::setRoots(QStringList());
    newCore();
    QVERIFY(LocalFolders::isProtected(file));
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    m_core->unsubscribe(way);
    QTRY_VERIFY(!db()->podcast(way).id);
    m_core->unsubscribe(bookId(joined(root, QStringLiteral("Vorlesung"))));
    QTRY_COMPARE(db()->localBooks().size(), 0);
    QTRY_VERIFY(!m_core->m_removal.active);
    QVERIFY(restored(copy));
    QCOMPARE(db()->localBooks().size(), 2);
    QVERIFY(LocalFolders::isProtected(file));
}

void DataTest::local_refusedFolders()
{
    QSignalSpy checked(m_core.get(), &AppCore::localFolderChecked);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(data + QStringLiteral("/x"));
    QDir().mkpath(phoneDownloads());
    for (const QString &path : { m_home, QStringLiteral("/"), QFileInfo(m_home).absolutePath(), data, data + QStringLiteral("/x"),
                                 phoneDownloads(), joined(m_home, QStringLiteral("not there")) }) {
        checked.clear();
        m_core->checkLocalFolder(path);
        finishScan();
        QCOMPARE(checked.count(), 1);
        QVERIFY2(!checked.first().first().toMap().value("ok").toBool(), qPrintable(path));
        QVERIFY(!m_core->addLocalFolder(path, QString()));
    }
    QCOMPARE(db()->localBooks().size(), 0);
    // (479) The home folder and all of Music were the archive once: that alone blocks nothing
    db()->setSetting(QStringLiteral("archive.oldRoots"),
                     m_home + QLatin1Char('\n') + QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
    addShow(QStringLiteral("Same Name"), 1);
    const QString same = joined(m_home, QStringLiteral("Music/Same Name"));
    touch(joined(same, QStringLiteral("1.mp3")), "x");
    QCOMPARE(int(m_core->localFolderRefusal(same)), int(LocalFolders::Ok));
    // ... what the archive wrote does: the folder itself, one above it and one below it
    touch(joined(m_home, QStringLiteral("Music/Old/Show/episodes.json")), "{}");
    touch(joined(m_home, QStringLiteral("Music/Old/Show/more/1.mp3")), "x");
    for (const char *path : { "Music/Old", "Music/Old/Show", "Music/Old/Show/more" }) {
        QString blocker;
        QCOMPARE(int(m_core->localFolderRefusal(joined(m_home, QString::fromLatin1(path)), &blocker)),
                 int(LocalFolders::OwnFolder));
        QCOMPARE(blocker, joined(m_home, QStringLiteral("Music/Old/Show")));
    }
    // And the other way round: the app's archive cannot be put into a book folder
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    QVERIFY(!m_core->setArchiveDirectory(root));
    QVERIFY(!m_core->setArchiveDirectory(joined(root, QStringLiteral("Der lange Weg"))));
}

// (479) The quick overview: the numbers of a period, first time heard, days in a row
void DataTest::overview_numbers()
{
    const auto entry = [](int day, qint64 episode, qint64 podcast, int seconds) {
        ListeningEntry e;
        e.day = day;
        e.episodeId = episode;
        e.podcastId = podcast;
        e.seconds = seconds;
        return e;
    };
    QList<ListeningEntry> log;
    log << entry(20251230, 1, 1, 4000) << entry(20251231, 1, 1, 100)
        << entry(20260101, 2, 1, 7000) << entry(20260102, 2, 1, 200) << entry(20260103, 3, 2, 30)
        << entry(20260110, 4, 3, 3000)                // new, but within the first four weeks of the log
        << entry(20260301, 5, 4, 5000);
    const Overview::Numbers year = Overview::numbers(log, QDate(2026, 1, 1), QDate(2026, 12, 31));
    QCOMPARE(year.seconds, qint64(15230));
    QCOMPARE(year.episodes, 3);
    QCOMPARE(year.podcasts, 3);                       // 30 seconds do not count
    QCOMPARE(year.longestStreak, 3);
    QCOMPARE(year.first, QDate(2026, 1, 1));
    QCOMPARE(year.ranking.first().first, qint64(1));
    QCOMPARE(year.discovery, qint64(4));
    QCOMPARE(year.bestWeekday, 4);                    // Thursday, 1 January
    const Overview::Numbers all = Overview::numbers(log, QDate(), QDate());
    QCOMPARE(all.seconds, qint64(19330));
    QCOMPARE(all.longestStreak, 5);
    QCOMPARE(all.discovery, qint64(0));
    QCOMPARE(Overview::numbers(QList<ListeningEntry>(), QDate(), QDate()).seconds, qint64(0));
}

// Both files; no word of a private feed, a hidden podcast, one left out, or a folder of the user
void DataTest::overview_files()
{
    const int today = QDate::currentDate().toString(QStringLiteral("yyyyMMdd")).toInt();
    QList<ListeningEntry> log;
    const auto heard = [&](const Show &show, int seconds) {
        ListeningEntry e;
        e.day = today;
        e.episodeId = show.episodes.first();
        e.podcastId = show.id;
        e.podcastTitle = db()->podcast(show.id).title;
        e.seconds = seconds;
        e.mediaSeconds = seconds;
        log.append(e);
    };
    const Show open = addShow(QStringLiteral("Open <Show> %1"), 1);
    const Show second = addShow(QStringLiteral("Second"), 1);
    const Show hidden = addShow(QStringLiteral("HiddenOne"), 1);
    const Show out = addShow(QStringLiteral("LeftOut"), 1);
    const Show secret = addShow(QStringLiteral("SecretFeed"), 1);
    QSqlQuery q(db()->handle());
    QVERIFY(q.exec(QStringLiteral("UPDATE podcasts SET url = 'https://example.org/f.xml?token=abcdef' WHERE id = %1").arg(secret.id)));
    // Only listened to, not subscribed
    const Show preview = addShow(QStringLiteral("PreviewOnly"), 1);
    QVERIFY(q.exec(QStringLiteral("UPDATE podcasts SET provisional = 1 WHERE id = %1").arg(preview.id)));
    QVERIFY(db()->podcast(preview.id).provisional);
    heard(preview, 3600);
    heard(open, 40000);
    heard(second, 20000);
    heard(hidden, 30000);
    heard(out, 25000);
    heard(secret, 90000);
    QVERIFY(db()->replaceListeningLog(log));
    m_core->setHiddenFromStats(int(hidden.id), true);
    QVariantMap options;
    options.insert(QStringLiteral("period"), QStringLiteral("30"));
    options.insert(QStringLiteral("title"), QStringLiteral("My <own> title"));
    options.insert(QStringLiteral("lang"), QStringLiteral("en"));
    options.insert(QStringLiteral("excluded"), QVariantList() << int(out.id));
    options.insert(QStringLiteral("replace"), true);
    QSignalSpy done(m_core.get(), &AppCore::overviewFinished);
    m_core->startOverview(options);
    QVERIFY(done.wait(5000));
    const QString page = done.takeFirst().first().toString();
    QVERIFY2(page.endsWith(QStringLiteral(".html")), qPrintable(page));
    QFile file(page);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString html = QString::fromUtf8(file.readAll());
    QVERIFY(html.contains(QStringLiteral("My &lt;own&gt; title")) && html.contains(QStringLiteral("Open &lt;Show&gt; %1")));
    QVERIFY(html.contains(QStringLiteral("Second")) && html.contains(QStringLiteral(">50<span>hours")));     // all but the hidden one
    for (const char *name : { "HiddenOne", "LeftOut", "SecretFeed", "PreviewOnly", "token=" }) {
        QVERIFY2(!html.contains(QLatin1String(name)), name);
    }
    options.insert(QStringLiteral("picture"), true);
    m_core->startOverview(options);
    QVERIFY(done.wait(5000));
    const QImage image(done.takeFirst().first().toString());
    QCOMPARE(image.size(), QSize(1080, 1920));
    // (480) The range under "Period": from the first day with listening to the end of the period
    const QVariantMap range = m_core->overviewPreview(QStringLiteral("year"), QStringLiteral("en"));
    const auto day = [](const QVariant &ms) { return QDateTime::fromMSecsSinceEpoch(qint64(ms.toDouble())).date(); };
    QCOMPARE(day(range.value(QStringLiteral("from"))), QDate::currentDate());
    QCOMPARE(day(range.value(QStringLiteral("to"))), QDate::currentDate());
    QVERIFY(!m_core->overviewPreview(QStringLiteral("last"), QStringLiteral("en")).contains(QStringLiteral("from")));
    // Nothing in the period: said, no file
    QVERIFY(db()->replaceListeningLog(QList<ListeningEntry>()));
    m_core->startOverview(options);
    QCOMPARE(done.count(), 1);
    QVERIFY(done.first().first().toString().isEmpty());
}

void DataTest::overview_yearLine()
{
    QCOMPARE(AppCore::yearLineYear(QDate(2026, 12, 14)), 0);
    QCOMPARE(AppCore::yearLineYear(QDate(2026, 12, 15)), 2026);
    QCOMPARE(AppCore::yearLineYear(QDate(2027, 1, 31)), 2026);
    QCOMPARE(AppCore::yearLineYear(QDate(2027, 2, 1)), 0);
    QCOMPARE(m_core->yearLineOn(QDate(2026, 12, 24)), 0);        // nothing heard
    QList<ListeningEntry> log;
    for (int i = 0; i < 3; ++i) {
        const Show show = addShow(QStringLiteral("Show %1").arg(i), 1);
        ListeningEntry e;
        e.day = 20260505 + i;
        e.episodeId = show.episodes.first();
        e.podcastId = show.id;
        e.seconds = 5 * 3600;
        log.append(e);
    }
    QVERIFY(db()->replaceListeningLog(log.mid(0, 2)));
    QCOMPARE(m_core->yearLineOn(QDate(2026, 12, 24)), 0);        // two podcasts
    QVERIFY(db()->replaceListeningLog(log));
    QCOMPARE(m_core->yearLineOn(QDate(2026, 12, 24)), 2026);
    QCOMPARE(m_core->yearLineOn(QDate(2027, 1, 3)), 2026);
    db()->setSetting(QStringLiteral("overview.yearLineDone"), QStringLiteral("2026"));
    QCOMPARE(m_core->yearLineOn(QDate(2027, 1, 3)), 0);
}

// (479) The place of a file in its book and what the cover would start
void DataTest::local_bookPlace()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const QList<Database::LocalPodcast> books = db()->localBooks();
    const QList<EpisodeRow> files = db()->episodes(books.first().id, -1, Database::AllEpisodes, true);
    QVERIFY(files.size() >= 2);
    // Books are left out of the web page, but are no "private feeds"
    QCOMPARE(m_core->htmlExportPreview(QVariantList(), QVariantList()).value(QStringLiteral("skipped")).toInt(), 0);
    const QVariantMap place = m_core->bookPlace(int(files.first().id));
    QCOMPARE(place.value(QStringLiteral("number")).toInt(), 1);
    QCOMPARE(place.value(QStringLiteral("files")).toInt(), files.size());
    const QVariantList next = place.value(QStringLiteral("next")).toList();
    QCOMPARE(next.size(), files.size() - 1);
    QCOMPARE(next.first().toMap().value(QStringLiteral("episodeId")).toInt(), int(files.at(1).id));
    QCOMPARE(next.first().toMap().value(QStringLiteral("bookNumber")).toInt(), 2);
    QVERIFY(m_core->bookPlace(int(files.last().id)).value(QStringLiteral("next")).toList().isEmpty());
    const Show show = addShow(QStringLiteral("Feed"), 2);
    QVERIFY(m_core->bookPlace(int(show.episodes.at(0))).isEmpty());
    QCOMPARE(m_core->coverEpisode(), -1);
    QSqlQuery started(db()->handle());
    QVERIFY(started.exec(QStringLiteral("UPDATE episodes SET position = 30, duration = 600 WHERE id = %1").arg(show.episodes.at(1))));
    QCOMPARE(m_core->coverEpisode(), int(show.episodes.at(1)));
    m_core->queueAdd(int(show.episodes.at(0)), false);
    QCOMPARE(m_core->coverEpisode(), int(show.episodes.at(0)));
    // A file deleted without reading the folder again is passed over; the whole folder away: not
    QCOMPARE(m_core->nextEpisodeOfPodcast(int(files.at(0).id)), int(files.at(1).id));
    QVERIFY(QFile::remove(LocalFolders::toPath(files.at(1).url)));
    QCOMPARE(m_core->nextEpisodeOfPodcast(int(files.at(0).id)), files.size() > 2 ? int(files.at(2).id) : -1);
    const QString folder = LocalFolders::toPath(db()->podcast(books.first().id).url);
    QVERIFY(QDir().rename(folder, folder + QStringLiteral("-away")));
    QCOMPARE(m_core->nextEpisodeOfPodcast(int(files.at(0).id)), int(files.at(1).id));
}

// Files of the app inside: refused; and whatever the entries say, nothing is written there
void DataTest::local_ownFilesInside()
{
    const Show show = addShow(QStringLiteral("Show"), 1);
    const QString root = makeBooks();
    const QString own = joined(root, QStringLiteral("Show/1.mp3"));
    touch(own, "own");
    db()->setDownloaded(show.episodes.at(0), own);          // left where another app had it
    QVERIFY(!addBooks(root));
    QCOMPARE(db()->localBooks().size(), 0);
    // The folder of the backups lies in Downloads
    const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    touch(joined(downloads, QStringLiteral("Audiobooks/One/1.mp3")), "x");
    QDir().mkpath(m_core->backupDirectory());
    QVERIFY(!addBooks(downloads));
    QVERIFY(addBooks(joined(downloads, QStringLiteral("Audiobooks"))));
    // Neither playlist nor cover nor a new folder
    LocalFolders::setRoots(LocalFolders::roots() << root);
    const QStringList before = fingerprint(root);
    m_core->markFoldersChanged(0);
    QTest::qWait(1500);
    QString error;
    QVERIFY(!m_core->m_downloads->makeFolder(joined(root, QStringLiteral("New/Folder")), &error));
    QVERIFY(!m_core->m_downloads->makeFolder(joined(root, QStringLiteral("Show")), &error));
    QCOMPARE(fingerprint(root), before);
}

void DataTest::local_otherPhone()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    const qint64 first = db()->episodes(way, -1, Database::AllEpisodes, true).first().id;
    QVERIFY(db()->replaceLocalFolder(m_home, QStringLiteral("/home/other")));
    QCOMPARE(LocalFolders::toPath(db()->podcast(way).url), QStringLiteral("/home/other/Hoerbuecher/Der lange Weg"));
    QCOMPARE(LocalFolders::toPath(row(first).url), QStringLiteral("/home/other/Hoerbuecher/Der lange Weg/Kapitel 1.mp3"));
    db()->setSetting(QStringLiteral("local.roots"),
                     db()->setting(QStringLiteral("local.roots")).replace(m_home, QStringLiteral("/home/other")));
    db()->setSetting(QStringLiteral("backup.home"), QStringLiteral("/home/other"));
    db()->setSetting(QStringLiteral("backup.installId"), QStringLiteral("another"));
    QVERIFY(m_core->adoptRestored());
    m_core->updateProtection();
    QCOMPARE(LocalFolders::toPath(db()->podcast(way).url), joined(root, QStringLiteral("Der lange Weg")));
    QCOMPARE(LocalFolders::toPath(row(first).url), joined(root, QStringLiteral("Der lange Weg/Kapitel 1.mp3")));
    QVERIFY(LocalFolders::isProtected(joined(root, QStringLiteral("Der lange Weg/Kapitel 1.mp3"))));
    m_core->rescanLocal();
    finishScan();
    QCOMPARE(db()->localBooks().size(), 2);
}

void DataTest::local_cardAway()
{
    const QString mount = insertCard(QStringLiteral("CARD"));
    const QString root = makeBooks(QStringLiteral("x"));
    QVERIFY(QDir().mkpath(mount));
    QVERIFY(QDir().rename(root, joined(mount, QStringLiteral("Books"))));
    const QString books = joined(mount, QStringLiteral("Books"));
    QVERIFY(addBooks(books));
    const int way = bookId(joined(books, QStringLiteral("Der lange Weg")));
    const int id = int(db()->episodes(way, -1, Database::AllEpisodes, true).first().id);
    QVERIFY(m_core->episode(id).value("onCard").toBool());
    QVERIFY(!m_core->cardMissingFor(id));
    // The folder of the downloads cannot be moved into the books
    QCOMPARE(m_core->checkCardFolder(QStringLiteral("Books")).value("error").toString(), QStringLiteral("books"));
    m_core->m_cards->m_cards.clear();
    QVERIFY(m_core->cardMissingFor(id));
}

void DataTest::log_endedSilently()
{
    const QString path = joined(m_home, QStringLiteral("end.log"));
    const QByteArray start = "\n2026-12-24 08:00:00.000 === Sailcast 478 started (arm64, SFOS)\n";
    const auto ended = [&](const QByteArray &text) {
        QFile::remove(path);
        touch(path, text);
        return !AppLog::endedSilently(path);
    };
    QVERIFY(ended(QByteArray()));
    QVERIFY(ended(start + "a\nSailcast: closed normally\nb\n"));
    QVERIFY(ended(start + "CRASH SIGSEGV - call stack:\nx\n"));
    QVERIFY(ended(start + "Sailcast: ended by SIGTERM\n"));
    QVERIFY(!ended(start + "Sailcast: closed normally\n" + start + "a\n"));
    QVERIFY(!ended(QByteArray(100000, 'x')));       // the start is further up
}

// (478) A folder of podcast episodes: by date, newest first; found later = new
void DataTest::local_podcastKind()
{
    const QString root = makeBooks();
    const QString folder = joined(root, QStringLiteral("Der lange Weg"));
    const auto stamp = [&](const QString &name, int day) {
        struct utimbuf times;
        times.actime = times.modtime = QDateTime(QDate(2025, 3, day), QTime(12, 0)).toTime_t();
        QCOMPARE(utime(QFile::encodeName(joined(folder, name)).constData(), &times), 0);
    };
    stamp(QStringLiteral("Kapitel 1.mp3"), 3);
    stamp(QStringLiteral("Kapitel 2.mp3"), 1);
    stamp(QStringLiteral("Kapitel 10.mp3"), 2);
    const QStringList before = fingerprint(root);
    m_core->checkLocalFolder(root);
    finishScan();
    QVERIFY(m_core->addLocalFolder(root, QStringLiteral("Own"), false));
    const int id = bookId(folder);
    QVERIFY(m_core->isLocalPodcast(id));
    QVERIFY(!m_core->isLocalBook(id));
    QCOMPARE(m_core->podcast(id).value("book").toBool(), false);
    QVERIFY(m_core->podcast(id).value("readAt").toDouble() > 0);
    const auto names = [&](bool oldestFirst) {
        QStringList list;
        for (const EpisodeRow &e : db()->episodes(id, -1, Database::AllEpisodes, oldestFirst)) {
            list << QFileInfo(LocalFolders::toPath(e.url)).completeBaseName();
        }
        return list;
    };
    const QStringList byDate = QStringList() << "Kapitel 1" << "Kapitel 10" << "Kapitel 2";
    QCOMPARE(names(false), byDate);
    QCOMPARE(db()->setting(QStringLiteral("podcast.%1.oldestFirst").arg(id)), QStringLiteral("0"));
    const EpisodeRow first = db()->episodes(id, -1, Database::AllEpisodes, false).first();
    QCOMPARE(m_core->episode(int(first.id)).value("published").toDouble(), double(first.published) * 1000.0);
    QVERIFY(m_core->episode(int(first.id)).value("local").toBool());
    // The first import brings nothing new, but the unplayed ones count
    QCOMPARE(db()->episodes(id, -1, Database::NewEpisodes, false).size(), 0);
    int count = 0;
    for (const FolderRow &f : db()->folders()) {
        count += f.unplayedCount;
    }
    QCOMPARE(count, 5);
    // Another file with the next "Update": new
    QVERIFY(QFile::copy(joined(folder, QStringLiteral("Kapitel 1.mp3")), joined(folder, QStringLiteral("Bonus.mp3"))));
    QFile more(joined(folder, QStringLiteral("Bonus.mp3")));
    QVERIFY(more.open(QIODevice::Append));
    more.write("yyyyyyyyyyyyyyyyyyyyyyyyyyyyy");
    more.close();
    m_core->rescanLocal();
    finishScan();
    const QList<EpisodeRow> fresh = db()->episodes(id, -1, Database::NewEpisodes, false);
    QCOMPARE(fresh.size(), 1);
    QCOMPARE(fresh.first().guid, QStringLiteral("Bonus.mp3"));
    // No download, no sync, no lists of others
    m_core->download(int(fresh.first().id));
    QVERIFY(!db()->episode(fresh.first().id).downloaded);
    // A book again: the order of the files, nothing new, the progress stays
    m_core->markPlayed(int(first.id));
    m_core->setLocalBook(id, true);
    finishScan();
    QVERIFY(m_core->isLocalBook(id));
    QCOMPARE(names(true), QStringList() << "Bonus" << "Kapitel 1" << "Kapitel 2" << "Kapitel 10");
    QCOMPARE(db()->episodes(id, -1, Database::NewEpisodes, false).size(), 0);
    QVERIFY(db()->episode(first.id).played);
    QCOMPARE(m_core->episode(int(first.id)).value("published").toDouble(), 0.0);
    // ... and back: by date at once
    m_core->setLocalBook(id, false);
    QCOMPARE(names(false).mid(1), byDate);
    finishScan();
    QCOMPARE(names(false).mid(1), byDate);
    // A book again while the folder is away: its order comes when it is back
    QVERIFY(QDir().rename(folder, folder + QStringLiteral(" x")));
    m_core->setLocalBook(id, true);
    finishScan();
    QVERIFY(QDir().rename(folder + QStringLiteral(" x"), folder));
    m_core->sortLocalBooks();
    finishScan();
    QCOMPARE(names(true), QStringList() << "Bonus" << "Kapitel 1" << "Kapitel 2" << "Kapitel 10");
    m_core->setLocalBook(id, false);
    finishScan();
    // A playlist in the folder: only for the title of a file without one, the order stays by date.
    // A book follows it
    QFile m3u(joined(folder, QStringLiteral("list.m3u")));
    QVERIFY(m3u.open(QIODevice::WriteOnly));
    m3u.write("#EXTM3U\n#EXTINF:5,Second\nKapitel 2.mp3\n#EXTINF:5,Tenth\nKapitel 10.mp3\n#EXTINF:5,First\nKapitel 1.mp3\n");
    m3u.close();
    m_core->rescanLocal();
    finishScan();
    QCOMPARE(names(false).mid(1), byDate);
    m_core->setLocalBook(id, true);
    finishScan();
    QCOMPARE(names(true), QStringList() << "Kapitel 2" << "Kapitel 10" << "Kapitel 1" << "Bonus");
    m_core->setLocalBook(id, false);
    finishScan();
    QCOMPARE(names(false).mid(1), byDate);
    QVERIFY(QFile::remove(m3u.fileName()));
    // Away: said, nothing lost
    QVERIFY(QDir().rename(folder, folder + QStringLiteral(" x")));
    m_core->rescanLocal(id);
    finishScan();
    QVERIFY(m_core->podcast(id).value("away").toBool());
    QCOMPARE(names(false).size(), 4);
    QVERIFY(QDir().rename(folder + QStringLiteral(" x"), folder));
    // Removed: every file is still there as it was
    m_core->unsubscribe(id);
    QVERIFY(QFile::remove(joined(folder, QStringLiteral("Bonus.mp3"))));
    QCOMPARE(fingerprint(root), before);
}

void DataTest::local_goesOnInOrder()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    const QList<EpisodeRow> rows = db()->episodes(way, -1, Database::AllEpisodes, true);
    m_core->markPlayedUpTo(int(rows.at(2).id));
    QCOMPARE(m_core->nextEpisodeOfPodcast(int(rows.at(0).id)), int(rows.at(1).id));
    QCOMPARE(m_core->nextEpisodeOfPodcast(int(rows.at(2).id)), -1);
    // Nothing is written and nothing announced when nothing changed
    m_core->rescanLocal();
    finishScan();
    QSignalSpy changed(m_core.get(), &AppCore::dataChanged);
    m_core->rescanLocal();
    finishScan();
    QCOMPARE(changed.count(), 0);
    // No feed update for a folder
    QSignalSpy refreshed(m_core.get(), &AppCore::podcastRefreshed);
    m_core->refreshPodcast(way);
    QVERIFY(!m_core->updating());
    QTRY_COMPARE(refreshed.count(), 1);
}

void DataTest::local_listRules()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root, QStringLiteral("Books")));
    ListRules rules;
    rules.words << QStringLiteral("Kapitel");
    QCOMPARE(ListRuleSearcher::look(dbPath(), rules, -1).matching, 0);
    const int way = bookId(joined(root, QStringLiteral("Der lange Weg")));
    rules.folders << db()->podcast(way).folderId;
    const RuleMatches found = ListRuleSearcher::look(dbPath(), rules, -1);
    QVERIFY(found.matching >= 3);
    QCOMPARE(found.hits.first().published, qint64(0));
    rules.newestOnly = true;
    QCOMPARE(ListRuleSearcher::look(dbPath(), rules, -1).matching, 0);
}

// "Only on Wi-Fi": only what the question was answered for goes over mobile data; waiting downloads
// do not block a restore
void DataTest::downloads_retryAndConsent()
{
    const Show show = addShow(QStringLiteral("Show"), 3);
    DownloadManager *d = m_core->m_downloads;
    db()->setSetting(QStringLiteral("downloads.wifiOnly"), QStringLiteral("1"));
    m_core->setProperty("noWifi", true);
    QVERIFY(!m_core->downloadAllowed());
    d->setHold(true);
    m_core->allowMobileIfAsked(int(show.episodes.at(0)));
    QVERIFY(d->waitsForHold(show.episodes.at(0)));
    m_core->mobileDataAccepted();
    m_core->allowMobileIfAsked(int(show.episodes.at(1)));
    QVERIFY(!d->waitsForHold(show.episodes.at(1)));
    QTest::qWait(10);
    m_core->allowMobileIfAsked(int(show.episodes.at(2)));
    QVERIFY(d->waitsForHold(show.episodes.at(2)));
    d->download(show.episodes.at(0));
    QTest::qWait(10);
    QVERIFY(d->isBusy());
    QVERIFY(!d->isWorking());
    d->dropWaiting();
    QVERIFY(!d->isBusy());
}

void DataTest::local_nestedAndRemovedBooks()
{
    const QString root = makeBooks();
    QVERIFY(addBooks(root));
    const QString folder = joined(root, QStringLiteral("Der lange Weg"));
    // Again, or a part of it: nothing twice
    addBooks(root);
    QCOMPARE(db()->localBooks().size(), 2);
    QVERIFY(!addBooks(joined(root, QStringLiteral("Vorlesung/CD 1"))));
    QCOMPARE(db()->localBooks().size(), 2);
    // Removed: an update does not bring it back, choosing the folder again does
    m_core->unsubscribe(bookId(folder));
    QTRY_VERIFY(!bookId(folder));
    QTRY_VERIFY(!m_core->m_removal.active);
    m_core->rescanLocal();
    finishScan();
    QCOMPARE(db()->localBooks().size(), 1);
    QVERIFY(addBooks(root));
    QCOMPARE(db()->localBooks().size(), 2);
}

DownloadManager::JobPtr DataTest::cardDownload(const Show &s, const QString &url, const QString &target)
{
    DownloadManager *d = m_core->m_downloads;
    QDir().mkpath(QFileInfo(target).absolutePath());
    DownloadManager::JobPtr job(new DownloadManager::Job);
    job->episodeId = s.episodes.at(0);
    job->podcastId = s.id;
    job->url = QUrl(url);
    job->target = target;
    job->onCard = true;
    job->opening = true;
    d->m_active.insert(job->episodeId, job);
    job->card = d->m_writer->open(job->episodeId, target + QStringLiteral(".part"), QString());
    return job;
}

void DataTest::cardWriter_inOrderAndHandedOver()
{
    const QString path = touch(joined(m_home, QStringLiteral("w/a.part")), "abc");
    CardWriter writer;
    QSignalSpy opened(&writer, SIGNAL(opened(qint64,qint64,bool,qint64,int,int)));
    QSignalSpy finished(&writer, SIGNAL(finished(qint64,qint64,bool,int,int)));
    QSignalSpy closed(&writer, SIGNAL(closed(qint64)));
    CardWriter::FilePtr file = writer.open(7, path, QString());
    writer.write(file, "def");
    QTRY_COMPARE(opened.count(), 1);
    QCOMPARE(opened.at(0).at(3).toLongLong(), qint64(3));
    writer.finish(file);
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(finished.at(0).at(2).toBool());
    ::close(finished.at(0).at(3).toInt());
    QCOMPARE(file->pending(), 0);
    QCOMPARE(readFile(path), QByteArray("abcdef"));
    file = writer.open(7, path, QString());
    writer.truncate(file);
    writer.write(file, "new");
    writer.close(file, false);
    QTRY_COMPARE(closed.count(), 1);
    QCOMPARE(readFile(path), QByteArray("new"));
    writer.remove(7, path);
    QTRY_COMPARE(closed.count(), 2);
    QVERIFY(!QFile::exists(path));
    // A folder that is not there
    writer.open(8, joined(m_home, QStringLiteral("none/b.part")), QString());
    QTRY_COMPARE(opened.count(), 3);
    QVERIFY(!opened.at(2).at(2).toBool());
}

void DataTest::cardDownload_resumedThroughTheWriter()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    HalfFile server;
    const QString target = joined(m_home, QStringLiteral("card/a.mp3"));
    touch(target + QStringLiteral(".part"), QByteArray(1000, 'a'));
    QSignalSpy done(m_core->m_downloads, SIGNAL(downloaded(qint64,QString)));
    cardDownload(s, server.address(QStringLiteral("a")), target);
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 5000);
    QCOMPARE(server.ranges, 1);
    QCOMPARE(readFile(target), QByteArray(1000, 'a') + QByteArray(1000, 'b'));
    QVERIFY(!QFile::exists(target + QStringLiteral(".part")));
    QCOMPARE(row(s.episodes.at(0)).downloadPath, target);
}

void DataTest::cardDownload_slowCardBrakesTheNetwork()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    BigFile server;
    DownloadManager *d = m_core->m_downloads;
    const QString target = joined(m_home, QStringLiteral("card/a.mp3"));
    QSignalSpy done(d, SIGNAL(downloaded(qint64,QString)));
    // The card takes nothing for a while, from the moment it is opened
    connect(d->m_writer, &CardWriter::opened, this, [d]() { d->m_writer->m_pool->start(new Sleeper(1000)); });
    const DownloadManager::JobPtr job = cardDownload(s, server.address(), target);
    QTRY_VERIFY_WITH_TIMEOUT(job->paused, 5000);
    QVERIFY(job->card->pending() < 5 * 1024 * 1024);      // not the whole file in memory
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
    QCOMPARE(readFile(target), BigFile::content());
    QCoreApplication::processEvents();
}

void DataTest::cardDownload_cancelledWhilePaused()
{
    const Show s = addShow(QStringLiteral("Show"), 1);
    BigFile server;
    DownloadManager *d = m_core->m_downloads;
    const QString target = joined(m_home, QStringLiteral("card/a.mp3"));
    QSignalSpy failed(d, SIGNAL(failed(qint64,QString)));
    connect(d->m_writer, &CardWriter::opened, this, [d]() { d->m_writer->m_pool->start(new Sleeper(500)); });
    const DownloadManager::JobPtr job = cardDownload(s, server.address(), target);
    QTRY_VERIFY_WITH_TIMEOUT(job->paused, 5000);
    QVERIFY(d->cancel(s.episodes.at(0)));
    QCOMPARE(failed.count(), 1);                // at once
    QTRY_VERIFY_WITH_TIMEOUT(d->m_ending.isEmpty(), 5000);
    QVERIFY(!QFile::exists(target + QStringLiteral(".part")));
    QVERIFY(!QFile::exists(target));
}

void DataTest::keepSeveral_andStopKeepingWithDelete()
{
    const Show s = addShow(QStringLiteral("Show"), 4);
    const QString folder = joined(phoneDownloads(), QStringLiteral("Show"));
    QVariantList ids;
    for (int i = 0; i < 4; ++i) {
        download(s.episodes.at(i), folder, QStringLiteral("%1.mp3").arg(i));
        ids << int(s.episodes.at(i));
    }
    m_core->m_bulkSliceMs = 0;
    QCOMPARE(m_core->keepInfoFor(ids, false).value(QStringLiteral("move")).toInt(), 4);
    m_core->keepEpisodes(ids.mid(0, 3));
    QTRY_VERIFY(!m_core->bulkBusy());
    for (int i = 0; i < 3; ++i) {
        QVERIFY(row(s.episodes.at(i)).downloadPath.startsWith(musicRoot()));
        QVERIFY(m_core->canStopKeeping(int(s.episodes.at(i))));
    }
    QVERIFY(!m_core->canStopKeeping(int(s.episodes.at(3))));
    QCOMPARE(m_core->stoppableEpisodeIds(ids), QVariantList(ids.mid(0, 3)));
    QCOMPARE(m_core->keptEpisodeIds(int(s.id)).size(), 3);
    // Without "delete": the file stays
    m_core->stopKeepingEpisodes(ids.mid(0, 1), false);
    QTRY_VERIFY(!m_core->bulkBusy());
    QVERIFY(!m_core->canStopKeeping(int(s.episodes.at(0))));
    QVERIFY(QFile::exists(row(s.episodes.at(0)).downloadPath));
    // With "delete": the episode in the player keeps its file
    m_core->setCurrentEpisode(int(s.episodes.at(2)));
    const QVariantMap info = m_core->keepInfoFor(m_core->keptEpisodeIds(int(s.id)), true);
    QCOMPARE(info.value(QStringLiteral("count")).toInt(), 2);
    QCOMPARE(info.value(QStringLiteral("playing")).toInt(), 1);
    const QString gone = row(s.episodes.at(1)).downloadPath;
    const QString playing = row(s.episodes.at(2)).downloadPath;
    m_core->stopKeepingEpisodes(m_core->keptEpisodeIds(int(s.id)), true);
    QTRY_VERIFY(!m_core->bulkBusy());
    QVERIFY(!QFile::exists(gone));
    QVERIFY(!row(s.episodes.at(1)).downloaded);
    QVERIFY(QFile::exists(playing));
    QVERIFY(row(s.episodes.at(2)).downloaded);
    QVERIFY(!m_core->canStopKeeping(int(s.episodes.at(2))));
    QVERIFY(row(s.episodes.at(3)).downloaded);      // not among them
}

// (487) 1.7.3 to 1.8.1: 1.8 is new as well; from 1.8 or as a new installation it is not
void DataTest::versionHistory_newForTheUser()
{
    const QString v18 = QStringLiteral("1.8");
    const QString v173 = QStringLiteral("1.7.3");
    const QString version = QStringLiteral("app.version");
    QCOMPARE(db()->setting(version), m_core->version());        // the start has stored it
    QVERIFY(!m_core->isNewForUser(v18));                        // new installation
    db()->setSetting(version, QString());
    m_core->rememberVersion(24);
    QVERIFY(!m_core->isNewForUser(v18));
    db()->setSetting(version, QString());
    m_core->rememberVersion(19);
    QVERIFY(m_core->isNewForUser(v18));
    QVERIFY(!m_core->isNewForUser(v173));
    QVERIFY(!m_core->isNewForUser(m_core->version()));          // the running one is "your version"
    m_core->rememberVersion(24);                                // the next start changes nothing
    QVERIFY(m_core->isNewForUser(v18));
    m_core->setNotesRead(v18);
    QVERIFY(!m_core->isNewForUser(v18));
    // Later updates: by the stored version, whatever the schema says
    db()->setSetting(version, QStringLiteral("1.7.2"));
    m_core->rememberVersion(24);
    QVERIFY(m_core->isNewForUser(v18));
    QVERIFY(m_core->isNewForUser(v173));
    QVERIFY(!m_core->isNewForUser(QStringLiteral("1.7.2")));
}

#include "tst_datatest.moc"
