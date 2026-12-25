# TagLib 2.3.2, the part Sailcast uses

Reads title, track, duration, cover and chapters of audio files (`core/audiotags.cpp`). Linked statically: the library of the system may not be used by apps in the Jolla Store.

- Source: `taglib-2.3.2.tar.gz` from <https://github.com/taglib/taglib/releases/tag/v2.3.2>, SHA-256 `3ca2d8afaa7f1cf7f6ed10e511ebc368bfacd6dcaa3dbfa690b89e502e8963dc`.
- `taglib/`: unchanged files, only the formats needed: MP3/AAC (`mpeg`), MP4/M4A/M4B (`mp4`), Ogg Vorbis, Opus, Speex and FLAC (`ogg`, `flac`), WAV and AIFF (`riff`), and from `ape` the tag that MP3 files may carry.
- `utfcpp/`: UTF8-CPP as in the TagLib package, unchanged (Boost Software License, `utfcpp/LICENSE`).
- License of TagLib: LGPL 2.1 (`COPYING.LGPL`) or MPL 1.1 (`COPYING.MPL`); authors in `AUTHORS`.
- Written for Sailcast: `taglib.pri`, `config/` (what cmake would generate) and `compat/`.

`taglib.pri` builds these files, and only these, with C++17; the app stays on C++11. `compat/` keeps the program running on the Sailfish OS versions it ran on before: built with GCC 13 TagLib would ask for GLIBC 2.38 and GLIBCXX 3.4.32. `tools/symvercheck.py` checks this after every build.

`taglib/mpeg/id3v2/id3v2framefactory.cpp` holds a `thread_local` variable. It is compiled with `-Dthread_local=`: on Sailfish OS phones the thread memory of a program lies where the Android graphics drivers keep theirs, and the app crashes. So TagLib must not run in two threads at once here; `core/audiotags.cpp` has a lock for that.

New version: replace the files in `taglib/` and `utfcpp/` with those of the package, compare the list in `taglib.pri` with `taglib/CMakeLists.txt` of the package, run `tests/tagtest`.
