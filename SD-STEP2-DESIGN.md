# SD card, step 2 – design for review (Thomas + Claude, 20 Nov 2026)

Status: **design only, nothing built.** Purpose: an architecture review (Gemini, then two
Claude agents on the code) before step 2 is built as delivery 378 (or later). Everything
in this file is meant to be pasted into the review prompt as it is (English, no secrets).

## 1. Context in five lines

- Sailcast is a podcast app for Sailfish OS (C++/Qt 5.6 core + QML/Silica, sandboxed by Sailjail).
- Downloads live on the phone, in `~/Music/Podcasts/<podcast>`, or in an archive folder.
  `episodes.download_path` is an absolute path; ~60 places read it.
- Step 1 (build 376, done, device-tested): `RemovableMedia` detects cards (`/run/media/<user>/<volume-id>`),
  reads fs type/free space/UUID/read-only, has a write test, watches `/run/media` and
  tells the GUI via a snapshot. Nothing is stored on a card yet.
- Today the question "is this download path on a card that is out?" is answered by
  `DownloadManager::storageMissing(path)`: a path-depth heuristic plus `QStorageInfo`,
  called from the GUI thread (QML bindings, `AppCore::episode()`), from `reconcile`
  and from the start-up clean-up.
- Rule since 374: a download whose file is gone is removed from the database, **except**
  when its path lies on a removable volume that is not there (then it stays).

## 2. What step 2 has to do

1. Replace `storageMissing` by one **availability query** answered from the cached
   `RemovableMedia` snapshot: `Available | Missing | Unknown`.
2. Never do file-system I/O on the card in the GUI thread (a dying card blocks `stat`).
3. **Never remove entries automatically** unless the card is positively identified
   (`Mounted` and identity matches). `NotMounted`, `NotReady`, `Unverified`, `OtherCard`
   all mean "keep, show as waiting".
4. Start-up: the clean-up/reconcile in the constructor must not judge card entries before the
   first scan has finished (scan runs in a worker thread, takes seconds).
5. Mount events are debounced (1.5 s settle timer exists); a late mount reconciles card
   entries once, never deletes.
6. Card identity: folder name = volume ID (device-verified: `6B00-3349`, not the label);
   UUID from `/dev/disk/by-uuid` as second value; marker file `.sailcast-volume` (UUID inside)
   written **only when Sailcast first uses the card as a target** (step 3), read here.
   A reformatted card has a new volume ID = a new path = "other card" for old entries.
7. Small visible effect: entries on an absent card are shown as "on card (not inserted)"
   instead of silently not counted; nothing else changes for the user.

## 3. Proposed shape

```
RemovableMedia (GUI-side object, owns worker pools)
  snapshot()                       -> QList<Card>            (copy, thread-safe)
  availability(path)  [NEW]        -> Available|Missing|Unknown   (no I/O: matches the
                                       path's volume folder against the snapshot)
  cardIdFor(path)     [NEW]        -> "card:<volume-id>" or ""    (pure string work)
  changed(added, removed) [NEW]    -> IDs, so that listeners reconcile only those cards

AppCore / DownloadManager
  storageMissing(path)  ->  removed; callers use availability()
  reconcile(podcastId)  ->  card entries: only when availability()==Available
                            and the card state is Mounted-and-identified
  start-up clean-up     ->  skips card entries until RemovableMedia reports "first scan done"
  episode()             ->  new field storageState: ok | missing | cardAbsent
```

Decision table for one download entry whose file does not exist:

| path is on…                         | card state              | action                      |
|-------------------------------------|-------------------------|-----------------------------|
| phone / Music / archive (not card)  | –                       | remove entry (374 rule)     |
| card:X                              | Mounted, identity ok    | remove entry (file is gone) |
| card:X                              | Mounted, other UUID     | keep (maybe another card)   |
| card:X                              | Mounted but read-only   | keep (stat may fail with EIO) |
| card:X                              | NotMounted/NotReady     | keep, "card absent"         |
| card:X                              | scan not finished       | keep, ask again later       |

## 4. Open questions for the reviewer

