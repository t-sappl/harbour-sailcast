#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Device test for "gpodder-sailfish" (build 422): puts gPodder's downloaded
# files where Sailcast may look (cases A-F), saves and restores Sailcast's
# database around a test, and checks the result against gPodder's database.
#
# Runs ON THE PHONE in BusyBox sh (sqlite3 is there). From the PC:
#   ssh -i ~/.ssh/qtc_id defaultuser@jp26 'sh -s -- <command> [args]' < tools/gpodder-device-test.sh
# Nothing here touches gPodder's own folder (it is only read, and only by
# this script: Sailcast may not read it). Folder names that start with "-"
# (e.g. "-Literatur wird Oper-") are always passed with their full path or
# after "--".
#
#   status                  where everything is, whether the app runs, the card
#   snapshot                saves Sailcast's database (the app must be closed)
#   setup <A|B|C|D|E|F>    A copy in ~/Downloads/gpodder
#                           B flat in ~/Music (files directly in the folder)
#                           C deeper than three levels (~/Downloads/x/y/z/w/gpodder)
#                           D as A, but one podcast folder missing and one file cut short
#                           E the same files in ~/Downloads/gpodder and on the card
#                           F only on the card (needs a card)
#   check [copy|move]       every gPodder download (state 1): in Sailcast, file there
#                           with its size, "keep" taken over; copy: a source file is
#                           still there, move: none is
#   restore                 removes the files Sailcast took over since the snapshot,
#                           puts the snapshot database back, removes the test copies
#   cleanup                 removes the test copies only (setup, nothing else)
#
# The usual round: close Sailcast; snapshot; setup A; open Sailcast, import
# the database and take the files over (by hand); close it; check copy;
# restore. The copies of "setup" are listed in $STATE/created.txt.

set -u

GP="$HOME/.local/share/harbour-org.gpodder.sailfish"
GDB="${GPODDER_DB:-$HOME/Downloads/Database.minidb}"
APPDIR="$HOME/.local/share/harbour-sailcast/harbour-sailcast"
SDB="$APPDIR/sailcast.db"
STATE="$HOME/.cache/gpodder-device-test"
TAB="$(printf '\t')"

say() { printf '%s\n' "$*"; }
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

app_running() { pidof harbour-sailcast >/dev/null 2>&1; }

card_path() {
    for d in /run/media/*/*; do
        [ -d "$d" ] && { printf '%s' "$d"; return 0; }
    done
    return 1
}

# The podcast folders of gPodder: every folder directly in its data folder
podcast_dirs() {
    for d in "$GP"/*/; do
        [ -d "$d" ] && printf '%s\n' "${d%/}"
    done
}

remember() { mkdir -p "$STATE"; printf '%s\n' "$1" >> "$STATE/created.txt"; }

# A copy of every podcast folder below $1 (created fresh, never into an existing folder)
copy_folders() {
    base="$1"
    [ -e "$base" ] && die "$base exists already - run cleanup first"
    mkdir -p -- "$base" || die "cannot create $base"
    remember "$base"
    podcast_dirs | while IFS= read -r d; do
        cp -r -- "$d" "$base/" || say "WARNING: copy of $d failed"
    done
}

cmd_status() {
    say "gPodder folder : $GP $( [ -d "$GP" ] && echo '(there)' || echo '(NOT there)')"
    say "gPodder DB     : $GDB $( [ -s "$GDB" ] && echo "($(wc -c < "$GDB") bytes)" || echo '(NOT there or empty)')"
    say "Sailcast DB    : $SDB $( [ -s "$SDB" ] && echo "($(wc -c < "$SDB") bytes)" || echo '(NOT there)')"
    say "Sailcast runs  : $(app_running && echo yes || echo no)"
    say "Card           : $(card_path || echo none)"
    say "Podcast folders in gPodder's folder: $(podcast_dirs | wc -l)"
    [ -s "$STATE/created.txt" ] && { say "Test copies:"; sed 's/^/  /' "$STATE/created.txt"; }
    [ -d "$STATE/snapshot" ] && say "Snapshot       : $STATE/snapshot ($(ls "$STATE/snapshot" | tr '\n' ' '))"
    return 0
}

cmd_snapshot() {
    app_running && die "Sailcast is running - close it first"
    [ -s "$SDB" ] || die "no Sailcast database at $SDB"
    rm -rf -- "$STATE/snapshot"
    mkdir -p "$STATE/snapshot" || die "cannot create $STATE/snapshot"
    for f in "$SDB" "$SDB-wal" "$SDB-shm"; do
        [ -e "$f" ] && cp -- "$f" "$STATE/snapshot/"
    done
    say "Snapshot saved: $(ls "$STATE/snapshot" | tr '\n' ' ')"
}

