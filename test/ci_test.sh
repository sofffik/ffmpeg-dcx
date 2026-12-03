#!/usr/bin/env bash
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Tests dcx and dcxv inside a built FFmpeg. Works on Linux, macOS and Windows (Git Bash).
# usage: bash test/ci_test.sh [ffmpeg build folder]   (default: the ffmpeg folder next to test/, or the current folder)
# T1-T7  dcx 32-bit depth: decode, packets identical to the reference file, round trip, threads, ffprobe, .mp4, pipes
# T8-T9  dcx 8-bit colour
# T10-T15 dcxv colour video, bitstream version 2 (-dcxv_version 2): decode, threads, keyframes, version-1 files, exhaustive search,
#         packets byte-identical to the reference encoder
# T16-T20 dcxv 10-bit, version 2: 4:2:0 round trip, threads, exhaustive search, 4:2:2 / 4:4:4 / grey, packets identical to the reference
# T21-T27 dcxv bitstream version 3 (-dcxv_version 3): round trip, threads, keyframe intervals, every format, odd and
#         narrow sizes, 10-bit, packets identical to the reference encoder (libdcx)
# T28    the default encoder writes version 3 (packets equal to -dcxv_version 3)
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
want=$(cat "$T/synth20.raw.sha256")
# portable helpers (macOS has shasum, not sha256sum/md5sum; stat differs)
hsh() { if command -v sha256sum >/dev/null 2>&1; then sha256sum | cut -d' ' -f1; else shasum -a 256 | cut -d' ' -f1; fi; }
fsz() { wc -c < "$1" | tr -d ' '; }
ff() { "$B/ffmpeg" -hide_banner -loglevel error -y "$@"; }
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 ($2 != $3)"; fail=1; fi; }
frames() { grep -v '^#' | awk -F, '{print $NF}' | hsh; }

ff -threads 1 -i "$T/synth20.mp4" -f rawvideo -pix_fmt grayf32le "$W/dec.raw"
check "T1 decode bit-exact" "$(hsh < "$W/dec.raw")" "$want"

ff -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i "$W/dec.raw" -c:v dcx "$W/enc.mov"
ff -i "$W/enc.mov" -c copy -f framemd5 "$W/a.md5"; ff -i "$T/synth20.mp4" -c copy -f framemd5 "$W/b.md5"
pa=$(grep -v '^#' "$W/a.md5" | awk -F, '{print $5, $6}' | hsh)
pb=$(grep -v '^#' "$W/b.md5" | awk -F, '{print $5, $6}' | hsh)
check "T2 encoder packets identical to the reference file test/synth20.mp4 ($(grep -vc '^#' "$W/a.md5") packets)" "$pa" "$pb"

ff -i "$W/enc.mov" -f rawvideo -pix_fmt grayf32le "$W/rt.raw"
check "T3 encode-decode round trip" "$(hsh < "$W/rt.raw")" "$want"

ff -threads 8 -i "$T/synth20.mp4" -f rawvideo -pix_fmt grayf32le "$W/mt.raw"
check "T4 8-thread decode" "$(hsh < "$W/mt.raw")" "$want"

check "T5 ffprobe codec name" "$("$B/ffprobe" -v error -select_streams v:0 -show_entries stream=codec_name -of csv=p=0 "$T/synth20.mp4" | tr -d '\r')" "dcx"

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
ff -i "$T/bbb12.y4m" -c:v dcxv -dcxv_version 2 -g 5 -slices 3 "$W/v.mp4"
check "T10 dcxv colour video -> decode bit-exact (12 frames)" "$(ff -i "$W/v.mp4" -f framemd5 - | frames)" "$ref"
check "T11 dcxv 8-thread decode bit-exact" "$(ff -threads 8 -i "$W/v.mp4" -f framemd5 - | frames)" "$ref"
k=$("$B/ffprobe" -v error -select_streams v:0 -show_entries packet=flags -of csv=p=0 "$W/v.mp4" | grep -c K)
check "T12 dcxv keyframes every 5 frames (12 frames -> 3 keyframes)" "$k" "3"
check "T13 old dcxv version-1 file still decodes bit-exact" "$(ff -i "$T/bbb12_dcxv_v1.mp4" -f framemd5 - | frames)" "$ref"
ff -i "$T/bbb12.y4m" -c:v dcxv -dcxv_version 2 -me 1 -g 5 -slices 3 "$W/vfull.mp4"
check "T14 dcxv exhaustive motion search (-me 1) bit-exact" "$(ff -i "$W/vfull.mp4" -f framemd5 - | frames)" "$ref"
pk=$(ff -i "$W/v.mp4" -c copy -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | hsh)
check "T15 dcxv packets byte-identical to the reference encoder (speed-ups must not change the bitstream)" "$pk" "$(tr -d '\r\n' < "$T/bbb12_dcxv_v2.pkt.sha256")"
echo "   sizes on 12 colour frames: dcx $(fsz "$W/col.mp4"), dcxv v1 $(fsz "$T/bbb12_dcxv_v1.mp4"), dcxv v2 fast $(fsz "$W/v.mp4"), dcxv v2 exhaustive $(fsz "$W/vfull.mp4") bytes"

