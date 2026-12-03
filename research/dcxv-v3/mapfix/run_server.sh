#!/usr/bin/env bash
# Server job for the version-3 length study: per-frame sizes of v2, v3 (with the oracle code lengths) and v3 with a new
# map every 16 frames when it pays (new default), learned-table estimates, on the clips where v3 loses most. Linux x64 job: 3 Xiph clips x 250 frames; ARM job: 3 AOM
# 10-bit clips x 130 frames (all they have); Windows job: nothing (sizes are the same on every machine).
set -u
W=$(cd "$(dirname "$0")" && pwd)
PY=""; for c in python3 python; do command -v $c >/dev/null && $c -c "import sys" 2>/dev/null && { PY=$(command -v $c); break; }; done
mkdir -p "$W/work" && cd "$W/work"
echo "== machine"; uname -a; lscpu 2>/dev/null | grep -E 'Model name' ; echo "dcx commit $(cat "$W/src/COMMIT")"
case "${OSK:-$(uname -s)}" in MINGW*|MSYS*|CYGWIN*) echo "windows job: nothing to do"; exit 0;; esac
X=https://media.xiph.org/video
case "${ARCH:-$(uname -m)}" in
  x86_64) CL=${CL:-"crowd_run_1080p50 pedestrian_area_1080p25 riverbed_1080p25"}; NF=${NF:-250} ;;
  *)      CL=${CL:-"SolLevanteDragons_1920x1080p24_hdr10 Boat_1920x1080_5994_10bit_420 DinnerSceneCropped_1920x1080_2997fps_10bit_420"}; NF=${NF:-130} ;;
esac
gcc -O2 -ffp-contract=off -pthread -o lenlab "$W/src/research/dcxv-v3/mapfix/lenlab.c" -lm 2> build.log || { cat build.log; exit 1; }
for c in $CL; do
  case $c in OldTown*|*10bit*) u=$X/aomctc/test_set/a2_2k;; *hdr10*) u=$X/aomctc/test_set/hdr2_2k;; *) u=$X/derf/y4m;; esac
  ${GETCLIP:-$PY "$W/get_clip.py"} $u/$c.y4m $c.y4m $NF
done
for c in $CL; do
  ( ./lenlab $c.y4m $NF 250 v2 > ${c}_v2.txt 2>&1 & ./lenlab $c.y4m $NF 250 v3:0:0 oracle > ${c}_v3.txt 2>&1 &
    ./lenlab $c.y4m $NF 250 v3:0:0 learn > ${c}_learn.txt 2>&1 & ./lenlab $c.y4m $NF 250 v3 > ${c}_pay.txt 2>&1 & wait ) &
done
wait
for c in $CL; do
  echo "== $c"; for v in v2 v3 learn pay; do echo "$v: $(grep '^T' ${c}_$v.txt) $(grep -c ' 1$' ${c}_$v.txt) frames bit-exact"; grep -iE "error|fail|mismatch" ${c}_$v.txt | head -3; done
  "$PY" "$W/src/research/dcxv-v3/mapfix/ana.py" ${c}_v2.txt ${c}_v3.txt 5
  "$PY" "$W/src/research/dcxv-v3/mapfix/ana_learn.py" ${c}_v2.txt ${c}_v3.txt ${c}_learn.txt 5
  echo "maps sent by the new default (frame bytes): $(awk '$1=="F" && $4>0 {printf "%s:%s ", $2, $4}' ${c}_pay.txt)"
done
c=$(echo $CL | cut -d' ' -f1)                      # timing: one process at a time on the machine
for r in 1 2; do for v in v3:0:0 v3 v2; do echo "TIMING $c $v round $r: $(./lenlab $c.y4m $NF 250 $v | grep '^T')"; done; done
echo "== raw"; for f in *_v2.txt *_v3.txt *_learn.txt *_pay.txt; do echo "## $f"; cat $f; done
echo "== done $(date +%T)"
