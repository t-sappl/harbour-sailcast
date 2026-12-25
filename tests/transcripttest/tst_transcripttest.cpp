// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtCore>
#include <QtTest>

#include "feedparser.h"
#include "transcript.h"
#include "transcriptsearch.h"
#include "transcriptstore.h"

using namespace Transcript;

namespace {

QByteArray file(const QString &name)
{
    QFile f(QStringLiteral(TESTDATA) + QLatin1Char('/') + name);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString allText(const Result &r)
{
    QStringList texts;
    for (int i = 0; i < r.blocks.size(); ++i) {
        texts.append(r.blocks.at(i).text);
    }
    return texts.join(QLatin1Char(' '));
}

QSet<QString> speakers(const Result &r)
{
    QSet<QString> names;
    for (int i = 0; i < r.blocks.size(); ++i) {
        names.insert(r.blocks.at(i).speaker);
    }
    return names;
}

TranscriptOffer offer(const char *url, const char *type, const char *language = "")
{
    TranscriptOffer o;
    o.url = QString::fromLatin1(url);
    o.type = QString::fromLatin1(type);
    o.language = QString::fromLatin1(language);
    return o;
}

} // namespace

#define NEED(data) if ((data).isEmpty()) QSKIP("testdata/transcripts is not there")

class TranscriptTest : public QObject
{
    Q_OBJECT
private slots:
    void feed_offers();
    void offers_json();
    void offers_best();
    void format_byTypeAndAddress();
    void srt_plain();
    void srt_encodings();
    void srt_emptyLinesAndMissingNumbers();
    void srt_broken();
    void vtt_voicesAndNotes();
    void vtt_twoVoicesInOneCue();
    void json_forms();
    void html_paragraphs();
    void text_paragraphs();
    void markupIsText();
    void wrongContent();
    void speakers_onlyRepeatedNames();
    void blocks_longCue();
    void blocks_pauseAndMinute();
    void blocks_threeSentences();
    void blockAt_position();
    void fit_lengthOfTheEpisode();      // (470)
    void oneLongLine();                 // (470)
    void hugeInputsStayFast();
    void testdata_files();
    void real_files_data();
    void real_files();
    void store_saveReadRemove();
    void store_ownWins();
    void store_lostManifest();
    void store_feedMoved();
    void store_removeUnused();
    void store_writeFails();
    // (474)
    void search_fold();
    void search_markAndExcerpt();
    void search_indexFiles();
    void search_all();
};

void TranscriptTest::feed_offers()
{
    const QByteArray xml =
        "<rss version=\"2.0\" xmlns:podcast=\"https://podcastindex.org/namespace/1.0\"><channel><title>T</title>"
        "<item><title>A</title><guid>a</guid><enclosure url=\"https://e.org/a.mp3\" type=\"audio/mpeg\"/>"
        "<podcast:transcript url=\" https://e.org/a.vtt?x=1&amp;y=2 \" type=\"text/VTT\" language=\"de-AT\" rel=\"captions\"/>"
        "<podcast:transcript url=\"https://e.org/a.json\" type=\"application/json\"/>"
        "<podcast:transcript url=\"file:///etc/passwd\" type=\"text/plain\"/>"
        "<podcast:transcript type=\"text/plain\"/></item>"
        "<item><title>B</title><guid>b</guid><enclosure url=\"https://e.org/b.mp3\" type=\"audio/mpeg\"/></item>"
        "</channel></rss>";
    const ParsedFeed feed = FeedParser::parse(xml);
    QCOMPARE(feed.episodes.size(), 2);
    const QList<TranscriptOffer> offers = feed.episodes.at(0).transcripts;
    QCOMPARE(offers.size(), 2);
    QCOMPARE(offers.at(0).url, QStringLiteral("https://e.org/a.vtt?x=1&y=2"));
    QCOMPARE(offers.at(0).type, QStringLiteral("text/vtt"));
    QCOMPARE(offers.at(0).language, QStringLiteral("de-AT"));
    QCOMPARE(offers.at(0).rel, QStringLiteral("captions"));
    QCOMPARE(feed.episodes.at(0).title, QStringLiteral("A"));
    QVERIFY(feed.episodes.at(1).transcripts.isEmpty());
}

void TranscriptTest::offers_json()
{
    QCOMPARE(offersToJson(QList<TranscriptOffer>()), QString());
    QVERIFY(offersFromJson(QString()).isEmpty());
    QVERIFY(offersFromJson(QStringLiteral("nonsense")).isEmpty());
    const QList<TranscriptOffer> list = QList<TranscriptOffer>() << offer("https://e.org/a.vtt", "text/vtt", "de") << offer("https://e.org/a.txt", "text/plain");
    const QList<TranscriptOffer> back = offersFromJson(offersToJson(list));
    QCOMPARE(back.size(), 2);
    QCOMPARE(back.at(0).url, list.at(0).url);
    QCOMPARE(back.at(0).language, QStringLiteral("de"));
    QCOMPARE(back.at(1).type, QStringLiteral("text/plain"));
}

void TranscriptTest::offers_best()
{
    QList<TranscriptOffer> list;
    QCOMPARE(bestOffer(list, QStringLiteral("de")), -1);
    list << offer("https://e.org/a.pdf", "application/pdf");
    QCOMPARE(bestOffer(list, QStringLiteral("de")), -1);
    list << offer("https://e.org/a.json", "application/json") << offer("https://e.org/a.srt", "application/srt") << offer("https://e.org/a.vtt", "text/vtt");
    QCOMPARE(bestOffer(list, QStringLiteral("de")), 3);
    list << offer("https://e.org/de.txt", "text/plain", "de-DE");
    QCOMPARE(bestOffer(list, QStringLiteral("de")), 4);     // the podcast's language before the format
    QCOMPARE(bestOffer(list, QString()), 3);
    list.clear();
    list << offer("https://e.org/en.vtt", "text/vtt", "en") << offer("https://e.org/x.html", "text/html");
    QCOMPARE(bestOffer(list, QStringLiteral("de")), 1);     // not told before another language
}

void TranscriptTest::format_byTypeAndAddress()
{
    QCOMPARE(formatOf(QStringLiteral("text/vtt;charset=UTF-8"), QString()), Vtt);
    QCOMPARE(formatOf(QStringLiteral("application/x-subrip"), QString()), Srt);
    QCOMPARE(formatOf(QStringLiteral("application/octet-stream"), QStringLiteral("https://e.org/a.VTT?token=1.json")), Vtt);
    QCOMPARE(formatOf(QStringLiteral("text/plain"), QStringLiteral("https://e.org/a.srt")), Srt);
    QCOMPARE(formatOf(QStringLiteral("text/plain"), QStringLiteral("https://e.org/a")), Text);
    QCOMPARE(formatOf(QString(), QStringLiteral("/home/x/a.b/talk.json")), Json);
    QCOMPARE(formatOf(QStringLiteral("application/pdf"), QStringLiteral("https://e.org/a.txt")), Unsupported);
    QCOMPARE(formatOf(QString(), QStringLiteral("https://e.org/transcript")), Unknown);
}

static const char *const Srt1 =
    "1\n00:00:00,000 --> 00:00:04,200\nWelcome &amp; hello.\n\n"
    "2\n00:00:10,000 --> 00:00:12,000\n<i>Second</i> {\\an8}line\nbroken in two.\n\n"
    "3\n01:02:05,500 --> 01:02:06,000\nLate.";

void TranscriptTest::srt_plain()
{
    const Result r = parse(Srt1);
    QCOMPARE(r.error, NoError);
    QCOMPARE(r.format, Srt);
    QVERIFY(r.timed);
    QCOMPARE(r.blocks.size(), 3);
    QCOMPARE(r.blocks.at(0).text, QStringLiteral("Welcome & hello."));
    QCOMPARE(r.blocks.at(1).text, QStringLiteral("Second line broken in two."));
    QCOMPARE(r.blocks.at(1).startMs, qint64(10000));
    QCOMPARE(r.blocks.at(2).startMs, qint64(3725500));
    QCOMPARE(r.blocks.at(2).text, QStringLiteral("Late."));
}

void TranscriptTest::srt_encodings()
{
    const QString text = QStringLiteral("1\r\n00:00:01,000 --> 00:00:02,000\r\nGr\u00fc\u00dfe \u2013 sch\u00f6n.\r\n");
    const QString expected = QStringLiteral("Gr\u00fc\u00dfe \u2013 sch\u00f6n.");
    QCOMPARE(allText(parse("\xEF\xBB\xBF" + text.toUtf8())), expected);
    QCOMPARE(allText(parse(QTextCodec::codecForName("windows-1252")->fromUnicode(text))), expected);
    QByteArray le;
    QByteArray be;
    for (int i = 0; i < text.size(); ++i) {
        const ushort u = text.at(i).unicode();
        le += char(u & 0xFF);
        le += char(u >> 8);
        be += char(u >> 8);
        be += char(u & 0xFF);
    }
    QCOMPARE(allText(parse(le)), expected);                     // without a mark
    QCOMPARE(allText(parse(be)), expected);
    QCOMPARE(allText(parse("\xFF\xFE" + le)), expected);
    QCOMPARE(allText(parse("\xFE\xFF" + be)), expected);
}

void TranscriptTest::srt_emptyLinesAndMissingNumbers()
{
    const Result r = parse("00:00:01,000 --> 00:00:02,000\nFirst.\n\nStill first.\n\n2\n00:00:20,000 --> 00:00:22,000\nIt was\n42\n\n3\n00:00:40.5 --> 00:00:41\nThird.\n");
    QCOMPARE(r.blocks.size(), 3);
    QCOMPARE(r.blocks.at(0).text, QStringLiteral("First. Still first."));
    QCOMPARE(r.blocks.at(1).text, QStringLiteral("It was 42"));
    QCOMPARE(r.blocks.at(2).startMs, qint64(40500));
}

void TranscriptTest::srt_broken()
{
    QCOMPARE(parse("", Srt).error, Empty);
    QCOMPARE(parse(" \r\n\n", Srt).error, Empty);
    QCOMPARE(parse("1\n00:00:00,000 --> broken\nText\n\n00:00:05,000 --> 00:00:06,000\nSecond\n", Srt).error, Unreadable);
    QCOMPARE(parse("Only words", Srt).error, Unreadable);
    QCOMPARE(parse("{\"segments\": [", Json).error, Unreadable);
    QCOMPARE(parse("{\"error\": \"no\"}", Json).error, Unreadable);
    QCOMPARE(parse("WEBVTT\n\n").error, Unreadable);
}

void TranscriptTest::vtt_voicesAndNotes()
{
    const Result r = parse("WEBVTT - title\nKind: captions\n\nNOTE a --> b\nnot shown\n\nSTYLE\n::cue { color: red }\n\n"
                           "intro\n00:00.000 --> 00:04.200 align:start position:0%\n<v.loud Anna Berg>Hello <00:00:01.000><c.x>you</c>.</v>\n\n"
                           "00:04.200 --> 00:05.000\n<v tim-pritlove>And me.\n");
    QCOMPARE(r.format, Vtt);
    QCOMPARE(r.blocks.size(), 2);
    QCOMPARE(r.blocks.at(0).speaker, QStringLiteral("Anna Berg"));
    QCOMPARE(r.blocks.at(0).text, QStringLiteral("Hello you."));
    QCOMPARE(r.blocks.at(1).speaker, QStringLiteral("Tim Pritlove"));
    QCOMPARE(r.blocks.at(1).startMs, qint64(4200));
}

void TranscriptTest::vtt_twoVoicesInOneCue()
{
    const Result r = parse("WEBVTT\n\n00:01.000 --> 00:02.000\n<v Anna>Yes?</v>\n<v Ben>No.</v>\n");
    QCOMPARE(r.blocks.size(), 2);
    QCOMPARE(r.blocks.at(0).text, QStringLiteral("Yes?"));
    QCOMPARE(r.blocks.at(1).speaker, QStringLiteral("Ben"));
    QCOMPARE(r.blocks.at(1).text, QStringLiteral("No."));
}

void TranscriptTest::json_forms()
{
    const char *const forms[] = {
        "{\"version\":\"1.0.0\",\"segments\":[{\"startTime\":1.5,\"endTime\":2,\"body\":\"Hi.\",\"speaker\":\"Anna\"}]}",
        "[{\"start\":1.5,\"end\":2,\"text\":\"Hi.\",\"speaker\":{\"name\":\"Anna\"}}]",
        "{\"text\":\"Hi.\",\"segments\":[{\"start\":\"00:00:01.500\",\"end\":\"00:00:02\",\"text\":\" Hi.\",\"speaker\":\"Anna\"}]}",
        "{\"transcription\":[{\"timestamps\":{\"from\":\"x\"},\"offsets\":{\"from\":1500,\"to\":2000},\"text\":\" Hi.\",\"speaker\":\"Anna\"}]}"
    };
    for (int i = 0; i < 4; ++i) {
        const Result r = parse(forms[i]);
        QCOMPARE(r.format, Json);
        QCOMPARE(r.blocks.size(), 1);
        QCOMPARE(r.blocks.at(0).startMs, qint64(1500));
        QCOMPARE(r.blocks.at(0).endMs, qint64(2000));
        QCOMPARE(r.blocks.at(0).text, QStringLiteral("Hi."));
        QCOMPARE(r.blocks.at(0).speaker, QStringLiteral("Anna"));
    }
    const Result plain = parse("{\"text\":\"Only text.\"}");
    QCOMPARE(plain.blocks.size(), 1);
    QVERIFY(!plain.timed);
    const Result mixed = parse("[{\"start\":1,\"text\":\"One.\"},{\"text\":\"Two.\"}]");
    QVERIFY(!mixed.timed);
    QCOMPARE(mixed.blocks.size(), 2);
    QCOMPARE(mixed.blocks.at(0).startMs, qint64(-1));
    // Text in brackets is no JSON
    QCOMPARE(parse("[Music]\n\nHello.").format, Text);
}

void TranscriptTest::html_paragraphs()
{
    const Result r = parse("<!DOCTYPE html><html><head><title>No</title><script>if (a<b) x()</script></head><body>"
                           "<!-- <p>no</p> --><cite>Anna:</cite>\n<time>0:05</time>\n<p>Tom &amp; Jerry &lt;3 &#228;&nbsp;&euro;</p>"
                           "<script>document.title='<p>no</p>'</script><p><strong>Ben:</strong> Second <a href=\"http://x.invalid\">link</a>,<br>goes on.</p>"
                           "<p>Anna: Third.</p><p>Ben: Fourth.</p></body></html>");
    QCOMPARE(r.format, Html);
    QVERIFY(!r.timed);
    QCOMPARE(r.blocks.size(), 4);
    QCOMPARE(r.blocks.at(0).speaker, QStringLiteral("Anna"));
    QCOMPARE(r.blocks.at(0).text, QStringLiteral("Tom & Jerry <3 \u00e4 \u20ac"));
    QCOMPARE(r.blocks.at(1).speaker, QStringLiteral("Ben"));
    QCOMPARE(r.blocks.at(1).text, QStringLiteral("Second link, goes on."));
    QCOMPARE(r.blocks.at(0).startMs, qint64(-1));
    // A comparison in a script, a head without an end, an element that is never closed
    QCOMPARE(allText(parse("<body><script>for(i=0;i<a.length;i++){x()}</script><p>Hello world.</p></body>")), QStringLiteral("Hello world."));
    QCOMPARE(allText(parse("<html><head><title>T</title><body><p>Hello world.</p>")), QStringLiteral("Hello world."));
    QCOMPARE(allText(parse("<p>One.</p><button>Two.<p>Three.</p>")), QStringLiteral("One. Two. Three."));
}

void TranscriptTest::text_paragraphs()
{
    const Result r = parse("Heading\n\nThis line is long enough to be one that was broken in the middle of\nIts sentence.\n\nNew one\nnext line goes on.\n");
    QCOMPARE(r.format, Text);
    QCOMPARE(r.blocks.size(), 3);
    QCOMPARE(r.blocks.at(1).text, QStringLiteral("This line is long enough to be one that was broken in the middle of Its sentence."));
    QCOMPARE(r.blocks.at(2).text, QStringLiteral("New one next line goes on."));
}

void TranscriptTest::markupIsText()
{
    QCOMPARE(allText(parse("1\n00:00:01,000 --> 00:00:02,000\nI <3 you, a < b & c > d &unknown; &#0; &#x1F600;\n")),
             QStringLiteral("I <3 you, a < b & c > d &unknown; &#0; ") + QString::fromUtf8("\xF0\x9F\x98\x80"));
}

void TranscriptTest::wrongContent()
{
    QCOMPARE(parse("<html><body><h1>Please log in</h1></body></html>", Vtt).error, WebPage);
    QCOMPARE(parse("%PDF-1.4 x").error, NotText);
    QCOMPARE(parse(QByteArray("abc\0def\1\2\3", 10)).error, NotText);
    QCOMPARE(parse(QByteArray(MaxBytes + 1, 'a')).error, TooLarge);
    // The content decides, not what was announced
    QCOMPARE(parse(Srt1, Json).format, Srt);
    QCOMPARE(parse("An arrow --> in a text.").format, Text);
}

void TranscriptTest::speakers_onlyRepeatedNames()
{
    const Result once = parse("Attention: this is important.\n\nMore.");
    QCOMPARE(once.blocks.at(0).text, QStringLiteral("Attention: this is important."));
    QVERIFY(once.blocks.at(0).speaker.isEmpty());
    const Result r = parse("1\n00:00:01,000 --> 00:00:02,000\nSpeaker 1: Hello.\n\n2\n00:00:02,000 --> 00:00:03,000\nGoes on.\n\n"
                           "3\n00:00:03,000 --> 00:00:04,000\nSpeaker 0: Yes: no.\n\n4\n00:00:04,000 --> 00:00:05,000\nSpeaker 0: Ok.\n\n"
                           "5\n00:00:05,000 --> 00:00:06,000\nSpeaker 1: Bye.\n");
    QCOMPARE(r.blocks.size(), 3);
    QCOMPARE(r.blocks.at(0).speaker, QStringLiteral("Speaker 1"));
    QCOMPARE(r.blocks.at(0).text, QStringLiteral("Hello. Goes on."));
    QCOMPARE(r.blocks.at(1).text, QStringLiteral("Yes: no. Ok."));
}

void TranscriptTest::blocks_longCue()
{
    QString text;
    for (int i = 0; i < 60; ++i) {
        text += QStringLiteral("This is sentence number %1 of them. ").arg(i, 2, 10, QLatin1Char('0'));
    }
    const Result r = parse("WEBVTT\n\n00:00.000 --> 01:00.000\n" + text.toUtf8() + "\n");
    QVERIFY(r.blocks.size() >= 5);
    QCOMPARE(allText(r), text.trimmed());
    for (int i = 0; i < r.blocks.size(); ++i) {
        QVERIFY(r.blocks.at(i).text.size() <= 450);
        QVERIFY(r.blocks.at(i).text.endsWith(QLatin1Char('.')));
        QVERIFY(i == 0 || r.blocks.at(i).startMs > r.blocks.at(i - 1).startMs);
    }
    QVERIFY(r.blocks.last().startMs < 60000);
    // One word without an end, surrogates at the cut
    const QString smiles = QString::fromUtf8("\xF0\x9F\x98\x80").repeated(1000);
    const Result s = parse(smiles.toUtf8());
    QString joined;
    for (int i = 0; i < s.blocks.size(); ++i) {
        QVERIFY(!s.blocks.at(i).text.at(0).isLowSurrogate());
        joined += s.blocks.at(i).text;
    }
    QCOMPARE(joined, smiles);
}

void TranscriptTest::blocks_pauseAndMinute()
{
    const Result r = parse("1\n00:00:00,000 --> 00:00:02,000\nand so\n\n2\n00:00:02,000 --> 00:00:03,000\non\n\n"
                           "3\n00:00:10,000 --> 00:00:59,000\nafter music\n\n4\n00:01:00,000 --> 00:01:09,000\nnear\n\n5\n00:01:11,000 --> 00:01:12,000\nfar\n");
    QCOMPARE(r.blocks.size(), 3);
    QCOMPARE(r.blocks.at(0).text, QStringLiteral("and so on"));
    QCOMPARE(r.blocks.at(1).text, QStringLiteral("after music near"));
    QCOMPARE(r.blocks.at(2).startMs, qint64(71000));
}

// (478) After three sentences a new paragraph, but not after three very short ones
void TranscriptTest::blocks_threeSentences()
{
    QByteArray cues = "WEBVTT\n\n";
    for (int i = 0; i < 9; ++i) {
        cues += "00:0" + QByteArray::number(i) + ".000 --> 00:0" + QByteArray::number(i) + ".900\nThis one has about fifty characters, nearly " + QByteArray::number(i) + ".\n\n";
    }
    const Result r = parse(cues);
    QCOMPARE(r.blocks.size(), 3);
    QCOMPARE(r.blocks.at(1).startMs, qint64(3000));
    QCOMPARE(parse("WEBVTT\n\n00:01.000 --> 00:02.000\nYes. Right. Exactly. Good.\n").blocks.size(), 1);
    // Without times: a paragraph of the author stays whole unless it is long; nothing is lost
    QCOMPARE(parse("One sentence here. Another one. And a third. And a fourth. And five.").blocks.size(), 1);
    QString text;
    for (int i = 0; i < 8; ++i) {
        text += QStringLiteral("This sentence number %1 has about sixty characters in all of it. ").arg(i);
    }
    const Result s = parse(text.toUtf8());
    QVERIFY(s.blocks.size() >= 2);
    QCOMPARE(allText(s), text.trimmed());
    QVERIFY(s.blocks.last().text.size() >= 100);
}

void TranscriptTest::blockAt_position()
{
    const Result r = parse("1\n00:00:10,000 --> 00:00:12,000\nA.\n\n2\n00:00:20,000 --> 00:00:22,000\nB.\n");
    QCOMPARE(blockAt(r, 0), -1);
    QCOMPARE(blockAt(r, 9999), -1);
    QCOMPARE(blockAt(r, 10000), 0);
    QCOMPARE(blockAt(r, 19999), 0);
    QCOMPARE(blockAt(r, 20000), 1);
    QCOMPARE(blockAt(r, 99999999), 1);
    QCOMPARE(blockAt(parse("Text."), 5000), -1);
    // A long cue with another one inside
    QByteArray talk;
    for (int i = 0; i < 40; ++i) {
        talk += "Anna goes on with sentence " + QByteArray::number(i) + ". ";
    }
    const Result o = parse("WEBVTT\n\n00:00.000 --> 01:40.000\n<v Anna>" + talk + "\n\n00:10.000 --> 00:12.000\n<v Ben>Yes.\n");
    for (int i = 1; i < o.blocks.size(); ++i) {
        QVERIFY(o.blocks.at(i).startMs >= o.blocks.at(i - 1).startMs);
    }
    QCOMPARE(speakers(o).size(), 2);
}

// Files made to be slow: five megabytes of tags, names or open scripts
void TranscriptTest::fit_lengthOfTheEpisode()
{
    const qint64 minute = 60000;
    QCOMPARE(int(fitOf(0, 10 * minute)), int(FitUnknown));
    QCOMPARE(int(fitOf(5 * minute, 0)), int(FitUnknown));
    QCOMPARE(int(fitOf(10 * minute, 10 * minute)), int(Fits));
    QCOMPARE(int(fitOf(9 * minute, 10 * minute)), int(Fits));       // music at the end
    QCOMPARE(int(fitOf(5 * minute, 10 * minute)), int(TooShort));
    QCOMPARE(int(fitOf(100 * minute, 120 * minute)), int(TooShort));
    QCOMPARE(int(fitOf(121 * minute, 120 * minute)), int(Fits));    // another advertisement
    QCOMPARE(int(fitOf(130 * minute, 120 * minute)), int(TooLong));
}

// What Speech Note exports as plain text: everything in one line
void TranscriptTest::oneLongLine()
{
    QByteArray text;
    for (int i = 0; i < 40; ++i) {
        text += "Das ist der Satz mit der Nummer " + QByteArray::number(i) + ", und er ist nicht zu lang. ";
    }
    const Result r = parse(text, Text);
    QCOMPARE(int(r.error), int(NoError));
    QVERIFY(!r.timed);
    QVERIFY(r.blocks.size() >= 5);
    for (int i = 0; i < r.blocks.size(); ++i) {
        QVERIFY(r.blocks.at(i).text.size() <= 450);
        QVERIFY(r.blocks.at(i).text.endsWith(QLatin1Char('.')));
    }
}

void TranscriptTest::hugeInputsStayFast()
{
    const char *const pieces[] = { "<v Anna", "<script>", "<p>a", "&amp", "Anna: b\n\n", "{\\an", "<", "a ", "00:00:01,000 --> 00:00:02,000\nx\n\n", "[{", "<!--", "Ab: ", "<head>", "<head><body>", "<button>", "<time>", "<script></script>" };
    for (unsigned i = 0; i < sizeof(pieces) / sizeof(pieces[0]); ++i) {
        const QByteArray one(pieces[i]);
        const QByteArray data = one.repeated((MaxBytes - 100) / one.size());
        QElapsedTimer clock;
        clock.start();
        parse(data);
        parse("WEBVTT\n\n00:00.000 --> 00:01.000\n" + data);
        parse(data, Html);
        parse("1\n00:00:01,000 --> 00:00:02,000\n<v" + QByteArray(one).replace('a', ' ').repeated(MaxBytes / one.size() / 2) + "<b>");
        QVERIFY2(clock.elapsed() < 20000, qPrintable(QStringLiteral("%1: %2 ms").arg(QString::fromLatin1(one)).arg(clock.elapsed())));
        qDebug("%-12s %lld ms", one.left(12).simplified().constData(), clock.elapsed());
    }
}

void TranscriptTest::testdata_files()
{
    const QByteArray srt = file(QStringLiteral("episode1.de.srt"));
    NEED(srt);
    const QString expected = allText(parse(srt, Srt));
    QVERIFY(expected.contains(QStringLiteral("\u00e4, \u00f6, \u00fc und \u00df \u2013 und einen Zeilenumbruch")));
    QVERIFY(expected.contains(QStringLiteral("Kursiver Text und fetter Text")));
    const char *const same[] = { "episode1.de.crlf-bom.srt", "episode1.de.no-final-newline.srt", "episode13.de.utf16.srt" };
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(allText(parse(file(QString::fromLatin1(same[i])), Srt)), expected);
    }
    QVERIFY(allText(parse(file(QStringLiteral("episode14.de.latin1.srt")), Srt)).contains(QStringLiteral("\u00e4, \u00f6, \u00fc und \u00df")));
    const Result vtt = parse(file(QStringLiteral("episode2.de.vtt")), Vtt);
    QCOMPARE(speakers(vtt), QSet<QString>() << QStringLiteral("Anna") << QStringLiteral("Ben"));
    QCOMPARE(allText(vtt), allText(parse(file(QStringLiteral("episode3.de.json")), Json)));
    QCOMPARE(parse(file(QStringLiteral("episode2b.short-time.vtt")), Vtt).blocks.first().startMs, qint64(0));
    const char *const untimed[] = { "episode4.de.html", "episode5.de.txt" };
    for (int i = 0; i < 2; ++i) {
        const Result r = parse(file(QString::fromLatin1(untimed[i])));
        QCOMPARE(r.error, NoError);
        QVERIFY(!r.timed);
        QVERIFY(speakers(r).contains(QStringLiteral("Anna")) && speakers(r).contains(QStringLiteral("Ben")));
        QVERIFY(allText(r).contains(QStringLiteral("\u2013 und einen Zeilenumbruch")));
    }
    const QString entities = allText(parse(file(QStringLiteral("episode12.entities-script.html")), Html));
    QVERIFY(entities.contains(QStringLiteral("Tom & Jerry <3 \u00e4\u00f6\u00fc")));
    QVERIFY(!entities.contains(QStringLiteral("alert")) && !entities.contains(QStringLiteral("invalid")));
    QCOMPARE(parse(file(QStringLiteral("episode6.empty.srt")), Srt).error, Empty);
    QCOMPARE(parse(file(QStringLiteral("episode7.broken.srt")), Srt).error, Unreadable);
    QCOMPARE(parse(file(QStringLiteral("episode16.big.txt")), Text).error, TooLarge);
    QCOMPARE(parse(file(QStringLiteral("episode17.pdf"))).error, NotText);
    QCOMPARE(parse(file(QStringLiteral("lie.vtt")), Vtt).error, WebPage);
    QVERIFY(parse(file(QStringLiteral("episode15.long.srt")), Srt).blocks.size() > 300);
}

