#!/usr/bin/env bash
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Starts the dcxa benchmark on GitHub's free public Windows runner (repository sofffik/audio-bench-runner).
# What is public there: one workflow file and one ENCRYPTED file. No source code, no results in the logs.
# usage: launch.sh check            pack, encrypt, decrypt again, run the unpacked copy on two short local files
#        launch.sh push "<title>"   the same check, then commit the encrypted payload and push (the push starts the run)
#        launch.sh fetch <tag>      status of the newest run; when finished, download and decrypt it to results/<tag>.txt
# Needs the runner checkout and its key from the audio lab folder (L below); payload/ must hold bench4.py, run.sh,
# ffmpeg.exe (and optionally ffmpeg_avx2.exe, dxa3_F_avx2.exe, e2e.exe), which are not in git.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; L=/c/tmp/audiolab/server
TMP="${TMPDIR:-/tmp}/dcxa_launch.$$"; trap 'rm -rf "$TMP"' EXIT
export KEY; KEY=$(tr -d '\r\n' < "$L/key.txt")
[ "${#KEY}" = 64 ] || { echo "key is not 64 characters"; exit 1; }
# the key must be the one the runner's secret holds: it must open the payload of the last run that worked
git -C "$L/repo" show HEAD:payload.enc | openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY 2>/dev/null | tar -tz >/dev/null \
  || { echo "key does not open the last payload"; exit 1; }
mode="${1:-check}"

if [ "$mode" = fetch ]; then
  tag="${2:?tag}"; mkdir -p "$HERE/results" "$TMP"
  GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill 2>/dev/null | sed -n 's/^password=//p'); export GH_TOKEN
  gh run list --repo sofffik/audio-bench-runner --workflow bench.yml --limit 1 --json databaseId,displayTitle,status,conclusion,createdAt | tee "$TMP/run.json"; echo
  grep -q '"status":"completed"' "$TMP/run.json" || { echo "not finished"; exit 2; }
  rid=$(sed 's/.*"databaseId":\([0-9]*\).*/\1/' "$TMP/run.json")
  gh run download "$rid" --repo sofffik/audio-bench-runner --dir "$TMP/art" 2>&1 | tail -2
  openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in "$TMP/art/result/result.enc" > "$HERE/results/$tag.txt"
  wc -l "$HERE/results/$tag.txt"; exit 0
fi

mkdir -p "$TMP/stage" "$TMP/unpacked"
for f in bench4.py run.sh ffmpeg.exe; do [ -s "$HERE/payload/$f" ] || { echo "missing payload/$f"; exit 1; }; done
cp "$HERE"/payload/*.py "$HERE"/payload/*.sh "$HERE"/payload/*.exe "$TMP/stage/"
sed -i 's/\r$//' "$TMP/stage"/*.sh "$TMP/stage"/*.py
tar -czf - -C "$TMP/stage" . | openssl enc -aes-256-cbc -pbkdf2 -pass env:KEY -out "$TMP/payload.enc"
openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in "$TMP/payload.enc" | tar -xz -C "$TMP/unpacked"     # as the runner does
echo "payload: $(wc -c < "$TMP/payload.enc") bytes, $(ls "$TMP/unpacked" | wc -l) files"
MIX="${SMOKE_MIX:-C:/tmp/audiolab/data/wide/reggae_delta.wav}"
[ -f "$MIX" ] || { echo "no local file for the check: $MIX (set SMOKE_MIX)"; exit 1; }
BENCH_LOCAL="smoke=$MIX;stem.drums=$MIX" bash "$TMP/unpacked/run.sh" > "$TMP/smoke.txt" 2>&1 || true
n=$(grep -c '^RES' "$TMP/smoke.txt" || true); badn=$(grep -ciE 'RUNFAIL|MISMATCH|Traceback|unparsed|No such file|command not found' "$TMP/smoke.txt" || true)
echo "check run: $n result rows, $badn problem lines, $(grep -c 'lossless' "$TMP/smoke.txt" || true) lossless"
grep -q '^done in' "$TMP/smoke.txt" || { echo "check run did not reach its end"; tail -5 "$TMP/smoke.txt"; exit 1; }
# a timing job (BENCH_MODE avx2 in run.sh) must print its decision table; a full benchmark must not
if grep -q "BENCH_MODE:-avx2" "$TMP/unpacked/run.sh"; then grep -q "==== AVX2 decision" "$TMP/smoke.txt" || { echo "run.sh asks for the AVX2 job but the check run did not do it"; exit 1; }
else grep -q "==== AVX2 decision" "$TMP/smoke.txt" && { echo "check run did the AVX2 job, run.sh does not ask for it"; exit 1; }; fi
echo "job type: $(grep -q "BENCH_MODE:-avx2" "$TMP/unpacked/run.sh" && echo AVX2 timing || echo full benchmark)"
[ "$n" -ge "${MIN_ROWS:-20}" ] && [ "$badn" = 0 ] || { grep -iE 'RUNFAIL|MISMATCH|Traceback|unparsed|No such file|command not found' "$TMP/smoke.txt" | head; exit 1; }
[ "$mode" = push ] || { echo "CHECK OK (nothing sent)"; exit 0; }

cp "$TMP/payload.enc" "$L/repo/payload.enc"
GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill | sed -n 's/^password=//p')
cd "$L/repo"
git fetch -q origin main && [ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "runner checkout is not at origin/main"; exit 1; }
git add payload.enc; git -c user.name=sofffik -c user.email=sofffik@users.noreply.github.com commit -q -m "${2:-audio bench 4}"
git -c credential.helper= -c "credential.helper=!f() { echo username=sofffik; echo password=$GH_TOKEN; }; f" push origin main
echo "STARTED: ${2:-audio bench 4}"
