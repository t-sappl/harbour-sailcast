// SPDX-License-Identifier: GPL-3.0-or-later
#include "audiofolder.h"
#include "audiotags.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QTextCodec>
#include <QUrl>

#include <algorithm>

namespace {

const qint64 MaxPlaylist = 2 * 1024 * 1024;

QString key(const QString &fileName)
{
    return fileName.normalized(QString::NormalizationForm_C).toCaseFolded();
}

QStringList names(const QString &folder, QDir::Filters more = QDir::Filters())
{
    QStringList list = QDir(folder).entryList(QDir::Files | more, QDir::Unsorted);
    std::sort(list.begin(), list.end(), AudioFolder::nameLess);
    return list;
}

// .m3u has no declared encoding: UTF-8 if it is valid, else that of Windows
QString decoded(QByteArray data)
{
    if (data.startsWith("\xef\xbb\xbf")) {
        data.remove(0, 3);
    }
    QTextCodec::ConverterState state;
    const QString utf8 = QTextCodec::codecForName("UTF-8")->toUnicode(data.constData(), data.size(), &state);
    return state.invalidChars == 0 && state.remainingChars == 0
            ? utf8 : AudioTags::fromWindows(QString::fromLatin1(data));
}

// The entry as a path inside the folder; empty = somewhere else
QString insideFolder(const QString &folder, const QString &entry)
{
    QString path = entry;
    if (path.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
        path = QUrl(path).toLocalFile();
    } else if (path.contains(QLatin1String("://"))) {
        return QString();
    }
    const QString root = QDir::cleanPath(QDir(folder).absolutePath());
    // A Linux file name may hold a backslash: as it is first
    if (path.contains(QLatin1Char('\\')) && !QFileInfo(root + QLatin1Char('/') + path).isFile()) {
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    }
    if (path.isEmpty() || (path.size() > 1 && path.at(1) == QLatin1Char(':') && path.at(0).isLetter())) {
        return QString();       // C:\… of another computer
    }
    const QString full = QDir::cleanPath(path.startsWith(QLatin1Char('/')) ? path : root + QLatin1Char('/') + path);
    const QString start = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
    return full.startsWith(start) ? full.mid(start.size()) : QString();
}

QList<AudioFolder::Item> readPlaylist(const QString &folder, const QString &name, const QHash<QString, QString> &files)
{
    QList<AudioFolder::Item> items;
    QFile file(QDir(folder).filePath(name));
    if (file.size() > MaxPlaylist || !file.open(QIODevice::ReadOnly)) {
        return items;
    }
    QString text = decoded(file.read(MaxPlaylist));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = text.split(QLatin1Char('\n'), QString::SkipEmptyParts);
    QSet<QString> seen;
    QString title;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line.startsWith(QLatin1String("#EXTINF:"), Qt::CaseInsensitive)) {
            const int comma = line.indexOf(QLatin1Char(','));
            title = comma < 0 ? QString() : line.mid(comma + 1).simplified();
            continue;
        }
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const QString found = files.value(key(insideFolder(folder, line)));
        if (!found.isEmpty() && !seen.contains(found)) {
            seen.insert(found);
            AudioFolder::Item item;
            item.file = found;
            item.title = title;
            items.append(item);
        }
        title.clear();
    }
    return items;
}

bool isPicture(const QString &name)
{
    const QString suffix = QFileInfo(name).suffix().toLower();
    return suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg") || suffix == QLatin1String("png");
}

} // namespace

bool AudioFolder::isAudio(const QString &fileName)
{
    static const QSet<QString> suffixes {
        QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("m4b"), QStringLiteral("mp4"),
        QStringLiteral("aac"), QStringLiteral("ogg"), QStringLiteral("oga"), QStringLiteral("opus"),
        QStringLiteral("flac"), QStringLiteral("wav")
    };
    return !fileName.startsWith(QLatin1Char('.')) && suffixes.contains(QFileInfo(fileName).suffix().toLower());
}

QStringList AudioFolder::audioFiles(const QString &folder)
{
    QStringList files;
    const QStringList all = names(folder);
    for (int i = 0; i < all.size(); ++i) {
        if (isAudio(all.at(i))) {
            files << all.at(i);
        }
    }
    return files;
}

