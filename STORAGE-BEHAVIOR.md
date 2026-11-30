# Downloads and the SD card – exact behavior (for the 1.6 forum post and as test basis)

Status: draft of 22 Nov 2026, target behavior from `SD-STEP3-DESIGN.md` and `SD-STEP4-DESIGN.md`. **Every line must be checked against the finished build before it goes into the forum post** (mark each line "verified in build N"). Thomas wants this written down because a forum user lost a download archive in another app after exactly these situations (card lost, location switched, folders touched from outside).

## Principles

1. Sailcast never moves, overwrites or deletes anything because the storage location changed.
2. Sailcast never switches from the card to the phone (or back) by itself.
3. Without the card there are no downloads to the card: the player streams (if allowed) or says clearly why not.
4. When the same card is back, everything continues as before; no entry is lost while the card is away.
5. Doubt (card not ready, unknown or other card, read-only) means: nothing is removed.
6. The database is never reset unless you choose it.

## Situations

| Situation | What Sailcast does | What it does **not** do |
|---|---|---|
| Download to the card, card there | Writes to `<card>/<card folder>/<podcast>/<file>` (card folder: `Podcasts` or your own path of up to four folders, Settings > Downloads > "Folder on the memory card"), 100 MB reserve, FAT32 4 GB per file checked | – |
| Start a download, card missing | Message "memory card not available", no download | No queue, no phone fallback, no folder on a missing mount point |
| "Download all", card missing | One message, nothing started | – |
| Auto-download, card missing | Skipped, one log line; done once when the card is back (only what was due anyway) | No burst of everything missed |
| Card pulled during a download | Download fails with a message, partial file handled | Entries of finished downloads stay |
| App starts without the card | Entries stay; episodes show "card missing" | No clean-up, no removal of entries |
| Card mounts late after boot | Treated as "not ready", not as "gone" | Nothing cleared |
| Play an episode from the card, card there | Plays the file | – |
| Play it, card missing | Streams if online and allowed (mobile-data setting respected); otherwise a clear message | Position, played flag and download entry unchanged |
| File disappears while playing | Same as above, no restart needed | – |
| Playlist advances, next item on the missing card | Skipped, stays in the list; one message if nothing is playable | No loop over the list |
| Same card back | Continues as before | No question |
| Different or new card | Downloads to the card pause until you decide (phone and Music-folder downloads go on). Question: use the new card from now on (old entries stay with the old card) or remove the old card from Sailcast (entries set back to "not downloaded", files untouched) | The card chosen is fixed (`downloads.cardId`), a different one is never used without asking; rebuilding the archive by downloading everything again comes after 1.6 |
| Change of the storage location (podcast or default) | Question; existing files stay where they are | No moving, no deleting, no database reset |
| Target folder already used | Question: merge (existing files kept, same names never overwritten) or cancel | No overwriting |
| Files removed from outside (file manager, script) on a verified card | 1-5 files (and at most half of the podcast): entries adjusted, one log line. More, or the podcast folder is gone: message "Rescan / Remove entries", entries stay until you choose | No silent loss of a whole podcast's entries |
| Notice of missing files | A banner when a notice is new or has more missing files ("Open" goes to the Downloads page); the notice itself stays on the Downloads page and in the podcast settings | No automatic action |
| Folder or file renamed from outside | "Rescan" matches by file name (case and Unicode forms ignored; only when exactly one file has that name) | No guessing by size or duration |
| Files copied in by hand, before the first download | "Rescan folder" links files named like Sailcast names them (`<date> <title>.<ext>`, the date is the publishing date in UTC; with `(<episode number>)` before the extension when two episodes share a name) to the matching episodes, also for a podcast without downloads: in the Music folder / the phone folder, and on the memory card in the podcast's own folder (the card folder, then the earlier card folders; a name in the card folder wins). Case and Unicode form of the name are ignored, the file must not be empty, and exactly one file may have the name. Two episodes without a download with the same name (same title on one day): a file with the plain name is not linked to either, only the one with the episode number | Nothing is deleted, moved or overwritten; a file still being copied is linked as it is
| Played downloads | Automatic clean-up is **off on the card** (on the phone as set). "Delete played" asks with the numbers split by location | No automatic deleting of the card archive |
| Podcast listened to without subscribing (30 days) | Removed with its phone downloads; a podcast with downloads on the card stays | No files on the card are deleted |
| Unsubscribe a podcast with downloads on the card | The files on the card are removed (worker, unlink only; the empty podcast folder goes, a folder with foreign files stays); card not there: the files stay on the card | Never a file outside `<card>/Podcasts/<podcast>` |
| Card read-only | Download refused with a message | Nothing removed |
| Not enough room | Message with the numbers, whole "Download all" checked before it starts | – |
| Change the card folder | Only while the card is inserted, no download or move runs; names allowed on FAT/exFAT, not the card itself, not the archive/videos folder, not only upper/lower case. Downloads in the old folder keep working; "Move downloads" offers to move them into the new folder: on the same card they are only renamed (seconds, no copy; the file is synced on the card before the database changes, a refused or failed step is renamed back), from the phone or another card they are copied and checked first; the episode in the player stays and is named in the dialog; emptied old folders are removed (only when empty). The change applies to all podcasts (also shown in each card podcast's settings). | – |
| Card folder renamed on a PC | The files are "missing" (notice); enter the new name in the setting, then "Rescan folder" (looks in the card folder first, then in the earlier card folders; a name in the current folder wins). "Where are my podcasts?" and the podcast settings list what is left in an earlier folder; a podcast can have files in two folders after a stopped move. | – |
| Videos in "Move downloads" | Videos are not moved to or from the memory card in 1.6 (the dialog and the podcast settings count them as staying where they are); between the phone and the Videos folder they move as before | Nothing is moved or removed on the card |
| Backup location on the card | Planned for 1.7 | – |

## Notes for the post

- Phone and Music folders keep the 1.5.1 behavior: a file missing while the folder exists adjusts the entry silently (log line).
- Cards: FAT32 has 4 GB per file; exFAT is better for big archives.
- Folder names, `.m3u8` and `folder.jpg` are written so other players and old computers can use the files.

## Verification status (29 Nov 2026, Claude – from the test protocol; not every result row was read, so "open" means "no result found")

**Covered by a device test (named in `TEST-PROTOCOL.md`):**
- Download to the card, card pulled, late mount, card not there at the start: 4.325 (380), 4.333 (388), 4.334 (389), 4.335 (390). "Download all" without the card: 4.329 (384).
- Play without the card (Wi-Fi and mobile data), the playlist skips what is not playable, "Close episode", the banner "Stream (N MB)": 4.335 and 4.336 (390, 390b).
- "Rescan folder" by name, earlier card folders, change of the card folder, move on the same card (rename): 4.335, 4.356 (401b), 4.358 (401d; E2, E5a passed).
- Move between locations, the episode in the player stays: 4.354 (400), 4.356, 4.357 (D3 = E7, open).
- Videos are not moved to or from the card: 4.353 (399) and the move tests.

**Open – no result found, or skipped:**
- **Different or new card** (banner, "Use the new card from now on", "Remove the old card"): Test 4.338 points 5–8 were skipped on 25 Nov. The row "Different or new card" above is the design, not a verified fact.
- **Files copied in by hand on the card** (`<date> <title>.mp3` in the podcast folder on the card): Test 4.359 F1–F9 (401e), open.
- Unsubscribe with downloads in several places and the card out (4.338 point 11), "Keep on the memory card" (point 10): result not found.
- Read-only card: tested in 4.322 (376, step 8) and 4.325 (380, step 9); not repeated since.
- "Podcast listened to without subscribing (30 days)": no test row found.

Before the forum post: tick each open row after its test, or write "untested" for it in the post.


## Code review of the card change (29 Nov 2026, instead of Test 4.338 points 5–8)
Thomas has no second card; reviewed `AppCore::decideNewCard`, `findOtherCard`, `onCardsReady`, `DownloadManager::rescanCardEntries`. **Not a device test – the forum post says "untested".**
- **No data loss path:** "Remove the old card from Sailcast" only runs `Database::clearDownload` (state and path in the database); no file is deleted, moved or overwritten.
- **UUID of the new card is known before the dialog:** `onCardsReady` stores every card's UUID the first time it is seen, so the 401e rescan (files of episodes without a download) can look at the new card after "Use this card from now on".
- **Same folder name, other UUID (re-formatted card):** `decideNewCard` takes the new UUID as this card's; the entries stay, `verifyCardEntries` marks the missing files, "Rescan folder" links files with Sailcast names again.
- **Other folder name (forum case: old card copied to a new one):** old entries stay "card not available" and are not re-linked by themselves; the route that should work is "Remove the old card" and then "Rescan folder" per podcast (links by name `<date> <title>`). Not tried – do not promise it in the post.
- **Small things (1.6.1, not a blocker):** `decideNewCard` returns silently when the card was removed meanwhile; an episode in the player or with an active download is not cleared by "Remove the old card" (its entry stays pointing at the old card) and the message does not count it.

## Device test of the card change (29 Nov 2026, 401e, card formatted)
Log 13:16–13:20: card out/in/out, then the formatted card (`card:6B0C-17BB`, other id than `6B00-3349`); `newCardDialog` opened; "Remove the old card from Sailcast": `New memory card: 25 entries of the old card removed` (26 on the card; the 26th was the episode in the player and stays – known small thing, 1.6.1), `Memory card for the downloads is now card:6B0C-17BB`, then a download landed in `PodcastsTest/<podcast>/` on the new card. "Rescan folder" on the empty card: 0 found, no crash, kernel lines empty. **Not tested:** "Use this card from now on", downloads paused before the decision, the forum case (old card copied to a new one).

## Verification status, version build 1.6 (29 Nov 2026)
Test 4.359 (401e) and 4.360 (401g) passed on the device: rescan with hand-copied files (named like Sailcast names them), rescan again, memory card page, podcast settings in three sections, German; "Remove the old card from Sailcast" with a formatted card; **new in 401g:** "Remove entries" for a card that is gone (log: `Former memory cards: 1 of 1 entries removed by the user`), nothing for the chosen card when it is out. **Not tested:** "Use this card from now on" with two real cards, downloads paused before the decision, the copied-card case, rescan of files with another spelling (F5), a card of another folder name (F6), hand-copied files in a second podcast with several locations (F7–F9), 4.357 D1/D2/D5 (accepted). See the sections above for the code review of the card change.
