#!/usr/bin/env bash
# Where the time goes inside the dcxv version-3 NEON wavefront step, on the GitHub ARM runner: one build per
# ablation (one part of the step removed at a time), each timed against the same work done per sample by the scalar
# decoder. The ablated builds decode nonsense and are never part of the library; only their timing is read.
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
set -u
W=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$W/work" && cd "$W/work"
echo "== machine $(date -u +%FT%TZ)"
uname -m; nproc; lscpu | grep -E 'Model name|^CPU\(s\)|BogoMIPS' | cut -c1-120
gcc --version | head -1
awk '/cpu MHz|MHz/{print}' /proc/cpuinfo | head -2
S=${STEPS:-3000000}
echo "== steps per build: $S, 3 runs each, median reported"
printf '%-8s %12s %12s %10s %9s %9s\n' ablation spatial_ns temporal_ns scalar_ns sp_ratio tm_ratio
for a in none ctx tctx patch cmap lut raw nbbs store med words; do
  rm -rf t_$a; mkdir -p t_$a; cp -r "$W/dcxsrc/dcx" "$W/dcxsrc/lib" t_$a/
  python3 "$W/ablate.py" t_$a/dcx/dcxv3_neon.h $a > /dev/null || { echo "$a: ablation failed"; continue; }
  gcc -O2 -ffp-contract=off -DDCXV3_ABL_NAME="\"$a\"" -I t_$a -o kb_$a "$W/kernbench.c" -lm 2>kb_$a.log || { echo "$a BUILD FAILED"; head -5 kb_$a.log; continue; }
  for r in 1 2 3; do ./kb_$a $S > out_${a}_$r.txt; done
  sp=$(grep -h '^NEON ' out_${a}_*.txt | awk '{print $2}' | sort -n | sed -n 2p)
  tm=$(grep -h '^NEON ' out_${a}_*.txt | awk '{print $4}' | sort -n | sed -n 2p)
  sc=$(grep -h '^SCALAR' out_${a}_*.txt | awk '{print $2}' | sort -n | sed -n 2p)
  [ "$a" = none ] && echo "   patch build (scalar, shared): $(grep -h '^PATCHES' out_none_*.txt | awk '{print $2}' | sort -n | sed -n 2p) ns/sample"
  printf '%-8s %12s %12s %10s %9s %9s\n' "$a" "$sp" "$tm" "$sc" \
    "$(python3 -c "print('%.3f' % ($sc/$sp))")" "$(python3 -c "print('%.3f' % ($sc/$tm))")"
done
echo "== the real decoder on one clip, for the ratio the bench will see"
python3 "$W/get_clip.py" https://media.xiph.org/video/derf/y4m/crowd_run_1080p50.y4m crowd.y4m 20 > /dev/null
for a in none; do
  rm -rf d_$a; mkdir -p d_$a; cp -r "$W/dcxsrc/dcx" "$W/dcxsrc/lib" d_$a/
  python3 "$W/ablate.py" d_$a/dcx/dcxv3_neon.h $a > /dev/null || { echo "$a: ablation failed"; continue; }
  gcc -O2 -ffp-contract=off -pthread -I d_$a -o vc_$a "$W/dcxsrc/test/v3_check.c" d_$a/lib/dcx.c -lm 2>&1 | head -5
  echo "-- decoder ablation $a (none = the real decoder; the others decode nonsense, timing only)"
  ./vc_$a crowd.y4m 20 5 12 250 | grep -E "KIND|RESULT"
done
echo "== instruction count of one inner step (EDGE 0, no motion blocks)"
cat > probe.c <<'PEOF'
#include "dcx/dcxv3.h"
void dcxv3_probe_step(Dcxv3St *s, int t, int w, const uint8_t *up, const uint8_t *up2, uint8_t *const *rows,
                      const uint8_t *pt, Dcxv3V RP, const uint8_t *cmap, const int32_t *lut,
                      const uint8_t *w3, const uint8_t *r3, const uint8_t (*nbx)[32]);
void dcxv3_probe_step(Dcxv3St *s, int t, int w, const uint8_t *up, const uint8_t *up2, uint8_t *const *rows,
                      const uint8_t *pt, Dcxv3V RP, const uint8_t *cmap, const int32_t *lut,
                      const uint8_t *w3, const uint8_t *r3, const uint8_t (*nbx)[32])
{ dcxv3x_step_8(0, s, t, w, 0, 8, up, up2, rows, NULL, pt, RP, cmap, lut, w3, r3, nbx); }
PEOF
gcc -O2 -S -I "$W/dcxsrc" -o probe.s probe.c
python3 - <<'PEOF'
import re
from collections import Counter
s = open('probe.s').read().splitlines()
i = next(k for k, l in enumerate(s) if l.strip().startswith('dcxv3_probe_step:'))
end = next(k for k in range(i + 1, len(s)) if s[k].lstrip().startswith(('.size', '.cfi_endproc')))
ins = [l.split('//')[0].split(';')[0].strip() for l in s[i:end]]
ins = [l for l in ins if l and not l.startswith('.') and not l.endswith(':')]
c = Counter(l.split()[0] for l in ins)
spill = sum(1 for l in ins if re.match(r'(ldr|str)\s+q', l) and '[sp' in l)
print('instructions %d, q spill/fill %d' % (len(ins), spill))
print(', '.join('%s:%d' % (k, v) for k, v in c.most_common(24)))
PEOF
echo "== done $(date -u +%FT%TZ)"
