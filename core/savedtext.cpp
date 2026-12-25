// SPDX-License-Identifier: GPL-3.0-or-later
#include "savedtext.h"

#include "database.h"
#include "transcriptsearch.h"

#include <QCryptographicHash>
#include <QDate>
#include <QHash>
#include <QRegularExpression>
#include <QStringList>

namespace SavedText {

namespace {

const QChar kBom(0xFEFF);

bool isHexDigits(const QString &s)
{
    for (int i = 0; i < s.size(); ++i) {
        const ushort c = s.at(i).unicode();
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex) {
            return false;
        }
    }
    return !s.isEmpty();
}

// Characters that never belong into a name or a note: C0 controls (tab and, for
// notes, the line break are handled by the caller), DEL, bidi controls
bool isBadChar(QChar c, bool keepNewline)
{
    const ushort u = c.unicode();
    if (u == '\t') {
        return false;
    }
    if (u == '\n') {
        return !keepNewline;
    }
    return u < 0x20 || u == 0x7F || (u >= 0x202A && u <= 0x202E) || (u >= 0x2066 && u <= 0x2069);
}

QString rtrimSpaces(const QString &s)
{
    int n = s.size();
    while (n > 0 && (s.at(n - 1) == QLatin1Char(' ') || s.at(n - 1) == QLatin1Char('\t'))) {
        --n;
    }
    return s.left(n);
}

// A part of a text of at most n characters, without cutting a surrogate pair
QString limited(const QString &s, int n)
{
    if (s.size() <= n) {
        return s;
    }
    int cut = n;
    if (cut > 0 && s.at(cut - 1).isHighSurrogate()) {
        --cut;
    }
    return s.left(cut);
}

QString validHash(const QString &value)
{
    return (value.size() == 16 && isHexDigits(value)) ? value.toLower() : QString();
}

QHash<QString, QString> parseAttrs(const QString &text)
{
    QHash<QString, QString> out;
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("\\s+")), QString::SkipEmptyParts);
    for (int i = 0; i < parts.size(); ++i) {
        const int eq = parts.at(i).indexOf(QLatin1Char('='));
        if (eq > 0) {
            out.insert(parts.at(i).left(eq), parts.at(i).mid(eq + 1));
        } else {
            out.insert(parts.at(i), QString());
        }
    }
    return out;
}

enum CommentKind { NoComment, HeaderComment, FolderComment, EpisodeComment, QuoteComment };

// "<!-- sailcast:ep ... -->" and, as an alternative some renderers keep
// invisible, "[//]: # (sailcast:ep ...)"
CommentKind matchComment(const QString &line, QString *attrs)
{
    QString inner;
    if (line.startsWith(QLatin1String("<!--")) && line.endsWith(QLatin1String("-->")) && line.size() >= 7) {
        inner = line.mid(4, line.size() - 7).trimmed();
    } else if (line.startsWith(QLatin1String("[//]:"))) {
        QString rest = line.mid(5).trimmed();
        if (!rest.startsWith(QLatin1Char('#'))) {
            return NoComment;
        }
        rest = rest.mid(1).trimmed();
        if (rest.size() < 2 || !rest.startsWith(QLatin1Char('(')) || !rest.endsWith(QLatin1Char(')'))) {
            return NoComment;
        }
        inner = rest.mid(1, rest.size() - 2).trimmed();
    } else {
        return NoComment;
    }
    struct Name { const char *text; CommentKind kind; };
    static const Name names[] = {
        { "sailcast-export", HeaderComment },
        { "sailcast:folder", FolderComment },
        { "sailcast:episode", EpisodeComment },
        { "sailcast:ep", EpisodeComment },
        { "sailcast:quote", QuoteComment }
    };
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        const QString name = QString::fromLatin1(names[i].text);
        if (inner == name || (inner.startsWith(name) && inner.at(name.size()).isSpace())) {
            if (attrs) {
                *attrs = inner.mid(name.size()).trimmed();
            }
            return names[i].kind;
        }
    }
    return NoComment;
}

