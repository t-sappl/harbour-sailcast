// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef GZIPFILE_H
#define GZIPFILE_H

#include <QAtomicInt>
#include <QString>
#include <functional>

// (472) Packing and unpacking a file (gzip), for backups: a database is packed to about a fifth.
// Blocking, for a worker thread.
namespace GzipFile {

enum Result { Ok, Stopped, ReadError, WriteError, NoSpace, Damaged, TooLarge };

typedef std::function<void(qint64 done, qint64 total)> Progress;

// Never fills the phone: this much stays free
const qint64 SpaceReserve = 50 * 1024 * 1024;

// (473) What a packed backup is, in the head of the file (a gzip "extra field", other programs skip
// it): the lists and the clean-up need not unpack it
struct About
{
    bool known = false;     // the head has it (not in files packed by 472)
    QString owner;          // install id, "" = unknown
    qint64 madeAt = 0;      // seconds, 0 = only the day in the name is known
    int schema = 0;
    qint64 size = 0;        // unpacked
};

// A gzip file by its first bytes
bool isPacked(const QString &path);
About about(const QString &path);
// `target` is replaced; removed again when it is not complete
Result pack(const QString &source, const QString &target, const QAtomicInt *cancel = nullptr,
            const Progress &progress = Progress(), const About &about = About());
// (473) Ok = the packed file is whole and gives exactly the bytes of `source`; "" = only whole
Result check(const QString &packed, const QString &source, const QAtomicInt *cancel = nullptr);
// maxBytes: more than this is refused (a small file can unpack to any size)
Result unpack(const QString &source, const QString &target, qint64 maxBytes, const QAtomicInt *cancel = nullptr);

} // namespace GzipFile

#endif // GZIPFILE_H
