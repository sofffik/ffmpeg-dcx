#!/bin/sh
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Cross-compile ffplay.exe (FFmpeg 7.1 + dcx) for Windows in a Linux container, SDL2 linked in statically.
# usage (from Windows): docker run --rm -v C:/tmp/ffmpeg-dcx:/src alpine:3.20 sh /src/local_build_ffplay_win.sh
set -e
apk add --no-cache build-base python3 git bash coreutils mingw-w64-gcc pkgconf curl >/dev/null
mkdir -p /b && cd /b
SDLV=2.30.9
curl -sSL -o sdl.tgz https://github.com/libsdl-org/SDL/releases/download/release-$SDLV/SDL2-devel-$SDLV-mingw.tar.gz
tar xzf sdl.tgz
SDL=/b/SDL2-$SDLV/x86_64-w64-mingw32
sed -i "s|^prefix=.*|prefix=$SDL|" $SDL/lib/pkgconfig/sdl2.pc
git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg 2>/dev/null
cp -r /src/dcx /src/apply.py /b/
sed -i 's/\r$//' /b/apply.py /b/dcx/*
python3 apply.py ffmpeg
cd ffmpeg
PKG_CONFIG_LIBDIR=$SDL/lib/pkgconfig ./configure --enable-gpl --enable-cross-compile --target-os=mingw32 --arch=x86_64 \
  --cross-prefix=x86_64-w64-mingw32- --pkg-config=pkg-config --pkg-config-flags=--static \
  --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-w32threads --enable-sdl2 \
  --disable-ffmpeg --disable-ffprobe --enable-ffplay \
  --enable-decoder=dcx,dcxv,rawvideo --enable-demuxer=mov,rawvideo,yuv4mpegpipe --enable-protocol=file,pipe,fd \
  --enable-filter=scale,format,null,aformat,anull,aresample,crop,hflip,vflip,transpose,rotate,lutyuv,negate \
  --extra-cflags=-ffp-contract=off --extra-ldflags=-static > /b/configure.log 2>&1 || { tail -40 /b/configure.log; exit 1; }
grep -E "define (CONFIG_FFPLAY|HAVE_W32THREADS|CONFIG_SDL2) " config.h config_components.h 2>/dev/null || true
make -j"$(nproc)" ffplay.exe > /b/make.log 2>&1 || { grep -E "error|Error|undefined" /b/make.log | head -30; tail -20 /b/make.log; exit 1; }
mkdir -p /src/out-win && cp ffplay.exe /src/out-win/ffplay.new.exe
ls -l /src/out-win/ffplay.new.exe
