# SD card, step 3 – writing downloads to the card (design for review, Thomas + Claude, 21 Nov 2026)

Status: proposal, nothing built. Builds on step 2 (build 377/379, tested 21 Nov: `SD-STEP2-DESIGN.md`, TEST-PROTOCOL 4.323).

## 1. Goal of step 3

A download can go to the card, safely: only to a card that is really there and is the known one, with the right free-space check, without shadow folders on a missing mount point, and without breaking the existing phone/Music behavior. No new UI yet (step 6): the location is chosen by hidden settings, so step 3 can be tested on the device.

Not in step 3: waiting for a missing card (step 4), playback without the card (step 5), UI and settings pages (step 6), moving existing downloads (later update).

## 2. What the code does today (checked 21 Nov)

- **Two locations only.** `podcastInMusic(id)` reads `podcast.<id>.inMusic` or `downloads.inMusic` (src/appcore.cpp:4143). In music: `Archiver::musicTarget(episodeId)` = `<archiveRoot>/<podcast folder>/<file>` (core/archiver.cpp:181); otherwise `DownloadManager::defaultTarget` in the hidden phone folder (core/downloadmanager.cpp:167). `archiveRoot()` is the setting `archive.dir` or `Music/Podcasts`.
- **Path in the DB is absolute** (`episodes.download_path`). Step 2 already classifies such a path with `RemovableMedia::pathState` (not on a card / card available / card absent / card unknown) from the snapshot, without file access, and learned UUIDs (`cards.known`).
- **Free space** is one number: `QStorageInfo(m_directory)` of the hidden phone folder (`freeBytes()`, `fitsInStorage()`), reserve fixed 500 MB (core/downloadmanager.cpp:256-266, .h:75). `AppCore::download` checks it before the target is even known (src/appcore.cpp:3535); `downloadAll` sums the sizes against that one number (4120). For a card this is wrong in both directions.
- **Writing** runs in the GUI thread: `mkpath(folder)`, open `<target>.part` in append mode, `write` in the `readyRead` slot, then `remove(target)` (if present) + `rename` (core/downloadmanager.cpp:299-306, 465-476). Resume from the `.part` size by `Range`.
- **Name collision:** `defaultTarget` adds ` (<id>)` if the file exists and belongs to another episode; `musicTarget` returns an empty target if the file exists and the caller then loads to the phone ("A file of this episode is already in the Music folder – loading to the phone"). On vfat `QFile::exists` is case-insensitive (device test 20 Nov), so collisions by case are already caught.
- **Stale `.part` clean-up** (`removeStaleParts`, 209) walks the phone folder and the archive root, in the GUI thread.
- **Metadata/M3U/cover** only write into folders that exist (378: `logMetadataError`), so they cannot create a shadow folder. 4.323 showed that they do write `<Folder>.m3u8` and `folder.jpg` into any card folder that holds a download.

## 3. Findings that shape the design

1. **`mkpath` on a missing mount point is the real danger.** When the card is out, `/run/media/defaultuser/6B00-3349` is gone (device test 20 Nov). A `mkpath` would create it on the root tmpfs: a shadow tree, the download "succeeds" into RAM/flash, and the next mount hides it. Every write to a card path must go through one guard that requires `CardAvailable` (mounted, ready, writable, UUID equals the known one) immediately before `mkpath` and before opening the `.part`.
2. **The mount option `flush` on vfat** (device log) makes writes close to synchronous. Writing a download in the GUI thread (readyRead slots) may stall the UI on an SD card. Unmeasured. We have the 50 ms watchdog (`debug.timing`): step 3 is built so the write can move to a worker later if the measurement shows `ui blocked` while a card download runs.
3. **FAT32 has 4 GiB per file.** The card is vfat (`-F 32`). A feed `Content-Length` or `fileSize` above 4 GiB - 1 must be refused before starting, and a stream without length must stop at the limit with a clear message (not a generic write error).
4. **Reserve 500 MB** protects the phone's system partition. For a card it is not needed for system stability; proposal 100 MB.
5. **Burst downloads** (`downloadAll`, auto-download, playlist) need the sum per target volume, not one total.
6. **The player holds the card file open** (also paused), so the user cannot unmount the card (4.323, "external storage in use"). Not step 3, but "close episode" (PLAYER-CLOSE-DESIGN) and the later "SD card not available" message must cover it; see decision Q5.