1. Is a snapshot-based `availability(path)` (no I/O) safe enough, or can a stale snapshot make us
   delete entries? (We only delete when the snapshot says `Mounted` + identity ok **and** the
   file is missing; the snapshot may be up to ~1.5 s old.)
2. A card that is mounted but whose file system errored (`errors=remount-ro` → read-only):
   treat as Available for reading, not writable. Right?
3. Identity: volume ID + UUID is enough for vfat/exFAT; for ext4 the volume folder is the UUID
   itself. Is the marker file worth the risk of writing to a foreign card, or should identity
   be "ID + UUID" only and the marker be dropped?
4. First-scan barrier: a flag in `RemovableMedia` versus a queued "cards ready" signal –
   which survives a restart of the scan best?
5. Could the unknown state (scan not finished) ever last forever (watcher missed an event)?
   We re-scan after a watcher event (1.5 s settle) and when the Downloads page opens; there is no
   periodic timer – enough?
6. Threading: all state behind one `QMutex` in a `Shared` struct, results posted to the GUI
   thread by queued signal. Any lifetime trap with `QRunnable`s that outlive the object?
7. Is it right to keep `Unverified`/`OtherCard` entries forever, or should the app offer
   "forget this card" later (step 6)? Anything we must prepare in the schema now?

## 5. Not in step 2

Writing to the card (3), "waits for card" for downloads/playlist (4), playback without card (5),
UI and location choice (6), moving downloads (7), schema bump (18) – decided in `TODO.md`.

## 6. Review result (Gemini, 20 Nov 2026; checked against the code by Claude)

| # | Finding | Verdict | What changes |
|---|---------|---------|--------------|
| 1 | A snapshot up to 1.5 s old can let `reconcile` delete entries when the card is pulled (TOCTOU) | **Adopted** | Before an entry of a card is removed, a live `RemovableMedia::state(id, uuid)` check right after `exists()==false`, in the worker thread. Card entries are left out of the GUI-thread `reconcile`; a background verify job collects the missing ones and posts them to the GUI thread, which removes them. (Gemini assumed `reconcile` already runs in a worker: it does not, it runs in the GUI thread from bindings.) |
| 2 | Read-only card: Available for reading, never auto-remove entries (EIO instead of ENOENT) | **Adopted** | Row added to the table. |
| 3 | Drop the marker file `.sailcast-volume`; identity = mount folder + fs UUID, read-only | **Adopted for the marker, rejected for the reason** | Nothing is written to a card unasked. The reason given ("the folder is the volume ID only without a label; with a label udisks2 mounts under the label") is **wrong for Sailfish OS 5.2**: device test 20 Nov, label `SDCARD`, mount folder `6B00-3349`. Identity stays `card:<volume folder>` + UUID from `/dev/disk/by-uuid`. A card copied to a new card (new ID) is offered "take over" by matching the known files (size against the database), no marker needed. |
| 4 | First-scan barrier: monotone flag `firstScanDone` **and** signal `firstScanFinished()`; guard so that every exit sets it | **Adopted** | `m_firstScan` becomes a public accessor plus a signal. A scan that never returns (card hangs in the kernel) leaves the state `Unknown` = keep entries, the safe side. |
| 5 | A 60 s timer would wake the phone in the background | **Moot** | There is no periodic timer (the design text said so by mistake, corrected above). Instead: re-scan when the app becomes active, plus after watcher events and on page open. |
| 6 | Lifetime trap with `QRunnable` after destruction; use `QSharedPointer<Shared>`, post only if target alive, do not block in the destructor | **Already done in 376** | `Shared` is held by `QSharedPointer`, target is cleared under the mutex, posts are queued, `waitForDone(2000)` is bounded and the pool is left behind on a timeout. Gemini's `QPointer` advice would be weaker (not thread-safe). No change. |
| 7 | Keep `Unverified`/`OtherCard` entries for ever, "forget card" in step 6, no schema change in step 2, `cardIdFor` deterministic | **Adopted** | Nothing to add now. |
| + | `episode()` (GUI thread) must not call `exists()` on a card path | **Adopted** | For a card path `episode()` combines the entry with `availability()` (Available: ok, else cardAbsent); a really missing file is found only by the background verify. Phone and Music paths keep the cheap `exists()` check (374). |
