#!/bin/sh
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Build FFmpeg 7.1 + dcx in a Linux container and run the bit-exact tests (same steps as the GitHub workflow).
# usage (from Windows): docker run --rm -v C:/tmp/ffmpeg-dcx:/src alpine:3.20 sh /src/local_build.sh
set -e
apk add --no-cache build-base python3 git bash coreutils >/dev/null
mkdir -p /b && cd /b
git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg 2>/dev/null
cp -r /src/dcx /src/apply.py /src/test /b/
sed -i 's/\r$//' /b/apply.py /b/test/ci_test.sh /b/dcx/*
python3 apply.py ffmpeg
cd ffmpeg
./configure --enable-gpl --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-pthreads \
  --enable-decoder=dcx,dcxv,rawvideo --enable-encoder=dcx,dcxv,rawvideo,wrapped_avframe \
  --enable-demuxer=mov,rawvideo,yuv4mpegpipe --enable-muxer=mov,mp4,rawvideo,framemd5,null,yuv4mpegpipe \
  --enable-protocol=file,pipe,fd --extra-cflags=-ffp-contract=off > /b/configure.log 2>&1 || { tail -30 /b/configure.log; exit 1; }
grep -E 'define (CONFIG_FFMPEG|CONFIG_FFPROBE|CONFIG_DCX_DECODER|CONFIG_DCX_ENCODER|HAVE_PTHREADS) ' config.h
make -j"$(nproc)" ffmpeg ffprobe > /b/make.log 2>&1 || { grep -E "error|Error" /b/make.log | head -30; tail -20 /b/make.log; exit 1; }
grep -iE "dcx.*warning|warning.*dcx" /b/make.log || echo "no compiler warnings in dcx files"
set +e
bash /b/test/ci_test.sh /b/ffmpeg; rc=$?
mkdir -p /src/out && cp ffmpeg ffprobe /src/out/
exit $rc
