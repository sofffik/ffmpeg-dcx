#!/usr/bin/env bash
# dcxv version 2 and version 3 against x264 lossless (veryslow / medium / ultrafast), x265 lossless and FFV1:
# file size, encode speed, decode speed on one thread and on all threads, every decode checked bit-exact.
# One job per OS on GitHub runners (Windows x64, Linux x64, Linux ARM). 1080p 4:2:0, first NF frames of each clip:
# 5 8-bit Xiph clips and 9 native 10-bit clips of the AOM common test set.
# Linux jobs: FFmpeg n7.1 + dcx + libx264 + libx265 built here, one binary for every codec; test/ci_test.sh runs on it.
# Windows job: the shipped dcx FFmpeg (bin/) for dcxv, BtbN FFmpeg n8.1 for the rivals; test/ci_test.sh runs on bin/.
# Decode timing: C harness decbench (packets in memory, decode loop only); libdcx for dcxv, libavcodec for the rest
# (on Linux dcxv is timed through both). Encode timing: the ffmpeg command line with -benchmark (wall and CPU seconds).
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
set -u
W=$(cd "$(dirname "$0")" && pwd)
[ -f "$W/config.env" ] && . "$W/config.env"
PY=""; for c in python python3; do command -v $c >/dev/null && $c -c "import sys" 2>/dev/null && { PY=$(command -v $c); break; }; done; [ -n "$PY" ] || { echo "no python"; exit 1; }
NF=${NF:-60}
REPS=${REPS:-3}
GET=${GETCLIP:-"$PY $W/get_clip.py"}
mkdir -p "$W/work" && cd "$W/work"
OS=$(uname -s)
echo "== machine"; uname -a; echo "nproc $(nproc)"
case "$OS" in
  MINGW*|MSYS*|CYGWIN*) powershell -NoProfile -c "(Get-CimInstance Win32_Processor) | Select Name,NumberOfCores,NumberOfLogicalProcessors,MaxClockSpeed | Format-List" ;;
  *) lscpu | grep -E 'Model name|^CPU\(s\)|Thread|Core|MHz|Architecture' ;;
esac
echo "dcx commit $(cat "$W/dcxsrc/COMMIT")"

echo "== tools"
DECB=""
case "$OS" in
  MINGW*|MSYS*|CYGWIN*)
    DCX="$W/bin/ffmpeg.exe"; TESTDIR="$W/bin"
    if [ -n "${FULL_LOCAL:-}" ]; then FULL=$FULL_LOCAL; else   # FULL_LOCAL: smoke test on the laptop only
      curl -sSL --retry 5 -o ff.zip https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-n8.1-latest-win64-gpl-8.1.zip
      "$PY" -c "import zipfile;zipfile.ZipFile('ff.zip').extractall('ff')"
      FULL=$(ls -d "$PWD"/ff/*/bin/ffmpeg.exe | head -1); fi
    GCC=${GCC_LOCAL:-$(command -v gcc || ls /c/mingw64/bin/gcc.exe 2>/dev/null || ls /c/msys64/mingw64/bin/gcc.exe 2>/dev/null)}
    if [ -n "$GCC" ] && [ -z "${FULL_LOCAL:-}" ]; then
      curl -sSL --retry 5 -o sh.zip https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-n8.1-latest-win64-gpl-shared-8.1.zip
      "$PY" -c "import zipfile;zipfile.ZipFile('sh.zip').extractall('sh')"
      SH=$(ls -d "$PWD"/sh/*/ | head -1)
      "$GCC" -O2 -ffp-contract=off -pthread -I "$SH/include" -I "$W/dcxsrc" -DWITH_LIBDCX "$W/decbench.c" "$W/dcxsrc/lib/dcx.c" \
        -L "$SH/lib" -lavformat -lavcodec -lavutil -o decbench.exe > decbench_build.log 2>&1 && DECB="$PWD/decbench.exe" && export PATH="$SH/bin:$PATH"
      "$GCC" --version | head -1
    fi
    ;;
  *)
    sudo apt-get -qq update >/dev/null; sudo apt-get -qq install -y libx264-dev libx265-dev libnuma-dev pkg-config >/dev/null
    [ "$(uname -m)" = x86_64 ] && sudo apt-get -qq install -y nasm >/dev/null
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
    gcc -O2 -ffp-contract=off -pthread -I ffsrc -I "$W/dcxsrc" -DWITH_LIBDCX "$W/decbench.c" "$W/dcxsrc/lib/dcx.c" \
      ffsrc/libavformat/libavformat.a ffsrc/libavcodec/libavcodec.a ffsrc/libswresample/libswresample.a ffsrc/libavutil/libavutil.a \
      $EXL -lm -o decbench > decbench_build.log 2>&1 && DECB="$PWD/decbench"
    gcc --version | head -1
    ;;