## 4. Proposal

### 4.1 Location without a schema change
Decision A of 20 Nov was a per-episode `storage_id` + relative path with a schema bump (18) and a `StorageResolver` in the row mapper. Step 2 was built and tested on absolute paths and it works: `pathState` classifies an absolute path from the snapshot and `cards.known`. **Proposal: keep absolute paths in step 3, no schema change, no resolver.**

- The only thing the resolver would add is surviving a *different mount path for the same files* (new card with another volume ID, or another user name). That is "adopt this card": one explicit user action that rewrites the path prefix of that card's downloads in one transaction (and `cards.known`). It belongs to step 6 and needs a confirmation anyway.
- Cost avoided: schema 18, touching ~60 consumers of `downloadPath`, older builds refusing the database, CLI duplicate. The schema number stays free for the chapters.
- Risk of dropping it: backups/sync across devices contain absolute card paths. They stay safe (path of an unknown card = "not on this card", never removed, 377).
- If the review prefers the resolver anyway, it is a refactor that can come before step 6 without changing what step 3 does.

### 4.2 Settings (hidden in step 3, UI in step 6)
- `downloads.location` = `phone` | `music` | `card` (global) and `podcast.<id>.location` (empty = global). Read order: `location`, else the old `inMusic` (`1` = music, `0` = phone). `inMusic` stays untouched (no migration needed, older builds keep working).
- `downloads.cardId`: the card to use (`card:<volume folder>`). Empty = the only known card if exactly one; none otherwise (error "choose a card"). UI in step 6.
- Card base folder: `<card>/Podcasts/<podcast folder>/` (decided 20 Nov, visible for other players; `Podcasts` already exists on cards formatted by the phone).

### 4.3 One function decides the target
`DownloadTarget resolveTarget(episodeId)` in AppCore (not in the GUI): returns `{path, volumeRoot, kind, error}`.
- `phone`: as today. `music`: as today (`musicTarget`, with its fallback message). `card`: card from `downloads.cardId`; `error = CardMissing` if `pathState` is not `CardAvailable` or the card is read-only; else `<card>/Podcasts/<folder>/<FileNames::forEpisode>` with the same collision rule as `defaultTarget` (` (<id>)` suffix, **never** the phone as fallback; Thomas 20 Nov).
- **Card missing:** the download fails at once with the message "SD card not available" (no queueing, no shadow folder). Waiting for the card is step 4.

### 4.4 Free space per target
`DownloadManager::freeBytes(path)` / `fitsInStorage(path, bytes)` use `QStorageInfo` of the nearest **existing** ancestor of the target; for a card path only when `CardAvailable`. Reserve per kind: phone/music 500 MB as today, card 100 MB. `downloadAll` and the auto-download callers sum per volume root. Message text names the place ("Not enough space on the SD card: …").

### 4.5 Write guard in `DownloadManager::start`
Before `mkpath`/open for a card target:
1. `pathState(target) == CardAvailable` (snapshot, no I/O), else `fail("SD card not available")`.
2. `fileSystemType` of the card volume is vfat/fat32: refuse if `episode.fileSize >= 4 GiB`; additionally the data slot stops the download at 4 GiB - 1 byte with "The file is too big for this card (FAT32 allows 4 GB)" and removes the `.part`.
3. `mkpath` only below the card root (`canonicalFilePath` of the root must be a prefix, no `..`).
4. Open of the `.part` is the write test (a read-only remount fails here; error "The card is read-only").
5. `.part` resume only if step 1 holds (same known card); a `.part` from a different card is never continued because the path itself belongs to the other card (volume folder differs).
6. Any write error on a card job (card pulled mid-download): the job fails with "SD card not available"; the `.part` stays for the next try (as today).

