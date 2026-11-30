# SD card, steps 4-6 – card removed, missing, changed from outside (design for review, Thomas + Claude, 22 Nov 2026)

Status: step 4 built in 388 (22 Nov 2026); steps 5 and 6 not built. Builds on steps 2/3 (builds 377-382; tests 4.323, 4.325, 4.327). Input: forum posts of 20/21 Nov (users of Podcini on AAS and Podcatcher; see TODO) and Thomas' decisions of 22 Nov.

## 1. Goal

The card is the easy part. What matters is correct behavior when the card is **removed, not there at app start, not there when a download or an episode starts, mounted late, replaced, or when files on it are changed from outside** (file manager, script). The user must never lose a download archive silently. Hundreds of GB of podcasts kept for offline use and for playing on old computers are a real use case.

## 2. Rules (fixed, apply to all steps)

1. A location change never moves, overwrites or deletes anything by itself. Existing files stay where they are (moving is its own function, "Move downloads", build 393, with a list and a question).
2. Every change of the location and every unknown card needs a question.
3. Target folder already used: ask "merge" (keep existing files, never overwrite same names) or cancel.
4. The database is never reset unless the user chooses it explicitly.
5. Doubt about the card (not ready, unverified, other card, read-only) = nothing is removed, nothing is deleted. Only state `Mounted` and verified counts as "the card is there".
6. No automatic fallback to phone/Music storage. Without the card: no download, stream if possible, clear message otherwise.
7. Nothing in the GUI thread touches card files (stat, size sums, delete): worker only.

## 3. What the code does today (checked 22 Nov, build 382)

- Card states (`RemovableMedia`): `CardAvailable` only for a verified, mounted card; `NotReady`, `Unverified`, `OtherCard` count as missing.
- Download to a missing card fails at once with a message; no queue, no shadow folder (step 3). Auto-download is skipped with a log line.
- `DownloadManager` cleanup (`clearOrphans`-style loop): entries on a card are **skipped** completely in the GUI thread – so there is no automatic deleting of played downloads on the card today.
- `verifyCardEntries()` (worker `CardVerifyJob`, only while the card is there, at most every 5 s): entries whose file is not on the card any more are **cleared silently**, one log line per podcast ("N files of X are not on their card any more - entries removed"). No threshold, no message to the user.
- Phone/Music: since 374 a missing file clears the entry silently when the root folder exists; a missing root (card) keeps entries.
- Playing a download whose file is gone: checked at play, ➕ and "download" since 374; a data-stream error after external renaming was reported once (restart fixed it).

## 4. Decisions of 22 Nov (Thomas)

| # | Question | Decision |
|---|---|---|
| 1 | Manual download without card | Fails at once with the message, no queue |
| 2 | Streaming instead of the card file | Respects the mobile-data setting; no stream URL → clear message |
| 3 | Catch-up when the card is back | Only what was due by the normal rules anyway (auto-download, `downloads.resume`), not "everything since" |
| 4 | Cleanup of played downloads on the card | **Off by default on the card**, only by explicit choice. Manual "delete played" always possible with a question and the number. |
| 5 | Files missing on a verified card | **Threshold:** silent (log line) only if at most 5 files of a podcast are missing **and** not more than half of its downloads (1 of 2 is silent, 2 of 3 is not; review 22 Nov); otherwise, or when the podcast folder is missing: **message with two ways** "Rescan" / "Remove entries". Entries stay until the user chooses. |
| 6 | New or different card | In 1.6 two ways only: "use as new location (old entries stay with the old card)" and "forget the old card" (entries removed, files untouched). Rebuilding the archive by downloading everything again comes after 1.6 (the dialog does not promise it). **Changed 23 Nov (Thomas): 2b – the chosen card is fixed (`downloads.cardId`); a different card is not used for downloads until the user decides; card downloads pause with "New memory card – tap to decide"; texts in `TEXTS-392-DRAFT.md` §E.** |

The threshold (5) is a constant; Phone/Music keep the silent behavior of 374.

## 5. Step 4 – card missing, clean-up, files changed from outside

