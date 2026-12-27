// SPDX-License-Identifier: GPL-3.0-or-later
//
// sailcast-cli - tests the Sailcast core (core/) on the desktop.
// Works on its own database (default: ~/.local/share/sailcast-cli/sailcast.db),
// never on the phone's.

#include <algorithm>
#include <functional>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSaveFile>
#include <QSqlQuery>
#include <QSharedPointer>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

#include <termios.h>
#include <unistd.h>

#include "../core/localfolders.h"
#include "archiver.h"
#include "chaptersloader.h"
#include "database.h"
#include "demostats.h"
#include "downloadmanager.h"
#include "feedparser.h"
#include "feedprobe.h"
#include "feedupdater.h"
#include "foryou.h"
#include "htmlexport.h"
#include "urlmask.h"
#include "fyyd.h"
#include "gpodderimport.h"
#include "opml.h"
#include "podcastindex.h"
#include "podnews.h"
#include "shownoteschapters.h"
#include "syncengine.h"

namespace {

// Line end that also flushes (Qt 5.6 has no Qt::endl, and ::endl is
// deprecated in newer Qt 5 versions)
QTextStream &nl(QTextStream &stream)
{
    stream << QLatin1Char('\n');
    stream.flush();
    return stream;
}

QTextStream &out()
{
    static QTextStream stream(stdout);
    return stream;
}

QTextStream &err()
{
    static QTextStream stream(stderr);
    return stream;
}

QString formatDuration(int seconds)
{
    if (seconds < 0) {
        return QStringLiteral("?");
    }
    const int h = seconds / 3600;
    const int m = (seconds / 60) % 60;
    const int s = seconds % 60;
    if (h > 0) {
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

QString formatDate(qint64 seconds)
{
    if (seconds <= 0) {
        return QStringLiteral("----------");
    }
    return QDateTime::fromMSecsSinceEpoch(seconds * 1000).toString(QStringLiteral("yyyy-MM-dd"));
}

QString elide(const QString &text, int width)
{
    QString simple = text.simplified();
    return simple.size() > width ? simple.left(width - 1) + QChar(0x2026) : simple;
}

// --- Feed passwords (CLI only) ---
// The app keeps feed passwords in Sailfish Secrets. The desktop test tool
// has no such store, so it keeps them in a JSON file next to its database
// ({"<feed URL>": "<password>"}), readable by the owner only. For testing
// on the desktop, not meant as a secure password store.

QString credentialsPath(const QString &dbPath)
{
    return QFileInfo(dbPath).absolutePath() + QStringLiteral("/credentials.json");
}

QJsonObject loadCredentials(const QString &dbPath)
{
    QFile file(credentialsPath(dbPath));
    if (!file.open(QIODevice::ReadOnly)) {
        return QJsonObject();
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool saveCredentials(const QString &dbPath, const QJsonObject &credentials)
{
    QSaveFile file(credentialsPath(dbPath));
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.write(QJsonDocument(credentials).toJson());
    if (!file.commit()) {
        return false;
    }
    return QFile::setPermissions(credentialsPath(dbPath), QFile::ReadOwner | QFile::WriteOwner);
}

// Reads a line from the terminal without echo
QString readPassword(const QString &prompt)
{
    err() << prompt;
    err().flush();
    termios oldSettings;
    const bool tty = tcgetattr(STDIN_FILENO, &oldSettings) == 0;
    if (tty) {
        termios noEcho = oldSettings;
        noEcho.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &noEcho);
    }
    QTextStream in(stdin);
    const QString line = in.readLine();
    if (tty) {
        tcsetattr(STDIN_FILENO, TCSANOW, &oldSettings);
    }
    err() << nl;
    return line;
}

QString podcastLabel(const Database &db, qint64 id)
{
    const PodcastRow row = db.podcast(id);
    return row.id ? row.title : QStringLiteral("#%1").arg(id);
}

int cmdImportOpml(Database &db, const QString &path)
{
    QString error;
    const QList<OpmlEntry> entries = Opml::read(path, &error);
    if (entries.isEmpty()) {
        err() << "No feeds found in " << path << (error.isEmpty() ? QString() : ": " + error) << nl;
        return 1;
    }
    int added = 0, existing = 0;
    for (int i = 0; i < entries.size(); ++i) {
        qint64 id = db.findSubscribed(entries.at(i).url);
        if (id >= 0) {
            ++existing;
            if (entries.at(i).folder.isEmpty() || db.podcast(id).folderId != 0) {
                continue;
            }
        } else {
            id = db.addPodcast(entries.at(i).url, entries.at(i).title);
            if (id >= 0) {
                ++added;
            }
        }
        // Folders from the file (45)
        if (id >= 0 && !entries.at(i).folder.isEmpty()) {
            db.setPodcastFolder(id, db.createFolder(entries.at(i).folder));
        }
    }
    out() << entries.size() << " feeds in the file: " << added << " added, "
          << existing << " already subscribed (http/https count as the same feed)." << nl
          << "Run \"update\" to load the episodes." << nl;
    return 0;
}

int cmdExportOpml(Database &db, const QString &path)
{
    QList<OpmlEntry> entries;
    const QList<PodcastRow> podcasts = db.podcasts();
    // Folders (45): written as enclosing outlines, in the folder order
    const QList<FolderRow> folders = db.folders();
    QHash<qint64, QString> folderNames;
    for (int f = 0; f < folders.size(); ++f) {
        folderNames.insert(folders.at(f).id, folders.at(f).name);
    }
    for (int f = -1; f < folders.size(); ++f) {
        const qint64 folderId = f < 0 ? 0 : folders.at(f).id;
        for (int i = 0; i < podcasts.size(); ++i) {
            if (podcasts.at(i).folderId != folderId
                    && !(f < 0 && !folderNames.contains(podcasts.at(i).folderId))) {
                continue;
            }
            OpmlEntry entry;
            entry.title = podcasts.at(i).title;
            entry.url = podcasts.at(i).url;
            entry.htmlUrl = podcasts.at(i).link;
            entry.folder = folderNames.value(podcasts.at(i).folderId);
            entries.append(entry);
        }
    }
    QString error;
    if (!Opml::write(path, entries, &error)) {
        err() << "Export failed: " << error << nl;
        return 1;
    }
    out() << entries.size() << " feeds written to " << path << nl;
    return 0;
}

int cmdExportHtml(Database &db, const QString &path)
{
    // (294) The page without covers and rhythm; feeds with a login or key are left out
    const QList<PodcastRow> podcasts = db.podcasts();
    const QList<FolderRow> folders = db.folders();
    QList<HtmlExport::Folder> list;
    int skipped = 0;
    int count = 0;
    for (int f = -1; f < folders.size(); ++f) {
        HtmlExport::Folder folder;
        folder.name = f < 0 ? QString() : folders.at(f).name;
        const qint64 id = f < 0 ? 0 : folders.at(f).id;
        for (int i = 0; i < podcasts.size(); ++i) {
            const PodcastRow &p = podcasts.at(i);
            bool known = false;
            for (int k = 0; k < folders.size(); ++k) {
                known = known || folders.at(k).id == p.folderId;
            }
            if ((f < 0 ? known : p.folderId != id) || p.provisional) {
                continue;
            }
            if (!p.authUser.isEmpty() || UrlMask::looksPrivate(p.url)) {
                ++skipped;
                continue;
            }
            HtmlExport::Podcast h;
            h.title = p.title;
            h.author = p.author;
            h.language = p.language;
            h.categories = p.categories;
            h.description = p.description;
            h.link = p.link;
            h.feedUrl = p.url;
            h.episodeCount = p.episodeCount;
            folder.podcasts.append(h);
            ++count;
        }
        folder.countText = QStringLiteral("%1 podcasts").arg(folder.podcasts.size());
        list.append(folder);
    }
    HtmlExport::Options options;
    options.labels.subtitle = QStringLiteral("%1 podcasts \u00b7 exported %2").arg(count)
            .arg(QDate::currentDate().toString(QStringLiteral("d MMM yyyy")));
    if (skipped > 0) {
        options.labels.privateNote = QStringLiteral("%1 private feeds (with a password or a personal link) are not part of this page.").arg(skipped);
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(HtmlExport::build(list, options).toUtf8()) < 0 || !file.commit()) {
        err() << "Export failed: " << path << nl;
        return 1;
    }
    out() << count << " podcasts written to " << path << " (" << skipped << " private feeds left out)" << nl;
    return 0;
}

int cmdImportGpodder(Database &db, const QString &path)
{
    QElapsedTimer timer;
    timer.start();
    const GpodderImportResult r = GpodderImport::run(&db, path);
    if (!r.ok) {
        err() << "Import failed: " << r.error << nl;
        return 1;
    }
    out() << "Podcasts: " << r.podcastsAdded << " added, " << r.podcastsExisting << " already there" << nl
          << "Episodes: " << r.episodesAdded << " added, " << r.episodesMerged << " merged" << nl
          << "Played: " << r.played << ", in progress: " << r.inProgress << nl
          << "Took " << timer.elapsed() << " ms" << nl;
    return 0;
}

int cmdList(Database &db)
{
    const QList<PodcastRow> podcasts = db.podcasts();
    out() << QStringLiteral("%1  %2  %3  %4").arg(QStringLiteral("ID"), 4)
                 .arg(QStringLiteral("unplayed/all"), 13).arg(QStringLiteral("new"), 3)
                 .arg(QStringLiteral("title")) << nl;
    for (int i = 0; i < podcasts.size(); ++i) {
        const PodcastRow &p = podcasts.at(i);
        out() << QStringLiteral("%1  %2  %3  %4%5")
                 .arg(p.id, 4)
                 .arg(QStringLiteral("%1/%2").arg(p.unplayedCount).arg(p.episodeCount), 13)
                 .arg(p.newCount, 3)
                 .arg(elide(p.title, 60) + (p.authUser.isEmpty() ? QString() : QStringLiteral(" [login]"))
                      + (p.archived ? QStringLiteral(" [archived]") : QString())
                      + (p.downloadedCount > 0 ? QStringLiteral(" [%1 dl]").arg(p.downloadedCount) : QString()))
                 .arg(p.lastError.isEmpty() ? QString() : QStringLiteral("   [!] ") + elide(p.lastError, 50))
              << nl;
    }
    out() << podcasts.size() << " podcasts" << nl;
    return 0;
}

int cmdEpisodes(Database &db, qint64 podcastId, int limit, Database::EpisodeFilter filter)
{
    const QList<EpisodeRow> episodes = db.episodes(podcastId, limit, filter);
    // Flags: P = played, N = new, > = in progress, I = own episode image,
    // D = downloaded
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        QString flags;
        flags += e.played ? QLatin1Char('P') : QLatin1Char('.');
        flags += e.isNew ? QLatin1Char('N') : QLatin1Char('.');
        flags += e.inProgress() ? QLatin1Char('>') : QLatin1Char('.');
        flags += e.imageUrl.isEmpty() ? QLatin1Char('.') : QLatin1Char('I');
        flags += e.downloaded ? QLatin1Char('D') : QLatin1Char('.');
        const QString time = e.played ? formatDuration(e.duration > 0 ? e.duration : -1)
                                      : formatDuration(e.remaining()) + QStringLiteral(" left");
        out() << QStringLiteral("%1  %2  %3  %4  %5  %6")
                 .arg(e.id, 6)
                 .arg(formatDate(e.published))
                 .arg(flags)
                 .arg(time, 13)
                 .arg(e.chapterCount > 0 ? QStringLiteral("ch:%1").arg(e.chapterCount, -3) : QStringLiteral("      "))
                 .arg(podcastId < 0 ? QStringLiteral("%1  %2").arg(elide(e.podcastTitle, 20), -20).arg(elide(e.title, 60))
                                    : elide(e.title, 80))
              << nl;
    }
    out() << episodes.size() << " episodes (flags: P played, N new, > in progress, I own image, D downloaded)" << nl;
    return 0;
}

int cmdChapters(Database &db, qint64 episodeId)
{
    const QList<ParsedChapter> chapters = db.chapters(episodeId);
    for (int i = 0; i < chapters.size(); ++i) {
        out() << QStringLiteral("%1  %2").arg(formatDuration(static_cast<int>(chapters.at(i).startMs / 1000)), 8)
                 .arg(chapters.at(i).title) << nl;
    }
    out() << chapters.size() << " chapters" << nl;
    return 0;
}

// (344) Chapters from the time stamps in the show notes (preparation for
// 1.5, the app does not use them yet). Nothing is stored.
//   shownotes-chapters EPISODE_ID        chapters, the parser's log, the
//                                        episode's own chapters to compare
//   shownotes-chapters file PATH [SECS]  a text or HTML file (optional length)
//   shownotes-chapters all [TEXT]        every episode (podcasts whose name
//                                        contains TEXT): one line per episode
//                                        with chapters, compared with its own
//                                        chapters (Podlove/JSON), and totals
static bool sameChapters(const QList<ParsedChapter> &a, const QList<ParsedChapter> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (int i = 0; i < a.size(); ++i) {
        if (qAbs(a.at(i).startMs - b.at(i).startMs) > 5000) {
            return false;
        }
    }
    return true;
}

static void printChapters(const QList<ParsedChapter> &chapters, const QString &indent)
{
    for (const ParsedChapter &c : chapters) {
        out() << indent << QStringLiteral("%1  %2").arg(formatDuration(static_cast<int>(c.startMs / 1000)), 8).arg(c.title) << nl;
    }
}

int cmdShownotesChapters(Database &db, const QStringList &args)
{
    if (args.isEmpty()) {
        err() << "shownotes-chapters EPISODE_ID | file PATH [SECONDS] | all [TEXT]" << nl;
        return 1;
    }
    if (args.first() == QLatin1String("file")) {
        if (args.size() < 2) {
            err() << "shownotes-chapters file PATH [SECONDS]" << nl;
            return 1;
        }
        QFile f(args.at(1));
        if (!f.open(QIODevice::ReadOnly)) {
            err() << "Cannot read " << args.at(1) << nl;
            return 1;
        }
        const QString notes = QString::fromUtf8(f.readAll());
        QStringList log;
        const QList<ParsedChapter> chapters = ShownotesChapters::parse(notes, args.size() > 2 ? args.at(2).toInt() : 0, &log);
        printChapters(chapters, QString());
        out() << chapters.size() << " chapters (" << log.join(QStringLiteral("; ")) << ")" << nl;
        return 0;
    }
    if (args.first() == QLatin1String("all")) {
        // (344, review) An empty string, not a null one (bound as NULL, "? = ''" never true)
        const QString filter = args.size() > 1 ? args.mid(1).join(QLatin1Char(' ')) : QStringLiteral("");
        QSqlQuery q(db.handle());
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT e.id, COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url) AS name, e.title,"
                                 " e.duration, e.description, e.description_html, e.chapter_count, p.id"
                                 " FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                                 " WHERE p.provisional = 0 AND (? = '' OR p.title LIKE ? OR p.custom_title LIKE ?)"
                                 " ORDER BY name, e.published DESC"));
        q.addBindValue(filter);
        q.addBindValue(QLatin1Char('%') + filter + QLatin1Char('%'));
        q.addBindValue(QLatin1Char('%') + filter + QLatin1Char('%'));
        if (!q.exec()) {
            err() << "Could not read the episodes." << nl;
            return 1;
        }
        int scanned = 0, found = 0, agree = 0, differ = 0, newOnes = 0, missed = 0;
        // (344, review) Per podcast id (two podcasts can share a name)
        QHash<qint64, int> perPodcast;
        QHash<qint64, QString> podcastNames;
        while (q.next()) {
            ++scanned;
            const qint64 id = q.value(0).toLongLong();
            const QString html = q.value(5).toString();
            const QString notes = html.isEmpty() ? q.value(4).toString() : html;
            const QList<ParsedChapter> chapters = ShownotesChapters::parse(notes, q.value(3).toInt());
            const int own = q.value(6).toInt();
            if (chapters.isEmpty()) {
                if (own >= 3) {
                    ++missed;
                }
                continue;
            }
            ++found;
            perPodcast[q.value(7).toLongLong()] += 1;
            podcastNames.insert(q.value(7).toLongLong(), q.value(1).toString());
            QString state;
            if (own > 0) {
                const bool same = sameChapters(chapters, db.chapters(id));
                same ? ++agree : ++differ;
                state = same ? QStringLiteral("agrees with its own %1").arg(own)
                             : QStringLiteral("DIFFERS from its own %1").arg(own);
            } else {
                ++newOnes;
                state = QStringLiteral("new");
            }
            out() << QStringLiteral("[%1] %2 – %3: %4 chapters, %5").arg(id).arg(elide(q.value(1).toString(), 30))
                         .arg(elide(q.value(2).toString(), 50)).arg(chapters.size()).arg(state) << nl;
        }
        out() << nl << scanned << " episodes, " << found << " with show-notes chapters: " << newOnes
              << " without chapters of their own, " << agree << " agree and " << differ
              << " differ from their own; " << missed << " with own chapters the parser found none in" << nl;
        QList<qint64> ids = perPodcast.keys();
        std::sort(ids.begin(), ids.end(), [&perPodcast, &podcastNames](qint64 a, qint64 b) {
            if (perPodcast.value(a) != perPodcast.value(b)) {
                return perPodcast.value(a) > perPodcast.value(b);
            }
            return podcastNames.value(a).localeAwareCompare(podcastNames.value(b)) < 0;
        });
        for (qint64 id : ids) {
            out() << QStringLiteral("  %1  %2").arg(perPodcast.value(id), 5).arg(podcastNames.value(id)) << nl;
        }
        return 0;
    }
    const qint64 id = args.first().toLongLong();
    const EpisodeRow e = db.episode(id);
    if (!e.id) {
        err() << "No episode " << args.first() << nl;
        return 1;
    }
    QSqlQuery q(db.handle());
    q.prepare(QStringLiteral("SELECT description, description_html FROM episodes WHERE id = ?"));
    q.addBindValue(id);
    QString notes;
    if (q.exec() && q.next()) {
        notes = q.value(1).toString().isEmpty() ? q.value(0).toString() : q.value(1).toString();
    }
    QStringList log;
    const QList<ParsedChapter> chapters = ShownotesChapters::parse(notes, e.duration, &log);
    out() << e.podcastTitle << QStringLiteral(" – ") << e.title << " (" << formatDuration(e.duration) << ")" << nl;
    out() << "From the show notes: " << chapters.size() << " chapters" << nl;
    printChapters(chapters, QStringLiteral("  "));
    out() << "  " << log.join(QStringLiteral("; ")) << nl;
    const QList<ParsedChapter> own = db.chapters(id);
    if (!own.isEmpty()) {
        out() << "Own chapters (Podlove/JSON): " << own.size()
              << (sameChapters(chapters, own) ? QStringLiteral(" – the same times") : QStringLiteral(" – different")) << nl;
        printChapters(own, QStringLiteral("  "));
    }
    return 0;
}

