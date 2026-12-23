#!/usr/bin/env bash
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# rebuild.sh -- update ffmpeg-dcx to the latest commits and rebuild FFmpeg 7.1 with dcx + dcxv, then run the tests.
# Works on Linux and macOS (and Windows Git Bash/MSYS2 with a C compiler). Run from anywhere:
#   ./rebuild.sh                 pull, re-patch, configure, build, test
#   ./rebuild.sh --no-pull       use the local checkout as it is
#   ./rebuild.sh --clean         delete the FFmpeg folder and start from a fresh FFmpeg 7.1 clone
#   ./rebuild.sh --no-test       skip the tests
# Extra configure options:  CONFIGURE_FLAGS="--enable-gpl --enable-libx264" ./rebuild.sh
set -euo pipefail

FFMPEG_TAG=n7.1
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/ffmpeg"
PULL=1; CLEAN=0; TEST=1
for a in "$@"; do
  case "$a" in
    --no-pull) PULL=0 ;;
    --clean)   CLEAN=1 ;;
    --no-test) TEST=0 ;;
    -h|--help) sed -n 2,9p "$0"; exit 0 ;;
    *) echo "unknown option: $a (see --help)"; exit 2 ;;
  esac
done

say() { printf '\n== %s\n' "$*"; }
PY="$(command -v python3 || command -v python || true)"
[ -n "$PY" ] || { echo "python3 is needed"; exit 1; }
for t in git make; do command -v $t >/dev/null || { echo "$t is needed, see docs/BUILD.md"; exit 1; }; done
command -v cc >/dev/null || command -v gcc >/dev/null || command -v clang >/dev/null || { echo "a C compiler is needed, see docs/BUILD.md"; exit 1; }
JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

cd "$HERE"
if [ "$PULL" = 1 ]; then
  say "1/6 pulling the latest ffmpeg-dcx commits"
  git pull --ff-only
fi
echo "ffmpeg-dcx at $(git log --oneline -1)"

if [ "$CLEAN" = 1 ] && [ -d "$SRC" ]; then
  say "removing $SRC (--clean)"
  rm -rf "$SRC"
fi
if [ ! -d "$SRC/.git" ]; then
  say "2/6 getting official FFmpeg $FFMPEG_TAG"
  git clone --depth 1 --branch "$FFMPEG_TAG" https://github.com/FFmpeg/FFmpeg.git "$SRC"
else
  say "2/6 resetting FFmpeg sources to clean $FFMPEG_TAG (build files are kept, so the rebuild is incremental)"
  git -C "$SRC" checkout -- .
  rm -f "$SRC"/libavcodec/dcx*.c "$SRC"/libavcodec/dcx*.h
fi

say "3/6 adding dcx + dcxv"
"$PY" apply.py "$SRC"

say "4/6 configuring"
FLAGS="--extra-cflags=-ffp-contract=off ${CONFIGURE_FLAGS:-}"
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists sdl2 2>/dev/null; then
  FLAGS="$FLAGS --enable-ffplay"; echo "SDL2 found: ffplay will be built"
fi
case "$(uname -m)" in
  x86_64|amd64|i?86)   # nasm is only used for FFmpeg's x86 assembly; ARM (Apple silicon) does not need it
    if ! command -v nasm >/dev/null 2>&1 && ! command -v yasm >/dev/null 2>&1; then
      FLAGS="$FLAGS --disable-x86asm"
      echo "note: nasm not installed -> FFmpeg's x86 speed-ups are off (dcx/dcxv unaffected). To enable: brew install nasm / apt install nasm"
    fi ;;
  *) echo "CPU $(uname -m): no nasm needed" ;;
esac
cd "$SRC"
# shellcheck disable=SC2086
./configure --enable-gpl $FLAGS > ffbuild/rebuild_configure.log 2>&1 || { tail -30 ffbuild/rebuild_configure.log; echo "configure failed"; exit 1; }
echo "configure ok ($FLAGS)"

say "5/6 building with $JOBS jobs"
make -j"$JOBS"
echo "encoders: $(./ffmpeg -hide_banner -encoders 2>/dev/null | awk '$2 ~ /^dcx/ {print $2}' | tr '\n' ' ')"

if [ "$TEST" = 1 ]; then
  say "6/6 running the tests"
  bash "$HERE/test/ci_test.sh" "$SRC"
  bash "$HERE/test/ci_test_audio.sh" "$SRC"
fi
say "done: $SRC/ffmpeg"