### 4.6 `succeed()` replace order
Today `remove(target)` happens before `rename`. For card targets: rename the old file to `<target>.old`, rename the `.part`, delete `.old` only after success (restore on failure). Phone/music keep today's order (same code path, one function; the extra rename is cheap).

### 4.7 Stale `.part` clean-up on the card
`removeStaleParts` stays untouched for phone and music. For the card: not in the GUI thread, only while `CardAvailable`, only in the podcast folders below `<card>/Podcasts/` named like Sailcast's own podcast folders, only files `*.part` older than the limit and not running. Runs in the existing `CardVerifyJob` worker (step 2) or a sibling job, at most once per card appearance. If that makes the step too big it moves to step 4 (it is not needed for correctness).

### 4.8 Other write paths
`Archiver::musicTarget`, `relocate`, `keepEpisode`, `archivePodcast`, `importFolder` use `archiveRoot()`; today `archive.dir` can already point at the card through the folder dialog (nothing prevents it). **Proposal for step 3:** the same write guard (`CardAvailable` before `mkpath`) in those functions when `archiveRoot()` or a target lies on a card; no other behavior change. The separate "Archive folder: Phone / Card" display (decision C) is step 6.

### 4.9 Playlist and cover on the card
They follow the existing global/per-podcast switch ("Playlist and cover for other players"). On the card the intended reader is the phone's own media app (it indexes the card, tested 20 Nov). Proposal: **same behavior, no extra switch.** Open for Thomas (Q2).

## 5. Implementation size and order

One build ("step 3"), changes mostly in:
- `core/downloadmanager.*`: `freeBytes(path)`, `fitsInStorage(path, bytes, reserve)`, write guard, FAT limit, `.old` replace order, error texts.
- `core/archiver.*`: `cardTarget`, guard in the archive write paths.
- `src/appcore.*`: `resolveTarget`, `podcastLocation`, per-volume sums in `downloadAll`/`storageAllows`, messages.
- `cli/main.cpp`: a command to print the resolved target and the card check (so the CLI tests cover it).
- Timing lines for a card download (`debug.timing`: bytes/s and `ui blocked`).
Tests: new section in TEST-PROTOCOL (4.325): download one small and one large episode to the card, pull the card mid-download, FAT limit with a faked size, collision (` (<id>)`), card missing at start, read-only remount, UI stalls during a card download.

## 6. Risks

- GUI-thread writes to the card stall the UI (3.2): measured in the test; fallback = writer thread for card jobs (a follow-up build).
- A path that is on the card for one podcast and on the phone for another: the clean-up logic (`cleanup`, `misplacedEpisodes`, `isInside(... mediaRootFor ...)`) assumes two locations. `misplacedEpisodes` compares `isInside(downloadPath, mediaRootFor(e))` with `podcastInMusic`. A card path is not inside the archive root, so a podcast with location `card` must count as "not in music" there (`podcastInMusic` derived from `location`, `card` = false); otherwise the files of a card podcast with a stale `inMusic=1` would be offered for moving. Step 3 must make that explicit and test it (`cleanup` already skips card paths, 377).
- Android apps may write to `Podcasts/` on the card (3.): the collision rule and "never delete foreign files" stay.
- Case/length: `FileNames::safe(title, 150)` + date + extension stays below the vfat 255 limit; the folder name via `safe(podcastTitle)` is already used on the card by the 375 playlist code.

## 7. Open decisions for Thomas (recommendation first)

- **Q1 schema/resolver:** no `storage_id`/resolver now, absolute paths (4.1). Alternative: do decision A as decided on 20 Nov.
- **Q2 playlist + cover on the card:** same as Music, no extra switch (4.9). Alternative: not on the card unless the user switches it on.
- **Q3 reserve on the card:** 100 MB (instead of 500 MB).
- **Q4 card choice:** the only known card automatically; with several cards the choice comes in step 6 (hidden `downloads.cardId` until then).
- **Q5 unmount blocked by the open file:** step 5/6 handles it ("Close episode" before ejecting); nothing in step 3.
- **Q6 `.part` clean-up on the card:** in step 3 only if small, otherwise step 4.
- **Q7 archive on the card:** the write guard in step 3; archive folder choice and display in step 6.

