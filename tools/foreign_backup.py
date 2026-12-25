#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turns a COPY of a Sailcast backup into one "of another phone" (464), to test the restore
of a move with a single phone: other user name in all paths, no installation id.

    python3 tools/foreign_backup.py sailcast-2026-12-21.db foreign.db [old user] [new user]

Default: defaultuser -> nemo. The input is never changed.
"""
import os
import shutil
import sqlite3
import sys


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    source, target = sys.argv[1], sys.argv[2]
    old = sys.argv[3] if len(sys.argv) > 3 else "defaultuser"
    new = sys.argv[4] if len(sys.argv) > 4 else "nemo"
    if os.path.exists(target):
        sys.exit("%s exists already" % target)
    shutil.copyfile(source, target)
    db = sqlite3.connect(target)
    changed = 0
    for parent in ("/home/", "/run/media/"):
        a, b = parent + old + "/", parent + new + "/"
        changed += db.execute("UPDATE episodes SET download_path = ? || substr(download_path, ?)"
                              " WHERE substr(download_path, 1, ?) = ?", (b, len(a) + 1, len(a), a)).rowcount
        db.execute("UPDATE settings SET value = replace(value, ?, ?)"
                   " WHERE key IN ('archive.dir', 'archive.oldRoots', 'downloads.dir')", (a, b))
    db.execute("DELETE FROM settings WHERE key IN ('backup.installId', 'backup.home')")
    db.commit()
    db.close()
    print("%s: %d download paths, %s -> %s" % (target, changed, old, new))


if __name__ == "__main__":
    main()
