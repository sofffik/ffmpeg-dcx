#!/usr/bin/env bash
# usage: wait_fetch.sh <run id> <tag>   waits for the run to finish, then downloads and decrypts every job's result
cd /c/tmp/videolab/server; export GH_TOKEN=$(printf 'protocol=https\nhost=github.com\n\n' | git credential fill 2>/dev/null | sed -n 's/^password=//p')
until [ "$(gh run view $1 --repo sofffik/video-bench-runner --json status -q .status 2>/dev/null)" = completed ]; do sleep 90; done
gh run view $1 --repo sofffik/video-bench-runner --json jobs -q '.jobs[] | "\(.name) \(.conclusion) \(.startedAt) \(.completedAt)"'
rm -rf art_$2 && mkdir art_$2 && gh run download $1 --repo sofffik/video-bench-runner --dir art_$2 2>&1 | tail -2
for d in art_$2/result-*; do o=${d##*/result-}; KEY=$(cat key.txt) openssl enc -d -aes-256-cbc -pbkdf2 -pass env:KEY -in $d/result.enc > results/$2_$o.txt && wc -l results/$2_$o.txt; done
