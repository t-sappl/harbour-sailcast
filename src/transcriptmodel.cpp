// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcriptmodel.h"

#include "appcore.h"

#include <algorithm>

namespace {
const qint64 HeadEveryMs = 60000;
const int NoteLength = 1000;
}

TranscriptModel::TranscriptModel(QObject *parent)
    : QAbstractListModel(parent)
{
    TranscriptManager *manager = AppCore::instance()->transcripts();
    connect(manager, &TranscriptManager::opened, this, [this](int number, const TranscriptPtr &transcript) {
        if (number != m_number) {
            return;
        }
        m_number = 0;
        beginResetModel();
        m_transcript = transcript;
        findHeads();
        placeBookmarks();
        placeChapters();
        endResetModel();
        findMatches();
        emit readingChanged();
        emit contentChanged();
    });
    connect(manager, &TranscriptManager::stored, this, [this](qint64 id) {
        if (id == m_episodeId) {
            read();
        }
    });
    connect(manager, &TranscriptManager::changed, this, [this](qint64 id) {
        // Removed
        if (id == m_episodeId && m_transcript && !AppCore::instance()->transcripts()->info(id).stored) {
            read();
        }
    });
}

void TranscriptModel::setEpisodeId(int id)
{
    if (id == m_episodeId) {
        return;
    }
    m_episodeId = id;
    emit episodeIdChanged();
    read();
}

void TranscriptModel::read()
{
    m_number = m_episodeId > 0 ? AppCore::instance()->transcripts()->open(m_episodeId) : 0;
    if (!m_number && m_transcript) {
        beginResetModel();
        m_transcript.clear();
        m_heads.clear();
        m_turns.clear();
        m_voices.clear();
        m_marksAt.clear();
        m_chapterAt.clear();
        endResetModel();
        findMatches();
        emit contentChanged();
    }
    emit readingChanged();
}

void TranscriptModel::findHeads()
{
    m_heads.clear();
    m_turns.clear();
    m_voices.clear();
    QStringList names;          // three are enough to know
    for (int i = 0; i < m_transcript->blocks.size() && names.size() < 3; ++i) {
        const QString &name = m_transcript->blocks.at(i).speaker;
        if (!name.isEmpty() && !names.contains(name)) {
            names.append(name);
        }
    }
    int voice = 0;
    QString lastName;
    qint64 last = -1;
    for (int i = 0; i < m_transcript->blocks.size(); ++i) {
        const TranscriptBlock &b = m_transcript->blocks.at(i);
        const bool otherSpeaker = i == 0 || b.speaker != m_transcript->blocks.at(i - 1).speaker;
        const bool late = m_transcript->timed && (last < 0 || b.startMs - last >= HeadEveryMs);
        // Without times only a name can stand there
        const bool head = (otherSpeaker && (m_transcript->timed || !b.speaker.isEmpty())) || late;
        if (head) {
            last = b.startMs;
        }
        m_heads.append(head);
        m_turns.append(otherSpeaker);
        // Without a name: the look of the first one, and nobody's turn
        if (!b.speaker.isEmpty() && b.speaker != lastName) {
            voice = names.size() == 2 ? names.indexOf(b.speaker) : lastName.isEmpty() ? 0 : 1 - voice;
            lastName = b.speaker;
        }
        m_voices.append(b.speaker.isEmpty() || names.size() < 2 ? 0 : voice);
    }
}

void TranscriptModel::findMatches()
{
    m_matches.clear();
    if (m_transcript && !m_needle.isEmpty()) {
        for (int i = 0; i < m_transcript->blocks.size(); ++i) {
            if (TranscriptText::fold(m_transcript->blocks.at(i).text).contains(m_needle)) {
                m_matches.append(i);
            }
        }
    }
    emit searchChanged();
}

// --- Bookmarks and chapters (478) ---