// Parses a local feed file without touching the database - for testing
// the parser and the repair of broken XML
// Podcast Index search (key built in, or PODCASTINDEX_KEY / _SECRET in the
// environment for testing)
int cmdSearch(QCoreApplication &app, const QString &term)
{
    PodcastIndex index;
    const QByteArray envKey = qgetenv("PODCASTINDEX_KEY");
    const QByteArray envSecret = qgetenv("PODCASTINDEX_SECRET");
    if (!envKey.isEmpty() && !envSecret.isEmpty()) {
        index.setCredentials(QString::fromUtf8(envKey), QString::fromUtf8(envSecret));
    }
    int exitCode = 0;
    QObject::connect(&index, &PodcastIndex::searchFinished,
                     [&](const QString &, const QList<PodcastSearchResult> &results) {
        for (int i = 0; i < results.size(); ++i) {
            const PodcastSearchResult &r = results.at(i);
            out() << r.title << "  (" << r.author << ", " << r.episodeCount << " episodes, "
                  << r.language << ")" << nl << "    " << r.url << nl;
        }
        out() << results.size() << " results" << nl;
        app.quit();
    });
    QObject::connect(&index, &PodcastIndex::searchFailed, [&](const QString &, const QString &error) {
        err() << "Search failed: " << error << nl;
        exitCode = 2;
        app.quit();
    });
    QTimer::singleShot(0, &index, [&index, term]() { index.search(term); });
    app.exec();
    return exitCode;
}

// Discover (126): fyyd directory and Podcast Index trending (no database)
QString discoverDate(qint64 seconds)
{
    return seconds > 0 ? QDateTime::fromMSecsSinceEpoch(seconds * 1000).toString(QStringLiteral("yyyy-MM-dd"))
                       : QStringLiteral("?");
}

void printFyydPodcasts(const QList<FyydPodcast> &podcasts)
{
    for (int i = 0; i < podcasts.size(); ++i) {
        const FyydPodcast &p = podcasts.at(i);
        out() << "[" << p.id << "] " << p.title << "  (" << (p.language.isEmpty() ? QStringLiteral("?") : p.language)
              << ", " << p.episodeCount << " episodes, last " << discoverDate(p.lastPub) << ")" << nl;
        if (!p.author.isEmpty()) {
            out() << "    by " << p.author << nl;
        }
        out() << "    " << p.url << nl;
    }
    out() << podcasts.size() << " podcasts" << nl;
}

