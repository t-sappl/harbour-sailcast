// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPTMANAGER_H
#define TRANSCRIPTMANAGER_H

#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QSharedPointer>
#include <QString>
#include <QThreadPool>

#include <functional>

#include "transcript.h"
#include "transcriptloader.h"
#include "transcriptsearch.h"
#include "transcriptstore.h"

class Database;
class QSqlDatabase;
class QNetworkAccessManager;
class QTimer;

typedef QSharedPointer<Transcript::Result> TranscriptPtr;
Q_DECLARE_METATYPE(TranscriptPtr)
typedef QHash<qint64, TranscriptPtr> TranscriptParagraphs;     // (474) by episode
Q_DECLARE_METATYPE(TranscriptParagraphs)

// (468) The transcripts of the episodes: which there are, loading one from the feed, reading a
// stored one, removing, the search over all. What is loaded without a tap is decided by
// TranscriptFetcher. Reading a file (seconds for 5 MB on an old phone) and writing a loaded one
// runs in a thread of its own; everything else in the main thread. A loaded file is only stored
// when it can be read, so a bad answer never replaces a good transcript.
class TranscriptManager : public QObject
{
    Q_OBJECT
public:
    enum State { None, Offered, Loading, Stored };

    struct Info
    {
        State state = None;         // Loading also while a stored one is loaded again
        bool stored = false;
        bool own = false;           // a file of the user, not from the feed
        bool offered = false;       // the feed offers one that can be read
        Transcript::Format format = Transcript::Unknown;
        QString language;           // code, may be empty
        QString host;               // the server of the offer
    };

    // Why loading failed: an answer of the server or a file that is no transcript
    enum Failure { LoadFailure, FileFailure };

    typedef std::function<QString(qint64 podcastId)> PasswordOf;

    // indexFolder: files for the search that can be made anew (cache); empty = none are kept
    TranscriptManager(Database *database, const QString &folder, const PasswordOf &passwordOf, QObject *parent = nullptr,
                      const QString &indexFolder = QString());
    ~TranscriptManager();

    Info info(qint64 episodeId);
    // Only whether there is one to read or to load (for the page of an episode)
    State state(qint64 episodeId, const QString &feedUrl, const QString &guid);

    void load(qint64 episodeId);        // again: only takes over a changed one
    void cancel(qint64 episodeId);
    bool remove(qint64 episodeId);      // by hand: it does not come back by itself

    // (474) Without a tap: says nothing to the user (only ended() follows), never replaces a stored
    // one. byItself: nobody asked for this one, it goes after a while (expire()). false = not begun
    bool loadQuietly(qint64 episodeId, bool byItself);
    void giveUp(qint64 episodeId);      // one of loadQuietly(), without ended(); no other is touched
    bool isLoading(qint64 episodeId) const { return m_jobs.contains(episodeId); }
    bool isStored(const QString &feedUrl, const QString &guid) { return store().contains(feedUrl, guid); }
    TranscriptStore::Entry entry(const QString &feedUrl, const QString &guid) { return store().entry(feedUrl, guid); }
    QSet<QString> busyHosts() const;
    enum Outcome {
        Done,           // stored, or the server has nothing newer
        NotThere,       // this server does not give a transcript: not found, denied, not one
        NotNow,         // error of the server, no answer in time
        Offline,        // no connection
        NoRoom,         // could not be written
        Dropped         // canceled, or the episode is gone
    };

    // (474) Loaded ones (never own files): all of them, or those that came by themselves before a
    // time and whose episode is neither downloaded, saved nor listened to. Return how many
    int removeLoaded();
    int expire(qint64 before);
    int countOf(qint64 podcastId);          // stored ones of a podcast, own ones too

    // (474) Search over all stored ones, newest episode first; searchCount() = how many there are
    int searchCount() { return searchItems().size(); }
    int startSearch(const QString &term) { return m_searcher.start(term, searchItems()); }
    void stopSearch() { m_searcher.stop(); }
    TranscriptSearcher *searcher() { return &m_searcher; }

    // (474) Reads the stored transcript now (some milliseconds), for the quotes of an export; null = none
    TranscriptPtr readNow(qint64 episodeId);
    // The same for many in the worker: only the paragraphs spoken at these seconds of each episode
    // are kept; paragraphsRead() follows with the number
    // Whole seconds: a bookmark set in the transcript lies up to a second before its paragraph
    static qint64 spokenAt(int seconds) { return qint64(seconds) * 1000 + 999; }
    int readParagraphs(const QHash<qint64, QList<int> > &seconds);

