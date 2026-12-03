#!/usr/bin/env bash
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Tests dcxa (lossless audio) inside a built FFmpeg. Works on Linux, macOS and Windows (Git Bash).
# usage: bash test/ci_test_audio.sh <folder that contains the built ffmpeg and ffprobe>
# The build needs: decoders/encoders dcxa,pcm_s16le,pcm_s24le,pcm_s32le; demuxers mov,wav,pcm_s16le,pcm_s24le;
# muxers mov,mp4,wav,pcm_s16le,pcm_s24le,framemd5; filters aformat,anull,aresample.
# No audio is stored in the repository: the test signals are the bytes of the video test files read as PCM
# (neighbouring pixels are alike, so the "audio" is predictable and its two channels are related), plus digital
# silence and repeated sections made from them.
# A1-A4   bitstream version 2 (-dcxa_version 2): round trip, threads, packets identical to the reference encoder,
#         a stored version-2 file still decodes
# A5-A9   bitstream version 3: round trip, threads, packets identical on every machine, 24-bit, 1 and 6 channels
# A10-A11 long digital silence followed by signal: both versions exact; version 3 not bigger
# A12-A14 repeat stage: round trip, threads, smaller than without it, packets identical on every machine
# A15     damaged version-3 packets are refused or decoded without a crash
# A16     32-bit samples at full scale (residuals wider than 32 bits; fallback of the repeat-stage encoder)
# A17     version 3 with the AVX2 copy of the predictor switched off: same bytes
# A18     the encoder's default is version 3
set -u
T="$(cd "$(dirname "$0")" && pwd)"
B="${1:-}"
if [ -z "$B" ] || { [ ! -f "$B/ffmpeg" ] && [ ! -f "$B/ffmpeg.exe" ]; }; then
  echo "usage: bash test/ci_test_audio.sh <folder that contains the built ffmpeg and ffprobe>"; exit 2
fi
B="$(cd "$B" && pwd)"; echo "testing $B/ffmpeg (dcxa)"
W=$(mktemp -d); fail=0
hsh() { if command -v sha256sum >/dev/null 2>&1; then sha256sum | cut -d' ' -f1; else shasum -a 256 | cut -d' ' -f1; fi; }
fsz() { wc -c < "$1" | tr -d ' '; }
ff() { "$B/ffmpeg" -hide_banner -loglevel error -y "$@"; }
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 ($2 != $3)"; fail=1; fi; }
ref() { tr -d '\r\n' < "$T/$1"; }
# decoded samples of a file as raw PCM (s16le or s24le), hashed
pcm() { ff "${@:3}" -i "$1" -f "$2" - | hsh; }
# hash of the packets of a file
pkts() { ff -i "$1" -c copy -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | hsh; }

# ---- test signals (raw PCM files) ----
head -c 1411200 "$T/bbb12.y4m" > "$W/a16.raw"                    # 8 s of 16-bit stereo at 44.1 kHz
head -c 1036800 "$T/bbb6_10bit.yuv" > "$W/a24.raw"               # 3.6 s of 24-bit stereo at 48 kHz
# 2 s of signal, 10 s of silence, 2 s of signal. The silence ends 2 samples before the predictor is solved again
# (every 64 samples), the worst case for the solve: all older statistics have decayed to zero.
{ head -c 352800 "$T/bbb12.y4m"; head -c 1764056 /dev/zero; tail -c 352800 "$T/bbb12.y4m"; } > "$W/sil.raw"
{ for i in 1 2 3 4 5 6 7 8; do head -c 1058400 "$T/bbb12.y4m" | tail -c 176400; done; } > "$W/rep.raw"        # one second, eight times
in16() { echo -f s16le -ar 44100 -ac 2 -i "$1"; }
h16=$(hsh < "$W/a16.raw"); h24=$(hsh < "$W/a24.raw"); hsil=$(hsh < "$W/sil.raw"); hrep=$(hsh < "$W/rep.raw")