struct Block {
    bool active;
    int folder;
    QString title;
    int comments;
    QHash<QString, QString> attrs;
    QList<Bookmark> bookmarks;
    QList<QStringList> notes;       // per bookmark: lines of the note
    Block() : active(false), folder(-1), comments(0) {}
};

} // namespace

int Doc::episodeCount() const
{
    int n = 0;
    for (int i = 0; i < folders.size(); ++i) {
        n += folders.at(i).episodes.size();
    }
    return n;
}

int Doc::favoriteCount() const
{
    int n = 0;
    for (int i = 0; i < folders.size(); ++i) {
        for (int j = 0; j < folders.at(i).episodes.size(); ++j) {
            if (folders.at(i).episodes.at(j).favorite) {
                ++n;
            }
        }
    }
    return n;
}

int Doc::bookmarkCount() const
{
    int n = 0;
    for (int i = 0; i < folders.size(); ++i) {
        for (int j = 0; j < folders.at(i).episodes.size(); ++j) {
            n += folders.at(i).episodes.at(j).bookmarks.size();
        }
    }
    return n;
}

bool Plan::changesAnything() const
{
    return favoritesNew > 0 || bookmarksNew > 0 || bookmarksCompleted > 0 || !newFolders.isEmpty()
            || [this]() {
                for (int i = 0; i < episodes.size(); ++i) {
                    if (episodes.at(i).move != PlanEpisode::NoMove) {
                        return true;
                    }
                }
                return false;
            }();
}

// --- Helpers -------------------------------------------------------------------

QString clock(int seconds)
{
    if (seconds < 0) {
        seconds = 0;
    }
    if (seconds > 999 * 3600 + 3599) {
        seconds = 999 * 3600 + 3599;      // the reader accepts at most 999 hours
    }
    const int h = seconds / 3600;
    const int m = (seconds / 60) % 60;
    const int s = seconds % 60;
    return QString::number(h) + QLatin1Char(':') + QString::number(m).rightJustified(2, QLatin1Char('0'))
            + QLatin1Char(':') + QString::number(s).rightJustified(2, QLatin1Char('0'));
}

QString cleanLine(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        const ushort u = c.unicode();
        if (u == '\n' || u == '\r' || u == 0x2028 || u == 0x2029) {
            out += QLatin1Char(' ');
        } else if (!isBadChar(c, false)) {
            out += c;
        }
    }
    return out.trimmed();
}

QString normalizeNote(const QString &text)
{
    QString t = text;
    t.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    t.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QString clean;
    clean.reserve(t.size());
    for (int i = 0; i < t.size(); ++i) {
        const QChar c = t.at(i);
        if (c.unicode() == 0x2028 || c.unicode() == 0x2029) {
            clean += QLatin1Char('\n');
        } else if (!isBadChar(c, true)) {
            clean += c;
        }
    }
    clean = limited(clean, MaxNoteChars);
    QStringList lines = clean.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        lines[i] = rtrimSpaces(lines.at(i));
    }
    while (!lines.isEmpty() && lines.last().isEmpty()) {
        lines.removeLast();
    }
    return lines.join(QLatin1String("\n"));
}

bool noteHolds(const QString &note, const QString &paragraph)
{
    QString written = note.trimmed();
    const bool cut = written.endsWith(QChar(0x2026));       // shortened in the middle of the paragraph
    if (cut) {
        written.chop(1);
    }
    const QString have = TranscriptText::fold(written).trimmed();
    const QString wanted = TranscriptText::fold(paragraph).trimmed();
    if (have.contains(wanted)) {
        return true;
    }
    if (!cut) {
        return false;
    }
    // Its end is the beginning of the paragraph (a few letters alone say nothing)
    for (int at = 0; at + 12 <= have.size(); ++at) {
        if (wanted.startsWith(have.midRef(at))) {
            return true;
        }
    }
    return false;
}

QString maskLine(const QString &line)
{
    if (line.isEmpty()) {
        return line;
    }
    const QChar first = line.at(0);
    if (QString::fromLatin1("#-*+>[`~<").indexOf(first) >= 0) {
        return QLatin1Char('\\') + line;
    }
    // "1. x" and "1) x" start a numbered list: escape the dot or the bracket
    int i = 0;
    while (i < line.size() && i < 9 && line.at(i).unicode() >= '0' && line.at(i).unicode() <= '9') {
        ++i;
    }
    if (i > 0 && i < line.size() && (line.at(i) == QLatin1Char('.') || line.at(i) == QLatin1Char(')'))) {
        return line.left(i) + QLatin1Char('\\') + line.mid(i);
    }
    return line;
}

