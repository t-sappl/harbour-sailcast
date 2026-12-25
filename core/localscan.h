// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LOCALSCAN_H
#define LOCALSCAN_H

#include <QAtomicInt>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include "localbook.h"

// (478) Reads a folder of the user as books: each subfolder with audio files is one book (deeper
// folders, "CD 1", belong to it), files directly in the folder are a book of their own. Reads only.
// Takes time on a memory card: call it in a worker.
namespace LocalScan {

// known: what the database has, by the whole path of the file; a file with the same size and
// date is not read again. stop: ends early when it is no longer 0
// false: the folder cannot be read (card out, gone): nothing may be concluded from that
bool scan(const QString &root, const QHash<QString, LocalKnown> &known, QList<LocalBook> *books,
          const QAtomicInt *stop = nullptr);

// One book folder alone (a rescan of it); false: cannot be read or no audio file in it
bool scanBook(const QString &folder, bool directFilesOnly, const QHash<QString, LocalKnown> &known,
              LocalBook *book, const QAtomicInt *stop = nullptr);

} // namespace LocalScan

// What one scan found, for one chosen folder or one book folder
struct LocalRootScan
{
    QString path;
    bool single = false;        // one book folder alone
    bool readable = false;      // false: nothing may be concluded
    bool subfolders = false;    // (481) the folder itself has subfolders
    QList<LocalBook> books;
};
struct LocalScanResult
{
    int number = 0;
    QList<LocalRootScan> roots;
};
typedef QSharedPointer<LocalScanResult> LocalScanResultPtr;
Q_DECLARE_METATYPE(LocalScanResultPtr)

// Scans in a thread of its own, one scan after the other
class LocalScanner : public QObject
{
    Q_OBJECT
public:
    struct Request
    {
        QString path;
        bool single = false;
        bool directOnly = false;        // of a single book: its subfolders are other books
    };
    explicit LocalScanner(QObject *parent = nullptr);
    ~LocalScanner();

    // Returns the number finished() carries
    int start(const QList<Request> &requests, const QHash<QString, LocalKnown> &known);

signals:
    void finished(const LocalScanResultPtr &result);

private:
    QThreadPool m_pool;
    QAtomicInt m_stop;
    int m_number = 0;
};

#endif // LOCALSCAN_H
