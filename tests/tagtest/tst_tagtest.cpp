// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>

#include "audiofolder.h"
#include "audiotags.h"

#include <sys/stat.h>

namespace {

QString data(const char *name)
{
    return QStringLiteral(TESTDATA "/") + QLatin1String(name);
}

QByteArray content(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void write(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

QByteArray number(quint32 value)
{
    QByteArray bytes(4, 0);
    qToBigEndian(value, reinterpret_cast<uchar *>(bytes.data()));
    return bytes;
}

QByteArray frame(const char *id, const QByteArray &body)
{
    return QByteArray(id) + number(quint32(body.size())) + QByteArray(2, 0) + body;
}

// An ID3v2.3 tag in front of the sound of bare.mp3
QByteArray tagged(const QByteArray &frames)
{
    const quint32 n = quint32(frames.size());
    QByteArray size(4, 0);
    size[0] = char((n >> 21) & 0x7f);
    size[1] = char((n >> 14) & 0x7f);
    size[2] = char((n >> 7) & 0x7f);
    size[3] = char(n & 0x7f);
    return QByteArray("ID3\x03\x00\x00", 6) + size + frames + content(data("bare.mp3"));
}

QStringList filesOf(const QList<AudioFolder::Item> &items)
{
    QStringList files;
    for (int i = 0; i < items.size(); ++i) {
        files << items.at(i).file;
    }
    return files;
}

} // namespace

class TagTest : public QObject
{
    Q_OBJECT
private slots:
    void init() { m_dir.reset(new QTemporaryDir); m_root = m_dir->path() + QStringLiteral("/Harbor Book"); QDir().mkpath(m_root); }
    void formats_data();
    void formats();
    void wavAndBare();
    void wrongExtension();
    void windowsTexts();
    void chaptersInDisorder();
    void frontCoverFirst();
    void notAFile();
    void damaged();
    void nameOrder();
    void audioFiles();
    void orderByTrack();
    void playlistOrder();
    void playlistEntries();
    void playlistEncodings();
    void playlistChoice();
    void pictures();

private:
    QString path(const QString &name) const { return m_root + QLatin1Char('/') + name; }
    void touch(const QStringList &names) { for (int i = 0; i < names.size(); ++i) { write(path(names.at(i)), "x"); } }

    QScopedPointer<QTemporaryDir> m_dir;
    QString m_root;
};

void TagTest::formats_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("cover");
    QTest::newRow("mp3") << data("book.mp3") << true;
    QTest::newRow("m4b") << data("book.m4b") << true;
    QTest::newRow("ogg") << data("book.ogg") << false;
    QTest::newRow("opus") << data("book.opus") << false;
    QTest::newRow("flac") << data("book.flac") << false;
}

void TagTest::formats()
{
    QFETCH(QString, file);
    QFETCH(bool, cover);
    const QByteArray before = content(file);
    const AudioTags tags = AudioTags::read(file);
    QVERIFY(tags.readable);
    QCOMPARE(tags.title, QStringLiteral("Kapitel eins: Die Überfahrt"));
    QCOMPARE(tags.album, QStringLiteral("The Harbor Book"));
    QCOMPARE(tags.artist, QStringLiteral("Ada Example"));
    QCOMPARE(tags.track, 3);
    QCOMPARE(tags.disc, 2);
    QVERIFY2(qAbs(tags.durationMs - 6000) < 250, qPrintable(QString::number(tags.durationMs)));
    QCOMPARE(tags.chapters.size(), 2);
    QCOMPARE(tags.chapters.at(0).startMs, qint64(0));
    QCOMPARE(tags.chapters.at(0).title, QStringLiteral("Aufbruch"));
    QCOMPARE(tags.chapters.at(1).startMs, qint64(2500));
    QCOMPARE(tags.chapters.at(1).title, QStringLiteral("Überfahrt"));
    QCOMPARE(tags.cover, cover ? content(data("cover.jpg")) : QByteArray());
    QVERIFY(AudioTags::read(file, false).cover.isEmpty());
    QCOMPARE(content(file), before);
}

void TagTest::wavAndBare()
{
    const AudioTags wave = AudioTags::read(data("book.wav"));
    QVERIFY(wave.readable);
    QCOMPARE(wave.title, QStringLiteral("Wave"));
    QCOMPARE(wave.durationMs, qint64(1000));
    const AudioTags bare = AudioTags::read(data("bare.mp3"));
    QVERIFY(bare.readable);
    QVERIFY(bare.title.isEmpty() && bare.chapters.isEmpty() && bare.cover.isEmpty());
    QCOMPARE(bare.track, 0);
    QVERIFY(qAbs(bare.durationMs - 6000) < 400);
}

void TagTest::wrongExtension()
{
    QVERIFY(QFile::copy(data("book.m4b"), path(QStringLiteral("a.mp3"))));
    QCOMPARE(AudioTags::read(path(QStringLiteral("a.mp3"))).chapters.size(), 2);
    QVERIFY(QFile::copy(data("book.mp3"), path(QStringLiteral("b.m4a"))));
    QCOMPARE(AudioTags::read(path(QStringLiteral("b.m4a"))).track, 3);
}

void TagTest::windowsTexts()
{
    const QString file = path(QStringLiteral("w.mp3"));
    write(file, tagged(frame("TIT2", QByteArray("\0\x84" "Die K\xfcste\x93 \x96 Teil 1", 24))));
    QCOMPARE(AudioTags::read(file).title, QStringLiteral("„Die Küste“ – Teil 1"));
}

void TagTest::chaptersInDisorder()
{
    const auto chapter = [](const char *id, quint32 start, const char *title) {
        return frame("CHAP", QByteArray(id) + '\0' + number(start) + number(start + 1) + number(0xffffffff) + number(0xffffffff)
                     + frame("TIT2", QByteArray(1, 0) + title));
    };
    const QString file = path(QStringLiteral("c.mp3"));
    write(file, tagged(chapter("c", 4000, "Three") + chapter("a", 0, "One") + chapter("b", 2000, "Two")
                       + chapter("d", 2000, "Twice") + chapter("e", 900000, "Behind the end")));
    const QList<AudioChapter> chapters = AudioTags::read(file).chapters;
    QCOMPARE(chapters.size(), 3);
    QCOMPARE(chapters.at(0).title, QStringLiteral("One"));
    QCOMPARE(chapters.at(1).title, QStringLiteral("Two"));
    QCOMPARE(chapters.at(2).startMs, qint64(4000));
}

void TagTest::frontCoverFirst()
{
    const auto picture = [](char type, const QByteArray &bytes) {
        return frame("APIC", QByteArray(1, 0) + "image/jpeg" + '\0' + type + '\0' + bytes);
    };
    const QByteArray back = "\xff\xd8\xff back";
    const QByteArray front = "\xff\xd8\xff front";
    const QString file = path(QStringLiteral("p.mp3"));
    write(file, tagged(picture(4, back) + picture(3, front)));
    QCOMPARE(AudioTags::read(file).cover, front);
    write(file, tagged(picture(4, back)));
    QCOMPARE(AudioTags::read(file).cover, back);
    write(file, tagged(picture(3, "http://example.org/a.jpg")));
    QCOMPARE(AudioTags::read(file).cover, QByteArray());
}

void TagTest::notAFile()
{
    QVERIFY(!AudioTags::read(path(QStringLiteral("missing.mp3"))).readable);
    QVERIFY(!AudioTags::read(m_root).readable);
    QVERIFY(!AudioTags::read(QString()).readable);
    const QString pipe = path(QStringLiteral("pipe.mp3"));
    QCOMPARE(mkfifo(pipe.toLocal8Bit().constData(), 0600), 0);
    QVERIFY(!AudioTags::read(pipe).readable);       // and does not wait for a writer
    write(path(QStringLiteral("empty.mp3")), QByteArray());
    QVERIFY(!AudioTags::read(path(QStringLiteral("empty.mp3"))).readable);
    write(path(QStringLiteral("text.mp3")), QByteArray("not audio at all, only text. ").repeated(300));
    QVERIFY(!AudioTags::read(path(QStringLiteral("text.mp3"))).readable);
}

// Cut and with changed bytes: any answer, but it ends and does not crash. The bytes are the same
// at every run. TAGTEST_ROUNDS for more (with -fsanitize=address, see tests/README.md)
void TagTest::damaged()
{
    const int rounds = qMax(150, qgetenv("TAGTEST_ROUNDS").toInt());
    const QStringList names { QStringLiteral("book.mp3"), QStringLiteral("book.m4b"), QStringLiteral("book.ogg"),
                              QStringLiteral("book.opus"), QStringLiteral("book.flac"), QStringLiteral("book.wav") };
    quint32 seed = 477;
    const auto random = [&seed](int below) {
        seed = seed * 1664525u + 1013904223u;
        return int((seed >> 8) % quint32(below));
    };
    QElapsedTimer slowest;
    qint64 worst = 0;
    for (int n = 0; n < names.size(); ++n) {
        const QByteArray good = content(QStringLiteral(TESTDATA "/") + names.at(n));
        QVERIFY(!good.isEmpty());
        const QString file = path(names.at(n));
        for (int r = 0; r < rounds; ++r) {
            QByteArray bad = good;
            if (r % 3 == 0) {
                bad.truncate(random(bad.size()));
            }
            // Mostly the head, where sizes and counts stand
            const int span = r % 2 ? qMin(bad.size(), 1500) : bad.size();
            for (int i = 0; span > 0 && i < 1 + r % 12; ++i) {
                bad[random(span)] = char(r % 4 == 0 ? 0xff : random(256));
            }
            write(file, bad);
            slowest.start();
            const AudioTags tags = AudioTags::read(file);
            worst = qMax(worst, slowest.elapsed());
            QVERIFY(tags.durationMs >= 0);
            QVERIFY(tags.chapters.size() <= 2000);
        }
    }
    QVERIFY2(worst < 3000, qPrintable(QStringLiteral("%1 ms").arg(worst)));
}

void TagTest::nameOrder()
{
    QStringList names { QStringLiteral("10 Harbor.mp3"), QStringLiteral("2 sea.mp3"), QStringLiteral("2 Sea b.mp3"),
                        QStringLiteral("001 a.mp3"), QStringLiteral("1 b.mp3"), QStringLiteral("Öl.mp3"),
                        QStringLiteral("99999999999999999999999 z.mp3"), QStringLiteral("Zoo.mp3"),
                        QString::fromUtf8("².mp3"), QStringLiteral("3.mp3"), QStringLiteral("10.mp3"), QStringLiteral("- a.mp3") };
    std::sort(names.begin(), names.end(), AudioFolder::nameLess);
    QCOMPARE(names.mid(0, 8), QStringList() << QStringLiteral("001 a.mp3") << QStringLiteral("1 b.mp3") << QStringLiteral("2 Sea b.mp3")
             << QStringLiteral("2 sea.mp3") << names.at(4) << names.at(5) << names.at(6) << QStringLiteral("99999999999999999999999 z.mp3"));
    for (int i = 0; i < names.size(); ++i) {
        QVERIFY(!AudioFolder::nameLess(names.at(i), names.at(i)));
        for (int k = i + 1; k < names.size(); ++k) {
            QVERIFY(!AudioFolder::nameLess(names.at(k), names.at(i)));
        }
    }
}

void TagTest::audioFiles()
{
    touch(QStringList() << QStringLiteral("10.MP3") << QStringLiteral("9.m4b") << QStringLiteral(".hidden.mp3")
          << QStringLiteral("notes.txt") << QStringLiteral("8.mp3.part") << QStringLiteral("cover.jpg"));
    QDir(m_root).mkdir(QStringLiteral("folder.mp3"));
    QCOMPARE(AudioFolder::audioFiles(m_root), QStringList() << QStringLiteral("9.m4b") << QStringLiteral("10.MP3"));
    QVERIFY(AudioFolder::audioFiles(m_root + QStringLiteral("/none")).isEmpty());
}

void TagTest::orderByTrack()
{
    const QStringList files { QStringLiteral("a.mp3"), QStringLiteral("b.mp3"), QStringLiteral("c.mp3") };
    QList<AudioTags> tags;
    for (int i = 0; i < 3; ++i) {
        tags.append(AudioTags());
        tags[i].track = 3 - i;
    }
    const QStringList backwards { files.at(2), files.at(1), files.at(0) };
    QCOMPARE(filesOf(AudioFolder::ordered(m_root, files, tags)), backwards);
    tags[0].disc = 1;       // disc first
    tags[1].disc = tags[2].disc = 2;
    QCOMPARE(filesOf(AudioFolder::ordered(m_root, files, tags)), QStringList() << files.at(0) << files.at(2) << files.at(1));
    tags[2].disc = 2;
    tags[2].track = tags.at(1).track;       // twice the same: by name
    QCOMPARE(filesOf(AudioFolder::ordered(m_root, files, tags)), files);
    tags[2].track = 0;                      // one without
    QCOMPARE(filesOf(AudioFolder::ordered(m_root, files, tags)), files);
    QCOMPARE(filesOf(AudioFolder::ordered(m_root, backwards, QList<AudioTags>())), files);
}

void TagTest::playlistOrder()
{
    const QStringList files { QStringLiteral("1.mp3"), QStringLiteral("2.mp3"), QStringLiteral("3.mp3"), QStringLiteral("10.mp3") };
    touch(files);
    write(path(QStringLiteral("list.m3u8")), "#EXTM3U\r\n#EXTINF:60,The  Third\r\n3.mp3\r\n2.mp3\r\ngone.mp3\r\n3.mp3\r\n");
    const QList<AudioFolder::Item> items = AudioFolder::ordered(m_root, files, QList<AudioTags>());
    QCOMPARE(filesOf(items), QStringList() << files.at(2) << files.at(1) << files.at(0) << files.at(3));
    QCOMPARE(items.at(0).title, QStringLiteral("The Third"));
    QVERIFY(items.at(1).title.isEmpty());
}

void TagTest::playlistEntries()
{
    const QStringList files { QStringLiteral("a b.mp3"), QStringLiteral("Größe.mp3"), QStringLiteral("c.mp3"), QStringLiteral("d.mp3"), QStringLiteral("back\\slash.mp3") };
    touch(files);
    write(m_dir->path() + QStringLiteral("/d.mp3"), "x");
    const QByteArray list = "../d.mp3\n/etc/passwd\nhttp://example.org/c.mp3\nC:\\Books\\c.mp3\nsub\\d.mp3\n"
            + QByteArray(".\\A B.MP3\n") + "file://" + QUrl::toPercentEncoding(path(files.at(1)), "/") + "\n"
            + "back\\slash.mp3\n" + QFile::encodeName(m_root) + "/x/../c.mp3\n";
    write(path(QStringLiteral("x.m3u")), list);
    QCOMPARE(filesOf(AudioFolder::playlist(m_root, files)),
             QStringList() << files.at(0) << files.at(1) << files.at(4) << files.at(2));
}

void TagTest::playlistEncodings()
{
    const QStringList files { QStringLiteral("a.mp3"), QStringLiteral("Küste.mp3") };
    touch(files);
    write(path(QStringLiteral("x.m3u")), QByteArray("#EXTINF:1,\x84" "K\xfcste\x93\nK\xfcste.mp3\n"));
    QList<AudioFolder::Item> items = AudioFolder::playlist(m_root, files);
    QCOMPARE(filesOf(items), QStringList(files.at(1)));
    QCOMPARE(items.at(0).title, QStringLiteral("„Küste“"));
    write(path(QStringLiteral("x.m3u")), QByteArray("\xef\xbb\xbf") + QStringLiteral("Küste.mp3").normalized(QString::NormalizationForm_D).toUtf8());
    QCOMPARE(filesOf(AudioFolder::playlist(m_root, files)), QStringList(files.at(1)));
}

void TagTest::playlistChoice()
{
    const QStringList files { QStringLiteral("1.mp3"), QStringLiteral("2.mp3") };
    touch(files);
    write(path(QStringLiteral("a.m3u")), "gone.mp3\n");
    write(path(QStringLiteral("b.m3u")), "2.mp3\n");
    QCOMPARE(filesOf(AudioFolder::playlist(m_root, files)), QStringList(files.at(1)));
    write(path(QStringLiteral("harbor book.M3U")), "1.mp3\n");
    QCOMPARE(filesOf(AudioFolder::playlist(m_root + QLatin1Char('/'), files)), QStringList(files.at(0)));
}

void TagTest::pictures()
{
    QCOMPARE(AudioFolder::picture(m_root), QString());
    touch(QStringList() << QStringLiteral("photo.jpg"));
    QCOMPARE(AudioFolder::picture(m_root), path(QStringLiteral("photo.jpg")));
    touch(QStringList() << QStringLiteral("other.png"));
    QCOMPARE(AudioFolder::picture(m_root), QString());
    touch(QStringList() << QStringLiteral(".AlbumArtSmall.jpg") << QStringLiteral("AlbumArt_{1}_Small.jpg"));
    QCOMPARE(AudioFolder::picture(m_root), QString());
    touch(QStringList() << QStringLiteral("AlbumArt_{1}_Large.jpg"));
    write(path(QStringLiteral("AlbumArt_{2}_Large.jpg")), "larger");
    QCOMPARE(AudioFolder::picture(m_root), path(QStringLiteral("AlbumArt_{2}_Large.jpg")));
    touch(QStringList() << QStringLiteral("Front.png"));
    QCOMPARE(AudioFolder::picture(m_root), path(QStringLiteral("Front.png")));
    write(path(QStringLiteral("cover.jpg")), QByteArray());       // empty: not a picture
    touch(QStringList() << QStringLiteral("FOLDER.JPEG"));
    QCOMPARE(AudioFolder::picture(m_root), path(QStringLiteral("FOLDER.JPEG")));
}

QTEST_GUILESS_MAIN(TagTest)
#include "tst_tagtest.moc"
