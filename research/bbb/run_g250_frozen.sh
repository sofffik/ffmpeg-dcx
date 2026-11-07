#!/usr/bin/env bash
# dcxv with keyframe every 250 (x264 default keyint) on the full 1080p film; every frame checked.
set -u
cd /d/bbb-dcx; IN=big_buck_bunny_1080p24.y4m; OUTF=big_buck_bunny_1080p24_dcxv_g250.mp4
FULL="$(python -c 'import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())')"; DCX=/c/tmp/ffmpeg-dcx/out-win/ffmpeg.exe
log() { echo "$*" | tee -a results_g250.txt; }
: > results_g250.txt
log "dcxv -g 250 -slices 8 on $IN"
s=$(date +%s); "$DCX" -hide_banner -loglevel error -y -i $IN -threads 8 -c:v dcxv -g 250 -slices 8 $OUTF; e=$(date +%s)
log "   encode: $((e-s)) s, $(python -c "print('%.1f' % (14315/($e-$s)))") fps, $(( $(stat -c %s $OUTF) / 1000000 )) MB"
"$FULL" -hide_banner -loglevel error -y -i $IN -pix_fmt yuv420p -f framemd5 ref250.md5
"$DCX" -hide_banner -loglevel error -y -threads 8 -i $OUTF -f framemd5 dec250.md5
same=$(paste -d' ' <(grep -v '^#' ref250.md5 | awk -F, '{print $NF}') <(grep -v '^#' dec250.md5 | awk -F, '{print $NF}') | awk '$1==$2' | wc -l)
log "   identical frames: $same of 14315 -> $([ "$same" = 14315 ] && echo PASS bit-exact || echo FAIL)"
for f in $OUTF big_buck_bunny_1080p24_x264lossless.mp4 big_buck_bunny_1080p24_ffv1best.mkv big_buck_bunny_1080p24_dcxv.mp4; do log "   $f: $(( $(stat -c %s $f) / 1000000 )) MB"; done
rm -f ref250.md5 dec250.md5; log "done"