void TranscriptTest::real_files_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<bool>("timed");
    QTest::addColumn<int>("speakerCount");
    QTest::newRow("cre.vtt") << "cre.vtt" << true << 2;
    QTest::newRow("cre.json") << "cre.json" << true << 2;
    QTest::newRow("binaergewitter.vtt") << "binaergewitter.vtt" << true << 0;
    QTest::newRow("binaergewitter.json") << "binaergewitter.json" << true << 0;
    QTest::newRow("themadestages.vtt") << "themadestages.vtt" << true << 2;
    QTest::newRow("themadestages.json") << "themadestages.json" << true << 1;
    QTest::newRow("thinkpadmuseum.srt") << "thinkpadmuseum.srt" << true << 1;
    QTest::newRow("80000hours.txt") << "80000hours.txt" << false << 2;
    QTest::newRow("reelriders.html") << "reelriders.html" << false << 1;
    QTest::newRow("reelriders.vtt") << "reelriders.vtt" << true << 1;
    QTest::newRow("reelriders.srt") << "reelriders.srt" << true << 1;
    QTest::newRow("reelriders.json") << "reelriders.json" << true << 1;
    QTest::newRow("tpm027-whisper.srt") << "tpm027-whisper.srt" << true << 1;
    QTest::newRow("tpm027-whisper.vtt") << "tpm027-whisper.vtt" << true << 1;
    QTest::newRow("tpm027-whisper.json") << "tpm027-whisper.json" << true << 1;
    QTest::newRow("tpm027-whisper.txt") << "tpm027-whisper.txt" << false << 1;
    QTest::newRow("tpm027-speechnote.srt") << "tpm027-speechnote.srt" << true << 1;
}

