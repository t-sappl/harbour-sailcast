// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcript.h"

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTextCodec>
#include <QUrl>

#include <algorithm>

#include "feedparser.h"

namespace {

const int BlockTarget = 200;        // a block ends at the first end of a sentence after this
const int BlockSentences = 3;       // (478) ... or after so many sentences, when they are not very short
const int BlockLeast = 120;
const int BlockLimit = 450;         // ... or here at the latest
const qint64 PauseMs = 5000;        // a longer pause (music) starts a new block
const qint64 BlockMs = 60000;       // a block is not longer than about a minute

// --- Characters and sentences ----------------------------------------------

bool isClosing(QChar c)
{
    return c == QLatin1Char('"') || c == QLatin1Char('\'') || c == QLatin1Char(')') || c == QLatin1Char(']')
            || c == QChar(0x201C) || c == QChar(0x201D) || c == QChar(0x2019) || c == QChar(0x00BB)
            || c == QChar(0x00AB) || c == QChar(0x2039) || c == QChar(0x203A);
}

bool isWideStop(QChar c)
{
    return c == QChar(0x3002) || c == QChar(0xFF01) || c == QChar(0xFF1F);  // Chinese, Japanese
}

bool isStop(QChar c)
{
    return c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?') || c == QChar(0x2026) || isWideStop(c);
}

bool endsSentence(const QString &text)
{
    int i = text.size() - 1;
    while (i >= 0 && isClosing(text.at(i))) {
        --i;
    }
    return i >= 0 && isStop(text.at(i));
}

// Is there an end of a sentence right before position pos?
bool sentenceBreakBefore(const QString &text, int pos)
{
    if (pos <= 0 || pos >= text.size()) {
        return false;
    }
    if (isWideStop(text.at(pos - 1))) {
        return true;
    }
    if (!text.at(pos - 1).isSpace() || text.at(pos).isLower()) {
        return false;
    }
    int i = pos - 2;
    while (i >= 0 && isClosing(text.at(i))) {
        --i;
    }
    return i >= 0 && isStop(text.at(i));
}

// Start positions of the pieces of a long text (at ends of sentences, else at a space)
QList<int> pieceStarts(const QString &text)
{
    QList<int> starts;
    starts.append(0);
    int from = 0;
    while (text.size() - from > BlockLimit) {
        int cut = -1;
        for (int i = from + BlockTarget; i <= from + BlockLimit; ++i) {
            if (sentenceBreakBefore(text, i)) {
                cut = i;
                break;
            }
        }
        for (int i = from + BlockLimit; cut < 0 && i > from + BlockTarget; --i) {
            if (text.at(i - 1).isSpace()) {
                cut = i;
            }
        }
        if (cut < 0) {
            cut = from + BlockLimit;
            if (text.at(cut).isLowSurrogate()) {
                --cut;
            }
        }
        starts.append(cut);
        from = cut;
    }
    return starts;
}

bool isWide(QChar c)
{
    return c.unicode() >= 0x2E80 && c.unicode() < 0xA4D0;
}

void appendText(QString &target, const QString &text)
{
    if (!target.isEmpty() && !text.isEmpty() && !(isWide(target.at(target.size() - 1)) && isWide(text.at(0)))) {
        target += QLatin1Char(' ');
    }
    target += text;
}

// --- Markup ----------------------------------------------------------------

QString decodeEntities(const QString &text)
{
    if (!text.contains(QLatin1Char('&'))) {
        return text;
    }
    QString out;
    out.reserve(text.size());
    int i = 0;
    while (i < text.size()) {
        if (text.at(i) != QLatin1Char('&')) {
            out += text.at(i++);
            continue;
        }
        int end = i + 1;
        while (end < text.size() && end - i <= 12 && text.at(end) != QLatin1Char(';')) {
            ++end;
        }
        uint code = 0;
        if (end < text.size() && end > i + 1 && text.at(end) == QLatin1Char(';')) {
            const QString name = text.mid(i + 1, end - i - 1);
            if (name.startsWith(QLatin1Char('#'))) {
                const bool hex = name.size() > 1 && name.at(1).toLower() == QLatin1Char('x');
                code = hex ? name.mid(2).toUInt(nullptr, 16) : name.mid(1).toUInt();
            } else if (name == QLatin1String("amp")) {
                code = '&';
            } else if (name == QLatin1String("lt")) {
                code = '<';
            } else if (name == QLatin1String("gt")) {
                code = '>';
            } else if (name == QLatin1String("quot")) {
                code = '"';
            } else if (name == QLatin1String("apos")) {
                code = '\'';
            } else {
                code = uint(FeedParser::entityCode(name.toLatin1()));
            }
        }
        const bool valid = code == 9 || code == 10 || (code >= 0x20 && code <= 0xD7FF)
                || (code >= 0xE000 && code <= 0x10FFFF);
        if (!valid) {
            out += text.at(i++);
            continue;
        }
        if (code > 0xFFFF) {
            out += QChar(QChar::highSurrogate(code));
            out += QChar(QChar::lowSurrogate(code));
        } else {
            out += QChar(ushort(code));
        }
        i = end + 1;
    }
    return out;
}

// One line: white space to single spaces, no control characters
QString tidy(const QString &text)
{
    QString out;
    out.reserve(text.size());
    bool space = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c.isSpace()) {
            space = true;
            continue;
        }
        if (c.unicode() < 0x20 || (c.unicode() >= 0x7F && c.unicode() < 0xA0) || c == QChar(0xFEFF)
                || c == QChar(0x00AD) || c == QChar(0x200B)) {
            continue;
        }
        if (space && !out.isEmpty()) {
            out += QLatin1Char(' ');
        }
        space = false;
        out += c;
    }
    return out;
}

