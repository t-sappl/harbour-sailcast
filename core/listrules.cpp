// SPDX-License-Identifier: GPL-3.0-or-later
#include "listrules.h"
#include "database.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRunnable>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>
#include <QVector>

#include <algorithm>

namespace {

QJsonArray numbers(const QList<qint64> &ids)
{
    QJsonArray array;
    for (qint64 id : ids) {
        array.append(double(id));
    }
    return array;
}

QList<qint64> numbersOf(const QJsonValue &value, qint64 least)
{
    QList<qint64> ids;
    const QJsonArray array = value.toArray();
    for (int i = 0; i < array.size(); ++i) {
        const qint64 id = array.at(i).isDouble() ? qint64(array.at(i).toDouble()) : -1;
        if (id >= least && !ids.contains(id)) {
            ids.append(id);
        }
    }
    return ids;
}

QStringList wordsOf(const QJsonValue &value)
{
    QStringList words;
    const QJsonArray array = value.toArray();
    for (int i = 0; i < array.size(); ++i) {
        words << array.at(i).toString();
    }
    return words;
}

int lettersIn(const QString &text)
{
    int n = 0;
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i).isLetterOrNumber()) {
            ++n;
        }
    }
    return n;
}

// Written without spaces between the words (or with endings joined to them): "stands alone"
// cannot be told there
bool withoutSpaces(const QString &text)
{
    for (int i = 0; i < text.size(); ++i) {
        switch (text.at(i).script()) {
        case QChar::Script_Han:
        case QChar::Script_Hiragana:
        case QChar::Script_Katakana:
        case QChar::Script_Hangul:
        case QChar::Script_Thai:
        case QChar::Script_Lao:
        case QChar::Script_Khmer:
        case QChar::Script_Myanmar:
            return true;
        default:
            break;
        }
    }
    return false;
}

// Lower case, ä = ae, one kind of apostrophe, hyphen and space. Without its separators (squeeze)
// this is Database::foldForSearch. from: for each character the place in the text it came from
QString folded(const QString &text, QVector<int> *from = nullptr)
{
    const QString source = text.normalized(QString::NormalizationForm_C);
    QString result;
    result.reserve(source.size() + 8);
    for (int i = 0; i < source.size(); ++i) {
        if (from) {
            while (from->size() < result.size()) {
                from->append(i - 1);
            }
        }
        const QChar ch = source.at(i);
        const ushort u = ch.unicode();
        if (u < 0x80) {
            result += u >= 'A' && u <= 'Z' ? QChar(ushort(u + 32)) : (u <= 0x20 && ch.isSpace() ? QLatin1Char(' ') : ch);
            continue;
        }
        if (ch.isSpace()) {
            result += QLatin1Char(' ');
            continue;
        }
        if (u == 0x00AD || u == 0x200B || u == 0x2060 || u == 0xFEFF) {
            continue;       // where a word may be broken: not seen
        }
        if (u == 0x2019) {
            result += QLatin1Char('\'');
            continue;
        }
        if (u == 0x2013) {
            result += QLatin1Char('-');
            continue;
        }
        const QChar lower = ch.toLower();
        switch (lower.unicode()) {
        case 0x00E4: result += QLatin1String("ae"); break;
        case 0x00F6: result += QLatin1String("oe"); break;
        case 0x00FC: result += QLatin1String("ue"); break;
        case 0x00DF: result += QLatin1String("ss"); break;
        default: result += lower; break;
        }
    }
    if (from) {
        while (from->size() < result.size()) {
            from->append(source.size() - 1);
        }
    }
    return result;
}

bool isSeparator(QChar ch)
{
    return ch == QLatin1Char(' ') || ch == QLatin1Char('-') || ch == QLatin1Char('.') || ch == QLatin1Char('\'');
}

enum Gap { NoGap = 0, Joined = 1, Apart = 2 };