namespace {
// A bookmark set in the transcript has the paragraph as its note: not said twice. What the user
// wrote after it stays
QString ownWords(const QString &note, const TranscriptBlock &b)
{
    QString rest = note;
    const QString named = b.speaker + QStringLiteral(": ");
    if (!b.speaker.isEmpty() && rest.startsWith(named)) {
        rest = rest.mid(named.size());
    }
    if (!b.text.isEmpty() && rest.startsWith(b.text)) {
        return rest.mid(b.text.size()).trimmed();
    }
    // Shortened when it was set
    if (rest.endsWith(QChar(0x2026))) {
        rest.chop(1);
        rest = rest.trimmed();
        if (!rest.isEmpty() && b.text.startsWith(rest)) {
            return QString();
        }
    }
    return note;
}
}

void TranscriptModel::placeBookmarks()
{
    m_marksAt.clear();
    if (!timed()) {
        return;
    }
    for (int i = 0; i < m_bookmarks.size(); ++i) {
        const QVariantMap mark = m_bookmarks.at(i).toMap();
        const int position = mark.value(QStringLiteral("position")).toInt();
        // Before the first paragraph (music): the first one
        const int row = qMax(0, rowAt(double(TranscriptManager::spokenAt(position))));
        QVariantMap map;
        map.insert(QStringLiteral("bookmarkId"), mark.value(QStringLiteral("bookmarkId")));
        map.insert(QStringLiteral("position"), position);
        map.insert(QStringLiteral("title"), mark.value(QStringLiteral("title")).toString());
        const QString note = mark.value(QStringLiteral("note")).toString().trimmed();
        map.insert(QStringLiteral("note"), row < count() ? ownWords(note, m_transcript->blocks.at(row)) : note);
        QVariantList &here = m_marksAt[row];
        int at = here.size();
        while (at > 0 && here.at(at - 1).toMap().value(QStringLiteral("position")).toInt() > position) {
            --at;
        }
        here.insert(at, map);
    }
}

void TranscriptModel::placeChapters()
{
    m_chapterAt.clear();
    if (!timed()) {
        return;
    }
    for (int i = 0; i < m_chapters.size(); ++i) {
        const QVariantMap chapter = m_chapters.at(i).toMap();
        const QString title = chapter.value(QStringLiteral("title")).toString().simplified();
        const double start = chapter.value(QStringLiteral("start")).toDouble();
        if (title.isEmpty()) {
            continue;
        }
        // The first paragraph that begins there; one that began a moment earlier belongs to it too
        int row = qMax(0, rowAt(start));
        if (startOf(row) < start - 2000 && row + 1 < count()) {
            ++row;
        }
        QString &here = m_chapterAt[row];
        here += (here.isEmpty() ? QString() : QStringLiteral("\n")) + title;
    }
}

void TranscriptModel::tellRows(const QList<int> &rows, int role)
{
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i) < count()) {
            emit dataChanged(index(rows.at(i)), index(rows.at(i)), QVector<int>() << role);
        }
    }
}

void TranscriptModel::setBookmarks(const QVariantList &bookmarks)
{
    if (bookmarks == m_bookmarks) {
        return;
    }
    m_bookmarks = bookmarks;
    const QMap<int, QVariantList> before = m_marksAt;
    placeBookmarks();
    QList<int> rows;
    for (int row : (before.keys() + m_marksAt.keys()).toSet()) {
        if (before.value(row) != m_marksAt.value(row)) {
            rows.append(row);
        }
    }
    tellRows(rows, MarksRole);
    emit bookmarksChanged();
}

void TranscriptModel::setChapters(const QVariantList &chapters)
{
    if (chapters == m_chapters) {
        return;
    }
    m_chapters = chapters;
    const QList<int> before = m_chapterAt.keys();
    placeChapters();
    tellRows((before + m_chapterAt.keys()).toSet().toList(), ChapterRole);
    emit chaptersChanged();
}

int TranscriptModel::nextMarkedRow(int row) const
{
    if (m_marksAt.isEmpty()) {
        return -1;
    }
    const QMap<int, QVariantList>::const_iterator it = m_marksAt.upperBound(row);
    return it == m_marksAt.constEnd() ? m_marksAt.firstKey() : it.key();
}

