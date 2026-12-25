// SPDX-License-Identifier: GPL-3.0-or-later
// Built with C++17 because of TagLib (3rdparty/taglib/taglib.pri)
#include "audiotags.h"

#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QRegExp>
#include <QStringList>

#include <algorithm>
#include <exception>
#include <memory>

#include <chapterframe.h>
#include <fileref.h>
#include <id3v2tag.h>
#include <mp4chapter.h>
#include <mp4file.h>
#include <mpegfile.h>
#include <tag.h>
#include <tfilestream.h>
#include <tpropertymap.h>
#include <tvariant.h>

namespace {

const int MaxCover = 20 * 1024 * 1024;
const int MaxChapters = 2000;

QString text(const TagLib::String &value)
{
    const TagLib::ByteVector utf8 = value.data(TagLib::String::UTF8);
    return AudioTags::fromWindows(QString::fromUtf8(utf8.data(), int(utf8.size()))).simplified();
}

// Without a name TagLib goes by the content, not by the extension
class NamelessStream : public TagLib::FileStream
{
public:
    explicit NamelessStream(const char *file) : FileStream(file, true) {}
    TagLib::FileName name() const override { return ""; }
};

// "3", "3/12", "Disc 3"
int firstNumber(const TagLib::StringList &values)
{
    if (values.isEmpty()) {
        return 0;
    }
    QRegExp digits(QStringLiteral("(\\d{1,6})"));
    return digits.indexIn(text(values.front())) >= 0 ? digits.cap(1).toInt() : 0;
}

bool isPicture(const TagLib::ByteVector &data)
{
    return data.startsWith("\xff\xd8\xff") || data.startsWith("\x89PNG") || data.startsWith("GIF8")
            || data.startsWith("BM") || (data.startsWith("RIFF") && data.containsAt("WEBP", 8));
}

QByteArray coverOf(const TagLib::FileRef &file)
{
    TagLib::ByteVector best;
    const auto pictures = file.complexProperties("PICTURE");
    for (const auto &picture : pictures) {
        const TagLib::ByteVector data = picture.value("data").toByteVector();
        if (data.isEmpty() || data.size() > unsigned(MaxCover) || !isPicture(data)) {
            continue;
        }
        const bool front = picture.value("pictureType").toString() == "Front Cover";
        if (front || best.isEmpty()) {
            best = data;
        }
        if (front) {
            break;
        }
    }
    return QByteArray(best.data(), int(best.size()));
}

void addChapter(QList<AudioChapter> *chapters, qint64 startMs, const QString &title)
{
    if (startMs >= 0 && chapters->size() < MaxChapters) {
        chapters->append(AudioChapter { startMs, title });
    }
}

// CHAPTER001=00:12:30.500, CHAPTER001NAME=Title (Ogg, Opus, FLAC)
void vorbisChapters(const TagLib::PropertyMap &properties, QList<AudioChapter> *chapters)
{
    QRegExp key(QStringLiteral("CHAPTER(\\d{1,4})"));
    QRegExp time(QStringLiteral("(\\d{1,3}):(\\d{1,2}):(\\d{1,2})(?:[.,](\\d{1,3}))?\\d*"));
    for (const auto &property : properties) {
        if (!key.exactMatch(text(property.first)) || property.second.isEmpty()
                || !time.exactMatch(text(property.second.front()))) {
            continue;
        }
        const qint64 seconds = time.cap(1).toLongLong() * 3600 + time.cap(2).toInt() * 60 + time.cap(3).toInt();
        const int fraction = time.cap(4).leftJustified(3, QLatin1Char('0')).toInt();
        const TagLib::StringList name = properties.value(property.first + "NAME");
        addChapter(chapters, seconds * 1000 + fraction, name.isEmpty() ? QString() : text(name.front()));
    }
}

QList<AudioChapter> chaptersOf(const TagLib::FileRef &file, qint64 durationMs)
{
    QList<AudioChapter> chapters;
    if (auto *mpeg = dynamic_cast<TagLib::MPEG::File *>(file.file())) {
        if (mpeg->hasID3v2Tag()) {
            const TagLib::ID3v2::FrameList frames = mpeg->ID3v2Tag()->frameList("CHAP");
            for (const auto *frame : frames) {
                if (const auto *chapter = dynamic_cast<const TagLib::ID3v2::ChapterFrame *>(frame)) {
                    const TagLib::ID3v2::FrameList titles = chapter->embeddedFrameList("TIT2");
                    addChapter(&chapters, chapter->startTime(),
                               titles.isEmpty() ? QString() : text(titles.front()->toString()));
                }
            }
        }
    } else if (auto *mp4 = dynamic_cast<TagLib::MP4::File *>(file.file())) {
        TagLib::MP4::ChapterList list = mp4->qtChapters();
        if (list.isEmpty()) {
            list = mp4->neroChapters();
        }
        for (const auto &chapter : list) {
            addChapter(&chapters, chapter.startTime(), text(chapter.title()));
        }
    } else {
        vorbisChapters(file.properties(), &chapters);
    }
    std::stable_sort(chapters.begin(), chapters.end(), [](const AudioChapter &a, const AudioChapter &b) {
        return a.startMs < b.startMs;
    });
    // Behind the end of the file or twice at the same place: damaged or cut
    for (int i = chapters.size() - 1; i >= 0; --i) {
        if ((durationMs > 0 && chapters.at(i).startMs >= durationMs)
                || (i > 0 && chapters.at(i - 1).startMs == chapters.at(i).startMs)) {
            chapters.removeAt(i);
        }
    }
    return chapters;
}

bool fill(const TagLib::FileRef &file, bool withCover, AudioTags *tags)
{
    if (file.isNull() || !file.file()->isValid()) {
        return false;
    }
    if (const TagLib::AudioProperties *audio = file.audioProperties()) {
        tags->durationMs = qMax(0, audio->lengthInMilliseconds());
    }
    if (const TagLib::Tag *tag = file.tag()) {
        tags->title = text(tag->title());
        tags->album = text(tag->album());
        tags->artist = text(tag->artist());
        tags->track = tag->track() <= 999999 ? int(tag->track()) : 0;
    }
    tags->disc = firstNumber(file.properties().value("DISCNUMBER"));
    const TagLib::StringList dates = file.properties().value("DATE");
    tags->date = dates.isEmpty() ? QString() : text(dates.front()).left(40);
    // Any file named .mp3 is "valid" for TagLib: audio is what has a length or a tag
    tags->readable = tags->durationMs > 0 || !tags->title.isEmpty() || !tags->album.isEmpty();
    if (!tags->readable) {
        return false;
    }
    tags->chapters = chaptersOf(file, tags->durationMs);
    if (withCover) {
        tags->cover = coverOf(file);
    }
    return true;
}

} // namespace

