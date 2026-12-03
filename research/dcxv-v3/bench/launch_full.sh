#!/usr/bin/env bash
# Packs payload_full, encrypts it with the runner key (same expression as launch.sh, so it matches the repository secret),
# checks that the workflow's unpack command gives the files back, commits and pushes to sofffik/video-bench-runner.
# usage: bash launch_full.sh "<commit title>" [nopush]
set -e
cd /c/tmp/videolab/server
# payload_full = this folder's run.sh, summarize.py, decbench.c, get_clip.py + dcxsrc/{dcx,lib,test,apply.py,COMMIT} (CR stripped)
# + bin/{ffmpeg.exe,ffprobe.exe} (Windows dcx build) + config.env (empty = full run; NF/REPS/CLIPS8/CLIPS10, SKIP_CI, GOPTEST).
[ -d repo/.git ] || git clone -q --depth 1 https://github.com/sofffik/video-bench-runner.git repo
tar -czf - -C payload_full --exclude=work . | KEY=$(cat key.txt) openssl enc -aes-256-cbc -pbkdf2 -pass env:KEY -out repo/payload.enc
T=$(mktemp -d); KEY=$(cat key.txt) openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in repo/payload.enc | tar -xz -C "$T"
bash -n "$T/run.sh"; [ -s "$T/dcxsrc/COMMIT" ] && [ -s "$T/bin/ffmpeg.exe" ] && [ -s "$T/dcxsrc/test/ci_test.sh" ]
echo "payload ok: $(wc -c < repo/payload.enc) bytes, config: $(tr '\n' ' ' < "$T/config.env")"; rm -rf "$T"
[ "${2:-}" = nopush ] && exit 0
export GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill | sed -n 's/^password=//p')
cd repo; git config user.name sofffik; git config user.email sofffik@users.noreply.github.com
git add -A; git commit -q -m "${1:-bench}"
git -c credential.helper= -c "credential.helper=!f() { echo username=sofffik; echo password=$GH_TOKEN; }; f" push -u origin main
echo "STARTED: ${1:-bench}"