// Text of a cue: only the known tags go, "a < b" and "<3" stay
QString cueText(const QString &raw)
{
    QString text = raw;
    if (text.contains(QLatin1Char('<'))) {
        static const QRegularExpression tags(QStringLiteral(
            "</?(?:i|b|u|s|c|v|em|strong|span|font|lang|ruby|rt|p|br)(?:[.\\s/][^<>]*)?>|<\\d{1,3}:[\\d:.]+>"),
            QRegularExpression::CaseInsensitiveOption);
        text.replace(tags, QString());
    }
    if (text.contains(QLatin1String("{\\"))) {
        static const QRegularExpression styles(QStringLiteral("\\{\\\\[^{}]*\\}"));     // {\an8}
        text.replace(styles, QString());
    }
    return tidy(decodeEntities(text));
}

// HTML to paragraphs: an empty line between block elements, a line break for <br>. Scripts,
// styles, the head and <time> are left out. One pass, nothing is loaded.
QString htmlToText(const QString &html)
{
    static const QSet<QString> skipped = QSet<QString>()
            << QStringLiteral("script") << QStringLiteral("style") << QStringLiteral("head")
            << QStringLiteral("time") << QStringLiteral("noscript") << QStringLiteral("template")
            << QStringLiteral("svg") << QStringLiteral("button");
    static const QSet<QString> inlineTags = QSet<QString>()
            << QStringLiteral("a") << QStringLiteral("b") << QStringLiteral("i") << QStringLiteral("u")
            << QStringLiteral("s") << QStringLiteral("em") << QStringLiteral("strong") << QStringLiteral("span")
            << QStringLiteral("small") << QStringLiteral("sup") << QStringLiteral("sub") << QStringLiteral("mark")
            << QStringLiteral("cite") << QStringLiteral("q") << QStringLiteral("code") << QStringLiteral("font")
            << QStringLiteral("abbr") << QStringLiteral("img") << QStringLiteral("wbr");
    QString out;
    out.reserve(html.size());
    QString skipUntil;      // inside an element that is left out
    QSet<QString> gone;     // not in the rest of the text: searched for only once
    const auto find = [&html, &gone](const QString &what, int from) {
        const int found = gone.contains(what) ? -1 : html.indexOf(what, from, Qt::CaseInsensitive);
        if (found < 0) {
            gone.insert(what);
        }
        return found;
    };
    int i = 0;
    while (i < html.size()) {
        if (!skipUntil.isEmpty()) {
            // Only its end counts, "i<a.length" in a script is no tag. A head may have no end
            int end = find(QLatin1String("</") + skipUntil, i);
            if (skipUntil == QLatin1String("head")) {
                const int body = find(QStringLiteral("<body"), i);
                end = body >= 0 && (end < 0 || body < end) ? body : end;
            }
            if (end < 0 && skipUntil != QLatin1String("script") && skipUntil != QLatin1String("style")) {
                end = i;        // never closed: nothing is left out
            }
            skipUntil.clear();
            if (end < 0) {
                break;
            }
            i = end;
            continue;
        }
        const QChar c = html.at(i);
        const bool tag = c == QLatin1Char('<') && i + 1 < html.size()
                && (html.at(i + 1).isLetter() || html.at(i + 1) == QLatin1Char('/') || html.at(i + 1) == QLatin1Char('!')
                    || html.at(i + 1) == QLatin1Char('?'));
        if (!tag) {
            // A line break in the source is only a space
            out += c.isSpace() ? QChar(QLatin1Char(' ')) : c;
            ++i;
            continue;
        }
        if (html.midRef(i, 4) == QLatin1String("<!--")) {
            const int end = html.indexOf(QLatin1String("-->"), i + 4);
            i = end < 0 ? html.size() : end + 3;
            continue;
        }
        int nameStart = i + 1;
        const bool closing = html.at(nameStart) == QLatin1Char('/');
        if (closing) {
            ++nameStart;
        }
        int nameEnd = nameStart;
        while (nameEnd < html.size() && html.at(nameEnd).isLetterOrNumber()) {
            ++nameEnd;
        }
        const QString name = html.mid(nameStart, qMin(nameEnd - nameStart, 20)).toLower();
        const int end = html.indexOf(QLatin1Char('>'), nameEnd);
        i = end < 0 ? html.size() : end + 1;
        if (skipped.contains(name)) {
            if (!closing && end > 0 && html.at(end - 1) != QLatin1Char('/')) {
                skipUntil = name;
            }
        } else if (name == QLatin1String("br")) {
            out += QLatin1Char('\n');
        } else if (!inlineTags.contains(name)) {
            out += QLatin1String("\n\n");
        }
    }
    return decodeEntities(out);
}

