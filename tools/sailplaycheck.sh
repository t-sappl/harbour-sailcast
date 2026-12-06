#!/bin/sh
# (412) Is there anything new in Sailplay's SDK since the commit Sailcast
# uses? Reads only; changes nothing in Sailcast.
#   tools/sailplaycheck.sh [path to a Sailplay checkout]
# Default checkout: ../harbour-sailplay or ~/harbour-sailplay. The checkout is
# fetched first (git fetch --tags) - that is the only thing this script writes.
# Our pin is the commit named in sailplay-sdk/README.md.
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
pin=$(sed -n 's/.*`\([0-9a-f]\{40\}\)`.*/\1/p' "$here/sailplay-sdk/README.md" | head -n 1)
if [ -z "$pin" ]; then
    echo "No pinned commit found in sailplay-sdk/README.md" >&2
    exit 2
fi
repo=${1:-}
if [ -z "$repo" ]; then
    for candidate in "$here/../harbour-sailplay" "$HOME/harbour-sailplay"; do
        if [ -d "$candidate/.git" ]; then repo=$candidate; break; fi
    done
fi
if [ -z "$repo" ] || [ ! -d "$repo/.git" ]; then
    echo "No Sailplay checkout found. Clone https://github.com/0312birdzhang/harbour-sailplay" >&2
    echo "and run: tools/sailplaycheck.sh <path>" >&2
    exit 2
fi
git -C "$repo" fetch --tags --quiet 2>/dev/null || echo "(fetch failed - comparing with what is there)"
short=$(printf '%s' "$pin" | cut -c1-7)
echo "Pinned: $short; upstream: $(git -C "$repo" rev-parse --short origin/HEAD 2>/dev/null || git -C "$repo" rev-parse --short HEAD)"
echo
echo "== Commits touching sdk/ since the pin =="
log=$(git -C "$repo" log --oneline "$pin..origin/HEAD" -- sdk 2>/dev/null)
if [ -z "$log" ]; then
    echo "none - the SDK is unchanged."
else
    echo "$log"
    echo
    echo "== Files changed in sdk/ =="
    git -C "$repo" diff --stat "$pin" origin/HEAD -- sdk
    echo
    echo "== New or removed files in sdk/ =="
    git -C "$repo" diff --name-status "$pin" origin/HEAD -- sdk | grep -E '^(A|D|R)' || echo "none"
fi
echo
echo "== New tags =="
git -C "$repo" tag --sort=-creatordate | head -n 5
echo
echo "Capabilities in the header (Content1) now:"
git -C "$repo" show origin/HEAD:sdk/qt/sailplaycontent.h 2>/dev/null | grep -E 'hint|Hint|tab|Tab|queue|Queue|action|Action' | head -n 30