void TranscriptTest::real_files()
{
    QFETCH(QString, name);
    QFETCH(bool, timed);
    QFETCH(int, speakerCount);
    const QByteArray data = file(QStringLiteral("real/") + name);
    NEED(data);
    const Result r = parse(data);
    QCOMPARE(r.error, NoError);
    QCOMPARE(r.timed, timed);
    QCOMPARE(suffixOf(r.format), name.section(QLatin1Char('.'), -1));
    int longest = 0;
    int full = 0;
    for (int i = 0; i < r.blocks.size(); ++i) {
        const TranscriptBlock &b = r.blocks.at(i);
        longest = qMax(longest, b.text.size());
        full += QString(QStringLiteral(".!?\"\u2026")).contains(b.text.at(b.text.size() - 1)) ? 1 : 0;
        QVERIFY(!b.text.contains(QLatin1String("-->")) && !b.text.contains(QLatin1String("<v")) && !b.text.contains(QLatin1String("&#")));
        QVERIFY(!timed || (b.startMs >= 0 && b.endMs >= b.startMs));
        QVERIFY(!timed || i == 0 || b.startMs >= r.blocks.at(i - 1).startMs);
    }
    qDebug("%s: %d blocks, longest %d, %d end a sentence, speakers: %s", qPrintable(name), r.blocks.size(), longest, full,
           qPrintable(QStringList(speakers(r).values()).join(QLatin1String(" | "))));
    QVERIFY(longest <= 900);
    if (speakerCount > 0) {
        QCOMPARE(speakers(r).size(), speakerCount);
    }
}

