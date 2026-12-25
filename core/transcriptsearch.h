// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPTSEARCH_H
#define TRANSCRIPTSEARCH_H

#include <QAtomicInt>
#include <QByteArray>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QSet>
#include <QSharedPointer>
#include <QString>
#include <QThreadPool>
#include <QVector>

#include "transcript.h"

// (474) Finding words in transcripts, the same way on the page of one transcript and over all of
// them: upper and lower case, accents, umlaut spellings (Mueller = Müller), kinds of quotes and
// dashes and the number of spaces do not matter; the words have to stand in the given order.
namespace TranscriptText {

// positions: where each character of the result comes from in text
QString fold(const QString &text, QVector<int> *positions = nullptr);

struct Range
{
    int at;
    int length;
};
QList<Range> find(const QString &text, const QString &foldedNeedle);

// Rich text with the matches in bold and in the color
QString markup(const QString &text, const QString &foldedNeedle, const QString &color);

// The surroundings of the first match, cut between words
QString excerpt(const QString &text, const QString &foldedNeedle);

} // namespace TranscriptText

// (474) What the search looks through: a file per transcript in the cache folder with the folded
// text of its paragraphs, packed (about 40 % of the original). Reading and folding the original
// takes about ten times as long. It can be made anew from the original at any time; size and time
// of the original say whether it is still the right one. Any thread.
class TranscriptIndex
{
public:
    explicit TranscriptIndex(const QString &folder = QString()) : m_folder(folder) {}

    // From a transcript that was just read; path = the original. Its name may change afterwards
    void write(const QString &key, const QString &path, const Transcript::Result &transcript) const;
    // Paragraphs, one per line, UTF-8. Made now if there is no file that fits; expected: format of
    // the original
    QByteArray folded(const QString &key, const QString &path, Transcript::Format expected) const;
    // Files of transcripts that are gone
    void removeOthers(const QSet<QString> &keys) const;

private:
    QString fileOf(const QString &key) const;

    QString m_folder;
};

struct TranscriptPassage
{
    int row = 0;                // number of the paragraph
    qint64 startMs = -1;
    QString text;               // surroundings of the match, plain
};

struct TranscriptHit
{
    qint64 episodeId = 0;
    int count = 0;              // paragraphs with a match, also those not in passages
    QList<TranscriptPassage> passages;
};

struct TranscriptHits
{
    int number = 0;
    int searched = 0;
    bool more = false;          // ended at MaxEpisodes
    QList<TranscriptHit> list;
};
typedef QSharedPointer<TranscriptHits> TranscriptHitsPtr;
Q_DECLARE_METATYPE(TranscriptHitsPtr)

// (474) The search over all transcripts in a thread of its own. A new search ends the one before,
// which then says nothing any more; index files it has made stay.
class TranscriptSearcher : public QObject
{
    Q_OBJECT
public:
    static const int MaxEpisodes = 40;
    static const int MaxPassages = 30;      // per episode

    struct Item
    {
        qint64 episodeId = 0;
        QString key;
        QString path;
        Transcript::Format format = Transcript::Unknown;
    };

    explicit TranscriptSearcher(const TranscriptIndex &index, QObject *parent = nullptr);
    ~TranscriptSearcher();

    // items in the order of the results; returns the number that finished() carries
    int start(const QString &term, const QList<Item> &items);
    void stop();

signals:
    void progress(int number, int done, int total);     // only when it takes long
    void finished(const TranscriptHitsPtr &hits);

private slots:
    void onProgress(int number, int done, int total);
    void onFinished(const TranscriptHitsPtr &hits);

private:
    TranscriptIndex m_index;
    QThreadPool m_pool;
    QAtomicInt m_wanted;
    int m_number = 0;
};

#endif // TRANSCRIPTSEARCH_H