esac
[ -x "$DCX" ] && [ -n "${FULL:-}" ] && [ -x "$FULL" ] || { echo "MISSING TOOL: DCX=$DCX FULL=${FULL:-}"; exit 1; }
"$DCX" -hide_banner -version | head -1; "$FULL" -hide_banner -version | head -1
for e in libx264 libx265; do echo "$e: $("$FULL" -hide_banner -h encoder=$e 2>/dev/null | grep -i "pixel formats" | head -1)"; done
echo "C harness: ${DECB:-not built}"; [ -n "$DECB" ] || cat decbench_build.log 2>/dev/null | head -20

echo "== FFmpeg tests (test/ci_test.sh) on $TESTDIR"
if [ -z "${SKIP_CI:-}" ]; then
  bash "$W/dcxsrc/test/ci_test.sh" "$TESTDIR" > ci_test.log 2>&1; echo "ci_test exit code $?"
  grep -E "^(PASS|FAIL)" ci_test.log; echo "ci_test: $(grep -c '^PASS' ci_test.log) pass, $(grep -c '^FAIL' ci_test.log) fail"; tail -2 ci_test.log
fi

if [ -n "${GOPTEST:-}" ]; then   # size of version 3 against version 2 as the clip gets longer (one keyframe, -g 250)
  echo "== version 3 size against version 2 by clip length"
  fpn() { "$DCX" -hide_banner -loglevel error -threads 4 -i "$1" -frames:v $2 -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1; }
  echo "clip,frames,v2_bytes,v3_bytes,v3_vs_v2_percent,v2_bitexact,v3_bitexact" > gop.csv
  for c in $GOPTEST; do
    case $c in OldTown*|*10bit*) u=https://media.xiph.org/video/aomctc/test_set/a2_2k;; *hdr10*) u=https://media.xiph.org/video/aomctc/test_set/hdr2_2k;; *) u=https://media.xiph.org/video/derf/y4m;; esac
    $GET $u/$c.y4m $c.y4m 250
    have=$("$DCX" -hide_banner -loglevel error -i $c.y4m -f framemd5 - | grep -vc '^#')
    for n in ${GOPN:-30 60 120 250}; do
      [ $n -le $have ] || continue
      ref=$(fpn $c.y4m $n)
      "$DCX" -hide_banner -loglevel error -y -i $c.y4m -frames:v $n -c:v dcxv -g 250 -workers 64 a.mp4
      "$DCX" -hide_banner -loglevel error -y -i $c.y4m -frames:v $n -c:v dcxv -dcxv_version 3 -g 250 -workers 64 b.mp4
      a=$(wc -c < a.mp4 | tr -d ' '); b=$(wc -c < b.mp4 | tr -d ' ')
      oa=no; [ "$(fpn a.mp4 $n)" = "$ref" ] && oa=yes; ob=no; [ "$(fpn b.mp4 $n)" = "$ref" ] && ob=yes
      echo "$c,$n,$a,$b,$("$PY" -c "print('%+.2f' % (100.0*$b/$a-100))"),$oa,$ob" | tee -a gop.csv
    done
    rm -f $c.y4m a.mp4 b.mp4
  done
  echo "== done $(date +%T)"; exit 0
fi

echo "== clips (first $NF frames)"
X=https://media.xiph.org/video
CLIPS8=${CLIPS8-"crowd_run_1080p50 park_joy_1080p50 pedestrian_area_1080p25 riverbed_1080p25 OldTownCross_1920x1080p50"}
CLIPS10=${CLIPS10-"Aerial3200_1920x1080_5994_10bit_420 Boat_1920x1080_5994_10bit_420 DinnerSceneCropped_1920x1080_2997fps_10bit_420 FoodMarket_1920x1080_5994_10bit_420 RitualDance_1920x1080_5994_10bit_420 ToddlerFountain_1920x1080_2997fps_10bit_420 TunnelFlag_1920x1080_5994_10bit_420 MeridianShore_1920x1080_5994_hdr10 SolLevanteDragons_1920x1080p24_hdr10"}

