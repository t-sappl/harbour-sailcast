# Changelog

## 1.8.2 (2026-12-27)

**Select …** several entries to delete, keep, remove or move them in one go, keep a podcast's downloads automatically, and no more freezes while downloading to a slow memory card.

### New

- **Select …:** mark several entries and act on all of them: delete, keep or stop keeping downloads, remove from the playlist or a list, move to another list, and move or delete saved favorites and bookmarks.
- **Keep downloads automatically:** a switch per podcast, for feeds that only offer the latest episodes. Every finished download is then kept.
- **Delete all bookmarks** of one episode or one podcast on the "Saved" page. Favorites stay.
- **Stop keeping** can delete the downloads at the same time.

### Changed

- **"Delete download" and "Delete bookmark"** count down on the entry itself, so several can be deleted one after the other.
- **Shorter menus:** one "Select …" replaces the single entries for several.
- **"Keep download"** acts at once when the file does not have to be moved.
- **"Unsubscribe"** is a red button in the podcast settings. The second "group by podcast" switch in the settings is gone; it is on the "New episodes" page.

### Fixed

- **Memory card:** the app no longer stops responding while episodes are downloaded to a slow card.
- **Two countdowns in a row:** the first action was lost when a second one started within a few seconds.
- **Deleting many downloads** no longer freezes the app and shows its progress.
- **Context menu:** "Download" and other actions close the menu smoothly.

## 1.8.1 (2026-12-25)

A small update for the lists that fill themselves.

### New

- **Length of the episode:** a list that fills itself can have a minimum and a maximum length, for example at most 45 minutes for the commute.
- **From the playlist into the list:** matching episodes that are already in the playlist can be moved into the list when you save. Started and pinned episodes and the one in the player stay where they are.
- **"Stop filling automatically":** a list goes back to being filled by hand and keeps its episodes. Press and hold the list, or open "Manage lists".

### Changed

- **"Matching episodes":** the preview now shows covers and what happens to each episode: added, moved from the playlist, or left where it is. The word that was found is highlighted, and a tap shows the whole title.
- **Version history:** after an update over several versions, the About page shows everything that is new for you, not only the last version.
- **Numbers explained:** when more than 50 episodes match, Sailcast says that only the newest 50 are added and how many older ones are left out.

### Fixed

- **"Fill automatically"** no longer jumps while you change the length or a switch.
- **Discover, "New" in English:** Podnews offers no list at the moment. Sailcast says so and tries again every three days instead of showing an error.
- **Server errors** such as "Gateway Timeout" are shown as a clear message in your language.
- **Marking an audiobook as played** counts "files" instead of "episodes".

## 1.8 (2026-12-25)

The Christmas release: look back at your year in podcasts, listen to your own audiobooks, read along with transcripts, make your own lists, and take everything with you to a new phone or a new memory card.

### New

- **My year in podcasts:** your listening at a glance, as a picture to share or as a web page: the hours you listened, your most listened podcasts, the discovery of the year and your months. Also for the last 30 days, last year or all time, with a headline of your own. From mid December to the end of January a line on the start page reminds you, if there is enough to show. Everything is made on the phone, and nothing leaves it until you share it.
- **Own lists:** besides the playlist you can make lists, for example for falling asleep or for the commute. A list plays its episodes in turn and stops at its end. A list can also fill itself: with all new episodes of the podcasts or folders you choose, or only those with certain words in the title or the podcast name. A preview shows what fits. For news it can keep only the newest episode of each podcast.
- **Audiobooks and lectures from a folder:** add a folder from the phone or the memory card, and each subfolder becomes an audiobook on the Podcasts page, with cover, progress and "Continue listening". The files play one after the other. Sailcast only reads them: they are never changed, moved or deleted, and nothing about them is synchronized or shared. Folders with recordings can be added as podcast episodes instead, sorted by date.
- **Download all:** the playlist and every list can be loaded in one go, with size and free space beforehand.
- **Transcripts:** if a podcast offers one, you can read along and tap a paragraph to play from there. They come along with downloaded episodes (you can switch that off), can be loaded later for a whole podcast, and "Search my podcasts" looks through all of them. Paragraphs can be copied, shared or saved as a bookmark. You can also add your own file (SRT, VTT, JSON, HTML or text), for example from Speech Note. For kept episodes the transcript is also saved next to the audio file.
- **Saved:** a new page for favorites (the heart, for whole episodes) and bookmarks (for places in an episode), with folders, search and filter. Favorites are never deleted automatically.
- **Export saved items:** favorites and bookmarks as a readable text file, with quotes from the transcripts, that Sailcast can also import again.
- **Move to a new phone:** a guided way with a memory card, with the backup only, or by copying the folders. The new phone finds your downloads again and asks only for the passwords.
- **Tasks for the memory card:** move all downloads, empty the card or change it, with progress and "Stop". The downloads can go back to the new card afterwards.
- **Unsubscribing** now shows all choices on one page, so a podcast can also end without losing its episodes: unsubscribe, keep it without new episodes, or keep it and save all episodes.
- **Share as text:** a podcast or a folder as a message. For texts and web pages you choose English, German or French.

### Changed

- **"Share my podcasts" web page:** search field, filters by folder and category, "Subscribe" copies the feed address for any podcast app, and covers grow when you point at them or tap them.
- **Shared texts** for episodes, bookmarks, transcripts, podcasts and folders all look alike and link to the episode and the podcast.
- **Covers:** a tap on the cover of a podcast or audiobook shows it large.
- **App cover:** with no episode loaded, a play button starts the next one from the playlist.
- **German and French wording:** both translations were gone through completely; the same thing now has the same name everywhere.
- **Backups are much smaller:** they are packed to about a quarter, on the phone, on the card and in the Nextcloud. Older ones are packed once in the background, and you can clean up large old copies in the Nextcloud.
- **Backup and restore without waiting:** both run in the background, transfers show their progress and can be stopped. Every backup is checked before it replaces your data. Your own transcripts are included.
- **"What would you like to do?":** the most common tasks are at the top of the settings pages.
- **Hide from "New episodes":** podcasts change places at once, you can look at the hidden episodes, and "Undo" brings your choice back.
- **Storage:** a hint when the phone runs out of space, and a clear list of what Sailcast deletes by itself.
- **Clearer buttons and counts:** marking as played says how many episodes it marks and can be undone during the countdown; unsubscribing a whole folder shows one progress line.
- **Easier to find:** "Add podcast" is always in the pulldown menu of the Podcasts page, and "Settings" is on the Playlist page too.

### Fixed

- **Kept episodes on a memory card** are no longer deleted when you unsubscribe (since 1.6).
- **Only on Wi-Fi:** when Wi-Fi is lost, running downloads stop and go on by themselves when it is back.
- **Memory card:** a new or newly formatted card no longer leads to a dead end.
- **Unsubscribing** says beforehand if favorites or bookmarks would be lost.
- **Downloads** kept by mistake because of an old archive copy are cleaned up normally again.
- **Canceling downloads** on a memory card no longer stalls the app, and half downloads left there are removed.
- **"Share my podcasts"** opens without a pause, even with a large library.
- **Pages stay in place** instead of jumping while they load or when you use a switch.
- **Private feeds:** addresses with a "private" part are no longer shared, and "Replace names" hides more of them in the log.
- **Feed and download errors** such as "Access denied" now appear in German and French too.

### Good to know

- Sailcast 1.7.3 and older cannot open the new database (version 24) or packed backups. Keep an older backup if you want to go back.
- After the update all feeds are loaded completely once, to find the transcripts.
- New permission "Documents": saved transcripts go to Documents/Sailcast.
- Nextcloud backups of older versions are not deleted automatically, as they could come from another phone.
- "Change memory card" has not been tried yet with two real cards from start to finish. Please make a backup first.

