#!/bin/bash
# Encode + decode speed of lossless codecs on longer clips; every file checked bit-exact.
# Decode: median of 3 runs, 1 thread and all threads, timed by ffmpeg -benchmark (rtime of the decode loop).
# Output lines: clip codec frames bytes enc_ms dec1_ms decN_ms exact
SP="$(cd "$(dirname "$0")/.." && pwd)"
FF="/c/Users/Sofi Budman/AppData/Local/Microsoft/WinGet/Packages/Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe/ffmpeg-9.0.2-full_build/bin/ffmpeg.exe"
DX="/c/tmp/ffmpeg-dcx/out-win/ffmpeg.exe"
O="$SP/dec"; mkdir -p "$O"
md(){ "$1" -hide_banner -loglevel error -i "$2" -frames:v "$3" -pix_fmt "$4" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | sha256sum | cut -c1-16; }
rt(){ "$@" 2>&1 | tr -d '\r' | grep -o 'rtime=[0-9.]*s' | tail -1 | sed 's/rtime=//; s/s$//'; }
med3(){ printf '%s\n' "$@" | sort -g | sed -n 2p; }
for item in "crowd:$SP/long/crowd_run_1080p50.y4m:60" "ed1000:$SP/ed/ed_f1000.y4m:60" "Boat10:$SP/long/Boat_1920x1080_5994_10bit_420.y4m:40" "Dinner10:$SP/native10/DinnerSceneCropped_1920x1080_2997fps_10bit_420.y4m:12"; do
  IFS=: read name clip n <<< "$item"
  case "$clip" in *10bit*|*hdr10*) pf=yuv420p10le;; *) pf=yuv420p;; esac
  REF=$(md "$FF" "$clip" $n $pf)
  for cfg in "dcxv|$DX|mp4|-c:v dcxv -g 250 -slices 8" \
             "x264vs|$FF|mkv|-pix_fmt $pf -c:v libx264 -qp 0 -preset veryslow" \
             "x265|$FF|mkv|-pix_fmt $pf -c:v libx265 -x265-params lossless=1:log-level=error" \
             "ffv1|$FF|mkv|-pix_fmt $pf -c:v ffv1 -level 3 -coder 2 -context 1 -slices 4" \
             "av1-aom6|$FF|mkv|-pix_fmt $pf -c:v libaom-av1 -cpu-used 6 -aom-params lossless=1" \
             "vp9|$FF|mkv|-pix_fmt $pf -c:v libvpx-vp9 -lossless 1 -cpu-used 4 -deadline good"; do
    IFS='|' read cn tool ext args <<< "$cfg"
    out="$O/${cn}_$name.$ext"
    s=$(date +%s%N); "$tool" -v error -y -i "$clip" -frames:v $n $args "$out" 2>/dev/null; e=$(date +%s%N)
    enc=$(( (e - s) / 1000000 ))
    ex=NO; [ "$(md "$tool" "$out" $n $pf)" = "$REF" ] && ex=yes
    dect=(); decm=()
    for r in 1 2 3; do
      dect+=( $(rt "$tool" -hide_banner -benchmark -threads 1 -i "$out" -f null -) )
      decm+=( $(rt "$tool" -hide_banner -benchmark -i "$out" -f null -) )
    done
    echo "$name $cn $n $(wc -c < "$out" | tr -d ' ') $enc $(med3 "${dect[@]}") $(med3 "${decm[@]}") $ex"
  done
done
echo DONE