- **Catch-up:** when the card state changes to `CardAvailable`, run the auto-download check and `downloads.resume` once (rules as before, WLAN/mobile setting respected). No queue is stored.
- **Missing files (worker):** `verifyCardEntries` counts per podcast. 1-5: clear as today. More, or the folder is gone: do not clear; keep a pending notice (per podcast and card) and show it on the Downloads page and in the podcast settings: "N files are no longer in the folder – Rescan / Remove entries". "Rescan" matches files in the folder again by name/ID and re-links; the rest goes to "Remove entries".
- **Counters:** the downloaded count and size shown in the podcast settings come from the worker result, never from a GUI-thread scan; after a rescan or clear they are recomputed (forum: count did not reset, new downloads were added to the old count).
- **Manual "delete played":** includes card entries (worker), question with the number, message for files not deleted because the card is missing. No automatic cleanup on the card unless chosen.
- **Empty folders:** `rmdir` only, only under `<card>/Podcasts/`, only when empty (foreign files stay), after deleting.
- **`.part` leftovers:** own `*.part` below `<card>/Podcasts/` older than the download session, worker only, only `CardAvailable`.
- **Log:** one English line per decision (card state change, catch-up, cleared, kept because of threshold).

## 6. Step 5 – playback without the card (decided 23 Nov, Thomas + Gemini review; build 390)

Found in the code (23 Nov): (a) `Archiver::playbackSources` calls `QFile::exists` on a card path in the GUI thread; (b) without the file the list is only the feed URL, so play streams silently, also on mobile data (only video has a rule); (c) `_tryNextSource()` on a playback error moves from the file to the stream by itself, also mid-episode and on mobile data; (d) an error without another source shows "Cannot play: <technical text>"; (e) `core.queueNext` returns the next playlist id without asking whether it can be played.

Rules:
1. **Sources:** for a card path the list uses the card state (`pathState`) and the cached file sizes (`m_cardSizes`), never `stat`. Card there and file known: the file. Otherwise the stream URL, marked "card missing".
2. **Start (tap, headset, ⏭) of an episode on a missing card:** on **Wi-Fi** it streams at once with a short message "Memory card not available – streaming". On **mobile data** a question as for videos (`MobileDataDialog`, size in MB if known; asked once per episode): stream / cancel. **No stream possible** (offline, no URL): message "The file is on the memory card, which is not available"; if the episode is loaded in the player it offers "Close episode". Nothing is cleared; position, played flag and download entry stay.
3. **Automatic advance (end of an episode, playlist) never asks and never streams on mobile data:** on Wi-Fi it streams like any episode; otherwise the item is skipped (rule 5).
4. **Card pulled or file gone while playing:** `stop()` and `source = ""` (the descriptor is released), the position saved is the **last good position** (`_lastGoodMs`), never `player.position` after the error (it can be 0); then the message of rule 2. **No switch to the stream by itself** (`_tryNextSource` must not go from a local file to a stream without rule 2); tap on play afterwards follows rule 2. MPRIS goes to stopped; the sleep timer is cancelled with the stop.
5. **Playlist:** on automatic advance, items that cannot be played now (card missing and not allowed to stream) are skipped, stay in the list, one pass at most, **one** collected message at the end (never one per item); if none can be played, one message and the player stays as it is. A tap or ⏭ on such an item does not jump on: it says why (rule 2). Skipping lives in QML on top of `core.queueNext`/`nextEpisode` with a new `core.playableNow(id)` (state: ok / streamable / not playable), no stat.
6. **Error fallback:** when `onError` hits a file on a card whose state changed within the scan window (file deleted or card pulled just before), the message of rule 2 is shown, not the raw error; position and state are left alone.
7. **Stream instead of the file:** the stored duration, chapters and position are not overwritten (streams can differ in length, e.g. inserted ads); the position is used as stored.
8. **Same card back while streaming:** the stream goes on; the file is used at the next start or episode change.
9. "Close episode" (`PLAYER-CLOSE-DESIGN.md` §8) releases the file before ejecting the card; the automatic close at the end follows §8 as well.

Not adopted from the review: dropping the skipping completely (Gemini): only the automatic advance skips, manual actions explain.

## 7. Step 6 – UI

- Location per podcast and default (Phone / Music / Card), card status page (state, free space, used by Sailcast, last check), backup location (also card, same checks, never delete when the card is missing).
- New card: dialog with the two ways of decision 6. Adopting = prefix rewrite of the entries (also for another user name or device).
- Settings text "what Sailcast deletes automatically" (TODO 20 Nov): played downloads after the period (not on the card unless chosen), sync removal, 30 days without subscription, entries without file (with the threshold above).
- Rules 1-4 appear as confirmation dialogs; nothing silent.

