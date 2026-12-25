// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DOWNLOADMOVER_H
#define DOWNLOADMOVER_H

#include <QList>
#include <QObject>
#include <QSet>
#include <QSharedPointer>
#include <QString>
#include <QStringList>

#include <functional>

class QThreadPool;

// (398) One file to move, as the worker gets it (a copy: the worker never
// touches the database)
struct MoveItem
{
    qint64 episodeId = 0;
    qint64 podcastId = 0;
    QString title;          // episode title (progress line only)
    QString source;
    QString target;         // wanted path; a name in use gets the episode number
    // Same file system (phone <-> Music folder): only a rename, done by the
    // GUI thread right before the database (no copy, no fallback to copying)
    bool rename = false;
    // (401b, test 4.354: 1123 MB copied in 123 s, fsync 3-9 s per file, app and
    // Lipstick hung) From an earlier card folder into the current one on the
    // same card: only a rename, done by the worker (the GUI thread never
    // touches a card). Asked first (check), renamed, then the database
    // (commit); a refused commit renames the file back.
    bool cardRename = false;
    // (419) A file of another program taken over for an episode that has no
    // download yet (gPodder): "adopt" = the episode is not downloaded and the
    // source is not Sailcast's own (the GUI thread checks that instead of the
    // usual "episode still has this file"); "keepSource" = a copy that leaves
    // the source where it is (never unlinked, its folder never cleaned up)
    bool adopt = false;
    bool keepSource = false;
    qint64 bytes = 0;       // expected size (progress, space check before the start)
    // The card of the source / target; empty = not on a card
    QString sourceCard;
    QString sourceUuid;
    QString sourceMount;
    QString targetCard;
    QString targetUuid;
    QString targetMount;
    qint64 reserve = 0;     // bytes that stay free at the target
    bool targetFat = false; // vfat: no file of 4 GiB or more
    // (452) "Empty the memory card": the file is kept (archive folder / Videos
    // folder); the GUI thread takes over the "kept" marks with the new path.
    // fromCardClear: the clean-up period of a played episode starts anew
    bool keepAfter = false;
    bool fromCardClear = false;
};

// (398) The result of a move job, for the banner and the log
struct MoveSummary
{
    enum Stop {
        None,           // all files were tried
        User,           // "Stop" was tapped
        CardRemoved,    // a card of the job went away (or changed)
        NoSpace,        // the target got full
        Error,          // EIO / EROFS: the job ended, nothing else tried
        Unsubscribed,   // the podcast was unsubscribed
        Exit            // the app closes
    };
    int total = 0;
    int moved = 0;
    int skipped = 0;    // playing or downloading (the copy went again)
    int failed = 0;     // the original is kept
    int notMoved = 0;   // not tried (stop) or the episode changed meanwhile
    int oldKept = 0;    // moved, but the old copy could not be removed
    int stop = None;
    qint64 bytesMoved = 0;
    QList<qint64> podcasts;
    QStringList phoneFolders;   // emptied source folders on the phone / Music folder
    QStringList cardFolders;    // emptied source folders on a card ("<folder>\t<mount>\t<card>\t<uuid>")
};

// (398) "Move downloads" between the phone, the Music folder and the memory
// card. One job at a time, in one worker thread. Per file:
//   copy into "<target>.part" (own read/write loop, posix_fadvise so the
//   page cache is not filled) -> fsync + close (errors checked) -> size
//   checked -> name free? (else the episode number, else the file is
//   skipped) -> ::rename -> fsync of the target folder -> the card is asked
//   again -> handshake with the GUI thread: it checks that the episode still
//   has this file (not deleted, not in the player, not kept, not
//   unsubscribed) and changes the path in the database -> only then the old
//   file is removed (the source card asked again first). A refused handshake
//   removes the copy. Nothing is locked: every file is checked when it is
//   taken over.
// A rename item (same file system) is done by the GUI thread in the
// handshake, as Archiver::relocate did before (milliseconds between the
// rename and the database).
// (401b) A card rename item (earlier card folder -> current one, same card)
// is renamed by the worker between two handshakes: check -> ::rename ->
// fsync of both folders -> card asked again -> commit (database); a refused
// or failed commit renames it back.
// A card that goes away stops the job without touching the target path
// (no ".part" removal on a vanished mount point, no folders created there).
class DownloadMover : public QObject
{
    Q_OBJECT
public:
    // Answers of the GUI thread to a finished copy
    enum Answer {
        Pending = 0,
        Accept = 1,     // the database has the new path: the old file goes
        Reject = 2,     // the episode changed meanwhile: the copy goes
        Skip = 3,       // playing / downloading: the copy goes, counted as skipped
        Fail = 4        // could not be taken over: the copy goes, original kept
    };
    // Called in the GUI thread for every finished copy (and for every rename
    // item, which it renames itself). finalTarget: the path the file has
    // now (a rename item may change it). Returns one of Answer.
    // (401b) check: a card rename item before the worker renames it - only
    // the checks, no database change (Accept = go on); the second call
    // (check false) changes the database.
    typedef std::function<int(const MoveItem &item, QString *finalTarget, bool check)> Decider;

    explicit DownloadMover(QObject *parent = nullptr);
    ~DownloadMover() override;

    void setDecider(const Decider &decider) { m_decider = decider; }
    void setTimingLog(bool on) { m_timingLog = on; }

    // Starts a job; false when one runs already or the list is empty
    bool start(const QList<MoveItem> &items);
    bool isRunning() const { return m_running; }
    // Ends the job after the file in work (that one is dropped, its source
    // stays); reason: MoveSummary::Stop
    void stop(int reason);
    // A card of the job is no longer there as the known one: stop
    bool usesCard(const QString &cardId) const;
    QStringList cards() const;

    // Progress for the pages
    QSet<qint64> podcasts() const { return m_podcasts; }
    QList<qint64> podcastOrder() const { return m_podcastOrder; }
    int total() const { return m_items.size(); }
    int done() const { return m_done; }
    int currentIndex() const { return m_current; }
    MoveItem currentItem() const;
    qint64 currentBytes() const { return m_currentBytes; }
    qint64 currentTotal() const { return m_currentTotal; }
    // ".part" files of the job (a card scan never touches them)
    QSet<QString> partPaths() const;

    // Removes empty podcast folders on a card in the worker (after the
    // playlist and cover went): "<folder>\t<mount>\t<card>\t<uuid>"
    void removeEmptyCardFolders(const QStringList &folders);

    struct Shared;

signals:
    void progressChanged();
    void finished(const MoveSummary &summary);
    // (401b) A checked card rename item ended without a commit
    void holdReleased(qint64 episodeId);

private:
    Q_INVOKABLE void onReady(int index, const QString &target, bool check);
    Q_INVOKABLE void onProgress(int index, qint64 bytes, qint64 total);
    Q_INVOKABLE void onReleased(int index);
    Q_INVOKABLE void onItemDone(int index);
    Q_INVOKABLE void onFinished(int moved, int skipped, int failed, int notMoved, int oldKept, int stop,
                                qint64 bytesMoved, const QStringList &phoneFolders, const QStringList &cardFolders);

    QSharedPointer<Shared> m_shared;
    QThreadPool *m_pool = nullptr;
    Decider m_decider;
    bool m_timingLog = false;
    bool m_running = false;
    QList<MoveItem> m_items;
    QSet<qint64> m_podcasts;
    QList<qint64> m_podcastOrder;
    int m_done = 0;
    int m_current = -1;
    qint64 m_currentBytes = 0;
    qint64 m_currentTotal = 0;
    friend class MoveJob;
};

#endif // DOWNLOADMOVER_H
