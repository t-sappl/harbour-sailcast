// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef REMOVABLEMEDIA_H
#define REMOVABLEMEDIA_H

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QTimer>

class QFileSystemWatcher;
class QThreadPool;

// (376, 1.6 part 2 step 1) Memory cards and USB drives: where they are
// mounted, which one it is, how much room, whether it can be written. Only
// QtCore, so the CLI has it, too.
//
// Sailfish OS 5 mounts a card at /run/media/<user>/<volume ID> - device test
// 20 Nov: /run/media/defaultuser/6B00-3349 (vfat) although the card has the
// label "SDCARD"; two cards with the same label get different folders, a
// reformatted card a new one. Older systems: /media/sdcard/<id>. Not seen
// yet: systems that name the folder after the label (udisks2 default) - two
// cards "SDCARD" would share an id, which is why state() has Unverified. The
// folder disappears on unmount.
//
// Identity (decided 20 Nov): "card:<volume folder name>". Second value: the
// file system UUID from /dev/disk/by-uuid where the sandbox lets us see it
// (Qt 5 QStorageInfo has no uuid()). (377, review of the design) No marker
// file: nothing is written to a card that was not asked for.
//
// (377, step 2) Where a download path lies is answered from the last scan,
// without touching the file system (pathState): the GUI thread never waits
// for a card. Only CardAvailable counts as "the card is there"; everything
// else keeps the entries. Removing entries of a card is the job of a worker
// that asks again right before (usableNow).
//
// Threads (review 376): statfs on a large FAT card can take seconds after a
// mount, a failing card can hang - the object scans and write-tests in its
// own worker threads and keeps the last result (snapshot()) for the GUI. The
// static functions block: worker threads only (and the CLI).
class RemovableMedia : public QObject
{
    Q_OBJECT
public:
    struct Card
    {
        QString id;            // "card:<volume folder name>"
        QString mountPoint;    // canonical, /run/media/<user>/<volume>
        QString label;         // file system label (may be empty; not logged)
        QString fileSystem;    // vfat, exfat, ext4 ...
        QString device;        // /dev/mmcblk1p1 (encrypted: /dev/dm-*)
        QString deviceTarget;  // canonical device path
        QString kind;          // "card" (mmcblk), "usb" (sd*), "other"
        QString uuid;          // empty when /dev/disk/by-uuid does not show it
        QString options;       // mount options from /proc/self/mountinfo (log only)
        qint64 bytesTotal = -1;
        qint64 bytesFree = -1;  // available to us
        bool mounted = true;   // false: folder there, but no mount visible here
        bool readOnly = false;
        bool ready = false;    // the file system answered (statfs)
    };

    // Whether the card a download was saved on is there. Only Mounted
    // counts as "there"; everything else must be handled like a missing
    // card (step 2: replaces DownloadManager::storageMissing - never clear
    // entries unless Mounted).
    enum State {
        NotMounted,    // no card with this id
        NotReady,      // mounted, but the file system does not answer
        Mounted,       // the card is there (UUID matches, or none was expected)
        Unverified,    // a card with this id is there, its UUID cannot be read
        OtherCard      // a card with this id is there, but its UUID differs
    };

    // Result of writeTest (codes, translated in the UI; details in the log)
    enum WriteResult {
        WriteOk,
        WriteMissing,      // not the root of a mounted file system (any more)
        WriteReadOnly,     // read-only file system (also after errors=remount-ro)
        WriteNoSpace,
        WriteNotRemoved,   // written, but the test file could not be removed
        WriteFailed        // anything else
    };

    // (377) Where a download path lies, judged from a scan (no file access)
    enum PathState {
        NotOnCard,       // below none of the mount folders we scan: the old rules apply
        CardAvailable,   // the card is there: mounted, answers, UUID as remembered
        CardAbsent,      // the first scan is done and no such card is there
        CardUnknown      // first scan pending, card does not answer, UUID unreadable or different
    };

    explicit RemovableMedia(QObject *parent = nullptr);
    ~RemovableMedia() override;

