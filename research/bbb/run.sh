#!/usr/bin/env bash
# Big Buck Bunny (lossless y4m, 4:2:0 colour) -> dcxv (dcx video: previous-frame prediction, keyframe every 12)
# in MP4 with Sofi's ffmpeg; check every frame bit-exact; compare with FFV1 (default and best) and x264 lossless.
set -u
IN="$1"; OUT=/d/bbb-dcx; cd "$OUT"
READY=/c/tmp/ffmpeg-dcx/out-win/READY
until [ -f "$READY" ]; do sleep 20; done                                          # wait for the dcxv build
FULL="$(python -c 'import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())')"   # full ffmpeg 7.1 (reference, comparisons)
DCX=/c/tmp/ffmpeg-dcx/out-win/ffmpeg.exe                                          # Sofi's ffmpeg with dcx + dcxv
read -r W H < <(head -c 200 "$IN" | head -1 | tr ' ' '\n' | sed -n 's/^W//p;s/^H//p' | tr '\n' ' ')
NAME=$(basename "$IN" .y4m); SL=${SLICES:-8}
q() { "$@" -hide_banner -loglevel error -y; }
log() { echo "$*" | tee -a results.txt; }
el() { python -c "print('%.0f s, %.1f fps' % ($2-$1, $3/($2-$1)))"; }
: > results.txt
log "source: $IN  ${W}x${H} 4:2:0 colour, 24 fps (lossless original)"

log "1. reference fingerprints of every original frame"
"$FULL" -hide_banner -loglevel error -y -i "$IN" -pix_fmt yuv420p -f framemd5 ref.md5
N=$(grep -vc '^#' ref.md5); log "   frames: $N"

log "2. encode with dcxv (Sofi's ffmpeg), keyframe every 12, $SL slices, 8 threads"
s=$(date +%s.%N); q "$DCX" -i "$IN" -threads 8 -c:v dcxv -g 12 -slices $SL "${NAME}_dcxv.mp4"; e=$(date +%s.%N)
log "   time: $(el $s $e $N)"

log "3. decode the dcxv file and compare every frame with the original"
s=$(date +%s.%N); q "$DCX" -threads 8 -i "${NAME}_dcxv.mp4" -f framemd5 dec.md5; e=$(date +%s.%N)
log "   decode time: $(el $s $e $N)"
D=$(grep -vc '^#' dec.md5)
same=$(paste -d' ' <(grep -v '^#' ref.md5 | awk -F, '{print $NF}') <(grep -v '^#' dec.md5 | awk -F, '{print $NF}') | awk '$1==$2' | wc -l)
log "   frames decoded: $D; identical to the original (colour included): $same of $N  -> $([ "$same" = "$N" ] && [ "$D" = "$N" ] && echo PASS bit-exact || echo FAIL)"

log "4. standard lossless codecs on the same frames"
t4() { local f=$1; shift; if [ ! -f "$f" ]; then local s=$(date +%s.%N); q "$FULL" -i "$IN" "$@" -threads 8 "$f"; local e=$(date +%s.%N); log "   $f: $(el $s $e $N)"; else log "   $f: from earlier run"; fi; }
t4 "${NAME}_ffv1.mkv" -c:v ffv1 -level 3 -slices 16
t4 "${NAME}_ffv1best.mkv" -c:v ffv1 -level 3 -coder 2 -context 1 -slices 4
t4 "${NAME}_x264lossless.mp4" -c:v libx264 -qp 0 -preset medium

log "5. sizes (raw 8-bit colour = $N frames x ${W}x${H} 4:2:0)"
RAW=$((N * W * H * 3 / 2))
for f in "${NAME}_dcxv.mp4" "${NAME}_ffv1.mkv" "${NAME}_ffv1best.mkv" "${NAME}_x264lossless.mp4"; do
  b=$(stat -c %s "$f"); log "   $f: $(python -c "print('%.1f MB, %.2fx smaller than raw (%.0f MB), %.2f bits per colour sample' % ($b/1e6, $RAW/$b, $RAW/1e6, $b*8/$RAW))")"
done
log "6. play it:  C:\\tmp\\ffmpeg-dcx\\out-win\\ffplay.exe D:\\bbb-dcx\\${NAME}_dcxv.mp4"
rm -f ref.md5 dec.md5
log "done"