## 1.7.3 (2026-12-18)

Take your podcasts over from Podcatcher and PodQast, open an OPML list from anywhere, share a podcast or a folder, and a few player improvements – almost all of it suggested in the forum or by message.

### New

- **Import from Podcatcher and PodQast:** Settings → Import, export and sharing → "Import from another app". Besides gPodder, Sailcast now takes over subscriptions, listened episodes, positions and – if you want – the downloaded episode files. The files can stay where they are (marked as Keep), be copied or be moved; you choose which podcasts, and the page tells you what happens before you start. "Keep played ones" stops the clean-up from deleting the episodes you have already heard. A first start of the app points to it as well.
- **Open an OPML list from outside:** Sailcast is a share target for `.opml` files (file manager, mail, chat). It shows how many podcasts are in the file and how many are new, and can mark older episodes as played, before it imports.
- **Share a podcast or a folder:** "Share …" in the podcast's menu or by pressing and holding a folder header: a web page (description, latest episodes, links) or an OPML list; private feeds with a login or personal link are never included. The file goes to Downloads without overwriting an older one ("New file" or "Replace"), and you can open the page in the browser right away.
- **Share bookmarks:** one bookmark, or all bookmarks of an episode, as text with the link to the exact position.
- **Copy the feed address:** a tap on the feed address on the podcast page copies it.

### Changed

- **Hide from "New episodes":** one page with the hidden podcasts at the top and the shown ones below, each with its number of new episodes. The switch is the same everywhere (podcast settings, subscribe dialog, the page): on = hidden.
- **Streams after a pause:** a streamed episode paused for more than 90 seconds is loaded again at once when you press play, from where you stopped – no half minute of silence while the connection is rebuilt.
- **Pause in the last seconds:** an episode paused shortly before its end is only counted as played after five minutes (or when you start another one or close the app). Play within five minutes goes on with its last seconds instead of jumping to the next episode.
- **Calmer import pages:** clearer colours, a row "Choose podcasts", and the page title "Import, export and sharing".

### Fixed

- **Duplicate subscriptions** with a slightly different feed address (other spelling, "feed://", a slash at the end) are found and merged; their listening state, bookmarks and favorites move along.
- **Old episodes** that a feed delivers later are no longer counted as new.
- **The big "Share my podcasts" export** no longer stalls the app (93 podcasts, 20,000 episodes: about three seconds).
- **Missing files:** an import page locks "Import" and says "File not found" when the chosen file is gone; a saved export that was deleted says so instead of doing nothing.
- **Import and updates:** an import waits until feeds are updated and the sync is done, so nothing is added twice.

### Good to know

- After the update, restart the phone once: that is when the sharing menu learns the new "Import OPML list" target.
- In the file manager, OPML files open through the share symbol; tapping one says the type is not supported (Sailfish offers apps only for types with a default app).
- 1.7.3 changes the database (version 19). An older version of Sailcast does not open it: keep a backup if you want to go back to 1.7.2.

## 1.7.2 (2026-12-10)

A fixes-only release: copying a large podcast to the archive folder no longer freezes the app, and it now shows how far it is.

### Fixed

- **Archive copy no longer freezes the app:** copying a podcast with many episodes to the archive folder made Sailcast unresponsive for a minute or more when the Downloads page was part of the page ring. The Downloads page now shows the first six running and waiting downloads and "… and 98 more waiting" for the rest.
- **Archive progress:** the podcast settings now say before you start that all episodes are loaded ("Loads all 104 episodes (about 14 GB) …"). While the copy runs they show the step (feed, cover, episodes, list of episodes), "12 of 104 episodes in the archive" and a progress bar that also moves while an episode is still loading.
- **gPodder import:** the page stays responsive while searching. A file much smaller than gPodder noted is copied, not moved, so the only copy is never lost. Only episodes that are actually taken over are marked as Keep. A download no longer fails when its new folder was removed at the same moment by the empty-folder clean-up.
- **Memory card back while streaming:** an episode on the memory card that was streamed because the card was not there plays on from its file when you press play after a pause and the card is back.
- **Empty playlist with "Recently finished":** the "The playlist is empty" message no longer lies over the recently finished episodes. It is a short line above them (reported in the forum).
- **Countdowns before actions that cannot be undone:** "Only the newest" on a new podcast, switching "Keep a log" off (deletes the log) and "Remove old card from Sailcast" now start a countdown you can cancel. After "Cancel" the question about the newest episode stays.
- **Podcast settings:** "At most per update" appears as soon as you choose "Add new episodes to the playlist", without opening the page again.
- **Restore from Nextcloud:** the page stays open until the backup is loaded, and a download that stops sending is ended after 60 s with a message.
- **Downloads after a restart:** waiting downloads of the last session are no longer forgotten when a new download is started before they resume.
- **"Download unplayed" for several podcasts:** if the memory card is missing, the podcasts on the phone still download, with one message about the card.
- **Played once:** an episode that ended by itself is no longer counted twice in the listening statistics when the next one starts.
- **Merged duplicate subscriptions:** the playlist buttons of the episodes are right at once.

## 1.7.1 (2026-12-08)

Take over your gPodder downloads, tidier folders, and a round of polish for German and French and for large system fonts.

### New

- **gPodder downloads:** Settings → Import and export → "gPodder import". Besides subscriptions and listening history, Sailcast now finds the episode files you downloaded with gpodder-sailfish (in Downloads, Music, Videos and on the memory card) and takes them over – copy them, or move them to save space. "Keep played ones" marks the played episodes you take over as Keep, so the clean-up never deletes them. A search in another folder and a short help for files that are not found are included.
- **Empty folders are cleaned up:** podcast folders without episodes are removed after deleting downloads, after the automatic clean-up and once a day. On "Where are my podcasts?" folders that only hold `episodes.json` (archive entries without files) are listed and can be deleted with a countdown; Sailcast never deletes them by itself.
- **Delete played on the phone:** on the Downloads page a red pill next to the one for the memory card; the tile with the played downloads is information only.
- **Bookmark and Download** instead of "Mark" and "Load" in the bar of the episode page.

### Changed

- **Taken-over files are not cleaned up at once:** the days until "Delete played downloads" count from the later of "played" and "downloaded or taken over".
- **Storage page:** "Sailcast folder" and "Internal storage" instead of "Phone"; "kept" counts the same on every page.
- **Dates and times in the system format** everywhere (12 h or 24 h, "9 Dec", "today, 07:20"), without line breaks inside a time or a size.
- **Large fonts:** the sort row on New episodes, the records and months in the statistics, long labels on the pills, the archive text with "More" and many other lines no longer overlap or get cut off.
- **German and French:** one set of terms (German "gehört", "Hörstand", "Taste", "Tage am Stück"; French "écouté", "minuteur de sommeil", "pochette") and many wording fixes.

### Known issues

- Copying a large podcast to the archive folder can make the app unresponsive for about a minute (also in 1.7); it recovers by itself. A log entry for this was added; the fix follows in a later version.

## 1.7 (2026-12-06)

Chapters from the show notes, a sleep timer that starts by itself, and Sailcast in the car: with Sailplay (wireless CarPlay for Sailfish OS) you browse and start your episodes on the car screen, and remote controls now show how far along the episode is. Thanks to Boris Solboki for the Sailplay integration. Plus many fixes, above all for encrypted memory cards.

### New