// --- Times -----------------------------------------------------------------

// "1:02:05.500", "00:04,2", "12.5" -> milliseconds; -1 = not a time
qint64 clockMs(const QString &text)
{
    const QStringList parts = text.trimmed().split(QLatin1Char(':'));
    if (parts.size() > 3) {
        return -1;
    }
    double total = 0;
    for (int i = 0; i < parts.size(); ++i) {
        const bool last = i == parts.size() - 1;
        QString part = parts.at(i);
        if (last) {
            part.replace(QLatin1Char(','), QLatin1Char('.'));
        }
        for (int k = 0; k < part.size(); ++k) {
            if (!((part.at(k) >= QLatin1Char('0') && part.at(k) <= QLatin1Char('9')) || (last && part.at(k) == QLatin1Char('.')))) {
                return -1;
            }
        }
        bool ok = false;
        const double value = part.toDouble(&ok);
        if (!ok || value > 1000000 || (i > 0 && value >= 60)) {
            return -1;
        }
        total = total * 60 + value;
    }
    return total > 1000000 ? -1 : qint64(total * 1000.0 + 0.5);     // eleven days are no episode
}

qint64 jsonMs(const QJsonValue &value)
{
    if (value.isDouble()) {
        const double seconds = value.toDouble();
        return seconds >= 0 && seconds < 1000000 ? qint64(seconds * 1000.0 + 0.5) : -1;
    }
    return value.isString() ? clockMs(value.toString()) : -1;
}

// --- Speakers --------------------------------------------------------------

// "tim-pritlove" -> "Tim Pritlove"; names with capitals or spaces stay as they are
QString speakerName(const QString &raw)
{
    const QString name = tidy(raw).left(80);
    if (name.contains(QLatin1Char(' ')) || name != name.toLower()
            || !(name.contains(QLatin1Char('-')) || name.contains(QLatin1Char('_')))) {
        return name;
    }
    QString out;
    bool start = true;
    for (int i = 0; i < name.size(); ++i) {
        const QChar c = name.at(i);
        if (c == QLatin1Char('-') || c == QLatin1Char('_')) {
            if (!out.isEmpty() && !start) {
                out += QLatin1Char(' ');
            }
            start = true;
            continue;
        }
        out += start ? c.toUpper() : c;
        start = false;
    }
    return out.trimmed();
}

// "Christian: Hello" -> length of "Christian" (0 = the text does not start like this)
int speakerPrefix(const QString &text)
{
    const int colon = text.left(42).indexOf(QLatin1Char(':'));
    if (colon < 1 || !(text.at(0).isUpper() || text.at(0).isTitleCase())
            || (colon + 1 < text.size() && !text.at(colon + 1).isSpace())) {
        return 0;
    }
    int words = 1;
    for (int i = 0; i < colon; ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char(' ')) {
            ++words;
        } else if (c == QLatin1Char(',') || c == QLatin1Char('!') || c == QLatin1Char('?') || c == QLatin1Char(';')) {
            return 0;
        }
    }
    return words <= 4 ? colon : 0;
}

