#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Makes the files in data/ (ffmpeg): silence of 6 s with tags, a cover and chapters. Only needed to
# make them anew; they are part of the repository.
set -e
cd "$(dirname "$0")/data"
T=$(mktemp -d)
cat > "$T/meta" <<'M'
;FFMETADATA1
title=Kapitel eins: Die Überfahrt
album=The Harbor Book
artist=Ada Example
track=3/12
disc=2/2
[CHAPTER]
TIMEBASE=1/1000
START=0
END=2500
title=Aufbruch
[CHAPTER]
TIMEBASE=1/1000
START=2500
END=6000
title=Überfahrt
M
Q="ffmpeg -y -loglevel error -bitexact"
$Q -f lavfi -i color=c=teal:s=32x32 -frames:v 1 -q:v 8 cover.jpg
# ffmpeg does not write chapters to Ogg and FLAC in the usual way: as comments
V="-metadata CHAPTER001=00:00:00.000 -metadata CHAPTER001NAME=Aufbruch -metadata CHAPTER002=00:00:02.500 -metadata CHAPTER002NAME=Überfahrt"
S="-t 6 -f lavfi -i anullsrc=r=16000:cl=mono"
$Q $S -i "$T/meta" -i cover.jpg -map 0 -map 2 -map_metadata 1 -map_chapters 1 -c:a libmp3lame -b:a 16k -c:v copy -disposition:v attached_pic book.mp3
$Q $S -i "$T/meta" -i cover.jpg -map 0 -map 2 -map_metadata 1 -map_chapters 1 -c:a aac -b:a 16k -c:v copy -disposition:v attached_pic -f ipod book.m4b
$Q $S -i "$T/meta" -map 0 -map_metadata 1 -map_chapters -1 $V -c:a libvorbis -q:a 0 book.ogg
$Q $S -i "$T/meta" -map 0 -map_metadata 1 -map_chapters -1 $V -c:a libopus -b:a 8k book.opus
$Q $S -i "$T/meta" -map 0 -map_metadata 1 -map_chapters -1 $V -c:a flac book.flac
$Q -t 1 -f lavfi -i anullsrc=r=8000:cl=mono -metadata title=Wave -c:a pcm_u8 book.wav
$Q $S -map_metadata -1 -c:a libmp3lame -b:a 16k -id3v2_version 0 -write_xing 0 bare.mp3
rm -r "$T"
