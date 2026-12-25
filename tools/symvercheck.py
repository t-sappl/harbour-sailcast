#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""(477) Does the program still start on the Sailfish OS versions it ran on before?

Looks up the highest version of glibc, libstdc++ and the C++ ABI the program asks for and compares
it with what build 476 asked for, before TagLib came in. A newer one would mean: the program does
not start on an older Sailfish OS.

    python3 tools/symvercheck.py package.rpm [...]      (or the program itself)

(478) Also: does the program have thread-local storage of its own ("thread_local", also in a library
linked in)? On 64-bit ARM it lies where the Android graphics drivers (libhybris) keep theirs: build 477
crashed whenever its window was shown again.

Exit code 1 if a version is too new or there is such storage. Run by the build script after every build."""
import re
import struct
import subprocess
import sys

# Of the packages 1.8 build 476 (aarch64, i486) and 1.7.3 (armv7hl)
HIGHEST = {"GLIBC": (2, 34), "GLIBCXX": (3, 4, 22), "CXXABI": (1, 3)}
PROGRAM = "./usr/bin/harbour-sailcast"


def program(path):
    data = open(path, "rb").read()
    if data[:4] == b"\x7fELF":
        return data
    rpm = subprocess.run(["rpm2cpio", path], stdout=subprocess.PIPE, check=True).stdout
    return subprocess.run(["cpio", "-i", "--quiet", "--to-stdout", PROGRAM], input=rpm,
                          stdout=subprocess.PIPE, check=True).stdout


def needed(elf):
    """The names in .gnu.version_r: {library: [versions]}"""
    if elf[:4] != b"\x7fELF":
        raise ValueError("no program found")
    wide = elf[4] == 2
    order = "<" if elf[5] == 1 else ">"
    shoff, = struct.unpack_from(order + ("Q" if wide else "I"), elf, 40 if wide else 32)
    size, count = struct.unpack_from(order + "HH", elf, 58 if wide else 46)
    sections = []
    for i in range(count):
        at = shoff + i * size
        if wide:
            kind, = struct.unpack_from(order + "I", elf, at + 4)
            offset, _, link, info = struct.unpack_from(order + "QQII", elf, at + 24)
        else:
            kind, = struct.unpack_from(order + "I", elf, at + 4)
            offset, _, link, info = struct.unpack_from(order + "IIII", elf, at + 16)
        sections.append((kind, offset, link, info))
    found = []
    for kind, offset, link, info in sections:
        if kind != 0x6ffffffe:      # SHT_GNU_verneed
            continue
        strings = sections[link][1]
        at = offset
        for _ in range(info):
            _, names, _, aux, following = struct.unpack_from(order + "HHIII", elf, at)
            entry = at + aux
            for _ in range(names):
                _, _, _, name, step = struct.unpack_from(order + "IHHII", elf, entry)
                start = strings + name
                found.append(elf[start:elf.index(b"\0", start)].decode())
                entry += step
            at += following
    return found


def thread_storage(elf):
    """Size of the program's own thread-local storage (PT_TLS); None = it has none"""
    wide = elf[4] == 2
    order = "<" if elf[5] == 1 else ">"
    start, = struct.unpack_from(order + ("Q" if wide else "I"), elf, 32 if wide else 28)
    size, count = struct.unpack_from(order + "HH", elf, 54 if wide else 42)
    for i in range(count):
        at = start + i * size
        if struct.unpack_from(order + "I", elf, at)[0] == 7:        # PT_TLS
            return struct.unpack_from(order + ("Q" if wide else "I"), elf, at + (40 if wide else 20))[0]
    return None


def main():
    bad = False
    for path in sys.argv[1:]:
        highest = {}
        elf = program(path)
        own = thread_storage(elf)
        if own is not None:
            bad = True
            print("%s: THREAD-LOCAL STORAGE of %d bytes: crashes with the graphics drivers of phones "
                  "(3rdparty/taglib/taglib.pri)" % (path.rsplit("/", 1)[-1], own))
        for name in needed(elf):
            match = re.match(r"(GLIBC|GLIBCXX|CXXABI)_([0-9.]+)$", name)
            if match:
                version = tuple(int(n) for n in match.group(2).split("."))
                highest[match.group(1)] = max(highest.get(match.group(1), ()), version)
        if "GLIBC" not in highest:
            raise SystemExit("%s: no versions found" % path)
        line = []
        for kind, limit in HIGHEST.items():
            version = highest.get(kind, ())
            text = "%s %s" % (kind, ".".join(map(str, version)) or "-")
            if version > limit:
                bad = True
                text += " TOO NEW (at most %s)" % ".".join(map(str, limit))
            line.append(text)
        print("%s: %s" % (path.rsplit("/", 1)[-1], ", ".join(line)))
    return 1 if bad else 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    sys.exit(main())
