#!/usr/bin/env bash
# Proof run for the encoder-only map refresh: all 14 benchmark clips, v2 / v3 as on main (map_period 0) / v3 new default,
# per-frame sizes (sizes at 30, 60, 120 frames and the whole clip follow because the encoder is causal), every frame decoded and
# compared, encode and decode time; and test/ci_test.sh T1-T27 on FFmpeg n7.1 + this dcx built here.
# Linux x64: the 5 8-bit Xiph clips; Linux ARM: the 9 10-bit AOM clips; Windows: nothing (bytes are the same everywhere).
set -u
W=$(cd "$(dirname "$0")" && pwd)
PY=""; for c in python3 python; do command -v $c >/dev/null && $c -c "import sys" 2>/dev/null && { PY=$(command -v $c); break; }; done
mkdir -p "$W/work" && cd "$W/work"
echo "== machine"; uname -a; lscpu 2>/dev/null | grep -E 'Model name'; echo "dcx commit $(cat "$W/src/COMMIT")"
case "${OSK:-$(uname -s)}" in MINGW*|MSYS*|CYGWIN*) echo "windows job: nothing to do"; exit 0;; esac
X=https://media.xiph.org/video
case "${ARCH:-$(uname -m)}" in
  x86_64) CL=${CL:-"crowd_run_1080p50 park_joy_1080p50 pedestrian_area_1080p25 riverbed_1080p25 OldTownCross_1920x1080p50"} ;;
  *)      CL=${CL:-"Aerial3200_1920x1080_5994_10bit_420 Boat_1920x1080_5994_10bit_420 DinnerSceneCropped_1920x1080_2997fps_10bit_420 FoodMarket_1920x1080_5994_10bit_420 RitualDance_1920x1080_5994_10bit_420 ToddlerFountain_1920x1080_2997fps_10bit_420 TunnelFlag_1920x1080_5994_10bit_420 MeridianShore_1920x1080_5994_hdr10 SolLevanteDragons_1920x1080p24_hdr10"} ;;
esac
NF=${NF:-250}
gcc -O2 -ffp-contract=off -pthread -o lenlab "$W/src/research/dcxv-v3/mapfix/lenlab.c" -lm 2> build.log || { cat build.log; exit 1; }
if [ -z "${SKIP_CI:-}" ]; then
  echo "== FFmpeg n7.1 + dcx build, test/ci_test.sh"
  ( sudo apt-get -qq update >/dev/null; git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffsrc 2>/dev/null
    cp -r "$W/src/dcx" "$W/src/apply.py" . && "$PY" apply.py ffsrc > apply.log
    cd ffsrc && ./configure --enable-gpl --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-pthreads \
      --enable-decoder=dcx,dcxv,dcxa,rawvideo,pcm_s16le,pcm_s24le,pcm_s32le --enable-encoder=dcx,dcxv,dcxa,rawvideo,wrapped_avframe,pcm_s16le,pcm_s24le,pcm_s32le \
      --enable-demuxer=mov,rawvideo,yuv4mpegpipe,wav --enable-muxer=mov,mp4,rawvideo,framemd5,null,yuv4mpegpipe,wav \
      --enable-filter=aformat,anull,aresample,crop,format,scale --enable-swscale --enable-protocol=file,pipe,fd \
      --extra-cflags=-ffp-contract=off > ../configure.log 2>&1 && make -j"$(nproc)" ffmpeg ffprobe > ../make.log 2>&1 ) \
    || { echo "FFmpeg build failed"; tail -20 configure.log make.log; }
  [ -x ffsrc/ffmpeg ] && { bash "$W/src/test/ci_test.sh" ffsrc > ci_test.log 2>&1; echo "ci_test exit code $?"; grep -E "^(PASS|FAIL)" ci_test.log;
                           echo "ci_test: $(grep -c '^PASS' ci_test.log) pass, $(grep -c '^FAIL' ci_test.log) fail"; tail -2 ci_test.log; }
fi
set -- $CL
while [ $# -gt 0 ]; do                                 # two clips at a time, three encoders each
  batch="$1 ${2:-}"; shift; [ $# -gt 0 ] && shift
  for c in $batch; do
    case $c in OldTown*|*10bit*) u=$X/aomctc/test_set/a2_2k;; *hdr10*) u=$X/aomctc/test_set/hdr2_2k;; *) u=$X/derf/y4m;; esac
    ${GETCLIP:-$PY "$W/get_clip.py"} $u/$c.y4m $c.y4m $NF
  done
  for c in $batch; do
    ./lenlab $c.y4m $NF 250 v2 > ${c}_v2.txt 2>&1 & ./lenlab $c.y4m $NF 250 v3:0:0 > ${c}_old.txt 2>&1 & ./lenlab $c.y4m $NF 250 v3 > ${c}_new.txt 2>&1 &
  done
  wait
  for c in $batch; do rm -f $c.y4m; echo "clip $c done $(date +%T)"; done
done
"$PY" "$W/src/research/dcxv-v3/mapfix/len_table.py" .
echo "== raw"; for f in *_v2.txt *_old.txt *_new.txt; do echo "## $f"; grep -E "^(F|T|#) " $f; done
echo "== done $(date +%T)"
