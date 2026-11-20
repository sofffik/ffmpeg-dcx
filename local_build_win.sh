#!/bin/sh
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Cross-compile FFmpeg 7.1 + dcx for Windows (ffmpeg.exe, ffprobe.exe) in a Linux container.
# usage (from Windows): docker run --rm -v C:/tmp/ffmpeg-dcx:/src alpine:3.20 sh /src/local_build_win.sh
set -e
apk add --no-cache build-base python3 git bash coreutils mingw-w64-gcc >/dev/null
mkdir -p /b && cd /b
git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg 2>/dev/null
cp -r /src/dcx /src/apply.py /b/
sed -i 's/\r$//' /b/apply.py /b/dcx/*
python3 apply.py ffmpeg
cd ffmpeg
./configure --enable-gpl --enable-cross-compile --target-os=mingw32 --arch=x86_64 --cross-prefix=x86_64-w64-mingw32- \
  --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-w32threads \
  --enable-decoder=dcx,dcxv,dcxa,rawvideo,pcm_s16le,pcm_s24le,pcm_s32le --enable-encoder=dcx,dcxv,dcxa,rawvideo,wrapped_avframe,pcm_s16le,pcm_s24le,pcm_s32le \
  --enable-demuxer=mov,rawvideo,yuv4mpegpipe,wav --enable-muxer=mov,mp4,rawvideo,framemd5,null,yuv4mpegpipe,wav \
  --enable-filter=aformat,anull,aresample \
  --enable-protocol=file,pipe,fd --extra-cflags=-ffp-contract=off --extra-ldflags=-static > /b/configure.log 2>&1 || { tail -30 /b/configure.log; exit 1; }
grep -E "define (CONFIG_FFMPEG|CONFIG_DCX_DECODER|HAVE_W32THREADS) " config.h; make -j"$(nproc)" ffmpeg.exe ffprobe.exe > /b/make.log 2>&1 || { grep -E "error|Error" /b/make.log | head -30; tail -20 /b/make.log; exit 1; }
OUT="/src/${OUT:-out-win}"
mkdir -p "$OUT" && cp ffmpeg.exe ffprobe.exe "$OUT"/
ls -l "$OUT"
