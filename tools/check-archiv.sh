#!/bin/sh
# (416b) Checks after a step of the archive / Music folder tests (device, BusyBox safe).
# Usage: sh check-archiv.sh                      state and invariants
#        sh check-archiv.sh 12875 /ArchivTest/    one more check: the download of episode
#                                                 12875 lies in a path containing /ArchivTest/
#        (any number of "id part" pairs; "none" as part = the episode has no download)
# Prints OK / FEHLER per line; the exit status is 1 if there is a FEHLER.
# It only reads: the database (sqlite3) and the file system.
DB=${DB:-/home/defaultuser/.local/share/harbour-sailcast/harbour-sailcast/sailcast.db}
BAD=0
ok() { echo "OK      $1"; }
bad() { echo "FEHLER  $1"; BAD=1; }
info() { echo "        $1"; }

q() { sqlite3 "$DB" "$1"; }

ARCH=$(q "select value from settings where key = 'archive.dir'")
[ -z "$ARCH" ] && ARCH=${MUSIC:-/home/defaultuser/Music/Podcasts}
MUSIC=${MUSIC:-/home/defaultuser/Music/Podcasts}
info "archive.dir   = $ARCH"
info "Music folder  = $MUSIC"
info "oldRoots      = $(q "select value from settings where key = 'archive.oldRoots'" | tr '\n' ' ')"

# 1. Every download has its file
MISSING=0
TMP=${TMPDIR:-/tmp}/check-archiv.$$
q "select id, download_path from episodes where download_path <> ''" > "$TMP"
while IFS='|' read -r id path; do
  if [ ! -f "$path" ]; then
    bad "episode $id: file is missing: $path"
    MISSING=1
  fi
done < "$TMP"
[ "$MISSING" = 0 ] && ok "all downloads have their file"

# 2. Where the downloads lie
TOTAL=$(q "select count(*) from episodes where download_path <> ''")
IN_MUSIC=$(q "select count(*) from episodes where download_path like '$MUSIC/%'")
IN_ARCH=0
if [ "$ARCH" != "$MUSIC" ]; then
  IN_ARCH=$(q "select count(*) from episodes where download_path like '$ARCH/%'")
fi
ON_CARD=$(q "select count(*) from episodes where download_path like '/run/media/%'")
info "downloads: $TOTAL = $IN_MUSIC Music folder, $IN_ARCH archive folder (phone), $ON_CARD card, $((TOTAL - IN_MUSIC - IN_ARCH - ON_CARD)) elsewhere"

# 3. Kept episodes (archive_file set) have their file; archive folders keep episodes.json
q "select id, podcast_id, download_path from episodes where archive_file <> '' and download_path <> ''" > "$TMP"
KEPT=0
while IFS='|' read -r id pod path; do
  KEPT=$((KEPT + 1))
  info "kept: episode $id (podcast $pod) at $path"
done < "$TMP"
info "kept or archived with a file: $KEPT"

q "select archive_folder from podcasts where archive_folder is not null and archive_folder <> ''" > "$TMP"
while IFS= read -r folder; do
  for root in "$ARCH"; do
    if [ -d "$root/$folder" ] && ls "$root/$folder" 2>/dev/null | grep -qiE '\.(mp3|m4a|ogg|opus|mp4)$'; then
      if [ ! -f "$root/$folder/episodes.json" ]; then
        bad "archive folder has audio but no episodes.json: $root/$folder"
      fi
    fi
  done
done < "$TMP"

# 4. The music folder name stays (416b): one name per podcast, the folder is there when it has files
q "select p.id, s.value from podcasts p join settings s on s.key = 'podcast.' || p.id || '.musicFolder'" > "$TMP"
while IFS='|' read -r id name; do
  n=$(q "select count(*) from episodes where podcast_id = $id and download_path like '$MUSIC/%'")
  if [ "$n" -gt 0 ]; then
    q "select download_path from episodes where podcast_id = $id and download_path like '$MUSIC/%'" | while IFS= read -r f; do
      case "$f" in
        "$MUSIC/$name/"*) ;;
        *) echo "FEHLER  podcast $id: Music download outside its saved folder \"$name\": $f" ;;
      esac
    done
  fi
done < "$TMP" > "$TMP.names"
if [ -s "$TMP.names" ]; then cat "$TMP.names"; BAD=1; else ok "Music downloads lie in the saved folder names"; fi

# 5. Asked checks: "id part"
while [ "$#" -ge 2 ]; do
  id=$1; part=$2; shift 2
  path=$(q "select download_path from episodes where id = $id")
  if [ "$part" = none ]; then
    [ -z "$path" ] && ok "episode $id has no download" || bad "episode $id has a download: $path"
  else
    case "$path" in
      *"$part"*) ok "episode $id lies in $part" ;;
      *) bad "episode $id: expected a path containing $part, found: ${path:-none}" ;;
    esac
  fi
done

rm -f "$TMP" "$TMP.names"
[ "$BAD" = 0 ] && echo "ALLES OK" || echo "ES GIBT FEHLER"
exit "$BAD"
