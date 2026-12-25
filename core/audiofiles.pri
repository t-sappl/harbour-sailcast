# SPDX-License-Identifier: GPL-3.0-or-later
#
# (477) Reader for audio files and folders (audiobooks, lectures). Apart from core.pri: only what
# needs it has to build TagLib.

HEADERS += \
    $$PWD/audiofolder.h \
    $$PWD/audiotags.h \
    $$PWD/localscan.h
SOURCES += $$PWD/audiofolder.cpp \
    $$PWD/localscan.cpp
INCLUDEPATH += $$PWD

# Includes TagLib: built with C++17 there
TAGLIB_USERS += $$PWD/audiotags.cpp
include($$PWD/../3rdparty/taglib/taglib.pri)