// Names in front of the text ("Anna: ..."), when the file has no speakers of its own. Only
// names that come more than once: "Attention: ..." is no speaker. Without a name the speaker
// before goes on.
void takeSpeakersFromText(QList<TranscriptBlock> &cues)
{
    QHash<QString, int> names;
    for (int i = 0; i < cues.size(); ++i) {
        if (!cues.at(i).speaker.isEmpty()) {
            return;
        }
        const int length = speakerPrefix(cues.at(i).text);
        if (length > 0) {
            ++names[cues.at(i).text.left(length)];
        }
    }
    int uses = 0;
    for (QHash<QString, int>::iterator it = names.begin(); it != names.end();) {
        if (it.value() < 2) {
            it = names.erase(it);
        } else {
            uses += it.value();
            ++it;
        }
    }
    if (names.isEmpty() || uses < cues.size() / 50) {
        return;
    }
    QString current;
    for (int i = 0; i < cues.size(); ++i) {
        TranscriptBlock &cue = cues[i];
        const int length = speakerPrefix(cue.text);
        if (length > 0 && names.contains(cue.text.left(length))) {
            current = speakerName(cue.text.left(length));
            cue.text = cue.text.mid(length + 1).trimmed();
        }
        cue.speaker = current;
    }
}

// --- Blocks ----------------------------------------------------------------

void dropEmpty(QList<TranscriptBlock> &blocks)
{
    QList<TranscriptBlock> kept;
    kept.reserve(blocks.size());
    for (int i = 0; i < blocks.size(); ++i) {
        if (!blocks.at(i).text.isEmpty()) {
            kept.append(blocks.at(i));
        }
    }
    blocks = kept;
}

// Long pieces are divided at ends of sentences; the times in between are estimated.
// everySentence: also short ones, before they are put together anew (lines of whisper and
// Speech Note break in the middle of a sentence, whole ones would never end with one)
QList<TranscriptBlock> divided(const QList<TranscriptBlock> &blocks, bool everySentence = false)
{
    QList<TranscriptBlock> result;
    result.reserve(blocks.size());
    for (int i = 0; i < blocks.size(); ++i) {
        const TranscriptBlock &b = blocks.at(i);
        QList<int> starts = pieceStarts(b.text);
        if (everySentence) {
            for (int k = 1; k < b.text.size(); ++k) {
                if (sentenceBreakBefore(b.text, k)) {
                    starts.append(k);
                }
            }
            std::sort(starts.begin(), starts.end());
            starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
        }
        for (int k = 0; k < starts.size(); ++k) {
            const int from = starts.at(k);
            const int to = k + 1 < starts.size() ? starts.at(k + 1) : b.text.size();
            TranscriptBlock piece = b;
            piece.text = b.text.mid(from, to - from).trimmed();
            if (b.startMs >= 0 && b.endMs > b.startMs) {
                const double perChar = double(b.endMs - b.startMs) / b.text.size();
                piece.startMs = b.startMs + qint64(perChar * from);
                piece.endMs = b.startMs + qint64(perChar * to);
            }
            if (!piece.text.isEmpty()) {
                result.append(piece);
            }
        }
    }
    return result;
}

bool isLongEnough(int size, int sentences)
{
    return size >= BlockTarget || (sentences >= BlockSentences && size >= BlockLeast);
}

// (478) Long paragraphs without times: after two to three sentences a new one, no short rest
QList<TranscriptBlock> shortened(const QList<TranscriptBlock> &paragraphs)
{
    QList<TranscriptBlock> result;
    for (int i = 0; i < paragraphs.size(); ++i) {
        const TranscriptBlock &p = paragraphs.at(i);
        int from = 0;
        int sentences = 0;
        for (int k = 1; k < p.text.size() && p.text.size() - from > BlockTarget + BlockLeast; ++k) {
            if (!sentenceBreakBefore(p.text, k)) {
                continue;
            }
            ++sentences;
            if (isLongEnough(k - from, sentences) && p.text.size() - k >= BlockLeast) {
                TranscriptBlock piece = p;
                piece.text = p.text.mid(from, k - from).trimmed();
                result.append(piece);
                from = k;
                sentences = 0;
            }
        }
        TranscriptBlock rest = p;
        rest.text = p.text.mid(from).trimmed();
        result.append(rest);
    }
    return result;
}

QList<TranscriptBlock> timedBlocks(QList<TranscriptBlock> cues)
{
    std::stable_sort(cues.begin(), cues.end(), [](const TranscriptBlock &a, const TranscriptBlock &b) {
        return a.startMs < b.startMs;
    });
    for (int i = 0; i < cues.size(); ++i) {
        if (cues.at(i).endMs < cues.at(i).startMs) {
            cues[i].endMs = i + 1 < cues.size() ? cues.at(i + 1).startMs : cues.at(i).startMs;
        }
    }
    takeSpeakersFromText(cues);
    dropEmpty(cues);
    cues = divided(cues, true);
    // A long cue can overlap others
    std::stable_sort(cues.begin(), cues.end(), [](const TranscriptBlock &a, const TranscriptBlock &b) {
        return a.startMs < b.startMs;
    });

    QList<TranscriptBlock> blocks;
    int sentences = 0;          // ended in the last block
    for (int i = 0; i < cues.size(); ++i) {
        const TranscriptBlock &cue = cues.at(i);
        if (!blocks.isEmpty()) {
            TranscriptBlock &last = blocks.last();
            const bool full = (isLongEnough(last.text.size(), sentences) && endsSentence(last.text))
                    || last.text.size() + cue.text.size() >= BlockLimit;
            if (last.speaker == cue.speaker && !full && cue.startMs - last.endMs < PauseMs
                    && cue.startMs - last.startMs < BlockMs) {
                appendText(last.text, cue.text);
                last.endMs = qMax(last.endMs, cue.endMs);
                sentences += endsSentence(cue.text) ? 1 : 0;
                continue;
            }
        }
        blocks.append(cue);
        sentences = endsSentence(cue.text) ? 1 : 0;
    }
    return blocks;
}

