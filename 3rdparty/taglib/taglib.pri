# SPDX-License-Identifier: GPL-3.0-or-later
#
# (477) TagLib, linked statically (see README.md here). Its files and the sources in
# TAGLIB_USERS (those that include its headers) are built with C++17 and with its include
# paths; nothing else in the project sees either. Objects like any others: built once, then
# only when a file changes. No sized deallocation: it asks for a newer C++ ABI.

TAGLIB_DIR = $$PWD
TAGLIB_FLAGS = -std=gnu++17 -fno-sized-deallocation -DNDEBUG -DTAGLIB_STATIC -DHAVE_CONFIG_H -I$$PWD/config -I$$PWD/utfcpp \
    -I$$PWD/taglib \
    -I$$PWD/taglib/ape \
    -I$$PWD/taglib/flac \
    -I$$PWD/taglib/mp4 \
    -I$$PWD/taglib/mpeg \
    -I$$PWD/taglib/mpeg/id3v1 \
    -I$$PWD/taglib/mpeg/id3v2 \
    -I$$PWD/taglib/mpeg/id3v2/frames \
    -I$$PWD/taglib/ogg \
    -I$$PWD/taglib/ogg/flac \
    -I$$PWD/taglib/ogg/opus \
    -I$$PWD/taglib/ogg/speex \
    -I$$PWD/taglib/ogg/vorbis \
    -I$$PWD/taglib/riff \
    -I$$PWD/taglib/riff/aiff \
    -I$$PWD/taglib/riff/wav \
    -I$$PWD/taglib/toolkit

TAGLIB_SOURCES = \
    $$PWD/taglib/ape/apefooter.cpp \
    $$PWD/taglib/ape/apeitem.cpp \
    $$PWD/taglib/ape/apetag.cpp \
    $$PWD/taglib/audioproperties.cpp \
    $$PWD/taglib/fileref.cpp \
    $$PWD/taglib/flac/flacfile.cpp \
    $$PWD/taglib/flac/flacmetadatablock.cpp \
    $$PWD/taglib/flac/flacpicture.cpp \
    $$PWD/taglib/flac/flacproperties.cpp \
    $$PWD/taglib/flac/flacunknownmetadatablock.cpp \
    $$PWD/taglib/mp4/mp4atom.cpp \
    $$PWD/taglib/mp4/mp4chapter.cpp \
    $$PWD/taglib/mp4/mp4coverart.cpp \
    $$PWD/taglib/mp4/mp4file.cpp \
    $$PWD/taglib/mp4/mp4item.cpp \
    $$PWD/taglib/mp4/mp4itemfactory.cpp \
    $$PWD/taglib/mp4/mp4nerochapterlist.cpp \
    $$PWD/taglib/mp4/mp4properties.cpp \
    $$PWD/taglib/mp4/mp4qtchapterlist.cpp \
    $$PWD/taglib/mp4/mp4stem.cpp \
    $$PWD/taglib/mp4/mp4tag.cpp \
    $$PWD/taglib/mpeg/id3v1/id3v1genres.cpp \
    $$PWD/taglib/mpeg/id3v1/id3v1tag.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/attachedpictureframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/chapterframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/commentsframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/eventtimingcodesframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/generalencapsulatedobjectframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/ownershipframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/podcastframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/popularimeterframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/privateframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/relativevolumeframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/synchronizedlyricsframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/tableofcontentsframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/textidentificationframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/uniquefileidentifierframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/unknownframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/unsynchronizedlyricsframe.cpp \
    $$PWD/taglib/mpeg/id3v2/frames/urllinkframe.cpp \
    $$PWD/taglib/mpeg/id3v2/id3v2extendedheader.cpp \
    $$PWD/taglib/mpeg/id3v2/id3v2footer.cpp \
    $$PWD/taglib/mpeg/id3v2/id3v2frame.cpp \
    $$PWD/taglib/mpeg/id3v2/id3v2header.cpp \
    $$PWD/taglib/mpeg/id3v2/id3v2synchdata.cpp \
    $$PWD/taglib/mpeg/id3v2/id3v2tag.cpp \
    $$PWD/taglib/mpeg/mpegfile.cpp \
    $$PWD/taglib/mpeg/mpegheader.cpp \
    $$PWD/taglib/mpeg/mpegproperties.cpp \
    $$PWD/taglib/mpeg/xingheader.cpp \
    $$PWD/taglib/ogg/flac/oggflacfile.cpp \
    $$PWD/taglib/ogg/oggfile.cpp \
    $$PWD/taglib/ogg/oggpage.cpp \
    $$PWD/taglib/ogg/oggpageheader.cpp \
    $$PWD/taglib/ogg/opus/opusfile.cpp \
    $$PWD/taglib/ogg/opus/opusproperties.cpp \
    $$PWD/taglib/ogg/speex/speexfile.cpp \
    $$PWD/taglib/ogg/speex/speexproperties.cpp \
    $$PWD/taglib/ogg/vorbis/vorbisfile.cpp \
    $$PWD/taglib/ogg/vorbis/vorbisproperties.cpp \
    $$PWD/taglib/ogg/xiphcomment.cpp \
    $$PWD/taglib/riff/aiff/aifffile.cpp \
    $$PWD/taglib/riff/aiff/aiffproperties.cpp \
    $$PWD/taglib/riff/rifffile.cpp \
    $$PWD/taglib/riff/wav/infotag.cpp \
    $$PWD/taglib/riff/wav/wavfile.cpp \
    $$PWD/taglib/riff/wav/wavproperties.cpp \
    $$PWD/taglib/tag.cpp \
    $$PWD/taglib/tagunion.cpp \
    $$PWD/taglib/tagutils.cpp \
    $$PWD/taglib/toolkit/tbytevector.cpp \
    $$PWD/taglib/toolkit/tbytevectorlist.cpp \
    $$PWD/taglib/toolkit/tbytevectorstream.cpp \
    $$PWD/taglib/toolkit/tdebug.cpp \
    $$PWD/taglib/toolkit/tdebuglistener.cpp \
    $$PWD/taglib/toolkit/tfile.cpp \
    $$PWD/taglib/toolkit/tfilestream.cpp \
    $$PWD/taglib/toolkit/tiostream.cpp \
    $$PWD/taglib/toolkit/tpicturetype.cpp \
    $$PWD/taglib/toolkit/tpropertymap.cpp \
    $$PWD/taglib/toolkit/tstring.cpp \
    $$PWD/taglib/toolkit/tstringlist.cpp \
    $$PWD/taglib/toolkit/tvariant.cpp \
    $$PWD/taglib/toolkit/tversionnumber.cpp \
    $$PWD/taglib/toolkit/tzlib.cpp \
    $$PWD/compat/compat.cpp