    // Reads the stored transcript in the worker; opened() follows with the returned number.
    // 0 = there is none
    int open(qint64 episodeId);

    QString filePath(qint64 episodeId);     // (469) the stored file; empty = none

    // (470) A file of the user for an episode: read and looked at first (fileRead() follows with
    // the returned number; 0 = it cannot be opened), stored when it is wanted - exactly what was
    // looked at, also when the file grows meanwhile. Only the last one read is kept
    int readFile(const QString &path);
    bool useFile(int number, qint64 episodeId, QString *error);
    void dropFile(int number);
    // For the rows of a list
    bool hasOwn(qint64 podcastId, const QString &guid);
    int ownCount();

    // (469) The transcripts in a backup: a table of their own in the copy of the database, the
    // files packed. Own ones always, loaded ones when wanted. false = the copy is as it was before
    // (472) In two parts: which ones (here), and reading and writing them (any thread)
    struct BackupItem
    {
        TranscriptStore::Entry entry;
        QString path;
    };
    QList<BackupItem> backupItems(bool loadedToo);
    static bool writeToBackup(const QString &databaseFile, const QList<BackupItem> &items);
    // Stores what a restored database brings along and removes the table. What is on the phone
    // stays, only an own transcript of the backup replaces a loaded one. Returns how many
    int takeFromBackup();
    int loadedCount() { return store().loaded().size(); }
    qint64 loadedBytes() { return store().bytes(TranscriptStore::Feed); }

    void guidChanged(qint64 podcastId, const QString &oldGuid, const QString &newGuid);     // (470)
    void feedMoved(qint64 podcastId, const QString &oldUrl, const QString &newUrl);
    // Removes loaded transcripts whose episode is gone (unsubscribed); returns how many
    int cleanUp();

signals:
    void changed(qint64 episodeId);     // info() may differ now
    void ended(qint64 episodeId, int outcome);      // (474) a load is over, also one begun by hand
    void stored(qint64 episodeId);      // a new file is there: read it again
    void unchanged(qint64 episodeId);   // loaded again, the server has nothing newer
    void progress(qint64 episodeId, qint64 received, qint64 total);
    // kind Failure; code TranscriptLoader::Error or Transcript::Error; status HTTP
    void failed(qint64 episodeId, int kind, int code, int status);
    void storeFailed(qint64 episodeId, const QString &error);
    void opened(int number, const TranscriptPtr &transcript);
    void fileRead(int number, const TranscriptPtr &transcript);     // (470)
    void paragraphsRead(int number, const TranscriptParagraphs &paragraphs);

private slots:
    void onRead(int number, const TranscriptPtr &transcript);

private:
    struct Job
    {
        QPointer<TranscriptLoader> loader;
        TranscriptStore::Entry entry;       // what will be stored
        QByteArray data;
        int number = 0;                     // of the reading, 0 = still loading
        bool quiet = false;                 // (474)
    };

    TranscriptStore &store();
    void adoptStrays();     // (470) files whose entry was lost
    bool begin(qint64 episodeId, bool quiet, bool byItself);
    void writeListLater();
    const QList<TranscriptSearcher::Item> &searchItems();
    void onLoaded(qint64 episodeId, int error, const TranscriptLoader::Answer &answer);
    void dropJob(qint64 episodeId);

    Database *m_database;
    QNetworkAccessManager *m_network;
    PasswordOf m_passwordOf;
    TranscriptStore m_store;
    bool m_opened = false;
    QHash<qint64, Job> m_jobs;
    void tidyIndex();
    TranscriptIndex m_index;
    TranscriptSearcher m_searcher;
    QList<TranscriptSearcher::Item> m_searchItems;
    bool m_searchItemsKnown = false;
    QTimer *m_listTimer;                // the list of the files, when many are loaded
    QThreadPool m_pool;
    int m_number = 0;
    int m_fileNumber = 0;               // (470) readFile()
    QByteArray m_fileData;
    TranscriptPtr m_fileTranscript;
};

#endif // TRANSCRIPTMANAGER_H
