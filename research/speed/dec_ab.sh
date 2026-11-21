#!/bin/bash
# Old vs new FFmpeg decode of the same dcxv files: 3 alternating pairs, 1 thread and all threads; new output checked against the source.
SP="$(cd "$(dirname "$0")/.." && pwd)"
FF="/c/Users/Sofi Budman/AppData/Local/Microsoft/WinGet/Packages/Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe/ffmpeg-9.0.2-full_build/bin/ffmpeg.exe"
OLD=/c/tmp/ffmpeg-dcx/out-win/ffmpeg.exe; NEW=/c/tmp/dcxbuild/out-win-bf/ffmpeg.exe
md(){ "$1" -hide_banner -loglevel error -i "$2" -frames:v "$3" -pix_fmt "$4" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | tr -d '\r' | sha256sum | cut -c1-16; }
rt(){ "$@" 2>&1 | tr -d '\r' | grep -o 'rtime=[0-9.]*s' | tail -1 | sed 's/rtime=//; s/s$//'; }
med(){ printf '%s\n' "$@" | sort -g | sed -n 2p; }
for item in "crowd:$SP/long/crowd_run_1080p50.y4m:60" "ed1000:$SP/ed/ed_f1000.y4m:60" "Boat10:$SP/long/Boat_1920x1080_5994_10bit_420.y4m:40" "Dinner10:$SP/native10/DinnerSceneCropped_1920x1080_2997fps_10bit_420.y4m:12"; do
  IFS=: read name clip n <<< "$item"; f="$SP/dec/dcxv_$name.mp4"
  case "$clip" in *10bit*|*hdr10*) pf=yuv420p10le;; *) pf=yuv420p;; esac
  ex=NO; [ "$(md "$NEW" "$f" $n $pf)" = "$(md "$FF" "$clip" $n $pf)" ] && ex=yes
  for th in 1 0; do
    o=(); w=()
    for r in 1 2 3; do
      if [ $r = 2 ]; then w+=( $(rt "$NEW" -hide_banner -benchmark -threads $th -i "$f" -f null -) ); o+=( $(rt "$OLD" -hide_banner -benchmark -threads $th -i "$f" -f null -) )
      else o+=( $(rt "$OLD" -hide_banner -benchmark -threads $th -i "$f" -f null -) ); w+=( $(rt "$NEW" -hide_banner -benchmark -threads $th -i "$f" -f null -) ); fi
    done
    lab=$([ $th = 1 ] && echo "1-thread" || echo "all-threads"); mo=$(med "${o[@]}"); mw=$(med "${w[@]}")
    awk -v c=$name -v t="$lab" -v n=$n -v a=$mo -v b=$mw -v e=$ex 'BEGIN{printf "%-9s %-11s old %5.1f fps  new %5.1f fps  %+5.1f %%  exact %s\n", c, t, n/a, n/b, 100*(a/b-1), e}'
  done
done
