// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcriptsearch.h"

#include <QByteArrayMatcher>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRunnable>
#include <QSaveFile>

#include <algorithm>

namespace TranscriptText {

QString fold(const QString &text, QVector<int> *positions)
{
    QString out;
    out.reserve(text.size() + 8);
    if (positions) {
        positions->clear();
        positions->reserve(text.size() + 8);
    }
    const auto add = [&out, positions](QChar c, int from) {
        out += c;
        if (positions) {
            positions->append(from);
        }
    };
    for (int i = 0; i < text.size(); ++i) {
        QChar c = text.at(i);
        const ushort u = c.unicode();
        if (u < 0x80) {
            if (u <= 0x20) {
                if (!out.isEmpty() && out.at(out.size() - 1) != QLatin1Char(' ')) {
                    add(QLatin1Char(' '), i);
                }
            } else {
                add(u >= 'A' && u <= 'Z' ? QChar(ushort(u + 32)) : c, i);
            }
            continue;
        }
        if (c.isSpace()) {
            if (!out.isEmpty() && out.at(out.size() - 1) != QLatin1Char(' ')) {
                add(QLatin1Char(' '), i);
            }
            continue;
        }
        // Soft hyphen, characters without a width
        if (u == 0x00AD || (u >= 0x200B && u <= 0x200F) || u == 0x2060 || u == 0xFEFF) {
            continue;
        }
        if (c.category() == QChar::Mark_NonSpacing) {
            const QChar before = out.isEmpty() ? QChar() : out.at(out.size() - 1);
            if (u == 0x0308 && (before == QLatin1Char('a') || before == QLatin1Char('o') || before == QLatin1Char('u'))) {
                add(QLatin1Char('e'), i);
            }
            continue;
        }
        switch (u) {
        case 0x2018: case 0x2019: case 0x201A: case 0x02BC: add(QLatin1Char('\''), i); continue;
        case 0x201C: case 0x201D: case 0x201E: case 0x00AB: case 0x00BB: add(QLatin1Char('"'), i); continue;
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: add(QLatin1Char('-'), i); continue;
        default: break;
        }
        c = c.toLower();
        switch (c.unicode()) {
        case 0x00E4: add(QLatin1Char('a'), i); add(QLatin1Char('e'), i); continue;
        case 0x00F6: add(QLatin1Char('o'), i); add(QLatin1Char('e'), i); continue;
        case 0x00FC: add(QLatin1Char('u'), i); add(QLatin1Char('e'), i); continue;
        case 0x00DF: add(QLatin1Char('s'), i); add(QLatin1Char('s'), i); continue;
        default: break;
        }
        // The letter without its accents. Only Latin ones: elsewhere (Korean, Japanese) the parts
        // are more than accents
        for (int step = 0; step < 3 && c.unicode() < 0x2000 && c.decompositionTag() == QChar::Canonical; ++step) {
            const QString parts = c.decomposition();
            if (parts.isEmpty() || parts.at(0).script() != QChar::Script_Latin) {
                break;
            }
            c = parts.at(0);
        }
        add(c, i);
    }
    return out;
}

QList<Range> find(const QString &text, const QString &foldedNeedle)
{
    QList<Range> ranges;
    if (foldedNeedle.isEmpty()) {
        return ranges;
    }
    QVector<int> positions;
    const QString folded = fold(text, &positions);
    int from = 0;
    while (true) {
        const int at = folded.indexOf(foldedNeedle, from);
        if (at < 0) {
            return ranges;
        }
        Range range;
        range.at = positions.at(at);
        int end = positions.at(at + foldedNeedle.size() - 1) + 1;
        while (end < text.size() && (text.at(end).category() == QChar::Mark_NonSpacing || text.at(end).isLowSurrogate())) {
            ++end;
        }
        range.length = end - range.at;
        // "a" twice in "ä": one mark
        if (ranges.isEmpty() || range.at >= ranges.last().at + ranges.last().length) {
            ranges.append(range);
        }
        from = at + foldedNeedle.size();
    }
}

QString markup(const QString &text, const QString &foldedNeedle, const QString &color)
{
    QString out;
    int from = 0;
    const QList<Range> ranges = find(text, foldedNeedle);
    for (int i = 0; i < ranges.size(); ++i) {
        out += text.mid(from, ranges.at(i).at - from).toHtmlEscaped() + QStringLiteral("<b><font color=\"") + color
                + QStringLiteral("\">") + text.mid(ranges.at(i).at, ranges.at(i).length).toHtmlEscaped()
                + QStringLiteral("</font></b>");
        from = ranges.at(i).at + ranges.at(i).length;
    }
    return out + text.mid(from).toHtmlEscaped();
}

QString excerpt(const QString &text, const QString &foldedNeedle)
{
    const int Before = 60;
    const int After = 110;
    const QList<Range> ranges = find(text, foldedNeedle);
    const int at = ranges.isEmpty() ? 0 : ranges.first().at;
    const int matchEnd = ranges.isEmpty() ? 0 : at + ranges.first().length;
    int start = qMax(0, at - Before);
    int end = qMin(text.size(), matchEnd + After);
    if (start > 0) {
        const int space = text.indexOf(QLatin1Char(' '), start);
        if (space >= 0 && space < at) {
            start = space + 1;
        } else if (text.at(start).isLowSurrogate()) {
            --start;
        }
    }
    if (end < text.size()) {
        const int space = text.lastIndexOf(QLatin1Char(' '), end);
        if (space > matchEnd) {
            end = space;
        } else if (text.at(end).isLowSurrogate()) {
            ++end;
        }
    }
    return (start > 0 ? QStringLiteral("\u2026 ") : QString()) + text.mid(start, end - start)
            + (end < text.size() ? QStringLiteral(" \u2026") : QString());
}

} // namespace TranscriptText

