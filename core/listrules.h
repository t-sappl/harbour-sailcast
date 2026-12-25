// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LISTRULES_H
#define LISTRULES_H

#include <QAtomicInt>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QThreadPool>

// (476) The rule of an own list: which new episodes go into it by themselves. From one of the
// podcasts or folders AND with one of the words AND with none of the excluded words; an empty
// group is no restriction. Stored as JSON in lists.rules (empty = filled by hand only).
struct ListRules
{
    QList<qint64> podcasts;
    QList<qint64> folders;          // 0 = the podcasts without a folder
    QStringList words;
    QStringList without;
    bool inDescription = false;     // both kinds of words also look there
    // The last podcast or folder chosen was deleted. Without it the group would be empty = all
    // podcasts, so the rule rests until the user has chosen anew
    bool sourcesLost = false;
    // (477) Of each podcast only the newest matching episode counts; a newer one drives out the
    // older one (see ListEntry). No restriction by itself: isEmpty() does not look at it
    bool newestOnly = false;
    // (484) Length in minutes as the lists show it, 0 = no limit. No rule by itself, like excluded
    // words. While a limit is set, episodes of unknown length are left out
    int atLeast = 0;
    int atMost = 0;

    bool hasLength() const { return atLeast > 0 || atMost > 0; }
    bool lengthPossible() const { return atLeast <= 0 || atMost <= 0 || atLeast <= atMost; }
    bool lengthFits(int seconds) const;
    bool hasSources() const { return !podcasts.isEmpty() || !folders.isEmpty(); }
    bool isEmpty() const { return !hasSources() && words.isEmpty() && without.isEmpty() && !sourcesLost && !hasLength(); }
    // Excluded words or a length alone are no rule
    bool isActive() const { return !sourcesLost && lengthPossible() && (hasSources() || !words.isEmpty()); }
    bool concerns(qint64 podcastId, qint64 folderId) const
    {
        return isActive() && (!hasSources() || podcasts.contains(podcastId) || folders.contains(folderId));
    }
    bool removePodcast(qint64 id);      // true = changed
    bool removeFolder(qint64 id);
    bool replacePodcast(qint64 from, qint64 into);

    QString toJson() const;
    static ListRules fromJson(const QString &json);
    // "climate, heat pump, AI": one entry between two commas, each once, none without a letter or digit
    static QStringList splitWords(const QString &text);
};

// (477) An episode waiting in a list. fixed: never taken out by the rule (playing, started, or put
// there by hand)
struct ListEntry
{
    qint64 id = 0;
    qint64 podcastId = 0;
    qint64 published = 0;
    bool fixed = false;

    bool newerThan(const ListEntry &other) const
    {
        return published != other.published ? published > other.published : id > other.id;
    }
    // "Keep only the newest episode of each podcast": those that have to go. A fixed one stays, but
    // drives out older ones too
    static QList<qint64> notNewest(const QList<ListEntry> &entries);
};

struct RuleRange
{
    int at;
    int length;
};

// An episode a rule matches, for the preview: where its words were found
struct RuleHit
{
    qint64 id = 0;
    qint64 podcastId = 0;
    QString title;
    QString podcast;
    qint64 published = 0;       // seconds
    qint64 listId = -1;         // where it waits already: 0 the playlist, else a list; -1 nowhere
    bool playing = false;
    int duration = 0;           // (484) seconds, 0 = unknown
    // (484) Waits in the playlist and may be moved into the list: not started, pinned or playing
    bool movable = false;
    int queuePosition = 0;
    QList<RuleRange> inTitle;
    QList<RuleRange> inPodcast;     // (478) in the name of the podcast
    QString excerpt;            // only when no word is in the title or name: the place in the description
    QList<RuleRange> inExcerpt;

    // Stays where it is when the list is filled
    bool placed() const { return listId >= 0 || playing; }
};

