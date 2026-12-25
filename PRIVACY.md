# Privacy

Sailcast has no account of its own, no tracking, no analytics and no
advertising. It contacts only the following servers:

- **The podcast feeds and media files you subscribe to** – to update feeds,
  play and download episodes, load chapters and cover images. These servers
  (and tracking services some podcasts route their media links through) see
  your IP address and the app's user agent, as with any podcast app.
- **The server of a transcript** – the podcast names the address in its feed;
  it is often another server than the one of the feed or the episode. It sees
  your IP address and the app's user agent; no cookies are kept. Transcripts
  are loaded when you tap "Load transcript" or start "Load missing
  transcripts", and by themselves as you choose in Settings → Downloads and
  storage: never, with downloaded episodes (the default), or for all new
  episodes. Searching in transcripts happens on the phone only.
- **Your sync server, if you set one up** (your Nextcloud with GPodder Sync,
  or a gpodder.net compatible server) – subscriptions and the listening state
  (which episode, position, played) are exchanged with it. With "Sign in with
  the browser" the Nextcloud login page opens in the browser, and your
  Nextcloud hands Sailcast an app password (Login Flow v2). Feed addresses
  are sent in full, including the personal token in the address of a premium
  feed (with gpodder.net that is a third-party server). Folders,
  bookmarks, the playlist and settings are not part of the sync.
- **Your Nextcloud, for the database backup** – only with a Nextcloud sync
  account and the switch "Back up to Nextcloud" (on by default): a copy of
  the app's database (subscriptions, listening state, listening statistics,
  playlist and own lists, folders, favorites, bookmarks, settings, your own
  transcripts, and loaded ones if you include them – no passwords) is packed
  and stored in the folder
  "Sailcast-Backups" of that account, the newest 5 of each phone are kept (a
  short random tag in the file name tells the phones apart). "Restore" reads
  them from there. Switch it off in Settings → Backup to keep the copies on
  the phone only. The copy holds the full feed addresses, including private
  tokens of premium feeds, and the user names of feed logins – keep the
  backups private (also those in Downloads and on the memory card).
- **Podcast Index (api.podcastindex.org)** – when you search for podcasts:
  the search term is sent. On the Discover page: the language and the
  category of trending podcasts, and your "More of this" keywords (as
  search terms).
- **fyyd (api.fyyd.de)** – on the Discover page: the language (most active
  podcasts), the category tree, and your "More of this" keywords (as search
  terms). Only if you switch on "Recommendations from my subscriptions" (off by default since 1.5,
  switch in "My interests"): the feed addresses of your 10 most listened
  podcasts, to find similar ones and the public collections they are in.
  Your listening history itself, the categories you weight and your "Never"
  keywords stay on the phone. Answers are kept for a day on the phone.
  "Similar podcasts" (podcast page, Add podcast) sends the address of that
  one podcast. The "New" tab asks for Hörsuppe's public list of first
  episodes and then for each listed podcast by its fyyd number – nothing
  about you.
- **Podnews (podnews.net)** – the "New" tab in English: Podnews' public list
  "New Podcasts" (trailers of new shows) is loaded, kept for 6 hours on the
  phone; for each show listed, Podcast Index is asked by the show's feed
  address (its categories and language) – nothing about you.
- **Your cloud archive address, if you set one** (e.g. a local rclone server).
- **GitHub (api.github.com, github.com)** – only in the version from GitHub
  (not in the Jolla Store version): at most once a day when Sailcast starts,
  it asks for the newest release of Sailcast, to tell you about a new
  version. GitHub sees your IP address and the app's user agent; nothing
  else is sent. "Download" loads the package from GitHub. Switch it off with
  "Check for updates" on the About page.

Sharing: nothing leaves the phone before you share it, and then only to the
app you choose in the Sailfish sharing menu. "Share" sends an episode's web
address (optionally with the position) – never the address of a private feed,
as far as Sailcast can recognize them.
A podcast, a folder, bookmarks or a part of a transcript can be shared as text;
it holds what you see in it: titles, your bookmark names and notes, web
addresses and, for a single podcast, its feed address.
"Share my podcasts" saves one web page to Downloads. You choose what goes into
it (episodes, bookmarks, listening statistics), private feeds are left out as far
as Sailcast can recognize them, and
the page is complete in itself: covers are part of the file, and opening it
contacts no server until a link on it is tapped; "Subscribe" on the page only
copies the feed address. The "Overview" (a web page or a picture of your
listening time and most listened podcasts) is made on the phone in the same way:
it is saved to Downloads and goes nowhere unless you share it. Private feeds and
podcasts you left out of the statistics do not appear in it, local folders are
not named. A link or text shared *to*
Sailcast stays on the phone until you search for it or check it as a feed
address.

Data stored on the phone: the database with subscriptions, episodes,
listening state and statistics, playlist and own lists, folders, favorites,
bookmarks and settings (in the app's data folder), transcripts loaded or added from a file of yours (also there), its
backups in
Downloads/Sailcast-Backups (with "Move to a new phone" also on the memory card,
if you choose that way), downloads and archive folders. "Save as file" puts
a copy of a transcript into Documents/Sailcast. The transcript of a kept or
archived episode is also written next to its audio file, on the memory card too; Sailcast only replaces
or removes a copy it wrote itself and nobody changed since. A transcript file of
your own is read only when you choose it. The permission "Documents" is only
used for saving and choosing transcripts and for folders you add.

Local podcasts and audiobooks: a folder of yours that you add (from the phone
or the memory card) is only read; its files are never changed, moved or deleted.
Titles, chapters and pictures are read from the files on the phone, nothing is
looked up on the internet. The names and paths of the files are in the database
and so in its backups (also the one in your Nextcloud). Paths are never in the
sync, in OPML or web page exports or in shared texts; a title can be the name
of the file or folder if the file has no title of its own, and then it appears
where titles do (shared bookmarks and transcript paragraphs, the export of
saved items, the log).

Passwords (sync account, feed logins) are kept in
Sailfish Secrets, never in the database, its backups or exports. OPML exports contain
the full feed addresses, including private tokens of premium feeds – keep
them private.

Log: Sailcast keeps a short log of what the player and the updates did
(About → "Show log"), only for finding errors. It stays on the phone and is
never sent anywhere by the app – only you can copy, save or share it, and you
see and can edit the exact text first. "Keep a log" (About) switches it off;
the log is deleted then and nothing is written until you switch it on again
(copies you saved or shared yourself are not affected). It can contain the names of podcasts
and episodes, names and paths of local files and the web addresses of feeds; passwords and tokens in web
addresses and e-mail addresses are masked. "Replace names" on that page turns
the names, folders and addresses of your podcasts and episodes into numbers
("Podcast #12", "Episode #345") and shortens other web addresses to
their domain, as far as Sailcast can recognize them – you see the result
and can still edit it before you share it.

Nothing is sent to the developer.

Contact: Thomas Sappl, sailcast@proton.me