// Paragraphs are separated by empty lines; lines broken in the middle of a sentence are joined
QList<TranscriptBlock> untimedBlocks(const QString &text)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    QList<TranscriptBlock> paragraphs;
    bool gap = true;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = tidy(lines.at(i));
        if (line.isEmpty()) {
            gap = true;
            continue;
        }
        if (!paragraphs.isEmpty()) {
            QString &last = paragraphs.last().text;
            const bool onlyName = last.endsWith(QLatin1Char(':')) && speakerPrefix(last) == last.size() - 1;
            const bool goesOn = !gap && !endsSentence(last) && !last.endsWith(QLatin1Char(':'))
                    && (line.at(0).isLower() || last.size() >= 60) && speakerPrefix(line) == 0;
            if (onlyName || goesOn) {
                appendText(last, line);
                gap = false;
                continue;
            }
        }
        gap = false;
        TranscriptBlock paragraph;
        paragraph.text = line;
        paragraphs.append(paragraph);
    }
    takeSpeakersFromText(paragraphs);
    dropEmpty(paragraphs);
    return divided(shortened(paragraphs));
}

// --- Formats ---------------------------------------------------------------

// "00:00:05,000 --> 00:00:06,000 align:start"
bool cueTimes(const QString &line, qint64 *start, qint64 *end)
{
    const int arrow = line.indexOf(QLatin1String("-->"));
    if (arrow < 0) {
        return false;
    }
    const QString left = line.left(arrow).trimmed();
    const QString right = line.mid(arrow + 3).trimmed().section(QLatin1Char(' '), 0, 0).section(QLatin1Char('\t'), 0, 0);
    if (!left.contains(QLatin1Char(':')) || !right.contains(QLatin1Char(':'))) {
        return false;
    }
    *start = clockMs(left);
    *end = clockMs(right);
    return *start >= 0 && *end >= 0;
}

bool isNumber(const QString &text)
{
    for (int i = 0; i < text.size(); ++i) {
        if (!text.at(i).isDigit()) {
            return false;
        }
    }
    return !text.isEmpty();
}

// The text of one cue; a VTT cue can have several voices: <v Anna>Hi</v> <v Ben>Hello
void addCue(QList<TranscriptBlock> &cues, qint64 start, qint64 end, const QString &raw)
{
    static const QRegularExpression voice(QStringLiteral("<v(?:\\.[^\\s<>]*)?\\s([^<>]*)>"));
    TranscriptBlock cue;
    cue.startMs = start;
    cue.endMs = end;
    int from = 0;
    if (raw.contains(QLatin1String("<v"))) {
        QRegularExpressionMatchIterator it = voice.globalMatch(raw);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            cue.text = cueText(raw.mid(from, match.capturedStart() - from));
            if (!cue.text.isEmpty()) {
                cues.append(cue);
            }
            cue.speaker = speakerName(decodeEntities(match.captured(1)));
            from = match.capturedEnd();
        }
    }
    cue.text = cueText(raw.mid(from));
    if (!cue.text.isEmpty()) {
        cues.append(cue);
    }
}

