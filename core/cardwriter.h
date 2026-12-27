// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CARDWRITER_H
#define CARDWRITER_H

#include <atomic>
#include <QByteArray>
#include <QObject>
#include <QSharedPointer>
#include <QString>

class QThreadPool;

// (489) Writes the ".part" files of downloads to a memory card in a thread of its own: a write of a
// few KB took 1 to 2.5 s there and the interface stood still with it. All work is done in one thread
// in the order of the calls, so nothing has to be waited for between them. The results come back as
// signals in the thread of this object; "token" (File::token) tells an old file of an episode from
// the current one. The caller bounds the memory: File::pending() is what still waits to be written
class CardWriter : public QObject
{
    Q_OBJECT
public:
    // Why it could not be written, looked up in the thread (the card must not be asked elsewhere)
    enum Problem { CardLost = 1, ReadOnly = 2, NoSpace = 4 };

    struct File
    {
        qint64 token = 0;
        qint64 episodeId = 0;
        QString path;
        QString cardRoot;                   // mount folder, empty = not looked at
        std::atomic<int> pendingBytes{0};
        std::atomic<int> writes{0};
        std::atomic<int> slowestWriteMs{0};
        // In the writer thread only
        int fd = -1;
        bool failed = false;
        bool slowLogged = false;
        ~File();
        int pending() const { return pendingBytes.load(); }
    };
    typedef QSharedPointer<File> FilePtr;

    explicit CardWriter(QObject *parent = nullptr);
    ~CardWriter();

    // Opens to append (created when not there): opened()
    FilePtr open(qint64 episodeId, const QString &path, const QString &cardRoot);
    void write(const FilePtr &file, const QByteArray &data);    // written() or writeFailed()
    void truncate(const FilePtr &file);                         // start over
    // All written: finished() hands over a descriptor of the file (the receiver closes it)
    void finish(const FilePtr &file);
    // Closes; with "remove" the file is emptied first and removed: closed()
    void close(const FilePtr &file, bool remove);
    void remove(qint64 episodeId, const QString &path);         // closed()
    void closeDescriptor(int fd);       // the one finished() handed over: may wait for the card
    bool waitForDone(int msecs = -1);

signals:
    void opened(qint64 token, qint64 episodeId, bool ok, qint64 size, int error, int problems);
    void written(qint64 token, qint64 episodeId);
    void writeFailed(qint64 token, qint64 episodeId, int problems);
    void finished(qint64 token, qint64 episodeId, bool ok, int fd, int problems);
    void closed(qint64 episodeId);

private:
    struct Shared;
    class Task;
    QSharedPointer<Shared> m_shared;
    QThreadPool *m_pool;
    qint64 m_lastToken = 0;
};

#endif // CARDWRITER_H