bool AudioFolder::nameLess(const QString &first, const QString &second)
{
    const QString a = key(first);
    const QString b = key(second);
    const auto digit = [](QChar ch) { return ch >= QLatin1Char('0') && ch <= QLatin1Char('9'); };
    int i = 0;
    int k = 0;
    while (i < a.size() && k < b.size()) {
        if (digit(a.at(i)) && digit(b.at(k))) {
            // As numbers, of any length: without zeros in front the longer one is larger
            while (i < a.size() && a.at(i) == QLatin1Char('0')) {
                ++i;
            }
            while (k < b.size() && b.at(k) == QLatin1Char('0')) {
                ++k;
            }
            const int fromA = i;
            const int fromB = k;
            while (i < a.size() && digit(a.at(i))) {
                ++i;
            }
            while (k < b.size() && digit(b.at(k))) {
                ++k;
            }
            if (i - fromA != k - fromB) {
                return i - fromA < k - fromB;
            }
            const int order = a.midRef(fromA, i - fromA).compare(b.midRef(fromB, k - fromB));
            if (order != 0) {
                return order < 0;
            }
            continue;
        }
        if (digit(a.at(i)) != digit(b.at(k))) {
            // Not by the locale: it puts a "²" between 1 and 3, and the order would go in a circle
            return digit(a.at(i));
        }
        if (a.at(i) != b.at(k)) {
            const int order = QString::localeAwareCompare(QString(a.at(i)), QString(b.at(k)));
            return order != 0 ? order < 0 : a.at(i) < b.at(k);
        }
        ++i;
        ++k;
    }
    if (i < a.size() || k < b.size()) {
        return k < b.size();
    }
    return first < second;      // "1" and "01": any order, but always the same
}

QList<AudioFolder::Item> AudioFolder::playlist(const QString &folder, const QStringList &files)
{
    QHash<QString, QString> byKey;
    for (int i = files.size() - 1; i >= 0; --i) {
        byKey.insert(key(files.at(i)), files.at(i));
    }
    QStringList lists;
    const QString own = key(QDir(QDir::cleanPath(folder)).dirName());
    const QStringList all = names(folder);
    for (int i = 0; i < all.size(); ++i) {
        const QFileInfo info(all.at(i));
        const QString suffix = info.suffix().toLower();
        if (suffix == QLatin1String("m3u") || suffix == QLatin1String("m3u8")) {
            if (key(info.completeBaseName()) == own) {
                lists.prepend(all.at(i));
            } else {
                lists.append(all.at(i));
            }
        }
    }
    for (int i = 0; i < lists.size(); ++i) {
        const QList<Item> items = readPlaylist(folder, lists.at(i), byKey);
        if (!items.isEmpty()) {
            return items;
        }
    }
    return QList<Item>();
}

QList<AudioFolder::Item> AudioFolder::ordered(const QString &folder, const QStringList &files, const QList<AudioTags> &tags)
{
    QList<Item> items = playlist(folder, files);
    QSet<QString> listed;
    for (int i = 0; i < items.size(); ++i) {
        listed.insert(items.at(i).file);
    }
    QList<int> rest;
    QSet<QPair<int, int> > places;
    bool numbered = true;
    for (int i = 0; i < files.size(); ++i) {
        if (listed.contains(files.at(i))) {
            continue;
        }
        rest.append(i);
        const QPair<int, int> place = i < tags.size() ? qMakePair(tags.at(i).disc, tags.at(i).track) : qMakePair(0, 0);
        // The same number twice (every file "1", discs without a number): the names know better
        numbered = numbered && place.second > 0 && !places.contains(place);
        places.insert(place);
    }
    std::stable_sort(rest.begin(), rest.end(), [&](int a, int b) {
        if (numbered) {
            return tags.at(a).disc != tags.at(b).disc ? tags.at(a).disc < tags.at(b).disc
                                                      : tags.at(a).track < tags.at(b).track;
        }
        return nameLess(files.at(a), files.at(b));
    });
    for (int i = 0; i < rest.size(); ++i) {
        Item item;
        item.file = files.at(rest.at(i));
        items.append(item);
    }
    return items;
}

QString AudioFolder::picture(const QString &folder)
{
    const QDir dir(folder);
    QStringList pictures;
    const QStringList all = names(folder, QDir::Hidden);
    for (int i = 0; i < all.size(); ++i) {
        if (isPicture(all.at(i)) && QFileInfo(dir.filePath(all.at(i))).size() > 0) {
            pictures << all.at(i);
        }
    }
    const QStringList wanted { QStringLiteral("cover"), QStringLiteral("folder"), QStringLiteral("front") };
    for (int w = 0; w < wanted.size(); ++w) {
        for (int i = 0; i < pictures.size(); ++i) {
            if (QFileInfo(pictures.at(i)).completeBaseName().toLower() == wanted.at(w)) {
                return dir.filePath(pictures.at(i));
            }
        }
    }
    QString large;
    QStringList visible;
    for (int i = 0; i < pictures.size(); ++i) {
        const QString name = pictures.at(i).toLower();
        if (name.startsWith(QLatin1String("albumart"))) {
            const QString path = dir.filePath(pictures.at(i));
            if (name.contains(QLatin1String("large"))
                    && (large.isEmpty() || QFileInfo(path).size() > QFileInfo(large).size())) {
                large = path;
            }
        } else if (!name.startsWith(QLatin1Char('.'))) {
            visible << pictures.at(i);
        }
    }
    if (!large.isEmpty()) {
        return large;
    }
    return visible.size() == 1 ? dir.filePath(visible.first()) : QString();
}