static TranscriptStore::Entry entryOf(const char *guid, TranscriptStore::Source source, Format format)
{
    TranscriptStore::Entry e;
    e.feedUrl = QStringLiteral("https://e.org/feed");
    e.guid = QString::fromLatin1(guid);
    e.source = source;
    e.format = format;
    e.url = QStringLiteral("https://e.org/t");
    e.language = QStringLiteral("de");
    e.etag = QStringLiteral("\"x\"");
    return e;
}

static const QString FeedUrl = QStringLiteral("https://e.org/feed");

void TranscriptTest::store_saveReadRemove()
{
    QTemporaryDir dir;
    const QString folder = dir.path() + QStringLiteral("/transcripts");
    TranscriptStore store(folder);
    QVERIFY(store.open());
    QVERIFY(!store.contains(FeedUrl, QStringLiteral("a")));
    QVERIFY(store.save(entryOf("a", TranscriptStore::Feed, Vtt), "WEBVTT 1"));
    QVERIFY(store.save(entryOf("b", TranscriptStore::Manual, Srt), "own"));
    QCOMPARE(store.data(FeedUrl, QStringLiteral("a")), QByteArray("WEBVTT 1"));
    // Loaded again in another format: the old file goes
    QVERIFY(store.save(entryOf("a", TranscriptStore::Feed, Json), "{}"));
    QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 3);

    TranscriptStore again(folder);
    QVERIFY(again.open());
    QCOMPARE(again.count(), 2);
    const TranscriptStore::Entry e = again.entry(FeedUrl, QStringLiteral("a"));
    QCOMPARE(e.format, Json);
    QCOMPARE(e.source, TranscriptStore::Feed);
    QCOMPARE(e.etag, QStringLiteral("\"x\""));
    QVERIFY(e.added > 0);
    QCOMPARE(again.entry(FeedUrl, QStringLiteral("b")).source, TranscriptStore::Manual);
    QCOMPARE(again.bytes(TranscriptStore::Manual), qint64(3));
    QVERIFY(again.remove(FeedUrl, QStringLiteral("a")));
    QVERIFY(again.remove(FeedUrl, QStringLiteral("a")));
    QVERIFY(!again.contains(FeedUrl, QStringLiteral("a")));
    QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 2);
    // A file deleted from outside: the entry is gone
    QVERIFY(QFile::remove(folder + QLatin1Char('/') + again.entry(FeedUrl, QStringLiteral("b")).file));
    QVERIFY(again.open());
    QCOMPARE(again.count(), 0);
}

