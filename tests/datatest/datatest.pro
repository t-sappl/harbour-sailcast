# SPDX-License-Identifier: GPL-3.0-or-later
# Tests of the data side of points that were only checked on the device:
# migration schema 17 -> 18 and the show-notes scan, restore of a backup,
# interrupted downloads, gPodder import, "downloads not at the chosen place",
# playlist and cover after a move. AppCore is built without the GUI (no
# harbour-sailcast.cpp, no Silica, no Sailfish Secrets) and runs in a
# temporary HOME; the memory card is a folder plus an entry injected into
# RemovableMedia (no device, no /run/media).
#
# Meant to avoid newer Qt API (Sailfish target is Qt 5.6); only built and run with desktop Qt 5.15.
TEMPLATE = app
TARGET = tst_datatest
QT += testlib gui qml network sql
CONFIG += console c++11 testcase
CONFIG -= app_bundle

# The core library of the app (same sources as harbour-sailcast.pro)
include(../../core/core.pri)
include(../../core/audiofiles.pri)
INCLUDEPATH += ../../src

SOURCES += tst_datatest.cpp \
    ../../src/appcore.cpp \
    ../../src/applog.cpp \
    ../../src/artcomposer.cpp \
    ../../src/episodelistmodel.cpp \
    ../../src/imagecache.cpp \
    ../../src/overviewimage.cpp \
    ../../src/podcastlistmodel.cpp \
    ../../src/transcriptmodel.cpp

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
    ../../src/rowlistmodel.h \
    ../../src/transcriptmodel.h
