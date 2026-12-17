#!/usr/bin/env bash
# dcxv version 3, NEON decoder against the scalar one and against x264 ultrafast, x265 and FFV1 on one thread and on
# all threads. 1080p 4:2:0, first NF frames of each clip: 5 8-bit Xiph clips and 9 native 10-bit AOM clips, the same
# 14 as research/dcxv-v3/BENCH_2026-12-03.md so the figures are comparable.
#
# FFmpeg n7.1 + dcx + libx264 + libx265 are built here, one binary for every codec, and test/ci_test.sh (T1-T28) runs
# on it. Decode timing: the C harness decbench (packets in memory, decode loop only); dcxv through libdcx once per
# decoder kind (0 scalar, 3 NEON, 4 NEON lockstep -- kinds this build cannot run report NOKIND and are skipped), the
# rivals through libavcodec. Every decode is hashed against the source in an untimed pass.
#
# dcxv_best is the SAME bitstream as dcxv_v3 (version 3 has been the encoder default since 2026-12-03), decoded by
# the kind the CPU picks for itself. Its row is therefore the vector-against-scalar figure on the real clips, not a
# version-2 comparison; it is named dcxv_best so nobody reads it as one.
#
# NEUTRAL CONTROL: a second harness, decbench_ctrl, built in the same job from a copy of the source in which two
# independent statement groups of the NEON step are written in the other order and a never-called function is linked
# ahead of the library. It is the same algorithm at different addresses, so the two must agree; a gap means the run
# cannot support a speed claim (equal-instruction builds differ 1-4 % on shared runners).
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
set -u
W=$(cd "$(dirname "$0")" && pwd)
[ -f "$W/config.env" ] && . "$W/config.env"
PY=$(command -v python3 || command -v python)
NF=${NF:-60}
REPS=${REPS:-3}
KINDS=${KINDS:-"0 3 4 1 2"}
GET="$PY $W/get_clip.py"
mkdir -p "$W/work" && cd "$W/work"
echo "== machine $(date -u +%FT%TZ)"
uname -a; echo "nproc $(nproc)"; lscpu | grep -E 'Model name|Architecture|^CPU\(s\)|Thread|Core|MHz|^Flags' | cut -c1-240
echo "dcx commit $(cat "$W/dcxsrc/COMMIT")"

echo "== tools $(date -u +%FT%TZ)"
sudo apt-get -qq update > /dev/null
sudo apt-get -qq install -y libx264-dev libx265-dev libnuma-dev pkg-config > /dev/null
[ "$(uname -m)" = x86_64 ] && sudo apt-get -qq install -y nasm > /dev/null
git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffsrc
cp -r "$W/dcxsrc/dcx" "$W/dcxsrc/apply.py" .
"$PY" apply.py ffsrc > apply.log
( cd ffsrc && ./configure --enable-gpl --enable-libx264 --enable-libx265 --disable-doc --disable-ffplay --disable-everything \
    --enable-decoder=dcx,dcxv,ffv1,h264,hevc,rawvideo --enable-encoder=dcx,dcxv,ffv1,libx264,libx265,rawvideo,wrapped_avframe \
    --enable-demuxer=mov,matroska,yuv4mpegpipe,rawvideo --enable-muxer=mp4,mov,matroska,framemd5,null,yuv4mpegpipe,rawvideo \
    --enable-parser=h264,hevc --enable-protocol=file,pipe,fd --enable-filter=null,crop,format,scale --enable-swscale \
    --extra-cflags=-ffp-contract=off > ../configure.log 2>&1 || { tail -30 ../configure.log; exit 1; }
  make -j"$(nproc)" ffmpeg ffprobe > ../make.log 2>&1 || { grep -iE "error" ../make.log | head -20; exit 1; } ) || exit 1
DCX="$PWD/ffsrc/ffmpeg"; FULL="$DCX"; TESTDIR="$PWD/ffsrc"
EXL=$(sed -n 's/^EXTRALIBS[-a-z]*=//p' ffsrc/ffbuild/config.mak | tr '\n' ' ')
gcc --version | head -1

# the control copy: the same algorithm, two independent statement groups in the other order
cp -r "$W/dcxsrc" dcxctrl
sed -i 's|s->O2 = s->O1; s->O1 = O; s->R3 = s->R2; s->R2 = s->R1; s->R1 = TRr;|s->R3 = s->R2; s->R2 = s->R1; s->R1 = TRr; s->O2 = s->O1; s->O1 = O;|' dcxctrl/dcx/dcxv3_neon.h
if diff -q "$W/dcxsrc/dcx/dcxv3_neon.h" dcxctrl/dcx/dcxv3_neon.h > /dev/null; then echo "CONTROL EDIT DID NOT APPLY"; else echo "control edit applied"; fi
cat > pad.c <<'PADEOF'
/* never called: it only moves the library's code to different addresses (neutral control) */
static volatile int dcxv3_ctrl_sink[256];
int dcxv3_ctrl_pad(int x);
int dcxv3_ctrl_pad(int x) { int i; for (i = 0; i < 256; i++) { x = x * 1103515245 + i; dcxv3_ctrl_sink[i] = x; } return x; }
PADEOF
build_bench() {           # build_bench <out> <src dir> [extra objects]
  gcc -O2 -ffp-contract=off -pthread -I ffsrc -I "$2" -DWITH_LIBDCX ${3:-} "$W/decbench.c" "$2/lib/dcx.c" \
    ffsrc/libavformat/libavformat.a ffsrc/libavcodec/libavcodec.a ffsrc/libswresample/libswresample.a ffsrc/libavutil/libavutil.a \
    $EXL -lm -o "$1" > "$1.build.log" 2>&1 && echo "$1 built" || { echo "$1 BUILD FAILED"; head -20 "$1.build.log"; }
}
gcc -O2 -c pad.c -o pad.o
build_bench decbench "$W/dcxsrc"
build_bench decbench_ctrl "$PWD/dcxctrl" "pad.o"
[ -x decbench ] || exit 1
"$DCX" -hide_banner -version | head -1
echo "decoder kinds this build offers (probed on a tiny file later): KINDS=$KINDS"

