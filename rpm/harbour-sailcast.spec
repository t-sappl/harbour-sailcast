# SPDX-License-Identifier: GPL-3.0-or-later
Name:       harbour-sailcast

Summary:    Podcast player for Sailfish OS
Version:    1.8.2
Release:    1
License:    GPL-3.0-or-later
Source0:    %{name}-%{version}.tar.bz2

# Unversioned on purpose: Harbour only allows unversioned Requires
Requires:   sailfishsilica-qt5
# No Requires for the QtSql SQLite driver: not allowed in Harbour (55), and
# it is part of every Sailfish OS installation (as in Sailfeed)
Requires:   qt5-qtmultimedia
# QML module QtMultimedia (MediaPlayer for playback)
Requires:   qt5-qtdeclarative-import-multimedia
# Lock screen and headset controls (Amber.Mpris): required, so the package
# manager installs it with the app (37, as in Sailwave - with Recommends
# users without amber-mpris had no lock screen controls). The QML side
# still loads it through a Loader.
Requires:   qml(Amber.Mpris)
BuildRequires:  pkgconfig(sailfishapp) >= 1.0.2
BuildRequires:  pkgconfig(Qt5Core)
BuildRequires:  pkgconfig(Qt5Qml)
BuildRequires:  pkgconfig(Qt5Quick)
BuildRequires:  pkgconfig(Qt5Network)
BuildRequires:  pkgconfig(Qt5DBus)
BuildRequires:  pkgconfig(Qt5Sql)
BuildRequires:  pkgconfig(Qt5Multimedia)
BuildRequires:  pkgconfig(sailfishsecrets)
BuildRequires:  pkgconfig(zlib)
BuildRequires:  desktop-file-utils
# lrelease for the translations (CONFIG += sailfishapp_i18n)
BuildRequires:  qt5-qttools-linguist

# (350) Jolla Store build: rpmbuild --with store (no app update, see
# CONFIG(store) in harbour-sailcast.pro)
%bcond_with store

%description
Sailcast is a podcast player for Sailfish OS with a native C++ core and
gpodder.net-compatible synchronization of subscriptions and playback state.
%if "%{?vendor}" == "chum"
PackageName: Sailcast
PackagerName: Thomas Sappl
DeveloperName: Thomas Sappl
Type: desktop-application
Categories:
 - Audio
 - Music
PackageIcon: https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/icons/172x172/harbour-sailcast.png
Screenshots:
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/new-episodes.png
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/playlist.png
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/book-page.png
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/episode-page.png
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/podcast-page.png
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/overview.png
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/player-bar.png
 - https://raw.githubusercontent.com/t-sappl/harbour-sailcast/main/screenshots/discover.png
Url:
 Homepage: https://github.com/t-sappl/harbour-sailcast
 Bugtracker: https://github.com/t-sappl/harbour-sailcast/issues
AIRating: V
AINote: Developed by Thomas Sappl together with Claude (Anthropic) - analysis, design, code, reviews and tests.
Custom:
 Repo: https://github.com/t-sappl/harbour-sailcast
%endif

%prep
%setup -q -n %{name}-%{version}

%build
# (Chum, 16 Dec 2026) The Chum build updates through Chum: like the Jolla
# Store build without the app update from GitHub (CONFIG(store) removes
# only that)
%if "%{?vendor}" == "chum"
%qmake5 CONFIG+=store
%else
%qmake5 %{?with_store:CONFIG+=store}
%endif
make %{?_smp_mflags}

%install
rm -rf %{buildroot}
%qmake5_install

desktop-file-install --delete-original \
  --dir %{buildroot}%{_datadir}/applications \
   %{buildroot}%{_datadir}/applications/*.desktop

%files
%defattr(-,root,root,-)
%{_bindir}/%{name}
%{_datadir}/%{name}
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/*/apps/%{name}.png

%changelog
* Sun Dec 27 2026 Thomas Sappl <sailcast@proton.me> - 1.8.2-1
- "Select ..." for several episodes, list entries, favorites and
  bookmarks; keep a podcast's downloads automatically; delete all
  bookmarks of an episode or podcast; countdown on the entry
- No more freezes while downloading to a slow memory card or deleting
  many downloads; a second countdown no longer drops the first action

* Fri Dec 25 2026 Thomas Sappl <sailcast@proton.me> - 1.8.1-1
- Lists that fill themselves: minimum and maximum episode length, move
  matching episodes from the playlist, stop filling automatically,
  clearer preview; the page no longer jumps
- Podnews: no error while its list is missing; clearer server errors

