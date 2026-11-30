# Close the episode in the player ("unload player") – proposal for review

Status: proposal 21 Nov 2026, nothing built. For 1.6. Code read: `qml/PlayerController.qml`
(`episodeId`, `hasEpisode`, `restore()`, `save()`), `qml/harbour-sailcast.qml` (`askUnsubscribe`),
`qml/PlayerBar.qml` (`wanted: player.hasEpisode`).

## 1. Why

- The player always holds an episode once one was played (or restored at start from `player.last`).
  Several actions are therefore refused with "… while an episode of this podcast is loaded in the player"
  (unsubscribe, also checked for delete download / save to Music).
- A loaded file keeps the file open: bad for taking out the SD card, and for a download that is to be
  replaced or moved.
- No way to say "I am done, nothing loaded".

## 2. Proposal

**Action "Close episode"** (name open: "Close episode" / "Clear player"):

1. Pause, save the position and the listening time exactly as on leaving the app (`save("closed")`),
   flush the statistics for the running episode.
2. Release the source (`source = ""`) so the file or stream is closed; no `EndOfMedia`, never counts as played.
3. `episodeId = -1`, `info = {}`, `_needsLoad = false`, follow-up state (`_continueId`, `_followUp`) cleared,
   sleep timer off.
4. Clear the stored `player.last`, so the next start does not restore it.
5. MPRIS: playback state stopped, metadata cleared (lock screen / headset show nothing).
6. The playlist is **not** touched; its first episode simply is not "Now playing" any more. Play on the
   playlist starts it at its stored position as usual.

**Empty state:** the bar is already hidden when `hasEpisode` is false; the cover shows the app. The Podcasts
start page and the playlist page work as after a fresh install with nothing played.

**Where:** (a) **correction 21 Nov: the expanded player has no menu today** (only icons: collapse, play, skip back, speed, bookmark, sleep timer, skip forward, then tabs) – see section 6 for the placement options; "Close episode" in a new ⋮ menu of the expanded player and the landscape panel; (b) as the way out of the refusals: instead of
the message "Cannot unsubscribe while … loaded in the player" a question "The episode in the player will be
closed (position saved). Continue?" with Close and continue / Cancel; the same for delete download and
Save to Music; (c) with the SD plan: when the card is taken out or missing while its episode is loaded, the
pause message ("SD card not available") offers "Close episode".

**Empty state, variant 1 (proposed, Thomas 21 Nov: start with it):** with no episode the bar is gone
(`PlayerBar.wanted: player.hasEpisode && !isHiddenPage`, exists today: this is also the state after a fresh
start with nothing to restore). The way back is any play action: Playlist page (play the first), "Continue
listening", an episode page. Nothing else changes: the cover already shows "Sailcast" with disabled actions
(`CoverPage.qml:71-77`), MPRIS already reports `Stopped` and `canPlay: false` without an episode
(`MprisIntegration.qml:21-30`).

**Not in the first version:** a swipe gesture on the bar; closing automatically after some idle time.

## 3. Questions for the review

1. Order on Sailfish (gstreamer-droid): is `pause()` → position save → `source = ""` safe with a video output
   attached (the known hang when an output is detached during playback)? Should the video output go first,
   or is the page going away (`isCurrent` false) enough?
2. Anything in the player that holds the old episode id after the close (timers, `_restoreSeconds`,
   `_playedBefore`, `videoReloadTimer`, `_verifyTarget`, the MPRIS bridge, the cover page)?
3. Is clearing `player.last` right, or should "closed" keep the position of the episode (it does – the
   position is stored per episode) and only forget which one was last?
4. Closing from the refusal question while a download of that same episode is running – anything else to stop?
5. Is "Close episode" the right word for users; does it suggest the episode is removed from the playlist?
6. What did we forget (sync of position, listening statistics, bookmarks, chapters, sleep timer)?
7. Empty state: variant 1 (bar gone) or variant 2 (see section 4)? Anything that speaks against 1?

## 4. Analysis of variant 2: a slim bar without a loaded episode

Idea: after "Close episode" the bar stays, shows the next playlist episode (title, podcast) and a play
button; tapping it loads and plays it, so the way back is one tap.

What it needs (from the code):