echo "== quantiser ladders and the width guard, on this machine's own intrinsics"
gcc -O2 -I "$W/dcxsrc" -o qtest "$W/qtest.c" -lm 2>&1 | head -5 && ./qtest || echo "QTEST BUILD/RUN FAILED"

echo "== FFmpeg tests (test/ci_test.sh) $(date -u +%FT%TZ)"
if [ -z "${SKIP_CI:-}" ]; then
  bash "$W/dcxsrc/test/ci_test.sh" "$TESTDIR" > ci_test.log 2>&1; echo "ci_test exit code $?"
  grep -E "^(PASS|FAIL)" ci_test.log; echo "ci_test: $(grep -c '^PASS' ci_test.log) pass, $(grep -c '^FAIL' ci_test.log) fail"; tail -2 ci_test.log
fi

echo "== clips (first $NF frames) $(date -u +%FT%TZ)"
X=https://media.xiph.org/video
CLIPS8=${CLIPS8-"crowd_run_1080p50 park_joy_1080p50 pedestrian_area_1080p25 riverbed_1080p25 OldTownCross_1920x1080p50"}
CLIPS10=${CLIPS10-"Aerial3200_1920x1080_5994_10bit_420 Boat_1920x1080_5994_10bit_420 DinnerSceneCropped_1920x1080_2997fps_10bit_420 FoodMarket_1920x1080_5994_10bit_420 RitualDance_1920x1080_5994_10bit_420 ToddlerFountain_1920x1080_2997fps_10bit_420 TunnelFlag_1920x1080_5994_10bit_420 MeridianShore_1920x1080_5994_hdr10 SolLevanteDragons_1920x1080p24_hdr10"}
fp() { "$1" -hide_banner -loglevel error -threads 4 -i "$2" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1; }
echo "clip,bits,codec,bytes,frames,bitexact" > sizes.csv
: > harness.txt
for c in $CLIPS8 $CLIPS10; do
  case $c in OldTown*|*10bit*) u=$X/aomctc/test_set/a2_2k;; *hdr10*) u=$X/aomctc/test_set/hdr2_2k;; *) u=$X/derf/y4m;; esac
  y=$c.y4m; $GET $u/$c.y4m $y $NF
  [ -s "$y" ] || { echo "NO CLIP $c"; continue; }
  b=8; case $c in *10bit*|*hdr10*) b=10;; esac
  ref=$(fp "$FULL" "$y")
  nfr=$("$FULL" -hide_banner -loglevel error -i "$y" -f framemd5 - | grep -vc '^#')
  ./decbench hash "$y" | sed "s/^HASH /SRCHASH /" >> harness.txt
  for cfg in "dcxv_best|mp4|-c:v dcxv -g 250 -workers 64" \
             "dcxv_v3|mp4|-c:v dcxv -dcxv_version 3 -g 250 -workers 64" \
             "x264_ultrafast|mkv|-c:v libx264 -qp 0 -preset ultrafast" \
             "x265|mkv|-c:v libx265 -x265-params lossless=1:log-level=error -preset medium" \
             "ffv1|mkv|-c:v ffv1 -level 3 -coder 1 -context 1 -g 1 -slices 12"; do
    IFS='|' read -r name ext args <<< "$cfg"
    out=${c}__$name.$ext
    "$DCX" -hide_banner -nostats -y -i "$y" $args "$out" > enc.log 2>&1
    [ -s "$out" ] || { echo "$c,$b,$name,0,$nfr,failed" | tee -a sizes.csv; tail -3 enc.log; rm -f "$out"; continue; }
    ok=no; [ "$(fp "$DCX" "$out")" = "$ref" ] && ok=yes
    echo "$c,$b,$name,$(wc -c < "$out" | tr -d ' '),$nfr,$ok" | tee -a sizes.csv
  done
  for r in $(seq 1 $REPS); do
    for f in ${c}__*.*; do
      case $f in
        *__dcxv_v3.*) DCXSIMD="$KINDS" ./decbench time "$f" 1 1 1 0 | awk -v r=$r '$1=="TIME"{$5=r} {print}' >> harness.txt
                      DCXSIMD="$KINDS" ./decbench_ctrl time "$f" 1 1 1 0 | sed 's/ lib/ ctl/' | awk -v r=$r '$1=="TIME"{$5=r} {print}' >> harness.txt ;;
        *__dcxv_best.*) ./decbench time "$f" 1 1 1 0 | awk -v r=$r '$1=="TIME"{$5=r} {print}' >> harness.txt ;;
        *)            ./decbench time "$f" 1 0 1 0 | awk -v r=$r '$1=="TIME"{$5=r} {print}' >> harness.txt ;;
      esac
    done
  done
  rm -f "$y" ${c}__*.*
  echo "clip $c done $(date -u +%FT%TZ)"
done
echo "== raw"; cat sizes.csv; cat harness.txt
echo "== done $(date -u +%FT%TZ)"