// --- Index files -----------------------------------------------------------------

namespace {

const quint32 IndexMagic = 0x53435458;      // "SCTX"
const quint8 IndexVersion = 2;              // another way of folding or of cutting into paragraphs: count up

qint64 timeOf(const QFileInfo &info)
{
    return info.lastModified().toMSecsSinceEpoch();
}

} // namespace

QString TranscriptIndex::fileOf(const QString &key) const
{
    return m_folder + QLatin1Char('/') + key + QStringLiteral(".idx");
}

static QByteArray foldedOf(const Transcript::Result &transcript)
{
    QByteArray folded;
    for (int i = 0; transcript.error == Transcript::NoError && i < transcript.blocks.size(); ++i) {
        folded += TranscriptText::fold(transcript.blocks.at(i).text).toUtf8();
        folded += '\n';
    }
    return folded;
}

static void writeIndex(const QString &name, const QFileInfo &original, const QByteArray &folded)
{
    if (!QDir().mkpath(QFileInfo(name).absolutePath())) {
        return;
    }
    QSaveFile file(name);
    if (!file.open(QIODevice::WriteOnly)) {
        return;     // without it the search only takes longer
    }
    QDataStream out(&file);
    out.setVersion(QDataStream::Qt_5_6);
    out << IndexMagic << IndexVersion << original.size() << timeOf(original) << qCompress(folded, 1);
    if (out.status() == QDataStream::Ok) {
        file.commit();
    }
}

void TranscriptIndex::write(const QString &key, const QString &path, const Transcript::Result &transcript) const
{
    if (!m_folder.isEmpty()) {
        writeIndex(fileOf(key), QFileInfo(path), foldedOf(transcript));
    }
}