## 8. Test matrix (new test number after the build)

| Case | Expected |
|---|---|
| App start without card | no clearing, streaming, message at download |
| Card mounts late after boot (`NotReady`) | treated as missing, not "gone"; nothing cleared |
| Card pulled during download / during playback | download fails with message, partial file handled; playback continues or switches as in step 5, position saved |
| Card inserted later | catch-up once, no mass download |
| Podcast folder renamed externally | message with two ways, entries unchanged until chosen |
| 1-5 files deleted externally | silent adjust, log line |
| File replaced externally (same name) | no crash, size/length checked at play |
| Other card / new card | dialog; downloads to the card pause until the user decides (2b, 23 Nov) |
| Card read-only | download refused with message, nothing removed |
| Hundreds of GB / thousands of files | no UI block (`TIMING ui blocked`), counters from the worker |

## 9. Open questions for the review

1. Is the threshold model (5 / folder missing) right, or does it still hide a loss (e.g. 5 files of 6 in a small podcast)? Per podcast a relative rule too (e.g. more than half)?
2. Can a mounted card that is verified still show an empty or partial listing (slow card, file system not fully ready, vfat cache) so that the worker sees "missing" for files that are there? How do we guard against that (second look after a delay, check that the listing is not empty while entries exist)?
3. Catch-up when the card returns: can it produce a burst (many podcasts due at once) that hits the card and the network at once? Limit?
4. "Rescan" by name/ID: what if the user renamed files, not only the folder? Is a fallback by size/duration worth it or a trap?
5. Streaming fallback for a card episode when the feed URL is gone or the episode left the feed: any trap for the position/state?
6. Anything in the forum wishes (Podcini data loss, Podcatcher users) that this plan still allows to happen?

## 10. Review of 22 Nov (Gemini), checked against the code by Claude

Adopted (all become part of steps 4-6):
1. **Relative threshold** (see decision 5): a small podcast whose few files are all gone is not cleared silently.
2. **`stat()` with errno instead of `QFileInfo::exists`** in `CardVerifyJob` (checked: it uses `QFileInfo::exists`, which turns EIO/EACCES into "missing"). Only `ENOENT` counts as missing; any other error aborts the whole scan, nothing is cleared (the existing `usableNow` checks stay).
3. **Verification frequency** (checked: throttled to 5 s but triggered by play, reconcile and scans, one `stat` per entry): once per mount event and on demand (rescan, opening the podcast); per folder one `entryList` compared in memory instead of thousands of `stat` calls on vfat.
4. **`removeProvisional` (30 days without use) deletes files on the card in the GUI thread** (checked; this is for podcasts listened to *without subscribing*, not for unsubscribed ones – Gemini misread that part, but the card hole is real): provisional podcasts with downloads on the card are not removed automatically, no card file is deleted by this rule.
5. **"Delete played" dialog** shows the number split by location ("12 on the phone, 130 on the card"), card part deselectable.
6. **`.part` cleanup:** at least 24 h old by `mtime`, not owned by an active or paused job (vfat stores local time with 2 s resolution; clock/zone changes).
7. **Catch-up** after the card is back: wait about 5 s (mount, verify, tracker), then respect the normal download parallelism; the number on the card is decided after measuring (`TIMING card`).
8. **Rescan** only by file name / episode ID, case-insensitive and NFC-normalized (vfat, Mac/Windows renames); **no** matching by size or duration.
9. **Stream fallback error** for an episode whose download path is on a missing card: the error handler must not change position, played flag or download path; message only.
10. **Playlist auto-advance:** at most one pass over the list; if nothing is playable, stop and show one message (test: only card episodes + offline).
11. **`mountGeneration`** counter: a worker result from an older mount cycle is discarded.

Not adopted: the `rmdir` finding (checked: `removeEmptyFolders` already removes Sailcast's own `folder.jpg`/`.m3u8` when nothing else is left, 375). What does change: for the card the call moves to the worker and the card's `Podcasts` root is added to the roots.

Added to the test matrix: clock/zone changed with a `.part` file present; folder or file renamed on a PC (umlauts, case); card inserted, pulled after 2 s, inserted again; playlist with only card episodes while offline; stream fallback with a dead URL; provisional podcast with card downloads.
