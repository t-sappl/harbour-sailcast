// SPDX-License-Identifier: GPL-3.0-or-later
#include "gzipfile.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QRegularExpression>
#include <QStorageInfo>

#include <unistd.h>
#include <zlib.h>

namespace {

const int BlockSize = 256 * 1024;
const int GzipFormat = 16 + MAX_WBITS;      // with header and checksum, not the bare zlib format

bool stopped(const QAtomicInt *cancel)
{
    return cancel && cancel->load() != 0;
}

bool spaceLeft(const QString &target)
{
    const QStorageInfo storage(QFileInfo(target).absolutePath());
    return !storage.isValid() || storage.bytesAvailable() < 0 || storage.bytesAvailable() > GzipFile::SpaceReserve;
}

// The end of both: written to the disk, or nothing is left
GzipFile::Result finish(QFile *out, GzipFile::Result result)
{
    if (result == GzipFile::Ok && !(out->flush() && ::fsync(out->handle()) == 0)) {
        result = GzipFile::WriteError;
    }
    out->close();
    if (result != GzipFile::Ok) {
        out->remove();
    }
    return result;
}

// The extra field: two letters, the length, "owner=...;made=...;schema=...;size=..."
const char FieldId[] = "Sc";

QByteArray fieldOf(const GzipFile::About &about)
{
    const QByteArray text = "owner=" + about.owner.toLatin1() + ";made=" + QByteArray::number(about.madeAt)
            + ";schema=" + QByteArray::number(about.schema) + ";size=" + QByteArray::number(about.size);
    QByteArray field(FieldId, 2);
    field.append(char(text.size() & 0xff));
    field.append(char(text.size() >> 8));
    return field + text;
}

int number16(const QByteArray &data, int at)
{
    return quint8(data.at(at)) + 256 * quint8(data.at(at + 1));
}

} // namespace

namespace GzipFile {

About about(const QString &path)
{
    About result;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return result;
    }
    const QByteArray head = file.read(12);
    if (head.size() < 12 || !head.startsWith("\x1f\x8b") || !(head.at(3) & 0x04)) {
        return result;
    }
    const QByteArray extra = file.read(number16(head, 10));
    for (int at = 0; at + 4 <= extra.size(); at += 4 + number16(extra, at + 2)) {
        if (extra.mid(at, 2) != QByteArray(FieldId, 2)) {
            continue;
        }
        const QList<QByteArray> parts = extra.mid(at + 4, number16(extra, at + 2)).split(';');
        for (int i = 0; i < parts.size(); ++i) {
            const int eq = parts.at(i).indexOf('=');
            const QByteArray name = parts.at(i).left(eq);
            const QByteArray value = parts.at(i).mid(eq + 1);
            if (name == "owner") {
                static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9-]{1,64}$"));
                const QString owner = QString::fromLatin1(value);
                result.owner = plain.match(owner).hasMatch() ? owner : QString();
            } else if (name == "made") {
                result.madeAt = qMax<qint64>(0, value.toLongLong());
            } else if (name == "schema") {
                result.schema = value.toInt();
            } else if (name == "size") {
                result.size = value.toLongLong();
            }
        }
        result.known = true;
        break;
    }
    return result;
}

bool isPacked(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.read(2) == QByteArray("\x1f\x8b", 2);
}

Result pack(const QString &source, const QString &target, const QAtomicInt *cancel, const Progress &progress,
            const About &about)
{
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        return ReadError;
    }
    QFile out(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return WriteError;
    }
    z_stream z = z_stream();
    // The fastest level: half a second instead of several for a few percent
    if (deflateInit2(&z, 1, Z_DEFLATED, GzipFormat, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return finish(&out, WriteError);
    }
    const qint64 total = in.size();
    QByteArray field;       // both must stay until the head is written
    gz_header head = gz_header();
    if (about.known) {
        About whole = about;
        whole.size = total;
        field = fieldOf(whole);
        head.os = 3;        // Unix
        head.time = uLong(qMax<qint64>(0, about.madeAt));
        head.extra = reinterpret_cast<Bytef *>(field.data());
        head.extra_len = uInt(field.size());
        deflateSetHeader(&z, &head);
    }
    qint64 done = 0;
    QByteArray buffer(BlockSize, Qt::Uninitialized);
    Result result = Ok;
    int blocks = 0;
    int state = Z_OK;
    while (result == Ok && state != Z_STREAM_END) {
        if (stopped(cancel)) {
            result = Stopped;
            break;
        }
        if (blocks++ % 64 == 0 && !spaceLeft(target)) {
            result = NoSpace;
            break;
        }
        QByteArray block = in.read(BlockSize);
        done += block.size();
        if (block.isEmpty() && done != total) {
            result = ReadError;
            break;
        }
        z.next_in = reinterpret_cast<Bytef *>(block.data());
        z.avail_in = uInt(block.size());
        const int flush = done == total ? Z_FINISH : Z_NO_FLUSH;
        do {
            z.next_out = reinterpret_cast<Bytef *>(buffer.data());
            z.avail_out = uInt(buffer.size());
            state = deflate(&z, flush);
            const qint64 size = buffer.size() - qint64(z.avail_out);
            if (state == Z_STREAM_ERROR || out.write(buffer.constData(), size) != size) {
                result = WriteError;
            }
        } while (result == Ok && z.avail_out == 0);
        if (progress) {
            progress(done, total);
        }
    }
    deflateEnd(&z);
    return finish(&out, result);
}

