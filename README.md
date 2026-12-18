# Sailcast

Podcast app for Sailfish OS with a native C++ core, for audio and **video
podcasts**. **Discover** new podcasts –
suggestions for you, trending and new shows, categories and similar podcasts
(from [Podcast Index](https://podcastindex.org) and [fyyd](https://fyyd.de)) –
and listen before subscribing. Subscriptions and the listening state are
synchronized with other podcast apps (e.g. AntennaPod on Android) through a
Nextcloud with the app **GPodder Sync** or a gpodder.net compatible server.
<p>
<img src="screenshots/podcasts-folders.png" width="19%" alt="Podcasts with folders and the listening line">
<img src="screenshots/new-episodes.png" width="19%" alt="New episodes: All unplayed, grouped by podcast">
<img src="screenshots/downloads.png" width="19%" alt="Downloads sorted by size">
<img src="screenshots/statistics.png" width="19%" alt="Listening statistics">
<img src="screenshots/video.png" width="19%" alt="Video podcast on the episode page">
<img src="screenshots/discover.png" width="19%" alt="Discover: For you">
<img src="screenshots/add-podcast.png" width="19%" alt="Add podcast: folder suggestion, listen without subscribing, statistics">
<img src="screenshots/podcast-page.png" width="19%" alt="Podcast page grouped by month, showing only unplayed">
</p>
<p>
<img src="screenshots/episode-page.png" width="19%" alt="Episode page with bookmarks and chapters">
<img src="screenshots/playlist.png" width="19%" alt="Playlist kept sorted, with pins and auto-added episodes">
<img src="screenshots/player-bar.png" width="19%" alt="Playlist with the expanded player bar">
<img src="screenshots/lock-screen.png" width="19%" alt="Lock screen with chapter and cover">
</p>
<p>
<img src="screenshots/landscape.png" width="58%" alt="Landscape with the player column">
</p>

## Install and update

Sailcast is in [SailfishOS:Chum](https://sailfishos-chum.github.io/apps/harbour-sailcast/):
install it with the Chum app; updates come through Chum.

Packages for every release are also on the
[GitHub release page](https://github.com/t-sappl/harbour-sailcast/releases):

1. Once: Settings → Untrusted software → allow.
2. Download the RPM for your device and tap it in Downloads (or the
   notification): `aarch64` for 64-bit devices (Jolla Phone (2026), Jolla C2),
   `armv7hl` for 32-bit installations (older Xperias), `i486` for the Jolla
   Tablet.
3. Updating keeps your podcasts, settings and listening state.

From 1.5 on, Sailcast tells you about a new version itself (About page and a
line on the Podcasts page – once a day at GitHub, can be switched off) and
installs it with one tap. The Jolla Store and Chum versions update through
the store and Chum.

## Features

- **Discover** (1.2): "For you" – suggestions from what you really listen to
  (languages, categories, keywords, podcasts similar to your favourites),
  each with the reason; "Trending" from Podcast Index and fyyd; "New" –
  first episodes of new German-language podcasts (fyyd) and trailers of new
  English-language shows (Podnews); **browse categories**;
  **similar podcasts** for every podcast; "My interests" to steer it all
- **Listen without subscribing** (1.2): play the latest episodes or browse
  all of them before you subscribe; shared episode links play from the
  shared time
- **Podcast page** (1.2): statistics (hours listened, publishing rhythm,
  next episode), "About this podcast", long lists grouped by season or
  month; choose episodes to download, to mark as played or unplayed, or add
  a whole podcast to the playlist
- **Player bar**: next; swipe up to open, down to close (1.3); expanded a
  position bar, skip, speed, bookmark, sleep timer, "Previous" (1.3) and
  tabs for chapters, show notes (1.3), bookmarks with notes and what plays
  next; press and hold a button to see its name (1.3)
- **Video podcasts** (1.3): picture on the episode page, full screen,
  "sound only"; audio and video versions of a feed
  (`podcast:alternateEnclosure`) – then "sound only" switches to the audio
  version and saves data –, HLS streams; a question before streaming over
  mobile data; video files in `~/Videos/Podcasts/<Podcast>/`
- **Sorting** of the podcast list (1.3): alphabetical, newest episode, last
  subscribed, most unplayed; press and hold the skip buttons for 1 min steps;
  mark everything as played (all or all but the newest per podcast); the
  global speed in the settings; a playlist button in every episode row
- **New episodes** (1.4): "New" – what came with the updates – and "All
  unplayed"; set an episode aside without marking it played, "Clear New";
  by date or grouped by podcast (groups fold and unfold); ➕ also downloads
  the episode; per podcast "Show in New episodes"
- **Downloads** (1.4): sorted by last downloaded, newest, oldest, podcast or
  largest first, the real size in every row; select several and delete them
  in one go; "Delete played" tile; archived downloads apart; optionally a
  swipe page of its own
- **Playlist** (1.4): sort (oldest, newest, shortest, last downloaded, by
  podcast, Smart Shuffle), "Keep sorted", pins for episodes moved by hand,
  auto-add per podcast (to the end or the front, with a limit)
- **Listening statistics** (1.4): a line on the Podcasts page ("7 days:
  3 h 20 min listened · 5 days in a row"); 7 days / 30 days / all – time
  listened and saved, course, a year of activity, days in a row, weekdays,
  records, folders, categories and a ranking of your podcasts
- **Share my podcasts** (1.4): one web page with your podcasts by folder,
  covers, latest episodes, an OPML file and search links – to send on or keep
- **New episodes, Podcasts, Playlist** (and optionally Discover and Downloads) as pages to swipe between (start page selectable)
- **Folders** for podcasts – collapsible, in the grid and the list, kept in OPML exports
- **Podcast search** through [Podcast Index](https://podcastindex.org) with
  details (description, categories, website), or add a feed address (checked
  before subscribing; an address in the clipboard is filled in; for a website
  without a feed the site's name is searched)
- **Share links to Sailcast** from the browser or other apps to add a podcast
- **Search on the phone** in your podcasts, episode titles (optionally the descriptions) and bookmarks
  ("Search"); new podcasts are found in "Discover"
- **Playlist** with drag sorting, "Now playing", "Continue listening" and "Recently finished"
- **Player** on the episode page with a labelled toolbar (speed, download,
  playlist, bookmark, sleep timer): chapters (Podlove and `podcast:chapters`),
  skip times; lock screen and headset buttons (chapters, episodes or skip)
  and a second cover button (next, skip, sleep timer or a bookmark); in
  landscape the player is a column on the right; share an episode link
  (optionally from the current position)
- **Bookmarks** with name and note (entered right when setting one) – places
  in an episode to come back to
- **Per podcast:** own speed, skip intro and outro, left out of the automatic
  update if wanted (also per folder), login for premium feeds
- **Downloads** with resume, only on Wi-Fi, automatic downloads of new
  episodes, clean-up of played downloads; kept in the app's folder or – for
  all podcasts or chosen ones – in `~/Music/Podcasts/<Podcast>/`
- **Archive** a podcast completely into `~/Music/Podcasts/<Podcast>/` (episodes,
  feed, cover, metadata) – readable without Sailcast, importable again
- **Sync** of subscriptions and listening state (Nextcloud GPodder Sync with
  sign-in in the browser, gpodder.net API and compatible servers such as
  oPodSync). Folders, bookmarks, the playlist and per-podcast settings stay on
  the phone (the sync APIs have no place for them)
- **Import/export:** OPML, gpodder-sailfish database and its downloaded
  files (copied or moved), Sailcast database backup
- **Automatic backup** of the database (daily or weekly) into Downloads and,
  with a Nextcloud sync account, into the Nextcloud; **restore** from either
  (the state before is kept and can be restored again)
- Season and episode numbers and `podcast:funding` links from the feed
- Broken feeds (HTML entities, bare `&`) are repaired; private feed tokens are
  hidden in messages

## Setting up the sync with Nextcloud

1. In your Nextcloud: install the app **GPodder Sync** (Apps → search
   "GPodder Sync").
2. In Sailcast: Settings → Synchronization → server type "Nextcloud", your
   server address → **"Sign in with the browser"**: confirm in the browser,
   Sailcast receives an app password and synchronizes. (Or enter user name and
   an app password from Nextcloud → Settings → Security by hand.)

The first sync takes over the subscriptions and listening states of the server
(nothing on the server is overwritten). AntennaPod can use the same account
(Settings → Synchronization → "Nextcloud").

## Archive and cloud backup with rclone (optional)

Backup of the archived episodes to the cloud and streaming from there are left
to [rclone](https://rclone.org) – Sailcast itself only copies its database
backup to the Nextcloud of the sync account.

1. Set up a remote once (Google Drive, Nextcloud via WebDAV, …): `rclone config`
2. Back up the archive: `rclone copy ~/Music/Podcasts <remote>:Podcast-Archive`
3. Stream from the cloud: run
   `rclone serve http <remote>:Podcast-Archive --addr 127.0.0.1:8080 --read-only`
   on the phone and set Settings → Downloads and storage → Cloud archive address to
   `http://127.0.0.1:8080/`. Sailcast plays an episode from the local file, the
   original address or – if both are gone – from the cloud archive.

## Building

**App:** open `harbour-sailcast.pro` in the Sailfish SDK (Qt Creator), or build
release packages with `sfdk build` (with `-c no-fix-version`, otherwise sfdk
takes the version from the git tag instead of the spec).

**Podcast search key:** the search needs a Podcast Index API key (free at
[api.podcastindex.org](https://api.podcastindex.org)). Copy
`podcastindex.pri.example` to `podcastindex.pri` and fill in key and secret
(the secret hex-encoded, see the file). Without it the app builds, only the
search is not available. Never publish `podcastindex.pri`.

**Test tool on the desktop** (Arch/CachyOS: `sudo pacman -S qt5-base`):

```
cd cli
qmake-qt5
make -j$(nproc)
./sailcast-cli --help
```

## Structure

| Folder | Content |
|---|---|
| `core/` | libsailcast: database, feed parser and updater, OPML, importers, sync, downloads, archive, search. Only QtCore, QtNetwork, QtSql. |
| `cli/` | `sailcast-cli`, a desktop tool to test the core. Not part of the package. |
| `src/` | App start-up, `AppCore` (the core for QML), list models, image cache, Sailfish-specific helpers. |
| `qml/` | Silica user interface and player. |
| `testdata/` | Sample feeds for the tests. Not part of the package. |

Design decisions: [`DESIGN.md`](DESIGN.md); changes:
[`CHANGELOG.md`](CHANGELOG.md).

## Contributing

Pull requests are welcome – thank you to everyone who already sent one (the French translation, the first fixes).

- **Translations:** the texts are Qt `.ts` files in `translations/` (German and French exist). A translation does not have to be complete; texts without a translation stay English.
- **Fixes and small improvements:** just open a pull request and say in a few words what it changes and on which device you tried it.
- **Larger features:** please open an issue first, so we can talk about it before you spend time on it. Sailcast has a clear idea of how pages and settings are laid out ([`DESIGN.md`](DESIGN.md)), and I would rather agree on the direction early than turn down finished work.
- **How the project is made:** Sailcast is developed with the assistance of an AI model (Claude by Anthropic). I decide what goes in, review every change and use the app every day. Contributions are reviewed the same way, whoever or whatever wrote them.

## Feedback and problems

- **Sailfish OS forum:** [the Sailcast thread](https://forum.sailfishos.org/t/sailcast-podcast-client-with-podcast-index-integration/35669)
- **GitHub:** [issues](https://github.com/t-sappl/harbour-sailcast/issues)
- **E-mail:** sailcast@proton.me

When something goes wrong (from 1.5): Settings → About → **Show log**. The page shows the short log of what the player and the updates did, only for finding errors – it stays on the phone, nothing is sent unless you share it. You can read and edit it before you share or save it. Passwords and tokens in web addresses and e-mail addresses are masked as far as they can be recognised.

## Privacy

See [`PRIVACY.md`](PRIVACY.md).

## License

GPL-3.0-or-later, see [`LICENSE`](LICENSE). © 2026 Thomas Sappl.
