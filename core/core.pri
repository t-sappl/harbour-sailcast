# SPDX-License-Identifier: GPL-3.0-or-later
#
# libsailcast: the app's core (database, feed parsing and updating,
# OPML, importers, sync, downloads, archive, directories). Only QtCore, QtNetwork and
# QtSql - no QML, no Silica - so the same sources build into the Sailfish
# app (harbour-sailcast.pro) and into the desktop test tool (cli/).
#
# Must stay compatible with Qt 5.6 (Sailfish OS): no APIs newer than 5.6,
# even when building the CLI against a newer Qt 5 on the desktop.

QT += network sql
CONFIG += c++11
INCLUDEPATH += $$PWD
DEPENDPATH += $$PWD
# (472) Packed backups (gzipfile)
LIBS += -lz

HEADERS += \
    $$PWD/apicache.h \
    $$PWD/archiver.h \
    $$PWD/chaptersloader.h \
    $$PWD/database.h \
    $$PWD/databasecopy.h \
    $$PWD/demostats.h \
    $$PWD/gpodderdevices.h \
    $$PWD/htmlexport.h \
    $$PWD/overview.h \
    $$PWD/nextcloudlogin.h \
    $$PWD/urlmask.h \
    $$PWD/logscrub.h \
    $$PWD/downloadmanager.h \
    $$PWD/downloadmover.h \
    $$PWD/emptyfolders.h \
    $$PWD/episodeaction.h \
    $$PWD/feedparser.h \
    $$PWD/feedprobe.h \
    $$PWD/feedtypes.h \
    $$PWD/feedupdater.h \
    $$PWD/cardfolder.h \
    $$PWD/filenames.h \
    $$PWD/folderextras.h \
    $$PWD/transcriptcopies.h \
    $$PWD/foryou.h \
    $$PWD/fyyd.h \
    $$PWD/appimport.h \
    $$PWD/gpodderfiles.h \
    $$PWD/gpodderimport.h \
    $$PWD/gzipfile.h \
    $$PWD/listrules.h \
    $$PWD/localbook.h \
    $$PWD/localfolders.h \
    $$PWD/netutil.h \
    $$PWD/opml.h \
    $$PWD/podcastindex.h \
    $$PWD/notesscan.h \
    $$PWD/podnews.h \
    $$PWD/releasenotes.h \
    $$PWD/backuppack.h \
    $$PWD/cardbackups.h \
    $$PWD/cardwriter.h \
    $$PWD/slowcall.h \
    $$PWD/removablemedia.h \
    $$PWD/savedtext.h \
    $$PWD/shownoteschapters.h \
    $$PWD/sqltext.h \
    $$PWD/syncengine.h \
    $$PWD/timeparse.h \
    $$PWD/topicwords.h \
    $$PWD/transcript.h \
    $$PWD/transcriptfetcher.h \
    $$PWD/transcriptloader.h \
    $$PWD/transcriptmanager.h \
    $$PWD/transcriptsearch.h \
    $$PWD/transcriptstore.h \
    $$PWD/webdavbackup.h

SOURCES += \
    $$PWD/apicache.cpp \
    $$PWD/archiver.cpp \
    $$PWD/chaptersloader.cpp \
    $$PWD/database.cpp \
    $$PWD/databasecopy.cpp \
    $$PWD/demostats.cpp \
    $$PWD/gpodderdevices.cpp \
    $$PWD/htmlexport.cpp \
    $$PWD/overview.cpp \
    $$PWD/nextcloudlogin.cpp \
    $$PWD/logscrub.cpp \
    $$PWD/downloadmanager.cpp \
    $$PWD/downloadmover.cpp \
    $$PWD/emptyfolders.cpp \
    $$PWD/feedparser.cpp \
    $$PWD/feedprobe.cpp \
    $$PWD/feedupdater.cpp \
    $$PWD/cardfolder.cpp \
    $$PWD/filenames.cpp \
    $$PWD/folderextras.cpp \
    $$PWD/transcriptcopies.cpp \
    $$PWD/foryou.cpp \
    $$PWD/fyyd.cpp \
    $$PWD/appimport.cpp \
    $$PWD/gpodderfiles.cpp \
    $$PWD/gpodderimport.cpp \
    $$PWD/gzipfile.cpp \
    $$PWD/listrules.cpp \
    $$PWD/localfolders.cpp \
    $$PWD/opml.cpp \
    $$PWD/podcastindex.cpp \
    $$PWD/notesscan.cpp \
    $$PWD/podnews.cpp \
    $$PWD/releasenotes.cpp \
    $$PWD/backuppack.cpp \
    $$PWD/cardbackups.cpp \
    $$PWD/cardwriter.cpp \
    $$PWD/removablemedia.cpp \
    $$PWD/savedtext.cpp \
    $$PWD/shownoteschapters.cpp \
    $$PWD/syncengine.cpp \
    $$PWD/timeparse.cpp \
    $$PWD/topicwords.cpp \
    $$PWD/transcript.cpp \
    $$PWD/transcriptfetcher.cpp \
    $$PWD/transcriptloader.cpp \
    $$PWD/transcriptmanager.cpp \
    $$PWD/transcriptsearch.cpp \
    $$PWD/transcriptstore.cpp \
    $$PWD/webdavbackup.cpp

# Podcast Index API key (private, not in the repository) - see
# podcastindex.pri.example in the project folder
exists($$PWD/../podcastindex.pri) {
    include($$PWD/../podcastindex.pri)
}

# (350) Update check of the GitHub build; not in the Jolla Store and (436)
# Chum builds (qmake CONFIG+=store, see rpm spec "--with store" and "chum")
!CONFIG(store) {
    HEADERS += $$PWD/updatechecker.h
    SOURCES += $$PWD/updatechecker.cpp
}
