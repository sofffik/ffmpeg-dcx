#!/usr/bin/env bash
# Tests the dcx codec inside a built FFmpeg. usage: test/ci_test.sh <ffmpeg build dir>
# T1 decode all20.mp4 (made by the C++ dcx tool) -> bit-exact original depth (sha256)
# T2 FFmpeg's dcx encoder writes byte-identical packets to the C++ tool
# T3 encode -> decode round trip through FFmpeg is bit-exact
# T4 frame-threaded decode (8 threads) is bit-exact
# T5 ffprobe names the codec
set -u
B="$1"; T="$(cd "$(dirname "$0")" && pwd)"; W=$(mktemp -d); fail=0
want=$(cat "$T/all20.raw.sha256")
ff() { "$B/ffmpeg" -hide_banner -loglevel error -y "$@"; }
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 ($2 != $3)"; fail=1; fi; }

ff -threads 1 -i "$T/all20.mp4" -f rawvideo -pix_fmt grayf32le "$W/dec.raw"
check "T1 decode bit-exact" "$(sha256sum "$W/dec.raw" | cut -d' ' -f1)" "$want"

ff -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i "$W/dec.raw" -c:v dcx "$W/enc.mov"
ff -i "$W/enc.mov" -c copy -f framemd5 "$W/a.md5"; ff -i "$T/all20.mp4" -c copy -f framemd5 "$W/b.md5"
pa=$(grep -v '^#' "$W/a.md5" | awk -F, '{print $5, $6}' | md5sum | cut -d' ' -f1)
pb=$(grep -v '^#' "$W/b.md5" | awk -F, '{print $5, $6}' | md5sum | cut -d' ' -f1)
check "T2 encoder packets identical to C++ dcx ($(grep -vc '^#' "$W/a.md5") packets)" "$pa" "$pb"

ff -i "$W/enc.mov" -f rawvideo -pix_fmt grayf32le "$W/rt.raw"
check "T3 encode-decode round trip" "$(sha256sum "$W/rt.raw" | cut -d' ' -f1)" "$want"

ff -threads 8 -i "$T/all20.mp4" -f rawvideo -pix_fmt grayf32le "$W/mt.raw"
check "T4 8-thread decode" "$(sha256sum "$W/mt.raw" | cut -d' ' -f1)" "$want"

check "T5 ffprobe codec name" "$("$B/ffprobe" -v error -select_streams v:0 -show_entries stream=codec_name -of csv=p=0 "$T/all20.mp4")" "dcx"

ff -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i "$W/dec.raw" -c:v dcx "$W/enc.mp4"
ff -i "$W/enc.mp4" -f rawvideo -pix_fmt grayf32le "$W/mp4.raw" 2>/dev/null
check "T6 write .mp4, read back bit-exact" "$(sha256sum "$W/mp4.raw" 2>/dev/null | cut -d' ' -f1)" "$want"

got=$(cat "$W/dec.raw" | "$B/ffmpeg" -hide_banner -loglevel error -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i - -c:v dcx -f mov -movflags frag_keyframe+empty_moov - \
      | "$B/ffmpeg" -hide_banner -loglevel error -i - -f rawvideo -pix_fmt grayf32le - | sha256sum | cut -d' ' -f1)
check "T7 stdin/stdout pipes ('-') encode and decode bit-exact" "$got" "$want"

# colour video: 12 frames of Big Buck Bunny 360p (lossless y4m, (c) Blender Foundation, CC-BY 3.0)
ff -i "$T/bbb12.y4m" -c:v dcx "$W/col.mp4"
ref=$(ff -i "$T/bbb12.y4m" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1)
dec=$(ff -i "$W/col.mp4" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1)
check "T8 colour yuv420p y4m -> dcx mp4 -> decode bit-exact (12 frames)" "$dec" "$ref"
check "T9 decoded colour pixel format" "$("$B/ffprobe" -v error -select_streams v:0 -show_entries stream=pix_fmt -of csv=p=0 "$W/col.mp4")" "yuv420p"

# dcxv: colour video with previous-frame prediction (keyframe every 5 frames here, 3 slices)
ff -i "$T/bbb12.y4m" -c:v dcxv -g 5 -slices 3 "$W/v.mp4"
dec=$(ff -i "$W/v.mp4" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1)
check "T10 dcxv colour video -> decode bit-exact (12 frames)" "$dec" "$ref"
dec=$(ff -threads 8 -i "$W/v.mp4" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1)
check "T11 dcxv 8-thread decode bit-exact" "$dec" "$ref"
k=$("$B/ffprobe" -v error -select_streams v:0 -show_entries packet=flags -of csv=p=0 "$W/v.mp4" | grep -c K)
check "T12 dcxv keyframes every 5 frames (12 frames -> 3 keyframes)" "$k" "3"
echo "   sizes on 12 colour frames: dcx $(stat -c %s "$W/col.mp4") bytes, dcxv $(stat -c %s "$W/v.mp4") bytes"

echo "--- info (not gated)"
ls -l "$T/all20.mp4" "$W/enc.mov" | awk '{print $5, $NF}'
"$B/ffprobe" -v error -show_entries stream=codec_name,codec_tag_string,width,height,pix_fmt,r_frame_rate,nb_read_frames -count_frames -of default=nw=1 "$T/all20.mp4"
( time ff -threads 4 -i "$T/all20.mp4" -f null - ) 2>&1 | grep real | sed 's/^/decode 20 frames, 4 threads: /'
( time ff -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i "$W/dec.raw" -threads 4 -c:v dcx -f null - ) 2>&1 | grep real | sed 's/^/encode 20 frames, 4 threads: /'
rm -rf "$W"
exit $fail
