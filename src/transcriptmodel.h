// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPTMODEL_H
#define TRANSCRIPTMODEL_H

#include <QAbstractListModel>
#include <QList>
#include <QMap>
#include <QVariantList>

#include "transcriptmanager.h"

// (468) The transcript of one episode for its page: a row per paragraph, which paragraph belongs
// to a position, search. Reads the stored file by itself (in a worker) and again when a new one
// was loaded.
class TranscriptModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int episodeId READ episodeId WRITE setEpisodeId NOTIFY episodeIdChanged)
    Q_PROPERTY(int count READ count NOTIFY contentChanged)
    Q_PROPERTY(bool timed READ timed NOTIFY contentChanged)     // the paragraphs have times
    Q_PROPERTY(bool reading READ reading NOTIFY readingChanged)
    Q_PROPERTY(bool broken READ broken NOTIFY contentChanged)   // stored, but it cannot be read
    // Paragraphs with the text are marked; rows of the matches in their order
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
    // (478) As given by the core: bookmarks(id), chapters of episode(id). Only with times
    Q_PROPERTY(QVariantList bookmarks READ bookmarks WRITE setBookmarks NOTIFY bookmarksChanged)
    Q_PROPERTY(QVariantList chapters READ chapters WRITE setChapters NOTIFY chaptersChanged)
    Q_PROPERTY(int matchCount READ matchCount NOTIFY searchChanged)

public:
    enum Roles {
        StartRole = Qt::UserRole + 1,   // ms, -1 = none
        SpeakerRole,
        BodyRole,
        HeadRole,       // a line with time and speaker above: a new speaker, or a minute since the last one
        MatchRole,      // contains the search text
        // (478)
        TurnRole,       // another speaker than before (or the first one)
        VoiceRole,      // 0 or 1: the look of the speaker; two speakers have one each, more take turns
        ChapterRole,    // title of the chapter that begins here (several: a line each)
        MarksRole       // bookmarks in this paragraph: bookmarkId, position, title, note (empty when it is the text)
    };

    explicit TranscriptModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int episodeId() const { return m_episodeId; }
    void setEpisodeId(int id);
    int count() const { return m_transcript ? m_transcript->blocks.size() : 0; }
    bool timed() const { return m_transcript && m_transcript->timed; }
    bool reading() const { return m_number != 0; }
    bool broken() const { return m_transcript && m_transcript->error != Transcript::NoError; }
    QString search() const { return m_search; }
    void setSearch(const QString &text);
    int matchCount() const { return m_matches.size(); }
    QVariantList bookmarks() const { return m_bookmarks; }
    void setBookmarks(const QVariantList &bookmarks);
    QVariantList chapters() const { return m_chapters; }
    void setChapters(const QVariantList &chapters);
    // The next row behind this one with a bookmark, from the first one again; -1 = none
    Q_INVOKABLE int nextMarkedRow(int row) const;

    Q_INVOKABLE int rowAt(double positionMs) const;     // -1 = none
    Q_INVOKABLE double startOf(int row) const;
    // (470) Several paragraphs: how long they last in ms (0 = no times), and their text with the
    // names of the speakers; oneLine: for the note of a bookmark, shortened
    Q_INVOKABLE double lengthOf(int from, int to) const;
    Q_INVOKABLE QString textOf(int from, int to, bool oneLine = false) const;
    Q_INVOKABLE int matchRow(int number) const;         // number from 0; -1 = none
    // The match at or after a row, from the first one again behind the last; -1 = none
    Q_INVOKABLE int matchFrom(int row) const;
    // The text as rich text, the matches in the given colour
    Q_INVOKABLE QString marked(const QString &text, const QString &color) const;

signals:
    void episodeIdChanged();
    void contentChanged();
    void readingChanged();
    void searchChanged();
    void bookmarksChanged();
    void chaptersChanged();

private:
    void read();
    void findHeads();
    void findMatches();
    void placeBookmarks();
    void placeChapters();
    void tellRows(const QList<int> &rows, int role);

    int m_episodeId = -1;
    int m_number = 0;           // the reading that is waited for
    TranscriptPtr m_transcript;
    QList<bool> m_heads;
    QList<bool> m_turns;
    QList<int> m_voices;
    QVariantList m_bookmarks;
    QVariantList m_chapters;
    QMap<int, QVariantList> m_marksAt;      // by row
    QMap<int, QString> m_chapterAt;
    QString m_search;
    QString m_needle;           // folded (TranscriptText)
    QList<int> m_matches;
};

#endif // TRANSCRIPTMODEL_H