void TranscriptModel::setSearch(const QString &text)
{
    const QString wanted = text.trimmed();
    if (wanted == m_search) {
        return;
    }
    m_search = wanted;
    m_needle = TranscriptText::fold(wanted);
    findMatches();
    if (count() > 0) {
        emit dataChanged(index(0), index(count() - 1), QVector<int>() << MatchRole);
    }
}

int TranscriptModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant TranscriptModel::data(const QModelIndex &index, int role) const
{
    if (index.row() < 0 || index.row() >= count()) {
        return QVariant();
    }
    const TranscriptBlock &b = m_transcript->blocks.at(index.row());
    switch (role) {
    case StartRole: return double(b.startMs);
    case SpeakerRole: return b.speaker;
    case BodyRole: return b.text;
    case HeadRole: return m_heads.value(index.row());
    case MatchRole: return std::binary_search(m_matches.constBegin(), m_matches.constEnd(), index.row());
    case TurnRole: return m_turns.value(index.row());
    case VoiceRole: return m_voices.value(index.row());
    case ChapterRole: return m_chapterAt.value(index.row());
    case MarksRole: return m_marksAt.value(index.row());
    default: return QVariant();
    }
}

QHash<int, QByteArray> TranscriptModel::roleNames() const
{
    QHash<int, QByteArray> names;
    names.insert(StartRole, "startMs");
    names.insert(SpeakerRole, "speaker");
    names.insert(BodyRole, "body");
    names.insert(HeadRole, "head");
    names.insert(MatchRole, "match");
    names.insert(TurnRole, "turn");
    names.insert(VoiceRole, "voice");
    names.insert(ChapterRole, "chapter");
    names.insert(MarksRole, "marks");
    return names;
}

int TranscriptModel::rowAt(double positionMs) const
{
    return m_transcript ? Transcript::blockAt(*m_transcript, qint64(positionMs)) : -1;
}

double TranscriptModel::startOf(int row) const
{
    return row >= 0 && row < count() ? double(m_transcript->blocks.at(row).startMs) : -1;
}

double TranscriptModel::lengthOf(int from, int to) const
{
    if (!timed() || from < 0 || to >= count() || from > to) {
        return 0;
    }
    qint64 end = 0;
    for (int i = from; i <= to; ++i) {
        end = qMax(end, qMax(m_transcript->blocks.at(i).startMs, m_transcript->blocks.at(i).endMs));
    }
    return double(end - m_transcript->blocks.at(from).startMs);
}

QString TranscriptModel::textOf(int from, int to, bool oneLine) const
{
    QString text;
    for (int i = qMax(0, from); i <= to && i < count(); ++i) {
        const TranscriptBlock &b = m_transcript->blocks.at(i);
        if (!text.isEmpty()) {
            text += oneLine ? QStringLiteral(" ") : QStringLiteral("\n\n");
        }
        if (!b.speaker.isEmpty() && (i == from || b.speaker != m_transcript->blocks.at(i - 1).speaker)) {
            text += b.speaker + QStringLiteral(": ");
        }
        text += b.text;
        if (oneLine && text.size() > NoteLength) {
            const int space = text.lastIndexOf(QLatin1Char(' '), NoteLength);
            int cut = space > NoteLength / 2 ? space : NoteLength;
            if (text.at(cut).isLowSurrogate()) {
                --cut;
            }
            return text.left(cut) + QStringLiteral(" \u2026");
        }
    }
    return text;
}

int TranscriptModel::matchRow(int number) const
{
    return m_matches.value(number, -1);
}

int TranscriptModel::matchFrom(int row) const
{
    for (int i = 0; i < m_matches.size(); ++i) {
        if (m_matches.at(i) >= row) {
            return i;
        }
    }
    return m_matches.isEmpty() ? -1 : 0;
}

QString TranscriptModel::marked(const QString &text, const QString &color) const
{
    return TranscriptText::markup(text, m_needle, color);
}