// Takes the separators out of a folded text. gaps: what stood before each character that is
// left - nothing, a hyphen (dot, apostrophe) inside a word, or the end of a word
QString squeeze(const QString &text, QByteArray *gaps, QVector<int> *from = nullptr)
{
    QString result;
    result.reserve(text.size());
    if (gaps) {
        gaps->clear();
        gaps->reserve(text.size());
    }
    int separators = 0;
    bool space = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (isSeparator(ch)) {
            ++separators;
            space = space || ch == QLatin1Char(' ');
            continue;
        }
        if (gaps) {
            const bool inWord = separators == 1 && !space && !result.isEmpty()
                    && result.at(result.size() - 1).isLetterOrNumber() && ch.isLetterOrNumber();
            gaps->append(char(separators == 0 ? NoGap : (inWord ? Joined : Apart)));
        }
        if (from) {
            from->append(i);
        }
        result += ch;
        separators = 0;
        space = false;
    }
    return result;
}

} // namespace

// --- ListRules -------------------------------------------------------------------

bool ListRules::removePodcast(qint64 id)
{
    if (podcasts.removeAll(id) == 0) {
        return false;
    }
    sourcesLost = sourcesLost || !hasSources();
    return true;
}

bool ListRules::removeFolder(qint64 id)
{
    if (id <= 0 || folders.removeAll(id) == 0) {
        return false;
    }
    sourcesLost = sourcesLost || !hasSources();
    return true;
}

bool ListRules::replacePodcast(qint64 from, qint64 into)
{
    const int at = podcasts.indexOf(from);
    if (at < 0) {
        return false;
    }
    if (podcasts.contains(into)) {
        podcasts.removeAll(from);
    } else {
        podcasts[at] = into;
    }
    return true;
}

// (484) Rounded as TimeFormat.length() does: what is shown as 45 min is 45 minutes long
bool ListRules::lengthFits(int seconds) const
{
    if (!hasLength()) {
        return true;
    }
    if (seconds <= 0) {
        return false;
    }
    const int minutes = qMax(1, (seconds + 30) / 60);
    return minutes >= atLeast && (atMost <= 0 || minutes <= atMost);
}

