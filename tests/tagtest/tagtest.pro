# SPDX-License-Identifier: GPL-3.0-or-later
# (477) Tests of the reader for audio files and folders (TagLib in 3rdparty/taglib). No network,
# no database, no app. The files in data/ come from make_data.sh.
TEMPLATE = app
TARGET = tst_tagtest
QT += testlib
QT -= gui
CONFIG += console c++11 testcase
CONFIG -= app_bundle
DEFINES += TESTDATA=\\\"$$PWD/data\\\"

include(../../core/audiofiles.pri)
SOURCES += tst_tagtest.cpp