- **Chapters from the show notes:** many podcasts list their chapters only as time stamps in the show notes ("00:00 Intro", "12:30 Interview"). Sailcast reads them and shows them as chapters – in the episode list ("› 7 chapters"), on the episode page and in the player. Chapters of the feed always win; chapters behind the real length of the episode are dropped. Episodes you already have are read once in the background after the update. Settings → Playback and playlist → Chapters switches this off for all podcasts, and each podcast can differ in its own settings; switched off, the chapters are only hidden, and the episode page says "Parsed from the show notes" where they come from
- **Sleep timer by itself (optional):** Settings → Playback and playlist → Sleep timer. "Start the sleep timer by itself": when you press play inside a time window (also over midnight; the same time for From and Until means the whole day) and no sleep timer is running, it starts with the duration you set (by default your last one). If you stop it by hand inside the window, it stays off until the window ends – also after a restart; starting one by hand brings it back. "Extend it by pressing play": press play within 10 minutes after the timer has run out and it starts again for the same time (not after you stopped it by hand, not at "End of episode"). A sleep timer you started by hand is never replaced. Both are off by default; the car screen's choice of an episode does not start the timer
- **Archive folder with the folder picker:** Settings → Downloads → Archive: "Choose folder …" next to the text field, as for the folder on the memory card
- **Car screen (Sailplay):** with Sailplay (wireless CarPlay for Sailfish OS), Sailcast offers its episodes on the car screen – Continue listening, New episodes, Playlist, Podcasts and a search; tap an episode to play it. The Jolla Store version has it too: Sailcast needs no extra sandbox profile for it
- **Progress bar on remote controls:** the episode length and position are given to MPRIS, and Seek/SetPosition move within the episode – the progress bar of the car screen (and other remote controls) works. Episodes you have started also get a bar at the foot of their row on the car screen
- **Cover without an episode:** the app cover shows the number of new episodes and an update button (the same as the pulldown menu: sync and feeds as set), and says "Updating …" with the progress while it runs

### Changed

- **Nothing is asked on the phone while you are in the car:** an episode chosen on the car screen never opens a question on the phone (stream a memory-card file over mobile data, play a video over mobile data). It plays when it can – on Wi-Fi, the audio version of a video – otherwise the car screen shows why it cannot. Episodes whose file is on a memory card that is not there say so in the list. Long lists load page by page, and covers are only fetched for the rows the car shows
- **Sleep timer by itself, from the player bar:** the row of durations has a line "Start by itself …" (or "Auto-start: 22:00–06:00, 45 min") that opens Settings → Playback and playlist at the sleep timer; it goes away for good once you have tried it and left the function off. While a timer runs, the bar shows the time left as "☾ 38 min" (or "☾ Episode end"), and a banner tells you when the timer starts by itself. If you stopped the automatic start, "On again" next to "Auto-start: off until …" (in the player bar, in landscape and in Settings → Playback and playlist) turns it back on and starts the timer at once if an episode is playing inside the window. Opening the settings from the player bar no longer scrolls, and the window lines up with its switch. The time window has a new layout: From and Until side by side, a line below says "Overnight, 8 h" or "Same day, 4 h".
- **Encrypted memory card:** on some phones an encrypted card was not recognized as a memory card (the dialog "Folder on the memory card" said "not inserted" although the card was there, and the question "Use this card from now on?" never came). It is now recognized. If a medium is inserted that Sailcast cannot tell as a card, the dialog says "Not recognized as a memory card" with the kind and the device, and it updates when the card is taken out or put in. "Delete played on the memory card" now works with an encrypted card, too (its ID was not read, so nothing was deleted and the message did not say why). When a file stays, the message names the reason (card not ready, not recognized, read-only, write error), and an early stop has a text of its own.
- **Music folder and archive folder apart:** downloads set to "Music folder" always go to Music/Podcasts, also when you have chosen an archive folder of your own (before, they went into the archive folder – onto the memory card, if it was there). The archive folder now holds only the permanent copies ("Copy podcast to archive folder", "Keep"). Downloads that went into the archive folder before are offered for moving; nothing moves by itself, archive copies stay where they are. "Save to" in the podcast settings shows the real folder; an archive folder on the memory card gets a note that its copies need the card. The free-space tile no longer breaks between number and unit.
- **A page of its own for the files of a podcast:** the podcast settings were over three screens long. Download location, the folder on the memory card, where the files lie, move, rescan, playlist and cover now have their own page "Storage location"; the settings keep one row with the place and the numbers, and a warning (card missing, files gone) stays visible there. "Rescan folder" now shows the file name it looks for (tap to copy). Moving downloads says that it continues in the background when you leave the page.
- **Downloads not at the chosen place:** after you change the download location of a podcast, Sailcast asks right away whether to move the downloads; the podcast settings show a line for as long as some downloads lie elsewhere.
- **Downloads page:** with a memory card set up, the tile counts the phone only and says so ("already played on the phone", tap: "Delete played on the phone"); the played ones on the card keep their own button.
- **New memory card:** if the card is taken out again while the question about it is open, Sailcast says so instead of doing nothing.
- **Smoother after a move or a new card:** the playlists and covers in the folders on the memory card and in the Music folder are brought up to date in small steps, one folder at a time, instead of all at once – the app stays usable while it works.
- **Safer imports and restores:** a restore refuses while an unsubscribe or a move runs, also while one is still waiting for its turn or finishing its playlists and covers; restoring the backup of another phone no longer keeps an episode in the player that is a different one there. Feeds with entity declarations or over 50 MB are rejected; feed addresses with a secret token stay off the shared HTML page and are not sent to fyyd. Changing the server type in Settings → Synchronization now asks first (a few seconds to cancel), and "Move" says why it is grey.
- **Import from gpodder-sailfish:** the file picker now shows its database file `database.minidb` (it was not found before), and the hint names the right folder (`~/.local/share/harbour-org.gpodder.sailfish/`; copy the file to Downloads first). Positions from an older gpodder file are now kept for episodes Sailcast already knew
- **Similar podcasts and sharing:** a feed with a login of its own, or with a token in its address, is no longer looked up at fyyd by its address (only by title and author). Sharing an episode no longer offers a media address that looks private.
- **Podcast settings tidied:** the chapter choice is under Playback, the section "Folder" is called "Display", and the hints under the switches for updating, New episodes, statistics and "Podcast has ended" are shorter. When the podcast's folder is set to "Update only by hand", the switch says so.
- **Settings pages made consistent:** the main page lists the same state as the pages (Sleep window, download place, "Phone and Nextcloud"), dates read "today 05:19" everywhere, a memory card is just "Memory card", "Unsubscribe" in every place (German: "Abbestellen"), the display switches of a podcast moved to "Display", several hints shortened or completed.
- **Pages stay where they were:** coming back from a time picker (Settings → Playback), from the folder picker (Settings → Downloads) or from the page "Storage location" of a podcast, the page no longer jumps to another place.
- **New episodes:** an episode you start from the list no longer looks "set aside", and the pulldown menu of "New episodes" is shorter (the filter by download is in "All").
- **Notes of bookmarks:** at most 10 000 characters (a counter shows it, pasted text is cut); lists show the first 300 characters, the dialog has the whole note. Longer notes from before stay as they are.
- **Player bar and keyboard:** while the keyboard is open the player bar is hidden on every page.
- **Copying to the archive folder:** one name ("Copying to the archive folder …") for the progress, the error and the button.
- **Clearer texts:** one name for each thing (German: Einschlaf-Timer, Playlist, Folgenseite, mobile Daten; "pulldown menu"), several clumsy sentences reworded, the section titles for seasons are translated, and the French texts are corrected.

### Good to know

- The database gets a new version (schema 18, for the chapters from the show notes). A backup made with 1.7 cannot be restored in 1.6; going back to 1.6 needs a backup made before the update.

