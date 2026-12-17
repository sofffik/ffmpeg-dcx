#!/usr/bin/env bash
# Packs the NEON bench payload, encrypts it with the runner key, checks that the workflow's own unpack command gives
# the files back, and pushes it to a branch of sofffik/video-bench-runner (main is left alone, the run is dispatched
# on the branch). What becomes public: that repository's workflow file and one AES-encrypted blob; no source, no
# results, nothing in the logs.
# usage: bash launch.sh <script.sh> <branch> "<commit title>" [nopush] [os...]
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
set -e
SRC=/c/tmp/dcxv-neon
SRV=/c/tmp/videolab/server
SCRIPT=${1:?script}; BR=${2:?branch}; TITLE=${3:-neon bench}; MODE=${4:-push}
OSLIST=${5:-ubuntu-24.04-arm}
P=/c/tmp/neonwork/payload
rm -rf "$P"; mkdir -p "$P/dcxsrc"
# Line endings have broken two runs (the runner key, then the .sha256 references), both times because the rule was
# "strip CR from these extensions". It is now content-based -- a file holding a NUL byte is binary and is copied
# byte for byte, anything else is text and has CR stripped -- and the result is checked file by file below, so a
# newly added file cannot slip through on its extension.
# A shell string cannot hold a NUL, so grep -qU $'\x00' searches for the EMPTY pattern and matches everything --
# which is how ci_test.sh once reached the runner with CRLF even though this function existed. Removing the NULs
# and comparing is the test that actually works.
is_binary() { ! tr -d '\000' < "$1" | cmp -s - "$1"; }
strip_cr() { sed 's/\r$//' "$1" > "$2"; }
copy_one() { if is_binary "$1"; then cp "$1" "$2"; else strip_cr "$1" "$2"; fi; }
strip_cr "$SRC/research/dcxv-neon/bench/$SCRIPT" "$P/run.sh"
strip_cr "$SRC/research/dcxv-neon/bench/get_clip.py" "$P/get_clip.py"
strip_cr "$SRC/research/dcxv-neon/bench/decbench.c" "$P/decbench.c"
strip_cr "$SRC/research/dcxv-neon/bench/kernbench.c" "$P/kernbench.c"
strip_cr "$SRC/research/dcxv-neon/bench/gatherbench.c" "$P/gatherbench.c"
strip_cr "$SRC/research/dcxv-neon/qtest.c" "$P/qtest.c"
strip_cr "$SRC/research/dcxv-neon/bench/ablate.py" "$P/ablate.py"
[ "$SCRIPT" = full.sh ] || strip_cr "$SRC/research/dcxv-neon/bench/full.sh" "$P/full.sh"   # wrappers need it
for d in dcx lib test; do
  mkdir -p "$P/dcxsrc/$d"
  for f in "$SRC/$d"/*; do
    [ -f "$f" ] && copy_one "$f" "$P/dcxsrc/$d/$(basename "$f")"
  done
done
strip_cr "$SRC/apply.py" "$P/dcxsrc/apply.py"
( cd "$SRC" && git rev-parse HEAD ) > "$P/dcxsrc/COMMIT"
bash -n "$P/run.sh"

[ -d "$SRV/repo/.git" ] || { echo "no runner checkout at $SRV/repo"; exit 1; }
cd "$SRV/repo"
git fetch -q origin main
git checkout -q -B "$BR" origin/main
KEY=$(tr -d '\r\n' < "$SRV/key.txt")
tar -czf - -C "$P" . | KEY=$KEY openssl enc -aes-256-cbc -pbkdf2 -pass env:KEY -out payload.enc
T=$(mktemp -d); KEY=$KEY openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in payload.enc | tar -xz -C "$T"
bash -n "$T/run.sh"
[ -s "$T/dcxsrc/COMMIT" ] && [ -s "$T/dcxsrc/dcx/dcxv3_neon.h" ] && [ -s "$T/dcxsrc/test/v3_check.c" ] \
  && [ -s "$T/dcxsrc/test/bbb12.y4m" ] && [ -s "$T/decbench.c" ] || { echo "payload incomplete"; exit 1; }
# Two checks that do NOT share a predicate with the classifier above, because the first version of this check used
# the same broken is_binary and therefore validated itself.
# (a) by extension: anything a shell, python or C compiler will parse must have no CR, whatever the classifier said.
bad=0
while IFS= read -r f; do
  case "$f" in *.sh|*.py|*.c|*.h|*.md|*.txt|*.yml|*.sha256|run.sh|*/COMMIT)
    LC_ALL=C grep -qU $'\r' "$f" && { echo "CR IN A FILE THAT MUST NOT HAVE IT: ${f#$T/}"; bad=1; } ;;
  esac
done < <(find "$T" -type f)
# (b) by classification: no CR in anything classed as text, and every binary byte-identical to its source
while IFS= read -r f; do
  r=${f#$T/}
  if is_binary "$f"; then
    src=""
    case "$r" in dcxsrc/*) src="$SRC/${r#dcxsrc/}" ;; esac
    [ -n "$src" ] && [ -f "$src" ] && { cmp -s "$f" "$src" || { echo "BINARY FILE CHANGED IN TRANSIT: $r"; bad=1; }; }
  elif LC_ALL=C grep -qU $'\r' "$f"; then
    echo "CR SURVIVED IN TEXT FILE: $r"; bad=1
  fi
done < <(find "$T" -type f)
[ "$bad" = 0 ] || { echo "payload line-ending check FAILED"; exit 1; }
echo "line endings checked: $(find "$T" -type f | wc -l) files, no CR in any text file, binaries byte-identical"
echo "payload ok: $(wc -c < payload.enc) bytes, $(find "$T" -type f | wc -l) files, commit $(cat "$T/dcxsrc/COMMIT")"
rm -rf "$T"
python - "$OSLIST" <<'PY'
import io, sys
p = '.github/workflows/bench.yml'
s = io.open(p, encoding='utf-8', newline='').read()
want = '        os: [' + ', '.join(sys.argv[1].split()) + ']\n'
out = []
for line in s.splitlines(True):
    out.append(want if line.lstrip().startswith('os: [') else line)
io.open(p, 'w', encoding='utf-8', newline='').write(''.join(out))
print('matrix:', want.strip())
PY
[ "$MODE" = nopush ] && { echo "NOT PUSHED (nopush)"; exit 0; }
export GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill | sed -n 's/^password=//p')
# the identity is whatever that checkout already has; this script never sets user.email
git add -A; git commit -q -m "$TITLE"
git -c credential.helper= -c "credential.helper=!f() { echo username=sofffik; echo password=$GH_TOKEN; }; f" push -q origin "$BR"      # a fresh branch per run: never a force-push
gh workflow run bench.yml --repo sofffik/video-bench-runner --ref "$BR"
echo "STARTED on branch $BR: $TITLE"
