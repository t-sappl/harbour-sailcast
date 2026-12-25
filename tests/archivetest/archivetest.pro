# SPDX-License-Identifier: GPL-3.0-or-later
# (tests to 416b) Tests of "classification and clean-up: nothing in the archive is
# deleted or moved": AppCore::isKept / movePlans, Archiver folder names,
# DownloadManager::cleanup. AppCore is built without the GUI (no
# harbour-sailcast.cpp, no Silica, no Sailfish Secrets) and runs in a
# temporary HOME; the memory card is a folder plus an entry injected into
# RemovableMedia (no device, no /run/media).
#
# Meant to avoid newer Qt API (Sailfish target is Qt 5.6); only built and run with desktop Qt 5.15.
TEMPLATE = app
TARGET = tst_archivetest
QT += testlib gui qml network sql
CONFIG += console c++11 testcase
CONFIG -= app_bundle

# The core library of the app (same sources as harbour-sailcast.pro)
include(../../core/core.pri)
include(../../core/audiofiles.pri)
INCLUDEPATH += ../../src

SOURCES += tst_archivetest.cpp \
    ../../src/appcore.cpp \
    ../../src/applog.cpp \
    ../../src/artcomposer.cpp \
    ../../src/episodelistmodel.cpp \
    ../../src/imagecache.cpp \
    ../../src/overviewimage.cpp \
    ../../src/podcastlistmodel.cpp

HEADERS += \
    ../../src/appcore.h \
    ../../src/applog.h \
    ../../src/artcomposer.h \
    ../../src/episodelistmodel.h \
    ../../src/imagecache.h \
    ../../src/overviewimage.h \
    ../../src/imagefingerprint.h \
    ../../src/networkaccess.h \
    ../../src/podcastlistmodel.h \
    ../../src/rowlistmodel.h
