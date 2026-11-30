#!/bin/sh
# Collect the relevant Sailcast log lines since a start time (device, Fish/BusyBox safe).
# Usage: sh testlog.sh "HH:MM"   (lines start with yyyy-MM-dd HH:MM:SS; omit to show the last 200 lines)
LOG=/home/defaultuser/.local/share/harbour-sailcast/harbour-sailcast/sailcast.log
START="$1"
if [ -n "$START" ]; then
  awk -v s="$START" '{ t=substr($0,12,5); if (t>=s) print }' "$LOG"
else
  tail -n 200 "$LOG"
fi | grep -iE 'TIMING|ui blocked|player|download|card|rescan|unsubscrib|network|move' | tail -n 120
# (401b) A crash leaves no line in the app log: the kernel's segfault and
# signal lines (dmesg may need devel-su; then run "devel-su dmesg | tail -60")
echo "--- kernel (segfaults, signals) ---"
if OUT=$(dmesg 2>/dev/null); then
  echo "$OUT" | grep -iE 'segfault|harbour-sailcas|sailcast|traps:|general protection|killed process|out of memory' | tail -n 20
else
  echo "dmesg not readable as this user - run: devel-su dmesg | grep -iE 'segfault|sailcas|traps:' | tail -20"
fi