int cmdDiscover(QCoreApplication &app, QStringList args, bool fresh, bool raw, int count)
{
    const QString what = args.isEmpty() ? QString() : args.takeFirst();
    const QString arg = args.isEmpty() ? QString() : args.first();
    Fyyd fyyd;
    PodcastIndex index;
    Podnews podnews;
    const QByteArray envKey = qgetenv("PODCASTINDEX_KEY");
    const QByteArray envSecret = qgetenv("PODCASTINDEX_SECRET");
    if (!envKey.isEmpty() && !envSecret.isEmpty()) {
        index.setCredentials(QString::fromUtf8(envKey), QString::fromUtf8(envSecret));
    }
    if (fresh) {
        fyyd.cache().setMaxAge(0);
        index.cache().setMaxAge(0);
        podnews.cache().setMaxAge(0);
    }
    int exitCode = 0;
    QObject::connect(&fyyd, &Fyyd::received, [&](const QUrl &url, const QByteArray &body, bool fromCache) {
        if (fromCache) {
            err() << "(from the cache: " << url.toString() << ")" << nl;
        }
        if (raw) {
            err() << url.toString() << nl << QString::fromUtf8(body) << nl;
        }
    });
    QObject::connect(&fyyd, &Fyyd::failed, [&](const QString &request, const QString &error) {
        err() << request << " failed: " << error << nl;
        exitCode = 2;
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::categoriesReady, [&](const QList<FyydCategory> &categories) {
        for (int i = 0; i < categories.size(); ++i) {
            const FyydCategory &c = categories.at(i);
            out() << (c.parentId ? "    " : "") << "[" << c.id << "] " << c.name << " / " << c.nameDe
                  << "  (" << c.slug << ")" << nl;
        }
        out() << categories.size() << " categories" << nl;
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::hotReady, [&](const QString &, const QList<FyydPodcast> &podcasts) {
        printFyydPodcasts(podcasts);
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::categoryReady, [&](int, const QList<FyydPodcast> &podcasts, bool more) {
        printFyydPodcasts(podcasts);
        if (more) {
            out() << "(more on the next page)" << nl;
        }
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::similarReady, [&](const QString &, int id, const QList<FyydPodcast> &podcasts) {
        if (id <= 0) {
            out() << "Podcast not known to fyyd" << nl;
        } else {
            out() << "fyyd id " << id << nl;
            printFyydPodcasts(podcasts);
        }
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::podcastCollectionsReady,
                     [&](const QString &, int id, const QList<FyydCollection> &collections) {
        if (id <= 0) {
            out() << "Podcast not known to fyyd" << nl;
        } else {
            out() << "fyyd id " << id << nl;
            for (int i = 0; i < collections.size(); ++i) {
                const FyydCollection &c = collections.at(i);
                out() << "[" << c.id << "] " << c.title << "  (user " << c.userId << ")"
                      << (ForYou::usefulCollection(c.title, c.description) ? "" : "  - not counted (149)") << nl
                      << "    " << c.url << nl;
            }
            out() << collections.size() << " collections" << nl;
        }
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::collectionReady,
                     [&](const FyydCollection &c, const QList<FyydPodcast> &podcasts) {
        out() << "Collection [" << c.id << "] " << c.title << "  (user " << c.userId << ")" << nl;
        if (!c.description.isEmpty()) {
            out() << "    " << c.description.left(200) << nl;
        }
        printFyydPodcasts(podcasts);
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::categoryCurationsReady,
                     [&](int, const QList<FyydCuration> &curations, bool more) {
        for (int i = 0; i < curations.size(); ++i) {
            const FyydCuration &c = curations.at(i);
            out() << "[" << c.id << "] " << c.title << "  (user " << c.userId << ")" << nl
                  << "    " << c.url << nl;
        }
        out() << curations.size() << " curations" << (more ? " (more on the next page)" : "") << nl;
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::curationReady, [&](const FyydCuration &c, const QList<FyydEpisode> &episodes) {
        out() << "Curation [" << c.id << "] " << c.title << "  (user " << c.userId << ")" << nl;
        if (!c.description.isEmpty()) {
            out() << "    " << c.description.left(200) << nl;
        }
        for (int i = 0; i < episodes.size(); ++i) {
            const FyydEpisode &e = episodes.at(i);
            out() << discoverDate(e.published) << "  " << formatDuration(e.duration) << "  " << e.title
                  << "  (podcast " << e.podcastId << ", added " << discoverDate(e.added) << ")" << nl
                  << "    " << e.enclosure << nl;
        }
        out() << episodes.size() << " episodes" << nl;
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::podcastReady, [&](int requested, const FyydPodcast &p) {
        if (p.id <= 0) {
            out() << "Podcast " << requested << " not known to fyyd" << nl;
            exitCode = 2;
        } else {
            printFyydPodcasts(QList<FyydPodcast>() << p);
        }
        app.quit();
    });
    QObject::connect(&fyyd, &Fyyd::lookupReady, [&](const QString &, int id, bool byTitle) {
        if (id > 0) {
            out() << "fyyd id " << id << (byTitle ? "  (found by title and author - fyyd has another address)" : "")
                  << nl;
        } else {
            out() << "Podcast not known to fyyd" << nl;
            exitCode = 2;
        }
        app.quit();
    });
    QObject::connect(&index, &PodcastIndex::trendingFinished,
                     [&](const QString &, const QString &, const QList<PodcastSearchResult> &results) {
        for (int i = 0; i < results.size(); ++i) {
            const PodcastSearchResult &r = results.at(i);
            out() << r.title << "  (" << r.author << ", " << r.language << ", trend " << r.trendScore
                  << ", newest " << discoverDate(r.newestItemTime) << ")" << nl
                  << "    " << r.categories.join(QStringLiteral(", ")) << nl << "    " << r.url << nl;
        }
        out() << results.size() << " podcasts" << nl;
        app.quit();
    });
    // (193) "Neu" in English
    QObject::connect(&podnews, &Podnews::trailersReady, [&](const QList<PodnewsTrailer> &trailers) {
        for (int i = 0; i < trailers.size(); ++i) {
            const PodnewsTrailer &t = trailers.at(i);
            out() << discoverDate(t.published) << "  " << formatDuration(t.duration) << "  " << t.title
                  << "  (" << t.author << (t.genre.isEmpty() ? QString() : QStringLiteral(", ") + t.genre) << ")" << nl
                  << "    feed:    " << t.feedUrl << nl
                  << "    trailer: " << t.audioUrl << nl;
            if (raw) {
                out() << "    " << t.description.left(300) << nl;
            }
        }
        out() << trailers.size() << " shows" << nl;
        app.quit();
    });
    QObject::connect(&podnews, &Podnews::failed, [&](const QString &error) {
        err() << "Podnews failed: " << error << nl;
        exitCode = 2;
        app.quit();
    });
    QObject::connect(&index, &PodcastIndex::byFeedUrlFinished,
                     [&](const QString &feedUrl, const QList<PodcastSearchResult> &results) {
        if (results.isEmpty()) {
            out() << "Not in Podcast Index: " << feedUrl << nl;
            exitCode = 2;
        }
        for (int i = 0; i < results.size(); ++i) {
            const PodcastSearchResult &r = results.at(i);
            out() << r.title << "  (" << r.author << ", " << r.language << ", " << r.episodeCount << " episodes, newest "
                  << discoverDate(r.newestItemTime) << ")" << nl
                  << "    " << r.categories.join(QStringLiteral(", ")) << nl << "    " << r.url << nl;
        }
        app.quit();
    });
    QObject::connect(&index, &PodcastIndex::byFeedUrlFailed, [&](const QString &, const QString &error) {
        err() << "Podcast Index failed: " << error << nl;
        exitCode = 2;
        app.quit();
    });
    QObject::connect(&index, &PodcastIndex::trendingFailed,
                     [&](const QString &, const QString &, const QString &error) {
        err() << "Trending failed: " << error << nl;
        exitCode = 2;
        app.quit();
    });

    // A feed address: loaded first for its title and author, as the app has
    // them in its database (128) - fyyd may list the podcast under another
    // address
    FeedProbe probe;
    std::function<void(const QString &, const QString &)> afterProbe;
    QObject::connect(&probe, &FeedProbe::finished, [&](const FeedProbeResult &r) {
        if (r.ok()) {
            err() << "Feed: " << r.title << " / " << r.author << nl;
            afterProbe(r.title, r.author);
        } else {
            static const char *const names[] = { "ok", "login required", "not a podcast feed", "HTTP error",
                                                 "network error", "timeout", "invalid URL" };
            err() << "Feed not readable (" << names[r.status];
            if (r.httpStatus > 0) {
                err() << ", HTTP " << r.httpStatus;
            }
            if (!r.error.isEmpty()) {
                err() << ", " << r.error;
            }
            err() << ") - by address only" << nl;
            afterProbe(QString(), QString());
        }
    });
    const auto withFeed = [&](std::function<void(const QString &, const QString &)> next) {
        afterProbe = next;
        probe.check(arg);
    };

    // A number = fyyd id, else a feed address
    bool isId = false;
    const int id = arg.toInt(&isId);
    const bool needsArg = what == QLatin1String("category") || what == QLatin1String("similar")
            || what == QLatin1String("collections") || what == QLatin1String("collection")
            || what == QLatin1String("curations") || what == QLatin1String("curation")
            || what == QLatin1String("lookup") || what == QLatin1String("podcast")
            || what == QLatin1String("feedurl");
    if (needsArg && arg.isEmpty()) {
        err() << "discover " << what << ": argument missing" << nl;
        return 1;
    }
    std::function<void()> start;
    if (what == QLatin1String("hot")) {
        start = [&]() { fyyd.hot(arg, count); };
    } else if (what == QLatin1String("categories")) {
        start = [&]() { fyyd.categories(); };
    } else if (what == QLatin1String("category")) {
        const int page = args.size() > 1 ? args.at(1).toInt() : 0;
        start = [&, id, page]() { fyyd.category(id, page, count); };
    } else if (what == QLatin1String("similar")) {
        start = [&, id, isId]() {
            if (isId) {
                fyyd.similar(id, count);
            } else {
                withFeed([&](const QString &title, const QString &author) {
                    fyyd.similarForFeed(arg, count, title, author);
                });
            }
        };
    } else if (what == QLatin1String("collections")) {
        start = [&, id, isId]() {
            if (isId) {
                fyyd.podcastCollections(id, count);
            } else {
                withFeed([&](const QString &title, const QString &author) {
                    fyyd.podcastCollectionsForFeed(arg, count, title, author);
                });
            }
        };
    } else if (what == QLatin1String("collection")) {
        start = [&, id]() { fyyd.collection(id); };
    } else if (what == QLatin1String("curations")) {
        start = [&, id]() { fyyd.categoryCurations(id, 0, count); };
    } else if (what == QLatin1String("curation")) {
        start = [&, id]() { fyyd.curation(id); };
    } else if (what == QLatin1String("podcast")) {
        start = [&, id]() { fyyd.podcast(id); };
    } else if (what == QLatin1String("lookup")) {
        start = [&]() {
            withFeed([&](const QString &title, const QString &author) { fyyd.lookup(arg, title, author); });
        };
    } else if (what == QLatin1String("podnews")) {
        start = [&]() { podnews.trailers(); };
    } else if (what == QLatin1String("feedurl")) {
        start = [&]() { index.byFeedUrl(arg); };
    } else if (what == QLatin1String("trending")) {
        const QString category = args.size() > 1 ? QStringList(args.mid(1)).join(QLatin1Char(' ')) : QString();
        start = [&, category]() { index.trending(arg, category, count); };
    } else {
        err() << "discover: hot, categories, category, similar, collections, collection, curations, curation, "
                 "podcast, lookup, trending, podnews or feedurl" << nl;
        return 1;
    }
    QTimer::singleShot(0, &app, start);
    app.exec();
    return exitCode;
}

// "Für dich" (129) from the database's subscriptions, with the points of
// every suggestion for tuning
int cmdForYou(QCoreApplication &app, Database &db, bool fresh, bool raw, bool subscriptions, int count)
{
    ForYou forYou(&db);
    forYou.setPhoneLanguage(QLocale::system().name());
    forYou.setUseSubscriptions(subscriptions);
    forYou.setMaxItems(count);
    const QByteArray envKey = qgetenv("PODCASTINDEX_KEY");
    const QByteArray envSecret = qgetenv("PODCASTINDEX_SECRET");
    if (!envKey.isEmpty() && !envSecret.isEmpty()) {
        forYou.podcastIndex()->setCredentials(QString::fromUtf8(envKey), QString::fromUtf8(envSecret));
    }
    if (fresh) {
        forYou.fyyd()->cache().setMaxAge(0);
        forYou.podcastIndex()->cache().setMaxAge(0);
    }
    if (raw) {
        QObject::connect(forYou.fyyd(), &Fyyd::received, [&](const QUrl &url, const QByteArray &body, bool) {
            err() << url.toString() << nl << QString::fromUtf8(body) << nl;
        });
    }
    QObject::connect(forYou.fyyd(), &Fyyd::failed, [&](const QString &request, const QString &error) {
        err() << "fyyd " << request << " failed: " << error << nl;
    });
    QObject::connect(forYou.podcastIndex(), &PodcastIndex::trendingFailed,
                     [&](const QString &language, const QString &category, const QString &error) {
        err() << "Trending " << language << " " << category << " failed: " << error << nl;
    });
    QObject::connect(&forYou, &ForYou::finished, [&](const ForYouProfile &profile, const QList<ForYouItem> &items) {
        out() << "Languages:";
        for (int i = 0; i < profile.languages.size(); ++i) {
            out() << " " << profile.languages.at(i) << " "
                  << QString::number(100 * profile.languageShares.value(profile.languages.at(i)), 'f', 0) << " %";
        }
        out() << (profile.phoneLanguage ? "  (phone)" : "") << (profile.languagesChosen ? "  (chosen)" : "") << nl;
        for (int i = 0; i < profile.moreKeywords.size(); ++i) {
            out() << "More of: " << profile.moreKeywords.at(i).join(QStringLiteral(" / ")) << nl;
        }
        for (int i = 0; i < profile.neverKeywords.size(); ++i) {
            out() << "Never:   " << profile.neverKeywords.at(i).join(QStringLiteral(" / ")) << nl;
        }
        out() << nl << "Strongest podcasts:" << nl;
        for (int i = 0; i < profile.podcasts.size() && i < 15; ++i) {
            const ForYouProfile::Podcast &p = profile.podcasts.at(i);
            out() << QString::number(p.weight, 'f', 1).rightJustified(5) << "  " << p.title << "  (" << p.plays
                  << " played, last " << discoverDate(p.lastPlayed) << ")" << nl;
        }
        out() << nl << "Categories (share for the suggestions, from listening alone, interest):" << nl;
        static const char *const levels[] = { "", "more", "less", "never" };
        for (int i = 0; i < profile.categories.size() && i < 15; ++i) {
            const QString c = profile.categories.at(i).first;
            const int level = profile.interests.value(c);
            out() << QString::number(100 * profile.categories.at(i).second, 'f', 0).rightJustified(5) << " %  "
                  << c << "  (" << QString::number(100 * profile.listened.value(c), 'f', 0) << " %"
                  << (level ? QStringLiteral(", ") + QLatin1String(levels[level]) : QString()) << ")" << nl;
        }
        for (int i = 0; i < profile.never.size(); ++i) {
            out() << "never  " << profile.never.at(i) << nl;
        }
        out() << nl << "Suggestions:" << nl;
        for (int i = 0; i < items.size(); ++i) {
            const ForYouItem &item = items.at(i);
            QString reason;
            switch (item.reason) {
            case ForYouItem::ReasonSimilar:
                reason = QStringLiteral("similar to ") + item.reasonPodcast;
                break;
            case ForYouItem::ReasonCollections:
                reason = QStringLiteral("in %1 collections with %2").arg(item.reasonCount).arg(item.reasonPodcast);
                break;
            case ForYouItem::ReasonCategory:
                reason = QStringLiteral("because you listen to ") + item.reasonCategory
                        + (item.reasonCategoryDe.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(item.reasonCategoryDe));
                break;
            case ForYouItem::ReasonTrending:
                reason = QStringLiteral("trending");
                break;
            case ForYouItem::ReasonKeyword:
                reason = QStringLiteral("keyword ") + item.reasonKeyword;
                break;
            }
            out() << QString::number(item.score, 'f', 1).rightJustified(5) << "  " << item.title << "  ("
                  << item.language << ", newest " << discoverDate(item.newest) << ")" << nl
                  << "       " << reason << nl
                  << "       category " << QString::number(item.categoryPoints, 'f', 1)
                  << " | language " << item.languagePoints << " | similar " << item.similarPoints
                  << " | collections " << item.collectionPoints << " | trend " << item.trendPoints
                  << " | keyword " << item.keywordPoints
                  << (item.trending ? " [trending]" : "") << (item.hot ? " [hot]" : "") << nl
                  << "       " << item.categories.join(QStringLiteral(", ")) << nl
                  << "       " << item.url << nl;
        }
        out() << items.size() << " suggestions" << nl;
        app.quit();
    });
    QTimer::singleShot(0, &forYou, [&forYou]() { forYou.start(); });
    app.exec();
    return 0;
}

// Checks an address like the app's "Add podcast" dialog (no database)
int cmdCheck(QCoreApplication &app, const QString &url)
{
    FeedProbe probe;
    int exitCode = 0;
    QObject::connect(&probe, &FeedProbe::finished, [&](const FeedProbeResult &r) {
        static const char *const names[] = { "ok", "login required", "not a podcast feed", "HTTP error",
                                             "network error", "timeout", "invalid URL" };
        out() << "Status:   " << names[r.status];
        if (r.httpStatus > 0) {
            out() << " (HTTP " << r.httpStatus << ")";
        }
        if (!r.error.isEmpty()) {
            out() << " - " << r.error;
        }
        out() << nl << "Feed URL: " << r.url << (r.discovered ? "  (named by the website)" : "") << nl;
        if (r.ok()) {
            out() << "Title:    " << r.title << nl << "Author:   " << r.author << nl
                  << "Cover:    " << r.coverUrl << nl << "Episodes: " << r.episodes << nl
                  << "Language: " << r.language << nl
                  << "Categories: " << r.categories.join(QStringLiteral(", ")) << nl;
            // (148) The address was an episode page of this feed
            if (r.hasShared) {
                out() << "Shared episode: " << r.shared.title << "  (guid " << r.shared.guid << ")" << nl;
            } else if (r.discovered) {
                out() << "Shared episode: none found for this page" << nl;
            }
        }
        exitCode = r.ok() ? 0 : 2;
        app.quit();
    });
    QTimer::singleShot(0, &probe, [&probe, url]() { probe.check(url); });
    app.exec();
    return exitCode;
}

int cmdParseFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        err() << "Cannot read " << path << ": " << file.errorString() << nl;
        return 1;
    }
    QString error;
    const ParsedFeed feed = FeedParser::parse(file.readAll(), &error);
    out() << "Title:     " << feed.title << nl
          << "Cover:     " << feed.coverUrl << nl
          << "Episodes:  " << feed.episodes.size() << nl
          << "Repaired:  " << (feed.repaired ? "yes" : "no") << nl
          << "Error:     " << (error.isEmpty() ? QStringLiteral("none") : error) << nl;
    // podcast:funding (83)
    for (int i = 0; i < feed.funding.size(); ++i) {
        out() << "Funding:   " << feed.funding.at(i).url << "  " << feed.funding.at(i).title << nl;
    }
    for (int i = 0; i < feed.episodes.size(); ++i) {
        const ParsedEpisode &e = feed.episodes.at(i);
        out() << "  " << formatDate(e.published) << "  "
              << formatDuration(e.duration > 0 ? e.duration : -1) << "  "
              << (e.chapters.isEmpty() ? QString() : QStringLiteral("ch:%1  ").arg(e.chapters.size()))
              << (e.episodeNumber > 0 ? QStringLiteral("S%1E%2  ").arg(e.season).arg(e.episodeNumber) : QString())
              << e.title << nl;
        if (!e.description.isEmpty()) {
            out() << "      " << elide(e.description, 90) << nl;
        }
        // (244) podcast:alternateEnclosure
        for (int a = 0; a < e.alternates.size(); ++a) {
            const ParsedAlternate &alt = e.alternates.at(a);
            out() << "      alternate: " << alt.mimeType
                  << (alt.height > 0 ? QStringLiteral(" %1p").arg(alt.height) : QString())
                  << (alt.title.isEmpty() ? QString() : QStringLiteral(" \"%1\"").arg(alt.title))
                  << "  " << alt.url << nl;
        }
    }
    return feed.isEmpty() ? 1 : 0;
}

int cmdAuth(Database &db, const QString &dbPath, qint64 id, const QString &user)
{
    const PodcastRow podcast = db.podcast(id);
    if (!podcast.id) {
        err() << "No podcast with id " << id << nl;
        return 1;
    }
    QJsonObject credentials = loadCredentials(dbPath);
    if (user.isEmpty()) {
        db.setAuthUser(id, QString());
        credentials.remove(podcast.url);
        saveCredentials(dbPath, credentials);
        out() << "Login removed for " << podcast.title << nl;
        return 0;
    }
    const QString password = readPassword(QStringLiteral("Password for %1 at %2: ").arg(user, podcast.title));
    if (password.isEmpty()) {
        err() << "No password entered, nothing changed." << nl;
        return 1;
    }
    db.setAuthUser(id, user);
    credentials.insert(podcast.url, password);
    if (!saveCredentials(dbPath, credentials)) {
        err() << "Cannot write " << credentialsPath(dbPath) << nl;
        return 1;
    }
    out() << "Login set for " << podcast.title << " - run \"update " << id << "\" to test it." << nl;
    return 0;
}

// (296) A copy of the database file next to it before the listening log is changed
bool backupDatabase(Database &db, const QString &dbPath)
{
    db.checkpointForCopy();
    QString target = dbPath + QStringLiteral(".bak");
    if (QFile::exists(target)) {
        target = dbPath + QStringLiteral(".bak-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    }
    if (!QFile::copy(dbPath, target)) {
        err() << "Cannot write the backup " << target << " - nothing changed." << nl;
        return false;
    }
    out() << "Backup: " << target << nl;
    return true;
}

void printListeningSummary(Database &db)
{
    const ListeningSummary s = db.listeningSummary();
    out() << "Listening log: " << s.days << " days, " << QString::number(s.seconds / 3600.0, 'f', 1) << " h listened ("
          << QString::number(s.mediaSeconds / 3600.0, 'f', 1) << " h of episodes), " << s.episodes
          << " episodes, longest streak " << s.longestStreak << " days" << nl;
    for (int i = 0; i < s.top.size(); ++i) {
        out() << "  " << (i + 1) << ". " << s.top.at(i).first << "  "
              << QString::number(s.top.at(i).second / 3600.0, 'f', 1) << " h" << nl;
    }
}

// (314) One day of the listening log, per episode (checking a long day)
int cmdListeningDay(Database &db, const QString &dayArg)
{
    const int day = dayArg.isEmpty() ? QDate::currentDate().toString(QStringLiteral("yyyyMMdd")).toInt()
                                     : dayArg.toInt();
    QSqlQuery q(db.handle());
    q.prepare(QStringLiteral("SELECT l.episode_id, l.podcast_title, COALESCE(e.title, ''), l.seconds, l.media_seconds"
                             " FROM listening_log l LEFT JOIN episodes e ON e.id = l.episode_id"
                             " WHERE l.day = ? ORDER BY l.seconds DESC"));
    q.addBindValue(day);
    if (!q.exec()) {
        err() << "Could not read the listening log." << nl;
        return 1;
    }
    qint64 sum = 0;
    out() << "Listening log of " << day << " (real time / episode time):" << nl;
    while (q.next()) {
        const qint64 secs = q.value(3).toLongLong();
        sum += secs;
        out() << "  " << QString::number(secs / 60).rightJustified(4) << " min / "
              << QString::number(q.value(4).toLongLong() / 60).rightJustified(4) << " min  "
              << q.value(1).toString() << " - " << q.value(2).toString() << " [" << q.value(0).toLongLong() << "]" << nl;
    }
    out() << "Total: " << sum / 3600 << " h " << (sum % 3600) / 60 << " min" << nl;
    return 0;
}

int cmdClearStats(Database &db, const QString &dbPath)
{
    if (!backupDatabase(db, dbPath)) {
        return 1;
    }
    if (!db.replaceListeningLog(QList<ListeningEntry>())) {
        err() << "Could not clear the listening log." << nl;
        return 1;
    }
    out() << "The listening log is empty." << nl;
    return 0;
}

// (296) Made-up listening log from the real podcasts (for screenshots)
int cmdSeedDemoStats(Database &db, const QString &dbPath, const QString &weightsFile, const QString &templateFile,
                     int months, double hours, unsigned seed)
{
    QList<DemoStats::Podcast> podcasts;
    const QHash<qint64, qint64> real = db.listeningByPodcast();
    qint64 realTotal = 0;
    const QList<PodcastRow> rows = db.podcasts();
    for (const PodcastRow &p : rows) {
        if (p.provisional) {
            continue;
        }
        DemoStats::Podcast dp;
        dp.id = p.id;
        dp.title = p.title;
        const QList<EpisodeRow> episodes = db.episodes(p.id, -1, Database::AllEpisodes, true);
        for (const EpisodeRow &e : episodes) {
            DemoStats::Episode de;
            de.id = e.id;
            de.duration = e.duration;
            dp.episodes << de;
        }
        podcasts << dp;
        realTotal += real.value(p.id);
    }
    if (podcasts.isEmpty()) {
        err() << "The database has no subscribed podcasts." << nl;
        return 1;
    }
    // Weights: from the real listening if there is some, else a made-up spread
    DemoStats::defaultWeights(&podcasts, seed);
    if (realTotal > 0) {
        for (DemoStats::Podcast &dp : podcasts) {
            const double share = 100.0 * double(real.value(dp.id)) / double(realTotal);
            if (share > 0) {
                dp.weight = share;
            }
        }
    }
    if (!templateFile.isEmpty()) {
        QSaveFile file(templateFile);
        if (!file.open(QIODevice::WriteOnly) || file.write(DemoStats::weightsTemplate(podcasts).toUtf8()) < 0 || !file.commit()) {
            err() << "Cannot write " << templateFile << nl;
            return 1;
        }
        out() << podcasts.size() << " podcasts written to " << templateFile
              << " - change the numbers, then run seed-demo-stats --weights " << templateFile << nl;
        return 0;
    }
    if (!weightsFile.isEmpty()) {
        QFile file(weightsFile);
        if (!file.open(QIODevice::ReadOnly)) {
            err() << "Cannot read " << weightsFile << nl;
            return 1;
        }
        QStringList unmatched;
        DemoStats::applyWeights(&podcasts, QString::fromUtf8(file.readAll()), &unmatched);
        for (const QString &line : unmatched) {
            err() << "No podcast found for: " << line << nl;
        }
    }
    double perDay = hours;
    if (perDay <= 0) {
        const ListeningSummary s = db.listeningSummary();
        perDay = (s.days >= 5 && s.seconds > 0) ? qBound(0.5, s.seconds / 3600.0 / s.days, 4.0) : 1.5;
    }
    DemoStats::Options options;
    options.today = QDate::currentDate();
    options.months = months;
    options.hoursPerDay = perDay;
    options.seed = seed;
    const QList<DemoStats::Entry> generated = DemoStats::generate(podcasts, options);
    if (generated.isEmpty()) {
        err() << "Nothing generated (all weights 0, or no episodes)." << nl;
        return 1;
    }
    if (!backupDatabase(db, dbPath)) {
        return 1;
    }
    QList<ListeningEntry> entries;
    for (const DemoStats::Entry &g : generated) {
        ListeningEntry e;
        e.day = g.day;
        e.episodeId = g.episodeId;
        e.podcastId = g.podcastId;
        e.podcastTitle = g.podcastTitle;
        e.seconds = g.seconds;
        e.mediaSeconds = g.mediaSeconds;
        entries << e;
    }
    if (!db.replaceListeningLog(entries)) {
        err() << "Could not write the listening log (the backup is untouched)." << nl;
        return 1;
    }
    out() << "Made-up listening log written (" << months << " months, about " << QString::number(perDay, 'f', 1)
          << " h per day, seed " << seed << ")." << nl;
    printListeningSummary(db);
    return 0;
}

int cmdStats(Database &db)
{
    const DatabaseStats s = db.stats();
    qint64 media = 0;
    // Computed before the output (evaluation order of << is not fixed in C++11)
    const qint64 wall = db.listenedSeconds(-1, &media);
    out() << "Podcasts:    " << s.podcasts << nl
          << "Episodes:    " << s.episodes << nl
          << "Played:      " << s.played << nl
          << "Unplayed:    " << s.unplayed << nl
          << "In progress: " << s.inProgress << nl
          // (244) listening log
          << "Listened:    " << formatDuration(int(wall)) << " (episode time "
          << formatDuration(int(media)) << ")" << nl;
    return 0;
}

// Passwords of feeds with login (see cmdAuth)
void setFeedPasswords(FeedUpdater &updater, Database &db, const QString &dbPath)
{
    const QJsonObject credentials = loadCredentials(dbPath);
    const QList<PodcastRow> podcasts = db.podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (!podcasts.at(i).authUser.isEmpty()) {
            updater.setPassword(podcasts.at(i).id, credentials.value(podcasts.at(i).url).toString());
        }
    }
}

int cmdUpdate(QCoreApplication &app, Database &db, const QString &dbPath, const QStringList &ids,
              const QString &subscribeUrl, int parallel)
{
    FeedUpdater updater(&db);
    updater.setMaxParallel(parallel);
    setFeedPasswords(updater, db, dbPath);
    int failed = 0, updated = 0, newTotal = 0, notModified = 0;
    qint64 lastNotModified = -1;
    QObject::connect(&updater, &FeedUpdater::podcastNotModified, [&](qint64 id) {
        ++notModified;
        lastNotModified = id;
    });
    QObject::connect(&updater, &FeedUpdater::podcastUpdated, [&](qint64 id, int newEpisodes) {
        ++updated;
        newTotal += newEpisodes;
        QString note;
        if (newEpisodes > 0) {
            note = QStringLiteral(" (+%1)").arg(newEpisodes);
        } else if (id == lastNotModified) {
            note = QStringLiteral(" (unchanged, HTTP 304)");
        }
        out() << "  ok    " << podcastLabel(db, id) << note << nl;
    });
    QObject::connect(&updater, &FeedUpdater::podcastFailed, [&](qint64 id, const QString &error) {
        ++failed;
        out() << "  FAIL  " << podcastLabel(db, id) << ": " << error << nl;
    });
    QObject::connect(&updater, &FeedUpdater::podcastWarning, [&](qint64 id, const QString &warning) {
        out() << "  WARN  " << podcastLabel(db, id) << ": " << warning << nl;
    });
    QObject::connect(&updater, &FeedUpdater::finished, &app, &QCoreApplication::quit);

    if (!subscribeUrl.isEmpty()) {
        if (updater.subscribe(subscribeUrl) < 0) {
            err() << "Subscribe failed: " << db.lastError() << nl;
            return 1;
        }
    } else if (ids.isEmpty()) {
        updater.updateAll();
    } else {
        for (int i = 0; i < ids.size(); ++i) {
            updater.updatePodcast(ids.at(i).toLongLong());
        }
    }
    if (!updater.isBusy()) {
        out() << "Nothing to update." << nl;
        return 0;
    }

    QElapsedTimer timer;
    timer.start();
    app.exec();
    out() << updated << " updated (" << notModified << " unchanged, HTTP 304), " << failed << " failed, "
          << newTotal << " new episodes in " << timer.elapsed() << " ms" << nl;

    // Listening states from the sync that were waiting for these episodes
    const ApplyResult applied = db.applyPendingActions();
    if (applied.applied > 0) {
        out() << applied.applied << " listening states from the sync applied" << nl;
    }
    return failed > 0 ? 2 : 0;
}

// --- Sync ---

int cmdSyncSetup(Database &db, const QString &dbPath, const QStringList &args)
{
    SyncEngine::Backend backend;
    if (args.size() < 3 || !SyncEngine::backendFromName(args.at(0), &backend)) {
        err() << "Usage: sync-setup nextcloud|gpodder SERVER USER [DEVICE]" << nl
              << "  e.g. sync-setup nextcloud https://cloud.example.com alice" << nl;
        return 1;
    }
    QString server = args.at(1).trimmed();
    while (server.endsWith(QLatin1Char('/'))) {
        server.chop(1);
    }
    if (!server.startsWith(QLatin1String("https://")) && !server.startsWith(QLatin1String("http://"))) {
        server.prepend(QStringLiteral("https://"));
    }
    const QString user = args.at(2);
    const QString device = args.size() > 3 ? args.at(3) : QStringLiteral("sailcast-cli");

    const QString password = readPassword(backend == SyncEngine::Nextcloud
                                          ? QStringLiteral("App password for %1: ").arg(user)
                                          : QStringLiteral("Password for %1: ").arg(user));
    if (password.isEmpty()) {
        err() << "No password entered, nothing changed." << nl;
        return 1;
    }

    // Another account or server: start over (the "since" timestamps and
    // the outbox belong to the old one)
    const bool sameAccount = db.setting(QStringLiteral("sync.backend")) == SyncEngine::backendName(backend)
            && db.setting(QStringLiteral("sync.server")) == server
            && db.setting(QStringLiteral("sync.user")) == user
            && db.setting(QStringLiteral("sync.device")) == device;
    if (!sameAccount) {
        db.resetSyncState();
    }
    db.setSetting(QStringLiteral("sync.backend"), SyncEngine::backendName(backend));
    db.setSetting(QStringLiteral("sync.server"), server);
    db.setSetting(QStringLiteral("sync.user"), user);
    db.setSetting(QStringLiteral("sync.device"), device);

    QJsonObject credentials = loadCredentials(dbPath);
    credentials.insert(QStringLiteral("sync"), password);
    if (!saveCredentials(dbPath, credentials)) {
        err() << "Cannot write " << credentialsPath(dbPath) << nl;
        return 1;
    }
    out() << "Sync account set: " << SyncEngine::backendName(backend) << ", " << server << ", " << user
          << (backend == SyncEngine::GpodderApi ? QStringLiteral(", device ") + device : QString()) << nl
          << (sameAccount ? "Same account as before - sync state kept."
                          : "New account - the next sync is a first sync.") << nl
          << "Run \"sync\" to synchronize." << nl;
    return 0;
}

int cmdSyncStatus(Database &db)
{
    if (!db.isSyncConfigured()) {
        out() << "No sync account (see sync-setup)." << nl;
        return 0;
    }
    const auto formatTime = [](const QString &seconds) -> QString {
        if (seconds.isEmpty()) {
            return QStringLiteral("never");
        }
        return QDateTime::fromMSecsSinceEpoch(seconds.toLongLong() * 1000)
                .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    };
    const SyncCounts counts = db.syncCounts();
    out() << "Backend:              " << db.setting(QStringLiteral("sync.backend")) << nl
          << "Server:               " << db.setting(QStringLiteral("sync.server")) << nl
          << "User:                 " << db.setting(QStringLiteral("sync.user")) << nl
          << "Device:               " << db.setting(QStringLiteral("sync.device")) << nl
          << "Last sync:            " << formatTime(db.setting(QStringLiteral("sync.last_sync"))) << nl
          << "Subscriptions since:  " << db.setting(QStringLiteral("sync.subs_since"), QStringLiteral("-")) << nl
          << "Actions since:        " << db.setting(QStringLiteral("sync.actions_since"), QStringLiteral("-")) << nl
          << "To upload:            " << counts.outboxSubscriptions << " subscription changes, "
          << counts.outboxActions << " episode actions" << nl
          << "Waiting for episodes: " << counts.pendingActions << " received actions" << nl;
    return 0;
}

int cmdSync(QCoreApplication &app, Database &db, const QString &dbPath)
{
    if (!db.isSyncConfigured()) {
        err() << "No sync account - run sync-setup first." << nl;
        return 1;
    }
    FeedUpdater updater(&db);
    setFeedPasswords(updater, db, dbPath);
    SyncEngine engine(&db, &updater);
    engine.setPassword(loadCredentials(dbPath).value(QStringLiteral("sync")).toString());

    int exitCode = 0;
    QObject::connect(&engine, &SyncEngine::progress, [](const QString &step) {
        out() << "  ... " << step << nl;
    });
    QObject::connect(&updater, &FeedUpdater::podcastFailed, [&](qint64 id, const QString &error) {
        out() << "  FAIL  " << podcastLabel(db, id) << ": " << error << nl;
    });
    QObject::connect(&engine, &SyncEngine::finished, [&](const SyncResult &r) {
        out() << (r.firstSync ? "First sync done" : "Sync done") << " in " << r.elapsedMs << " ms" << nl
              << "  Subscriptions: " << r.podcastsAdded << " added here, " << r.podcastsRemoved
              << " removed here, " << r.subscriptionsUploaded << " changes uploaded" << nl;
        if (r.feedsLoaded > 0) {
            out() << "  Feeds loaded:  " << r.feedsLoaded << nl;
        }
        if (r.urlsRewritten > 0) {
            out() << "  Addresses rewritten by the server: " << r.urlsRewritten << nl;
        }
        out() << "  Episodes:      " << r.actionsReceived << " actions received, " << r.applied.applied
              << " applied, " << r.applied.older << " older than the local state, " << r.applied.pending
              << " without matching episode (kept)" << nl
              << "                 " << r.actionsUploaded << " local actions uploaded" << nl;
        app.quit();
    });
    QObject::connect(&engine, &SyncEngine::failed, [&](const QString &error) {
        err() << "Sync failed: " << error << nl;
        exitCode = 2;
        app.quit();
    });

    // Started from the event loop (signals may be emitted right away)
    QTimer::singleShot(0, &engine, [&engine]() { engine.start(); });
    app.exec();
    return exitCode;
}

// --- Local listening state (to test the upload) ---

int cmdPlay(Database &db, qint64 id, const QString &position)
{
    const EpisodeRow e = db.episode(id);
    if (!e.id) {
        err() << "No episode with id " << id << nl;
        return 1;
    }
    bool ok = false;
    int seconds = position.toInt(&ok);
    if (!ok) {
        // Also accepts mm:ss and h:mm:ss
        const QStringList parts = position.split(QLatin1Char(':'));
        seconds = 0;
        ok = !parts.isEmpty() && parts.size() <= 3;
        for (int i = 0; ok && i < parts.size(); ++i) {
            seconds = seconds * 60 + parts.at(i).toInt(&ok);
        }
    }
    if (!ok || seconds < 0) {
        err() << "Invalid position: " << position << " (seconds, mm:ss or h:mm:ss)" << nl;
        return 1;
    }
    if (!db.recordPlayback(id, e.played ? 0 : e.position, seconds, e.duration)) {
        err() << db.lastError() << nl;
        return 1;
    }
    const EpisodeRow after = db.episode(id);
    out() << e.title << ": " << (after.played ? QStringLiteral("played")
                                              : QStringLiteral("at %1").arg(formatDuration(after.position)))
          << (db.isSyncConfigured() ? " (queued for the sync)" : "") << nl;
    return 0;
}

int cmdMark(Database &db, qint64 id, bool played)
{
    const EpisodeRow e = db.episode(id);
    if (!e.id) {
        err() << "No episode with id " << id << nl;
        return 1;
    }
    if (!(played ? db.markPlayed(id) : db.markUnplayed(id))) {
        err() << db.lastError() << nl;
        return 1;
    }
    out() << e.title << ": " << (played ? "played" : "unplayed")
          << (db.isSyncConfigured() ? " (queued for the sync)" : "") << nl;
    return 0;
}


// --- Downloads and archive (stage 3) ---

QString formatSize(qint64 bytes)
{
    if (bytes >= 1024LL * 1024 * 1024) {
        return QString::number(bytes / (1024.0 * 1024 * 1024), 'f', 2) + QStringLiteral(" GB");
    }
    return QString::number(bytes / (1024.0 * 1024), 'f', 1) + QStringLiteral(" MB");
}

QString defaultDownloadDir(const QString &dbPath)
{
    return QFileInfo(dbPath).absolutePath() + QStringLiteral("/downloads");
}

QString defaultArchiveDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + QStringLiteral("/Podcasts");
}

QString downloadDir(Database &db, const QString &dbPath)
{
    return db.setting(QStringLiteral("downloads.dir"), defaultDownloadDir(dbPath));
}

QString archiveDir(Database &db)
{
    return db.setting(QStringLiteral("archive.dir"), defaultArchiveDir());
}

// Clears the progress line on stderr before a normal line is printed
void clearProgressLine()
{
    err() << "\r" << QString(72, QLatin1Char(' ')) << "\r";
    err().flush();
}

// Shows the progress of running downloads on stderr (one updating line)
// and the finished ones on stdout
void reportDownloads(DownloadManager &downloads, Database &db, int *ok, int *failed)
{
    QSharedPointer<QHash<qint64, qint64> > received(new QHash<qint64, qint64>);
    QSharedPointer<QElapsedTimer> timer(new QElapsedTimer);
    timer->start();
    QObject::connect(&downloads, &DownloadManager::progress,
                     [received, timer](qint64 id, qint64 bytes, qint64) {
        received->insert(id, bytes);
        if (timer->elapsed() > 1000) {
            timer->restart();
            qint64 total = 0;
            for (QHash<qint64, qint64>::const_iterator it = received->constBegin(); it != received->constEnd(); ++it) {
                total += it.value();
            }
            err() << "\r  ... " << received->size() << " running, " << formatSize(total) << " loaded   ";
            err().flush();
        }
    });
    QObject::connect(&downloads, &DownloadManager::resumed, [&db](qint64 id, qint64 offset) {
        clearProgressLine();
        out() << "  resuming " << elide(db.episode(id).title, 50) << " at " << formatSize(offset) << nl;
    });
    QObject::connect(&downloads, &DownloadManager::downloaded, [&db, ok, received](qint64 id, const QString &path) {
        // (488) "Keep downloads automatically": noted here, the app keeps it at its next start
        if (db.setting(QStringLiteral("podcast.%1.keepDownloads").arg(db.episode(id).podcastId)) == QLatin1String("1")) {
            QStringList waiting = db.setting(QStringLiteral("restore.rekeep")).split(QLatin1Char(','), QString::SkipEmptyParts);
            if (!waiting.contains(QString::number(id))) {
                waiting.append(QString::number(id));
                db.setSetting(QStringLiteral("restore.rekeep"), waiting.join(QLatin1Char(',')));
            }
        }
        received->remove(id);
        ++*ok;
        clearProgressLine();
        out() << "  ok    " << elide(db.episode(id).title, 60) << "  (" << formatSize(QFileInfo(path).size())
              << ")" << nl;
    });
    QObject::connect(&downloads, &DownloadManager::failed, [&db, failed, received](qint64 id, const QString &error) {
        received->remove(id);
        ++*failed;
        clearProgressLine();
        out() << "  FAIL  " << elide(db.episode(id).title, 60) << ": " << error << nl;
    });
}

int cmdDownload(QCoreApplication &app, Database &db, const QString &dbPath, const QStringList &ids, int parallel)
{
    FeedUpdater updater(&db);
    setFeedPasswords(updater, db, dbPath);
    DownloadManager downloads(&db, &updater);
    downloads.setDownloadDirectory(downloadDir(db, dbPath));
    downloads.setMaxParallel(parallel);
    const QJsonObject credentials = loadCredentials(dbPath);
    const QList<PodcastRow> podcasts = db.podcasts();
    for (int i = 0; i < podcasts.size(); ++i) {
        if (!podcasts.at(i).authUser.isEmpty()) {
            downloads.setPassword(podcasts.at(i).id, credentials.value(podcasts.at(i).url).toString());
        }
    }
    int ok = 0, failed = 0;
    reportDownloads(downloads, db, &ok, &failed);
    QObject::connect(&downloads, &DownloadManager::finished, &app, &QCoreApplication::quit);
    for (int i = 0; i < ids.size(); ++i) {
        downloads.download(ids.at(i).toLongLong());
    }
    if (ids.isEmpty()) {
        err() << "Usage: download EPISODE_ID [...]" << nl;
        return 1;
    }
    QElapsedTimer timer;
    timer.start();
    app.exec();
    out() << ok << " downloaded, " << failed << " failed in " << timer.elapsed() / 1000 << " s ("
          << downloadDir(db, dbPath) << ")" << nl;
    return failed > 0 ? 2 : 0;
}

int cmdDownloads(Database &db)
{
    const QList<EpisodeRow> episodes = db.episodes(-1, -1, Database::Downloaded);
    qint64 total = 0;
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        const qint64 size = QFileInfo(e.downloadPath).size();
        total += size;
        out() << QStringLiteral("%1  %2  %3  %4  %5")
                 .arg(e.id, 6)
                 .arg(formatSize(size), 10)
                 .arg(e.played ? QLatin1Char('P') : QLatin1Char('.'))
                 .arg(elide(e.podcastTitle, 20), -20)
                 .arg(elide(e.title, 50)) << nl
              << "          " << e.downloadPath << nl;
    }
    out() << episodes.size() << " downloaded episodes, " << formatSize(total) << nl;
    return 0;
}

int cmdCleanup(Database &db, const QString &dbPath, const QStringList &args)
{
    const int days = args.isEmpty() ? db.setting(QStringLiteral("cleanup.days"), QStringLiteral("7")).toInt()
                                    : args.first().toInt();
    DownloadManager downloads(&db, nullptr);
    downloads.setDownloadDirectory(downloadDir(db, dbPath));
    const CleanupResult r = downloads.cleanup(days, archiveDir(db));
    out() << r.files << " files deleted (" << formatSize(r.bytes) << "): played more than " << days
          << " days ago, archived podcasts and the archive folder excluded" << nl;
    return 0;
}

int cmdArchive(QCoreApplication &app, Database &db, const QString &dbPath, qint64 podcastId, int parallel)
{
    const PodcastRow podcast = db.podcast(podcastId);
    if (!podcast.id) {
        err() << "No podcast with id " << podcastId << nl;
        return 1;
    }
    FeedUpdater updater(&db);
    setFeedPasswords(updater, db, dbPath);
    DownloadManager downloads(&db, &updater);
    downloads.setDownloadDirectory(downloadDir(db, dbPath));
    downloads.setMaxParallel(parallel);
    const QJsonObject credentials = loadCredentials(dbPath);
    if (!podcast.authUser.isEmpty()) {
        downloads.setPassword(podcast.id, credentials.value(podcast.url).toString());
    }
    Archiver archiver(&db, &updater, &downloads);
    archiver.setArchiveRoot(archiveDir(db));

    int ok = 0, failed = 0, exitCode = 0;
    reportDownloads(downloads, db, &ok, &failed);
    QObject::connect(&updater, &FeedUpdater::podcastFailed, [](qint64, const QString &error) {
        out() << "  Feed not available (" << error << ") - archiving the known episodes" << nl;
    });
    QObject::connect(&archiver, &Archiver::progress, [](const QString &step) {
        clearProgressLine();
        out() << "  ... " << step << nl;
    });
    QObject::connect(&archiver, &Archiver::finished, [&](const ArchiveResult &r) {
        clearProgressLine();
        out() << "Archive of " << podcast.title << ": " << r.folder << nl
              << "  Feed saved:   " << (r.feedSaved ? "yes" : "no") << ", cover: " << (r.coverSaved ? "yes" : "no") << nl
              << "  Episodes:     " << r.episodes << " known, " << r.present << " already there, " << r.moved
              << " moved from the download folder, " << r.downloaded << " downloaded, " << r.failures.size()
              << " failed" << nl;
        for (int i = 0; i < r.failures.size(); ++i) {
            out() << "    " << r.failures.at(i) << nl;
        }
        exitCode = r.failures.isEmpty() ? 0 : 2;
        app.quit();
    });
    QObject::connect(&archiver, &Archiver::failed, [&](const QString &error) {
        err() << "Archive failed: " << error << nl;
        exitCode = 1;
        app.quit();
    });
    QTimer::singleShot(0, &archiver, [&archiver, podcastId]() { archiver.archive(podcastId); });
    app.exec();
    return exitCode;
}

int cmdArchived(Database &db, qint64 podcastId, const QString &value)
{
    const PodcastRow podcast = db.podcast(podcastId);
    if (!podcast.id || (value != QLatin1String("on") && value != QLatin1String("off"))) {
        err() << "Usage: archived PODCAST_ID on|off" << nl;
        return 1;
    }
    const bool on = value == QLatin1String("on");
    db.setArchived(podcastId, on);
    out() << podcast.title << ": " << (on ? "archived - no more updates, downloads are kept"
                                         : "active again - updated with the others") << nl;
    return 0;
}

int cmdImportArchive(Database &db, const QString &folder)
{
    Archiver archiver(&db, nullptr, nullptr);
    archiver.setArchiveRoot(archiveDir(db));
    const ArchiveImportResult r = archiver.importFolder(folder);
    if (!r.ok) {
        err() << "Import failed: " << r.error << nl;
        return 1;
    }
    out() << podcastLabel(db, r.podcastId) << (r.podcastAdded ? " (added)" : " (already subscribed)") << nl
          << "  " << r.episodesAdded << " episodes added, " << r.filesFound << " files linked, "
          << r.statesTaken << " newer listening states taken over" << nl;
    return 0;
}

int cmdSources(Database &db, qint64 episodeId)
{
    const QList<PlaybackSource> sources = Archiver::playbackSources(&db, episodeId);
    if (sources.isEmpty()) {
        err() << "No episode with id " << episodeId << " or no source" << nl;
        return 1;
    }
    for (int i = 0; i < sources.size(); ++i) {
        const PlaybackSource &s = sources.at(i);
        const char *kind = s.kind == PlaybackSource::LocalFile ? "local file "
                         : s.kind == PlaybackSource::Original ? "original   " : "cloud      ";
        out() << "  " << (i + 1) << ". " << kind << "  " << s.url.toString() << nl;
    }
    return 0;
}

int cmdLoadChapters(QCoreApplication &app, Database &db, const QStringList &args)
{
    const QList<qint64> ids = db.episodesMissingChapters(args.isEmpty() ? -1 : args.first().toLongLong());
    if (ids.isEmpty()) {
        out() << "No episodes with a podcast:chapters file missing its chapters." << nl;
        return 0;
    }
    ChaptersLoader loader(&db);
    int ok = 0, failed = 0;
    QObject::connect(&loader, &ChaptersLoader::loaded, [&](qint64 id, int count) {
        ++ok;
        out() << "  ok    " << elide(db.episode(id).title, 60) << ": " << count << " chapters" << nl;
    });
    QObject::connect(&loader, &ChaptersLoader::failed, [&](qint64 id, const QString &error) {
        ++failed;
        out() << "  FAIL  " << elide(db.episode(id).title, 60) << ": " << error << nl;
    });
    QObject::connect(&loader, &ChaptersLoader::finished, &app, &QCoreApplication::quit);
    loader.load(ids);
    app.exec();
    out() << ok << " loaded, " << failed << " failed" << nl;
    return 0;
}

int cmdQueue(Database &db, const QStringList &args)
{
    const QString sub = args.isEmpty() ? QStringLiteral("list") : args.first();
    if (sub == QLatin1String("add") || sub == QLatin1String("next")) {
        for (int i = 1; i < args.size(); ++i) {
            const EpisodeRow e = db.episode(args.at(i).toLongLong());
            if (!e.id) {
                err() << "No episode with id " << args.at(i) << nl;
                return 1;
            }
            db.queueAdd(e.id, sub == QLatin1String("next"));
            out() << (sub == QLatin1String("next") ? "next: " : "added: ") << e.title << nl;
        }
        return 0;
    }
    if (sub == QLatin1String("remove") && args.size() > 1) {
        db.queueRemove(args.at(1).toLongLong());
        return 0;
    }
    if (sub == QLatin1String("move") && args.size() > 2) {
        db.queueMove(args.at(1).toLongLong(), args.at(2).toInt() - 1);
        return 0;
    }
    if (sub == QLatin1String("clear")) {
        db.queueClear();
        out() << "Playlist cleared" << nl;
        return 0;
    }
    if (sub != QLatin1String("list")) {
        err() << "Usage: queue [list] | add ID... | next ID... | remove ID | move ID POSITION | clear" << nl;
        return 1;
    }
    const QList<EpisodeRow> episodes = db.episodes(-1, -1, Database::Queue);
    for (int i = 0; i < episodes.size(); ++i) {
        const EpisodeRow &e = episodes.at(i);
        out() << QStringLiteral("%1. %2  %3  %4").arg(i + 1, 3).arg(e.id, 6)
                 .arg(elide(e.podcastTitle, 20), -20).arg(elide(e.title, 60)) << nl;
    }
    out() << episodes.size() << " episodes in the playlist" << nl;
    return 0;
}

int cmdSettings(Database &db, const QString &dbPath, const QStringList &args)
{
    static const char *const keys[][2] = {
        { "downloads.dir", "folder for normal downloads" },
        { "archive.dir", "archive root folder" },
        { "archive.url", "cloud archive base URL, e.g. http://127.0.0.1:8080/ (rclone serve http)" },
        { "cleanup.days", "cleanup: delete downloads played more than N days ago (default 7)" },
    };
    if (args.size() >= 2) {
        bool known = false;
        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
            known = known || args.at(0) == QLatin1String(keys[i][0]);
        }
        if (!known) {
            err() << "Unknown setting " << args.at(0) << " (see \"settings\")" << nl;
            return 1;
        }
        db.setSetting(args.at(0), args.mid(1).join(QLatin1Char(' ')));
        out() << args.at(0) << " = " << db.setting(args.at(0)) << nl;
        return 0;
    }
    const QString defaults[] = { defaultDownloadDir(dbPath), defaultArchiveDir(), QString(), QStringLiteral("7") };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        const QString key = QLatin1String(keys[i][0]);
        const QString value = db.setting(key);
        out() << QStringLiteral("%1  %2").arg(key, -14)
                 .arg(value.isEmpty() ? (defaults[i].isEmpty() ? QStringLiteral("(not set)")
                                                               : defaults[i] + QStringLiteral("  (default)"))
                                      : value) << nl
              << "                " << keys[i][1] << nl;
    }
    return 0;
}
} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("sailcast-cli"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.8.2"));

    const QString defaultDb = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + QStringLiteral("/sailcast-cli/sailcast.db");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(
            "Tests the Sailcast core on the desktop.\n\n"
            "Commands:\n"
            "  import-opml FILE       add the feeds of an OPML file\n"
            "  import-gpodder FILE    import a gpodder-sailfish database (file \"Database\")\n"
            "  export-opml FILE       write all subscriptions to an OPML file\n"
            "  export-html FILE       write all subscriptions as one web page\n"
            "  subscribe URL          add a feed and load it\n"
            "  remove ID              remove a podcast and its episodes\n"
            "  update [ID ...]        update all (or the given) podcasts\n"
            "  list                   podcasts with unplayed/all and new counts\n"
            "  episodes [ID]          episodes of one podcast or of all (newest first)\n"
            "  chapters EPISODE_ID    chapters of an episode\n"
            "  parse-file FILE        parse a local feed file (no database)\n"
            "  check URL              check an address before subscribing (no database)\n"
            "  search TERM            search podcasts in the Podcast Index (no database)\n"
            "\nDiscover (no database; answers cached for 24 h, --fresh asks again):\n"
            "  discover hot [LANG]    most active podcasts of the last days (fyyd)\n"
            "  discover categories    fyyd's categories (English / German)\n"
            "  discover category ID [PAGE]  podcasts of a fyyd category\n"
            "  discover similar URL|ID      similar podcasts (fyyd, by feed address or fyyd id)\n"
            "  discover collections URL|ID  fyyd collections that contain the podcast\n"
            "  discover collection ID       podcasts of a fyyd collection\n"
            "  discover curations CATEGORY_ID  public curations of a category\n"
            "  discover curation ID         episodes of a curation\n"
            "  discover podcast ID          one podcast by its fyyd id (149)\n"
            "  discover lookup URL          fyyd id of a feed\n"
            "  discover trending [LANG] [CATEGORY]  trending podcasts (Podcast Index)\n"
            "  discover podnews       new shows with trailers (Podnews \"New Podcasts\", 193)\n"
            "  discover feedurl URL   one podcast by its feed address (Podcast Index, 193)\n"
            "  discover foryou        \"Für dich\" from the database's subscriptions, with points\n"
            "                         (--no-subs: without similar podcasts and collections)\n"
            "  discover foryou language de,en|auto  languages for the suggestions\n"
            "  discover foryou keyword more|never add WORD [FORM ...]\n"
            "                         keyword (translated if known, or the given forms)\n"
            "  discover foryou keyword more|never remove WORD\n"
            "  discover foryou interest CATEGORY more|normal|less|never\n"
            "                         \"Meine Interessen\": level of a category (Apple name,\n"
            "                         e.g. History, \"Leisure/Automotive\")\n"
            "  auth ID USER           set the login of a feed (asks for the password)\n"
            "  auth ID                remove the login of a feed\n"
            "  stats                  totals\n"
            "  seed-demo-stats        replace the listening log by a made-up one from the real\n"
            "                         podcasts (for screenshots; copy of the file as .bak first)\n"
            "                         --template FILE: write the podcasts with their weights\n"
            "                         --weights FILE: use the weights of that file\n"
            "                         --months N (12)  --hours H (per day, default 1.5 or from the\n"
            "                         real log)  --seed N (1)\n"
            "  clear-stats            empty the listening log (copy as .bak first)\n"
            "  listening-day [YYYYMMDD] the listening log of one day per episode (default today)\n"
            "  merge-duplicates       merge subscriptions whose addresses differ only in case\n"
            "\nSync:\n"
            "  sync-setup nextcloud|gpodder SERVER USER [DEVICE]\n"
            "                         set the sync account (asks for the password)\n"
            "  sync                   synchronize subscriptions and listening state\n"
            "  sync-status            account, last sync, waiting changes\n"
            "  play EPISODE_ID POS    set the playback position (seconds, mm:ss, h:mm:ss)\n"
            "  mark-played EPISODE_ID\n"
            "  mark-unplayed EPISODE_ID\n"
            "\nDownloads and archive:\n"
            "  download EPISODE_ID [...]  download episodes (resumes interrupted ones)\n"
            "  downloads              downloaded episodes with path and size\n"
            "  cleanup [DAYS]         delete downloads played more than DAYS days ago\n"
            "  archive PODCAST_ID     all episodes + feed.xml + cover + episodes.json\n"
            "  archived PODCAST_ID on|off  archived state (no more feed updates)\n"
            "  import-archive FOLDER  import an archive folder (episodes.json)\n"
            "  sources EPISODE_ID     playback sources in the order they are tried\n"
            "  load-chapters [PODCAST_ID]  load podcast:chapters (JSON) files\n"
            "  shownotes-chapters EPISODE_ID | file PATH [SECONDS] | all [TEXT]\n"
            "                         chapters from the time stamps in the show notes (nothing\n"
            "                         stored); \"all\": every episode, compared with its own\n"
            "  queue [list|add ID...|next ID...|remove ID|move ID POS|clear]  playlist\n"
            "  settings               show the settings\n"
            "  set KEY VALUE          change a setting"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption dbOption(QStringList() << QStringLiteral("d") << QStringLiteral("db"),
                                QStringLiteral("Database file (default: %1).").arg(defaultDb),
                                QStringLiteral("file"), defaultDb);
    QCommandLineOption limitOption(QStringList() << QStringLiteral("n") << QStringLiteral("limit"),
                                   QStringLiteral("Number of episodes to show (default 30, -1 = all)."),
                                   QStringLiteral("count"), QStringLiteral("30"));
    QCommandLineOption unplayedOption(QStringList() << QStringLiteral("u") << QStringLiteral("unplayed"),
                                      QStringLiteral("Only unplayed episodes."));
    QCommandLineOption inProgressOption(QStringList() << QStringLiteral("i") << QStringLiteral("in-progress"),
                                        QStringLiteral("Only episodes in progress (most recently played first)."));
    QCommandLineOption downloadedOption(QStringList() << QStringLiteral("D") << QStringLiteral("downloaded"),
                                        QStringLiteral("Only downloaded episodes."));
    QCommandLineOption parallelOption(QStringList() << QStringLiteral("p") << QStringLiteral("parallel"),
                                      QStringLiteral("Feeds fetched at the same time (default 4)."),
                                      QStringLiteral("count"), QStringLiteral("4"));
    QCommandLineOption freshOption(QStringLiteral("fresh"),
                                   QStringLiteral("discover: ignore cached answers."));
    QCommandLineOption noSubscriptionsOption(QStringLiteral("no-subs"),
                                             QStringLiteral("foryou: without fyyd's similar podcasts and collections "
                                                            "of the strongest subscriptions (as the app's setting off)."));
    QCommandLineOption rawOption(QStringLiteral("raw"),
                                 QStringLiteral("discover: print the raw answers (stderr)."));
    QCommandLineOption weightsOption(QStringLiteral("weights"),
                                     QStringLiteral("seed-demo-stats: file with \"Podcast = weight\" lines."),
                                     QStringLiteral("file"));
    QCommandLineOption templateOption(QStringLiteral("template"),
                                      QStringLiteral("seed-demo-stats: write the weights file to edit."),
                                      QStringLiteral("file"));
    QCommandLineOption monthsOption(QStringLiteral("months"),
                                    QStringLiteral("seed-demo-stats: length of the made-up log (default 12)."),
                                    QStringLiteral("count"), QStringLiteral("12"));
    QCommandLineOption hoursOption(QStringLiteral("hours"),
                                   QStringLiteral("seed-demo-stats: hours per day with listening."),
                                   QStringLiteral("hours"), QStringLiteral("0"));
    QCommandLineOption seedOption(QStringLiteral("seed"),
                                  QStringLiteral("seed-demo-stats: the same seed gives the same log (default 1)."),
                                  QStringLiteral("number"), QStringLiteral("1"));
    parser.addOption(weightsOption);
    parser.addOption(templateOption);
    parser.addOption(monthsOption);
    parser.addOption(hoursOption);
    parser.addOption(seedOption);
    parser.addOption(dbOption);
    parser.addOption(limitOption);
    parser.addOption(freshOption);
    parser.addOption(rawOption);
    parser.addOption(noSubscriptionsOption);
    parser.addOption(unplayedOption);
    parser.addOption(inProgressOption);
    parser.addOption(downloadedOption);
    parser.addOption(parallelOption);
    parser.addPositionalArgument(QStringLiteral("command"), QStringLiteral("See the list above."));
    parser.process(app);

    QStringList args = parser.positionalArguments();
    if (args.isEmpty()) {
        parser.showHelp(1);
    }
    const QString command = args.takeFirst();

    // Works without a database
    const bool forYou = command == QLatin1String("discover") && !args.isEmpty()
            && args.first() == QLatin1String("foryou");
    if (command == QLatin1String("discover") && !forYou) {
        // -n: number of results (default 30 here, -1 = 50)
        int count = parser.value(limitOption).toInt();
        if (count <= 0) {
            count = 50;
        }
        return cmdDiscover(app, args, parser.isSet(freshOption), parser.isSet(rawOption), count);
    }
    if (command == QLatin1String("search")) {
        if (args.isEmpty()) {
            err() << command << ": TERM missing" << nl;
            return 1;
        }
        return cmdSearch(app, args.join(QLatin1Char(' ')));
    }
    if (command == QLatin1String("check")) {
        if (args.isEmpty()) {
            err() << command << ": URL missing" << nl;
            return 1;
        }
        return cmdCheck(app, args.first());
    }
    if (command == QLatin1String("parse-file")) {
        if (args.isEmpty()) {
            err() << command << ": FILE missing" << nl;
            return 1;
        }
        return cmdParseFile(args.first());
    }

    const QString dbPath = parser.value(dbOption);
    QDir().mkpath(QFileInfo(dbPath).absolutePath());
    Database db;
    if (!db.open(dbPath)) {
        err() << "Cannot open " << dbPath << ": " << db.lastError() << nl;
        return 1;
    }
    {   // (478) Folders with audiobooks of the user: never written to, as in the app
        QStringList folders;
        const QList<Database::LocalPodcast> books = db.localBooks();
        for (const Database::LocalPodcast &book : books) {
            folders << book.path;
        }
        LocalFolders::setRoots(folders);
    }

    const auto needArg = [&](const QString &what) -> bool {
        if (args.isEmpty()) {
            err() << command << ": " << what << " missing" << nl;
            return false;
        }
        return true;
    };

    if (forYou) {
        int count = parser.value(limitOption).toInt();
        if (count <= 0) {
            count = 50;
        }
        // Default 15 suggestions as in the app (-n 30 is the general default)
        if (!parser.isSet(limitOption)) {
            count = 15;
        }
        args.removeFirst();     // "foryou"
        // discover foryou language de,en|auto (135)
        if (!args.isEmpty() && args.first() == QLatin1String("language")) {
            ForYou forYou(&db);
            const QString value = args.size() > 1 ? args.at(1) : QString();
            forYou.setLanguages(value == QLatin1String("auto") ? QStringList() : value.split(QLatin1Char(',')));
            out() << "Languages: " << (forYou.chosenLanguages().isEmpty() ? QStringLiteral("from the subscriptions")
                                                                          : forYou.chosenLanguages().join(QLatin1Char(',')))
                  << nl;
            return 0;
        }
        // discover foryou keyword more|never add WORD [FORM ...] / remove WORD (135)
        if (!args.isEmpty() && args.first() == QLatin1String("keyword")) {
            if (args.size() < 4 || (args.at(1) != QLatin1String("more") && args.at(1) != QLatin1String("never"))
                    || (args.at(2) != QLatin1String("add") && args.at(2) != QLatin1String("remove"))) {
                err() << "discover foryou keyword more|never add WORD [FORM ...]" << nl
                      << "discover foryou keyword more|never remove WORD" << nl;
                return 1;
            }
            ForYou forYou(&db);
            const ForYou::Interest kind = args.at(1) == QLatin1String("never") ? ForYou::Never : ForYou::More;
            if (args.at(2) == QLatin1String("remove")) {
                forYou.removeKeyword(kind, args.at(3));
                out() << "Removed: " << args.at(3) << nl;
            } else {
                const QStringList forms = forYou.addKeyword(kind, args.at(3), args.mid(4));
                out() << (kind == ForYou::Never ? "Never: " : "More of: ") << forms.join(QStringLiteral(" / "));
                if (forms.size() == 1) {
                    out() << "  (no translation known - if the English word differs, add it: keyword "
                          << args.at(1) << " add " << args.at(3) << " WORD)";
                }
                out() << nl;
            }
            return 0;
        }
        // discover foryou interest CATEGORY more|normal|less|never (133)
        if (!args.isEmpty() && args.first() == QLatin1String("interest")) {
            if (args.size() < 3) {
                err() << "discover foryou interest CATEGORY more|normal|less|never" << nl;
                return 1;
            }
            const QString level = args.last();
            const QString category = QStringList(args.mid(1, args.size() - 2)).join(QLatin1Char(' '));
            ForYou forYou(&db);
            if (level == QLatin1String("more")) {
                forYou.setInterest(category, ForYou::More);
            } else if (level == QLatin1String("less")) {
                forYou.setInterest(category, ForYou::Less);
            } else if (level == QLatin1String("never")) {
                forYou.setInterest(category, ForYou::Never);
            } else if (level == QLatin1String("normal")) {
                forYou.setInterest(category, ForYou::Normal);
            } else {
                err() << "Level: more, normal, less or never" << nl;
                return 1;
            }
            out() << category << ": " << level << nl;
            return 0;
        }
        return cmdForYou(app, db, parser.isSet(freshOption), parser.isSet(rawOption),
                         !parser.isSet(noSubscriptionsOption), count);
    }
    if (command == QLatin1String("import-opml")) {
        return needArg(QStringLiteral("FILE")) ? cmdImportOpml(db, args.first()) : 1;
    }
    if (command == QLatin1String("export-opml")) {
        return needArg(QStringLiteral("FILE")) ? cmdExportOpml(db, args.first()) : 1;
    }
    if (command == QLatin1String("seed-demo-stats")) {
        return cmdSeedDemoStats(db, dbPath, parser.value(weightsOption), parser.value(templateOption),
                                qBound(1, parser.value(monthsOption).toInt(), 36),
                                parser.value(hoursOption).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(),
                                parser.value(seedOption).toUInt());
    }
    if (command == QLatin1String("clear-stats")) {
        return cmdClearStats(db, dbPath);
    }
    if (command == QLatin1String("listening-day")) {
        return cmdListeningDay(db, args.isEmpty() ? QString() : args.first());
    }
    if (command == QLatin1String("export-html")) {
        return needArg(QStringLiteral("FILE")) ? cmdExportHtml(db, args.first()) : 1;
    }
    if (command == QLatin1String("import-gpodder")) {
        return needArg(QStringLiteral("FILE")) ? cmdImportGpodder(db, args.first()) : 1;
    }
    if (command == QLatin1String("subscribe")) {
        return needArg(QStringLiteral("URL"))
                ? cmdUpdate(app, db, dbPath, QStringList(), args.first(), parser.value(parallelOption).toInt()) : 1;
    }
    if (command == QLatin1String("remove")) {
        if (!needArg(QStringLiteral("ID"))) {
            return 1;
        }
        const QString title = podcastLabel(db, args.first().toLongLong());
        if (!db.removePodcast(args.first().toLongLong())) {
            err() << "No podcast with id " << args.first() << nl;
            return 1;
        }
        out() << "Removed " << title << nl;
        return 0;
    }
    if (command == QLatin1String("update")) {
        return cmdUpdate(app, db, dbPath, args, QString(), parser.value(parallelOption).toInt());
    }
    if (command == QLatin1String("list")) {
        return cmdList(db);
    }
    if (command == QLatin1String("episodes")) {
        const qint64 id = args.isEmpty() ? -1 : args.first().toLongLong();
        Database::EpisodeFilter filter = Database::AllEpisodes;
        if (parser.isSet(inProgressOption)) {
            filter = Database::InProgress;
        } else if (parser.isSet(downloadedOption)) {
            filter = Database::Downloaded;
        } else if (parser.isSet(unplayedOption)) {
            filter = Database::Unplayed;
        }
        return cmdEpisodes(db, id, parser.value(limitOption).toInt(), filter);
    }
    if (command == QLatin1String("shownotes-chapters")) {
        return cmdShownotesChapters(db, args);
    }
    if (command == QLatin1String("chapters")) {
        return needArg(QStringLiteral("EPISODE_ID")) ? cmdChapters(db, args.first().toLongLong()) : 1;
    }
    if (command == QLatin1String("auth")) {
        if (!needArg(QStringLiteral("ID"))) {
            return 1;
        }
        return cmdAuth(db, dbPath, args.first().toLongLong(), args.size() > 1 ? args.at(1) : QString());
    }
    if (command == QLatin1String("sync-setup")) {
        return cmdSyncSetup(db, dbPath, args);
    }
    if (command == QLatin1String("sync")) {
        return cmdSync(app, db, dbPath);
    }
    if (command == QLatin1String("sync-status")) {
        return cmdSyncStatus(db);
    }
    if (command == QLatin1String("play")) {
        if (args.size() < 2) {
            err() << "Usage: play EPISODE_ID POSITION" << nl;
            return 1;
        }
        return cmdPlay(db, args.at(0).toLongLong(), args.at(1));
    }
    if (command == QLatin1String("mark-played") || command == QLatin1String("mark-unplayed")) {
        return needArg(QStringLiteral("EPISODE_ID"))
                ? cmdMark(db, args.first().toLongLong(), command == QLatin1String("mark-played")) : 1;
    }
    if (command == QLatin1String("download")) {
        // Downloads default to 2 at a time, feeds to 4
        const int parallel = parser.isSet(parallelOption) ? parser.value(parallelOption).toInt() : 2;
        return cmdDownload(app, db, dbPath, args, parallel);
    }
    if (command == QLatin1String("downloads")) {
        return cmdDownloads(db);
    }
    if (command == QLatin1String("cleanup")) {
        return cmdCleanup(db, dbPath, args);
    }
    if (command == QLatin1String("archive")) {
        const int parallel = parser.isSet(parallelOption) ? parser.value(parallelOption).toInt() : 2;
        return needArg(QStringLiteral("PODCAST_ID")) ? cmdArchive(app, db, dbPath, args.first().toLongLong(), parallel) : 1;
    }
    if (command == QLatin1String("archived")) {
        if (args.size() < 2) {
            err() << "Usage: archived PODCAST_ID on|off" << nl;
            return 1;
        }
        return cmdArchived(db, args.at(0).toLongLong(), args.at(1));
    }
    if (command == QLatin1String("import-archive")) {
        return needArg(QStringLiteral("FOLDER")) ? cmdImportArchive(db, args.first()) : 1;
    }
    if (command == QLatin1String("sources")) {
        return needArg(QStringLiteral("EPISODE_ID")) ? cmdSources(db, args.first().toLongLong()) : 1;
    }
    if (command == QLatin1String("load-chapters")) {
        return cmdLoadChapters(app, db, args);
    }
    if (command == QLatin1String("queue")) {
        return cmdQueue(db, args);
    }
    if (command == QLatin1String("settings") || command == QLatin1String("set")) {
        return cmdSettings(db, dbPath, command == QLatin1String("set") ? args : QStringList());
    }
    if (command == QLatin1String("stats")) {
        return cmdStats(db);
    }
    // (248) As the app does once after its start (redirects are merged by
    // the app during feed updates)
    if (command == QLatin1String("merge-duplicates")) {
        const QList<QPair<qint64, qint64>> pairs = db.caseDuplicates();
        if (pairs.isEmpty()) {
            out() << "No duplicate subscriptions" << nl;
            return 0;
        }
        for (int i = 0; i < pairs.size(); ++i) {
            const PodcastRow from = db.podcast(pairs.at(i).first);
            const PodcastRow into = db.podcast(pairs.at(i).second);
            out() << "Merging " << from.url << " into " << into.url << " (" << into.title << ") ... ";
            out() << (db.mergePodcasts(from.id, into.id) ? "done" : "failed: " + db.lastError()) << nl;
        }
        return 0;
    }

    err() << "Unknown command: " << command << " (see --help)" << nl;
    return 1;
}
