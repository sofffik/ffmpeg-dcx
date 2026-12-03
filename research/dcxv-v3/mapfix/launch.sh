#!/usr/bin/env bash
# usage: bash launch.sh <payload folder> "<commit title>" [nopush]
# Encrypts the payload with the runner key (same expression as the repository secret), checks the workflow's unpack
# command gives it back, then commits and pushes to sofffik/video-bench-runner (a push starts the 3-OS workflow).
set -e
P=$(cd "$1" && pwd); cd /c/tmp/videolab/server
[ -d repo/.git ] || { rm -rf repo; git clone -q --depth 1 https://github.com/sofffik/video-bench-runner.git repo; }
tar -czf - -C "$P" --exclude=work . | KEY=$(cat key.txt) openssl enc -aes-256-cbc -pbkdf2 -pass env:KEY -out repo/payload.enc
T=$(mktemp -d); KEY=$(cat key.txt) openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in repo/payload.enc | tar -xz -C "$T"
bash -n "$T/run.sh"; echo "payload ok: $(wc -c < repo/payload.enc) bytes"; rm -rf "$T"
[ "${3:-}" = nopush ] && exit 0
export GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill | sed -n 's/^password=//p')
cd repo; git config user.name sofffik; git config user.email sofffik@users.noreply.github.com
git add -A; git commit -q -m "$2"
git -c credential.helper= -c "credential.helper=!f() { echo username=sofffik; echo password=$GH_TOKEN; }; f" push -q origin HEAD:main
echo "STARTED: $2"