# ---- version 2 ----
ff $(in16 "$W/a16.raw") -c:a dcxa -dcxa_version 2 "$W/v2.mp4"
check "A1 version 2: encode, decode bit-exact" "$(pcm "$W/v2.mp4" s16le -threads 1)" "$h16"
check "A2 version 2: 8-thread decode bit-exact" "$(pcm "$W/v2.mp4" s16le -threads 8)" "$h16"
check "A3 version 2 packets byte-identical to the reference encoder (this work must not change version 2)" "$(pkts "$W/v2.mp4")" "$(ref dcxa_v2.pkt.sha256)"
check "A4 stored version-2 file (written before version 3 existed) decodes bit-exact" "$(pcm "$T/dcxa_v2.mp4" s16le)" "$(ref dcxa_v2.pcm.sha256)"

# ---- version 3 ----
ff $(in16 "$W/a16.raw") -c:a dcxa -dcxa_version 3 "$W/v3.mp4"
check "A5 version 3: encode, decode bit-exact" "$(pcm "$W/v3.mp4" s16le -threads 1)" "$h16"
check "A6 version 3: 8-thread decode bit-exact" "$(pcm "$W/v3.mp4" s16le -threads 8)" "$h16"
check "A7 version 3 packets byte-identical to the reference encoder (same bytes on every machine)" "$(pkts "$W/v3.mp4")" "$(ref dcxa_v3.pkt.sha256)"
ff -f s24le -ar 48000 -ac 2 -i "$W/a24.raw" -c:a dcxa -dcxa_version 3 "$W/v3_24.mp4"
check "A8 version 3: 24-bit round trip bit-exact" "$(pcm "$W/v3_24.mp4" s24le)" "$h24"
got=""; want=""
for ac in 1 6; do
  ff -f s16le -ar 44100 -ac $ac -i "$W/a16.raw" -c:a dcxa -dcxa_version 3 -order 8 -long_taps 64 "$W/v3_$ac.mov"
  got="$got$(pcm "$W/v3_$ac.mov" s16le -threads 4) "; want="$want$h16 "
done
check "A9 version 3: 1 channel and 6 channels (other settings), 4 threads, bit-exact" "$got" "$want"

# x86-64 builds hold two copies of the version-3 predictor (SSE2 and AVX2) and pick one from the machine's features
# (the flag name exists on x86 only; elsewhere the test runs the one copy there is)
CF="-cpuflags -avx2"; "$B/ffmpeg" -hide_banner -loglevel quiet $CF -version >/dev/null 2>&1 || CF=""
ff $CF $(in16 "$W/a16.raw") -c:a dcxa -dcxa_version 3 "$W/v3n.mp4"
check "A17 version 3 with AVX2 switched off (-cpuflags -avx2, x86 only): same packets, decode bit-exact"       "$(pkts "$W/v3n.mp4") $(pcm "$W/v3.mp4" s16le $CF -threads 1)" "$(ref dcxa_v3.pkt.sha256) $h16"

ff $(in16 "$W/a16.raw") -c:a dcxa "$W/vdef.mp4"
check "A18 the default (no -dcxa_version) writes version 3: same packets as -dcxa_version 3" "$(pkts "$W/vdef.mp4")" "$(ref dcxa_v3.pkt.sha256)"

# ---- digital silence, then signal ----
ff $(in16 "$W/sil.raw") -c:a dcxa -dcxa_version 2 "$W/sil2.mp4"; ff $(in16 "$W/sil.raw") -c:a dcxa -dcxa_version 3 "$W/sil3.mp4"
check "A10 10 s of digital silence inside the signal: versions 2 and 3 bit-exact" "$(pcm "$W/sil2.mp4" s16le) $(pcm "$W/sil3.mp4" s16le)" "$hsil $hsil"
ff $(in16 "$W/sil.raw") -c:a dcxa -dcxa_version 3 -order 32 -long_taps 256 "$W/sil3h.mp4"
ff $(in16 "$W/sil.raw") -c:a dcxa -dcxa_version 2 -order 32 -long_taps 256 "$W/sil2h.mp4"
s2=$(fsz "$W/sil2h.mp4"); s3=$(fsz "$W/sil3h.mp4")
check "A11 the same at the heaviest setting: version 3 bit-exact and not bigger than version 2 ($s3 <= $s2 bytes + 100)" \
      "$(pcm "$W/sil3h.mp4" s16le) $([ "$s3" -le "$((s2 + 100))" ] && echo ok || echo bigger)" "$hsil ok"