QByteArray TranscriptIndex::folded(const QString &key, const QString &path, Transcript::Format expected) const
{
    const QFileInfo original(path);
    if (!original.isFile()) {
        return QByteArray();
    }
    if (!m_folder.isEmpty()) {
        QFile file(fileOf(key));
        if (file.open(QIODevice::ReadOnly)) {
            QDataStream in(&file);
            in.setVersion(QDataStream::Qt_5_6);
            quint32 magic = 0;
            quint8 version = 0;
            qint64 size = -1;
            qint64 time = -1;
            QByteArray packed;
            in >> magic >> version >> size >> time;
            if (in.status() == QDataStream::Ok && magic == IndexMagic && version == IndexVersion
                    && size == original.size() && time == timeOf(original)) {
                in >> packed;
                // An empty text is stored as its four bytes of length
                if (in.status() == QDataStream::Ok && packed.size() >= 4) {
                    const QByteArray folded = qUncompress(packed);
                    if (!folded.isEmpty() || packed.startsWith(QByteArray(4, '\0'))) {
                        return folded;
                    }
                }
            }
        }
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    const QByteArray folded = foldedOf(Transcript::parse(file.read(Transcript::MaxBytes + 1), expected));
    if (!m_folder.isEmpty()) {
        writeIndex(fileOf(key), original, folded);
    }
    return folded;
}

void TranscriptIndex::removeOthers(const QSet<QString> &keys) const
{
    if (m_folder.isEmpty()) {
        return;
    }
    const QStringList files = QDir(m_folder).entryList(QStringList(QStringLiteral("*.idx")), QDir::Files);
    for (int i = 0; i < files.size(); ++i) {
        if (!keys.contains(files.at(i).section(QLatin1Char('.'), 0, 0))) {
            QFile::remove(m_folder + QLatin1Char('/') + files.at(i));
        }
    }
}

// --- Search ----------------------------------------------------------------------

namespace {

// The pool is a member of the searcher and waits for its jobs, so the target outlives them
class SearchJob : public QRunnable
{
public:
    SearchJob(QObject *target, QAtomicInt *wanted, int number, const TranscriptIndex &index, const QString &term,
              const QList<TranscriptSearcher::Item> &items)
        : m_target(target), m_wanted(wanted), m_number(number), m_index(index)
        , m_needle(TranscriptText::fold(term.trimmed())), m_items(items) {}

    void run() override
    {
        TranscriptHitsPtr hits(new TranscriptHits);
        hits->number = m_number;
        const QByteArray bytes = m_needle.toUtf8();
        const QByteArrayMatcher matcher(bytes);
        QElapsedTimer clock;
        clock.start();
        for (int i = 0; i < m_items.size() && !bytes.isEmpty(); ++i) {
            if (m_wanted->loadAcquire() != m_number) {
                return;
            }
            if (clock.elapsed() >= 500) {
                clock.restart();
                QMetaObject::invokeMethod(m_target, "onProgress", Qt::QueuedConnection, Q_ARG(int, m_number),
                                          Q_ARG(int, i), Q_ARG(int, m_items.size()));
            }
            const TranscriptSearcher::Item &item = m_items.at(i);
            const TranscriptHit hit = look(item, bytes, matcher);
            ++hits->searched;
            if (hit.count == 0) {
                continue;
            }
            hits->list.append(hit);
            if (hits->list.size() >= TranscriptSearcher::MaxEpisodes && i + 1 < m_items.size()) {
                hits->more = true;
                break;
            }
        }
        if (m_wanted->loadAcquire() != m_number) {
            return;
        }
        QMetaObject::invokeMethod(m_target, "onFinished", Qt::QueuedConnection, Q_ARG(TranscriptHitsPtr, hits));
        QSet<QString> keys;
        for (int i = 0; i < m_items.size(); ++i) {
            keys.insert(m_items.at(i).key);
        }
        m_index.removeOthers(keys);
    }

private:
    TranscriptHit look(const TranscriptSearcher::Item &item, const QByteArray &needle, const QByteArrayMatcher &matcher) const
    {
        TranscriptHit hit;
        hit.episodeId = item.episodeId;
        const QByteArray folded = m_index.folded(item.key, item.path, item.format);
        QList<int> rows;
        int row = 0;
        int counted = 0;        // up to here the lines are counted
        int at = matcher.indexIn(folded, 0);
        while (at >= 0) {
            row += int(std::count(folded.constData() + counted, folded.constData() + at, '\n'));
            counted = at;
            ++hit.count;
            if (rows.size() < TranscriptSearcher::MaxPassages) {
                rows.append(row);
            }
            const int lineEnd = folded.indexOf('\n', at + needle.size());
            at = lineEnd < 0 ? -1 : matcher.indexIn(folded, lineEnd + 1);
        }
        if (rows.isEmpty()) {
            return hit;
        }
        // The passages as they were written, from the original
        QFile file(item.path);
        if (!file.open(QIODevice::ReadOnly)) {
            return TranscriptHit();
        }
        const Transcript::Result transcript = Transcript::parse(file.read(Transcript::MaxBytes + 1), item.format);
        for (int i = 0; i < rows.size() && rows.at(i) < transcript.blocks.size(); ++i) {
            const TranscriptBlock &b = transcript.blocks.at(rows.at(i));
            TranscriptPassage passage;
            passage.row = rows.at(i);
            passage.startMs = transcript.timed ? b.startMs : -1;
            passage.text = TranscriptText::excerpt(b.text, m_needle);
            hit.passages.append(passage);
        }
        // Replaced by another one a moment ago
        return hit.passages.isEmpty() ? TranscriptHit() : hit;
    }

    QObject *m_target;
    QAtomicInt *m_wanted;
    int m_number;
    TranscriptIndex m_index;
    QString m_needle;
    QList<TranscriptSearcher::Item> m_items;
};

} // namespace

TranscriptSearcher::TranscriptSearcher(const TranscriptIndex &index, QObject *parent)
    : QObject(parent)
    , m_index(index)
{
    qRegisterMetaType<TranscriptHitsPtr>("TranscriptHitsPtr");
    m_pool.setMaxThreadCount(1);
}

TranscriptSearcher::~TranscriptSearcher()
{
    stop();
    m_pool.waitForDone();
}

int TranscriptSearcher::start(const QString &term, const QList<Item> &items)
{
    m_wanted.storeRelease(++m_number);
    m_pool.clear();
    m_pool.start(new SearchJob(this, &m_wanted, m_number, m_index, term, items));
    return m_number;
}

void TranscriptSearcher::stop()
{
    m_wanted.storeRelease(++m_number);
    m_pool.clear();
}

void TranscriptSearcher::onProgress(int number, int done, int total)
{
    if (number == m_number) {
        emit progress(number, done, total);
    }
}

void TranscriptSearcher::onFinished(const TranscriptHitsPtr &hits)
{
    if (hits->number == m_number) {
        emit finished(hits);
    }
}