QString ListRules::toJson() const
{
    if (isEmpty()) {
        return QString();
    }
    QJsonObject object;
    if (!podcasts.isEmpty()) {
        object.insert(QStringLiteral("podcasts"), numbers(podcasts));
    }
    if (!folders.isEmpty()) {
        object.insert(QStringLiteral("folders"), numbers(folders));
    }
    if (!words.isEmpty()) {
        object.insert(QStringLiteral("words"), QJsonArray::fromStringList(words));
    }
    if (!without.isEmpty()) {
        object.insert(QStringLiteral("without"), QJsonArray::fromStringList(without));
    }
    if (inDescription) {
        object.insert(QStringLiteral("description"), true);
    }
    if (sourcesLost) {
        object.insert(QStringLiteral("lost"), true);
    }
    if (newestOnly) {
        object.insert(QStringLiteral("newest"), true);
    }
    if (atLeast > 0) {
        object.insert(QStringLiteral("atLeast"), atLeast);
    }
    if (atMost > 0) {
        object.insert(QStringLiteral("atMost"), atMost);
    }
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

ListRules ListRules::fromJson(const QString &json)
{
    ListRules rules;
    if (json.isEmpty()) {
        return rules;
    }
    const QJsonObject object = QJsonDocument::fromJson(json.toUtf8()).object();
    rules.podcasts = numbersOf(object.value(QStringLiteral("podcasts")), 1);
    rules.folders = numbersOf(object.value(QStringLiteral("folders")), 0);
    rules.words = wordsOf(object.value(QStringLiteral("words")));
    rules.without = wordsOf(object.value(QStringLiteral("without")));
    rules.inDescription = object.value(QStringLiteral("description")).toBool();
    rules.sourcesLost = object.value(QStringLiteral("lost")).toBool() && !rules.hasSources();
    rules.newestOnly = object.value(QStringLiteral("newest")).toBool();
    rules.atLeast = qMax(0, object.value(QStringLiteral("atLeast")).toInt());
    rules.atMost = qMax(0, object.value(QStringLiteral("atMost")).toInt());
    return rules;
}

QStringList ListRules::splitWords(const QString &text)
{
    QStringList words;
    QSet<QString> seen;
    const QStringList parts = text.split(QLatin1Char(','));
    for (int i = 0; i < parts.size(); ++i) {
        QString word = parts.at(i).simplified();
        // Quotes around a phrase, as in a web search
        const QString quotes = QStringLiteral("\"\u201c\u201d\u201e\u00ab\u00bb");
        while (!word.isEmpty() && quotes.contains(word.at(0))) {
            word = word.mid(1).trimmed();
        }
        while (!word.isEmpty() && quotes.contains(word.at(word.size() - 1))) {
            word = word.left(word.size() - 1).trimmed();
        }
        const QString key = folded(word);
        if (lettersIn(word) == 0 || seen.contains(key)) {
            continue;
        }
        seen.insert(key);
        words << word;
    }
    return words;
}

QList<qint64> ListEntry::notNewest(const QList<ListEntry> &entries)
{
    QHash<qint64, ListEntry> newest;
    for (int i = 0; i < entries.size(); ++i) {
        const ListEntry &entry = entries.at(i);
        if (!newest.contains(entry.podcastId) || entry.newerThan(newest.value(entry.podcastId))) {
            newest.insert(entry.podcastId, entry);
        }
    }
    QList<qint64> ids;
    for (int i = 0; i < entries.size(); ++i) {
        if (!entries.at(i).fixed && newest.value(entries.at(i).podcastId).id != entries.at(i).id) {
            ids.append(entries.at(i).id);
        }
    }
    return ids;
}

// --- RuleMatcher -----------------------------------------------------------------

RuleMatcher::RuleMatcher(const ListRules &rules)
    : m_words(prepare(rules.words))
    , m_without(prepare(rules.without))
    , m_inDescription(rules.inDescription && !(rules.words.isEmpty() && rules.without.isEmpty()))
{
}

RuleMatcher::Term RuleMatcher::prepare(const QString &word)
{
    Term term;
    const QString text = folded(word).simplified();
    term.whole = lettersIn(word.normalized(QString::NormalizationForm_C)) <= 3 && !withoutSpaces(word);
    term.text = term.whole ? text : squeeze(text, &term.gaps);
    return term;
}

QList<RuleMatcher::Term> RuleMatcher::prepare(const QStringList &words)
{
    QList<Term> terms;
    for (int i = 0; i < words.size(); ++i) {
        const Term term = prepare(words.at(i));
        if (!term.text.isEmpty()) {
            terms.append(term);
        }
    }
    return terms;
}

bool RuleMatcher::found(const QList<Term> &terms, const QString &text)
{
    return scan(terms, text, nullptr);
}

QList<RuleRange> RuleMatcher::places(const QList<Term> &terms, const QString &text)
{
    QList<RuleRange> all;
    scan(terms, text, &all);
    std::sort(all.begin(), all.end(), [](const RuleRange &a, const RuleRange &b) { return a.at < b.at; });
    QList<RuleRange> ranges;        // overlapping ones as one
    for (int i = 0; i < all.size(); ++i) {
        if (!ranges.isEmpty() && all.at(i).at <= ranges.last().at + ranges.last().length) {
            RuleRange &last = ranges.last();
            last.length = qMax(last.length, all.at(i).at + all.at(i).length - last.at);
        } else {
            ranges.append(all.at(i));
        }
    }
    return ranges;
}

// ranges null: ends at the first place found
bool RuleMatcher::scan(const QList<Term> &terms, const QString &text, QList<RuleRange> *ranges)
{
    QVector<int> source;        // of plain in text
    QVector<int> inPlain;       // of compact in plain
    const auto add = [&](int first, int last) {
        const RuleRange range { source.at(first), source.at(last) + 1 - source.at(first) };
        ranges->append(range);
    };
    const QString plain = folded(text, ranges ? &source : nullptr);
    QString compact;
    QByteArray gaps;
    for (int t = 0; t < terms.size(); ++t) {
        const Term &term = terms.at(t);
        const int length = term.text.size();
        if (term.whole) {
            for (int at = plain.indexOf(term.text); at >= 0; at = plain.indexOf(term.text, at + 1)) {
                const int end = at + length;
                if ((at == 0 || !plain.at(at - 1).isLetterOrNumber())
                        && (end == plain.size() || !plain.at(end).isLetterOrNumber())) {
                    if (!ranges) {
                        return true;
                    }
                    add(at, end - 1);
                }
            }
            continue;
        }
        if (gaps.isEmpty()) {
            compact = squeeze(plain, &gaps, ranges ? &inPlain : nullptr);
        }
        for (int at = compact.indexOf(term.text); at >= 0; at = compact.indexOf(term.text, at + 1)) {
            const int end = at + length;
            bool across = false;        // a gap between two words where the term has none
            for (int i = 1; i < length && !across; ++i) {
                across = gaps.at(at + i) == char(Apart) && term.gaps.at(i) == char(NoGap);
            }
            // Across a gap only as whole words: "heatpump" is "heat pump", "wein" is not "we invite"
            const bool starts = at == 0 || gaps.at(at) != char(NoGap) || !compact.at(at - 1).isLetterOrNumber();
            const bool ends = end == compact.size() || gaps.at(end) != char(NoGap) || !compact.at(end).isLetterOrNumber();
            if (!across || (starts && ends)) {
                if (!ranges) {
                    return true;
                }
                add(inPlain.at(at), inPlain.at(end - 1));
            }
        }
    }
    return ranges && !ranges->isEmpty();
}

bool RuleMatcher::matches(const QString &title, const QString &description, const QString &podcast) const
{
    if (!m_without.isEmpty() && (found(m_without, title) || found(m_without, podcast))) {
        return false;
    }
    const bool hit = m_words.isEmpty() || found(m_words, title) || found(m_words, podcast);
    if (!m_inDescription || (hit && m_without.isEmpty())) {
        return hit;
    }
    const QString text = plainText(description);
    if (!m_without.isEmpty() && found(m_without, text)) {
        return false;
    }
    return hit || found(m_words, text);
}

void RuleMatcher::explain(const QString &title, const QString &description, RuleHit *hit,
                          const QString &podcast) const
{
    hit->title = title.normalized(QString::NormalizationForm_C);
    hit->inTitle = places(m_words, hit->title);
    hit->inPodcast = places(m_words, podcast.normalized(QString::NormalizationForm_C));
    if (m_words.isEmpty() || !hit->inTitle.isEmpty() || !hit->inPodcast.isEmpty() || !m_inDescription) {
        return;
    }
    const QString text = plainText(description).simplified().normalized(QString::NormalizationForm_C);
    const QList<RuleRange> all = places(m_words, text);
    if (all.isEmpty()) {
        return;
    }
    // Some words before the first place and after it, cut between words
    const int Before = 50;
    const int After = 90;
    int start = qMax(0, all.first().at - Before);
    if (start > 0) {
        const int space = text.indexOf(QLatin1Char(' '), start);
        start = space >= 0 && space < all.first().at ? space + 1 : all.first().at;
    }
    const int least = all.first().at + qMin(all.first().length, 200);
    int end = qMin(text.size(), least + After);
    if (end < text.size()) {
        const int space = text.lastIndexOf(QLatin1Char(' '), end);
        end = space >= least ? space : end;
        if (end > 0 && text.at(end - 1).isHighSurrogate()) {
            --end;
        }
    }
    const QString lead = start > 0 ? QStringLiteral("… ") : QString();
    hit->excerpt = lead + text.mid(start, end - start) + (end < text.size() ? QStringLiteral(" …") : QString());
    for (int i = 0; i < all.size() && all.at(i).at < end; ++i) {
        const RuleRange range { all.at(i).at - start + lead.size(), qMin(all.at(i).length, end - all.at(i).at) };
        hit->inExcerpt.append(range);
    }
}

int RuleMatches::waiting() const
{
    int n = 0;
    for (int i = 0; i < hits.size(); ++i) {
        n += hits.at(i).placed() ? 0 : 1;
    }
    return n;
}

QList<RuleHit> RuleMatches::leaving(bool adding, bool moving) const
{
    QList<RuleHit> list;
    for (int i = 0; i < leavers.size(); ++i) {
        const Leaver &leaver = leavers.at(i);
        if (leaver.always || (adding && leaver.byAdding) || (moving && leaver.byMoving)) {
            list.append(leaver.hit);
        }
    }
    return list;
}

int RuleMatches::inList() const
{
    int count = 0;
    for (int i = 0; i < hits.size(); ++i) {
        count += listId > 0 && hits.at(i).listId == listId ? 1 : 0;
    }
    return count;
}

namespace {

// "amp" -> "&", "#228" -> "ä"; 0 = not known. Letters: those of German, French and their neighbors
uint entity(const QString &name)
{
    if (name.startsWith(QLatin1Char('#'))) {
        const bool hex = name.size() > 1 && name.at(1).toLower() == QLatin1Char('x');
        bool ok = false;
        const uint code = name.mid(hex ? 2 : 1).toUInt(&ok, hex ? 16 : 10);
        return ok && code <= 0x10FFFF ? code : 0;
    }
    static const struct { const char *name; ushort code; } Known[] = {
        { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 0xA0 },
        { "shy", 0xAD }, { "ndash", 0x2013 }, { "mdash", 0x2014 }, { "hellip", 0x2026 }, { "bull", 0x2022 },
        { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "sbquo", 0x201A }, { "ldquo", 0x201C }, { "rdquo", 0x201D },
        { "bdquo", 0x201E }, { "laquo", 0xAB }, { "raquo", 0xBB }, { "szlig", 0xDF }, { "euro", 0x20AC },
        { "Auml", 0xC4 }, { "auml", 0xE4 }, { "Ouml", 0xD6 }, { "ouml", 0xF6 }, { "Uuml", 0xDC }, { "uuml", 0xFC },
        { "Euml", 0xCB }, { "euml", 0xEB }, { "Iuml", 0xCF }, { "iuml", 0xEF },
        { "Agrave", 0xC0 }, { "agrave", 0xE0 }, { "Aacute", 0xC1 }, { "aacute", 0xE1 }, { "Acirc", 0xC2 },
        { "acirc", 0xE2 }, { "Atilde", 0xC3 }, { "atilde", 0xE3 }, { "Aring", 0xC5 }, { "aring", 0xE5 },
        { "AElig", 0xC6 }, { "aelig", 0xE6 }, { "Ccedil", 0xC7 }, { "ccedil", 0xE7 },
        { "Egrave", 0xC8 }, { "egrave", 0xE8 }, { "Eacute", 0xC9 }, { "eacute", 0xE9 }, { "Ecirc", 0xCA },
        { "ecirc", 0xEA }, { "Igrave", 0xCC }, { "igrave", 0xEC }, { "Iacute", 0xCD }, { "iacute", 0xED },
        { "Icirc", 0xCE }, { "icirc", 0xEE }, { "Ntilde", 0xD1 }, { "ntilde", 0xF1 },
        { "Ograve", 0xD2 }, { "ograve", 0xF2 }, { "Oacute", 0xD3 }, { "oacute", 0xF3 }, { "Ocirc", 0xD4 },
        { "ocirc", 0xF4 }, { "Otilde", 0xD5 }, { "otilde", 0xF5 }, { "Oslash", 0xD8 }, { "oslash", 0xF8 },
        { "OElig", 0x152 }, { "oelig", 0x153 }, { "Ugrave", 0xD9 }, { "ugrave", 0xF9 }, { "Uacute", 0xDA },
        { "uacute", 0xFA }, { "Ucirc", 0xDB }, { "ucirc", 0xFB }
    };
    for (const auto &known : Known) {
        if (name == QLatin1String(known.name)) {
            return known.code;
        }
    }
    return 0;
}

QString withoutTags(const QString &html, bool entities)
{
    static const QSet<QString> insideWords {
        QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("i"), QStringLiteral("u"), QStringLiteral("em"),
        QStringLiteral("strong"), QStringLiteral("span"), QStringLiteral("font"), QStringLiteral("small"),
        QStringLiteral("sub"), QStringLiteral("sup"), QStringLiteral("mark"), QStringLiteral("wbr")
    };
    QString text;
    text.reserve(html.size());
    for (int i = 0; i < html.size(); ++i) {
        const QChar ch = html.at(i);
        if (ch == QLatin1Char('<') && i + 1 < html.size()) {
            const QChar next = html.at(i + 1);
            const int end = next.isLetter() || next == QLatin1Char('/') || next == QLatin1Char('!')
                    ? html.indexOf(QLatin1Char('>'), i) : -1;
            if (end > 0) {
                int from = i + 1;
                if (next == QLatin1Char('/')) {
                    ++from;
                }
                int to = from;
                while (to < end && html.at(to).isLetterOrNumber()) {
                    ++to;
                }
                const QString tag = html.mid(from, to - from).toLower();
                i = end;
                if (next != QLatin1Char('/') && (tag == QLatin1String("script") || tag == QLatin1String("style"))) {
                    const int close = html.indexOf(QStringLiteral("</") + tag, end, Qt::CaseInsensitive);
                    const int closed = close < 0 ? -1 : html.indexOf(QLatin1Char('>'), close);
                    i = closed < 0 ? html.size() : closed;
                }
                if (!insideWords.contains(tag)) {
                    text += QLatin1Char(' ');
                }
                continue;
            }
        } else if (entities && ch == QLatin1Char('&')) {
            int end = i + 1;
            while (end < html.size() && end - i <= 9 && html.at(end) != QLatin1Char(';')) {
                ++end;
            }
            if (end < html.size() && html.at(end) == QLatin1Char(';')) {
                const uint code = entity(html.mid(i + 1, end - i - 1));
                if (code) {
                    if (QChar::requiresSurrogates(code)) {
                        text += QChar(QChar::highSurrogate(code));
                        text += QChar(QChar::lowSurrogate(code));
                    } else {
                        text += QChar(ushort(code));
                    }
                    i = end;
                    continue;
                }
            }
        }
        text += ch;
    }
    return text;
}

} // namespace

QString RuleMatcher::plainText(const QString &html)
{
    if (!html.contains(QLatin1Char('<')) && !html.contains(QLatin1Char('&'))) {
        return html;
    }
    const QString text = withoutTags(html, true);
    // Encoded twice by the feed: tags that have only now become some
    return html.contains(QLatin1String("&lt;")) ? withoutTags(text, true) : text;
}

// --- ListRuleSearcher --------------------------------------------------------------

namespace {

QString idList(const QList<qint64> &ids)
{
    QStringList texts;
    for (qint64 id : ids) {
        texts << QString::number(id);
    }
    return texts.join(QLatin1Char(','));
}

// (477) An ended podcast is no reason to go: its episode matched when it came
bool lookInList(const QSqlDatabase &db, const ListRules &rules, const RuleMatcher &matcher, qint64 without,
                qint64 listId, RuleMatches *result)
{
    QSqlQuery q(db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT e.id, e.title, e.published, e.podcast_id, COALESCE(p.folder_id, 0),"
                             " q.auto_added = 0 OR e.position > 0 OR e.played <> 0,"
                             " COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url), e.duration, ")
              + (matcher.needsDescription() ? QStringLiteral("COALESCE(NULLIF(e.description_html, ''), e.description)") : QStringLiteral("''"))
              + QStringLiteral(" FROM queue q JOIN episodes e ON e.id = q.episode_id JOIN podcasts p ON p.id = e.podcast_id"
                               " WHERE q.list_id = ? ORDER BY e.published DESC, e.id DESC"));
    q.addBindValue(listId);
    if (!q.exec()) {
        qWarning("List rules: %s", qPrintable(q.lastError().text()));
        return false;
    }
    QList<RuleHit> hits;
    QList<ListEntry> staying;
    QSet<qint64> gone;
    while (q.next()) {
        RuleHit hit;
        hit.id = q.value(0).toLongLong();
        hit.title = q.value(1).toString();
        hit.published = q.value(2).toLongLong();
        hit.podcastId = q.value(3).toLongLong();
        hit.podcast = q.value(6).toString();
        hit.listId = listId;
        hit.duration = q.value(7).toInt();
        hits.append(hit);
        ListEntry entry;
        entry.id = hit.id;
        entry.podcastId = hit.podcastId;
        entry.published = hit.published;
        entry.fixed = q.value(5).toBool() || hit.id == without;
        if (entry.fixed || (rules.concerns(hit.podcastId, q.value(4).toLongLong())
                            && rules.lengthFits(hit.duration)
                            && matcher.matches(hit.title, q.value(8).toString(), hit.podcast))) {
            staying.append(entry);
        } else {
            gone.insert(hit.id);
        }
    }
    QSet<qint64> goneByAdding;
    QSet<qint64> goneByMoving;
    if (rules.newestOnly) {
        QList<ListEntry> withAdded = staying;
        QList<ListEntry> withMoved = staying;
        for (int i = result->hits.size() - 1; i >= 0; --i) {
            const RuleHit &hit = result->hits.at(i);
            if (hit.placed()) {
                continue;
            }
            ListEntry entry;
            entry.id = hit.id;
            entry.podcastId = hit.podcastId;
            entry.published = hit.published;
            if (ListEntry::notNewest(QList<ListEntry>(staying) << entry).contains(entry.id)) {
                // As at an update: the list has a newer one that stays
                result->hits.removeAt(i);
                --result->matching;
            } else {
                withAdded.append(entry);
            }
        }
        for (int i = result->fromPlaylist.size() - 1; i >= 0; --i) {
            const RuleHit &hit = result->fromPlaylist.at(i);
            ListEntry entry;
            entry.id = hit.id;
            entry.podcastId = hit.podcastId;
            entry.published = hit.published;
            if (ListEntry::notNewest(QList<ListEntry>(staying) << entry).contains(entry.id)) {
                for (int h = 0; h < result->hits.size(); ++h) {
                    if (result->hits.at(h).id == entry.id) {
                        result->hits[h].movable = false;    // stays in the playlist
                    }
                }
                result->fromPlaylist.removeAt(i);
            } else {
                withMoved.append(entry);
            }
        }
        gone += QSet<qint64>::fromList(ListEntry::notNewest(staying));
        goneByAdding = QSet<qint64>::fromList(ListEntry::notNewest(withAdded));
        goneByMoving = QSet<qint64>::fromList(ListEntry::notNewest(withMoved));
    }
    for (int i = 0; i < hits.size(); ++i) {
        const qint64 id = hits.at(i).id;
        const RuleMatches::Leaver leaver { hits.at(i), gone.contains(id), goneByAdding.contains(id), goneByMoving.contains(id) };
        if (leaver.always || leaver.byAdding || leaver.byMoving) {
            result->leavers.append(leaver);
        }
    }
    return true;
}

void lookIn(const QSqlDatabase &db, const ListRules &rules, qint64 without,
            const QAtomicInt *wanted, int number, qint64 listId, RuleMatches *result)
{
    const RuleMatcher matcher(rules);
    QStringList sources;
    if (!rules.podcasts.isEmpty()) {
        sources << QStringLiteral("p.id IN (%1)").arg(idList(rules.podcasts));
    }
    if (!rules.folders.isEmpty()) {
        sources << QStringLiteral("COALESCE(p.folder_id, 0) IN (%1)").arg(idList(rules.folders));
    }
    QSqlQuery q(db);
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT e.id, e.title, e.published, w.list_id,"
                               " COALESCE(NULLIF(p.custom_title, ''), NULLIF(p.title, ''), p.url), e.podcast_id, ")
                + (matcher.needsDescription() ? QStringLiteral("COALESCE(NULLIF(e.description_html, ''), e.description)") : QStringLiteral("''"))
                + QStringLiteral(", ") + Database::isBookSql(QStringLiteral("p"))
                + QStringLiteral(", e.duration, e.position, w.position, w.pinned"
                                 " FROM episodes e JOIN podcasts p ON p.id = e.podcast_id"
                                 " LEFT JOIN queue w ON w.episode_id = e.id"
                                 " WHERE e.played = 0 AND p.archived = 0 AND p.provisional = 0")
                // (478) Files of the user (audiobooks) only when their folder is chosen, and never
                // for "newest only": a book has an order, no news
                + (sources.isEmpty() || rules.newestOnly ? QStringLiteral(" AND NOT ") + Database::isBookSql(QStringLiteral("p")) : QString())
                + (sources.isEmpty() ? QString()
                                     : QStringLiteral(" AND (%1)").arg(sources.join(QStringLiteral(" OR "))))
                + QStringLiteral(" ORDER BY e.published DESC, e.id DESC"))) {
        qWarning("List rules: %s", qPrintable(q.lastError().text()));
        return;
    }
    QSet<qint64> podcasts;
    while (q.next()) {
        if (wanted && wanted->loadAcquire() != number) {
            return;
        }
        const qint64 podcastId = q.value(5).toLongLong();
        if (rules.newestOnly && podcasts.contains(podcastId)) {
            continue;       // the rows come newest first
        }
        const int duration = q.value(8).toInt();
        const bool fits = rules.lengthFits(duration);
        if (!fits && duration > 0) {
            continue;
        }
        const QString title = q.value(1).toString();
        const QString description = q.value(6).toString();
        const QString podcast = q.value(4).toString();
        if (!matcher.matches(title, description, podcast)) {
            continue;
        }
        if (!fits) {
            ++result->unknownLength;
            continue;
        }
        podcasts.insert(podcastId);
        ++result->matching;
        const bool movable = !q.value(3).isNull() && q.value(3).toLongLong() == 0 && q.value(9).toInt() <= 0
                && !q.value(11).toBool() && q.value(0).toLongLong() != without;
        const bool among = result->hits.size() < ListRuleSearcher::FillLimit;
        if (among || movable) {
            RuleHit hit;
            hit.id = q.value(0).toLongLong();
            hit.podcastId = podcastId;
            hit.published = q.value(7).toBool() ? 0 : q.value(2).toLongLong();      // (478) no date
            hit.listId = q.value(3).isNull() ? -1 : q.value(3).toLongLong();
            hit.podcast = podcast;
            hit.playing = hit.id == without;
            hit.duration = duration;
            hit.movable = movable;
            hit.queuePosition = q.value(10).toInt();
            matcher.explain(title, description, &hit, podcast);
            if (among) {
                result->hits.append(hit);
            }
            if (movable) {
                result->fromPlaylist.append(hit);
            }
        }
    }
    std::stable_sort(result->fromPlaylist.begin(), result->fromPlaylist.end(), [](const RuleHit &a, const RuleHit &b) {
        return a.queuePosition < b.queuePosition;
    });
    result->ok = listId <= 0 || lookInList(db, rules, matcher, without, listId, result);
}