void TranscriptTest::store_ownWins()
{
    QTemporaryDir dir;
    TranscriptStore store(dir.path());
    QVERIFY(store.open());
    QVERIFY(store.save(entryOf("a", TranscriptStore::Feed, Srt), "feed"));
    QVERIFY(store.save(entryOf("a", TranscriptStore::Manual, Srt), "own"));
    QString error;
    QVERIFY(!store.save(entryOf("a", TranscriptStore::Feed, Srt), "feed 2", &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(store.data(FeedUrl, QStringLiteral("a")), QByteArray("own"));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 2);
    // Without the own one the feed's can be loaded again
    QVERIFY(store.remove(FeedUrl, QStringLiteral("a")));
    QVERIFY(store.save(entryOf("a", TranscriptStore::Feed, Srt), "feed 2"));
}

void TranscriptTest::store_lostManifest()
{
    QTemporaryDir dir;
    const QString manifest = dir.path() + QStringLiteral("/manifest.json");
    TranscriptStore store(dir.path());
    QVERIFY(store.open());
    QVERIFY(store.save(entryOf("own", TranscriptStore::Manual, Srt), "own"));
    QVERIFY(store.save(entryOf("fed", TranscriptStore::Feed, Vtt), "fed"));
    QFile f(manifest);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("{\"transcri");
    f.close();
    QVERIFY(!store.open());
    QVERIFY(QFile::exists(dir.path() + QStringLiteral("/manifest.broken.json")));
    QCOMPARE(store.count(), 0);
    QCOMPARE(store.entry(FeedUrl, QStringLiteral("own")).source, TranscriptStore::Manual);
    QCOMPARE(store.entry(FeedUrl, QStringLiteral("fed")).source, TranscriptStore::Feed);
    QCOMPARE(store.data(FeedUrl, QStringLiteral("own")), QByteArray("own"));
    QCOMPARE(store.removeUnused(QSet<QString>()), 0);
    QVERIFY(!store.save(entryOf("own", TranscriptStore::Feed, Srt), "feed"));
    // The app ended after the own file and before the manifest
    QVERIFY(store.save(entryOf("fed", TranscriptStore::Feed, Vtt), "fed"));
    QFile own(dir.path() + QLatin1Char('/') + TranscriptStore::key(FeedUrl, QStringLiteral("fed")) + QStringLiteral(".own.txt"));
    QVERIFY(own.open(QIODevice::WriteOnly));
    own.write("mine");
    own.close();
    QVERIFY(store.open());
    QCOMPARE(store.data(FeedUrl, QStringLiteral("fed")), QByteArray("mine"));
}

void TranscriptTest::store_feedMoved()
{
    QTemporaryDir dir;
    TranscriptStore store(dir.path());
    QVERIFY(store.open());
    QVERIFY(store.save(entryOf("a", TranscriptStore::Feed, Vtt), "a"));
    QVERIFY(store.save(entryOf("b", TranscriptStore::Manual, Srt), "b"));
    const QString moved = QStringLiteral("https://new.org/feed");
    TranscriptStore::Entry there = entryOf("b", TranscriptStore::Feed, Srt);
    there.feedUrl = moved;
    QVERIFY(store.save(there, "loaded"));
    // An own one without an entry, beside a loaded one with an entry
    QVERIFY(store.save(entryOf("c", TranscriptStore::Feed, Vtt), "loaded c"));
    QFile own(dir.path() + QLatin1Char('/') + TranscriptStore::key(FeedUrl, QStringLiteral("c")) + QStringLiteral(".own.srt"));
    QVERIFY(own.open(QIODevice::WriteOnly));
    own.write("own c");
    own.close();
    QVERIFY(store.open());
    QVERIFY(store.feedMoved(FeedUrl, moved, QStringList() << QStringLiteral("a") << QStringLiteral("c") << QStringLiteral("none")));
    QCOMPARE(store.data(moved, QStringLiteral("c")), QByteArray("own c"));
    QVERIFY(QFile::remove(dir.path() + QLatin1Char('/') + TranscriptStore::key(FeedUrl, QStringLiteral("c")) + QStringLiteral(".vtt")));
    QVERIFY(store.open());
    QCOMPARE(store.count(), 3);
    QCOMPARE(store.data(moved, QStringLiteral("a")), QByteArray("a"));
    QCOMPARE(store.data(moved, QStringLiteral("b")), QByteArray("b"));      // the own one wins
    QVERIFY(!store.contains(FeedUrl, QStringLiteral("a")));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 4);
}