QString AudioTags::fromWindows(const QString &latin1)
{
    static const ushort table[32] = {
        0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
        0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178
    };
    QString result = latin1;
    for (int i = 0; i < result.size(); ++i) {
        const ushort code = result.at(i).unicode();
        if (code >= 0x80 && code < 0xa0) {
            result[i] = QChar(table[code - 0x80]);
        }
    }
    return result;
}

AudioTags AudioTags::read(const QString &path, bool withCover)
{
    // (478) One file at a time: TagLib keeps a counter that is not one per thread here (taglib.pri)
    static QMutex one;
    QMutexLocker lock(&one);
    AudioTags tags;
    // No pipes and devices: opening one could wait forever
    if (!QFileInfo(path).isFile()) {
        return tags;
    }
    const QByteArray name = QFile::encodeName(path);
    try {
        TagLib::FileStream stream(name.constData(), true);
        if (!stream.isOpen()) {
            return tags;
        }
        if (fill(TagLib::FileRef(&stream), withCover, &tags)) {
            return tags;
        }
        tags = AudioTags();
        NamelessStream nameless(name.constData());      // a wrong extension
        if (!fill(TagLib::FileRef(&nameless), withCover, &tags)) {
            tags = AudioTags();
        }
    } catch (const std::exception &error) {
        qWarning("Audio tags: %s", error.what());       // without the name: the log may be shared
        tags = AudioTags();
    }
    return tags;
}
