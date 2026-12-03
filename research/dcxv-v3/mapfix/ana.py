"""Per-frame comparison of lenlab outputs: v2 bytes against version-3 parts and the oracle code lengths.
usage: python ana.py v2.txt v3_oracle.txt [blocks]"""
import sys
def rd(fn):
    F, O = {}, {}
    for l in open(fn):
        t = l.split()
        if t and t[0] == 'F': F[int(t[1])] = list(map(int, t[2:]))
        if t and t[0] == 'O': O[int(t[1])] = list(map(float, t[2:]))
    return F, O
v2, _ = rd(sys.argv[1]); v3, O = rd(sys.argv[2])
nb = int(sys.argv[3]) if len(sys.argv) > 3 else 6
n = min(len(v2), len(v3)); edges = [round(i * n / nb) for i in range(nb + 1)]
print('frames | v3/v2-1 | map | tables | side | words+raw | A | A-B stale map | A-C | A-G better k-means | A-D 18k ctx | A-Au quantise | Au+R-E raw bits | words+raw-(A+R) coder | v3 samples-(v2-side) | (% of v2 bytes)')
for a, b in zip(edges, edges[1:]):
    r = range(max(a, 1) if a == 0 and nb > 1 else a, b)
    s2 = sum(v2[j][0] for j in r); s3 = sum(v3[j][0] for j in r)
    pct = lambda x: '%.2f' % (100 * x / s2)
    m = sum(v3[j][1] for j in r); tb = sum(v3[j][2] for j in r); sd = sum(v3[j][3] for j in r); wr = sum(v3[j][4] + v3[j][5] for j in r)
    g = lambda k: sum(O[j][k] for j in r) / 8
    A, B, C, D, Au, E, R, G = g(0), g(1), g(2), g(3), g(5), g(6), g(7), g(8)
    print('%d-%d | %+.2f %% | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s' % (r.start, r.stop - 1, 100 * (s3 / s2 - 1), pct(m), pct(tb), pct(sd), pct(wr),
          pct(A), pct(A - B), pct(A - C), pct(A - G), pct(A - D), pct(A - Au), pct(Au + R - E), pct(wr - A - R), pct(wr - (s2 - sd))))