void TranscriptTest::store_removeUnused()
{
    QTemporaryDir dir;
    TranscriptStore store(dir.path());
    QVERIFY(store.open());
    QVERIFY(store.save(entryOf("a", TranscriptStore::Feed, Vtt), "a"));
    QVERIFY(store.save(entryOf("b", TranscriptStore::Feed, Vtt), "b"));
    QVERIFY(store.save(entryOf("c", TranscriptStore::Manual, Vtt), "c"));
    QCOMPARE(store.removeUnused(QSet<QString>() << TranscriptStore::key(FeedUrl, QStringLiteral("a"))), 1);
    QVERIFY(store.open());
    QVERIFY(store.contains(FeedUrl, QStringLiteral("a")));
    QVERIFY(!store.contains(FeedUrl, QStringLiteral("b")));
    QVERIFY(store.contains(FeedUrl, QStringLiteral("c")));
}

void TranscriptTest::store_writeFails()
{
    QTemporaryDir dir;
    QFile blocker(dir.path() + QStringLiteral("/transcripts"));
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    TranscriptStore store(blocker.fileName());
    store.open();
    QString error;
    QVERIFY(!store.save(entryOf("a", TranscriptStore::Feed, Vtt), "a", &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(store.count(), 0);
}

// --- (474) Search ---

void TranscriptTest::search_fold()
{
    using TranscriptText::fold;
    QCOMPARE(fold(QString::fromUtf8("M\u00fcller  Stra\u00dfe\nCAF\u00c9")), QStringLiteral("mueller strasse cafe"));
    QCOMPARE(fold(QString::fromUtf8("Mu\u0308ller")), QStringLiteral("mueller"));
    QCOMPARE(fold(QString::fromUtf8("don\u2019t \u201eso\u201c \u2013 ab\u00adc")), QStringLiteral("don't \"so\" - abc"));
    QCOMPARE(fold(QStringLiteral("  a ")), QStringLiteral("a "));
    QCOMPARE(fold(QString::fromUtf8("\uD55C\uAE00")), QString::fromUtf8("\uD55C\uAE00"));      // Korean stays
    QCOMPARE(fold(QString()), QString());
    QVector<int> positions;
    const QString text = QString::fromUtf8("a \u00e4  b");
    QCOMPARE(fold(text, &positions), QStringLiteral("a ae b"));
    QCOMPARE(positions, QVector<int>() << 0 << 1 << 2 << 2 << 3 << 5);
}

void TranscriptTest::search_markAndExcerpt()
{
    using namespace TranscriptText;
    const QString red = QStringLiteral("red");
    const auto marked = [&](const char *text, const char *term) {
        return markup(QString::fromUtf8(text), fold(QString::fromUtf8(term)), red).replace(QStringLiteral("<b><font color=\"red\">"),
                                                                                         QStringLiteral("["))
                .replace(QStringLiteral("</font></b>"), QStringLiteral("]"));
    };
    QCOMPARE(marked("Herr M\u00fcller, MUELLER", "mueller"), QString::fromUtf8("Herr [M\u00fcller], [MUELLER]"));
    QCOMPARE(marked("Mu\u0308ller!", "m\u00fcller"), QString::fromUtf8("[Mu\u0308ller]!"));
    QCOMPARE(marked("cafe\u0301 au", "cafe"), QString::fromUtf8("[cafe\u0301] au"));
    QCOMPARE(marked("a  b\nc", "b c"), QStringLiteral("a  [b\nc]"));
    QCOMPARE(marked("<i>x</i> & x", "x"), QStringLiteral("&lt;i&gt;[x]&lt;/i&gt; &amp; [x]"));
    QCOMPARE(marked("nothing", ""), QStringLiteral("nothing"));
    QCOMPARE(marked("aaa", "aa"), QStringLiteral("[aa]a"));

    QString text;
    for (int i = 0; i < 100; ++i) {
        text += QStringLiteral("word%1 ").arg(i);
    }
    const QString piece = excerpt(text, QStringLiteral("word50"));
    QVERIFY2(piece.startsWith(QStringLiteral("\u2026 word")) && piece.endsWith(QStringLiteral(" \u2026")), qPrintable(piece));
    QVERIFY(piece.contains(QStringLiteral(" word50 ")) && piece.size() < 200);
    QCOMPARE(excerpt(QStringLiteral("short word"), QStringLiteral("word")), QStringLiteral("short word"));
}

namespace {
void put(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly) && f.write(data) == data.size());
}
const char *const Talk = "WEBVTT\n\n00:01.000 --> 00:04.000\n<v Anna>Hello from the harbor.\n\n"
                         "00:05.000 --> 00:08.000\n<v Ben>The M\xC3\xBCller boat.\n\n01:10.000 --> 01:14.000\n<v Anna>Harbor again.\n";
}

