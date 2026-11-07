#!/usr/bin/env bash
# dcxv version 2 (motion, half pixel) in Sofi's ffmpeg on the 6 Xiph 1080p clips; every result checked bit-exact.
# Compared with the earlier results in bench.csv (x264, x265, FFV1, dcxv v1, lab coder).
set -u
cd /d/bbb-dcx/derf
DCX=/c/tmp/ffmpeg-dcx/out-win/ffmpeg.exe
FULL="$(python -c 'import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())')"
fp() { "$1" -hide_banner -loglevel error -threads 8 -i "$2" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1; }
echo "clip,codec,bytes,seconds,bitexact" > bench_v2.csv
for y in *.y4m; do
  n=${y%.y4m}; ref=$(fp "$FULL" "$y")
  for cfg in "dcxv2_fast_1slice:-slices 1" "dcxv2_fast_8slices:-slices 8"; do
    name=${cfg%%:*}; args=${cfg#*:}
    s=$(date +%s.%N); "$DCX" -hide_banner -loglevel error -y -i "$y" -threads 8 -c:v dcxv -g 250 $args t.mp4; e=$(date +%s.%N)
    ok=no; [ "$(fp "$DCX" t.mp4)" = "$ref" ] && ok=yes
    echo "$n,$name,$(stat -c %s t.mp4),$(python -c "print('%.1f' % ($e-$s))"),$ok" | tee -a bench_v2.csv
    rm -f t.mp4
  done
done
python - <<'PY'
import csv, collections
d=collections.defaultdict(dict)
for f in ('bench.csv','bench_v2.csv'):
    for r in csv.DictReader(open(f)): d[r['clip']][r['codec']]=r
cols=['x264_veryslow','x265_lossless','ffv1_best','dcxv_ffmpeg','dcxv_motion_halfpel','dcxv2_fast_1slice','dcxv2_fast_8slices']
print('| clip | ' + ' | '.join(cols) + ' | v2 (8 slices) vs x264 veryslow |'); print('|' + '---|' * (len(cols) + 2))
tot=collections.Counter(); sec=collections.Counter()
for c, r in d.items():
    for k in cols: tot[k]+=int(r[k]['bytes']); sec[k]+=float(r[k]['seconds'])
    bad=[k for k in cols if r[k]['bitexact']!='yes']
    print('| %s | %s | %+.1f%% |%s' % (c, ' | '.join('%.1f' % (int(r[k]['bytes'])/1e6) for k in cols),
          100*(int(r['dcxv2_fast_8slices']['bytes'])/int(r['x264_veryslow']['bytes'])-1), ' NOT EXACT: '+','.join(bad) if bad else ''))
print('| **all (MB)** | %s | %+.1f%% |' % (' | '.join('%.1f' % (tot[k]/1e6) for k in cols), 100*(tot['dcxv2_fast_8slices']/tot['x264_veryslow']-1)))
print('| **encode time, 600 frames (s)** | %s | |' % ' | '.join('%.0f' % sec[k] for k in cols))
PY