QString hash16(const QString &text)
{
    const QByteArray hex = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QString::fromLatin1(hex.left(16));
}

QString stripUserinfo(const QString &url)
{
    const int scheme = url.indexOf(QLatin1String("://"));
    if (scheme < 0) {
        return url;
    }
    const int start = scheme + 3;
    int end = url.size();
    for (int i = start; i < url.size(); ++i) {
        const QChar c = url.at(i);
        if (c == QLatin1Char('/') || c == QLatin1Char('?') || c == QLatin1Char('#')) {
            end = i;
            break;
        }
    }
    const int at = url.mid(start, end - start).lastIndexOf(QLatin1Char('@'));
    if (at < 0) {
        return url;
    }
    return url.left(start) + url.mid(start + at + 1);
}

QString feedHash(const QString &feedUrl)
{
    const QString key = Database::feedKey(stripUserinfo(feedUrl.trimmed()));
    return key.isEmpty() ? QString() : hash16(key);
}

QString guidHash(const QString &guid)
{
    const QString g = guid.trimmed();
    return g.isEmpty() ? QString() : hash16(g);
}

QString mediaHash(const QString &mediaUrl)
{
    QString u = mediaUrl.trimmed();
    int cut = u.indexOf(QLatin1Char('#'));
    if (cut >= 0) {
        u = u.left(cut);
    }
    cut = u.indexOf(QLatin1Char('?'));
    if (cut >= 0) {
        u = u.left(cut);
    }
    const QString key = Database::feedKey(stripUserinfo(u));
    return key.isEmpty() ? QString() : hash16(key);
}

// --- Writing -------------------------------------------------------------------

