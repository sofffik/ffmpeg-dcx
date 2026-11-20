#!/bin/bash
# usage: sweep.sh <hdrdir> <label> "<extra -D flags>" [set]
# Builds the 8-bit and 10-bit harness with the flags, runs the clip set, prints total bytes per group and
# fails loudly if any frame is not bit-exact. Sets: tune (default), held, all.
X="$(cd "$(dirname "$0")" && pwd)"
SP="$(cd "$X/.." && pwd)"
HD="$1"; LB="$2"; FL="$3"; SET="${4:-tune}"
PY312="$HOME/AppData/Local/Programs/Python/Python312/python.exe"
"$PY312" -m ziglang cc -O3 -ffp-contract=off -DBITS=8  $FL -I"$HD" "$X/bench10.c" -o "$X/s8_$$.exe" || exit 1
"$PY312" -m ziglang cc -O3 -ffp-contract=off -DBITS=10 $FL -I"$HD" "$X/bench10.c" -o "$X/s10_$$.exe" || exit 1
T8="$SP/derf/crowd_run_1080p50.y4m:12 $SP/derf/sunflower_1080p25.y4m:12 $SP/ed/ed_f480.y4m:24"
H8="$SP/derf/park_joy_1080p50.y4m:12 $SP/derf/pedestrian_area_1080p25.y4m:12 $SP/derf/riverbed_1080p25.y4m:8 $SP/ed/ed_f1000.y4m:24 $SP/edmap/ed_f120.y4m:16"
N="$SP/native10"
T10="$N/Aerial3200_1920x1080_5994_10bit_420.y4m:12 $N/FoodMarket_1920x1080_5994_10bit_420.y4m:12 $N/SolLevanteDragons_1920x1080p24_hdr10.y4m:12 $N/ToddlerFountain_1920x1080_2997fps_10bit_420.y4m:12"
H10="$N/Boat_1920x1080_5994_10bit_420.y4m:12 $N/DinnerSceneCropped_1920x1080_2997fps_10bit_420.y4m:12 $N/MeridianShore_1920x1080_5994_hdr10.y4m:12 $N/RitualDance_1920x1080_5994_10bit_420.y4m:12 $N/TunnelFlag_1920x1080_5994_10bit_420.y4m:12"
case "$SET" in
  tune) G8="$T8"; G10="$T10";;
  held) G8="$H8"; G10="$H10";;
  all)  G8="$T8 $H8"; G10="$T10 $H10";;
  long) G8="$SP/long/crowd_run_1080p50.y4m:60 $SP/long/riverbed_1080p25.y4m:60"; G10="$SP/long/Boat_1920x1080_5994_10bit_420.y4m:40 $SP/long/ToddlerFountain_1920x1080_2997fps_10bit_420.y4m:40";;
esac
run() {  # exe, list -> "total bad per-clip..."
  local tot=0 bad=0 per=""
  for it in $2; do
    f="${it%:*}"; n="${it##*:}"
    r=$("$1" "$f" "$n" 8 250 0 | sed -E 's/.*: ([0-9]+) bytes, ([0-9]+) frames NOT.*/\1 \2/')
    set -- "$1" "$2" $r
    tot=$((tot + $3)); bad=$((bad + $4)); per="$per $3"
  done
  echo "$tot $bad$per"
}
A=$(run "$X/s8_$$.exe" "$G8"); B=$(run "$X/s10_$$.exe" "$G10")
rm -f "$X/s8_$$.exe" "$X/s10_$$.exe"
echo "$LB|$SET|$A|$B"
