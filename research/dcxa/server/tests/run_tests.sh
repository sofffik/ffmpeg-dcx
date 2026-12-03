#!/usr/bin/env bash
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Server job: build FFmpeg 7.1 + dcx from the source tree in src/ (a `git archive` of the commit under test) and run
# the video tests (test/ci_test.sh) and the audio tests (test/ci_test_audio.sh).
# usage: run_tests.sh linux      build natively, run both test scripts and the core check (x86-64 or ARM64)
#        run_tests.sh wincross   cross-compile ffmpeg.exe / ffprobe.exe into out/ (Linux runner with mingw-w64)
#        run_tests.sh wintest    run both test scripts with the executables in bin/ (Windows runner, Git Bash)
# FFSRC=<folder>: copy a clean FFmpeg n7.1 tree from there instead of cloning (local smoke test).
set -u
W=$(cd "$(dirname "$0")" && pwd); MODE=${1:-linux}; cd "$W"
echo "== machine ($MODE)"; uname -a
lscpu 2>/dev/null | grep -E '^Model name|^Architecture' || true
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) powershell -NoProfile -Command "(Get-CimInstance Win32_Processor).Name" 2>/dev/null || true;; esac
echo "dcx commit $(cat src/COMMIT)"
CODECS="--enable-decoder=dcx,dcxv,dcxa,rawvideo,pcm_s16le,pcm_s24le,pcm_s32le --enable-encoder=dcx,dcxv,dcxa,rawvideo,wrapped_avframe,pcm_s16le,pcm_s24le,pcm_s32le
  --enable-demuxer=mov,rawvideo,yuv4mpegpipe,wav,pcm_s16le,pcm_s24le,pcm_s32le --enable-muxer=mov,mp4,rawvideo,framemd5,null,yuv4mpegpipe,wav,pcm_s16le,pcm_s24le,pcm_s32le
  --enable-filter=aformat,anull,aresample,null,crop,format,scale --enable-swscale --enable-protocol=file,pipe,fd --extra-cflags=-ffp-contract=off"
getff() {
  rm -rf ff
  if [ -n "${FFSRC:-}" ]; then cp -r "$FFSRC" ff; else git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ff; fi
  python3 src/apply.py ff > apply.log 2>&1 || { cat apply.log; exit 1; }
}
build() {   # $1: make targets
  make -C ff -j"$(nproc)" $1 > make.log 2>&1 || { grep -E "error|Error" make.log | head -30; tail -20 make.log; exit 1; }
  grep -iE "dcx.*warning|warning.*dcx" make.log || echo "no compiler warnings in dcx files"
}
tests() {   # $1: folder with the executables
  echo "== video tests"; bash src/test/ci_test.sh "$1" 2>&1 | grep -E "^(PASS|FAIL)|TESTS" ; rv=${PIPESTATUS[0]}
  echo "== audio tests"; bash src/test/ci_test_audio.sh "$1" 2>&1 | grep -E "^(PASS|FAIL)|TESTS|sizes" ; ra=${PIPESTATUS[0]}
  echo "SUMMARY video exit $rv, audio exit $ra"
}
case "$MODE" in
  linux)
    getff
    (cd ff && ./configure --enable-gpl --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-pthreads $CODECS) \
      > configure.log 2>&1 || { tail -30 configure.log; exit 1; }
    build "ffmpeg ffprobe"
    tests "$W/ff"
    echo "== core check without FFmpeg (vector and scalar builds must give one hash)"
    head -c 1411200 src/test/bbb12.y4m > a16.raw
    python3 -c "import array,sys; a=array.array('h'); a.frombytes(open('a16.raw','rb').read()); b=array.array('i',a); sys.byteorder=='little' or b.byteswap(); open('a.i32','wb').write(b.tobytes())"
    cc -O2 -ffp-contract=off -Isrc/dcx src/research/dcxa/dxa3_check.c -o chk -lm && cc -O2 -ffp-contract=off -DDXA3_SCALAR -Isrc/dcx src/research/dcxa/dxa3_check.c -o chk_s -lm
    ./chk a.i32 352800 2 | tee v.txt; ./chk_s a.i32 352800 2 | tee s.txt
    [ "$(grep -o 'hash [0-9a-f]*' v.txt)" = "$(grep -o 'hash [0-9a-f]*' s.txt)" ] && echo "CORE CHECK PASS" || echo "CORE CHECK FAIL"
    echo "== libdcx and the Python package (packets compared with this FFmpeg build), as in build.yml"
    ( make -C src/lib > lib.log 2>&1 || { tail -20 lib.log; exit 1; }
      python3 -m venv pv > /dev/null 2>&1 && pv/bin/pip install --quiet numpy > pip.log 2>&1 || { echo "venv/pip failed"; tail -5 pip.log; exit 1; }
      cd src && pv=../pv/bin/python && $pv python/build_lib.py > ../buildlib.log 2>&1 || { tail -20 ../buildlib.log; exit 1; }
      DCX_FFMPEG="$W/ff/ffmpeg" $pv python/tests/test_dcx.py ) > py.txt 2>&1
    rp=$?; grep -iE "fail|error|ffmpeg for packet|tests? (pass|ok)|^all" py.txt | head -20; echo "PYTHON TESTS exit $rp"
    ;;
  wincross)
    getff
    (cd ff && ./configure --enable-gpl --enable-cross-compile --target-os=mingw32 --arch=x86_64 --cross-prefix=x86_64-w64-mingw32- \
       --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-w32threads $CODECS --extra-ldflags=-static) \
      > configure.log 2>&1 || { tail -30 configure.log; exit 1; }
    build "ffmpeg.exe ffprobe.exe"
    mkdir -p out && cp ff/ffmpeg.exe ff/ffprobe.exe out/ && ls -l out
    ;;
  wintest)
    ls -l bin; tests "$W/bin"
    ;;
esac
echo "== done $(date +%T)"
