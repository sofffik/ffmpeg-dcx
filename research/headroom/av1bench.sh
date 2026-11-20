#!/bin/bash
# Lossless comparison incl. AV1 (libaom fast/slow, SVT-AV1) and VP9, 8 frames per clip, every file checked bit-exact.
# Output: one line per (clip, codec): clip codec bytes seconds exact
SP="$(cd "$(dirname "$0")/.." && pwd)"
FF="$HOME/AppData/Local/Microsoft/WinGet/Packages/Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe/ffmpeg-9.0.2-full_build/bin/ffmpeg.exe"
DX="/c/tmp/ffmpeg-dcx/out-win/ffmpeg.exe"
O="$SP/av1"; mkdir -p "$O"
N=8
md(){ "$1" -hide_banner -loglevel error -i "$2" -frames:v $N -pix_fmt "$3" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | sha256sum | cut -c1-16; }
run(){  # clip pixfmt name tool args...
  local clip="$1" pf="$2" name="$3" tool="$4"; shift 4
  local ext=mkv; [ "$name" = dcxv ] && ext=mp4
  local out="$O/${name}_$(basename "$clip" .y4m).$ext"
  local s=$(date +%s%N)
  "$tool" -v error -y -i "$clip" -frames:v $N "$@" "$out" 2>/dev/null
  local e=$(date +%s%N)
  local ex=NO; [ "$(md "$tool" "$out" "$pf")" = "$REF" ] && ex=yes
  echo "$(basename "$clip" .y4m | cut -d_ -f1) $name $(wc -c < "$out" | tr -d ' ') $(( (e - s) / 1000000 )) $ex"
}
for clip in "$SP/derf/pedestrian_area_1080p25.y4m" "$SP/long/crowd_run_1080p50.y4m" "$SP/long/riverbed_1080p25.y4m" "$SP/derf/sunflower_1080p25.y4m" "$SP/ed/ed_f480.y4m" "$SP/ed/ed_f1000.y4m" "$SP/long/Boat_1920x1080_5994_10bit_420.y4m" "$SP/native10/DinnerSceneCropped_1920x1080_2997fps_10bit_420.y4m" "$SP/long/ToddlerFountain_1920x1080_2997fps_10bit_420.y4m" "$SP/native10/MeridianShore_1920x1080_5994_hdr10.y4m"; do
  case "$clip" in *10bit*|*hdr10*) pf=yuv420p10le;; *) pf=yuv420p;; esac
  REF=$(md "$FF" "$clip" $pf)
  run "$clip" $pf dcxv "$DX" -c:v dcxv -g 250 -slices 8
  run "$clip" $pf x264vs "$FF" -pix_fmt $pf -c:v libx264 -qp 0 -preset veryslow
  run "$clip" $pf x265 "$FF" -pix_fmt $pf -c:v libx265 -x265-params lossless=1:log-level=error
  run "$clip" $pf ffv1 "$FF" -pix_fmt $pf -c:v ffv1 -level 3 -coder 2 -context 1 -slices 4
  run "$clip" $pf aom-cpu6 "$FF" -pix_fmt $pf -c:v libaom-av1 -cpu-used 6 -aom-params lossless=1
  run "$clip" $pf aom-cpu2 "$FF" -pix_fmt $pf -c:v libaom-av1 -cpu-used 2 -aom-params lossless=1
  run "$clip" $pf svt-p4 "$FF" -pix_fmt $pf -c:v libsvtav1 -preset 4 -svtav1-params lossless=1
  run "$clip" $pf vp9-cpu1 "$FF" -pix_fmt $pf -c:v libvpx-vp9 -lossless 1 -cpu-used 1 -deadline good
done
echo DONE
