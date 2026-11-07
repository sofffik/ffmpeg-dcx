#!/usr/bin/env bash
# Lossless benchmark on Xiph derf 1080p sequences (first 100 frames each). Every result is decoded and compared
# frame by frame with the original (framemd5). Output: D:\bbb-dcx\derf\bench.csv and a table on stdout.
set -u
cd /d/bbb-dcx/derf
FULL="$(python -c 'import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())')"
DCX=/c/tmp/ffmpeg-dcx/out-win/ffmpeg.exe
LAB=/c/tmp/dcx8lab/lab2.exe
fp() { "$1" -hide_banner -loglevel error -i "$2" -f framemd5 - | grep -v '^#' | awk -F, '{print $NF}' | md5sum | cut -d' ' -f1; }
echo "clip,codec,bytes,seconds,bitexact" > bench.csv
for y in *.y4m; do
  n=${y%.y4m}; ref=$(fp "$FULL" "$y")
  enc() {  # name, ffmpeg binary, output file, args...
    local name=$1 bin=$2 out=$3; shift 3
    local s=$(date +%s.%N); "$bin" -hide_banner -loglevel error -y -i "$y" "$@" "$out"; local e=$(date +%s.%N)
    local ok=no; [ "$(fp "$bin" "$out")" = "$ref" ] && ok=yes
    echo "$n,$name,$(stat -c %s "$out"),$(python -c "print('%.1f' % ($e-$s))"),$ok" | tee -a bench.csv
    rm -f "$out"
  }
  enc x264_medium   "$FULL" t.mkv -c:v libx264 -qp 0 -preset medium -threads 8
  enc x264_veryslow "$FULL" t.mkv -c:v libx264 -qp 0 -preset veryslow -threads 8
  enc x265_lossless "$FULL" t.mkv -c:v libx265 -x265-params lossless=1:log-level=error -preset medium
  enc ffv1_best     "$FULL" t.mkv -c:v ffv1 -level 3 -coder 2 -context 1 -slices 4 -threads 8
  enc dcxv_ffmpeg   "$DCX"  t.mp4 -c:v dcxv -g 250 -slices 1 -threads 8
  s=$(date +%s.%N); r=$(GOP=250 BFR=0 "$LAB" "$y" v); e=$(date +%s.%N)
  b=$(echo "$r" | sed 's/.*total bytes \([0-9]*\).*/\1/'); ok=no; echo "$r" | grep -q "verify bit-exact" && ok=yes
  echo "$n,dcxv_motion_halfpel,$b,$(python -c "print('%.1f' % ($e-$s))"),$ok" | tee -a bench.csv
done
python - <<'PY'
import csv, collections
rows=list(csv.DictReader(open('bench.csv'))); by=collections.defaultdict(dict)
for r in rows: by[r['clip']][r['codec']]=r
codecs=['x264_medium','x264_veryslow','x265_lossless','ffv1_best','dcxv_ffmpeg','dcxv_motion_halfpel']
print('\n| clip | ' + ' | '.join(codecs) + ' | best | dcxv+motion vs x264 veryslow |')
print('|' + '---|' * (len(codecs) + 3))
tot=collections.Counter()
for clip, d in by.items():
    sizes={c:int(d[c]['bytes']) for c in codecs if c in d}
    best=min(sizes, key=sizes.get)
    for c in sizes: tot[c]+=sizes[c]
    bad=[c for c in codecs if c in d and d[c]['bitexact']!='yes']
    print('| %s | %s | %s | %+.1f%% |%s' % (clip, ' | '.join('%.1f MB' % (sizes[c]/1e6) for c in codecs if c in sizes), best,
          100*(sizes['dcxv_motion_halfpel']/sizes['x264_veryslow']-1), ' NOT EXACT: '+','.join(bad) if bad else ''))
print('| **all** | %s | %s | %+.1f%% |' % (' | '.join('%.1f MB' % (tot[c]/1e6) for c in codecs), min(tot, key=tot.get),
      100*(tot['dcxv_motion_halfpel']/tot['x264_veryslow']-1)))
PY
