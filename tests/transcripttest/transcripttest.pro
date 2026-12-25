# SPDX-License-Identifier: GPL-3.0-or-later
# (467) Tests of the transcripts: offers in the feed, the parser for all formats, the folder with
# the files and its manifest. No network, no database, no app. The files in
# testdata/transcripts are not in the repository; tests that need them are skipped without them.
TEMPLATE = app
TARGET = tst_transcripttest
QT += testlib
QT -= gui
CONFIG += console c++11 testcase
CONFIG -= app_bundle
INCLUDEPATH += ../../core
DEFINES += TESTDATA=\\\"$$PWD/../../testdata/transcripts\\\"

SOURCES += tst_transcripttest.cpp \
    ../../core/feedparser.cpp \
    ../../core/timeparse.cpp \
    ../../core/transcript.cpp \
    ../../core/transcriptsearch.cpp \
    ../../core/transcriptstore.cpp
HEADERS += \
    ../../core/feedparser.h \
    ../../core/feedtypes.h \
    ../../core/timeparse.h \
    ../../core/transcript.h \
    ../../core/transcriptsearch.h \
    ../../core/transcriptstore.h
