# Automated tests (Qt Test)

Not part of the app: `harbour-sailcast.pro` does not mention this folder, the RPM spec builds only that
file. Nothing here is installed or packaged.

## Build and run

Needs Qt with the modules `testlib`, `gui`, `qml`, `network`, `sql` (built and run so far with desktop Qt 5.15:
`qt5-base`, `qt5-declarative`; not tried with the Qt 5.6 of the Sailfish SDK). No Silica, no Sailfish Secrets, no device, no memory card.

```
cd tests
qmake-qt5          # or: qmake
make -j4
make check         # both test programs; or: ./archivetest/tst_archivetest, ./datatest/tst_datatest
```

Build out of the source tree if you like (`mkdir ../build-tests && cd ../build-tests && qmake-qt5 ../tests/tests.pro`).
Without a display: `QT_QPA_PLATFORM=offscreen` (the tests need no window; `gui` is only linked).

Run a single test: `./archivetest/tst_archivetest movePlans_rigoletto`; the list: `-functions`.
The same for `./datatest/tst_datatest`.

## `archivetest` – "nothing in the archive is deleted or moved"

`tst_archivetest.cpp` (builds 416 / 416b, device tests 4.374 / 4.375; the list: `-functions`):

| Area | What is checked |
|---|---|
| `AppCore::isKept` | archive folder = Music folder; separate; archive folder changed (old roots, back, default); memory card: `cardKept`, `kept.byHand` + old root (episode 12875), leftover `archiveFile` (must not be kept), archive folder on the card; documentation test of the very wide old roots |
| `AppCore::movePlans` | target music / phone / card; kept files never move (for every target, many kinds of "kept"); the whole case "Rigoletto" through the app (`keepEpisode` into the archive folder on the card, change of the archive folder, plan) and its control; a download left in the archive folder (phone, card); foreign folders (phone, card) |
| `Archiver` | `musicFolderName` / `folderNameFor` / `cardFolderName(For)`: stable name, saved at first use, foreign folder → "(Sailcast)", folder deleted later, name stays, card name never follows the archive folder, `ensureFolderName`, CLI without Music root |
| `DownloadManager::cleanup` | plain downloads are deleted (control), kept ones never (phone, archive, old roots, Videos, card), card files never deleted in the GUI thread, card missing, archived podcast, `CleanupItem::Kept`, `AppCore::cleanupDownloads(0)`, automatic clean-up by days |

### How it works (no change to the app)

- **Phone**: every test gets a fresh temporary folder as `HOME` and `XDG_*` (the test fails at once if a path
  would lie outside of it). `AppCore` is created as in the app (database, `Archiver`, `DownloadManager`,
  `RemovableMedia`), without `harbour-sailcast.cpp`.
- **Memory card**: a folder `<tmp>/run/media/tester/SDCARD` plus an entry that the test puts into
  `RemovableMedia` (`m_roots`, `m_cards`, `m_firstScan`: what the scan would have found). The event loop never
  runs, so the real scan that `AppCore` starts cannot overwrite it.
- **Private members**: the headers are included with `#define private public` (only in the test file).
- **Real paths of the app** are used where possible: `setArchiveDirectory` (remembers the old roots),
  `keepEpisode`, `markCardKept`, `setKeptByHand`, `cleanupDownloads`.

### Tests that document the current behaviour

`isKept_oldRootsDocumentation` and `cleanup_leftoverArchiveFileProtects` describe the "safe direction" of
TODO "Offen aus 416b" (a leftover `archiveFile` under a wide old root protects a download). If that is changed
on purpose, these two are the ones to change.

### Mutation check

The tests were run against copies of the code with one protection removed at a time (416b card branch,
saving of the Music name, `isKept` check in `movePlans`, kept check in `cleanup`, …); each of these makes at
least one test fail.

## `datatest` – the data side of points that were only checked on the device

