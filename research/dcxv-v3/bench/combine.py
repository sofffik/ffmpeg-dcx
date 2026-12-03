"""Cross-machine tables from the raw job outputs (the part after '== raw': sizes.csv, then the harness lines).
usage: python combine.py name1=file1 name2=file2 ..."""
import collections, statistics, sys

CODECS = ['dcxv_v2', 'dcxv_v3', 'x264_veryslow', 'x264_medium', 'x264_ultrafast', 'x265', 'ffv1']


def load(fn):
    sz = {}; dec = collections.defaultdict(list); raw = False; hdr = None
    for l in open(fn, encoding='utf-8', errors='replace'):
        l = l.rstrip('\r\n')
        if l == '== raw': raw = True; continue
        if not raw: continue
        if l.startswith('clip,bits,codec'): hdr = l.split(','); continue
        t = l.split()
        if t and t[0] == 'TIME':
            clip, codec = t[1].split('__'); codec = codec.rsplit('.', 1)[0]
            if int(t[5]) > 0 and float(t[6]) > 0: dec[(clip, codec, t[2], t[3])].append(int(t[5]) / float(t[6]))
        elif hdr and l.count(',') == len(hdr) - 1 and not l.startswith(('HASH', 'SRCHASH', 'LIBHASH')):
            r = dict(zip(hdr, l.split(','))); sz[(r['clip'], r['codec'])] = r
    return sz, dec


def fps(dec, clip, codec, threads):
    for k in (['lib', 'av', 'cli'] if codec.startswith('dcxv') else ['av', 'cli']):
        v = dec.get((clip, codec, k, threads))
        if v: return statistics.median(v)


M = {a.split('=')[0]: load(a.split('=')[1]) for a in sys.argv[1:]}
first = next(iter(M.values()))[0]
clips = {b: list(dict.fromkeys(c for (c, k), r in first.items() if r['bits'] == b)) for b in ('8', '10')}

print('## Sizes are the same on every machine for dcxv:',
      all(len({M[m][0][(c, k)]['bytes'] for m in M}) == 1 for b in clips for c in clips[b] for k in CODECS[:2]))
for b in ('8', '10'):
    cl = clips[b]
    print('\n### Totals, %s-bit (%d clips)' % (b, len(cl)))
    print('| machine | codec | size vs dcxv v2 | encode fps | encode CPU s/frame (x dcxv v2) | decode fps 1 thread | decode fps all threads |')
    print('|---|---|---|---|---|---|---|')
    for m, (sz, dec) in M.items():
        nf = sum(int(sz[(c, 'dcxv_v2')]['frames']) for c in cl)
        for k in CODECS:
            by = sum(int(sz[(c, k)]['bytes']) for c in cl); b2 = sum(int(sz[(c, 'dcxv_v2')]['bytes']) for c in cl)
            w = sum(float(sz[(c, k)]['enc_wall_s']) for c in cl); cp = sum(float(sz[(c, k)]['enc_cpu_s']) for c in cl)
            c2 = sum(float(sz[(c, 'dcxv_v2')]['enc_cpu_s']) for c in cl)
            d1 = nf / sum(int(sz[(c, k)]['frames']) / fps(dec, c, k, '1') for c in cl)
            da = nf / sum(int(sz[(c, k)]['frames']) / fps(dec, c, k, '0') for c in cl)
            print('| %s | %s | %s | %.1f | %.2f (%.2fx) | %.1f | %.1f |' % (
                m, k, '%.1f MB' % (by / 1e6) if k == 'dcxv_v2' else '%+.2f %%' % (100 * (by / b2 - 1)), nf / w, cp / nf, cp / c2, d1, da))

for t, name in (('1', 'one thread'), ('0', 'all threads')):
    print('\n### dcxv v3 decode fps / x264 ultrafast decode fps, %s' % name)
    print('| clip | ' + ' | '.join(M) + ' |'); print('|---' * (len(M) + 1) + '|')
    wins = collections.Counter()
    for b in ('8', '10'):
        for c in clips[b]:
            cells = []
            for m, (sz, dec) in M.items():
                r = fps(dec, c, 'dcxv_v3', t) / fps(dec, c, 'x264_ultrafast', t); wins[m] += r > 1; cells.append('%.2f' % r)
            print('| %s | %s |' % (c.split('_')[0], ' | '.join(cells)))
    print('| **v3 faster on** | ' + ' | '.join('%d of %d' % (wins[m], sum(map(len, clips.values()))) for m in M) + ' |')

print('\n### Ranges over the 14 clips, one thread: dcxv v3 decode fps / other decode fps')
print('| machine | ' + ' | '.join(k for k in CODECS if k != 'dcxv_v3') + ' |'); print('|---' * len(CODECS) + '|')
for m, (sz, dec) in M.items():
    cells = []
    for k in CODECS:
        if k == 'dcxv_v3': continue
        v = [fps(dec, c, 'dcxv_v3', '1') / fps(dec, c, k, '1') for b in clips for c in clips[b]]
        cells.append('%.2f-%.2fx' % (min(v), max(v)))
    print('| %s | %s |' % (m, ' | '.join(cells)))
print('\n### Ranges over the 14 clips: encode')
print('| machine | v3 fps / v2 fps | v3 CPU / v2 CPU | x264 veryslow CPU / v2 CPU | x265 CPU / v2 CPU | v2 fps / x264 veryslow fps | v2 fps / x265 fps |'); print('|---' * 7 + '|')
for m, (sz, dec) in M.items():
    allc = [c for b in clips for c in clips[b]]
    g = lambda k, f: [float(sz[(c, k)][f]) for c in allc]
    rr = lambda a, b: '%.2f-%.2fx' % (min(x / y for x, y in zip(a, b)), max(x / y for x, y in zip(a, b)))
    print('| %s | %s | %s | %s | %s | %s | %s |' % (m, rr(g('dcxv_v2', 'enc_wall_s'), g('dcxv_v3', 'enc_wall_s')), rr(g('dcxv_v3', 'enc_cpu_s'), g('dcxv_v2', 'enc_cpu_s')),
          rr(g('x264_veryslow', 'enc_cpu_s'), g('dcxv_v2', 'enc_cpu_s')), rr(g('x265', 'enc_cpu_s'), g('dcxv_v2', 'enc_cpu_s')),
          rr(g('x264_veryslow', 'enc_wall_s'), g('dcxv_v2', 'enc_wall_s')), rr(g('x265', 'enc_wall_s'), g('dcxv_v2', 'enc_wall_s'))))
print('\n### Size ranges over the clips (same on every machine)')
sz = first
for b in ('8', '10'):
    for k in CODECS[1:]:
        v = [100 * (int(sz[(c, k)]['bytes']) / int(sz[(c, 'dcxv_v2')]['bytes']) - 1) for c in clips[b]]
        print('%s-bit %s vs dcxv v2: %+.2f..%+.2f %%, smaller than v2 on %d of %d' % (b, k, min(v), max(v), sum(x < 0 for x in v), len(v)))