# dcxv 10-bit: 6 frames of Big Buck Bunny 320x180 with true 10-bit samples (each one the sum of 2x2 8-bit samples)
S10=320x180
t10() { ff -f rawvideo -pix_fmt "$1" -s "$S10" -r 24 -i "$T/bbb6_10bit.yuv" "${@:2}"; }
ref10=$(t10 yuv420p10le -f framemd5 - | frames)
t10 yuv420p10le -c:v dcxv -dcxv_version 2 -g 4 -slices 3 "$W/v10.mp4"
nfr() { grep -vc '^#'; }                          # number of frames in a framemd5 listing
check "T16 dcxv 10-bit 4:2:0 -> decode bit-exact (6 frames)" "$(ff -i "$W/v10.mp4" -f framemd5 - | frames) $(ff -i "$W/v10.mp4" -f framemd5 - | nfr) frames" "$ref10 6 frames"
pf10=$("$B/ffprobe" -v error -select_streams v:0 -show_entries stream=pix_fmt -of csv=p=0 "$W/v10.mp4" | tr -d '\r')
check "T17 dcxv 10-bit 8-thread decode bit-exact, pixel format $pf10" "$(ff -threads 8 -i "$W/v10.mp4" -f framemd5 - | frames)$pf10" "${ref10}yuv420p10le"
t10 yuv420p10le -c:v dcxv -dcxv_version 2 -me 1 -g 4 -slices 3 "$W/v10full.mp4"
check "T18 dcxv 10-bit exhaustive motion search (-me 1) bit-exact" "$(ff -i "$W/v10full.mp4" -f framemd5 - | frames)" "$ref10"
got10=""; want10=""
for pfn in yuv422p10le:9:320x90 yuv444p10le:3:320x180 gray10le:9:320x180; do   # the same samples read in the other 10-bit
  pf=${pfn%%:*}; n=${pfn#*:}; S10=${n#*:}; n=${n%:*}                           # layouts, sized so the file is whole frames
  t10 $pf -frames:v $n -c:v dcxv -dcxv_version 2 -g 4 -slices 2 "$W/v10_$pf.mp4"
  got10="$got10$(ff -i "$W/v10_$pf.mp4" -f framemd5 - | frames) $(ff -i "$W/v10_$pf.mp4" -f framemd5 - | nfr) "
  want10="$want10$(t10 $pf -frames:v $n -f framemd5 - | frames) $n "
done
check "T19 dcxv 10-bit 4:2:2, 4:4:4 and grey -> decode bit-exact" "$got10" "$want10"
pk10=$(ff -i "$W/v10.mp4" -c copy -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | hsh)
check "T20 dcxv 10-bit packets byte-identical to the reference encoder" "$pk10" "$(tr -d '\r\n' < "$T/bbb6_10bit_dcxv.pkt.sha256")"
echo "   sizes on 6 10-bit frames (raw 1036800 bytes): dcxv fast $(fsz "$W/v10.mp4"), exhaustive $(fsz "$W/v10full.mp4") bytes"

# dcxv bitstream version 3: same block decisions as version 2, laid out for fast decoding (dcxv3.h)
pkh() { ff -i "$1" -c copy -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | hsh; }
ff -i "$T/bbb12.y4m" -c:v dcxv -dcxv_version 3 -g 5 -slices 3 "$W/v3.mp4"
check "T21 dcxv version 3 -> decode bit-exact (12 frames)" "$(ff -i "$W/v3.mp4" -f framemd5 - | frames)" "$ref"
check "T22 dcxv version 3, 8-thread decode bit-exact" "$(ff -threads 8 -i "$W/v3.mp4" -f framemd5 - | frames)" "$ref"
got=""; want=""
for g in 1 2 250; do
  ff -i "$T/bbb12.y4m" -c:v dcxv -dcxv_version 3 -g $g -slices 4 "$W/v3g$g.mp4"
  got="$got$(ff -threads 3 -i "$W/v3g$g.mp4" -f framemd5 - | frames) "; want="$want$ref "
done
check "T23 dcxv version 3 with keyframe intervals 1, 2 and 250 bit-exact" "$got" "$want"
got=""; want=""
for vf in "format=yuv422p" "format=yuv444p" "format=gray" "crop=317:181:3:5" "crop=9:64:100:50" "crop=33:35:0:0,format=yuv444p"; do
  ff -i "$T/bbb12.y4m" -frames:v 7 -vf "$vf" "$W/v3src.y4m"    # written once: format conversions can differ between runs
  ff -i "$W/v3src.y4m" -c:v dcxv -dcxv_version 3 -g 4 -slices 5 "$W/v3f.mp4"
  got="$got$(ff -threads 2 -i "$W/v3f.mp4" -f framemd5 - | frames) "
  want="$want$(ff -i "$W/v3src.y4m" -f framemd5 - | frames) "
done
check "T24 dcxv version 3: 4:2:2, 4:4:4, grey, odd size 317x181, narrow 9x64 and 33x35 bit-exact" "$got" "$want"
t10 yuv420p10le -c:v dcxv -dcxv_version 3 -g 4 -slices 3 "$W/v3_10.mp4"
check "T25 dcxv version 3, 10-bit 4:2:0 bit-exact, 1 and 8 threads" \
  "$(ff -i "$W/v3_10.mp4" -f framemd5 - | frames) $(ff -threads 8 -i "$W/v3_10.mp4" -f framemd5 - | frames)" "$ref10 $ref10"
got10=""; want10=""
for pfn in yuv422p10le:9:320x90 yuv444p10le:3:320x180 gray10le:9:320x180; do
  pf=${pfn%%:*}; n=${pfn#*:}; S10=${n#*:}; n=${n%:*}
  t10 $pf -frames:v $n -c:v dcxv -dcxv_version 3 -g 4 -slices 2 "$W/v3_10_$pf.mp4"
  got10="$got10$(ff -i "$W/v3_10_$pf.mp4" -f framemd5 - | frames) $(ff -i "$W/v3_10_$pf.mp4" -f framemd5 - | nfr) "
  want10="$want10$(t10 $pf -frames:v $n -f framemd5 - | frames) $n "
done
S10=320x180
check "T26 dcxv version 3, 10-bit 4:2:2, 4:4:4 and grey bit-exact" "$got10" "$want10"
check "T27 dcxv version 3 packets byte-identical to the reference encoder (8-bit and 10-bit)" \
  "$(pkh "$W/v3.mp4") $(pkh "$W/v3_10.mp4")" "$(tr -d '\r\n' < "$T/bbb12_dcxv_v3.pkt.sha256") $(tr -d '\r\n' < "$T/bbb6_10bit_dcxv_v3.pkt.sha256")"
echo "   sizes on 12 colour frames: dcxv v2 $(fsz "$W/v.mp4"), v3 $(fsz "$W/v3.mp4") bytes; 6 10-bit frames: v2 $(fsz "$W/v10.mp4"), v3 $(fsz "$W/v3_10.mp4") bytes"

ff -i "$T/bbb12.y4m" -c:v dcxv -g 5 -slices 3 "$W/vdef.mp4"
check "T28 the default dcxv encoder writes version 3 (packets equal to -dcxv_version 3)" "$(pkh "$W/vdef.mp4")" "$(pkh "$W/v3.mp4")"

echo "--- info (not gated)"
"$B/ffprobe" -v error -show_entries stream=codec_name,codec_tag_string,width,height,pix_fmt,r_frame_rate -of default=nw=1 "$T/synth20.mp4"
( time ff -threads 4 -i "$T/synth20.mp4" -f null - ) 2>&1 | grep real | sed 's/^/decode 20 depth frames, 4 threads: /'
rm -rf "$W"
[ "$fail" = 0 ] && echo "ALL TESTS PASS" || echo "SOME TESTS FAILED"
exit $fail
