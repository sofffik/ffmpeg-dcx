#!/usr/bin/env bash
# Partial download of the first 100 frames of Xiph derf 1080p sequences (range request), cut to whole frames.
cd /d/bbb-dcx/derf
for n in park_joy_1080p50 crowd_run_1080p50 pedestrian_area_1080p25 riverbed_1080p25 sunflower_1080p25 elephants_dream_1080p24; do
  [ -f $n.y4m ] && continue
  curl -sSL --retry 10 -r 0-312000000 -o $n.part https://media.xiph.org/video/derf/y4m/$n.y4m || { echo "$n download failed"; continue; }
  python - "$n" <<'PY'
import sys
n=sys.argv[1]; d=open(n+'.part','rb').read()
h=d.index(b'\n')+1; hdr=d[:h].decode(); W=int(hdr.split(' W')[1].split()[0]); H=int(hdr.split(' H')[1].split()[0])
c=[t for t in hdr.split() if t.startswith('C')]; cs=c[0] if c else 'C420'
fs={'C420':W*H*3//2,'C422':W*H*2,'C444':W*H*3}[[k for k in ('C420','C422','C444') if cs.startswith(k)][0] if any(cs.startswith(k) for k in ('C420','C422','C444')) else 'C420']
out=[d[:h]]; p=h; k=0
while k<100 and d[p:p+5]==b'FRAME':
    e=d.index(b'\n',p)+1
    if e+fs>len(d): break
    out.append(d[p:e+fs]); p=e+fs; k+=1
open(n+'.y4m','wb').write(b''.join(out)); print(n, hdr.strip(), 'frames', k)
PY
  rm -f $n.part
done
echo "all downloads done"