### Known issues

- Sailplay was tested with the Sailplay test client on the phone, not on a real car screen – please report what you see in your car.
- The memory card functions were tested with one (encrypted) card; reports with other cards are welcome.

## 1.6 (2026-11-29)

Sailcast can now keep your podcasts on the memory card – and tells you where every file is. Files for other players and scripts, a rebuilt video player, and a lot of smaller fixes. Thanks to everyone who reported things in the forum!

### New

- **Memory card as a download location:** choose per podcast (or for all) whether downloads go to the phone, the Music folder or the memory card (`<card>/Podcasts/<podcast>` or a folder of your choice, visible to other players). Sailcast knows which card it is: a different card is never used without asking, and nothing on the card is ever deleted automatically when the card is missing or Sailcast is not sure
- **"Where are my podcasts?":** a page that shows how many downloads are on the phone, in the Music folder and on the memory card, the free space, and per podcast where its files are; tap a podcast to open it, hold it for its location settings or to move its downloads; reachable from the download settings and the free-space tile
- **A different memory card:** inserting another card asks what to do with the old entries; downloads to the card wait until you decide
- **Entries of a card that is gone:** downloads on a memory card that is no longer inserted or used (broken, formatted) can be removed in Settings → Downloads; files are never touched
- **Playing without the card:** with the card out, an episode streams (on mobile data it asks first); the playlist skips what cannot be played and the player says why
- **Move downloads:** moves downloads between the phone, the Music folder and the memory card – for one podcast or several – with progress, stop and a summary. Files are copied and checked before the old ones are removed; the episode playing and running downloads are skipped; videos are not moved to or from the card yet. Afterwards the playlists and covers of the moved podcasts are written in small steps, so the screen stays usable; if an episode stays because it is in the player, the dialog and the banner name it
- **Your own folder on the memory card:** choose the folder for downloads on the card (for example `Audio/Podcasts`, up to four levels) by typing it or with the folder picker; downloads already on the card can be moved into it – within the card they are only renamed, so it takes seconds, not minutes; the row is also in each card podcast's settings (it says there that a change applies to all podcasts), "Where are my podcasts?" shows the folder and what is left in earlier folders, "Rescan folder" looks there too
- **French:** Sailcast speaks French – thanks to Gwilherm Baudic (gbaudic) for the translation
- **Download location when subscribing:** the subscribe dialog asks where the downloads of the new podcast go (as set globally, phone, Music folder or memory card)
- **Stop keeping:** any kept download can become a normal download again (episode menu, or all of a podcast in its settings). For a file that comes from a podcast archive the dialog warns that the clean-up can then delete it – and that a backup mirroring the folder (such as rclone sync) loses it too. Sailcast tells archive copies from files you kept yourself once, in the background, when you update from an older version. "Keep" asks only when the file is moved into the Music or Videos folder (or for a whole podcast); otherwise a short note says it is kept. "Never delete for" is now "Never delete played episodes"
- **Files for other players and scripts:** every podcast folder in Music (and on the card) gets a playlist (`<podcast>.m3u8`) and a cover (`folder.jpg`); a file of your own is never changed
- **Rescan folder:** after you added or removed files with a file manager, a script or another player, one tap brings the list in line with the folder (phone, Music folder and card). It also finds files you copied in by hand, named like Sailcast names them (`<date> <title>.mp3`), even before the first download
- **Podcast settings in three sections:** Downloads, Files and Clean up. "Files" shows where the podcast lives and its folders (a tap copies the path); the podcast page shows the download location under "About this podcast"
- **Automatic clean-up:** a page that shows what is happening with your downloads right now (kept, protected, not played yet, played and when clean-up deletes them) and lists exactly what is deleted automatically – and what never is. The episode page says when that episode will be deleted, or why it will not be
- **Show hidden episodes:** a pulley entry on New episodes shows the episodes of the hidden podcasts for now ("shown below" in the line, a quiet "hidden" at the episodes; off again at the next start)
- **Playlist names:** the playlist of a podcast folder no longer has `#`, `'`, `%` or `&` in its name (the indexer missed some lists); an old list of Sailcast is replaced
- **Show notes with doubled HTML:** some feeds encode their show notes twice, so `<p>` or `<strong>` appeared as visible text. Those tags (known names only) are turned back into formatting; a "<" in running text stays as it is. Also: the Downloads filter hides the player bar while the keyboard is open, and long podcast titles on the storage page take two lines.
- **Sort on "Where are my podcasts?":** the order (by size, A–Z, by location) is a line in the list header like on the Downloads page; "By location" groups the podcasts under Phone, Music folder, memory card and several places. Searching downloads is called "Search" everywhere; the episode count comes first in the statistics line of a podcast
- **Where each download is:** the episode page, the Downloads page and the lists show where a file is (phone, Music folder, card)
- **Subscribing:** choose how many older episodes to keep as unplayed (all, or only the newest 1, 3 or 5); the rest count as played on this phone only. After subscribing a banner says so, with "Open"
- **Cancel a download with one tap:** the download shows in its own blue line with a ✕; "Cancel download" is at the top of the episode menu
- **The player closes itself:** when the last episode ends and nothing follows, the player bar goes away (switch in the settings; "end of episode" of the sleep timer closes it too)
- **Video player rebuilt:** one picture that follows you between the episode page and the player bar

### Changed

- **Unsubscribing:** a podcast with many downloads is removed in steps with a short "Removing …" page instead of freezing the app; the dialog says where the files are (phone, Music folder, card) and what stays on the card
- **Names:** "Save in Music" is now **"Keep in Music folder"** – kept episodes are never deleted by Sailcast
- "Replace names" (log and sharing) also matches host names in capitals and texts with `&amp;`
- **The memory card in the lists** shows as "SD · 65 MB" before the size ("SD ✕" when the card is out) instead of a symbol; the Music folder has no mark
- The podcast settings say why nothing can be moved (kept downloads, the episode playing)
- A download shows as text in its own line instead of a second ring; the "·" at the end of a line in the podcast list is gone

### Fixed

- **Downloads that were moved or deleted outside the app** (a folder renamed, files removed with a file manager) no longer count as downloaded, stream instead, or show "0 MB"; playlist episodes are not skipped, and the app notices at once when you play or tap ➕
- **Every automatic deletion is visible:** in the log with podcast and title, and after "Delete played" with a short message (number and size)
- The podcast settings show the real folder (and a tap copies the path)
- **Downloads page:** the kept and archived episodes at the end of the list are reachable again – "Kept and archived ›" jumps to them and scrolling gets there; they have the normal episode menu
- **"Download all" on a long podcast froze the phone** ("not responding") – the work is done in small steps, and "Cancel all downloads" is fast
- **The Podcasts page stuttered after subscribing** (eight lists reloaded the same data every time)
- Finishing a download on the memory card no longer freezes the whole screen (it waited for the card; now a worker does)
- The app icon's corner
- **Unsubscribing a very large podcast froze the screen for almost a second** – it now works in small steps with a short "Removing …" screen
- **"Delete played" says why something stayed** (memory card not available, in the playlist, playing now); episodes on a memory card that is not there say so in their row and on the Downloads page
- **Without a network the player says "No network connection"** instead of a technical error, and does not retry in vain
- Changing to the next episode and finishing a download no longer stall the screen

### Known issues

- Changing the playback speed while a video plays makes the picture jump briefly forward and back

## 1.5 (2026-11-20)

From now on Sailcast tells you about new versions itself – so fixes reach you quickly, even while OpenRepos is down. Plus a number of wishes from the forum, and fixes for the player. Thanks for all the feedback!

