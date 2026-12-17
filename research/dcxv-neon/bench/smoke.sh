#!/usr/bin/env bash
# dcxv version 3 NEON decoder: correctness and a first speed reading on the GitHub ARM runner.
# Builds libdcx + test/v3_check + the decode harness with the runner's own gcc, checks the NEON decoder
# byte-for-byte against the scalar one on every sample format, keyframe interval and slice count, then reports
# scalar / NEON / NEON-lockstep decode speed on one 1080p clip. No FFmpeg build, so it finishes in minutes.
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
set -u
W=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$W/work" && cd "$W/work"
echo "== machine $(date -u +%FT%TZ)"
uname -a; nproc; lscpu | grep -E 'Model name|Architecture|^CPU\(s\)|BogoMIPS|^Flags' | cut -c1-200
echo "dcx commit $(cat "$W/dcxsrc/COMMIT" 2>/dev/null)"
gcc --version | head -1

echo "== build"
gcc -O2 -ffp-contract=off -pthread -I "$W/dcxsrc" -Wall -Wextra \
    -o v3_check "$W/dcxsrc/test/v3_check.c" "$W/dcxsrc/lib/dcx.c" -lm 2>&1 | head -30
command -v clang >/dev/null && { echo "-- clang alignment check"; clang -O2 -fsyntax-only -Wall -Wextra -Walign-mismatch \
    -I "$W/dcxsrc" "$W/dcxsrc/lib/dcx.c" 2>&1 | head -20; echo "clang exit $?"; }
[ -x v3_check ] || { echo "V3_CHECK BUILD FAILED"; exit 1; }
gcc -O2 -ffp-contract=off -pthread -I "$W/dcxsrc" -DDCXV3_NO_SIMD \
    -o v3_check_noneon "$W/dcxsrc/test/v3_check.c" "$W/dcxsrc/lib/dcx.c" -lm 2>&1 | head -10
sudo apt-get -qq update > /dev/null 2>&1
sudo apt-get -qq install -y ffmpeg libavcodec-dev libavformat-dev libavutil-dev > apt.log 2>&1 || cat apt.log
ffmpeg -hide_banner -version | head -1
gcc -O2 -ffp-contract=off -pthread -I "$W/dcxsrc" -DWITH_LIBDCX -Wall -Wextra \
    "$W/decbench.c" "$W/dcxsrc/lib/dcx.c" $(pkg-config --cflags --libs libavformat libavcodec libavutil) -lm \
    -o decbench 2>&1 | head -30
[ -x decbench ] && echo "decbench built" || echo "DECBENCH BUILD FAILED (needed by the full job)"

echo "== the FFmpeg patch copies every dcx file it needs (the first full bench died here)"
git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffchk 2>/dev/null \
  && python3 "$W/dcxsrc/apply.py" ffchk > apply.log 2>&1 \
  && for f in "$W/dcxsrc"/dcx/*.h "$W/dcxsrc"/dcx/*.c; do
       [ -f "ffchk/libavcodec/$(basename "$f")" ] || echo "NOT COPIED INTO FFmpeg: $(basename "$f")"
     done && echo "apply.py copies every file in dcx/"

echo "== the quantiser and width-guard tests, on real intrinsics"
gcc -O2 -I "$W/dcxsrc" -o qtest "$W/qtest.c" -lm 2>&1 | head -5 && ./qtest

echo "== the kinds this build offers"
./v3_check "$W/dcxsrc/test/bbb12.y4m" 12 3 12 250

echo "== every format x keyframe interval x slice count, NEON against scalar"
for f in "317x181 yuv420p odd420" "9x64 yuv420p narrow9" "33x35 yuv420p narrow33" "352x288 yuv420p10le ten420" \
         "352x288 yuv422p10le ten422" "352x288 yuv444p e444" "352x288 gray egray" "352x288 gray10le egray10" \
         "352x288 yuv422p e422" "640x360 yuv420p base420"; do
  set -- $f
  ffmpeg -v error -f lavfi -i "testsrc2=size=$1:rate=25:duration=0.5" -pix_fmt $2 -strict -1 -y $3.y4m
done
nfail=0; ncase=0
for c in odd420 narrow9 narrow33 ten420 ten422 e444 egray egray10 e422 base420; do
  for g in 1 2 250; do
    for s in 1 4 12; do
      ncase=$((ncase + 1))
      if ! out=$(./v3_check $c.y4m 12 0 $s $g 2>&1); then
        nfail=$((nfail + 1)); echo "NOT EXACT: $c gop=$g slices=$s"; echo "$out" | grep -iE 'not exact|fail'
      fi
    done
  done
done
echo "FORMAT MATRIX: $ncase cases, $nfail not bit-exact"

echo "== speed on one 1080p clip (median of 5), NEON vs scalar"
python3 "$W/get_clip.py" https://media.xiph.org/video/derf/y4m/crowd_run_1080p50.y4m crowd.y4m 20
./v3_check crowd.y4m 20 5 12 250
echo "-- same clip, 1 slice (one thread, no slice parallelism in the timing)"
./v3_check crowd.y4m 20 5 1 250
echo "-- build with DCXV3_NO_SIMD (scalar only), as a cross-check on the scalar figure"
./v3_check_noneon crowd.y4m 20 5 12 250
echo "== done $(date -u +%FT%TZ)"
