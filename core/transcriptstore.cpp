// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcriptstore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <cstdio>

namespace {

const int ManifestVersion = 1;

const Transcript::Format Formats[] = { Transcript::Vtt, Transcript::Srt, Transcript::Json, Transcript::Html, Transcript::Text };

Transcript::Format formatOfSuffix(const QString &suffix)
{
    for (unsigned i = 0; i < sizeof(Formats) / sizeof(Formats[0]); ++i) {
        if (Transcript::suffixOf(Formats[i]) == suffix) {
            return Formats[i];
        }
    }
    return Transcript::Unknown;
}

bool isOwnFile(const QString &file)
{
    return file.section(QLatin1Char('.'), 1, 1) == QLatin1String("own");
}

QString fileName(const QString &key, TranscriptStore::Source source, Transcript::Format format)
{
    return key + (source == TranscriptStore::Manual ? QStringLiteral(".own.") : QStringLiteral("."))
            + Transcript::suffixOf(format);
}

bool writeFile(const QString &path, const QByteArray &data, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

} // namespace

TranscriptStore::TranscriptStore(const QString &folder)
    : m_folder(folder)
{
}

QString TranscriptStore::key(const QString &feedUrl, const QString &guid)
{
    const QByteArray text = feedUrl.toUtf8() + '\n' + guid.toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex());
}

bool TranscriptStore::open()
{
    m_entries.clear();
    m_strays.clear();
    bool ok = true;
    QFile file(path(QStringLiteral("manifest.json")));
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
        file.close();
        ok = document.isObject() && document.object().value(QStringLiteral("transcripts")).isArray();
        if (!ok) {
            // Kept for a look; the files are found by their names
            const QString kept = path(QStringLiteral("manifest.broken.json"));
            QFile::remove(kept);
            QFile::rename(file.fileName(), kept);
        }
        const QJsonArray list = document.object().value(QStringLiteral("transcripts")).toArray();
        for (int i = 0; i < list.size(); ++i) {
            const QJsonObject o = list.at(i).toObject();
            Entry e;
            e.feedUrl = o.value(QStringLiteral("feed")).toString();
            e.guid = o.value(QStringLiteral("guid")).toString();
            e.file = QFileInfo(o.value(QStringLiteral("file")).toString()).fileName();
            e.source = isOwnFile(e.file) ? Manual : Feed;
            e.format = formatOfSuffix(QFileInfo(e.file).suffix());
            e.url = o.value(QStringLiteral("url")).toString();
            e.language = o.value(QStringLiteral("language")).toString();
            e.etag = o.value(QStringLiteral("etag")).toString();
            e.lastModified = o.value(QStringLiteral("last_modified")).toString();
            e.sha256 = o.value(QStringLiteral("sha256")).toString();
            e.added = qint64(o.value(QStringLiteral("added")).toDouble());
            e.byItself = o.value(QStringLiteral("by_itself")).toBool();
            const QString k = key(e.feedUrl, e.guid);
            if (e.file.startsWith(k + QLatin1Char('.')) && e.format != Transcript::Unknown && QFileInfo(path(e.file)).isFile()) {
                m_entries.insert(k, e);
            }
        }
    }
    const QStringList files = QDir(m_folder).entryList(QDir::Files, QDir::Name);
    for (int i = 0; i < files.size(); ++i) {
        const QString k = files.at(i).section(QLatin1Char('.'), 0, 0);
        if (k.size() == 64 && files.at(i).endsWith(QLatin1String(".new"))) {
            QFile::remove(path(files.at(i)));       // (474) the app ended before it was taken over
            continue;
        }
        if (k.size() != 64 || formatOfSuffix(QFileInfo(files.at(i)).suffix()) == Transcript::Unknown
                || m_entries.value(k).file == files.at(i)) {
            continue;
        }
        if (!m_strays.contains(k) || isOwnFile(files.at(i))) {
            m_strays.insert(k, files.at(i));
        }
    }
    return ok;
}

QStringList TranscriptStore::ownStrays() const
{
    QStringList keys;
    for (QHash<QString, QString>::const_iterator it = m_strays.constBegin(); it != m_strays.constEnd(); ++it) {
        if (isOwnFile(it.value())) {
            keys.append(it.key());
        }
    }
    return keys;
}

bool TranscriptStore::endBatch()
{
    m_batch = false;
    return writeManifest();
}