### New

- **Sailcast tells you about new versions:** once a day it asks GitHub (switch "Check for updates" on the About page). A line on the Podcasts page and in the settings says when there is one; download and install it from the About page. Not in the Jolla Store version – the store updates it
- **Version history** on the About page: what changed in each version, your version first
- **Report a problem:** when something goes wrong, "Show log" on the About page shows what the player and the updates did – a short technical log that stays on the phone and is never sent by the app. You can switch it off there (the log is deleted then); you can read and edit it before you share, save or copy it, with the ways to send it (forum thread, GitHub issue, sailcast@proton.me). Passwords and tokens in web addresses and e-mail addresses are masked; "Replace names" turns the names of your podcasts and episodes, their folders and web addresses into numbers ("Podcast #12"), so a shared log shows what happened, not what you listen to
- **Search my podcasts, looser:** the words may be in any order and come from the podcast name and the episode title ("ct4004 iphone"), spaces and hyphens don't matter ("Sud Stream" finds "Sudstream"), umlaut spellings neither ("Fruehdenker" finds "Frühdenker"). The results have the usual menus (episode: download, playlist, played …; podcast; bookmark)
- **Bookmark a chapter:** hold a chapter on the episode page (or in the expanded player bar) – a bookmark at its start, named after the chapter
- **Feeds that could not be updated are named:** in the message after an update, in a line on the Podcasts page (tap: a list with the reasons and what you can do – mark an ended podcast as ended or leave an unreliable one out of "Update", also by long press) and with a "!" on the folder
- **Share my podcasts:** choose single podcasts for the web page, not only folders
- "Show in New episodes" can be switched off when subscribing

### Changed

- **"Recommendations from my subscriptions" is now off until you switch it on** (My interests) – it sends the addresses of your 10 most listened podcasts to fyyd; while it is off, a line at the top of "For you" points to the switch
- "Unplayed" in the podcast list and on the podcast page also says how many of them you have started: "2 unplayed (1 started)"
- The playlist no longer stops silently at an episode that cannot be played right now (a video without Wi-Fi while the screen is locked): it stays in the playlist and the next one plays. If the next episode does not start, Sailcast tries again and then tells you
- **Unsubscribing a podcast with downloads asks first:** it says how many downloaded episodes (and how much space) would be deleted and offers to save them in Music first (Music/Podcasts/<podcast>), where they stay and can be imported again later. Deleting a folder together with its podcasts names the total too
- The ✕ of the hint lines is a slim cross
- More consistent German texts; hints name the "Delete played" button on the downloads page as it is called

### Fixed

- **An episode could count as played in the middle and start from the beginning next time** (for example after closing Sailcast) – when the length given by the podcast was much shorter than the real file, or the player did not know the length
- **With the screen locked, the next playlist episode often started only when you woke the phone** (or tapped the headset) – the phone fell asleep in the short gap between two episodes
- An episode continued at its place (after a restart, or switched to from "Continue listening") no longer plays a moment of its beginning before jumping there
- **Switching from one episode to another could start the new one from the beginning** instead of where you left off (the known issue of 1.4.1)
- **Without Wi-Fi and "Ask" set, the question before a video or download did not appear** – instead an empty error page ("Page could not be loaded"), one more with every tap on Play (since 1.4)
- Unsubscribing left the podcast's empty download folder behind
- Archive: when the archive already had a copy of a downloaded episode, the app's own copy stayed behind unseen
- Episode rows: download marking on New episodes with a download filter, the size of the download rings, long status lines

## 1.4.1 (2026-11-17)

A small release after 1.4 – thanks for the feedback in the forum. A few things that make everyday use easier, and fixes from two code reviews.

### New

- **Download filter on New episodes:** pull-down menu "Filter by download …" – only downloaded or only not downloaded episodes. While it is on, a line under the view chips says so with the count ("Only not downloaded (4 of 12)"); tap it to switch, ✕ to show everything again. "Clear New" then clears only the shown episodes
- **Downloaded at a glance again:** the download symbol is back next to the size on New episodes (and everywhere else except the Downloads page)
- **Playlist and download apart:** the menu of an episode has "Add to playlist without downloading" (or "… and download" when "Download playlist episodes" is off); holding ➕ tells whether it downloads
- **Hide a podcast from the statistics** instead of deleting its listening history: from the ranking, in the podcast settings ("Show in statistics") or in the list "n podcasts hidden" at the end of the statistics page. The time is kept and counts again when you show the podcast
- **A heard episode put back into the playlist** becomes unplayed, so the next update does not take it out again (only heard ones – a started episode keeps its position)
- **Podcasts hidden from New episodes at a glance:** a line "3 podcasts hidden · 5 new episodes in them" on New episodes; ("All podcasts shown" when none is hidden) – tap it to choose the podcasts shown there – all on one page, with All / None, instead of in each podcast's settings. The update message names the new episodes in hidden podcasts ("7 new episodes – 5 of them in podcasts not shown in New"), so an empty page after "7 new episodes" is no longer a riddle
- **Folder choice** as a page of its own (no longer partly under the player bar with many folders)

### Fixed

- Play started the next episode instead of the one you had just put back into the playlist (or marked as unplayed) after it had counted as played
- Smart Shuffle: releasing a pin mixed the whole playlist; now only that episode finds its place, the episode playing and "Play next" episodes stay where they are
- "Add to playlist and download" waiting for Wi-Fi was never downloaded when "Download playlist episodes" was off
- Removing an episode from the playlist could stop a download you had started yourself
- The shared web page (Share my podcasts, statistics "Everything") could name podcasts that were not on the page – listened to without subscribing, unsubscribed, feeds with a login, other folders
- Feeds and downloads with a login never send it after a redirect from https to plain http, and such a feed keeps its https address
- Archiving a video podcast: the Videos folder is created, and the archive import finds the videos
- The player bar no longer covers choice and settings-like pages (sorting, filters, folder choice, confirmations)
- Smaller things: day names around the change of the clock, rounding of the statistics tiles, sizes with a filter on the Downloads page, a "%" in a podcast title on the shared web page, "Unfold all"

### Known issue

- Switching from one episode to another can, rarely, start the new one from the beginning instead of where you left off (also in earlier versions). Jump back by hand on the episode page or the player bar; fixed in 1.5

## 1.4 (2026-11-15)

The journey that started with 1.3 goes on: everyday things should take fewer taps and less thinking. This time the two pages you use every day were rebuilt – New episodes and Downloads – together with the playlist, the player and a few things just for fun.

### New episodes: look at what is new, and tidy up

- Two views on the page: **New (12)** – what came with the updates and you have not looked at yet – and **All unplayed**
- Take an episode out of "New" without marking it played: **Set aside** (first entry of the menu); the row stays dimmed with **Undo** until you leave the view
- **Clear New** in the pull-down menu, with a countdown
- ➕ (playlist button) also downloads the episode (setting "Download playlist episodes", on by default; Wi-Fi rules apply, videos only on Wi-Fi; without Wi-Fi the episode is remembered and loaded after the next update)
- **By date / By podcast** switch on the page; grouped by podcast with the cover in the group header, three episodes per podcast, "n more unplayed" opens the rest, groups fold and unfold (remembered), "Fold all / Unfold all"
- Per podcast: **Show in New episodes** (podcast settings, off for daily news feeds) and **Delete n downloads (size)** for all downloads of the podcast at once
- **Mark older ones as played** in the menu of an episode (podcast page and New episodes)
- The number of new episodes in the chip is the real one (no stop at 100)
- A size on the right of an episode row means "on the phone"; no size means it is streamed
- Episode status at a glance: played rows clearly dimmed, started ones show the time left in the accent colour and a ring around ▶

