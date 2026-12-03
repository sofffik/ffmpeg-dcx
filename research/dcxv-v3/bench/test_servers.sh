#!/usr/bin/env bash
# Server test job: test/ci_test.sh and python/tests/test_dcx.py on GitHub runners (Linux x64, Linux ARM: FFmpeg n7.1 +
# dcx built here; Windows: the shipped FFmpeg build in bin/, libdcx for Python built with zig).
set -u
W=$(cd "$(dirname "$0")" && pwd)
PY=""; for c in python3 python; do command -v $c >/dev/null && $c -c "import sys" 2>/dev/null && { PY=$(command -v $c); break; }; done
mkdir -p "$W/work" && cd "$W/work"
echo "== machine"; uname -a; echo "dcx commit $(cat "$W/src/COMMIT")"
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*)
    powershell -NoProfile -c "(Get-CimInstance Win32_Processor).Name"
    FF="$W/bin/ffmpeg.exe"; FDIR="$W/bin"; [ -n "${SKIP_PIP:-}" ] || "$PY" -m pip install -q numpy ziglang 2>&1 | tail -1 ;;
  *)
    lscpu | grep -E 'Model name'
    sudo apt-get -qq update >/dev/null; "$PY" -m pip install -q --user numpy 2>&1 | tail -1 || sudo apt-get -qq install -y python3-numpy >/dev/null
    git clone -q --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffsrc 2>/dev/null
    cp -r "$W/src/dcx" "$W/src/apply.py" . && "$PY" apply.py ffsrc > apply.log
    ( cd ffsrc && ./configure --enable-gpl --disable-everything --disable-doc --disable-autodetect --disable-x86asm --enable-pthreads \
      --enable-decoder=dcx,dcxv,dcxa,rawvideo,pcm_s16le,pcm_s24le,pcm_s32le --enable-encoder=dcx,dcxv,dcxa,rawvideo,wrapped_avframe,pcm_s16le,pcm_s24le,pcm_s32le \
      --enable-demuxer=mov,rawvideo,yuv4mpegpipe,wav,pcm_s16le,pcm_s24le,pcm_s32le --enable-muxer=mov,mp4,rawvideo,framemd5,null,yuv4mpegpipe,wav,pcm_s16le,pcm_s24le,pcm_s32le \
      --enable-filter=aformat,anull,aresample,crop,format,scale --enable-swscale --enable-protocol=file,pipe,fd \
      --extra-cflags=-ffp-contract=off > ../configure.log 2>&1 && make -j"$(nproc)" ffmpeg ffprobe > ../make.log 2>&1 ) || { echo "FFmpeg build failed"; tail -20 configure.log make.log; }
    FF="$PWD/ffsrc/ffmpeg"; FDIR="$PWD/ffsrc" ;;
esac
echo "== test/ci_test.sh"
bash "$W/src/test/ci_test.sh" "$FDIR" > ci_test.log 2>&1; echo "ci_test exit code $?"
grep -E "^(PASS|FAIL)" ci_test.log; echo "ci_test: $(grep -c '^PASS' ci_test.log) pass, $(grep -c '^FAIL' ci_test.log) fail"; tail -2 ci_test.log
echo "== test/ci_test_audio.sh"
if [ -f "$W/src/test/ci_test_audio.sh" ]; then
  bash "$W/src/test/ci_test_audio.sh" "$FDIR" > ci_audio.log 2>&1; echo "ci_test_audio exit code $?"
  grep -E "^(PASS|FAIL)" ci_audio.log; echo "ci_test_audio: $(grep -c '^PASS' ci_audio.log) pass, $(grep -c '^FAIL' ci_audio.log) fail"; tail -1 ci_audio.log
fi
echo "== python tests"
( cd "$W/src/python" && "$PY" build_lib.py 2>&1 | tail -1 && DCX_FFMPEG="$FF" "$PY" tests/test_dcx.py > "$W/work/py.log" 2>&1; echo "python tests exit code $?" )
grep -c '^PASS' py.log | sed 's/^/python: PASS lines /'; grep -E '^FAIL|TEST|Traceback|Error' py.log | head -20
echo "== done $(date +%T)"