cmd_setup() {
    case "${1:-}" in
    A)
        copy_folders "$HOME/Downloads/gpodder"
        ;;
    B)
        # Flat: the files directly in ~/Music (found through the file name alone)
        mkdir -p "$STATE"
        podcast_dirs | while IFS= read -r d; do
            for f in "$d"/*; do
                [ -f "$f" ] || continue
                t="$HOME/Music/$(basename -- "$f")"
                [ -e "$t" ] && continue
                cp -- "$f" "$t" && remember "$t"
            done
        done
        ;;
    C)
        [ -e "$HOME/Downloads/dd1" ] && die "$HOME/Downloads/dd1 exists already - run cleanup first"
        remember "$HOME/Downloads/dd1"      # the parents belong to the test too (new, so removed whole)
        copy_folders "$HOME/Downloads/dd1/dd2/dd3/dd4/gpodder"
        ;;
    D)
        copy_folders "$HOME/Downloads/gpodder"
        # one podcast folder missing completely, one file cut short (size differs)
        first=$(ls "$HOME/Downloads/gpodder" | head -n 1)
        [ -n "$first" ] && rm -rf -- "$HOME/Downloads/gpodder/$first" && say "left out: $first"
        cut=$(find "$HOME/Downloads/gpodder" -type f | head -n 1)
        if [ -n "$cut" ]; then
            head -c 1000 -- "$cut" > "$cut.cut" && mv -f -- "$cut.cut" "$cut" && say "cut short: $cut"
        fi
        ;;
    E)
        card=$(card_path) || die "no card"
        copy_folders "$HOME/Downloads/gpodder"
        copy_folders "$card/gpodder"
        ;;
    F)
        card=$(card_path) || die "no card"
        copy_folders "$card/gpodder"
        ;;
    *)
        die "setup A|B|C|D|E|F"
        ;;
    esac
    say "Done. Test copies:"
    sed 's/^/  /' "$STATE/created.txt"
}

# What the test made, removed; parents only if they are empty now
cmd_cleanup() {
    [ -s "$STATE/created.txt" ] || { say "No test copies."; return 0; }
    sort -r "$STATE/created.txt" | while IFS= read -r p; do
        if [ -d "$p" ] && [ ! -L "$p" ]; then
            rm -rf -- "$p"
        else
            rm -f -- "$p"
        fi
    done
    rm -f -- "$STATE/created.txt"
    say "Test copies removed."
}

cmd_restore() {
    app_running && die "Sailcast is running - close it first"
    [ -s "$STATE/snapshot/sailcast.db" ] || die "no snapshot (run snapshot first)"
    # Files Sailcast took over since: in the database now, not in the snapshot
    if [ -s "$SDB" ]; then
        sqlite3 -readonly "$SDB" "ATTACH '$STATE/snapshot/sailcast.db' AS snap;
            SELECT download_path FROM main.episodes WHERE download_state = 2 AND download_path <> ''
              AND download_path NOT IN (SELECT download_path FROM snap.episodes WHERE download_state = 2);" \
            > "$STATE/new-files.txt" || die "cannot compare with the snapshot - nothing restored"
        n=0
        while IFS= read -r f; do
            [ -n "$f" ] || continue
            if [ -f "$f" ]; then
                rm -f -- "$f" && n=$((n + 1))
            fi
        done < "$STATE/new-files.txt"
        say "Removed $n files taken over since the snapshot"
        # their folders, when empty (never the roots)
        while IFS= read -r f; do
            d=$(dirname -- "$f")
            case "$d" in
            "$HOME/Downloads"|"$HOME/Music"|"$HOME/Videos"|"$HOME/Music/Podcasts"|"$HOME/Videos/Podcasts"|"/"|"") ;;
            *) rmdir -- "$d" 2>/dev/null ;;
            esac
        done < "$STATE/new-files.txt"
    fi
    rm -f -- "$SDB" "$SDB-wal" "$SDB-shm"
    for f in "$STATE"/snapshot/*; do
        cp -- "$f" "$APPDIR/"
    done
    say "Sailcast database restored from the snapshot"
    cmd_cleanup
}

cmd_check() {
    mode="${1:-copy}"
    [ -s "$GDB" ] || die "no gPodder database at $GDB (GPODDER_DB=... to name another)"
    [ -s "$SDB" ] || die "no Sailcast database at $SDB"
    mkdir -p "$STATE"
    # gPodder's downloads (state 1): podcast address, guid (or address), file name, size, keep
    sqlite3 -readonly -separator "$TAB" "$GDB" \
        "SELECT p.url, CASE WHEN COALESCE(e.guid,'') = '' THEN e.url ELSE e.guid END,
                e.download_filename, COALESCE(e.file_size,0), COALESCE(e.archive,0)
         FROM PodcastEpisode e JOIN PodcastChannel p ON p.id = e.podcast_id
         WHERE e.state = 1 AND COALESCE(e.download_filename,'') <> ''" > "$STATE/g.tsv" \
        || die "cannot read gPodder's database"
    total=$(wc -l < "$STATE/g.tsv")
    sqlite3 -readonly -separator "$TAB" "$SDB" <<EOF > "$STATE/s.tsv" || die "cannot read Sailcast's database"
CREATE TEMP TABLE g (url TEXT, guid TEXT, fname TEXT, size INTEGER, keep INTEGER);
.mode tabs
.import $STATE/g.tsv g
SELECT g.fname, g.size, g.keep, COALESCE(e.download_state, -1), COALESCE(e.download_path, ''),
       COALESCE(e.archive_file, '')
FROM g LEFT JOIN podcasts p ON p.url = g.url
       LEFT JOIN episodes e ON e.podcast_id = p.id AND e.guid = g.guid;
EOF
    unknown=0; notdl=0; nofile=0; sizediff=0; ok=0; nokeep=0; keepn=0
    srcleft=0; srcgone=0
    while IFS="$TAB" read -r fname gsize gkeep state path archive; do
        if [ "$state" = "-1" ]; then
            unknown=$((unknown + 1)); continue
        fi
        if [ "$state" != "2" ]; then
            notdl=$((notdl + 1)); say "NOT TAKEN OVER : $fname"; continue
        fi
        if [ ! -f "$path" ]; then
            nofile=$((nofile + 1)); say "FILE MISSING  : $path"; continue
        fi
        size=$(wc -c < "$path")
        if [ "${gsize:-0}" -gt 0 ] && [ "$size" != "$gsize" ]; then
            sizediff=$((sizediff + 1)); say "size differs  : $fname ($size, gPodder noted $gsize)"
        fi
        ok=$((ok + 1))
        if [ "${gkeep:-0}" = "1" ]; then
            keepn=$((keepn + 1))
            [ -n "$archive" ] || { nokeep=$((nokeep + 1)); say "NOT KEPT      : $fname"; }
        fi
        # a source: a test copy with the same name still there?
        found=0
        if [ -s "$STATE/created.txt" ]; then
            while IFS= read -r c; do
                if [ -f "$c" ]; then
                    [ "$(basename -- "$c")" = "$fname" ] && found=1
                elif [ -d "$c" ] && [ -n "$(find "$c" -name "$fname" -type f 2>/dev/null | head -n 1)" ]; then
                    found=1
                fi
                [ "$found" = 1 ] && break
            done < "$STATE/created.txt"
        fi
        if [ "$found" = 1 ]; then srcleft=$((srcleft + 1)); else srcgone=$((srcgone + 1)); fi
    done < "$STATE/s.tsv"
    say "gPodder downloads : $total"
    say "  taken over, file there : $ok"
    say "  not in Sailcast        : $unknown (podcast or episode not imported)"
    say "  not taken over         : $notdl"
    say "  file missing           : $nofile"
    say "  size differs           : $sizediff"
    say "  kept in gPodder        : $keepn, not kept in Sailcast: $nokeep"
    bad=$((notdl + nofile + nokeep))
    if [ ! -s "$STATE/created.txt" ]; then
        say "  sources: not checked (no test copies made by 'setup')"
    else
        case "$mode" in
        copy) say "  a source is still there: $srcleft, gone: $srcgone (copy: expect gone = 0 for the test copies)" ;;
        move) say "  a source is still there: $srcleft (move: expect 0), gone: $srcgone" ;;
        esac
        if [ "$mode" = "copy" ] && [ "$srcgone" -gt 0 ]; then bad=$((bad + srcgone)); fi
        if [ "$mode" = "move" ] && [ "$srcleft" -gt 0 ]; then bad=$((bad + srcleft)); fi
    fi
    [ "$bad" -eq 0 ] && say "RESULT: ok" || { say "RESULT: $bad problems (see above; unknown/size differs are expected in cases B-F and D)"; return 1; }
}

cmd="${1:-}"
[ $# -gt 0 ] && shift
case "$cmd" in
status)   cmd_status ;;
snapshot) cmd_snapshot ;;
setup)    cmd_setup "$@" ;;
check)    cmd_check "$@" ;;
restore)  cmd_restore ;;
cleanup)  cmd_cleanup ;;
*)        sed -n '4,31p' "$0" 2>/dev/null | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
