#!/usr/bin/env bash
# Tests dcx and dcxv inside a built FFmpeg. Works on Linux, macOS and Windows (Git Bash).
# usage: bash test/ci_test.sh [ffmpeg build folder]   (default: the ffmpeg folder next to test/, or the current folder)
# T1-T7  dcx 32-bit depth: decode, identical bytes to the C++ coder, round trip, threads, ffprobe, .mp4, pipes
# T8-T9  dcx 8-bit colour
# T10-T15 dcxv colour video (motion-compensated): decode, threads, keyframes, version-1 files, exhaustive search,
#         packets byte-identical to the reference encoder
set -u
T="$(cd "$(dirname "$0")" && pwd)"
B="${1:-}"
if [ -z "$B" ]; then
  for c in "$T/../ffmpeg" "."; do { [ -f "$c/ffmpeg" ] && [ -x "$c/ffmpeg" ]; } || [ -f "$c/ffmpeg.exe" ] && { B="$c"; break; }; done
fi
if [ -z "$B" ] || { [ ! -f "$B/ffmpeg" ] && [ ! -f "$B/ffmpeg.exe" ]; }; then
  echo "usage: bash test/ci_test.sh <folder that contains the built ffmpeg and ffprobe>"; exit 2
fi
B="$(cd "$B" && pwd)"; echo "testing $B/ffmpeg"
W=$(mktemp -d); fail=0
want=$(cat "$T/all20.raw.sha256")
# portable helpers (macOS has shasum, not sha256sum/md5sum; stat differs)
hsh() { if command -v sha256sum >/dev/null 2>&1; then sha256sum | cut -d' ' -f1; else shasum -a 256 | cut -d' ' -f1; fi; }
fsz() { wc -c < "$1" | tr -d ' '; }
ff() { "$B/ffmpeg" -hide_banner -loglevel error -y "$@"; }
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 ($2 != $3)"; fail=1; fi; }
frames() { grep -v '^#' | awk -F, '{print $NF}' | hsh; }

ff -threads 1 -i "$T/all20.mp4" -f rawvideo -pix_fmt grayf32le "$W/dec.raw"
check "T1 decode bit-exact" "$(hsh < "$W/dec.raw")" "$want"

ff -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i "$W/dec.raw" -c:v dcx "$W/enc.mov"
ff -i "$W/enc.mov" -c copy -f framemd5 "$W/a.md5"; ff -i "$T/all20.mp4" -c copy -f framemd5 "$W/b.md5"
pa=$(grep -v '^#' "$W/a.md5" | awk -F, '{print $5, $6}' | hsh)
pb=$(grep -v '^#' "$W/b.md5" | awk -F, '{print $5, $6}' | hsh)
check "T2 encoder packets identical to C++ dcx ($(grep -vc '^#' "$W/a.md5") packets)" "$pa" "$pb"

ff -i "$W/enc.mov" -f rawvideo -pix_fmt grayf32le "$W/rt.raw"
check "T3 encode-decode round trip" "$(hsh < "$W/rt.raw")" "$want"

ff -threads 8 -i "$T/all20.mp4" -f rawvideo -pix_fmt grayf32le "$W/mt.raw"
check "T4 8-thread decode" "$(hsh < "$W/mt.raw")" "$want"

check "T5 ffprobe codec name" "$("$B/ffprobe" -v error -select_streams v:0 -show_entries stream=codec_name -of csv=p=0 "$T/all20.mp4" | tr -d '\r')" "dcx"

ff -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i "$W/dec.raw" -c:v dcx "$W/enc.mp4"
ff -i "$W/enc.mp4" -f rawvideo -pix_fmt grayf32le "$W/mp4.raw" 2>/dev/null
check "T6 write .mp4, read back bit-exact" "$(hsh < "$W/mp4.raw" 2>/dev/null)" "$want"

got=$(cat "$W/dec.raw" | "$B/ffmpeg" -hide_banner -loglevel error -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i - -c:v dcx -f mov -movflags frag_keyframe+empty_moov - \
      | "$B/ffmpeg" -hide_banner -loglevel error -i - -f rawvideo -pix_fmt grayf32le - | hsh)
check "T7 stdin/stdout pipes ('-') encode and decode bit-exact" "$got" "$want"

# colour video: 12 frames of Big Buck Bunny 360p (lossless y4m, (c) Blender Foundation, CC-BY 3.0)
ff -i "$T/bbb12.y4m" -c:v dcx "$W/col.mp4"
ref=$(ff -i "$T/bbb12.y4m" -f framemd5 - | frames)
dec=$(ff -i "$W/col.mp4" -f framemd5 - | frames)
check "T8 colour yuv420p y4m -> dcx mp4 -> decode bit-exact (12 frames)" "$dec" "$ref"
check "T9 decoded colour pixel format" "$("$B/ffprobe" -v error -select_streams v:0 -show_entries stream=pix_fmt -of csv=p=0 "$W/col.mp4" | tr -d '\r')" "yuv420p"

# dcxv: colour video with previous-frame prediction (keyframe every 5 frames here, 3 slices)
ff -i "$T/bbb12.y4m" -c:v dcxv -g 5 -slices 3 "$W/v.mp4"
check "T10 dcxv colour video -> decode bit-exact (12 frames)" "$(ff -i "$W/v.mp4" -f framemd5 - | frames)" "$ref"
check "T11 dcxv 8-thread decode bit-exact" "$(ff -threads 8 -i "$W/v.mp4" -f framemd5 - | frames)" "$ref"
k=$("$B/ffprobe" -v error -select_streams v:0 -show_entries packet=flags -of csv=p=0 "$W/v.mp4" | grep -c K)
check "T12 dcxv keyframes every 5 frames (12 frames -> 3 keyframes)" "$k" "3"
check "T13 old dcxv version-1 file still decodes bit-exact" "$(ff -i "$T/bbb12_dcxv_v1.mp4" -f framemd5 - | frames)" "$ref"
ff -i "$T/bbb12.y4m" -c:v dcxv -me 1 -g 5 -slices 3 "$W/vfull.mp4"
check "T14 dcxv exhaustive motion search (-me 1) bit-exact" "$(ff -i "$W/vfull.mp4" -f framemd5 - | frames)" "$ref"
pk=$(ff -i "$W/v.mp4" -c copy -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | hsh)
check "T15 dcxv packets byte-identical to the reference encoder (speed-ups must not change the bitstream)" "$pk" "$(tr -d '\r\n' < "$T/bbb12_dcxv_v2.pkt.sha256")"
echo "   sizes on 12 colour frames: dcx $(fsz "$W/col.mp4"), dcxv v1 $(fsz "$T/bbb12_dcxv_v1.mp4"), dcxv v2 fast $(fsz "$W/v.mp4"), dcxv v2 exhaustive $(fsz "$W/vfull.mp4") bytes"

echo "--- info (not gated)"
"$B/ffprobe" -v error -show_entries stream=codec_name,codec_tag_string,width,height,pix_fmt,r_frame_rate -of default=nw=1 "$T/all20.mp4"
( time ff -threads 4 -i "$T/all20.mp4" -f null - ) 2>&1 | grep real | sed 's/^/decode 20 depth frames, 4 threads: /'
rm -rf "$W"
[ "$fail" = 0 ] && echo "ALL TESTS PASS" || echo "SOME TESTS FAILED"
exit $fail
