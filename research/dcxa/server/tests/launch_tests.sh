#!/usr/bin/env bash
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
# Starts the FFmpeg + dcx test job on the public runner repository sofffik/audio-bench-runner (workflow tests.yml):
# Linux x86-64 twice, Linux ARM64 twice, Windows twice. Only encrypted files are public.
# usage: launch_tests.sh pack <git ref>          build payload_tests.enc from the ref (checked by decrypting it again)
#        launch_tests.sh push <git ref> "<title>" the same, then commit and push it (the push starts the job)
#        launch_tests.sh fetch <tag>             when the newest tests run is finished, decrypt its results to results/tests_<tag>_*.txt
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; REPO="$(cd "$HERE/../../../.." && pwd)"; L=/c/tmp/audiolab/server
TMP="${TMPDIR:-/tmp}/dcxa_tests.$$"; trap 'rm -rf "$TMP"' EXIT; mkdir -p "$TMP"
export KEY; KEY=$(tr -d '\r\n' < "$L/key.txt")
git -C "$L/repo" show HEAD:payload.enc | openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY 2>/dev/null | tar -tz >/dev/null \
  || { echo "key does not open the last payload"; exit 1; }
mode="${1:?mode}"
if [ "$mode" = fetch ]; then
  tag="${2:?tag}"; mkdir -p "$REPO/research/dcxa/results"
  GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill 2>/dev/null | sed -n 's/^password=//p'); export GH_TOKEN
  gh run list --repo sofffik/audio-bench-runner --workflow tests.yml --limit 1 --json databaseId,displayTitle,status,conclusion | tee "$TMP/run.json"; echo
  grep -q '"status":"completed"' "$TMP/run.json" || { echo "not finished"; exit 2; }
  rid=$(sed 's/.*"databaseId":\([0-9]*\).*/\1/' "$TMP/run.json")
  gh run download "$rid" --repo sofffik/audio-bench-runner --dir "$TMP/art" 2>&1 | tail -2
  for d in "$TMP"/art/tests-*; do
    n=$(basename "$d"); openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in "$d/result.enc" > "$REPO/research/dcxa/results/tests_${tag}_${n#tests-}.txt"
  done
  grep -H -E "^FAIL|SUMMARY|CORE CHECK|TESTS (PASS|FAILED)|Model name|Processor|dcx commit" "$REPO"/research/dcxa/results/tests_"${tag}"_*.txt; exit 0
fi
ref="${2:?git ref}"
mkdir -p "$TMP/stage/src"
git -C "$REPO" archive "$ref" | tar -x -C "$TMP/stage/src"
git -C "$REPO" rev-parse "$ref" > "$TMP/stage/src/COMMIT"
cp "$HERE/run_tests.sh" "$TMP/stage/"; sed -i 's/\r$//' "$TMP/stage/run_tests.sh"
find "$TMP/stage/src" \( -name '*.sh' -o -name '*.py' -o -name '*.sha256' -o -name '*.c' -o -name '*.h' \) -exec sed -i 's/\r$//' {} +
tar -czf - -C "$TMP/stage" . | openssl enc -aes-256-cbc -pbkdf2 -pass env:KEY -out "$TMP/payload_tests.enc"
mkdir "$TMP/check"; openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in "$TMP/payload_tests.enc" | tar -xz -C "$TMP/check"
bash -n "$TMP/check/run_tests.sh"
for f in src/COMMIT src/apply.py src/test/ci_test.sh src/test/ci_test_audio.sh src/research/dcxa/dxa3_check.c src/dcx/dcxaudio3_core.h; do
  [ -s "$TMP/check/$f" ] || { echo "payload lacks $f"; exit 1; }
done
echo "payload: $(wc -c < "$TMP/payload_tests.enc") bytes, commit $(cat "$TMP/check/src/COMMIT")"
cp "$TMP/payload_tests.enc" "$HERE/payload_tests.enc.local"            # for a local smoke run; not in git
[ "$mode" = push ] || { echo "PACK OK (nothing sent)"; exit 0; }
cd "$L/repo"
git fetch -q origin main && [ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "runner checkout is not at origin/main"; exit 1; }
cp "$TMP/payload_tests.enc" payload_tests.enc
mkdir -p .github/workflows && cp "$HERE/tests.yml" .github/workflows/tests.yml && sed -i 's/\r$//' .github/workflows/tests.yml
GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill | sed -n 's/^password=//p')
# the benchmark workflow must not start again for this push: it runs only when payload.enc changes
grep -q "paths: \[payload.enc\]" .github/workflows/bench.yml || sed -i "s/^    branches: \[main\]$/    branches: [main]\n    paths: [payload.enc]/" .github/workflows/bench.yml
grep -q "paths: \[payload.enc\]" .github/workflows/bench.yml || { echo "could not limit bench.yml to payload.enc"; exit 1; }
git add payload_tests.enc .github/workflows/tests.yml .github/workflows/bench.yml
git -c user.name=sofffik -c user.email=sofffik@users.noreply.github.com commit -q -m "${3:-tests}"
git -c credential.helper= -c "credential.helper=!f() { echo username=sofffik; echo password=$GH_TOKEN; }; f" push origin main
echo "STARTED: ${3:-tests}"
