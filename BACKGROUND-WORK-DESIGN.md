# Unsubscribe, delete and first update of very large feeds without blocking the GUI (design for review, Thomas + Claude, 23 Nov 2026)

Status: proposal, nothing built. For 1.6 (Thomas 22 Nov). Code read: `core/database.cpp` (`open`, `removePodcast`, `markOlderPlayedLocal`, schema), `src/appcore.cpp` (unsubscribe ~2021, provisional clean-up ~1961, first update ~640, subscribe with "keep newest" ~1382), `core/syncengine.cpp` 306.

## 1. Facts

- **One database connection** (`QSQLITE`, WAL, `synchronous=NORMAL`, `foreign_keys=ON`), opened in the GUI thread (`Database::open`). Nothing else in the app uses the database from another thread. A Qt SQL connection may only be used in the thread that created it: a worker needs a **second connection** of its own.
- **`removePodcast`** is a single `DELETE FROM podcasts WHERE id = ?`. `ON DELETE CASCADE` removes the podcast's episodes (`podcast_id`) and, for each episode, rows in four child tables (`episode_id`, schema lines 90, 157, 182, 241). No triggers and no full-text tables (searched). A podcast with ~2500 episodes took 650-900 ms (builds 386/387, `TIMING ui blocked`).
- **`markOlderPlayedLocal`** is one `UPDATE` over the episodes of a podcast that are not among the newest N (called at the first update, ~640, and at subscribe with "keep newest", ~1382); similar time for ~2500 rows.
- Other callers of `removePodcast`: the clean-up of podcasts listened to without subscribing (~1961, GUI) and the sync engine (`syncengine.cpp` 306, a podcast removed on the server).
- Time is spent in the database, not in the models (reload sums 100-300 ms per 2 s window).
- *(Not checked)* Qt's default busy timeout for SQLite (believed 5 s): a second writer waits that long.

## 2. Options

**A. Worker thread with its own connection.**
Moves the work off the GUI thread completely. Costs: a second `QSqlDatabase` connection per job (open, pragmas, close), **write lock conflicts**: WAL allows one writer at a time, and the GUI writes all the time (position every few seconds, played flags, settings). While the worker's transaction runs, a GUI write waits (up to the busy timeout) and blocks the GUI again, unless the worker commits in small pieces anyway. Then the model refresh after the job, a second code path for errors, and testing on the device.

**B. Small pieces in the GUI thread (time slices).**
The same work, cut into slices of about 8 ms (a few dozen episodes per `DELETE ... LIMIT`), one slice per event-loop turn with a short pause so frames are painted. No second connection, no lock conflicts, no thread rules. The GUI is never blocked longer than one slice; a bit of unevenness remains while it runs (about a second), not a freeze.

**C. Both:** slices as the unit of work (needed in A as well, for the lock), later moved to a worker only if B turns out not to be smooth enough on the device.

## 3. Proposal: B first (slices), measured, A only if needed

**Unsubscribe / delete podcast**
1. At once (one statement): hide the podcast. Kept in memory (`m_removing` set of ids, also written to the setting `removing.pending` so it survives a kill), filtered where the podcast list, the folders and the episode lists are built. The user sees it gone immediately.
2. Slices: delete the podcast's episodes in pieces (`DELETE FROM episodes WHERE id IN (SELECT id FROM episodes WHERE podcast_id = ? LIMIT n)`, the cascade works per piece), last the podcast row (cheap by then), then `queueSubscription("remove")` for the sync, settings cleanup, `m_updater->setPassword`, card files in the background (`removeCardFilesInBackground`, today called after `removePodcast`), `dataChanged` once.
3. A kill in the middle: at the next start `removing.pending` is read and the deletion is finished (the podcast stays hidden meanwhile). Nothing else is left half done because the podcast row is deleted last.
4. During the job: another unsubscribe/update/download of the same podcast is refused ("being removed") or skipped; the feed updater skips it; a running feed update of that podcast is cancelled first.

**First update / subscribe with "keep newest"**
1. First read the ids of the episodes to mark (one `SELECT`), then `UPDATE ... WHERE id IN (...)` in pieces inside short transactions; the sync queue gets the same changes as today (`markOlderPlayedLocal` does not queue; check that nothing is lost by cutting).
2. The first update's own insert of ~2500 episodes (feed parsing/`INSERT`) is measured separately: today's numbers only cover the mark step. If the insert is slow, it gets the same treatment.
3. `dataChanged` once at the end; the podcast page shows its episodes while the marking runs (marked ones appear as played at the end).

**Measuring first:** a build with `TIMING` lines for each slice (max and total) before the final choice, on Thomas' big feeds (the 2500-episode podcast). Goal: no `ui blocked` above 50 ms during delete and first update.

## 4. Questions for the review