* Fri Dec 25 2026 Thomas Sappl <sailcast@proton.me> - 1.8-1
- "My year in podcasts" overview; own lists, also ones that fill
  themselves; audiobooks and lectures from a folder; "Download all"
- Transcripts with search; a "Saved" page for favorites and bookmarks
  with export; move to a new phone; tasks for the memory card
- Packed backups that run in the background; kept episodes on a memory
  card are no longer deleted when unsubscribing; database version 24

* Fri Dec 18 2026 Thomas Sappl <sailcast@proton.me> - 1.7.3-1
- Import subscriptions, listening state and downloaded files from
  Podcatcher and PodQast; open an OPML list from the file manager, mail
  or chat; share a podcast or a folder as a web page or OPML list and
  share bookmarks; copy the feed address
- "Hide from New episodes" page and switch; a stream paused for more
  than 90 s is loaded again at once; pausing in the last seconds counts
  the episode as played only after five minutes
- Duplicate subscriptions are merged, old episodes delivered later are
  not new, the big export no longer stalls the app, import pages check
  their file; database version 19

* Thu Dec 10 2026 Thomas Sappl <sailcast@proton.me> - 1.7.2-1
- Copying a large podcast to the archive folder no longer freezes the
  app; the podcast settings show the step, the episodes done and a
  progress bar
- The empty playlist message no longer lies over "Recently finished"
- Countdowns before "Only the newest", switching the log off and
  removing an old memory card; restore from Nextcloud ends a stalled
  download; an episode streamed while the memory card was missing
  plays on from its file after a pause; fixes for resumed downloads,
  the gPodder import and the listening statistics

* Tue Dec 08 2026 Thomas Sappl <sailcast@proton.me> - 1.7.1-1
- Take over gPodder downloads (copy or move; "Keep played ones");
  grace period for taken-over files in the automatic clean-up
- Empty podcast folders are cleaned up; archive entries without files
  on "Where are my podcasts?"
- "Delete played" for the phone on the Downloads page
- System date and time formats; fixes for German, French and large fonts

* Sun Dec 06 2026 Thomas Sappl <sailcast@proton.me> - 1.7-1
- Chapters from the show notes; sleep timer that starts by itself in
  a time window ("On again" after stopping it) and can be extended by
  pressing play; car screen with Sailplay (wireless CarPlay for
  Sailfish OS) and progress bar on remote controls; cover with the new
  episodes and an update button; own page "Storage location" in
  the podcast settings; Music folder and archive folder apart.
  Fixes: encrypted memory cards (recognized, "Delete played" works),
  restore of another phone's backup, positions from older gpodder
  files, pages keep their place, clearer texts (German, French).

* Sun Nov 29 2026 Thomas Sappl <sailcast@proton.me> - 1.6-1
- Memory card as a download location (per podcast or for all, own
  folder on the card, a different card is never used without asking,
  entries of a card that is gone can be removed);
  "Where are my podcasts?"; move downloads between phone, Music
  folder and card; "Rescan folder" (also files copied in by hand);
  playlists and covers for other players; page for the automatic
  clean-up; "Stop keeping"; subscribe options; French; rebuilt video
  player.
  Fixes: files moved or deleted outside the app, freezes with
  "Download all", when unsubscribing and when a download finishes on
  the card, a clear message without a network.