taglib_lib.input = TAGLIB_SOURCES
taglib_lib.output = taglib_${QMAKE_FILE_BASE}.o
taglib_lib.commands = $(CXX) -c $(CXXFLAGS) $$TAGLIB_FLAGS -w -o ${QMAKE_FILE_OUT} ${QMAKE_FILE_IN}
taglib_lib.variable_out = OBJECTS
taglib_lib.CONFIG = no_dependencies
QMAKE_EXTRA_COMPILERS += taglib_lib

# (478) The one file with a "thread_local" variable. The program must have no thread-local storage of
# its own: on 64-bit ARM it would lie where the Android graphics drivers (libhybris) keep theirs, and
# the app crashes when its window is shown again. So it becomes an ordinary variable, and
# core/audiotags.cpp reads one file at a time. tools/symvercheck.py checks the finished program.
TAGLIB_TLS_SOURCES = $$PWD/taglib/mpeg/id3v2/id3v2framefactory.cpp
taglib_tls.input = TAGLIB_TLS_SOURCES
taglib_tls.output = taglib_${QMAKE_FILE_BASE}.o
taglib_tls.commands = $(CXX) -c $(CXXFLAGS) $$TAGLIB_FLAGS -Dthread_local= -w -o ${QMAKE_FILE_OUT} ${QMAKE_FILE_IN}
taglib_tls.variable_out = OBJECTS
taglib_tls.CONFIG = no_dependencies
QMAKE_EXTRA_COMPILERS += taglib_tls

taglib_users.input = TAGLIB_USERS
taglib_users.output = cxx17_${QMAKE_FILE_BASE}.o
taglib_users.commands = $(CXX) -c $(CXXFLAGS) $(INCPATH) $$TAGLIB_FLAGS -o ${QMAKE_FILE_OUT} ${QMAKE_FILE_IN}
taglib_users.dependency_type = TYPE_C
taglib_users.variable_out = OBJECTS
QMAKE_EXTRA_COMPILERS += taglib_users

# C11: with C23 wcstol would be the new symbol again (compat.c checks it)
TAGLIB_COMPAT = $$PWD/compat/compat.c
taglib_compat.input = TAGLIB_COMPAT
taglib_compat.output = taglib_${QMAKE_FILE_BASE}_c.o
taglib_compat.commands = $(CC) -c $(CFLAGS) -std=gnu11 -o ${QMAKE_FILE_OUT} ${QMAKE_FILE_IN}
taglib_compat.variable_out = OBJECTS
taglib_compat.CONFIG = no_dependencies
QMAKE_EXTRA_COMPILERS += taglib_compat

LIBS += -lz