## 8. Review order

1. Thomas answers Q1–Q7 (or accepts the recommendations).
2. Gemini review of this document (prompt below), Claude checks every point against the code.
3. Build ("bauen") only afterwards; delivery number after the video build decision (B2 follows step 3).

### Prompt for Gemini
Review this design for a Qt 5.6 / Sailfish OS app (SFOS 5.2, vfat card with mount options `rw,uid,fmask,utf8,shortname=mixed,flush,errors=remount-ro`, mount point `/run/media/defaultuser/<volume id>` that disappears when unmounted, sandboxed with the RemovableMedia permission). Answer concretely:
1. Is dropping the per-episode `storage_id` + resolver (4.1) safe given step 2 already classifies absolute paths against known UUIDs? What breaks later (adopting a new card, backup/restore, other user name)?
2. Is "mkpath only when `CardAvailable` from a snapshot, no file I/O" race-free enough? What if the card is pulled between the check and the write? Is the `.part` open an adequate write test with `errors=remount-ro`?
3. Writing a download in the GUI thread to vfat with `flush`: realistic UI stalls on SD cards? Is it better to start with a writer thread for card jobs now?
4. FAT32 4 GiB: how to detect the file system type reliably in Qt 5.6 (`QStorageInfo::fileSystemType`), and what to do for exFAT/ext4 cards?
5. The `.old` rename order for replacing a file on vfat (case-insensitive, no atomic rename-over): any pitfall?
6. `QStorageInfo::bytesAvailable` on vfat: reliable? On an unmounted path it falls back to the parent: how to avoid wrong numbers?
7. What did I miss (several cards, card removed mid-download, path length, Android apps writing to `Podcasts/`, media indexer reacting to `.part` files)?

## 9. Decisions (Thomas, 21 Nov): Q1-Q7 as recommended
No `storage_id`/resolver/schema bump (decision A of 20 Nov replaced for now; adopting a card = prefix rewrite in step 6); playlist and cover on the card as for Music, no extra switch; card reserve 100 MB; the only known card automatically, hidden `downloads.cardId` for several; unmount-blocked handled in steps 5/6; stale `.part` on the card in step 3 only if small, else step 4; write guard for archive paths in step 3, display in step 6. Next: Gemini review of sections 1-7, then "bauen".

## 10. Gemini review (21 Nov) and Claude's check against the code

Overall: design is buildable; Q1 (no resolver) confirmed. Changes for the build:

