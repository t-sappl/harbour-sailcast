// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SAVEDTEXT_H
#define SAVEDTEXT_H

#include <QByteArray>
#include <QList>
#include <QString>

// (461) Saved page as text: favorites and bookmarks, grouped by folder, written
// as Markdown and read back. Pure text work, no database and no GUI, so it is
// tested on the desktop. The file is meant to be read as raw text (Jolla Notes)
// and rendered (Nextcloud Notes, Obsidian, GitHub); the machine lines are HTML
// comments. The reader never looks at words, only at structure (headings, comments,
// "- h:mm:ss" lines, ">" lines), so the export language does not matter.
//
// Layout: "# title", counts line, header comment, then per folder "## name" +
// folder comment, per episode "### title", info line, link, episode comment,
// bookmarks "- h:mm:ss – name" with the note as "  > ..." lines.
// (474) A quote of the transcript has ">" lines too, after a comment "sailcast:quote" (in the
// reading version after an empty line). The reader leaves it out: it is not a text of the user and
// is made anew from the transcript.
//
// Neither the feed address, the GUID nor the media address is ever written in
// plain text (GUIDs are often the media address, which carries the key of private
// feeds): only 16-digit hashes.
namespace SavedText {

const int FormatVersion = 1;

// Limits of the reader
const qint64 MaxFileBytes = 5 * 1024 * 1024;
const int MaxLineChars = 64 * 1024;
const int MaxEpisodes = 20000;
const int MaxBookmarks = 100000;
const int MaxNoteChars = 10000;
const int MaxNewFolders = 100;   // used by the importer (AppCore)

struct Bookmark {
    int seconds;        // position
    QString name;       // empty: none
    QString note;       // normalized (see normalizeNote), lines joined with \n
    // (474) Only for writing: the paragraph of the transcript at the bookmark, empty = none
    QString quote;
    QString quoteSpeaker;
    int quoteSeconds;   // where the paragraph begins
    Bookmark() : seconds(0), quoteSeconds(0) {}
};

struct Episode {
    // For writing (formatted by the caller, in the language of the export)
    QString podcast;
    QString dateText;
    QString durationText;
    QString link;               // empty: no link line
    // Both ways
    QString title;
    bool favorite;
    bool moved;                 // the folder was chosen by hand (mv=1)
    QString feedHash;           // 16 hex digits or empty
    QString guidHash;
    QString mediaHash;
    QString published;          // YYYY-MM-DD (UTC) or empty
    qint64 favTime;             // unix time of the heart, 0 unknown
    qint64 bookmarkTime;        // unix time of the newest bookmark, 0 unknown
    QList<Bookmark> bookmarks;
    Episode() : favorite(false), moved(false), favTime(0), bookmarkTime(0) {}
};

struct Folder {
    QString name;
    QString kind;               // "podcast", "own", "none" or empty (unknown)
    QList<Episode> episodes;
};

struct Doc {
    QList<Folder> folders;
    int episodeCount() const;
    int favoriteCount() const;
    int bookmarkCount() const;
};

// Text of the header lines, ready formatted by the caller
struct Header {
    QString title;              // "Sailcast – Saved – 21 Dec 2026"
    QString counts;             // "12 episodes · 8 favorites · 30 bookmarks"
    QString appVersion;         // "1.8"
    bool readMarker;            // reading version: the comment "v=1 read" (off for Notes and sharing: only noise there)
    Header() : readMarker(true) {}
};

// withIds=false: reading version (Notes, share): no folder and episode comments,
// header comment "v=1 read"
QString render(const Doc &doc, const Header &header, bool withIds);

enum Error {
    NoError = 0,
    TooLarge,       // file or counts over the limits
    NotText,        // UTF-16 or binary
    NotSailcast,    // no header and no episode comment
    NewerVersion,   // v greater than FormatVersion
    ReadOnlyCopy    // reading version, not importable
};

struct ParseStats {
    Error error;
    int version;
    int episodes;       // blocks read
    int bookmarks;
    int skippedBlocks;  // episode blocks without exactly one episode comment or without any key
    int notRead;        // lines that could not be put anywhere, bookmark lines that do not fit, bookmark lines of skipped blocks
    ParseStats() : error(NoError), version(0), episodes(0), bookmarks(0), skippedBlocks(0), notRead(0) {}
};

// Reads a text. Returns true if doc is filled (stats.error == NoError).
bool parse(const QString &text, Doc *doc, ParseStats *stats);
// Same from the bytes of a file: size limit, UTF-8 (a BOM is removed), UTF-16 is refused
bool parseBytes(const QByteArray &bytes, Doc *doc, ParseStats *stats);

// --- The plan of an import (made by AppCore::planSavedImport, read only; step 4 carries it out) ---

struct PlanBookmark {
    int seconds;
    QString name;
    QString note;
    qint64 created;         // Unix time, 0 = now
    qint64 existingId;      // 0 = a new bookmark; else it exists and only an empty name or note is filled
    bool fillName;
    bool fillNote;
    PlanBookmark() : seconds(0), created(0), existingId(0), fillName(false), fillNote(false) {}
};

struct PlanEpisode {
    qint64 episodeId;
    qint64 podcastId;
    bool setFavorite;
    qint64 favTime;         // 0 = now
    QList<PlanBookmark> bookmarks;
    // The folder: nothing, an existing folder (key "p:<id>" / "f:<id>") or the new own folder
    // newFolders[newFolder] of the plan
    enum Move { NoMove, MoveToKey, MoveToNewFolder };
    Move move;
    QString key;
    int newFolder;
    PlanEpisode() : episodeId(0), podcastId(0), setFavorite(false), favTime(0), move(NoMove), newFolder(-1) {}
};

struct Plan {
    QList<PlanEpisode> episodes;        // in the order of the file; only episodes found on this phone
    QStringList newFolders;             // own folders to create, in the order of the file
    // For the preview
    int found;                  // episodes in the file
    int matched;                // of them on this phone (the same episode twice counts once)
    int notOnPhone;
    QStringList missingTitles;  // of those, at most 50
    int notUpdatedPodcasts;     // podcast known, but without episodes (feed not updated yet)
    int favoritesNew;
    int bookmarksNew;
    int bookmarksExisting;      // already there (also twice in the file)
    int bookmarksCompleted;     // of them, a name or a note was added
    int keepFolder;             // moved by hand here, the choice of this phone stays
    int foldersIgnored;         // no such folder (podcast folder) or not allowed (name, limit of new folders)
    int bookmarksDuplicate;     // twice in the file (two exports one after the other), not counted as existing
    Plan() : found(0), matched(0), notOnPhone(0), notUpdatedPodcasts(0), favoritesNew(0), bookmarksNew(0),
        bookmarksExisting(0), bookmarksCompleted(0), keepFolder(0), foldersIgnored(0), bookmarksDuplicate(0) {}
    bool changesAnything() const;
};

// --- Helpers (public for the tests and for AppCore) ----------------------------

// "h:mm:ss", ASCII digits (never QLocale)
QString clock(int seconds);
// One line without control characters (C0 except tab, bidi controls); line
// breaks become spaces; trimmed
QString cleanLine(const QString &text);
// Note: \r\n -> \n, no control characters except tab and \n, no trailing spaces
// per line, no trailing empty lines, at most MaxNoteChars (no surrogate pair cut)
QString normalizeNote(const QString &text);
// (474) Is the paragraph of a transcript in the note already (a bookmark set in the transcript)?
bool noteHolds(const QString &note, const QString &paragraph);
// Escapes the start of an info line so that Markdown does not turn it into a
// heading, list, quote or comment ("# x" -> "\# x", "1. x" -> "1\. x")
QString maskLine(const QString &line);

// 16 hex digits of SHA-256
QString hash16(const QString &text);
// Feed address without user name and password, then Database::feedKey
QString feedHash(const QString &feedUrl);
// GUID (trimmed)
QString guidHash(const QString &guid);
// Media address without query and fragment, without user name and password
QString mediaHash(const QString &mediaUrl);
// "https://user:pw@host/x" -> "https://host/x"
QString stripUserinfo(const QString &url);

} // namespace SavedText

#endif // SAVEDTEXT_H
