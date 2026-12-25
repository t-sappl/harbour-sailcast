# Developer tools (not part of the app)

Used by Claude to check deliveries without Qt libraries; they also run on a normal Linux PC.

## Translations – `gen_ts.py`

Regenerates `translations/harbour-sailcast-de.ts` from all `qsTr()` strings in `qml/` and `tr()` in `src/appcore.cpp` (context = QML file name or `AppCore`, numerus forms when a count argument is given). Existing translations are kept (matched by source text); new strings are listed as MISSING and the file is not written until they are supplied:

```
python3 tools/gen_ts.py .                      # check / write
python3 tools/gen_ts.py . extra.json           # extra.json: {"English": "Deutsch", "%n x": ["%n Ding", "%n Dinge"]}
```

Entries in `extra.json` win over the translation already in the .ts file: to change an existing translation, change it in the extra file too (or remove the key there).

French (since 19.11.2026): `--lang fr` works on `translations/harbour-sailcast-fr.ts`; `--seed other.ts` also takes translations from another file (e.g. a contributor's TS from a pull request; `unfinished` entries are ignored); `--dump-missing` writes the missing sources to `/tmp/missing_fr.json` as a template. The English plural file is only written for German.

```
python3 tools/gen_ts.py . --lang fr --seed pr-fr.ts --dump-missing   # what is missing
python3 tools/gen_ts.py . fr-extra.json --lang fr --seed pr-fr.ts    # write
```

## SQL – `sqlcheck.py`

Builds the schema (all `SchemaV*` arrays) in an in-memory SQLite and runs `EXPLAIN` on every statement in `core/database.cpp`:

```
python3 tools/sqlcheck.py
```

## QML → AppCore references – `refcheck.py`

Every `core.<name>` in the QML files must be a `Q_INVOKABLE`, `Q_PROPERTY` or signal of `src/appcore.h`:

```
python3 tools/refcheck.py
```

## C++ syntax against the Qt headers

```
git clone --depth 1 -b 5.15 https://github.com/qt/qtbase.git
cd qtbase && perl bin/syncqt.pl -module QtCore -module QtNetwork -module QtSql -module QtGui -version 5.15.2 -outdir ../build
```

Then create the missing feature headers (`qtcore-config.h`, `qtnetwork-config.h`, `qtsql-config.h`, `qtgui-config.h`, `qconfig.h`) in `build/include/...`; `qt-allfeat.h` is the permissive set used so far (include it from each of them; set OpenGL/Vulkan features to -1). Check a file with:

```
B=build/include
g++ -std=gnu++11 -fsyntax-only -Wall -Wextra -DQT_NO_DEBUG -I$B -I$B/QtCore -I$B/QtNetwork -I$B/QtSql -I$B/QtGui \
    -Iqtbase/mkspecs/linux-g++ -Icore -Isrc core/database.cpp
```

`src/harbour-sailcast.cpp` (QtQuick, sailfishapp) and `src/secretstore.cpp` (Sailfish Secrets) cannot be checked this way. For `networkaccess.h`, a stub `QQmlNetworkAccessManagerFactory` header (abstract class with `create(QObject*)`) is enough.

## Sleep timer logic – `sleeptest.js`

Runs the time-window, "stopped by hand" and extension functions of `qml/SleepTimer.qml` in Node with a fake clock and a fake settings store (edges of a window over midnight, whole day, dismissal until the window ends, extension within 10 minutes, change of the clock):

```
node tools/sleeptest.js
```

## QML syntax – `qmlcheck.c`

```
git clone https://github.com/tree-sitter/tree-sitter
git clone https://github.com/yuja/tree-sitter-qmljs
gcc -O2 -Itree-sitter/lib/include -Itree-sitter/lib/src tools/qmlcheck.c tree-sitter/lib/src/lib.c \
    tree-sitter-qmljs/src/parser.c tree-sitter-qmljs/src/scanner.c -Itree-sitter-qmljs/src -o qmlcheck
./qmlcheck qml/*.qml qml/pages/*.qml qml/cover/*.qml
```

Only syntax: wrong property names or Qt 5.7+ features (e.g. `padding` on Text, `Qt.callLater`) are not detected – keep to QtQuick 2.6.

## Show-notes chapters – `chapterstest/` (344)

Tests of `core/shownoteschapters.cpp` (cases 1–30 of DESIGN-INTERNAL "Plan: Shownotes-Kapitel-Parser"):

```
cd tools/chapterstest && qmake-qt5 && make && ./chapterstest
```

Without qmake, against the system QtCore (as in Claude's sandbox): `g++ -std=gnu++11 -fPIC -I<qt headers> -I../../core main.cpp ../../core/shownoteschapters.cpp -lQt5Core`. On real data: CLI `shownotes-chapters all` on a copy of the database.

## Update check – `updatetest/`

Unit tests of the pure functions of `core/updatechecker` (version compare, architecture, choice of the release asset, plain release notes, clean-up rules). With qmake on a desktop Qt 5: `cd tools/updatetest && qmake-qt5 && make && ./updatetest`. Claude (no moc) compiles a copy without the network part against the system QtCore.

## Release notes – `release_notes.py`

`python3 tools/release_notes.py 1.5` writes `release-notes-1.5.md` from the section "## 1.5" of `CHANGELOG.md`, with the install instructions and the credit line (RELEASE-CHECKLIST E). `updatetest/` also tests the app's side (`core/releasenotes`).

- `dupcheck.py [dir]` (352): findet Eigenschaften/Handler, die im selben QML-Objekt zweimal gesetzt sind (z. B. zwei `Component.onCompleted`) – QML lehnt dann die ganze Datei ab („Could not load page“); qmlcheck sieht das nicht.

- `changelogcheck.py [dir]` (364): CHANGELOG.md und CHANGELOG.de.md müssen zusammenpassen – gleiche Versionen und Daten, pro Version gleich viele Überschriften, Punkte und Unterpunkte (die App zeigt auf deutschen Telefonen den deutschen Text pro Version).

## Properties of own components – `propcheck.py`

A property set on an instance of one of our own QML components (`PodcastTile { started: … }`) must be declared in that component. Qt would otherwise drop the whole surrounding component ("Type FolderSection unavailable", 367). Names that Qt/Silica base types have and `on…` handlers are not checked:

```
python3 tools/propcheck.py .
```

## Archive / Music folder checks on the device – `check-archiv.sh`

(416b) Reads the database and the file system after a test step and prints OK / FEHLER: every download has its file, kept ones too, archive folders with audio have `episodes.json`, Music downloads lie in the saved folder name; where the downloads lie. `sh check-archiv.sh <episode> <part of the path> …` also checks that an episode lies in a path containing that part (`none` = no download). Needs `sqlite3` on the device; `DB` and `MUSIC` can be set for another place.

```
sh tools/check-archiv.sh
sh tools/check-archiv.sh 12875 /ArchivTest/
```

## Qt tests for the classification – `tests/`

(After 416b, written by Claude Code.) Logic tests for `isKept`, `movePlans`, `Archiver` folder names and `cleanup` with a temporary HOME and the memory card as a folder; not part of the RPM, built with desktop Qt (modules testlib gui qml network sql), not with the Sailfish SDK Qt. See `tests/README.md`.

```
cd tests && qmake-qt5 && make check
```


## gPodder device test – `gpodder-device-test.sh`

Device test for the page "gpodder-sailfish" (build 422). A BusyBox `sh` script that runs **on the phone** (it needs `sqlite3`, which Sailfish OS has), for example over SSH from the PC; it only reads gPodder's own folder:

```
ssh -i ~/.ssh/qtc_id defaultuser@jp26 'sh -s -- status' < tools/gpodder-device-test.sh
ssh -i ~/.ssh/qtc_id defaultuser@jp26 'sh -s -- setup A' < tools/gpodder-device-test.sh
```

- `status` – the places, whether Sailcast runs, the card, test copies and snapshot.
- `snapshot` / `restore` – saves Sailcast's database (the app must be closed) and puts it back; `restore` also removes the files Sailcast took over since and the test copies.
- `setup A|B|C|D|E|F` – A a copy in `~/Downloads/gpodder`, B flat in `~/Music`, C deeper than three levels, D partly missing plus one file cut short, E the same files in Downloads and on the card, F only on the card. Every copy is listed in `~/.cache/gpodder-device-test/created.txt`; `cleanup` removes them.
- `check [copy|move]` – every gPodder download (state 1) against Sailcast's database: taken over, file there (size), "keep" taken over, and for copy a source is still there, for move none is. Needs gPodder's database in `~/Downloads/Database.minidb` (or `GPODDER_DB=…`).

Folder names that start with "-" are always handled with their full path or after `--`. Not automated: the taps in the app, taking the card out in the middle of a run.

## saved_hash.py

Computes the hashes of the Sailcast saved text file (feed, GUID, media address) and a whole
`<!-- sailcast:ep … -->` line, so a file can be written outside the app. Format: `SAVED-FORMAT.md`.
A data test (`savedFormat_scriptAndDocumentMatchTheApp`) compares the script and the example of the
document with the app. `python3 tools/saved_hash.py ep --feed URL --guid GUID --media URL --published 2026-11-03`

## foreign_backup.py
Turns a copy of a backup into one of another phone (other user name in the paths, no installation
id), to test the restore of a move with a single phone (464):
`python3 tools/foreign_backup.py sailcast-2026-12-21.db foreign.db`. The input is not changed.

## Newest system libraries needed – `symvercheck.py`

    python3 tools/symvercheck.py <package.rpm or program>

Fails when the program asks for a newer GLIBC, GLIBCXX or CXXABI version than Sailcast 1.8 build 476 did: it would not
start on an older Sailfish OS. TagLib is built as C++17 (`3rdparty/taglib/taglib.pri`), which could bring that in. The
release build script runs it after each package.

It also fails when the program has thread memory of its own (`PT_TLS`, from `thread_local`): see `3rdparty/taglib/README.md`.