### Downloads

- **Downloads as a swipe page** (Settings → Pages and navigation, off by default): New episodes → Downloads → Podcasts → Playlist
- **Delete several …**: select episodes and delete them in one go – tap rows, press and hold a second row to mark everything in between, "Select all", "Select all not in the playlist", "Invert selection"; the bar shows number and size; "Delete all of this podcast …" from the menu of an episode
- Tap the tile **Delete played** (with the small red bin) to delete the played downloads, with a countdown that names number and size
- Sort by: last downloaded (default), newest, oldest, by podcast, **largest first**; the real file size in every row; filter field
- "Download unplayed …" for several podcasts at once
- Archived downloads (ended podcasts, "Save in Music") in a section of their own, untouched by "Delete played downloads"; the first tile counts everything, "total incl. archive"
- Downloads go on after a restart; no download starts when less than 500 MB are free

### Playlist

- **Sort …**: oldest, newest, shortest first, last downloaded, by podcast, and **Smart Shuffle** (after the idea of AntennaPod: episodes of one podcast are spread out, so a busy podcast does not take over)
- **Keep sorted**: new episodes find their place by themselves
- **Pins**: an episode you moved by hand stays where you put it (pin at the handle; "Release pin")
- **Auto-add per podcast**: new episodes go to the end or to the front of the playlist, at most 1, 3, 5 or all per update; marked at the handle
- Settings → Playback and playlist: ➕ adds to the end or as next
- After a single episode: optionally the next episode of the same podcast
- **Recently finished** (was "Recently heard"): episodes heard to the end or skipped

### Player

- Resumes at the right position after a long pause (also when the system had dropped the stream)
- Many fixes from a review of the player logic: quick skips, speed without drift, position saved every 15 s and when the app goes to the background, sleep timer, headset "next" without chapters
- Works better together with other players on the phone (MPRIS, now over D-Bus)
- The episode page of the playing episode counts the time left live
- From a second code review: an episode whose end is skipped ("skip the end") now counts as played, "Mark as played" of the loaded episode, the position after a sync with another device, the sleep timer "end of episode", calls and unplugged headphones, a stream that drops out (resumes at the same place, not at 0)

### Listening statistics (new)

- A line on the Podcasts page ("7 days: 3 h 20 min listened · 5 days in a row ›"), or tap the "listened" tile of a podcast; without the line (Settings → Pages and navigation) in the pull-down menu
- 7 days / 30 days / All: time listened, time saved by playing faster, episodes listened to; course per day, week or month; activity of the last year; days in a row; weekdays; records (longest day, most listened podcast); folders, categories, ranking of the podcasts
- Counts only real listening (the position has to move); episodes marked played by hand are counted apart

### Share my podcasts (a web page) – a playground

A personal playground to try out what a podcast app could do with a web page. Maybe nobody needs it – but it was fun to build :)

- One self-contained page: your podcasts by folder with covers, descriptions, latest episodes with chapters and bookmarks, optional listening statistics, an OPML file to import into any podcast app, search links (fyyd, Podcast Index, Spotify, Apple)
- Settings → Import and export → "Share my podcasts"; choose the folders, save to Downloads or share; the last page is shared again when nothing changed
- Private feeds (with a password or a personal link) are left out

### Easier to use

- **Settings regrouped** into seven pages by purpose – Pages and navigation, Synchronization, Playback and playlist, Downloads and storage, Import and export, Backup and restore, About: every setting in one place, actions as buttons, one short sentence per setting; Import and export in three parts (Import, Export, Clean up and replace)
- Shorter pull-down menus with the same order on every page (settings at the top, search and update at the bottom); on the Podcasts page "New folder" is in the menu of a folder header once there is a folder, bookmarks are in the menus of the playlist and New episodes
- Grid or list on the Podcasts page with one tap (symbol next to "Hide folders"); ▲▼ with short names for the sorting on Podcasts, New episodes and Downloads
- Episode menus: playlist, then played/unplayed, then the file
- Settings → Pages and navigation: start page, the extra swipe pages and the listening line
- Better layout with the largest font size (podcast page, Downloads)
- Number of unplayed episodes in the dot of the podcast list

### Fixes

- Podcasts only listened to without subscribing keep a downloaded episode you have not finished (it was removed with the podcast after 30 days)
- Data safety: archive folders that were changed later are still known; the episode in the player is never deleted or moved; remote unsubscribe cleans up like a local one
- gpodder.net/Nextcloud sync no longer marks episodes as new
- Same file name for two episodes with the same title and date no longer overwrites one of them; importing a file that is no Sailcast database is refused (and a backup is made before every import); a podcast whose episode is in the player is not unsubscribed under it (a message says why); a remote unsubscribe leaves podcasts marked "ended" alone
- The "downloaded" tile of the playlist opens Downloads again when Downloads is a ring page; the web page of your podcasts rounds times like the app
- Creating a new folder while choosing a folder (subscribe, podcast settings, import) no longer shows the old folder list again

### Good to know

- The database gets a new version (playlist entries now remember when they were added – for a feature after 1.4). A backup made with 1.4 cannot be opened by 1.3; going back to 1.3 needs a backup made before the update.

### Known issues in 1.4

- Still as in 1.3: while a video plays, changing to or from its episode page pauses picture and sound briefly (the video is loaded again at the same position). A rebuild with one picture that moves between the pages is planned.

## 1.3 (2026-11-06)

Two themes: video podcasts, and an app that is easier to use – a usability check with blind tests and the feedback from the forum.

### Easier to use – the last round (6 Nov)

- One style for all buttons: rounded pills – filled for the main action of a page, outlined for the others, red for deleting and unsubscribing
- A subtle arrow on every row that opens a page of its own (settings entries, "Folders", "Device", "Move downloads" …)
- Swipe the player bar up to open it, down to close it – also down over its tabs (chapters, show notes, bookmarks, up next); the arrow button stays
- "Keep only the newest one unplayed?" after subscribing: clearer text, the two choices as buttons right below it
- The menu of the last "Recently heard" entry in the playlist scrolls into view
- Downloads page: "Download settings" in the pull-down menu; "Delete played downloads" as a red button
- The legend on the Podcasts page says what the dot means: "new since you last opened the podcast"
- The speed applies from the first second also to the first episode after the start and to video

### Known issues in 1.3

- While a video plays, changing to or from its episode page pauses picture and sound briefly: the picture is attached to or taken from the player, which loads the video again at the same position (after the page animation, so the screen no longer jerks).

### Also in 1.3

