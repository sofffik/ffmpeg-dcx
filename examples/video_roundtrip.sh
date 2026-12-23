#!/usr/bin/env bash
# Stores a video with dcxv and checks that every decoded frame equals the source.
# usage: bash examples/video_roundtrip.sh INPUT OUTPUT.mp4
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
set -euo pipefail
FF=${FFMPEG:-"$(cd "$(dirname "$0")/.." && pwd)/ffmpeg/ffmpeg"}; in=$1; out=$2
frames() { "$FF" -hide_banner -loglevel error -i "$1" -map 0:v:0 -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}'; }
# "-pix_fmt +" makes FFmpeg stop when dcxv cannot hold the format (12-bit, RGB), instead of converting it with loss
"$FF" -hide_banner -loglevel error -y -i "$in" -map 0:v:0 -pix_fmt + -c:v dcxv -g 250 "$out"
a=$(frames "$in"); b=$(frames "$out")
[ -n "$a" ] && [ "$a" = "$b" ] || { echo "DIFFERENT: do not delete the source"; exit 1; }
echo "EXACT: $(echo "$a" | wc -l | tr -d ' ') frames, $(wc -c < "$in" | tr -d ' ') -> $(wc -c < "$out" | tr -d ' ') bytes"
