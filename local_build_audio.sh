#!/bin/sh
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Build FFmpeg 7.1 + dcx with the audio codec dcxa in a Linux container and run the video and the audio tests;
# with WIN=1 also cross-compile ffmpeg.exe / ffprobe.exe for Windows.
# usage (from Windows): docker run --rm -v C:/tmp/ffmpeg-dcx:/src -v C:/tmp/out:/out alpine:3.20 sh /src/local_build_audio.sh
# An image that already holds the tools and a clean FFmpeg clone at /cache/ffmpeg is used without the network.
set -e
OUT="${OUT:-/out}"; mkdir -p "$OUT"
command -v gcc >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1 && command -v git >/dev/null 2>&1 || \
  apk add --no-cache build-base python3 git bash coreutils mingw-w64-gcc >/dev/null
CODECS="--enable-decoder=dcx,dcxv,dcxa,rawvideo,pcm_s16le,pcm_s24le,pcm_s32le --enable-encoder=dcx,dcxv,dcxa,rawvideo,wrapped_avframe,pcm_s16le,pcm_s24le,pcm_s32le \
  --enable-demuxer=mov,rawvideo,yuv4mpegpipe,wav,pcm_s16le,pcm_s24le,pcm_s32le --enable-muxer=mov,mp4,rawvideo,framemd5,null,yuv4mpegpipe,wav,pcm_s16le,pcm_s24le,pcm_s32le \
  --enable-filter=aformat,anull,aresample,null,crop,format,scale --enable-swscale --enable-protocol=file,pipe,fd --extra-cflags=-ffp-contract=off"
get() {   # $1: build folder
  rm -rf "$1"; mkdir -p "$1"; cd "$1"
  if [ -d /cache/ffmpeg ]; then cp -r /cache/ffmpeg ffmpeg; else git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg; fi
  cp -r /src/dcx /src/apply.py /src/test "$1"/
  sed -i 's/\r$//' "$1"/apply.py "$1"/test/*.sh "$1"/test/*.sha256 "$1"/dcx/*
  python3 apply.py ffmpeg > /dev/null
  cd ffmpeg
  # DCXA_EXTRA: extra compiler flags for the two dcxa files only (for measurements, e.g. -mavx2)
  if [ -n "${DCXA_EXTRA:-}" ]; then echo '$(SUBDIR)dcxadec.o $(SUBDIR)dcxaenc.o: CFLAGS += '"$DCXA_EXTRA" >> libavcodec/Makefile; fi
}
get /b
./configure --enable-gpl --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-pthreads $CODECS \
  > /b/configure.log 2>&1 || { tail -30 /b/configure.log; exit 1; }
make -j"$(nproc)" ffmpeg ffprobe > /b/make.log 2>&1 || { grep -E "error|Error" /b/make.log | head -30; tail -20 /b/make.log; exit 1; }
grep -iE "dcx.*warning|warning.*dcx" /b/make.log || echo "no compiler warnings in dcx files"
cp ffmpeg ffprobe "$OUT"/
set +e
bash /b/test/ci_test.sh /b/ffmpeg > "$OUT/test_video.txt" 2>&1; rv=$?; tail -1 "$OUT/test_video.txt"
DCXA_PRINT_HASHES="${DCXA_PRINT_HASHES:-}" DCXA_KEEP="${DCXA_KEEP:-}" bash /b/test/ci_test_audio.sh /b/ffmpeg > "$OUT/test_audio.txt" 2>&1; ra=$?; cat "$OUT/test_audio.txt"
set -e
if [ -n "${WIN:-}" ]; then
  get /w
  ./configure --enable-gpl --enable-cross-compile --target-os=mingw32 --arch=x86_64 --cross-prefix=x86_64-w64-mingw32- \
    --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-w32threads $CODECS --extra-ldflags=-static \
    > /w/configure.log 2>&1 || { tail -30 /w/configure.log; exit 1; }
  make -j"$(nproc)" ffmpeg.exe ffprobe.exe > /w/make.log 2>&1 || { grep -E "error|Error" /w/make.log | head -30; tail -20 /w/make.log; exit 1; }
  grep -iE "dcx.*warning|warning.*dcx" /w/make.log || echo "windows build: no compiler warnings in dcx files"
  cp ffmpeg.exe ffprobe.exe "$OUT"/
fi
[ "$rv" = 0 ] && [ "$ra" = 0 ]