# ---- repeat stage ----
ff $(in16 "$W/rep.raw") -c:a dcxa -dcxa_version 3 "$W/rep0.mp4"
ff $(in16 "$W/rep.raw") -c:a dcxa -dcxa_version 3 -repeat 1 "$W/rep1.mp4"
check "A12 repeat stage: decode bit-exact, 1 and 8 threads" "$(pcm "$W/rep1.mp4" s16le -threads 1) $(pcm "$W/rep1.mp4" s16le -threads 8)" "$hrep $hrep"
r0=$(fsz "$W/rep0.mp4"); r1=$(fsz "$W/rep1.mp4")
check "A13 repeat stage makes a signal that repeats smaller ($r1 < $r0 bytes)" "$([ "$r1" -lt "$r0" ] && echo smaller || echo not-smaller)" "smaller"
check "A14 repeat-stage packets byte-identical to the reference encoder (same search result on every machine)" "$(pkts "$W/rep1.mp4")" "$(ref dcxa_v3_repeat.pkt.sha256)"

# ---- damaged packets ----
# the version-3 file with one byte changed at several places inside the packet data; the decoder may refuse a packet
# or decode something, but must end normally (exit status below 126: no crash, no signal)
bad=0; n=$(fsz "$W/v3.mp4")
for off in 60 100 200 1000 5000 20000 70000 150000; do
  [ "$off" -lt "$n" ] || continue
  { head -c "$off" "$W/v3.mp4"; printf '\377'; tail -c +"$((off + 2))" "$W/v3.mp4"; } > "$W/dmg.mp4"
  "$B/ffmpeg" -hide_banner -loglevel quiet -y -i "$W/dmg.mp4" -f s16le "$W/dmg.raw" >/dev/null 2>&1; rc=$?
  [ "$rc" -lt 126 ] || { bad=1; echo "   damaged byte at $off: exit status $rc"; }
done
check "A15 damaged version-3 files are refused or decoded without a crash (8 places)" "$bad" "0"

# ---- 32-bit samples at full scale ----
# 2000 samples jumping between the smallest and the largest 32-bit value, then file bytes read as 32-bit samples.
# The first jump leaves a residual that needs 33 bits; with -repeat 1 the encoder must then fall back to a plain packet.
{ i=0; while [ $i -lt 1000 ]; do printf '\000\000\000\200\000\000\000\200\377\377\377\177\377\377\377\177'; i=$((i + 1)); done; head -c 800000 "$T/bbb12.y4m"; } > "$W/a32.raw"
h32=$(hsh < "$W/a32.raw"); got=""
for o in "" "-repeat 1"; do
  ff -f s32le -ar 48000 -ac 2 -i "$W/a32.raw" -c:a dcxa -dcxa_version 3 $o "$W/v3_32.mov" 2>/dev/null
  got="$got$(pcm "$W/v3_32.mov" s32le) "
done
check "A16 version 3: 32-bit samples with jumps over the whole range, without and with -repeat 1, bit-exact" "$got" "$h32 $h32 "

echo "   sizes on 8 s of 16-bit stereo (raw 1411200 bytes): version 2 $(fsz "$W/v2.mp4"), version 3 $(fsz "$W/v3.mp4") bytes; repeat test $r0 -> $r1 bytes"
if [ -n "${DCXA_PRINT_HASHES:-}" ]; then        # for whoever updates the reference files after a wanted format change
  echo "dcxa_v2.pkt.sha256        $(pkts "$W/v2.mp4")"
  echo "dcxa_v3.pkt.sha256        $(pkts "$W/v3.mp4")"
  echo "dcxa_v3_repeat.pkt.sha256 $(pkts "$W/rep1.mp4")"
  [ -n "${DCXA_KEEP:-}" ] && cp "$W/v2.mp4" "$W/v3.mp4" "$W/rep1.mp4" "$DCXA_KEEP"/
fi
rm -rf "$W"
[ "$fail" = 0 ] && echo "ALL AUDIO TESTS PASS" || echo "SOME AUDIO TESTS FAILED"
exit $fail