// SRT and WebVTT. In SRT everything up to the next time belongs to a cue (some files have empty
// lines in the text), except the number before that time; in VTT an empty line ends the cue
// (what follows can be a NOTE or a name of the next cue).
QList<TranscriptBlock> readCues(const QString &text, bool vtt, int *broken)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    QList<TranscriptBlock> cues;
    qint64 start = -1;
    qint64 end = -1;
    QStringList content;
    bool open = false;
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        const bool arrow = line.contains(QLatin1String("-->"));
        qint64 nextStart = -1;
        qint64 nextEnd = -1;
        if (arrow && cueTimes(line, &nextStart, &nextEnd)) {
            if (open) {
                if (!content.isEmpty() && isNumber(content.last().trimmed())) {
                    content.removeLast();
                }
                addCue(cues, start, end, content.join(QLatin1Char('\n')));
            }
            content.clear();
            start = nextStart;
            end = nextEnd;
            open = true;
            continue;
        }
        if (arrow && line.trimmed().size() > 3 && line.trimmed().at(0).isDigit()) {
            ++*broken;      // a time line that cannot be read: its text goes with it
            if (open) {
                if (!content.isEmpty() && isNumber(content.last().trimmed())) {
                    content.removeLast();
                }
                addCue(cues, start, end, content.join(QLatin1Char('\n')));
            }
            content.clear();
            open = false;
            continue;
        }
        if (!open) {
            continue;
        }
        if (vtt && line.trimmed().isEmpty()) {
            addCue(cues, start, end, content.join(QLatin1Char('\n')));
            content.clear();
            open = false;
            continue;
        }
        content.append(line);
    }
    if (open) {
        addCue(cues, start, end, content.join(QLatin1Char('\n')));
    }
    return cues;
}

QString firstText(const QJsonObject &object, const char *const *keys)
{
    for (int i = 0; keys[i]; ++i) {
        const QJsonValue value = object.value(QLatin1String(keys[i]));
        if (value.isString()) {
            return value.toString();
        }
    }
    return QString();
}

// {"segments": [{startTime, endTime, body, speaker}]} (Podcasting 2.0), [{start, end, text}],
// {"text", "segments": [{start, end, text}]} (whisper), {"transcription": [{offsets, text}]}
// (whisper.cpp): the names are looked up per segment, whatever the file is called
bool readJson(const QJsonDocument &document, QList<TranscriptBlock> *cues, QString *plain)
{
    QJsonArray segments = document.array();
    if (document.isObject()) {
        const QJsonObject root = document.object();
        const char *const lists[] = { "segments", "transcription", "transcript", "cues", nullptr };
        for (int i = 0; lists[i] && segments.isEmpty(); ++i) {
            segments = root.value(QLatin1String(lists[i])).toArray();
        }
        const char *const texts[] = { "text", "transcript", nullptr };
        *plain = firstText(root, texts);
    }
    const char *const textKeys[] = { "body", "text", "content", nullptr };
    for (int i = 0; i < segments.size(); ++i) {
        const QJsonObject segment = segments.at(i).toObject();
        const QString text = firstText(segment, textKeys);
        if (text.trimmed().isEmpty()) {
            continue;
        }
        TranscriptBlock cue;
        const QJsonObject offsets = segment.value(QStringLiteral("offsets")).toObject();
        if (offsets.value(QStringLiteral("from")).isDouble()) {
            cue.startMs = qint64(offsets.value(QStringLiteral("from")).toDouble());
            cue.endMs = qint64(offsets.value(QStringLiteral("to")).toDouble());
        } else {
            cue.startMs = jsonMs(segment.contains(QStringLiteral("startTime"))
                                 ? segment.value(QStringLiteral("startTime")) : segment.value(QStringLiteral("start")));
            cue.endMs = jsonMs(segment.contains(QStringLiteral("endTime"))
                               ? segment.value(QStringLiteral("endTime")) : segment.value(QStringLiteral("end")));
        }
        const QJsonValue speaker = segment.value(QStringLiteral("speaker"));
        cue.speaker = speakerName(speaker.isObject() ? speaker.toObject().value(QStringLiteral("name")).toString()
                                                     : speaker.toString());
        cue.text = cueText(text);
        cues->append(cue);
    }
    return !cues->isEmpty() || !plain->trimmed().isEmpty();
}

bool looksLikeHtml(const QString &text)
{
    static const QRegularExpression start(QStringLiteral("<(?:!doctype html|html|head|body|p|div|br|cite|h[1-6]|section|article)[\\s/>]"),
                                          QRegularExpression::CaseInsensitiveOption);
    return text.left(4000).contains(start);
}

} // namespace