1. Is the slice size by time (about 8 ms) or by count (e.g. 40 episodes) the better rule?
2. Hiding the podcast in memory plus `removing.pending`: any place that reads podcasts or episodes straight from the database and would show it again (sync, search, "New episodes", statistics, "Recently heard", HTML export, folders)?
3. Crash safety: is finishing the deletion at the next start right, or should a half-deleted podcast be left (then it reappears with fewer episodes)?
4. Foreign keys: does piecewise deleting of episodes before the podcast row work with `ON DELETE CASCADE` and `foreign_keys=ON` (it should: children go with each episode)? Anything else that references episodes (playlist `queue`, bookmarks, chapters, listening log)?
5. Does the sync engine (`syncengine.cpp` 306) need the same slicing, or is it rare enough?
6. Is it better to start the worker thread (A) right away so there is no jitter at all?
7. What was forgotten: a second unsubscribe while the first runs, app closed during the job, the card removal of unsubscribe (`prepareCardRemoval` reads the entries **before**), the folder playlist (`m_folderExtras->update`), the undo countdown of the dialog?

## 5. Review result (Gemini, 23 Nov 2026; checked against the code by Claude)

| # | Finding | Verdict | Note |
|---|---|---|---|
| 1 | Foreign-key indexes missing would explain 650-900 ms; one `CREATE INDEX` fixes it | **Checked: not the cause** | All child tables are indexed: `chapters_by_episode`, `bookmarks_episode`, `episode_alternates_episode`, `queue.episode_id` is the primary key, `episodes_by_podcast`. Real cost: each episode has **six indexes** (`by_podcast`, `by_date`, `unplayed`, `by_guid`, `by_url`, `downloaded`), plus its rows and long text columns. No cheap fix; measure per slice. |
| 2 | Sync may re-create the podcast during the deletion; queue the sync removal **before** the first slice | **Adopted** | `queueSubscription("remove")` first (it is only an outbox entry), then the slices. |
| 3 | Central filter (`removing` column, filter in the database layer) instead of an in-memory set | **Not adopted as stated** | `FROM episodes` is queried in 51 places in `database.cpp`, only 11 join `podcasts`; `FROM podcasts` in 23 more. A central filter touches about 70 queries and one forgotten one shows a half-deleted podcast. Instead the action is **modal** (see 6 below): no hiding needed. |
| 4 | Slices by count (e.g. 50 episodes), not by time | **Adopted** | Count (start 40-50, tuned by the timing log); the log shows the time per slice. |
| 5 | WAL checkpoint (default `wal_autocheckpoint` 1000 pages ≈ 4 MB) can stall one slice in the GUI thread | **Plausible, to measure** | No `auto_vacuum` is set (default none), so no vacuum cost. Log the slice times and the WAL size. If a slice stalls: option A (worker, small batches) moves exactly this stall off the GUI thread, because a worker's commit pays the checkpoint, not the GUI. |
| 6 | Worker with small batches instead of GUI slices | **Open, decided by the measurement** | Gemini is right that small batches avoid the long write lock; the cost is the second connection and the model refresh. |
| 7 | Later: statistics and bookmarks vanish with the cascade | **Checked: statistics stay** | `listening_log` has no foreign key (it keeps `podcast_title`), so the statistics survive. Bookmarks and chapters belong to the episode and go with it (the dialog says so). |
| 8 | First update: set `played` at insert time instead of a second `UPDATE` | **Good idea, after the measurement** | Needs `keepNewest` passed into the feed insert path; the insert itself is not measured yet. |
| 9 | Second unsubscribe, player, running download, quit, `SQLITE_FULL` loop, backup | **Adopted as rules** | Queue for a second unsubscribe (or refused: modal); close the loaded episode first (`PLAYER-CLOSE-DESIGN.md` §8 question already exists); cancel running downloads (exists); at quit the current slice is committed, the rest finishes at the next start; `removing.pending` is tried **once per start** (no endless loop); backup/export refuse while a deletion runs. |

## 6. Revised proposal (after the review)

1. **Measurement build first** (small, `TIMING` only): time per slice (count, ms), WAL size before/after, for delete and first update, on the 2500-episode podcast. Decision A or B from the numbers.
2. **Unsubscribe is modal while it runs** (a short "Removing …" state with the busy indicator, GUI stays responsive, no other unsubscribe, no page that shows the podcast; at most about a second): no hiding in memory, no central filter. The feed updater skips ids that are being removed (one place).
3. Order: close the player episode / cancel downloads (as today) → **queue the sync removal** → slices (episodes in pieces, the podcast row last) → settings, password, card files in the background, folder playlist → one `dataChanged`.
4. `removing.pending` (setting) lets the next start finish a deletion after a kill; tried once per start.
5. Statistics stay (no foreign key), bookmarks and chapters go with their episodes.
6. First update: marking in pieces (as in section 3) or at insert time (review 8), chosen after the measurement.