1. **Shadow-folder race (accepted, real).** The snapshot is refreshed by a directory watcher with a 1500 ms settle timer and a scan in a worker (core/removablemedia.cpp:202-204, 250-262), so `CardAvailable` can be up to ~1.5 s + scan time old. A `mkpath` of `<card>/Podcasts/<x>` in that window would create the mount-point folder on the tmpfs. Fix, stronger than Gemini's check alone: **never `mkpath` on a card path; create the folders with `QDir::mkdir` one component at a time starting below the volume root.** `mkdir` fails with ENOENT when the volume root folder is gone (device test 20 Nov: the folder disappears on unmount), so no shadow folder can arise even inside the window. Additionally, right before the first `mkdir`: `QDir::cleanPath(QStorageInfo(volumeRoot).rootPath()) == volumeRoot` (reads `/proc/self/mountinfo`, no card I/O; the scan already uses the same test, line 260). The `.part` is opened only after the folder check.
2. **Free space on the card (partly accepted).** Gemini suggests the cached snapshot `Card::bytesFree`. Checked: it is only refreshed by a scan (start, app activation, mount change), never while we download, so after our own downloads it overestimates. Decision: **live `QStorageInfo(volumeRoot).bytesAvailable()`, only when `CardAvailable` and the root-path test above holds**; the snapshot value is the fallback and is logged for comparison. Reasoning (Linux vfat, to confirm by the timing log): the kernel counts the free clusters once per mount in the first `statfs` (our scan worker does it), later calls use the cached count, so a call in the GUI thread is cheap. Step 3 logs the duration of this call with `debug.timing`.
3. **`.old` rename (accepted):** remove a leftover `<target>.old` first, then `rename(target, target.old)`, `rename(part, target)`, `remove(.old)`; on failure restore.
4. **GUI-thread writes (agreed):** keep in the GUI thread, measure with `debug.timing` (`ui blocked > 100 ms` while a card download runs); a worker writer is a follow-up build if needed.
5. **FAT detection (accepted):** use `Card::fileSystem` from mountinfo (already in the snapshot) instead of a new `QStorageInfo` call; limit applies for `vfat`/`msdos` (4 GiB - 1 = 4294967295 bytes); the check in the data slot is `file->size() + data.size() > limit` **before** `write` (feed sizes are often 0 or wrong), then abort with the FAT message and delete the `.part`.
6. **Path components in bytes (accepted, small):** `FileNames::safe(title, 150)` counts characters; vfat names are limited to 255 UTF-16 units and the kernel with `iocharset=utf8` takes UTF-8 names up to 255 bytes. 150 characters of umlauts or CJK can exceed that. The card target builder trims the file name so that the UTF-8 length stays below 240 bytes including `.part`, keeping the extension (a test with a long German/Chinese title).
7. **Tracker and `.part` files (open question, device test):** Gemini says the indexer may read a half-downloaded file by its content. Unverified. Test 4.325 checks the Jolla media app during and after a card download (also after a pulled card): no ghost track. If it appears, the `.part` goes into a hidden temporary folder name instead of next to the target (decision then).
8. **No endless retry (checked):** there is no automatic retry of failed downloads in the code (only `downloads.resume` at the next start, step 4); a failure on a pulled card ends the job with "SD card not available" and keeps the `.part` for a later try. Step 4 must make `downloads.resume` skip, not drop, card jobs while the card is missing.
9. **Adopt card in step 6 (noted):** the prefix rewrite also handles another user name (`/run/media/<user>/<id>`), backup/restore on another device; entries of an unknown card are never removed (377).

Section 4.5/4.4/4.6 of this document are amended by points 1, 2, 3, 5 and 6 above.

## 11. Built as 380 (21 Nov), with two agent reviews

As sections 4/9/10, plus from the reviews:
- **M1 (data loss, fixed):** the collision check runs in `DownloadManager::start` (not only when queued) and also against running downloads (`targetInUse`, case-insensitive); `succeed()` never replaces a file on the card that is not the episode's own (then ` (<id>)`). Running downloads with the same target on the phone get the suffix too.
- `makeFolder` decides "card" by the path name alone (`onCardByName`), so the CLI (no card class) cannot create a shadow folder either; every new download folder goes through it.
- `succeed()` checks `flush()` before the rename (a full/pulled card cannot leave a cut file marked complete).
- Byte counter per job (`fileBytes`) for the FAT check and the timing; the write clock no longer misses the flush.
- Card target: checks (card there, FAT, room) before any folder is created; TIMING line once.
- `download()` now has `startDownload()` returning bool: "N downloads started"/"interrupted downloads continue" count only started ones; playlist mark cleared on an early stop; resume list and playlist catch-up keep card jobs when the card is missing; the failed handler keeps the resume entry on "card not available" (archive on the card, first scan still running at start).
- Delete/delete-several with the card out: the entry stays ("Memory card not available – the download stays"); unsubscribe leaves files on a missing card and says how many.
- `downloadCardId` no longer stores the automatic choice (a reformatted card with a new volume id is used at once); the "only known card" fallback ignores USB drives that are plugged in.
- Archive on the card: the room check also counts the phone downloads that will be copied there.
- Messages: card variants for "Cannot save the episode" and "Storage almost full".
**Deferred to step 4 (known in 380):** clean-up of played downloads on the card (auto and "delete played"), empty card folders, card `.part` clean-up, auto-download waiting for the card. **Noted:** more GUI-thread reads of card files after a card download (FolderExtras `exists`, size totals, `fileBytes` in the list) - measured with `debug.timing` in 4.325. CLI command from section 5 not built (the CLI has no location logic).
