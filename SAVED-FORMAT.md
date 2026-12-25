# The Sailcast saved text file

Sailcast can write the Saved page (favorites and bookmarks) to a Markdown text file and read it back
(**Saved** → pulldown menu → **Export and import**). The file is meant to be read by people too, but
only the file made by **Save to Downloads folder** can be imported again: it carries hidden comment lines
that tell Sailcast which episode each entry belongs to. This page describes the format, so that
other tools (or you, by hand) can write a file Sailcast accepts.

The shared "reading" version (**Share …**) has no such lines and cannot be imported.

## Example

```markdown
# Sailcast – Saved – Dec 21, 2026

12 episodes · 8 favorites · 30 bookmarks
<!-- sailcast-export v=1 app=1.8 -->


## Radio
<!-- sailcast:folder kind=podcast -->

### Episode 12: The long one

Radio Show · Nov 3, 2026 · 1 h 12 min · ♥

https://radio.example.org/ep12
<!-- sailcast:ep f=425e578d3468cc94 g=e727b2da3956dada m=290afd3b4698f17a p=2026-11-03 fav=1766000000 bm=1766100000 -->

- 0:09:11 – Boot sequence
  > What they say here
  > is worth a second look.
- 0:32:11
  <!-- sailcast:quote -->
  > So the whole thing fits on a single floppy disk.
  >
  > — Ann · 0:32:08 · https://radio.example.org/ep12
```

## Lines

| Line | Meaning |
| --- | --- |
| `# Title` | Free text. Not used when reading. |
| `<!-- sailcast-export v=1 app=1.8 -->` | Format version `v` (this page: 1). A larger `v` is refused ("made by a newer version"). `read` after `v=1` marks the reading version. |
| `## Folder name` | A folder of the Saved page. |
| `<!-- sailcast:folder kind=… -->` | Directly after the `##` line. `kind` is `podcast` (a folder of the Podcasts page), `own` (an own folder of the Saved page) or `none` (no folder). |
| `### Episode title` | Starts an episode block (up to the next `###` or `##`). Needs exactly one `sailcast:ep` comment, otherwise the block is skipped. |
| `Podcast · date · duration · ♥` | For reading only. |
| `https://…` | A web link, for reading only. Never a media address. |
| `<!-- sailcast:ep … -->` | The keys of the episode, see below. |
| `- h:mm:ss – Name` | A bookmark of the episode: position, then an optional name. |
| `  > text` | A note of the bookmark above (one line per `>`; an empty line is `  >`). |
| `  <!-- sailcast:quote -->` | The `>` lines right after it are a quote from the transcript of the episode (paragraph, then speaker, time and web link), not a note. For reading only, see below. |

## Quotes from transcripts

With **With quotes from transcripts** the export adds the paragraph that is spoken at a bookmark, if a
transcript with times is on the phone and the note does not hold the paragraph already. The import
skips everything from the comment to the first line that does not begin with `>`; a note written
after an empty line counts again. The quote is made anew at the next export. Files without quotes are
read as before, and the format version is still 1: Sailcast versions before this addition take the
quote for a note.

## The keys of an episode

`<!-- sailcast:ep f=… g=… m=… p=… fav=… bm=… mv=1 -->`

| Key | Meaning |
| --- | --- |
| `f` | Hash of the podcast's feed address. |
| `g` | Hash of the episode's GUID. |
| `m` | Hash of the episode's media address. |
| `p` | Publication date, `YYYY-MM-DD` (helps to find an episode when the GUID changed). |
| `fav` | The episode is a favorite since this time (Unix seconds). Without it, the entry is not a favorite. |
| `bm` | Time of the newest bookmark (Unix seconds); the imported bookmarks of the episode get it. |
| `mv=1` | The episode was moved by hand into this folder. Only then the import puts it in the folder. |

At least one of `f`, `g`, `m` is needed. Sailcast looks for the episode in the podcasts with the
same `f`, there by `g`, then `m`, then title and date (`p`, two days either way). Last, a `g` alone is
accepted if it exists once on the phone and title or date fit. Episodes that are not found are
skipped; a podcast is never subscribed from a file.

## Hashes

Each hash is the first 16 hex digits of the SHA-256 of a text (UTF-8):

- `f`: the feed address without user name and password, with the scheme removed, `%xx` codes
  normalized, a slash at the end removed and everything in lower case.
- `g`: the GUID, trimmed.
- `m`: the media address without `?query` and `#fragment`, otherwise as `f`.

`tools/saved_hash.py` computes them (and a whole `ep` line):

```
python3 tools/saved_hash.py ep --feed https://feeds.example.org/radio/feed.xml \
    --guid "tag:example.org,2026:ep-12" --media "https://cdn.example.org/radio/ep12.mp3?token=abc" \
    --published 2026-11-03 --fav 1766000000
```

## What the import does

- A favorite is set if it is not set yet. A bookmark is new if the episode has none at the same
  second; an existing bookmark without a name or note gets them, nothing is overwritten or deleted.
- With `mv=1`, the episode goes into the folder of that name (an own folder is created if there is
  none, at most 100 per import) unless it has a folder of its own choice on this phone.
- Everything happens in one step: if anything fails, nothing is imported.
- The reader is tolerant: Windows line ends, a byte order mark, other list marks and dashes, extra
  spaces. Files must be UTF-8, at most 5 MB, 20 000 episodes and 100 000 bookmarks.

## Privacy

The file contains no feed addresses, no GUIDs and no media addresses, only their hashes, and no
links of private feeds. It does contain the titles, your notes and the times you saved things.