namespace Transcript {

QString decode(const QByteArray &data, bool *ok)
{
    *ok = true;
    if (data.startsWith("%PDF") || data.startsWith("PK\x03\x04") || data.startsWith("ID3")) {
        *ok = false;
        return QString();
    }
    const char *codecName = nullptr;
    if (data.startsWith("\xFF\xFE")) {
        codecName = "UTF-16LE";
    } else if (data.startsWith("\xFE\xFF")) {
        codecName = "UTF-16BE";
    } else {
        // Without a mark: every other byte of Western text is zero
        const QByteArray head = data.left(2000);
        int even = 0;
        int odd = 0;
        for (int i = 0; i < head.size(); ++i) {
            if (head.at(i) == '\0') {
                ++(i % 2 == 0 ? even : odd);
            }
        }
        if (odd > head.size() / 4 && even == 0) {
            codecName = "UTF-16LE";
        } else if (even > head.size() / 4 && odd == 0) {
            codecName = "UTF-16BE";
        } else if (even + odd > 0) {
            *ok = false;
            return QString();
        }
    }
    QString text;
    if (codecName) {
        QTextCodec *codec = QTextCodec::codecForName(codecName);
        text = codec ? codec->toUnicode(data) : QString();
    } else {
        QTextCodec *utf8 = QTextCodec::codecForName("UTF-8");
        QTextCodec::ConverterState state;
        text = utf8->toUnicode(data.constData(), data.size(), &state);
        if (state.invalidChars > 0) {
            QTextCodec *western = QTextCodec::codecForName("windows-1252");
            text = western ? western->toUnicode(data) : QString::fromLatin1(data);
        }
    }
    if (text.startsWith(QChar(0xFEFF))) {
        text.remove(0, 1);
    }
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

Result parse(const QByteArray &data, Format expected)
{
    Result result;
    if (data.size() > MaxBytes) {
        result.error = TooLarge;
        return result;
    }
    bool ok = false;
    const QString text = decode(data, &ok);
    if (!ok) {
        result.error = NotText;
        return result;
    }
    const QString head = text.left(200).trimmed();
    if (head.isEmpty() && text.trimmed().isEmpty()) {
        result.error = Empty;
        return result;
    }

    QList<TranscriptBlock> cues;
    QString plain;
    const bool vtt = head.startsWith(QLatin1String("WEBVTT"));
    if (!vtt && (head.startsWith(QLatin1Char('{')) || head.startsWith(QLatin1Char('[')))) {
        const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8());
        if (!document.isNull()) {
            result.format = Json;
            if (!readJson(document, &cues, &plain)) {
                result.error = Unreadable;
                return result;
            }
        }
    }
    if (result.format == Unknown && (vtt || !looksLikeHtml(text)) && text.contains(QLatin1String("-->"))) {
        int broken = 0;
        cues = readCues(text, vtt, &broken);
        if (!cues.isEmpty() && broken * 2 < cues.size()) {
            result.format = vtt ? Vtt : Srt;
        } else if (vtt || broken > 0 || expected == Vtt || expected == Srt || expected == Json) {
            result.error = Unreadable;
            return result;
        } else {
            cues.clear();       // a text that only has an arrow in it
        }
    }
    if (result.format == Unknown) {
        const bool timesExpected = expected == Vtt || expected == Srt || expected == Json;
        const bool html = !vtt && (expected == Html || looksLikeHtml(text));
        if (vtt || timesExpected) {
            result.error = html ? WebPage : Unreadable;
            return result;
        }
        result.format = html ? Html : Text;
        if (html) {
            plain = htmlToText(text);
        } else {
            QStringList lines = text.split(QLatin1Char('\n'));
            for (int i = 0; i < lines.size(); ++i) {
                lines[i] = cueText(lines.at(i));
            }
            plain = lines.join(QLatin1Char('\n'));
        }
    }

    // Times only when all pieces have one
    result.timed = !cues.isEmpty();
    for (int i = 0; i < cues.size() && result.timed; ++i) {
        result.timed = cues.at(i).startMs >= 0;
    }
    if (result.timed) {
        result.blocks = timedBlocks(cues);
    } else if (!cues.isEmpty()) {
        for (int i = 0; i < cues.size(); ++i) {
            cues[i].startMs = -1;
            cues[i].endMs = -1;
        }
        takeSpeakersFromText(cues);
        dropEmpty(cues);
        result.blocks = divided(cues);
    } else {
        result.blocks = untimedBlocks(plain);
    }
    if (result.blocks.isEmpty()) {
        result.timed = false;
        result.error = Unreadable;
    }
    return result;
}

Format formatOf(const QString &type, const QString &address)
{
    const QString mime = type.section(QLatin1Char(';'), 0, 0).trimmed().toLower();
    if (mime == QLatin1String("text/vtt") || mime == QLatin1String("application/vtt")) {
        return Vtt;
    }
    if (mime == QLatin1String("application/x-subrip") || mime == QLatin1String("application/srt")
            || mime == QLatin1String("text/srt") || mime == QLatin1String("application/x-srt")) {
        return Srt;
    }
    if (mime.endsWith(QLatin1String("/json")) || mime.endsWith(QLatin1String("+json"))) {
        return Json;
    }
    if (mime == QLatin1String("text/html") || mime == QLatin1String("application/xhtml+xml")) {
        return Html;
    }
    if (mime == QLatin1String("application/pdf") || mime.startsWith(QLatin1String("image/"))
            || mime.startsWith(QLatin1String("audio/")) || mime.startsWith(QLatin1String("video/"))
            || mime == QLatin1String("application/msword") || mime.contains(QLatin1String("officedocument"))) {
        return Unsupported;
    }
    // text/plain and anything unknown: the ending may know better
    const QUrl url(address);
    const QString suffix = (url.scheme().isEmpty() ? address : url.path()).section(QLatin1Char('.'), -1).toLower();
    if (suffix == QLatin1String("vtt")) {
        return Vtt;
    }
    if (suffix == QLatin1String("srt")) {
        return Srt;
    }
    if (suffix == QLatin1String("json")) {
        return Json;
    }
    if (suffix == QLatin1String("html") || suffix == QLatin1String("htm")) {
        return Html;
    }
    if (suffix == QLatin1String("txt") || mime == QLatin1String("text/plain")) {
        return Text;
    }
    if (suffix == QLatin1String("pdf") || suffix == QLatin1String("doc") || suffix == QLatin1String("docx")) {
        return Unsupported;
    }
    return Unknown;
}

QString suffixOf(Format format)
{
    switch (format) {
    case Vtt: return QStringLiteral("vtt");
    case Srt: return QStringLiteral("srt");
    case Json: return QStringLiteral("json");
    case Html: return QStringLiteral("html");
    default: return QStringLiteral("txt");
    }
}

int bestOffer(const QList<TranscriptOffer> &offers, const QString &podcastLanguage)
{
    const QString wanted = podcastLanguage.left(2).toLower();
    int best = -1;
    int bestRank = 0;
    for (int i = 0; i < offers.size(); ++i) {
        const Format format = formatOf(offers.at(i).type, offers.at(i).url);
        if (format == Unsupported) {
            continue;
        }
        // Own language, not told, another one
        const QString language = offers.at(i).language.left(2).toLower();
        const int languageRank = wanted.isEmpty() || language == wanted ? 0 : (language.isEmpty() ? 1 : 2);
        const int formatRank = format == Unknown ? 9 : int(format);
        const int rank = languageRank * 10 + formatRank;
        if (best < 0 || rank < bestRank) {
            best = i;
            bestRank = rank;
        }
    }
    return best;
}

int blockAt(const Result &transcript, qint64 positionMs)
{
    if (!transcript.timed) {
        return -1;
    }
    int low = 0;
    int high = transcript.blocks.size();
    while (low < high) {        // the first block that starts later
        const int middle = (low + high) / 2;
        if (transcript.blocks.at(middle).startMs <= positionMs) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low - 1;
}

Fit fitOf(qint64 lastMs, qint64 durationMs)
{
    if (lastMs <= 0 || durationMs <= 0) {
        return FitUnknown;
    }
    if (lastMs > durationMs + qMax(qint64(60000), durationMs / 33)) {
        return TooLong;
    }
    return durationMs - lastMs > qMax(qint64(60000), durationMs * 15 / 100) ? TooShort : Fits;
}

QJsonArray offersToArray(const QList<TranscriptOffer> &offers)
{
    QJsonArray array;
    for (int i = 0; i < offers.size(); ++i) {
        QJsonObject o;
        o.insert(QStringLiteral("url"), offers.at(i).url);
        o.insert(QStringLiteral("type"), offers.at(i).type);
        if (!offers.at(i).language.isEmpty()) {
            o.insert(QStringLiteral("language"), offers.at(i).language);
        }
        if (!offers.at(i).rel.isEmpty()) {
            o.insert(QStringLiteral("rel"), offers.at(i).rel);
        }
        array.append(o);
    }
    return array;
}

QList<TranscriptOffer> offersFromArray(const QJsonArray &array)
{
    QList<TranscriptOffer> offers;
    for (int i = 0; i < array.size() && offers.size() < 10; ++i) {
        const QJsonObject o = array.at(i).toObject();
        TranscriptOffer offer;
        offer.url = o.value(QStringLiteral("url")).toString();
        offer.type = o.value(QStringLiteral("type")).toString();
        offer.language = o.value(QStringLiteral("language")).toString();
        offer.rel = o.value(QStringLiteral("rel")).toString();
        if (offer.url.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) {
            offers.append(offer);
        }
    }
    return offers;
}

QString offersToJson(const QList<TranscriptOffer> &offers)
{
    return offers.isEmpty() ? QString()
                            : QString::fromUtf8(QJsonDocument(offersToArray(offers)).toJson(QJsonDocument::Compact));
}

QList<TranscriptOffer> offersFromJson(const QString &json)
{
    return json.isEmpty() ? QList<TranscriptOffer>()
                          : offersFromArray(QJsonDocument::fromJson(json.toUtf8()).array());
}

} // namespace Transcript
