// SPDX-License-Identifier: GPL-3.0-or-later
#include "localscan.h"

#include "audiofolder.h"
#include "audiotags.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRunnable>

#include <algorithm>

namespace {

const int MaxDepth = 6;             // "Book/CD 1/…" is enough
const int MaxFiles = 5000;          // of one book

QString mimeOf(const QString &name)
{
    const QString suffix = QFileInfo(name).suffix().toLower();
    if (suffix == QLatin1String("mp3")) return QStringLiteral("audio/mpeg");
    if (suffix == QLatin1String("m4a") || suffix == QLatin1String("m4b") || suffix == QLatin1String("mp4")) return QStringLiteral("audio/mp4");
    if (suffix == QLatin1String("ogg") || suffix == QLatin1String("oga")) return QStringLiteral("audio/ogg");
    if (suffix == QLatin1String("opus")) return QStringLiteral("audio/opus");
    if (suffix == QLatin1String("flac")) return QStringLiteral("audio/flac");
    return QStringLiteral("audio/") + suffix;
}

bool stopped(const QAtomicInt *stop)
{
    return stop && stop->loadAcquire() != 0;
}

// Subfolders that are not hidden and not links (a link could lead anywhere, even in a circle)
QStringList subfolders(const QString &folder)
{
    QStringList list = QDir(folder).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Unsorted);
    std::sort(list.begin(), list.end(), AudioFolder::nameLess);
    return list;
}