`datatest/tst_datatest.cpp`; same set-up as `archivetest` (temporary `HOME`, `AppCore` as in the app, the
memory card is a folder plus an entry injected into `RemovableMedia`, `#define private public` only in the
test file). The event loop only runs where a test waits for a signal; nothing uses the network.

| Test protocol line | What is checked | Tests |
|---|---|---|
| I2, I3 (migration) | database of schema 17 → opened → copy `<db>.before-v17` exists, is schema 17 and equals the old file cell by cell; version 18; every old cell of every table unchanged; the copy is made once and not overwritten by later data; none for a fresh database; a database of a newer schema is refused and not changed | `migration_*` |
| I3, I6, I9, I10 (show-notes scan) | through `AppCore`'s own `NotesScan` on the migrated database: chapters from the notes (counts, titles, times); chapters of the feed unchanged; an episode with a `podcast:chapters` file not looked at; the log line `[NotesScan] done: N episodes looked at, M with chapters`; a second run and the run after a restart look at nothing; chapters of a feed update that arrived between reading and storing are not overwritten (guard in `applyNotesChapters`); marking as played / unplayed keeps the chapters (also with unknown length); `confirmedLength` removes chapters behind the real length | `notesScan_*` |
| U3 (restore) | `restoreBackup` / `importDatabase` while an episode is "current": episode not in the backup → current episode (also the one of the `Archiver`) and playlist cache cleared; episode in the backup stays; `kept.byHand` / `cards.kept` caches and settings are those of the restored data, files of kept episodes untouched; queue and listening state are the restored ones; the undo copy brings the later state back; a backup of a newer schema → "The previous data is back"; refused while a download is queued | `restore_*` |
| U10 (interrupted downloads) | `downloads.resume` written by `startDownload`; after a clean exit and after a "kill" (database files copied while the first `AppCore` is alive) the new `AppCore` keeps the list and `resumeDownloads()` queues every entry again, with the message; a refused start (card missing, no room) keeps the entry; a cancelled download is forgotten | `resume_*` |
| L3 (gPodder) | a `database.minidb` made by the test (current columns, and an older one without the later columns): numbers of the message (podcasts added, episodes, played, in progress), podcasts, listening state, chapters, empty guid, orphan episode, merge into a known episode; a second import adds nothing; a foreign or missing file → "Import failed"; the file is not changed | `gpodder_*` |
| Q10–Q12 | `misplacedDownloads` / `movePlans`: location card with downloads on the phone → count N, not blocked; card out → count N, `blocked = "cardMissing"`, no items, `startMove` refuses; after a real move (`DownloadMover`) the entry is gone and the files are at the target; kept ones and the episode in the player are not counted | `misplaced_*` |
| 4.412 (restore of another phone) | detection with and without id, path rewriting, rollback, relink over a restart, kept marks (also in the player, downloaded again), archive folder reset, passwords of other feeds and accounts | `foreign_*`, `samePhone_*`, `noId_*`, `relink_*`, `rekeep_*`, `archiveReset_*` |
| S1 | a podcast whose folder changed during another podcast's move gets its playlist after the move (order of work: `m_foldersAfterMove`, folder timer, steps); the moved podcast gets its playlist in the new folder and the old folder goes | `folders_*` |

### Tests of two findings (fixed in 417)

`gpodder_olderWithoutPositionTime_mergedPosition` (`core/gpodderimport.cpp`: a merged episode of a file without
`current_position_updated` was counted as "in progress" but its position not stored) and
`restore_foreignBackupWithSameIds_currentEpisode` (`src/appcore.cpp` `importDatabase`: the current episode was only
cleared when its id did not exist in the imported database). Both had a `QEXPECT_FAIL` until build 416b; since 417
they are plain tests.

### Limits (what cannot be tested here)