- One player view: the player bar and the landscape player show the same tabs (Chapters, Shownotes, Bookmarks, Up next); the episode page has the same tabs and always previous / next buttons (also in the video view)
- Press and hold any symbol button to see its name
- Folder headers as before, with a small explanation of the dot and the number under the first open folder
- Podcast page: "Showing: all episodes / only unplayed" above the list; "Show podcast" in the episode menu
- Fixes: the sleep row stays no longer open over the folded bar; "next" in the last chapter of the episode page goes to the next episode; played episodes no longer start at their end (the player ran through them); no more "−--:--" at the end
- Clearer for newcomers (from a blind usability test): "Search my podcasts" in the pulleys, a small legend for the dots and numbers on the Podcasts page, "3110 unplayed" and a clear fold arrow in folder headers, "4 downloaded" in the list, "Bookmarks" also in the pulleys of New episodes and Podcasts
- A bookmark ribbon instead of the star for bookmarks
- The names of the neighbouring pages (swipe or tap) below the page header of the four main pages
- "Archive" only means the folder with copies: the switch is now "Podcast has ended", the button "Copy podcast to archive folder"
- Sleep timer: 5, 10, 20, 30, 45, 60 minutes and a clear "End of episode"; the speed button is also in the landscape player; "Previous" above the tabs of the player
- Playlist button in every episode row (lines with "+": add at the end; with a check mark: in the playlist, tap to take it out) – also on the episode page, instead of the symbol that looked like a play button
- "Show only unplayed" / "Show all episodes" as a button on the podcast page
- Right after subscribing: "Keep only the newest one unplayed?" on the podcast page (once per podcast)
- An episode skipped in the middle starts again where you left it (from "Recently heard"), also when you left it again before it started or closed the app
- The next episode of the playlist now plays at the set speed from the start (it began at 1.0x until the first skip)
- Settings → Playback: the global speed can be set there (before only in the player)
- Plain words: what synchronization does, "Other podcasts" (= no folder), "Archive podcast", "Import and export", and that dragging in the playlist sets the play order
- "Previous: …" in the player bar (tab "Up next"): one tap back to the episode heard before
- "Remove from New episodes" in the episode menu – out of the list without counting as played
- The dot on a podcast also goes away when its new episodes were heard elsewhere
- Downloads easier to find: in the pulleys of New episodes and Podcasts, in the download settings, and by tapping the "downloaded" tile; "Delete played downloads" as a button on the Downloads page
- Press and hold the bookmark or sleep timer button in the player bar to see its name
- Clearer wording: "Hide folders" / "Show folders", "Skip the end (outro)", "Ends here", the search on Discover

- Podcasts page: "Folders: on/off" shows all podcasts in one list in the chosen order (for example the newest subscriptions)
- Camera on the covers of video episodes
- New setting "Count as played when less remains" (Playback): pausing, switching or closing with the end almost reached marks the episode played
- Video streams: no more start of the stream audible after a page change, the position is found reliably
- "Sound only" tells when it saves no data

- Duplicate subscriptions (feed addresses differing only in case, from sync) are merged automatically; a backup is made first
- "Mark all as played …" (Settings → General) lets you choose the podcasts
- Camera symbol on the cover in the podcast list
- Correct English singular ("1 episode")
- "Add unplayed to the playlist" shows the number and can be undone
- Holding a skip button shows the running total
- Folder export: the switches show what is exported

### Video podcasts (new)

- Video episodes show their picture on the episode page; tap for full
  screen in landscape (✕ ends it); the display stays on while a video
  plays, the episode image shows while it is paused
- "Sound only" / "Video" switch on the picture
- Feeds that offer an audio and a video version: choose per podcast ("Version") or with
  the switch – the audio version is the one that really saves data;
  downloads stay audio
- HLS video streams
- Camera symbol on video episodes and video podcasts (list and grid),
  "Video podcast" on the podcast page and in "Add podcast"
- Mobile data: "Stream videos without Wi-Fi" – ask (with the size), always
  or never (then the audio version, if there is one); video downloads
  always ask without Wi-Fi
- Video files of "Downloads in the Music folder" and "Save in …" go to
  Videos/Podcasts in a folder per podcast (new permission "Videos")

### More

- Sort the podcast list: alphabetical, newest episode, last subscribed or
  most unplayed episodes ("Sorted: … ›" at the top of the Podcasts page)
- Press and hold the skip buttons for a larger step (1 min, adjustable),
  repeated while held
- Settings → General: "Mark all as played …" – all episodes or all but the
  newest of each podcast (forum)
- Playlist tiles count the episode playing in both numbers, follow the
  playback and show the time left at the current speed
- "All" / "None" chips in every list to choose from (move downloads,
  download episodes, Music folder, never delete, podcasts in a folder,
  folders to export)
- Listening time is recorded per day (for the statistics of 1.4)
- Fixes: space above the podcast statistics, "0 MB" without downloads, the
  last line of "Move downloads" was covered, "1 download"

## 1.2 (2026-11-01)

The first version on OpenRepos and in the Jolla Store.

### Discover (new)

- "Search / add podcast" became "Discover": with an empty search field it
  shows suggestions, typing searches Podcast Index as before; a feed
  address is checked right away
- Three tabs:
  - "For you" – personal suggestions from what you really listen to (mass
    markings do not count): your languages, categories and keywords, and
    optionally podcasts similar to your most listened ones; every
    suggestion says why ("Because you listen to History", "Similar to …");
    spam is filtered, "Not interested" hides a podcast for good
  - "Trending" – Podcast Index and fyyd together; each podcast with its
    main category, "never" categories left out
  - "New" – first episodes of German-language podcasts new on fyyd
    (Hörsuppe's list "Nullnummern"); in English the trailers of new and
    noteworthy shows from Podnews ("New Podcasts") – ▶ plays the trailer,
    then the show's first episode; marked when they fit your interests;
    shows in other languages than yours left out; can be switched off
  - a language line on "Trending" and "New": all your languages side by
    side, "change ›" leads to "My interests"
  - "Up next" in the player bar shows the episode that follows the trailer
  - long lists (20 more while scrolling), compact or detailed with the
    description (pull-down menu)
- "My interests": languages, category tiles (more, less, never, normal) and
  all sub-categories, keywords "More of this" / "Never" (with a built-in
  German/English word list, e.g. Klassik = classical), switch
  "Recommendations from my subscriptions"; a box on the Discover page shows
  what "For you" depends on; on the very first start "What are you
  interested in?" with the 12 most popular categories
- "Browse categories": category tiles → a page with the active podcasts of
  that category in your languages (Podcast Index and fyyd), sub-categories
  as chips; podcasts named by both sources and those fitting you first,
  subscribed ones last; detailed by default
- "Similar podcasts" on the podcast page (next to the cover) and in "Add
  podcast"; when fyyd does not know a podcast or knows nothing similar, active
  podcasts of its category instead; ones you already subscribed come last
  ("Add podcast" shows only new ones); compact or detailed
- Listen without subscribing: ▶ on the latest episodes in "Add podcast" and
  in "New", "All episodes" opens the podcast page as a preview; the podcast
  stays hidden (not in lists, sync or updates), its episodes say "not
  subscribed" and offer "Subscribe ›" right on the page (what you heard is
  kept; with folders you choose one first); removed after 30 days without
  use
- Shared episode links (an episode's web page, also Sailcast's own shares
  with "#t=" for the time): "Add podcast" shows the shared episode first
  and plays it from that time
- Discover as a ring page between New episodes and Podcasts (on by default,
  can be switched off in Settings → General)
- Privacy: only languages, categories and search terms leave the phone;
  with "Recommendations from my subscriptions" the addresses of your 10
  most listened podcasts are sent to fyyd

### Podcasts

- Podcast settings: an own name for the podcast (empty = the name from the
  feed; only on this phone, not synchronized)
- Podcast settings: download new episodes automatically – as set globally,
  always or never for this podcast
- Podcast settings: delete played downloads – as set globally, never (kept
  also by "Delete played downloads"), right after listening or after N days
- Podcast settings: "Download episodes …" – all or only the unplayed ones,
  grouped by season or month/year; select single episodes or whole groups,
  with number and size
- Podcast page: opening the description also shows statistics (hours
  listened, episodes started, space used by downloads, publishing rhythm
  such as "weekly, Monday", estimated next episode – rhythm and next
  episode also in "Add podcast") and "About this
  podcast" – categories (German names), language, episodes, newest
  episode, feed address, website and support
- Long episode lists (more than 50): sections by season (when the feed has
  seasons) or by month and year, a grab on the right edge to jump, the
  first 50 and "Show older episodes"; tap a group header to download it,
  add its unplayed episodes to the playlist or mark it as played
