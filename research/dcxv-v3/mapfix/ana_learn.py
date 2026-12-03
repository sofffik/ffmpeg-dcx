"""Learned-table estimate against the current version 3 and version 2, per block of frames.
usage: python ana_learn.py v2.txt v3_oracle.txt v3_learn.txt [blocks]
Estimated bytes of a frame under a learned-table format = actual v3 bytes - its table bytes - A/8 + L/8 (+ map bytes of
that variant instead of the actual map bytes). Keyframe: unchanged. All in % of the v2 bytes of the block."""
import sys
def rd(fn, tag):
    D = {}
    for l in open(fn):
        t = l.split()
        if t and t[0] == tag: D[int(t[1])] = list(map(float, t[2:]))
    return D
v2 = rd(sys.argv[1], 'F'); v3 = rd(sys.argv[2], 'F'); O = rd(sys.argv[2], 'O'); L = rd(sys.argv[3], 'L')
nb = int(sys.argv[4]) if len(sys.argv) > 4 else 5
n = min(len(v2), len(v3), len(L)); edges = [round(i * n / nb) for i in range(nb + 1)]
names = ['L16', 'L32', 'L64', 'L64mix', 'L16 decay', 'L32 decay', 'L64 decay', 'L64mix decay']
mbi = [0, 1, 2, 2, 3, 4, 5, 5]
print('frames | v3 now | ' + ' | '.join(names) + '   (each: estimated size against v2)')
tot2 = 0; tot3 = 0; totv = [0.0] * 8
for a, b in zip(edges, edges[1:]):
    s2 = s3 = 0; sv = [0.0] * 8
    for j in range(a, b):
        s2 += v2[j][0]; s3 += v3[j][0]
        for k in range(8):
            if j == 0: sv[k] += v3[j][0]; continue
            sv[k] += v3[j][0] - v3[j][1] - v3[j][2] - O[j][0] / 8 + L[j][k] / 8 + L[j][8 + mbi[k]]
    tot2 += s2; tot3 += s3; totv = [x + y for x, y in zip(totv, sv)]
    print('%d-%d | %+.2f %% | ' % (a, b - 1, 100 * (s3 / s2 - 1)) + ' | '.join('%+.2f %%' % (100 * (x / s2 - 1)) for x in sv))
print('all | %+.2f %% | ' % (100 * (tot3 / tot2 - 1)) + ' | '.join('%+.2f %%' % (100 * (x / tot2 - 1)) for x in totv))
