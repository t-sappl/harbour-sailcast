// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcriptcopies.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>

#include "database.h"
#include "folderextras.h"
#include "localfolders.h"

namespace TranscriptCopies {

namespace {

const char *const Prefix = "transcriptCopy:";

QString keyOf(const QString &path)
{
    return QLatin1String(Prefix) + path;
}

struct Record
{
    QString sha256;
    QString before;         // while being written ("~new,old<tab>audio"): the one it replaces
    QString audio;
    bool pending = false;
    bool isValid() const { return !sha256.isEmpty(); }
};

Record parsed(const QString &value)
{
    Record record;
    const int tab = value.indexOf(QLatin1Char('\t'));
    if (tab > 0) {
        record.sha256 = value.left(tab);
        record.pending = record.sha256.startsWith(QLatin1Char('~'));
        if (record.pending) {
            record.before = record.sha256.section(QLatin1Char(','), 1);
            record.sha256 = record.sha256.mid(1).section(QLatin1Char(','), 0, 0);
        }
        record.audio = value.mid(tab + 1);
    }
    return record;
}

// A link counts as there, also one that leads nowhere
bool isThere(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

// Exactly the file that was written
bool isOurs(const QString &path, const Record &record)
{
    const QFileInfo info(path);
    if (!record.isValid() || !info.isFile() || info.isSymLink()) {
        return false;
    }
    const QString sha256 = QString::fromLatin1(FolderExtras::fileSha256Hex(path));
    return sha256 == record.sha256 || (!record.before.isEmpty() && sha256 == record.before);
}

} // namespace

QString pathFor(const QString &audioFile, const QString &suffix)
{
    const QFileInfo info(audioFile);
    return QDir::cleanPath(info.absolutePath() + QLatin1Char('/') + info.completeBaseName() + QLatin1Char('.') + suffix);
}

Result write(Database *database, const QString &audioFile, const QString &source, const QString &sha256,
             const QString &suffix)
{
    const QString path = pathFor(audioFile, suffix);
    if (suffix.isEmpty() || sha256.isEmpty() || path == QDir::cleanPath(audioFile) || LocalFolders::isProtected(path)) {
        return Failed;
    }
    const Record record = parsed(database->setting(keyOf(path)));
    if (record.isValid() && !record.pending && record.audio == audioFile && record.sha256 == sha256) {
        return Present;         // also when the user deleted it: it does not come back
    }
    const bool there = isThere(path);
    if (there) {
        if (!isOurs(path, record)) {
            if (record.isValid()) {
                database->setSetting(keyOf(path), QString());      // changed by the user: theirs from now on
            }
            return Foreign;
        }
        if (record.audio != audioFile && QFileInfo::exists(record.audio)) {
            return Foreign;     // that of another episode (same name, other kind of audio file)
        }
    }
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        return Failed;
    }
    const QByteArray data = in.readAll();
    if (QString::fromLatin1(FolderExtras::sha256Hex(data)) != sha256) {
        return Failed;          // replaced meanwhile: the next round
    }
    // The record first, marked: if the app ends in between, the next round does it again
    const QString old = record.isValid() ? record.sha256 + QLatin1Char('\t') + record.audio : QString();
    database->setSetting(keyOf(path), QLatin1Char('~') + sha256 + QLatin1Char(',') + (record.isValid() ? record.sha256 : QString())
                         + QLatin1Char('\t') + audioFile);
    QSaveFile out(path);
    const bool ready = out.open(QIODevice::WriteOnly) && out.write(data) == data.size();
    // Written by somebody else meanwhile (a slow card)
    const bool foreign = ready && (there ? !isOurs(path, record) : isThere(path));
    if (foreign) {
        out.cancelWriting();
        out.commit();
        database->setSetting(keyOf(path), QString());
        return Foreign;
    }
    if (!ready || !out.commit()) {
        qWarning("Transcript beside \"%s\" not written: %s", qPrintable(QFileInfo(audioFile).fileName()),
                 qPrintable(out.errorString()));
        database->setSetting(keyOf(path), old);
        return Failed;
    }
    database->setSetting(keyOf(path), sha256 + QLatin1Char('\t') + audioFile);
    // One in another format from before
    const char *const suffixes[] = { "vtt", "srt", "json", "html", "txt" };
    for (const char *other : suffixes) {
        const QString otherPath = pathFor(audioFile, QLatin1String(other));
        const Record otherRecord = otherPath == path ? Record() : parsed(database->setting(keyOf(otherPath)));
        if (otherRecord.isValid() && otherRecord.audio == audioFile
                && (!isOurs(otherPath, otherRecord) || LocalFolders::removeFile(otherPath))) {
            database->setSetting(keyOf(otherPath), QString());
        }
    }
    return Written;
}

void removeFor(Database *database, const QString &audioFile)
{
    const QHash<QString, QString> all = database->settingsWithPrefix(QLatin1String(Prefix));
    for (QHash<QString, QString>::const_iterator it = all.constBegin(); it != all.constEnd(); ++it) {
        const Record record = parsed(it.value());
        if (!record.isValid() || record.audio != audioFile) {
            continue;
        }
        if (!isThere(it.key()) && !QFileInfo(QFileInfo(it.key()).absolutePath()).isDir()) {
            continue;       // the card is out: the next sweep() after the audio file has gone
        }
        if (!isOurs(it.key(), record) || LocalFolders::removeFile(it.key())) {
            database->setSetting(keyOf(it.key()), QString());
        }
    }
}

int sweep(Database *database)
{
    int removed = 0;
    const QHash<QString, QString> all = database->settingsWithPrefix(QLatin1String(Prefix));
    for (QHash<QString, QString>::const_iterator it = all.constBegin(); it != all.constEnd(); ++it) {
        const Record record = parsed(it.value());
        if (it.value().isEmpty() || (record.isValid() && QFileInfo::exists(record.audio))) {
            continue;
        }
        if (!isThere(it.key())) {
            // Also gone. Not there with its folder: the card may be out
            if (QFileInfo(QFileInfo(it.key()).absolutePath()).isDir()) {
                database->setSetting(keyOf(it.key()), QString());
            }
            continue;
        }
        if (isOurs(it.key(), record)) {
            if (!LocalFolders::removeFile(it.key())) {
                continue;
            }
            ++removed;
        }
        database->setSetting(keyOf(it.key()), QString());
    }
    return removed;
}

bool removeLeftOver(Database *database, const QString &path)
{
    if (!isLeftOver(database, path)) {
        return true;
    }
    if (!LocalFolders::removeFile(path)) {
        return false;
    }
    database->setSetting(keyOf(QDir::cleanPath(path)), QString());
    return true;
}

void forgetAll(Database *database)
{
    const QHash<QString, QString> all = database->settingsWithPrefix(QLatin1String(Prefix));
    for (QHash<QString, QString>::const_iterator it = all.constBegin(); it != all.constEnd(); ++it) {
        database->setSetting(keyOf(it.key()), QString());
    }
}

bool isLeftOver(const Database *database, const QString &path)
{
    const Record record = parsed(database->setting(keyOf(QDir::cleanPath(path))));
    return record.isValid() && !QFileInfo::exists(record.audio) && isOurs(QDir::cleanPath(path), record);
}

} // namespace TranscriptCopies