void TranscriptTest::search_indexFiles()
{
    QTemporaryDir dir;
    const QString path = dir.path() + QStringLiteral("/a.vtt");
    const QString folder = dir.path() + QStringLiteral("/idx");
    const QString key = QStringLiteral("k1");
    put(path, Talk);
    const TranscriptIndex index(folder);
    const QByteArray folded = "hello from the harbor.\nthe mueller boat.\nharbor again.\n";
    QCOMPARE(index.folded(key, path, Vtt), folded);
    const QString file = folder + QStringLiteral("/k1.idx");
    QVERIFY(QFile::exists(file));
    QCOMPARE(index.folded(key, path, Vtt), folded);
    // Another original, a damaged file, none at all: made anew
    put(path, QByteArray(Talk) + "\n02:10.000 --> 02:14.000\n<v Ben>Bye.\n");
    QCOMPARE(index.folded(key, path, Vtt), folded + "bye.\n");
    QFile f(file);
    QVERIFY(f.open(QIODevice::ReadWrite));
    f.resize(f.size() - 7);
    f.close();
    QCOMPARE(index.folded(key, path, Vtt), folded + "bye.\n");
    put(file, "xx");
    QCOMPARE(index.folded(key, path, Vtt), folded + "bye.\n");
    QCOMPARE(TranscriptIndex().folded(key, path, Vtt), folded + "bye.\n");
    // Not a transcript: no text, and that is remembered as well
    put(path, "");
    QCOMPARE(index.folded(key, path, Vtt), QByteArray());
    QCOMPARE(index.folded(key, path, Vtt), QByteArray());
    QCOMPARE(index.folded(key, dir.path() + QStringLiteral("/gone.vtt"), Vtt), QByteArray());
    index.removeOthers(QSet<QString>() << key);
    QVERIFY(QFile::exists(file));
    index.removeOthers(QSet<QString>());
    QVERIFY(!QFile::exists(file));
}

