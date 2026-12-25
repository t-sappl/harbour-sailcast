// SPDX-License-Identifier: GPL-3.0-or-later
#include "backuppack.h"

#include "cardbackups.h"
#include "databasecopy.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QVariantMap>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool isDatabase(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.read(16) == QByteArray("SQLite format 3\0", 16);
}

// The new name is on the disk before the old file goes; vfat may not know it, that is no error
void syncFolder(const QString &path)
{
    const int fd = ::open(QFile::encodeName(QFileInfo(path).absolutePath()).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
}

} // namespace

namespace BackupPack {

QStringList patterns()
{
    return QStringList() << QStringLiteral("sailcast-*.db") << QStringLiteral("sailcast-*.db.gz");
}

QString stemOf(const QString &path)
{
    QString stem = path;
    if (stem.endsWith(QLatin1String(".gz"))) {
        stem.chop(3);
    }
    if (stem.endsWith(QLatin1String(".db"))) {
        stem.chop(3);
    }
    return stem;
}

QString existing(const QString &path)
{
    const QString packed = path + QStringLiteral(".gz");
    return !path.isEmpty() && !QFile::exists(path) && QFile::exists(packed) ? packed : path;
}

QString freeStem(const QString &stem, const QString &installId)
{
    const auto taken = [&installId](const QString &path) {
        return QFileInfo(path).exists() && CardBackups::ownerOf(path) != installId;
    };
    QString free = stem;
    for (int n = 2; taken(free + QStringLiteral(".db")) || taken(free + QStringLiteral(".db.gz")); ++n) {
        free = stem + QStringLiteral("-%1").arg(n);
    }
    return free;
}

void removeOther(const QString &path)
{
    DatabaseCopy::removeWithJournals(path.endsWith(QLatin1String(".gz")) ? stemOf(path) + QStringLiteral(".db")
                                                                       : path + QStringLiteral(".gz"));
}

void prune(const QString &folder, const QString &installId, int keep, const QString &newest)
{
    const QStringList files = DatabaseCopy::ownBackups(folder, installId);
    QStringList kept(stemOf(QFileInfo(newest).absoluteFilePath()));
    for (int i = 0; i < files.size(); ++i) {
        const QString stem = stemOf(files.at(i));       // both kinds of one backup count once
        if (kept.contains(stem)) {
            continue;
        }
        if (kept.size() < keep) {
            kept.append(stem);
        } else {
            DatabaseCopy::removeWithJournals(files.at(i));
        }
    }
}

Result packTo(const QString &source, const QString &target, const GzipFile::About &about, const QAtomicInt *cancel)
{
    const QString part = target + QStringLiteral(".part");
    struct stat before;
    if (::stat(QFile::encodeName(source).constData(), &before) != 0) {
        return Failed;
    }
    GzipFile::Result result = GzipFile::pack(source, part, cancel, GzipFile::Progress(), about);
    if (result == GzipFile::Ok) {
        result = GzipFile::check(part, source, cancel);
        if (result != GzipFile::Ok) {
            QFile::remove(part);
        }
    }
    if (result != GzipFile::Ok) {
        if (result != GzipFile::Stopped) {
            qWarning("Backup: %s not packed (%d), it stays as it is", qPrintable(QFileInfo(source).fileName()), int(result));
        }
        return result == GzipFile::Stopped ? Stopped : result == GzipFile::NoSpace ? NoSpace : Failed;
    }
    QFile::setPermissions(part, QFile::permissions(source));
    // Older backups know only from the time of the file when they were made
    struct timespec times[2] = { before.st_atim, before.st_mtim };
    ::utimensat(AT_FDCWD, QFile::encodeName(part).constData(), times, 0);
    struct stat after;
    if (::stat(QFile::encodeName(source).constData(), &after) != 0 || after.st_size != before.st_size
            || after.st_mtim.tv_sec != before.st_mtim.tv_sec
            || !DatabaseCopy::replaceFile(part, target)) {
        QFile::remove(part);
        return Failed;
    }
    syncFolder(target);
    return Packed;
}

Result packOne(const QString &path, const QString &installId, bool anyOwner, const QAtomicInt *cancel)
{
    const QFileInfo file(path);
    // A log with something in it belongs to the database: it would be lost
    if (!file.isFile() || file.isSymLink() || !isDatabase(path) || QFileInfo(path + QStringLiteral("-wal")).size() > 0
            || QFileInfo(path + QStringLiteral("-journal")).size() > 0) {
        return NotOurs;
    }
    GzipFile::About about = CardBackups::aboutFile(path);
    if (!anyOwner && !about.owner.isEmpty() && about.owner != installId) {
        return NotOurs;
    }
    bool dayOnly = false;
    const qint64 made = DatabaseCopy::madeAt(file.fileName(), about.madeAt, file.lastModified().toMSecsSinceEpoch(), &dayOnly);
    about.madeAt = dayOnly ? 0 : made / 1000;
    about.known = true;
    QElapsedTimer clock;
    clock.start();
    QString target = path + QStringLiteral(".gz");
    if (file.fileName().startsWith(QLatin1String("sailcast-")) && QFile::exists(target)) {
        // Closed before the unpacked one was gone, or two files that only have the same name
        const GzipFile::Result same = GzipFile::check(target, path, cancel);
        if (same == GzipFile::Stopped) {
            return Stopped;
        }
        const GzipFile::About there = GzipFile::about(target);
        const bool bothOwn = !installId.isEmpty() && about.owner == installId && there.owner == installId;
        if (same == GzipFile::Ok
                || (bothOwn && there.madeAt > about.madeAt && GzipFile::check(target, QString(), cancel) == GzipFile::Ok)) {
            return DatabaseCopy::removeWithJournals(path) ? Packed : Failed;
        }
        if (!bothOwn) {
            const QString stem = stemOf(path);
            QString other = stem;
            for (int n = 2; QFile::exists(other + QStringLiteral(".db")) || QFile::exists(other + QStringLiteral(".db.gz")); ++n) {
                other = stem + QStringLiteral("-%1").arg(n);
            }
            target = other + QStringLiteral(".db.gz");
        }
    }
    const Result result = packTo(path, target, about, cancel);
    if (result != Packed) {
        return result;
    }
    qInfo("Backup: %s packed, %lld of %lld MB, %lld ms", qPrintable(file.fileName()), QFileInfo(target).size() / 1048576,
          about.size / 1048576, clock.elapsed());
    return DatabaseCopy::removeWithJournals(path) ? Packed : Failed;
}

QVariantList withoutDoubles(const QVariantList &backups)
{
    QHash<QString, QVariantMap> packed;
    QSet<QString> all;
    for (int i = 0; i < backups.size(); ++i) {
        const QVariantMap map = backups.at(i).toMap();
        const QString path = map.value(QStringLiteral("path")).toString();
        all.insert(path);
        if (path.endsWith(QLatin1String(".gz"))) {
            packed.insert(path, map);
        }
    }
    QVariantList list;
    for (int i = 0; i < backups.size(); ++i) {
        const QVariantMap map = backups.at(i).toMap();
        const QString path = map.value(QStringLiteral("path")).toString();
        const bool wayBack = QFileInfo(path).fileName().startsWith(QLatin1String("before-"));
        if (path.endsWith(QLatin1String(".gz"))) {
            // A way back is always made unpacked: that one is the newer
            if (wayBack && all.contains(path.left(path.size() - 3))) {
                continue;
            }
        } else if (!wayBack && packed.contains(path + QStringLiteral(".gz"))) {
            const QVariantMap other = packed.value(path + QStringLiteral(".gz"));
            if (other.value(QStringLiteral("modified")) == map.value(QStringLiteral("modified"))
                    && other.value(QStringLiteral("owner")) == map.value(QStringLiteral("owner"))) {
                continue;
            }
        }
        list.append(map);
    }
    return list;
}

bool packFolder(const QString &folder, const QString &installId, bool onCard, const QAtomicInt *cancel)
{
    const QDir dir(folder);
    if (!dir.exists()) {
        return true;
    }
    if (onCard) {
        // Left by a card that was pulled (on the phone: AppCore::removeLeftovers). Only of packing: a
        // copy to the card does not run now
        const QStringList left = dir.entryList(QStringList() << QStringLiteral("sailcast-*.db.gz.part"), QDir::Files);
        for (int i = 0; i < left.size(); ++i) {
            QFile::remove(dir.filePath(left.at(i)));
        }
    }
    QStringList names = dir.entryList(QStringList() << QStringLiteral("sailcast-*.db"), QDir::Files, QDir::Name | QDir::Reversed);
    if (!onCard) {
        names << QStringLiteral("before-restore.db") << QStringLiteral("before-merge.db");
    }
    for (int i = 0; i < names.size(); ++i) {
        if (cancel && cancel->load() != 0) {
            return false;
        }
        if (onCard && CardBackups::ownerOf(dir.filePath(names.at(i))) != installId) {
            continue;           // a card goes from phone to phone: only what is surely from this one
        }
        const Result result = packOne(dir.filePath(names.at(i)), installId, false, cancel);
        if (result == Stopped) {
            return false;
        }
        if (result == NoSpace) {
            return true;        // the next start tries again
        }
    }
    return true;
}

bool packSchemaCopies(const QString &database, const QAtomicInt *cancel)
{
    const QFileInfo file(database);
    const QRegularExpression name(QLatin1Char('^') + QRegularExpression::escape(file.fileName())
                                  + QStringLiteral("\\.before-v[0-9]{1,4}$"));
    const QStringList files = file.dir().entryList(QDir::Files);
    for (int i = 0; i < files.size(); ++i) {
        if (name.match(files.at(i)).hasMatch()
                && packOne(file.dir().filePath(files.at(i)), QString(), true, cancel) == Stopped) {
            return false;
        }
    }
    return true;
}

} // namespace BackupPack