class RuleJob : public QRunnable
{
public:
    RuleJob(ListRuleSearcher *owner, const QAtomicInt *wanted, int number, const QString &file,
            const ListRules &rules, qint64 without, qint64 listId)
        : m_owner(owner), m_wanted(wanted), m_number(number), m_file(file), m_rules(rules)
        , m_without(without), m_listId(listId)
    {
    }

    void run() override
    {
        if (m_wanted->loadAcquire() != m_number) {
            return;
        }
        RuleMatchesPtr matches(new RuleMatches(ListRuleSearcher::look(m_file, m_rules, m_without, m_wanted, m_number, m_listId)));
        QMetaObject::invokeMethod(m_owner, "onFinished", Qt::QueuedConnection, Q_ARG(RuleMatchesPtr, matches));
    }

private:
    ListRuleSearcher *m_owner;      // waits for the pool before it goes
    const QAtomicInt *m_wanted;
    int m_number;
    QString m_file;
    ListRules m_rules;
    qint64 m_without;
    qint64 m_listId;
};

} // namespace

ListRuleSearcher::ListRuleSearcher(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<RuleMatchesPtr>("RuleMatchesPtr");
    m_pool.setMaxThreadCount(1);
}

ListRuleSearcher::~ListRuleSearcher()
{
    stop();
    m_pool.waitForDone();
}

int ListRuleSearcher::start(const QString &databaseFile, const ListRules &rules, qint64 without, qint64 listId)
{
    m_wanted.storeRelease(++m_number);
    m_pool.clear();
    m_pool.start(new RuleJob(this, &m_wanted, m_number, databaseFile, rules, without, listId));
    return m_number;
}

void ListRuleSearcher::stop()
{
    m_wanted.storeRelease(0);
    m_pool.clear();
}

void ListRuleSearcher::onFinished(const RuleMatchesPtr &matches)
{
    if (matches->number == m_wanted.loadAcquire()) {
        emit finished(matches);
    }
}

RuleMatches ListRuleSearcher::look(const QString &databaseFile, const ListRules &rules, qint64 without,
                                   const QAtomicInt *wanted, int number, qint64 listId)
{
    RuleMatches result;
    result.number = number;
    result.listId = listId;
    if (!rules.isActive()) {
        result.ok = true;
        return result;
    }
    const QString connection = QStringLiteral("list-rules-") + QUuid::createUuid().toString();
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(databaseFile);
        if (db.open()) {
            QSqlQuery(db).exec(QStringLiteral("PRAGMA query_only=ON"));
            lookIn(db, rules, without, wanted, number, listId, &result);
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return result;
}