QString render(const Doc &doc, const Header &header, bool withIds)
{
    QStringList out;
    const QString title = cleanLine(header.title);
    out << QStringLiteral("# ") + (title.isEmpty() ? QStringLiteral("Sailcast") : title);
    out << QString();
    const QString counts = cleanLine(header.counts);
    if (!counts.isEmpty()) {
        out << counts;
    }
    if (withIds) {
        QString app = header.appVersion;
        app.remove(QRegularExpression(QStringLiteral("[^0-9A-Za-z.]")));
        out << QStringLiteral("<!-- sailcast-export v=%1%2 -->").arg(FormatVersion)
                .arg(app.isEmpty() ? QString() : QStringLiteral(" app=") + app);
    } else if (header.readMarker) {
        out << QStringLiteral("<!-- sailcast-export v=%1 read -->").arg(FormatVersion);
    }

    for (int f = 0; f < doc.folders.size(); ++f) {
        const Folder &folder = doc.folders.at(f);
        if (folder.episodes.isEmpty()) {
            continue;
        }
        QString name = cleanLine(folder.name);
        if (name.isEmpty()) {
            name = QString(QChar(0x2013));
        }
        out << QString() << QString();
        out << QStringLiteral("## ") + name;
        if (withIds) {
            const QString kind = (folder.kind == QLatin1String("podcast") || folder.kind == QLatin1String("own"))
                    ? folder.kind : QStringLiteral("none");
            out << QStringLiteral("<!-- sailcast:folder kind=%1 -->").arg(kind);
        }
        for (int e = 0; e < folder.episodes.size(); ++e) {
            const Episode &ep = folder.episodes.at(e);
            QString epTitle = cleanLine(ep.title);
            if (epTitle.isEmpty()) {
                epTitle = QString(QChar(0x2026));
            }
            out << QString();
            out << QStringLiteral("### ") + epTitle;

            QStringList info;
            const QString podcast = cleanLine(ep.podcast);
            if (!podcast.isEmpty()) {
                info << podcast;
            }
            if (!cleanLine(ep.dateText).isEmpty()) {
                info << cleanLine(ep.dateText);
            }
            if (!cleanLine(ep.durationText).isEmpty()) {
                info << cleanLine(ep.durationText);
            }
            if (ep.favorite) {
                info << QString(QChar(0x2665));
            }
            if (!info.isEmpty()) {
                out << maskLine(info.join(QString::fromUtf8(" \xC2\xB7 ")));
            }
            const QString link = cleanLine(ep.link);
            // Only web links: the line has no prefix, so anything else could be read as a comment or quote
            const bool hasLink = (link.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
                                  || link.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
                    && !link.contains(QLatin1Char(' '));
            if (hasLink) {
                out << QString();
                out << link;
            }
            if (withIds) {
                QStringList keys;
                if (!ep.feedHash.isEmpty()) {
                    keys << QStringLiteral("f=") + ep.feedHash;
                }
                if (!ep.guidHash.isEmpty()) {
                    keys << QStringLiteral("g=") + ep.guidHash;
                }
                if (!ep.mediaHash.isEmpty()) {
                    keys << QStringLiteral("m=") + ep.mediaHash;
                }
                if (!ep.published.isEmpty()) {
                    keys << QStringLiteral("p=") + ep.published;
                }
                if (ep.favorite) {
                    keys << QStringLiteral("fav=") + QString::number(ep.favTime);
                }
                if (ep.bookmarkTime > 0) {
                    keys << QStringLiteral("bm=") + QString::number(ep.bookmarkTime);
                }
                if (ep.moved) {
                    keys << QStringLiteral("mv=1");
                }
                out << QStringLiteral("<!-- sailcast:ep ") + keys.join(QLatin1String(" ")) + QStringLiteral(" -->");
            }
            if (!ep.bookmarks.isEmpty()) {
                out << QString();
            }
            for (int b = 0; b < ep.bookmarks.size(); ++b) {
                const Bookmark &bm = ep.bookmarks.at(b);
                QString line = QStringLiteral("- ") + clock(bm.seconds);
                const QString bname = cleanLine(bm.name);
                if (!bname.isEmpty()) {
                    line += QString::fromUtf8(" \xE2\x80\x93 ") + bname;
                }
                out << line;
                const QString note = normalizeNote(bm.note);
                if (!note.isEmpty()) {
                    const QStringList nl = note.split(QLatin1Char('\n'));
                    for (int i = 0; i < nl.size(); ++i) {
                        QString nline = nl.at(i).isEmpty() ? QStringLiteral("  >") : QStringLiteral("  > ") + nl.at(i);
                        // A line break inside a paragraph needs two spaces at the end
                        if (!nl.at(i).isEmpty() && i + 1 < nl.size() && !nl.at(i + 1).isEmpty()) {
                            nline += QLatin1String("  ");
                        }
                        out << nline;
                    }
                }
                const QString quote = cleanLine(bm.quote);
                if (!quote.isEmpty()) {
                    // Apart from the note above, else both are one quote
                    out << (withIds ? QStringLiteral("  <!-- sailcast:quote -->") : QString());
                    out << QStringLiteral("  > ") + maskLine(quote);
                    out << QStringLiteral("  >");
                    QStringList from;
                    if (!cleanLine(bm.quoteSpeaker).isEmpty()) {
                        from << cleanLine(bm.quoteSpeaker);
                    }
                    from << clock(bm.quoteSeconds);
                    if (hasLink) {
                        from << link;
                    }
                    out << QString::fromUtf8("  > \xE2\x80\x94 ") + from.join(QString::fromUtf8(" \xC2\xB7 "));
                }
            }
        }
    }
    out << QString();
    return out.join(QLatin1String("\n"));
}

// --- Reading -------------------------------------------------------------------

bool parseBytes(const QByteArray &bytes, Doc *doc, ParseStats *stats)
{
    ParseStats local;
    ParseStats &st = stats ? *stats : local;
    st = ParseStats();
    if (bytes.size() > MaxFileBytes) {
        st.error = TooLarge;
        return false;
    }
    // UTF-16 (with or without a byte order mark) and binary files
    const QByteArray head = bytes.left(4096);
    if (bytes.startsWith("\xFF\xFE") || bytes.startsWith("\xFE\xFF") || head.contains('\0')) {
        st.error = NotText;
        return false;
    }
    return parse(QString::fromUtf8(bytes.constData(), bytes.size()), doc, &st);
}

bool parse(const QString &textIn, Doc *doc, ParseStats *stats)
{
    ParseStats local;
    ParseStats &st = stats ? *stats : local;
    st = ParseStats();
    Doc out;

    QString text = textIn;
    if (text.startsWith(kBom)) {
        text.remove(0, 1);
    }
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = text.split(QLatin1Char('\n'));

    static const QRegularExpression reBookmark(QString::fromUtf8(
        "^ {0,3}(?:[-*+]|\\d{1,3}[.)])\\s+(\\d{1,3}):([0-5]\\d):([0-5]\\d)(?:[\\s:]*[\\x{2013}\\x{2014}\\x{2212}-]*\\s*(.*))?$"));
    // A line that looks like a bookmark but does not fit (hours over 999, minutes over 59 ...) is counted
    static const QRegularExpression reNearBookmark(QStringLiteral("^ {0,3}(?:[-*+]|\\d+[.)])\\s+\\d+:\\d\\d"));
    static const QRegularExpression reNote(QStringLiteral("^\\s*>( ?)(.*)$"));

    bool headerFound = false;
    bool commentSeen = false;
    bool readOnly = false;
    int version = FormatVersion;
    int curFolder = -1;
    bool folderPending = false;     // a folder comment may follow its "##" line
    Block block;
    bool tooMany = false;
    bool inQuote = false;           // (474) after a quote comment, up to the first line without ">"

    struct Finisher {
        static void finish(Block &b, Doc &d, ParseStats &s, bool &many)
        {
            if (!b.active) {
                return;
            }
            const QString f = validHash(b.attrs.value(QStringLiteral("f")));
            const QString g = validHash(b.attrs.value(QStringLiteral("g")));
            const QString m = validHash(b.attrs.value(QStringLiteral("m")));
            if (b.comments != 1 || (f.isEmpty() && g.isEmpty() && m.isEmpty())) {
                ++s.skippedBlocks;
                s.notRead += b.bookmarks.size();
                b = Block();
                return;
            }
            Episode ep;
            ep.title = b.title;
            ep.feedHash = f;
            ep.guidHash = g;
            ep.mediaHash = m;
            const QString p = b.attrs.value(QStringLiteral("p"));
            static const QRegularExpression reDate(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}$"));
            ep.published = (reDate.match(p).hasMatch() && QDate::fromString(p, QStringLiteral("yyyy-MM-dd")).isValid()) ? p : QString();
            ep.favorite = b.attrs.contains(QStringLiteral("fav"));
            ep.favTime = qMax<qint64>(0, b.attrs.value(QStringLiteral("fav")).toLongLong());
            ep.bookmarkTime = qMax<qint64>(0, b.attrs.value(QStringLiteral("bm")).toLongLong());
            ep.moved = b.attrs.value(QStringLiteral("mv")) == QLatin1String("1");
            for (int i = 0; i < b.bookmarks.size(); ++i) {
                Bookmark bm = b.bookmarks.at(i);
                bm.note = normalizeNote(b.notes.at(i).join(QLatin1String("\n")));
                ep.bookmarks.append(bm);
            }
            d.folders[b.folder].episodes.append(ep);
            ++s.episodes;
            s.bookmarks += ep.bookmarks.size();
            if (s.episodes > MaxEpisodes || s.bookmarks > MaxBookmarks) {
                many = true;
            }
            b = Block();
        }
    };

    for (int i = 0; i < lines.size() && !tooMany; ++i) {
        if (lines.at(i).size() > MaxLineChars) {
            if (lines.at(i).startsWith(QLatin1Char('#'))) {
                Finisher::finish(block, out, st, tooMany);   // do not let the lines after it join the block before
            }
            ++st.notRead;
            continue;
        }
        const QString line = rtrimSpaces(lines.at(i));
        if (line.isEmpty()) {
            inQuote = false;
            continue;
        }
        if (inQuote && line.trimmed().startsWith(QLatin1Char('>'))) {
            continue;
        }
        inQuote = matchComment(line.trimmed(), nullptr) == QuoteComment;
        if (inQuote) {
            continue;
        }

        QString attrs;
        const CommentKind kind = matchComment(line, &attrs);
        if (kind == HeaderComment) {
            // Anywhere in the text (Notes or a mail may put lines in front; two exports may be joined):
            // the highest version and any "read" count
            commentSeen = true;
            headerFound = true;
            const QHash<QString, QString> h = parseAttrs(attrs);
            bool ok = false;
            const int v = h.value(QStringLiteral("v")).toInt(&ok);
            version = qMax(version, ok ? v : FormatVersion);
            if (h.contains(QStringLiteral("read"))) {
                readOnly = true;
            }
            continue;
        }
        if (kind == FolderComment) {
            commentSeen = true;
            if (folderPending && curFolder >= 0) {
                const QString k = parseAttrs(attrs).value(QStringLiteral("kind"));
                if (k == QLatin1String("podcast") || k == QLatin1String("own") || k == QLatin1String("none")) {
                    out.folders[curFolder].kind = k;
                }
            }
            folderPending = false;
            continue;
        }
        folderPending = false;
        if (kind == EpisodeComment) {
            commentSeen = true;
            if (block.active) {
                if (++block.comments == 1) {
                    block.attrs = parseAttrs(attrs);
                }
            } else {
                ++st.notRead;
            }
            continue;
        }

        const QString folderName = line.startsWith(QLatin1String("## ")) ? limited(cleanLine(line.mid(3)), 200) : QString();
        if (!folderName.isEmpty()) {
            Finisher::finish(block, out, st, tooMany);
            Folder f;
            f.name = folderName;
            out.folders.append(f);
            curFolder = out.folders.size() - 1;
            folderPending = true;
            continue;
        }
        const QString blockTitle = line.startsWith(QLatin1String("### ")) ? limited(cleanLine(line.mid(4)), 200) : QString();
        if (!blockTitle.isEmpty()) {
            Finisher::finish(block, out, st, tooMany);
            if (curFolder < 0) {
                out.folders.append(Folder());       // before any "##": folder unknown
                curFolder = 0;
            }
            block = Block();
            block.active = true;
            block.folder = curFolder;
            block.title = blockTitle;
            continue;
        }

        QString probe = line;
        probe.replace(QChar(0x00A0), QLatin1Char(' '));
        const QRegularExpressionMatch bm = reBookmark.match(probe);
        if (bm.hasMatch()) {
            if (!block.active) {
                ++st.notRead;
                continue;
            }
            Bookmark b;
            b.seconds = bm.captured(1).toInt() * 3600 + bm.captured(2).toInt() * 60 + bm.captured(3).toInt();
            b.name = limited(cleanLine(bm.captured(4)), 1000);
            block.bookmarks.append(b);
            block.notes.append(QStringList());
            continue;
        }
        const QRegularExpressionMatch nm = reNote.match(line);
        if (nm.hasMatch()) {
            if (!block.active || block.bookmarks.isEmpty()) {
                ++st.notRead;
                continue;
            }
            block.notes.last().append(nm.captured(2));
            continue;
        }
        if (reNearBookmark.match(probe).hasMatch()) {
            ++st.notRead;
            continue;
        }
        // Everything else (title, counts, info line, link) is not read
    }
    Finisher::finish(block, out, st, tooMany);

    if (tooMany) {
        st.error = TooLarge;
        return false;
    }
    st.version = version;
    if (!headerFound && !commentSeen) {
        // (462) The reading version has no comment lines at all: its title still names the app
        QString first = textIn.trimmed();
        if (first.startsWith(QChar(0xFEFF))) {
            first = first.mid(1);
        }
        st.error = first.startsWith(QStringLiteral("# Sailcast \u2013 ")) && first.contains(QStringLiteral("\n## "))
                ? ReadOnlyCopy : NotSailcast;
        return false;
    }
    if (version > FormatVersion) {
        st.error = NewerVersion;
        return false;
    }
    if (readOnly) {
        st.error = ReadOnlyCopy;
        return false;
    }
    if (doc) {
        *doc = out;
    }
    return true;
}

} // namespace SavedText
