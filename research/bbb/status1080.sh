#!/usr/bin/env bash
# One status line every 5 minutes for the 1080p run: download -> unpack -> encode/decode/compare.
D=/d/bbb-dcx; XZF=$D/big_buck_bunny_1080p24.y4m.xz; Y4F=$D/big_buck_bunny_1080p24.y4m; P=$D/pipeline_1080p.log
XZ=10842485720; Y4M=44525461935
sz() { stat -c %s "$1" 2>/dev/null || echo 0; }
prev=$(sz $XZF); sleep 60; dt=60
while true; do
  now=$(date +%H:%M); xzb=$(sz $XZF); yb=$(sz $Y4F)
  if grep -q "run finished" $P 2>/dev/null; then
    echo "$now FINISHED. $(grep -E 'PASS|FAIL' $D/results_1080p.txt | head -1 | sed 's/^ *//')"; exit 0
  elif grep -qiE "curl:|error|No space" $P 2>/dev/null; then
    echo "$now PROBLEM: $(grep -iE 'curl:|error|No space' $P | head -1)"; exit 1
  elif grep -q "unpack ok" $P 2>/dev/null; then
    step=$(grep -E '^[0-9]\.' $D/results.txt 2>/dev/null | tail -1)
    res=$(grep -E 'time:|fps|identical' $D/results.txt 2>/dev/null | tail -1 | sed 's/^ *//')
    files=$(for f in $D/big_buck_bunny_1080p24_*.m*; do [ -f "$f" ] && printf "%s %d MB; " "$(basename "$f")" $(( $(sz "$f") / 1000000 )); done)
    err=$(grep -iE "error|fail" $D/run_1080p.log 2>/dev/null | head -1)
    echo "$now RUNNING. step: ${step:-starting} | latest result: ${res:-none yet} | files: ${files:-none yet}${err:+ | ERROR: $err}"
  elif [ "$yb" -gt 0 ]; then
    echo "$now UNPACKING: $((yb/1000000)) of ~$((Y4M/1000000)) MB ($((yb*100/Y4M))%)"
  else
    rate=$(( (xzb - prev) / dt / 1000 )); left=$(( rate > 0 ? (XZ - xzb) / (rate * 1000) / 60 : -1 ))
    echo "$now DOWNLOADING: $((xzb/1000000)) of $((XZ/1000000)) MB ($((xzb*100/XZ))%), ~${rate} KB/s, ~${left} min left"
  fi
  prev=$xzb; dt=300; sleep 300
done