// Compares many episodes with one rule. Case, umlaut spellings (ä = ae), hyphens and spaces do
// not matter, as in the search. A word of up to three letters has to stand alone ("AI" is not
// in "maintain"); a longer one is found inside others too, but not across the gap between two
// words ("rain" is not in "extra information"; "heatpump" is "heat pump")
class RuleMatcher
{
public:
    explicit RuleMatcher(const ListRules &rules);
    bool needsDescription() const { return m_inDescription; }
    // description: as in the feed, HTML or plain
    // (478) Words count in the name of the podcast as in the title, with and without
    bool matches(const QString &title, const QString &description, const QString &podcast = QString()) const;
    // For an episode that matches: title, excerpt and the places of the words
    void explain(const QString &title, const QString &description, RuleHit *hit,
                 const QString &podcast = QString()) const;
    // What the reader sees of it: no tags and addresses, entities as characters
    static QString plainText(const QString &html);

private:
    struct Term
    {
        QString text;       // folded; whole: with its spaces and hyphens, else without them
        QByteArray gaps;    // of the text without them, see squeeze()
        bool whole = false;
    };
    static Term prepare(const QString &word);
    static QList<Term> prepare(const QStringList &words);
    static bool found(const QList<Term> &terms, const QString &text);
    // All places; text in the normal form C
    static QList<RuleRange> places(const QList<Term> &terms, const QString &text);
    static bool scan(const QList<Term> &terms, const QString &text, QList<RuleRange> *ranges);

    QList<Term> m_words;
    QList<Term> m_without;
    bool m_inDescription = false;
};

struct RuleMatches
{
    int number = 0;
    bool ok = false;
    qint64 listId = 0;          // as given to start()
    int matching = 0;           // unplayed episodes the rule matches (newestOnly: one per podcast)
    // The newest of them, newest first, at most ListRuleSearcher::FillLimit - counted before those
    // that wait somewhere already are left out. Number, preview and filling all take these: added
    // are exactly the hits that are not placed()
    QList<RuleHit> hits;
    int waiting() const;        // hits that are not placed()
    int inList() const;         // (478) hits that are in list listId already
    int unknownLength = 0;      // (484) match but for their length, which nobody knows
    // (484) All that match and may be moved out of the playlist, in its order; not limited to the
    // newest, so an older one is not left behind without a word
    QList<RuleHit> fromPlaylist;
    // (477) What the rule put into list listId before and does not match now, newest first. With
    // newestOnly the hits added, and those moved from the playlist (484), drive out older ones. A
    // podcast has one hit then, added or moved, so both together are the two sets joined
    QList<RuleHit> leaving(bool adding, bool moving) const;
    struct Leaver {
        RuleHit hit;
        bool always;
        bool byAdding;
        bool byMoving;
    };
    QList<Leaver> leavers;
};
typedef QSharedPointer<RuleMatches> RuleMatchesPtr;
Q_DECLARE_METATYPE(RuleMatchesPtr)

// Looks through the unplayed episodes of all podcasts in a thread of its own with a connection of
// its own (descriptions are long: seconds with a large library). A new search ends the one before,
// which then says nothing any more.
class ListRuleSearcher : public QObject
{
    Q_OBJECT
public:
    static const int FillLimit = 50;

    explicit ListRuleSearcher(QObject *parent = nullptr);
    ~ListRuleSearcher();

    // without: an episode left out (the one playing); listId: also looks for what has to leave it;
    // returns the number that finished() carries
    int start(const QString &databaseFile, const ListRules &rules, qint64 without = -1, qint64 listId = 0);
    void stop();

    // The search itself; wanted: ends early when it no longer holds number
    static RuleMatches look(const QString &databaseFile, const ListRules &rules, qint64 without,
                            const QAtomicInt *wanted = nullptr, int number = 0, qint64 listId = 0);

signals:
    void finished(const RuleMatchesPtr &matches);

private slots:
    void onFinished(const RuleMatchesPtr &matches);

private:
    QThreadPool m_pool;
    QAtomicInt m_wanted;
    int m_number = 0;
};

#endif // LISTRULES_H