* Fri Nov 20 2026 Thomas Sappl <sailcast@proton.me> - 1.5-1
- Sailcast checks once a day for a new version on GitHub and offers
  it on the About page (not in the Jolla Store build); version
  history on the About page; a log of what the player and the
  updates did (stays on the phone, can be switched off, "Replace
  names" for sharing); looser search in my podcasts; bookmark a
  chapter; feeds that could not be updated are named; Share my
  podcasts with a choice of podcasts; unsubscribing with downloads
  asks first and can keep them in Music.
  Fixes: an episode counted as played in the middle, the next
  playlist episode did not start with the screen locked, a moment
  of the beginning heard when resuming, switching between episodes.
  Privacy: recommendations from my subscriptions are off until
  switched on.

* Tue Nov 17 2026 Thomas Sappl <sailcast@proton.me> - 1.4.1-1
- Download filter on New episodes; a line with the podcasts hidden
  there and a page to choose them all at once; download symbol next
  to the size again; "Add to playlist without downloading"; hide a
  podcast from the listening statistics; a heard episode put back
  into the playlist becomes unplayed; folder choice as a page.
  Fixes: play after putting an episode back, Smart Shuffle and pins,
  waiting downloads, shared web page names only its podcasts, no
  login after a redirect to http, video archive, player bar on
  choice pages.
* Sun Nov 15 2026 Thomas Sappl <sailcast@proton.me> - 1.4-1
- New episodes rebuilt: "New" and "All unplayed", set an episode aside
  without marking it played, "Clear New", by date or grouped by podcast,
  the playlist button also downloads, per podcast "Show in New
  episodes". Downloads:
  sorting incl. largest first, real file size, select several and delete
  them in one go, "Delete played" tile, archived downloads apart,
  optionally a swipe page. Playlist: sort (incl. Smart Shuffle), keep
  sorted, pins, auto-add per podcast. Listening statistics: a line on
  the Podcasts page and a page with time listened and saved, course, a
  year of activity, days in a row, records, categories and a ranking.
  Share my podcasts: one web page with your podcasts, latest episodes
  and an OPML file. Settings regrouped into seven pages by purpose;
  shorter pull-down menus. Player: resumes correctly after a long pause,
  many fixes from two code reviews. Note: a backup made with 1.4 cannot
  be opened by 1.3.

* Fri Nov 06 2026 Thomas Sappl <sailcast@proton.me> - 1.3-1
- First release on OpenRepos.
  Video podcasts: picture on the episode page, full screen, "sound only",
  audio and video versions of a feed (podcast:alternateEnclosure), HLS
  streams, a question before streaming video over mobile data, video
  files in Videos/Podcasts.
  Easier to use: one consistent style for all buttons, an arrow on every
  row that opens a page, swipe the player bar up to open and down to
  close, names of the player buttons on press and hold, "Previous" in the
  player, show notes in the player, a playlist button in every episode
  row, the global speed in the settings, Downloads reachable from every
  main page, clearer wording throughout.
  Also: sort the podcast list, press and hold the skip buttons for 1 min
  steps, "Mark all as played ...", keep only the newest episode unplayed
  after subscribing, duplicate subscriptions merged.
  Fixed: the speed applies from the first second (next episode, video);
  an episode skipped in the middle keeps its position.

* Sun Nov 01 2026 Thomas Sappl <sailcast@proton.me> - 1.2-1
- Released on GitHub; the first version for OpenRepos and the Jolla
  Store (1.1 was only on GitHub).
  Discover: "For you" from what you listen to, trending, new German- and
  English-language podcasts, categories, similar podcasts, "My
  interests"; listen without subscribing, also shared episode links;
  podcast statistics, "About this podcast", long lists grouped by season
  or month; choose episodes to download or to mark as played/unplayed; a
  whole podcast into the playlist; expanded player bar with seeking,
  skip, speed and tabs for chapters, bookmarks and up next; playlist in
  the order you see it, skipped episodes in "Recently heard"; own name,
  automatic download, download location and clean-up per podcast;
  downloads in the Music folder, existing downloads moved along; search
  also in the descriptions; podcast:// links; hanging streams recovered;
  a smoother first start with first steps and one-time hints.

* Sat Oct 24 2026 Thomas Sappl <sailcast@proton.me> - 1.1-1
- Sailcast in the sharing menu ("Add podcast") for links and text; search
  on the device (podcasts, episode titles, bookmarks); website addresses
  checked for their podcast feed, links from Spotify, YouTube and other
  platforms search for the podcast, Apple Podcasts links by their id;
  share an episode (optionally from the current position); configurable
  lock screen, headset and cover buttons (sleep timer or bookmark on the
  cover); automatic database backup into Downloads and the Nextcloud,
  with restore; season and episode numbers, "Support the podcast";
  gpodder.net device choice for the sync group; name and note right when
  setting a bookmark; settings in sub-pages; setting "Sync and update
  together".
* Thu Oct 22 2026 Thomas Sappl <sailcast@proton.me> - 1.0-1
- First public release (source on GitHub): podcast search (Podcast Index)
  with a check of feed addresses, folders, playlist, player with chapters,
  bookmarks and sleep timer, per-podcast speed and intro/outro skipping,
  downloads, archive, lock screen, cover and headset controls, portrait
  and landscape, sync with Nextcloud GPodder Sync (browser sign-in) or a
  gpodder.net compatible server, OPML import and export, English and
  German.
* Fri Oct 09 2026 Thomas Sappl <sailcast@proton.me> - 0.1-1
- Stage 4a/4b: lists (new episodes, podcasts, playlist, episodes,
  episode page) and the player (mini player, player page, chapters,
  speed, sleep timer, lock screen controls).
* Tue Oct 06 2026 Thomas Sappl <sailcast@proton.me> - 0.1-1
- Stage 1: project skeleton, core library (database, feed parser and
  updater, OPML, gpodder-sailfish import), command line test tool.