bool TranscriptStore::writeManifest(QString *error) const
{
    if (m_batch) {
        return true;
    }
    QStringList keys = m_entries.keys();
    keys.sort();
    QJsonArray list;
    for (int i = 0; i < keys.size(); ++i) {
        const Entry e = m_entries.value(keys.at(i));
        QJsonObject o;
        o.insert(QStringLiteral("feed"), e.feedUrl);
        o.insert(QStringLiteral("guid"), e.guid);
        o.insert(QStringLiteral("source"), e.source == Feed ? QStringLiteral("feed") : QStringLiteral("manual"));
        o.insert(QStringLiteral("file"), e.file);
        o.insert(QStringLiteral("url"), e.url);
        o.insert(QStringLiteral("language"), e.language);
        o.insert(QStringLiteral("etag"), e.etag);
        o.insert(QStringLiteral("last_modified"), e.lastModified);
        o.insert(QStringLiteral("sha256"), e.sha256);
        o.insert(QStringLiteral("added"), double(e.added));
        if (e.byItself) {
            o.insert(QStringLiteral("by_itself"), true);
        }
        list.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), ManifestVersion);
    root.insert(QStringLiteral("transcripts"), list);
    return writeFile(path(QStringLiteral("manifest.json")), QJsonDocument(root).toJson(QJsonDocument::Indented), error);
}

TranscriptStore::Entry TranscriptStore::entry(const QString &feedUrl, const QString &guid) const
{
    const QString k = key(feedUrl, guid);
    const Entry known = m_entries.value(k);
    const QString stray = m_strays.value(k);
    // An own file without an entry wins over a loaded one
    if (stray.isEmpty() || (known.isValid() && (known.source == Manual || !isOwnFile(stray)))) {
        return known;
    }
    Entry e;
    e.feedUrl = feedUrl;
    e.guid = guid;
    e.file = stray;
    e.source = isOwnFile(stray) ? Manual : Feed;
    e.format = formatOfSuffix(QFileInfo(stray).suffix());
    return e;
}

bool TranscriptStore::contains(const QString &feedUrl, const QString &guid) const
{
    return entry(feedUrl, guid).isValid();
}

