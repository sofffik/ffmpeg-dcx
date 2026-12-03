"""Per-clip size table by length from the proof run's lenlab outputs (<clip>_v2.txt, _old.txt, _new.txt).
usage: python len_table.py <folder with the outputs, or a raw job output file>"""
import os, re, sys, collections
src = sys.argv[1]
F = collections.defaultdict(dict); T = {}
def feed(name, lines):
    c, v = name.rsplit('_', 1)
    for l in lines:
        t = l.split()
        if t and t[0] == 'F': F[(c, v)][int(t[1])] = (int(t[2]), int(t[3]), int(t[-1]))
        if t and t[0] == 'T': T[(c, v)] = (int(t[1]), int(t[2]), int(t[3]), float(t[4]), float(t[5]))
if os.path.isdir(src):
    for f in sorted(os.listdir(src)):
        m = re.match(r'(.+_(v2|old|new))\.txt$', f)
        if m: feed(m.group(1), open(os.path.join(src, f)))
else:
    name = None; buf = []
    for l in open(src):
        m = re.match(r'## (.+_(v2|old|new))\.txt$', l.strip())
        if m:
            if name: feed(name, buf)
            name, buf = m.group(1), []
        elif name: buf.append(l)
    if name: feed(name, buf)
clips = sorted({c for c, v in F}, key=lambda c: (('10bit' in c or 'hdr10' in c), c))
L = [30, 60, 120, 0]   # 0 = the whole clip (250 frames Xiph, 130 AOM)
print('\n### v3 size against v2 by length: as on main -> with the new map refresh (maps sent after frame 1)')
print('| clip | frames | ' + ' | '.join(('%d frames' % n) if n else 'whole clip' for n in L) + ' | bit-exact frames v2/old/new | encode s old -> new | decode s old -> new | new maps after frame 1 |')
print('|---' * (len(L) + 6) + '|')
worse = 0
for c in clips:
    n = len(F[(c, 'v2')]); cells = []
    for k in L:
        k = k or n
        if k > n: cells.append('-'); continue
        s = lambda v: sum(F[(c, v)][j][0] for j in range(k))
        o, w = 100 * (s('old') / s('v2') - 1), 100 * (s('new') / s('v2') - 1); worse += w > o + 1e-9
        cells.append('%+.2f -> %+.2f %%' % (o, w))
    maps = sum(1 for j, x in F[(c, 'new')].items() if j > 1 and x[1] > 0)
    ok = '/'.join(str(sum(x[2] for x in F[(c, v)].values())) for v in ('v2', 'old', 'new'))
    to, tn = T.get((c, 'old')), T.get((c, 'new'))
    print('| %s | %d | %s | %s | %.1f -> %.1f | %.2f -> %.2f | %d |' % (c.split('_')[0], n, ' | '.join(cells), ok, to[3], tn[3], to[4], tn[4], maps))
tot = lambda v, sel: sum(sum(x[0] for x in F[(c, v)].values()) for c in clips if sel(c))
for name, sel in (('8-bit', lambda c: not ('10bit' in c or 'hdr10' in c)), ('10-bit', lambda c: '10bit' in c or 'hdr10' in c)):
    if tot('v2', sel): print('%s, whole clips: v3 as on main %+.2f %%, new %+.2f %% against v2' % (name, 100 * (tot('old', sel) / tot('v2', sel) - 1), 100 * (tot('new', sel) / tot('v2', sel) - 1)))
print('cells where the new encoder is bigger than the old: %d' % worse)