fp() { "$1" -hide_banner -loglevel error -threads 4 -i "$2" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1; }
num() { sed -n "s/.*$1=\([0-9.]*\)s.*/\1/p" enc.log | tail -1; }

echo "clip,bits,codec,bytes,bits_per_sample,enc_wall_s,enc_cpu_s,frames,bitexact" > sizes.csv
: > harness.txt
for c in $CLIPS8 $CLIPS10; do
  case $c in OldTown*|*10bit*) u=$X/aomctc/test_set/a2_2k;; *hdr10*) u=$X/aomctc/test_set/hdr2_2k;; *) u=$X/derf/y4m;; esac
  y=$c.y4m; $GET $u/$c.y4m $y $NF
  [ -s "$y" ] || { echo "NO CLIP $c"; continue; }
  b=8; case $c in *10bit*|*hdr10*) b=10;; esac
  ref=$(fp "$FULL" "$y")
  nfr=$("$FULL" -hide_banner -loglevel error -i "$y" -f framemd5 - | grep -vc '^#')
  [ -n "$DECB" ] && "$DECB" hash "$y" | sed "s/^HASH /SRCHASH /" >> harness.txt
  samples=$((nfr * 1920 * 1080 * 3 / 2))
  for cfg in "dcxv_v2|DCX|mp4|-c:v dcxv -dcxv_version 2 -g 250 -workers 64" \
             "dcxv_v3|DCX|mp4|-c:v dcxv -dcxv_version 3 -g 250 -workers 64" \
             "x264_veryslow|FULL|mkv|-c:v libx264 -qp 0 -preset veryslow" \
             "x264_ultrafast|FULL|mkv|-c:v libx264 -qp 0 -preset ultrafast" \
             "x265_medium|FULL|mkv|-c:v libx265 -x265-params lossless=1:log-level=error -preset medium" \
             "x265_veryslow|FULL|mkv|-c:v libx265 -x265-params lossless=1:log-level=error -preset veryslow" \
             "ffv1_g1_12|FULL|mkv|-c:v ffv1 -level 3 -coder 1 -context 1 -g 1 -slices 12" \
             "ffv1_g250_12|FULL|mkv|-c:v ffv1 -level 3 -coder 1 -context 1 -g 250 -slices 12" \
             "ffv1_g250_4|FULL|mkv|-c:v ffv1 -level 3 -coder 2 -context 1 -g 250 -slices 4"; do
    IFS='|' read -r name bv ext args <<< "$cfg"; bin=${!bv}
    out=${c}__$name.$ext
    "$bin" -hide_banner -nostats -benchmark -y -i "$y" $args "$out" > enc.log 2>&1
    [ -s "$out" ] || { echo "$c,$b,$name,0,0,0,0,$nfr,failed" | tee -a sizes.csv; tail -3 enc.log; rm -f "$out"; continue; }
    ok=no; [ "$(fp "$bin" "$out")" = "$ref" ] && ok=yes
    by=$(wc -c < "$out" | tr -d ' ')
    echo "$c,$b,$name,$by,$("$PY" -c "print('%.3f' % ($by*8/$samples))"),$(num rtime),$("$PY" -c "print('%.2f' % ($(num utime)+$(num stime)))"),$nfr,$ok" | tee -a sizes.csv
  done
  if [ -n "$DECB" ]; then
    for r in $(seq 1 $REPS); do
      for f in ${c}__*.*; do
        lib=0; case $f in *__dcxv_*) lib=1;; esac
        "$DECB" time "$f" 1 $lib 1 0 | awk -v r=$r '$1=="TIME"{$5=r} {print}' >> harness.txt
      done
    done
  else                                    # no compiler: time the ffmpeg command line instead
    for r in $(seq 1 $REPS); do
      for f in ${c}__*.*; do
        bin=$FULL; case $f in *__dcxv_*) bin=$DCX;; esac
        for t in 1 0; do
          s=$("$bin" -hide_banner -nostats -benchmark -threads $t -i "$f" -f null - 2>&1 | sed -n 's/.*rtime=\([0-9.]*\)s.*/\1/p' | tail -1)
          echo "TIME $f cli $t $r $nfr $s 0" >> harness.txt
        done
      done
    done
  fi
  rm -f "$y" ${c}__*.*
  echo "clip $c done $(date +%T)"
done
"$PY" "$W/summarize.py"
echo "== raw"; cat sizes.csv; cat harness.txt
echo "== done $(date +%T)"
