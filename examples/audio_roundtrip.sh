#!/usr/bin/env bash
# Stores a PCM file with dcxa and checks that every decoded sample equals the source. 16-, 24- and 32-bit integer.
# usage: bash examples/audio_roundtrip.sh INPUT.wav OUTPUT.mp4
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
set -euo pipefail
FF=${FFMPEG:-"$(cd "$(dirname "$0")/.." && pwd)/ffmpeg/ffmpeg"}; in=$1; out=$2
fmt=$("$FF" -hide_banner -i "$in" 2>&1 | sed -n 's/.*Audio: \(pcm_s[0-9]*[lb]e\).*/\1/p' | head -1 || true)
case "$fmt" in pcm_s16le|pcm_s24le|pcm_s32le) ;; *) echo "not 16-, 24- or 32-bit integer PCM: ${fmt:-unknown}"; exit 1 ;; esac
"$FF" -hide_banner -loglevel error -y -i "$in" -map 0:a:0 -c:a dcxa "$out"
# the decoder is told the source's own format: without it FFmpeg would write 16-bit and lose bits
hash() { if command -v sha256sum > /dev/null; then sha256sum; else shasum -a 256; fi; }
sum() { "$FF" -hide_banner -loglevel error -i "$1" -map 0:a:0 -c:a "$fmt" -f "${fmt#pcm_}" - | hash; }
a=$(sum "$in"); b=$(sum "$out")
[ -n "$a" ] && [ "$a" = "$b" ] || { echo "DIFFERENT: do not delete the source"; exit 1; }
echo "EXACT: $fmt, $(wc -c < "$in" | tr -d ' ') -> $(wc -c < "$out" | tr -d ' ') bytes"