- "Mark as played / unplayed …" on the podcast page: choose the episodes –
  all, all but the newest, single ones, or one and all older ones (press and
  hold); also played ones back to unplayed
- "Add unplayed to the playlist" on the podcast page: a whole (short,
  finished) podcast at once; podcast and groups go in oldest first
- Search on the phone: switch "Also in descriptions" – episodes found in
  their show notes, with the matching passage
- Podcasts page: "Search" (on the phone) in the pull-down menu; Discover
  is a swipe page now (in the menu only when taken out of the ring)
- Podcast page: "More: statistics and info" under the description; Add
  podcast: the description at the top, four lines, "More" for all of it
- Shorter pull-down menu on the podcast page: unsubscribe, login, support
  and "Save downloads in Music" moved to the podcast settings
- Language and categories of every podcast are read from its feed (every
  feed is loaded in full once after the update)

### Player and playlist

- Player bar: a "next" button (chapter, then episode) instead of the moon;
  a long chapter or podcast name in the second line scrolls
- Expanded player bar: a compact position bar to seek, skip, speed,
  bookmark (name and note in the panel from below) and sleep timer, then
  tabs for the chapters, the bookmarks (with notes and their menu) and
  "Up next" – the next playlist episodes, with "Play next", "Remove from
  playlist" and "Full playlist"
- Playlist: what you see is the order – the episode playing is always on
  top, the first one below it plays next ("Play next" puts an episode
  there)
- "Next" skips an episode: it counts as played and leaves the playlist;
  "Recently heard" at the bottom of the playlist page brings it back,
  from where you left it
- Sleep timer: "Other …" with an own duration (hours and minutes)
- A new speed takes effect at once while playing (before: only after the
  next jump)
- Streams whose length the player estimates far too long keep the feed's
  length for the seek bar; a jump that fails returns to where it was
- A playback that hangs on a weak network shows ▶ instead of pause, and
  "play" loads it again at the same position (once also by itself); while
  a stream loads, the seek bar shows where it will continue
- A message when marking as played deletes downloads ("right after
  listening")
- Playlist and downloads pages with tiles: time left, episodes,
  downloaded; size, played and free space

### Episodes and downloads

- Single episodes: "Share file" (the downloaded file, e.g. by mail or
  Bluetooth) and "Save in Music" (moved into the podcast's archive folder
  in Music/Podcasts, never cleaned up)
- Podcast settings: "Save downloads in Music" for all its downloads
- Downloads in the Music folder (off by default – the music player would
  list them): for all podcasts (Settings → Downloads and archive) or per
  podcast ("Download location" in the podcast settings, e.g. audiobooks in
  Music, news on the phone); there they are visible to other apps and are
  cleaned up like any download – "Save in Music" or "Delete played
  downloads: Never" keeps them
- Settings → Downloads and archive: choose the podcasts in the Music folder
  and those whose downloads are never deleted from a list of all podcasts
  (the second one grouped by download location)
- Changing the download location offers to move the existing downloads –
  all podcasts or chosen ones, with number and size (also from the podcast
  settings); the downloads page shows how much is in the Music folder
- Half-finished downloads of failed attempts are removed after a week; in
  Music only Sailcast's own files are touched
- Downloads page: "Add unplayed to the playlist" (oldest first), e.g.
  before a trip without network

### Other

- OPML import: switch "Only the newest episode unplayed" (off by default) –
  after loading, the older episodes of the imported podcasts count as
  played, handy when moving from another app
- Links like podcast://, pcast:// and itpc:// open Sailcast (also when it
  is closed) and show the podcast to subscribe
- gpodder.net: feed addresses rewritten by the server ("update_urls") are
  taken over
- A smoother first start: buttons on the empty start and Podcasts pages
  to discover podcasts, set up the sync or import a list (with a line
  where to find them later), "What are you interested in?" in Discover
  updating the suggestions live, and short one-time hints where they help
  (player bar, podcast menu, folders, bookmarks, skipping, "My
  interests"), on a readable backing and shown only once
- Design: playlist symbol and "↓ N" instead of words in lists, smaller ▶
  in rows, plain group headers, updated first-use hints; the shadow above
  the player bar fits light ambiences
- New database version – after updating, versions before 1.2 cannot open the
  database any more (make a backup first if you might go back)

## 1.1 (2026-10-24)

First packaged release, on GitHub.

- Sailcast in the sharing menu ("Add podcast"): a link or text shared from
  the browser or another app opens "Search / add podcast" with it (also
  when Sailcast is closed)
- Search on the device: "Search" in the pull-down menus of New episodes and
  Playlist finds your podcasts, episode titles and bookmarks (also with
  umlauts in any case), and leads to "Search / add podcast" for new ones
- An address (also just a domain such as "cre.fm") is checked right away:
  a website is searched for the podcast feed it names with the most
  episodes; if there is none, the page's title or the site's name is
  searched in Podcast Index (links from Spotify, YouTube and other
  platforms search for the podcast's name, Apple Podcasts links are looked
  up by their id); a podcast found is shown as a card with its cover
- Share an episode link from its menu or the episode page, optionally from
  the current position
- Section "Lock screen and cover" in the settings: each of the two lock
  screen and headset buttons (chapter, episode or skip)
  and the second button on the app cover (next, skip back, skip forward,
  the sleep timer or a bookmark)
- Automatic database backup (off, daily, weekly) into
  Downloads/Sailcast-Backups and, with a Nextcloud sync account, into the
  Nextcloud folder "Sailcast-Backups" (newest 5 kept); "Back up now";
  restore a backup from the phone or the Nextcloud (the state before is
  kept and can be restored again)
- Season and episode numbers from the feed in the episode lists and on the
  episode page; "Support the podcast" on the podcast page (when the feed names a way)
- gpodder.net: choose which devices share their subscriptions (check box
  per device, current sync group preset)
- Setting a bookmark opens a small panel for its name and note (tap beside
  it to skip)
- Settings in sub-pages (General, Synchronization, Playback, Downloads and
  archive, Backup, Import and export), each with a summary
- Setting "Sync and update together" (off: separate "Synchronize" and
  "Update" in the pull-down menus); "Synchronize now" in the settings

## 1.0 (2026-10-22)

First public release (source code on GitHub).

- New episodes, Podcasts (grid or list) and Playlist as swipeable pages;
  start page and sync/update on start selectable
- Folders for podcasts: collapsible sections in grid and list, "Other
  podcasts", folder menu (rename, order, update by hand, mark played,
  delete), choose several podcasts at once, folders in OPML import/export
- Podcast search through Podcast Index with details; adding a feed address
  with a check before subscribing (also from the clipboard; a website: the
  feed it names)
- Playlist with drag sorting, "Now playing", "Continue listening"; playback
  context (playlist or single episode) with a setting for what follows
- Player on the episode page with a labelled toolbar (speed, download,
  playlist, bookmark, sleep timer), chapters, skip buttons; lock screen, app
  cover and headset controls (next/previous chapter)
- Bookmarks with notes, page with all bookmarks
- Per-podcast settings: folder, include in "Update", speed, skip intro and
  outro
- Downloads with resume, Wi-Fi only, automatic downloads, clean-up
- Archive of whole podcasts into the Music folder, cloud archive address
  (rclone), import of archive folders
- Sync with Nextcloud GPodder Sync (sign-in in the browser)
  and the gpodder.net API
- Import/export: OPML, gpodder-sailfish database, database backup
- Feeds with login (password in Sailfish Secrets), repair of broken feeds,
  private feed tokens hidden in messages
- Landscape: player as a column on the right, two-column episode page
- German translation