    // --- Blocking (worker threads, CLI) --------------------------------
    // The folders cards are mounted in (only those that exist)
    static QStringList roots();
    // All cards mounted now (mounted == true only)
    static QList<Card> cards();
    // Also folders in the mount roots that are no mount here (sandbox did
    // not get the mount): mounted == false
    static QList<Card> scan();
    // The card a path is on (empty id: not on a card); symlinks resolved
    static Card cardFor(const QString &path);
    // Where the card with this id is, and whether it is the expected one
    // (expectedUuid empty: not checked)
    static State state(const QString &cardId, const QString &expectedUuid = QString(),
                       QString *mountPoint = nullptr);
    // (377) The same for the card at this very moment, for a worker that is
    // about to remove entries: mounted, answering, not read-only (a failing
    // file system can answer "not found" for files that are there) and, when
    // a UUID is expected, the same one
    static bool usableNow(const QString &cardId, const QString &expectedUuid);
    // (377) "/run/media/<user>/<volume>" or "/media/sdcard/<volume>" below
    // one of the roots (empty: the path is not on a mount folder we scan);
    // pure string work, nothing is touched
    static QString volumeOf(const QString &path, const QStringList &mountRoots);
    // "card:<volume folder name>" of such a path, else empty
    static QString idOf(const QString &path, const QStringList &mountRoots);
    // (377) The decision itself, pure: `cards` is the last scan, `known` the
    // UUIDs seen before (id -> uuid)
    static PathState classify(const QString &path, const QList<Card> &cards, bool scanDone,
                              const QHash<QString, QString> &known, const QStringList &mountRoots);
    // The folders cards are mounted in, whether they exist or not (the user's
    // /run/media folder, /media/sdcard)
    static QStringList mountRoots();
    // Writes, syncs and removes ".sailcast-write-test" in the folder (a vfat
    // card is mounted with errors=remount-ro and can turn read-only at any
    // time); the folder must be the root of a mounted file system or below
    // one on a card. detail: for the log.
    static WriteResult writeTest(const QString &folder, QString *detail = nullptr);
    static QString writeResultName(WriteResult result);
    // One line per card for the log: no label, no path (the id has the volume)
    static QString describe(const Card &card);

    // --- GUI thread ------------------------------------------------------
    // Watches the mount folders and scans in the background; changed() when
    // the list differs (1.5 s after the last folder change)
    void startWatching();
    // Scans again now (the settings page opens; a mount the watcher did not
    // see, a read-only remount, the free space); changed() afterwards
    void checkNow();
    // The last scan (empty before the first one finished)
    QList<Card> snapshot() const { return m_cards; }
    // (377) Whether the first scan has finished: before that every card path
    // is CardUnknown (never "absent": the scan takes seconds after the start)
    bool firstScanDone() const { return !m_firstScan; }
    // (377) Where the path lies, from the snapshot (see PathState)
    PathState pathState(const QString &path) const;
    // (377) The UUIDs seen before (id -> uuid): the same folder name with
    // another UUID is another card (CardUnknown, nothing is removed). Kept
    // by the caller (settings); a card seen for the first time is added by
    // rememberCard.
    void setKnownUuids(const QHash<QString, QString> &known) { m_known = known; }
    QHash<QString, QString> knownUuids() const { return m_known; }
    QString idForPath(const QString &path) const { return idOf(path, m_roots); }
    // Write test on the card with this id (from the snapshot) in a worker;
    // the answer comes as writeTested
    void requestWriteTest(const QString &cardId);

signals:
    void changed();
    // (377) The first scan has finished (once). A listener that connects
    // later asks firstScanDone().
    void firstScanFinished();
    // (377) A card that was not there in the scan before is there now (not
    // for the cards of the first scan)
    void cardAppeared(const QString &cardId);
    void writeTested(const QString &cardId, const QString &result);

private:
    struct Shared;
    friend class ScanJob;
    friend class WriteJob;
    Q_INVOKABLE void onScanned(const QList<RemovableMedia::Card> &list, const QString &rootInfo);
    Q_INVOKABLE void onWriteTested(const QString &cardId, int result);
    void onDirectoryChanged();
    void requestScan();
    void watchRoots();
    static QString signature(const QList<Card> &list);
    static QString rootInfo();

    QSharedPointer<Shared> m_shared;
    QFileSystemWatcher *m_watcher;
    QThreadPool *m_scanPool;
    QThreadPool *m_writePool;
    QTimer m_settle;
    QList<Card> m_cards;
    QStringList m_roots;                // mountRoots(), once
    QHash<QString, QString> m_known;    // id -> uuid seen before
    QString m_lastSignature;
    QString m_lastRootInfo;
    QElapsedTimer m_since;
    bool m_scanning = false;
    bool m_scanAgain = false;
    bool m_notify = false;      // changed() after the scan even when the list is the same
    bool m_firstScan = true;
};

Q_DECLARE_METATYPE(QList<RemovableMedia::Card>)

#endif // REMOVABLEMEDIA_H
