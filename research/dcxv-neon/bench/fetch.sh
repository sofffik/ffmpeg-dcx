#!/usr/bin/env bash
# usage: fetch.sh <run id> <tag>   downloads and decrypts each job's result into /c/tmp/neonwork/results/<tag>_<os>.txt
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
set -u
cd /c/tmp/videolab/server
export GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill 2>/dev/null | sed -n 's/^password=//p')
RID=${1:?run id}; TAG=${2:?tag}
R=/c/tmp/neonwork/results; mkdir -p "$R"
gh run view "$RID" --repo sofffik/video-bench-runner --json status,conclusion,jobs \
  --jq '.status + " " + (.conclusion // "-") + " | " + ([.jobs[] | .name + "=" + (.conclusion // .status)] | join(", "))'
A=/c/tmp/neonwork/art_$TAG; rm -rf "$A"; mkdir -p "$A"
gh run download "$RID" --repo sofffik/video-bench-runner --dir "$A" 2>&1 | tail -2
KEY=$(tr -d '\r\n' < key.txt)
for d in "$A"/result-*; do
  [ -d "$d" ] || continue
  o=${d##*/result-}
  KEY=$KEY openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in "$d/result.enc" > "$R/${TAG}_$o.txt" && wc -l "$R/${TAG}_$o.txt"
done