- **Bar content from the playlist, not from the player:** `PlayerBar` reads title, podcast, art, position,
  chapters, sleep timer and bookmarks from `player.*` (6 places) – a second data source ("preview of the
  first playlist episode") and a rule for an empty playlist (then no bar, so variant 1 still exists).
- **Layout:** all pages reserve space with `appWindow.playerBarHeight` (e.g. `PlaylistPage` list bottom
  margin, footer reveal). The bar would appear and disappear with the playlist content instead of with
  the player; every change of the playlist (add, remove, play-next) moves the bar and the page bottoms.
- **Landscape:** `PlayerPanel` takes over there (`wanted` shared), so it needs the same empty/preview state.
- **Cover page, MPRIS, lock screen:** either stay "stopped" (inconsistent with a bar that shows an episode)
  or also show the preview (then `canPlay` true without a loaded source, play = load and start; headset
  button then starts an episode the user closed on purpose).
- **Meaning:** "Close episode" would look the same as "pause and next one is shown" – the point of the
  action (nothing loaded, file closed, unsubscribe and card removal possible) is not visible, and the
  refusals would need the close again because the preview must not hold the episode either.
- **Risk:** the preview must never load the file (card), never mark anything, and must follow the
  playlist while the user edits it: a new class of state with its own bugs.

Verdict (Claude): variant 2 is a feature of its own ("player bar as playlist launcher") rather than part
of closing; it can be added later without changing the close action if users miss the quick way back.

## 5. Review result (Gemini, 21 Nov 2026; checked against the code by Claude)

| # | Finding | Verdict | Note |
|---|---|---|---|
| 1 | `stop()` before `source = ""`, video output away first, guard flag | **Adopted** | The code already does `player.stop(); player.source = ""` where it reloads (PlayerController.qml 734, 946, 1565). Order: pause → `save("closed")` + listening log (both return early without `hasEpisode`, so they must run **before** `episodeId = -1`) → guard flag `_closing` → page/panel closed → `stop()` → `source = ""` → `episodeId = -1`. |
| 2 | Stop all timers, reset internal state, clear cached chapter data | **Adopted** | Timers in the controller: `rateKickTimer`, `videoRateTimer`, `followPlayTimer`, `continueTimer`, `stayAwakeTimer`, `videoReloadTimer`, `watchdog`, `seekSaveTimer`; plus `_restoreSeconds`, `_playedBefore`, `_verifyTarget`, `_pendingSeek`, `_rateApplied`, `_verifyLoad`. A test checks none of them fires after the close. |
| 2b | MPRIS: also empty metadata | **Adopted (check)** | Status and `canPlay` already follow `hasEpisode` (MprisIntegration.qml 21-39); the metadata lines use `hasEpisode` too; verify on the device that the lock screen clears. |
| 3 | Clear `player.last` | **Confirmed** | Position stays per episode in the database. |
| 4 | Running download of the episode / podcast when delete or unsubscribe follows | **To check, not new** | `deleteDownload` already cancels a running download (appcore.cpp ~3601). Verify the unsubscribe path does too; a test row covers it. "Save to Music" with a running download stays as it is. |
| 5 | Word "Close episode"; add "stays in playlist" to the question | **Adopted** | |
| 6 | Close the panel / video page; sync like leaving the app; audio focus | **Adopted** | Panel: close it in the same step. Sync: `save("closed")` goes the way of "app in the background". Audio focus: device test (another audio app plays afterwards). |
| 7 | Variant 1 | **Adopted** | |
| – | *(Claude, not from the review)* The core side knows the episode too: `QML onEpisodeIdChanged → core.setCurrentEpisode` (PlayerController.qml 41), and `m_currentEpisode` drives the refusals in C++ (`podcastInPlayer`, delete, cleanup, move). | **Adopted** | `episodeId = -1` must reach `setCurrentEpisode` (check it accepts -1); then these refusals vanish by themselves and cleanup may handle that episode again. |

### 5b. Second round (Gemini, 21 Nov 05:10; checked by Claude)

| # | Finding | Verdict | Note |
|---|---|---|---|
| a | Bindings in bar/panel while it fades out (`info = {}`): `undefined`, flash of empty title / 00:00 | **Mostly covered, check on the device** | The controller's properties are guarded already (`title: info.title \|\| ""`, `podcastTitle`, `imageUrl`, `podcastId: info.podcastId \|\| 0`; bar and panel read those, not `player.info` directly), so no `undefined` warnings are expected. What stays is cosmetic: the title empties while the bar slides out (250 ms). Test: no visible flash; if there is, the bar keeps its last texts until it is hidden. |
| b | Order "close and continue" → unsubscribe | **Adopted as test** | Both steps are synchronous in QML (close → `onEpisodeIdChanged` → `setCurrentEpisode(-1)` → then `core.unsubscribe`), so the core guard (`appcore.cpp` 1814) is already free. Saving a position for an episode whose podcast is removed right after is what happens with any unsubscribe of a podcast that was heard before. Test row: close, unsubscribe, check log and sync queue for errors. |
| c | `stop()` / `source = ""` may release the file a moment later; SD card removal right after | **Adopted as device test** | `lsof` (or `/proc/<pid>/fd`) on the card right after "Close episode"; if the descriptor lingers, a short delay (or waiting for the media status) before the question "card can be removed" – no promise in the text before that is checked. |
| d | Headset play/pause with an empty player must be a no-op | **Already so, add a test** | `resume()` returns at once without `hasEpisode` (PlayerController.qml 1046), `toggle()` goes through it, `pause()` only touches flags. Test: close, press play on the headset (and Bluetooth): nothing starts, no log error. |

## 6. Where does "Close episode" go? (to challenge – this is the most important point; a forum user asked for it)

Today (`PlayerBar.qml`, `PlayerPanel.qml`, `PlayerTabs.qml`): collapsed bar = cover, title/time, expand arrow, next, play.
Expanded = the same row plus a control row (skip back, speed, bookmark, sleep timer, skip forward) and tabs
(Chapters · Bookmarks · Notes · Up next). Landscape: `PlayerPanel` with the same controls. No menu anywhere in
the player. Every control has a hold-for-name bubble (`HoldNameBubble`).

| Option | Description | For | Against |
|---|---|---|---|
| A (Claude's proposal) | ⋮ button next to the collapse arrow in the expanded bar and in the panel; menu with "Close episode" | not next to frequent controls, room for later entries, discoverable | new element in a tight row; a menu for one entry |
| B | sixth icon in the control row (eject) | one tap, no menu | next to speed/bookmark/sleep: mistaps; row gets narrow; a close without a question |
| C | long press on the title in the bar | no new element | not discoverable; the bar has swipe gestures already |
| D | in the episode page menu / playlist "Now playing" row | where users look at the episode | only when that page is open; not from the player |
| E | additionally everywhere "in the player" refusals appear (question with Close and continue) | solves the stated problem directly | not an entry point by itself |

Questions: (1) Is A the right entry, or is a user who wants to free the card or unsubscribe better served by
E alone (only the refusal) plus a menu entry? (2) Should the action ask before it closes (the position is saved,
so probably not), or only in the refusal path? (3) Landscape: same ⋮ in the panel? (4) Any gesture on Sailfish
(pulley, swipe on the bar down/left) that fits better than a button? (5) What would a user from the forum
expect to find: where, and under what word? (The original wish is quoted in the forum post – to be added.)

## 7. The forum wish itself (Thomas 21 Nov): automatic close at the end

Wording of the forum user: when a podcast ends the player should turn off, and turn on again when a new
podcast is started, as in AntennaPod. This is **not** a manual action but the behaviour at the end of playback.
The manual "Close episode" (sections 2-6) stays useful for the refusals and the card, but the wish is
section 7.

### Today (PlayerController.qml `_finishedInner`)

At the end of an episode: trailer follow-up, "next episode of the podcast" (`player.afterSingle = podcast`),
the next playlist episode (`play`), or - mode `load` - the next one is made ready in the bar (paused, one tap).
**When nothing follows** the last branch runs: `_setInfo(core.episode(finished)); player.stop()` with the
comment "Stays selected (player bar, lock screen) at the beginning". So after the last episode the bar,
the lock screen and MPRIS keep showing the finished episode (the same one is also shown after the sleep timer
"End of episode", because that sets `next = -1`).

### Proposal

- In exactly that last branch (nothing follows, no error): call the same close function as the manual action
  (without the save steps that `_finishedInner` has done: listening log, `markPlayed`). The bar goes, MPRIS
  `Stopped`, `player.last` cleared, the file is closed.
- Not closed: while another episode follows (all branches above), mode `load` with a next episode ready,
  and the error branch "no playlist episode could be started" (the user should see the state).
- **Switch** in Settings → Playback: "Close the player when nothing is left to play". Default: open decision
  (AntennaPod-like = on, but the finished episode that "stays selected" is relied on for a quick replay or
  for reading the notes after the end).
- Starting any episode brings the bar back (as after a fresh start with nothing to restore).

### Implications to check

1. **Sleep timer "End of episode"** closes the player too (nothing follows). Intended? At night yes; the lock
   screen goes dark. Alternative: not closed with the sleep timer.
2. **Reading after the end:** notes, chapters and the episode in the bar are gone; the episode page still opens
   from lists.
3. **Replay:** "play again" of the finished episode was possible from the bar; now from the list (it is played,
   starts at 0).
4. **Video page open at the end:** the output goes with the close (the player has stopped at the end, so no
   detach during playback).
5. **App in the background / locked:** closing releases the MPRIS session and the keep-awake timers; the system
   may end the app sooner (as in AntennaPod's notification going away). Test with the screen locked.
6. **Headset play after the end:** no-op (resume without episode); with the switch off nothing changes.
7. **Existing "after a single episode" setting** (`player.afterSingle`: load / play / podcast): the closing
   branch is the one where all three end without a next episode; text of the setting needs no change.
8. **Sync:** position and played state were written before; the close does not touch them.

### Questions for the review

A. Is "last branch only" the right trigger, or should "single episode finished, mode load, nothing queued"
   close as well? B. Default of the switch? C. Sleep timer case? D. Is a manual "Close episode" still needed
   (refusals, card), or should those use only the automatic close plus a "stop and close" in the refusal
   question? E. Anything in the lock-screen / MPRIS behaviour on Sailfish that argues against closing
   automatically (media key routing to the last player, other apps taking over)?

### 7b. Review of section 7 (Gemini, 21 Nov 05:16; checked by Claude)

| Finding | Verdict | Note |
|---|---|---|
| Automatic close when nothing is left to play, on the same close function | **Confirmed** | Same as the proposal. |
| Mark played, apply "after played", flush statistics and sync **before** the unload | **Already so** | `_finishedInner` does `logListening`, `noteHeard` and `markPlayed` (removes it from the playlist) before the branches; the close only comes after. |
| Automatic close must **not** call `save("closed")` afterwards | **Adopted** | Manual close: `save("closed")` then unload; automatic close: unload only (`save` would see "ended" and could rewrite position/played state). One function with a parameter (`closeEpisode(saveFirst)`). |
| "Continuous playback off", "standalone list" | **Not our terms** | Here: the playlist mode and `player.afterSingle` (load / play / podcast); the trigger stays the last branch (nothing follows, no error). |
| *(Claude)* "After played" cleanup | **Bonus** | `cleanup` and the core skip the episode in the player (`m_currentEpisode`); after the automatic close the finished episode is no longer skipped, so the "delete played downloads" rule can apply to it at once. Check the timing in the test (do not delete a file still being read). |

## 8. Decisions (Thomas 21 Nov 05:21) – ready to build, not built

1. **Automatic close** at the end of playback when nothing follows (last branch of `_finishedInner`, no error), as in section 7; `closeEpisode(saveFirst)` with `saveFirst = false` there.
2. **Switch default: on** (Settings → Playback: "Close the player when nothing is left to play"); the changelog says so.
3. **Sleep timer:** "End of episode" closes too; the time-based timer only pauses (the episode stays loaded).
4. **Manual "Close episode": no new icon in the player.** Triggers: (a) the question in the refusals (unsubscribe, delete download, save to Music): "The episode in the player will be closed (position saved, stays in the playlist). Continue?"; (b) the "SD card not available" message offers "Close episode". An entry in the player stays a later option (section 6).
5. Review points of sections 5, 5b, 7b are part of the build; tests: lock screen cleared, headset play no-op, `lsof` on the card after the close, close + unsubscribe, sleep timer end, locked screen at the end, "delete played" after the automatic close.
Planned with the SD steps (latest with step 5, "playing without the card").