Result unpack(const QString &source, const QString &target, qint64 maxBytes, const QAtomicInt *cancel)
{
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        return ReadError;
    }
    QFile out(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return WriteError;
    }
    z_stream z = z_stream();
    if (inflateInit2(&z, GzipFormat) != Z_OK) {
        return finish(&out, WriteError);
    }
    QByteArray buffer(BlockSize, Qt::Uninitialized);
    Result result = Ok;
    qint64 written = 0;
    int blocks = 0;
    int state = Z_OK;
    while (result == Ok && state != Z_STREAM_END) {
        QByteArray block = in.read(BlockSize);
        if (block.isEmpty()) {
            result = Damaged;       // it ends before its checksum
            break;
        }
        z.next_in = reinterpret_cast<Bytef *>(block.data());
        z.avail_in = uInt(block.size());
        do {
            // Here and not outside: one block of zeros unpacks to a thousand times its size
            if (stopped(cancel)) {
                result = Stopped;
                break;
            }
            if (blocks++ % 64 == 0 && !spaceLeft(target)) {
                result = NoSpace;
                break;
            }
            z.next_out = reinterpret_cast<Bytef *>(buffer.data());
            z.avail_out = uInt(buffer.size());
            state = inflate(&z, Z_NO_FLUSH);
            if (state != Z_OK && state != Z_STREAM_END && state != Z_BUF_ERROR) {
                result = Damaged;   // also a wrong checksum
                break;
            }
            const qint64 size = buffer.size() - qint64(z.avail_out);
            written += size;
            if (written > maxBytes) {
                result = TooLarge;
            } else if (out.write(buffer.constData(), size) != size) {
                result = WriteError;
            }
        } while (result == Ok && state != Z_STREAM_END && z.avail_out == 0);
    }
    inflateEnd(&z);
    return finish(&out, result);
}

Result check(const QString &packed, const QString &source, const QAtomicInt *cancel)
{
    QFile in(packed);
    QFile same(source);
    if (!in.open(QIODevice::ReadOnly) || (!source.isEmpty() && !same.open(QIODevice::ReadOnly))) {
        return ReadError;
    }
    z_stream z = z_stream();
    if (inflateInit2(&z, GzipFormat) != Z_OK) {
        return ReadError;
    }
    QByteArray buffer(BlockSize, Qt::Uninitialized);
    Result result = Ok;
    int state = Z_OK;
    while (result == Ok && state != Z_STREAM_END) {
        QByteArray block = in.read(BlockSize);
        if (block.isEmpty()) {
            result = Damaged;
            break;
        }
        z.next_in = reinterpret_cast<Bytef *>(block.data());
        z.avail_in = uInt(block.size());
        do {
            if (stopped(cancel)) {
                result = Stopped;
                break;
            }
            z.next_out = reinterpret_cast<Bytef *>(buffer.data());
            z.avail_out = uInt(buffer.size());
            state = inflate(&z, Z_NO_FLUSH);
            if (state != Z_OK && state != Z_STREAM_END && state != Z_BUF_ERROR) {
                result = Damaged;
                break;
            }
            const int size = buffer.size() - int(z.avail_out);
            if (same.isOpen() && same.read(size) != QByteArray::fromRawData(buffer.constData(), size)) {
                result = Damaged;
            }
        } while (result == Ok && state != Z_STREAM_END && z.avail_out == 0);
    }
    inflateEnd(&z);
    if (result == Ok && same.isOpen() && !same.atEnd()) {
        result = Damaged;
    }
    return result;
}

} // namespace GzipFile