bool hasAudio(const QString &folder, int depth)
{
    if (!AudioFolder::audioFiles(folder).isEmpty()) {
        return true;
    }
    if (depth < MaxDepth) {
        const QStringList folders = subfolders(folder);
        for (const QString &name : folders) {
            if (hasAudio(folder + QLatin1Char('/') + name, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

// The files of one folder in their order, then those of its subfolders
// (478) "2024-05-03T10:00:00", "2024-05-03", "2024-05" or "2024": a year alone says less than the date of
// the file when that is of the same year. 0 = nothing that can be used
qint64 dateOf(const QString &text, const QDateTime &fileDate)
{
    const QString clean = text.trimmed();
    const int year = clean.left(4).toInt();
    if (year < 1970 || year > 2100) {
        return 0;
    }
    QDate day = QDate::fromString(clean.left(10), QStringLiteral("yyyy-MM-dd"));
    if (!day.isValid()) {
        day = QDate::fromString(clean.left(7), QStringLiteral("yyyy-MM"));
    }
    if (!day.isValid()) {
        if (fileDate.date().year() == year) {
            return 0;
        }
        day = QDate(year, 1, 1);
    }
    const QTime time = QTime::fromString(clean.mid(11, 8), QStringLiteral("HH:mm:ss"));
    return QDateTime(day, time.isValid() ? time : QTime(12, 0)).toMSecsSinceEpoch() / 1000;
}

// false: stopped, or the folder went away while it was read
bool addFolder(const QString &folder, const QString &prefix, int depth, bool directOnly,
               const QHash<QString, LocalKnown> &known, LocalBook *book, const QAtomicInt *stop)
{
    const QStringList all = AudioFolder::audioFiles(folder);
    QList<AudioTags> tags;
    QList<LocalFile> read;
    for (const QString &name : all) {
        if (stopped(stop)) {
            return false;
        }
        if (book->files.size() + read.size() >= MaxFiles) {
            break;
        }
        const QFileInfo info(folder + QLatin1Char('/') + name);
        if (!info.isFile()) {
            return false;       // it was in the list just now: the card went out
        }
        LocalFile file;
        file.rel = prefix + name;
        file.size = info.size();
        file.mtime = info.lastModified().toTime_t();
        file.mimeType = mimeOf(name);
        AudioTags tag;
        const QHash<QString, LocalKnown>::const_iterator it = known.constFind(book->folder + QLatin1Char('/') + file.rel);
        if (it != known.constEnd() && it->size == file.size && it->mtime == file.mtime) {
            tag.readable = true;
            tag.title = it->title;
            tag.durationMs = it->durationMs;
            tag.disc = it->disc;
            tag.track = it->track;
            file.date = it->date;
        } else {
            tag = AudioTags::read(info.absoluteFilePath(), false);
            file.fresh = tag.readable;
            file.date = dateOf(tag.date, info.lastModified());
            for (const AudioChapter &c : tag.chapters) {
                ParsedChapter chapter;
                chapter.startMs = c.startMs;
                chapter.title = c.title;
                file.chapters.append(chapter);
            }
        }
        file.title = tag.title.trimmed();
        file.durationMs = tag.durationMs;
        file.disc = tag.disc;
        file.track = tag.track;
        tags.append(tag);
        read.append(file);
    }
    const QStringList names = all.mid(0, read.size());
    const QList<AudioFolder::Item> order = AudioFolder::ordered(folder, names, tags);
    for (const AudioFolder::Item &item : order) {
        const int at = names.indexOf(item.file);
        if (at < 0 || at >= read.size()) {
            continue;
        }
        LocalFile file = read.at(at);
        if (file.title.isEmpty()) {
            file.title = item.title.isEmpty() ? QFileInfo(item.file).completeBaseName() : item.title;
        }
        book->files.append(file);
    }
    if (directOnly || depth >= MaxDepth) {
        return QFileInfo(folder).isDir();
    }
    const QStringList folders = subfolders(folder);
    for (const QString &name : folders) {
        if (!addFolder(folder + QLatin1Char('/') + name, prefix + name + QLatin1Char('/'), depth + 1, false,
                       known, book, stop)) {
            return false;
        }
    }
    return QFileInfo(folder).isDir();
}

} // namespace

namespace LocalScan {

bool scanBook(const QString &folder, bool directFilesOnly, const QHash<QString, LocalKnown> &known,
              LocalBook *book, const QAtomicInt *stop)
{
    const QString clean = QDir::cleanPath(folder);
    const QFileInfo info(clean);
    if (!info.isDir() || !info.isReadable()) {
        return false;
    }
    LocalBook found;
    found.folder = clean;
    found.title = QDir(clean).dirName();
    found.directFilesOnly = directFilesOnly;
    if (!addFolder(clean, QString(), 0, directFilesOnly, known, &found, stop)
            || stopped(stop) || found.files.isEmpty()) {
        return false;
    }
    found.picture = AudioFolder::picture(clean);
    if (found.picture.isEmpty()) {
        // The picture in the first file that has one
        for (int i = 0; i < found.files.size() && i < 3 && found.embeddedCover.isEmpty(); ++i) {
            found.embeddedCover = AudioTags::read(clean + QLatin1Char('/') + found.files.at(i).rel).cover;
        }
    }
    *book = found;
    return true;
}

bool scan(const QString &root, const QHash<QString, LocalKnown> &known, QList<LocalBook> *books,
          const QAtomicInt *stop)
{
    const QString clean = QDir::cleanPath(root);
    const QFileInfo info(clean);
    if (!info.isDir() || !info.isReadable()) {
        return false;
    }
    books->clear();
    if (!AudioFolder::audioFiles(clean).isEmpty()) {
        LocalBook book;
        if (scanBook(clean, true, known, &book, stop)) {
            books->append(book);
        }
    }
    const QStringList folders = subfolders(clean);
    for (const QString &name : folders) {
        if (stopped(stop)) {
            return false;
        }
        const QString folder = clean + QLatin1Char('/') + name;
        LocalBook book;
        if (hasAudio(folder, 1) && scanBook(folder, false, known, &book, stop)) {
            books->append(book);
        }
    }
    return true;
}

} // namespace LocalScan

namespace {

class ScanJob : public QRunnable
{
public:
    ScanJob(LocalScanner *scanner, const QAtomicInt *stop, int number,
            const QList<LocalScanner::Request> &requests, const QHash<QString, LocalKnown> &known)
        : m_scanner(scanner), m_stop(stop), m_number(number), m_requests(requests), m_known(known) {}
    void run() override
    {
        LocalScanResultPtr result(new LocalScanResult);
        result->number = m_number;
        for (const LocalScanner::Request &request : m_requests) {
            LocalRootScan root;
            root.path = request.path;
            root.single = request.single;
            if (request.single) {
                LocalBook book;
                root.readable = LocalScan::scanBook(request.path, request.directOnly, m_known, &book, m_stop);
                if (root.readable) {
                    root.books.append(book);
                }
            } else {
                root.readable = LocalScan::scan(request.path, m_known, &root.books, m_stop);
                root.subfolders = !subfolders(QDir::cleanPath(request.path)).isEmpty();
            }
            result->roots.append(root);
        }
        if (!stopped(m_stop)) {
            // The scanner waits for its jobs before it goes: it is there
            QMetaObject::invokeMethod(m_scanner, "finished", Qt::QueuedConnection,
                                      Q_ARG(LocalScanResultPtr, result));
        }
    }

private:
    LocalScanner *m_scanner;
    const QAtomicInt *m_stop;
    int m_number;
    QList<LocalScanner::Request> m_requests;
    QHash<QString, LocalKnown> m_known;
};

} // namespace

LocalScanner::LocalScanner(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<LocalScanResultPtr>("LocalScanResultPtr");
    m_pool.setMaxThreadCount(1);
}

LocalScanner::~LocalScanner()
{
    m_stop.store(1);
    m_pool.clear();
    m_pool.waitForDone();
}

int LocalScanner::start(const QList<Request> &requests, const QHash<QString, LocalKnown> &known)
{
    ++m_number;
    m_pool.start(new ScanJob(this, &m_stop, m_number, requests, known));
    return m_number;
}
