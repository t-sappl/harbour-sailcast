# Sailcast

Podcast app for Sailfish OS with a native C++ core, for audio and **video
podcasts**. **Discover** new podcasts –
suggestions for you, trending and new shows, categories and similar podcasts
(from [Podcast Index](https://podcastindex.org) and [fyyd](https://fyyd.de)) –
and listen before subscribing. Sailcast also plays your own audiobooks and
lectures from a folder. Subscriptions and the listening state are
synchronized with other podcast apps (e.g. AntennaPod on Android) through a
Nextcloud with the app **GPodder Sync** or a gpodder.net compatible server.
<p>
<img src="screenshots/podcasts-folders.png" width="19%" alt="Podcasts in folders, with a mark for new episodes">
<img src="screenshots/new-episodes.png" width="19%" alt="New episodes sorted by date">
<img src="screenshots/playlist.png" width="19%" alt="Playlist page with own lists">
<img src="screenshots/book-page.png" width="19%" alt="Audiobook with progress and its files">
<img src="screenshots/episode-page.png" width="19%" alt="Episode page with the player and the transcript link">
</p>
<p>
<img src="screenshots/transcript.png" width="19%" alt="Transcript that follows the playback, with a bookmark">
<img src="screenshots/podcast-page.png" width="19%" alt="Podcast page grouped by season, showing only unplayed">
<img src="screenshots/overview.png" width="19%" alt="My year in podcasts as a picture">
<img src="screenshots/player-bar.png" width="19%" alt="Expanded player bar with chapters and sleep timer">
<img src="screenshots/discover.png" width="19%" alt="Discover: For you">
</p>
<details>
<summary>More screenshots</summary>
<p>
<img src="screenshots/saved.png" width="19%" alt="Saved: bookmarks with notes and quotes">
<img src="screenshots/tasks.png" width="19%" alt="Downloads and storage: What would you like to do?">
<img src="screenshots/statistics.png" width="19%" alt="Listening statistics">
<img src="screenshots/downloads.png" width="19%" alt="Downloads grouped by location">
<img src="screenshots/add-podcast.png" width="19%" alt="Add podcast: folder suggestion, listen without subscribing, statistics">
</p>
<p>
<img src="screenshots/video.png" width="19%" alt="Video podcast on the episode page">
<img src="screenshots/lock-screen.png" width="19%" alt="Lock screen with chapter and cover">
<img src="screenshots/share-podcast.png" width="19%" alt="Share a podcast as text, web page or OPML file">
<img src="screenshots/shared-webpage.png" width="19%" alt="Shared web page of a podcast">
</p>
<p>
<img src="screenshots/landscape.png" width="58%" alt="Landscape with the player column">
</p>
</details>

## Install and update

The easiest way is [Harpoon](https://github.com/JuhaniLehtimaeki/Harpoon),
which installs apps straight from their releases and keeps them up to date. In
Harpoon, choose "Add app" and scan this code, or enter
`https://github.com/t-sappl/harbour-sailcast`.

<img src="screenshots/add-to-harpoon.png" alt="QR code to add Sailcast to Harpoon" width="180">

Sailcast is also in
[SailfishOS:Chum](https://sailfishos-chum.github.io/apps/harbour-sailcast/):
install it with the Chum app; updates come through Chum.
**Until 1.9, the Chum build has no search by name (enter the feed address
instead).**

Take updates from one place only, Harpoon or Chum, so the two do not replace
each other's package.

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

New in 1.8: your year in podcasts, audiobooks and lectures from a folder,
transcripts, own lists, "Saved" with export, moving to a new phone.

### Discover and subscribe

- **Discover:** "For you" (suggestions from what you really listen to, each
  with the reason), "Trending" from Podcast Index and fyyd, "New" (first
  episodes of new German-language podcasts and trailers of new
  English-language shows), categories, similar podcasts and "My interests"
- **Search and add:** search Podcast Index, paste a feed or website address,
  or share a link to Sailcast from the browser or another app
- **Listen without subscribing:** play the latest episodes or browse all of
  them first; shared episode links play from the shared time

### Listen

- **Player:** chapters (from the feed or the show notes, in your own files
  from their tags), skip times, speed, sleep timer (also starting by itself), bookmarks, lock screen
  and headset buttons; in landscape the player is a column on the right
- **Player bar:** swipe up to open it, with position bar and tabs for
  chapters, show notes, bookmarks and what plays next
- **Video podcasts:** picture on the episode page or full screen, "sound
  only", audio and video versions of a feed, HLS streams
- **Transcripts:** read along, tap a paragraph to play from there, search in
  all of them, add your own
- **Car screen:** with Sailplay, the episodes are on the car screen
  ([`sailplay-sdk`](sailplay-sdk/README.md))

### Your own audio files

- **Audiobooks and lectures from a folder:** add a folder on the phone or the
  memory card; each subfolder becomes an audiobook with cover, progress and
  "Continue listening", played file by file
- **Recordings as a podcast:** the same folders can be added as podcast
  episodes, sorted by date
- **Read only:** your files are never changed, moved or deleted, and nothing
  about them is synchronized or shared

### Organize

- **Folders:** for podcasts, collapsible, in the grid and the list
- **New episodes:** what came with the updates, or everything unplayed; by
  date or grouped by podcast; hide the podcasts you do not want there
- **Playlist:** sort it, keep it sorted, pin episodes, fill it automatically
  per podcast, "Download all"
- **Own lists:** filled by hand or by rules (podcasts, folders, words)
- **Saved:** favorites and bookmarks (with name and note) with folders and
  search, exported as a text file and imported again
- **Search on the phone:** podcasts, episodes, descriptions, bookmarks and
  transcripts
- **Per podcast:** speed, skip intro and outro, automatic update, login for
  premium feeds, "Podcast has ended"

### Downloads and storage

- **Downloads:** resumable, only on Wi-Fi if wanted, automatic downloads of
  new episodes, automatic clean-up that shows what it will delete and when
- **Where they are:** the app's folder, the Music folder or the memory card,
  for all podcasts or one; move them later, change the card, keep single
  episodes for good
- **Other players:** playlists and covers in the podcast folders
- **Archive:** a podcast completely (episodes, feed, cover, metadata),
  readable without Sailcast and importable again

### Sync, backup and moving

- **Sync:** subscriptions and listening state with Nextcloud GPodder Sync or
  gpodder.net compatible servers (folders, bookmarks, the playlist and
  per-podcast settings stay on the phone)
- **Backup:** automatic (daily or weekly), into Downloads and into the
  Nextcloud; restore from either
- **New phone:** a guided way with a memory card
- **Import:** OPML, gpodder-sailfish (also its downloaded files), Podcatcher
  and PodQast

### Sharing and statistics

- **Listening statistics:** time listened and saved, a year of activity, days
  in a row, records and a ranking of your podcasts
- **Your year in podcasts:** your listening at a glance, as a picture to share
  or as a web page
- **Share:** all podcasts, one podcast or a folder as a web page, a text or an
  OPML list; episodes, bookmarks and passages with links

Sailcast speaks English, German and French.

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
- **How the project is made:** Sailcast is developed with the assistance of an AI model (Claude by Anthropic). I decide what goes in, specify and review every change and use the app every day. Contributions are reviewed the same way, whoever or whatever wrote them.

## Feedback and problems

- **Sailfish OS forum:** [the Sailcast thread](https://forum.sailfishos.org/t/sailcast-podcast-client-with-podcast-index-integration/35669)
- **GitHub:** [issues](https://github.com/t-sappl/harbour-sailcast/issues)
- **E-mail:** sailcast@proton.me

When something goes wrong (from 1.5): Settings → About → **Show log**. The page shows the short log of what the player and the updates did, only for finding errors – it stays on the phone, nothing is sent unless you share it. You can read and edit it before you share or save it. Passwords and tokens in web addresses and e-mail addresses are masked as far as they can be recognised.

## Privacy

See [`PRIVACY.md`](PRIVACY.md).

## License

GPL-3.0-or-later, see [`LICENSE`](LICENSE). © 2026 Thomas Sappl.

Contains [TagLib](https://taglib.org) 2.3.2 (LGPL 2.1 or MPL 1.1) and [utfcpp](https://github.com/nemtrif/utfcpp)
(Boost Software License), linked statically and unchanged; sources and licenses are in
[`3rdparty/taglib`](3rdparty/taglib).
