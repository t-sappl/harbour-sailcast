// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TRANSCRIPTSTORE_H
#define TRANSCRIPTSTORE_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include "transcript.h"

// (467) The loaded and the own transcripts: the original files, unchanged, in a folder of their
// own beside the database (independent of downloads, memory card and clean-up), and
// manifest.json that says which episode each belongs to. The key is the feed address and the
// guid, never the number of the episode: a restored database numbers the episodes anew.
//
// Order of writing: the file, then the manifest; each to a temporary file that is renamed.
// The list in memory is read from the manifest and checked against the folder (open()).
// An own transcript (Manual) cannot be loaded again: it is never replaced by one of the feed
// and never removed by itself. The file name says which kind it is ("<key>.own.srt",
// "<key>.vtt"), so a file without an entry (the manifest was lost, or the app ended between
// the two steps) is found again as what it is. Main thread only.
class TranscriptStore
{
public:
    enum Source { Feed, Manual };

    struct Entry
    {
        QString feedUrl;
        QString guid;
        Source source = Feed;
        Transcript::Format format = Transcript::Unknown;
        QString url;            // where it was loaded from
        QString language;
        QString etag;
        QString lastModified;
        QString sha256;         // of the file
        qint64 added = 0;       // seconds since the epoch
        bool byItself = false;  // (474) loaded for a new episode without being asked for: goes after a while
        QString file;           // name in the folder; set by the store
        bool isValid() const { return !file.isEmpty(); }
    };

    explicit TranscriptStore(const QString &folder);

    // Reads the manifest; entries whose file is gone are left out. false = there is a manifest
    // that cannot be read (it is kept as manifest.broken.json)
    bool open();

    static QString key(const QString &feedUrl, const QString &guid);

    bool contains(const QString &feedUrl, const QString &guid) const;
    Entry entry(const QString &feedUrl, const QString &guid) const;     // invalid = none
    QByteArray data(const QString &feedUrl, const QString &guid) const;
    QString filePath(const QString &feedUrl, const QString &guid) const;    // (468) for a worker; empty = none

    // Takes the feed address, guid, source, format, url ... from the entry. Refuses to replace
    // an own transcript by one of the feed.
    // (474) ready: a file in the folder with exactly this data (written by a worker); it is renamed
    bool save(const Entry &entry, const QByteArray &data, QString *error = nullptr, const QString &ready = QString());
    void setByItself(const QString &feedUrl, const QString &guid, bool on);
    bool remove(const QString &feedUrl, const QString &guid);

    // The feed has a new address: its transcripts stay with it. guids: of its episodes, to find
    // files without an entry. false = could not be written
    bool feedMoved(const QString &oldUrl, const QString &newUrl, const QStringList &guids);
    // (470) An episode got another guid: its transcript stays with it
    bool guidChanged(const QString &feedUrl, const QString &oldGuid, const QString &newGuid);
    // (470) Quick, for the rows of a list: is there an own one of an episode with this guid (of any podcast)?
    bool mayBeOwn(const QString &guid) const;
    // Removes loaded transcripts (not the own ones) whose episode is gone; returns how many
    int removeUnused(const QSet<QString> &usedKeys);
    QList<Entry> loaded() const;            // (468) those that came from feeds
    QList<Entry> entries() const { return m_entries.values(); }

    // (469) Keys of own files without an entry (the manifest was lost)
    QStringList ownStrays() const;
    // (474) Of all files without an entry; loaded ones are left when the app ended before endBatch()
    QStringList strays() const { return m_strays.keys(); }
    void adopt(const QString &feedUrl, const QString &guid);

    // (469) Many at once: the manifest is written once, at the end. In between the files are
    // found by their names
    void beginBatch() { m_batch = true; }
    bool endBatch();
    bool inBatch() const { return m_batch; }

    QString folder() const { return m_folder; }
    int count() const { return m_entries.size(); }
    qint64 bytes(Source source) const;

private:
    // The file of one episode to another address and guid, without writing the manifest
    bool moveOne(const QString &oldUrl, const QString &oldGuid, const QString &newUrl, const QString &newGuid, bool *changed);
    QString path(const QString &file) const { return m_folder + QLatin1Char('/') + file; }
    bool writeManifest(QString *error = nullptr) const;

    QString m_folder;
    QHash<QString, Entry> m_entries;    // by key
    bool m_batch = false;
    QHash<QString, QString> m_strays;   // files without an entry: key -> name (an own one first)
};

#endif // TRANSCRIPTSTORE_H