void TranscriptTest::search_all()
{
    QTemporaryDir dir;
    QList<TranscriptSearcher::Item> items;
    for (int i = 0; i < 60; ++i) {
        TranscriptSearcher::Item item;
        item.episodeId = 100 + i;
        item.key = QStringLiteral("k%1").arg(i);
        item.path = dir.path() + QStringLiteral("/%1.vtt").arg(i);
        item.format = Vtt;
        QByteArray text = Talk;
        if (i == 5) {
            for (int n = 0; n < 50; ++n) {
                text += "\n" + QByteArray::number(10 + n) + ":10.000 --> " + QByteArray::number(10 + n) + ":14.000\n<v X"
                        + QByteArray::number(n) + ">Rare word.\n";
            }
        }
        put(item.path, text);
        items << item;
    }
    TranscriptSearcher searcher(TranscriptIndex(dir.path() + QStringLiteral("/idx")));
    QSignalSpy found(&searcher, SIGNAL(finished(TranscriptHitsPtr)));
    const auto search = [&](const QString &term) {
        found.clear();
        const int number = searcher.start(term, items);
        found.wait(10000);
        const TranscriptHitsPtr hits = found.value(0).value(0).value<TranscriptHitsPtr>();
        return hits && hits->number == number ? hits : TranscriptHitsPtr(new TranscriptHits);
    };
    TranscriptHitsPtr hits = search(QStringLiteral(" HARBOR "));
    QCOMPARE(hits->list.size(), int(TranscriptSearcher::MaxEpisodes));
    QVERIFY(hits->more);
    QCOMPARE(hits->list.first().episodeId, qint64(100));
    QCOMPARE(hits->list.first().count, 2);
    QCOMPARE(hits->list.first().passages.at(1).row, 2);
    QCOMPARE(hits->list.first().passages.at(1).startMs, qint64(70000));
    QCOMPARE(hits->list.first().passages.at(1).text, QStringLiteral("Harbor again."));
    hits = search(QStringLiteral("rare"));
    QCOMPARE(hits->list.size(), 1);
    QCOMPARE(hits->searched, 60);
    QCOMPARE(hits->list.first().count, 50);
    QCOMPARE(hits->list.first().passages.size(), int(TranscriptSearcher::MaxPassages));
    QVERIFY(search(QStringLiteral("harbor. the"))->list.isEmpty());     // not across paragraphs
    QVERIFY(search(QStringLiteral("  "))->list.isEmpty());
    // An outdated search says nothing
    found.clear();
    searcher.start(QStringLiteral("harbor"), items);
    const int last = searcher.start(QStringLiteral("rare"), items);
    QTRY_COMPARE(found.size(), 1);
    QCOMPARE(found.first().first().value<TranscriptHitsPtr>()->number, last);
    searcher.start(QStringLiteral("harbor"), items);
    searcher.stop();
    QTest::qWait(200);
    QCOMPARE(found.size(), 1);
    // A transcript that is gone meanwhile
    QFile::remove(items.at(5).path);
    QVERIFY(search(QStringLiteral("rare"))->list.isEmpty());
}

QTEST_GUILESS_MAIN(TranscriptTest)
#include "tst_transcripttest.moc"
