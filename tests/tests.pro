# SPDX-License-Identifier: GPL-3.0-or-later
# (tests to 416b) Automated tests (Qt Test). NOT part of the app: harbour-sailcast.pro
# does not mention this folder, so neither the Harbour build nor the RPM
# change. Build and run (see tests/README.md):
#   cd tests && qmake-qt5 && make -j4 check
TEMPLATE = subdirs
SUBDIRS = archivetest datatest tagtest transcripttest