- **Schema 17 fixture**: there is no database of the released 1.6 at hand and the schema statements are private
  to `database.cpp`. The fixture is made with the app's code and taken back to schema 17 exactly as schema 18 is
  defined (two columns dropped, `user_version = 17`). It proves the migration step and the copy, not that the bytes
  of a real 1.6 file (page size, free pages, WAL state) migrate the same.
- **gPodder file**: written from the column names the importer reads; a real gPodder file may differ in column
  types or extra columns. The file picker (second half of L3) is QML.
- **QML**: the line "N downloads are not at the chosen place" (`PodcastSettingsPage.qml`: visible with count or
  blocked, tappable only with unblocked count), "while the move runs: no line", the player controller (`PlayerController.qml`),
  the page after a restore. Tested is what `AppCore` hands to them.
- **Memory card**: a start of a download *on* a card cannot succeed in a test (`DownloadManager::freeBytesAt`
  needs a real mount point). Not tested: fsync times, timing lines (`TIMING folders`), and the cover `folder.jpg`
  of S1 (fetched over the network and scaled in a worker).
- **Wi-Fi only on mobile data** (U10): `AppCore::onWifi()` is always true with Qt 5.15; the bearer API exists only in
  the Qt 5.6 of the device.
- **Real kill**: a "kill" is simulated by copying the database files while the first `AppCore` is alive; the
  process is not killed.
- **During a running move** (Q11, "no line while the move runs"): a move of a few files is over before a test can
  look; only the states before and after are checked.
- `database.cpp` switches a file to WAL before it looks at its version, so a refused newer database differs in two
  header bytes (content and version are unchanged; the test compares those).

**Backup and restore (472):** `restored(path)` and `backedUp()` wait for the worker (`finishCopies()`). `FakeCloud` is a small
WebDAV server in the test: half uploads, no answer, slow transfer. `copy_whileTheAppWrites` copies while another thread writes and
checkpoints; `restore_interrupted` closes the app before and right after the swap, also with "before the last restore" as the source.

**Packed backups (473):** `pack_*` (order of the steps, interrupted, other phones, journals), `merge_waitsAndKeepsTheLastCopy`, `cloud_*`
(`FakeCloud::wrongSize`: the server lists another size than sent, the large copy must stay). `archivetest` `cardPart_*`: canceled downloads and
old `.part` files on a card; the worker that lists a real card is not covered (it needs a mount point).

**Transcripts: search, loading, quotes (474):** `transcripttest` covers the folding, the index files and the searcher (a new search ends the
one before). `datatest` `transcripts_*`: `SmallServer` answers what the test wants, `FetchWorld` plays Wi-Fi, running update and free
space; the tests set the marks of time (`transcripts.since`, `at` in `transcript_marks`) back instead of waiting. The export with quotes is
read back in and has to give the same as without.

### Mutation check (datatest)

The tests were run against a copy of the code with one protection removed at a time; each of these makes at
least one test fail: no copy before the migration; no guard for feed chapters in the scan; `notes_checked` not
respected; current episode not cleared at a restore; kept caches not cleared at a restore; refused start not kept
in the resume list; "finished by position" rule of the gPodder import; `blocked` "cardMissing" of the move plan;
folder work put off during a move not started again after it; "The previous data is back" at a failed restore.

## `transcripttest` – transcripts (467)

Offers in the feed, the parser for all formats, the folder with the files and its manifest; hostile input of 5 MB must stay
fast. The files in `testdata/transcripts` (downloaded transcripts of real podcasts, not in the repository) are optional:
without them the two tests that need them are skipped.

## `tagtest` – audio files and folders (477)

Title, track, length, cover and chapters from small files of each format (`data/`, made by `make_data.sh` with ffmpeg),
the order of a folder (m3u, track numbers, names) and its picture. Damaged files must not crash the reader: each sample is
cut off and changed at random places, 150 times by default; `TAGTEST_ROUNDS=4000 ./tst_tagtest` does more, best in a build
with `-fsanitize=address,undefined`.