QByteArray TranscriptStore::data(const QString &feedUrl, const QString &guid) const
{
    const Entry e = entry(feedUrl, guid);
    QFile file(path(e.file));
    if (!e.isValid() || !file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    return file.read(Transcript::MaxBytes + 1);     // parse() says "too large"
}

QString TranscriptStore::filePath(const QString &feedUrl, const QString &guid) const
{
    const Entry e = entry(feedUrl, guid);
    return e.isValid() ? path(e.file) : QString();
}

QList<TranscriptStore::Entry> TranscriptStore::loaded() const
{
    QList<Entry> list;
    for (QHash<QString, Entry>::const_iterator it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        if (it.value().source == Feed) {
            list.append(it.value());
        }
    }
    return list;
}

bool TranscriptStore::save(const Entry &entry, const QByteArray &data, QString *error, const QString &ready)
{
    const QString k = key(entry.feedUrl, entry.guid);
    const Entry before = this->entry(entry.feedUrl, entry.guid);
    if (before.isValid() && before.source == Manual && entry.source == Feed) {
        if (error) {
            *error = QStringLiteral("the episode has a transcript of your own");
        }
        return false;
    }
    if (!QDir().mkpath(m_folder)) {
        if (error) {
            *error = QStringLiteral("the folder cannot be created");
        }
        return false;
    }
    Entry e = entry;
    e.file = fileName(k, entry.source, entry.format);
    e.format = formatOfSuffix(QFileInfo(e.file).suffix());
    e.sha256 = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    if (e.added <= 0) {
        e.added = QDateTime::currentMSecsSinceEpoch() / 1000;
    }
    if (ready.isEmpty() || std::rename(QFile::encodeName(ready).constData(), QFile::encodeName(path(e.file)).constData()) != 0) {
        if (!writeFile(path(e.file), data, error)) {
            return false;
        }
    }
    const Entry known = m_entries.value(k);
    m_entries.insert(k, e);
    const bool written = writeManifest(error);
    if (!written && before.file == e.file) {
        // (470, review) Stored under the name it had: the list on the disk still leads to it
        qWarning("Transcripts: the list of the files could not be written");
    } else if (!written) {
        if (known.isValid()) {
            m_entries.insert(k, known);
        } else {
            m_entries.remove(k);
        }
        if (before.file != e.file && known.file != e.file) {
            QFile::remove(path(e.file));
        }
        return false;
    }
    // What was there before in another format or from another source
    const QStringList old = QStringList() << known.file << m_strays.take(k);
    for (int i = 0; i < old.size(); ++i) {
        if (!old.at(i).isEmpty() && old.at(i) != e.file) {
            QFile::remove(path(old.at(i)));
        }
    }
    return true;
}

bool TranscriptStore::remove(const QString &feedUrl, const QString &guid)
{
    const QString k = key(feedUrl, guid);
    const QStringList files = QStringList() << m_entries.value(k).file << m_strays.value(k);
    for (int i = 0; i < files.size(); ++i) {
        if (!files.at(i).isEmpty() && !QFile::remove(path(files.at(i))) && QFileInfo(path(files.at(i))).exists()) {
            return false;
        }
    }
    m_strays.remove(k);
    return m_entries.remove(k) == 0 || writeManifest();
}

bool TranscriptStore::feedMoved(const QString &oldUrl, const QString &newUrl, const QStringList &guids)
{
    if (oldUrl == newUrl) {
        return true;
    }
    QSet<QString> all;
    for (int i = 0; i < guids.size(); ++i) {
        all.insert(guids.at(i));
    }
    for (QHash<QString, Entry>::const_iterator it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        if (it.value().feedUrl == oldUrl) {
            all.insert(it.value().guid);
        }
    }
    bool ok = true;
    bool changed = false;
    for (QSet<QString>::const_iterator it = all.constBegin(); it != all.constEnd(); ++it) {
        ok = moveOne(oldUrl, *it, newUrl, *it, &changed) && ok;
    }
    return (!changed || writeManifest()) && ok;
}

bool TranscriptStore::guidChanged(const QString &feedUrl, const QString &oldGuid, const QString &newGuid)
{
    bool changed = false;
    const bool ok = oldGuid == newGuid || moveOne(feedUrl, oldGuid, feedUrl, newGuid, &changed);
    return (!changed || writeManifest()) && ok;
}

bool TranscriptStore::moveOne(const QString &oldUrl, const QString &oldGuid, const QString &newUrl, const QString &newGuid,
                              bool *changed)
{
    Entry e = entry(oldUrl, oldGuid);
    const Entry there = entry(newUrl, newGuid);
    if (!e.isValid() || (there.isValid() && (there.source == Manual || e.source == Feed))) {
        return true;        // the new address has one of its own; the old one stays where it is
    }
    // Renamed, the name carries key and kind: also without the manifest it is found again
    const QString oldKey = key(oldUrl, oldGuid);
    const QString newKey = key(newUrl, newGuid);
    const QString oldFile = e.file;
    e.feedUrl = newUrl;
    e.guid = newGuid;
    e.file = fileName(newKey, e.source, e.format);
    if (!QFile::rename(path(oldFile), path(e.file))) {
        return false;
    }
    if (m_strays.value(oldKey) == oldFile) {
        m_strays.remove(oldKey);
    }
    if (m_entries.value(oldKey).file == oldFile) {
        m_entries.remove(oldKey);
    }
    if (there.isValid()) {
        QFile::remove(path(there.file));
        m_strays.remove(newKey);
    }
    m_entries.insert(newKey, e);
    *changed = true;
    return true;
}

void TranscriptStore::adopt(const QString &feedUrl, const QString &guid)
{
    const QString k = key(feedUrl, guid);
    Entry e = entry(feedUrl, guid);
    if (!e.isValid() || m_strays.value(k) != e.file) {
        return;
    }
    if (e.added <= 0) {
        e.added = QFileInfo(path(e.file)).lastModified().toMSecsSinceEpoch() / 1000;
    }
    const QString loaded = m_entries.value(k).file;
    m_entries.insert(k, e);
    m_strays.remove(k);
    if (writeManifest() && !loaded.isEmpty() && loaded != e.file) {
        QFile::remove(path(loaded));
    }
}

void TranscriptStore::setByItself(const QString &feedUrl, const QString &guid, bool on)
{
    const QHash<QString, Entry>::iterator it = m_entries.find(key(feedUrl, guid));
    if (it != m_entries.end() && it.value().byItself != on) {
        it.value().byItself = on;
        writeManifest();
    }
}

bool TranscriptStore::mayBeOwn(const QString &guid) const
{
    for (QHash<QString, Entry>::const_iterator it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        if (it.value().source == Manual && it.value().guid == guid) {
            return true;
        }
    }
    return false;
}

int TranscriptStore::removeUnused(const QSet<QString> &usedKeys)
{
    QStringList files;
    for (QHash<QString, Entry>::iterator it = m_entries.begin(); it != m_entries.end();) {
        if (it.value().source == Feed && !usedKeys.contains(it.key())) {
            files.append(it.value().file);
            it = m_entries.erase(it);
        } else {
            ++it;
        }
    }
    if (files.isEmpty()) {
        return 0;
    }
    for (int i = 0; i < files.size(); ++i) {
        QFile::remove(path(files.at(i)));
    }
    writeManifest();
    return files.size();
}

qint64 TranscriptStore::bytes(Source source) const
{
    qint64 sum = 0;
    for (QHash<QString, Entry>::const_iterator it = m_entries.constBegin(); it != m_entries.constEnd(); ++it) {
        if (it.value().source == source) {
            sum += QFileInfo(path(it.value().file)).size();
        }
    }
    return sum;
}
