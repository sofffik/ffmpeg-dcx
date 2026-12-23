"""Markdown tables from sizes.csv (sizes, encode times, framemd5 check) and harness.txt (decode times, sample hashes).
usage: python summarize.py [folder]   (default: current folder)"""
import collections, csv, os, statistics, sys

d = sys.argv[1] if len(sys.argv) > 1 else '.'
rows = list(csv.DictReader(open(os.path.join(d, 'sizes.csv'))))
sz = {(r['clip'], r['codec']): r for r in rows}
CODECS = ['dcxv_v2', 'dcxv_v3', 'x264_veryslow', 'x264_ultrafast', 'x265_medium', 'x265_veryslow', 'ffv1_g1_12', 'ffv1_g250_12', 'ffv1_g250_4']
clips = {b: [c for c in dict.fromkeys(r['clip'] for r in rows if r['bits'] == b)] for b in ('8', '10')}

dec = collections.defaultdict(list); src = {}; hashes = {}; kinds = set()
for l in open(os.path.join(d, 'harness.txt')):
    t = l.split()
    if not t: continue
    if t[0] == 'SRCHASH': src[t[1].rsplit('.', 1)[0]] = (t[3], int(t[4]))
    elif t[0] in ('HASH', 'LIBHASH'):
        clip, codec = t[1].split('__'); codec = codec.rsplit('.', 1)[0]
        hashes[(clip, codec, 'av' if t[0] == 'HASH' else 'lib')] = (t[3], int(t[4])) if t[0] == 'HASH' else (t[2], int(t[3]))
    elif t[0] == 'TIME':
        clip, codec = t[1].split('__'); codec = codec.rsplit('.', 1)[0]
        if int(t[5]) > 0 and float(t[6]) > 0:
            dec[(clip, codec, t[2], t[3])].append(int(t[5]) / float(t[6])); kinds.add(t[2])


def fps(clip, codec, threads, kind=None):
    """median decode frames/s; dcxv: libdcx unless kind is given; the rest: libavcodec (or the command line)"""
    for k in ([kind] if kind else (['lib', 'av', 'cli'] if codec.startswith('dcxv') else ['av', 'cli'])):
        v = dec.get((clip, codec, k, threads))
        if v: return statistics.median(v)
    return None


bad = [k for k, r in sz.items() if r['bitexact'] != 'yes']
print('\n## Summary')
print('files: %d, framemd5 equal to the source on every file: %s %s' % (len(sz), not bad, bad or ''))
badh = [k for k, v in hashes.items() if src.get(k[0]) != v]
print('C harness: %d decoder outputs hashed (every sample), all equal to the source hash and frame count: %s %s'
      % (len(hashes), not badh, badh or ''))
print('decode timing source:', ', '.join(sorted(kinds)) or 'none')
f = lambda v, p='%.1f': '-' if v is None else p % v


def table(title, cell, total=None):
    for b in ('8', '10'):
        if not clips[b]: continue
        print('\n### %s, %s-bit' % (title, b))
        print('| clip | ' + ' | '.join(CODECS) + ' |'); print('|---' * (len(CODECS) + 1) + '|')
        for c in clips[b]:
            print('| %s | %s |' % (c.split('_')[0], ' | '.join(cell(c, k) for k in CODECS)))
        if total: print('| **all** | %s |' % ' | '.join(total(clips[b], k) for k in CODECS))


def have(cl, k): return all((c, k) in sz and int(sz[(c, k)]['bytes']) > 0 for c in cl)
def tot(cl, k, field): return sum(float(sz[(c, k)][field]) for c in cl)


table('File size: dcxv v2 in MB, the others against dcxv v2',
      lambda c, k: '-' if (c, k) not in sz or sz[(c, k)]['bytes'] == '0' else ('%.2f MB' % (int(sz[(c, k)]['bytes']) / 1e6) if k == 'dcxv_v2'
                   else '%+.2f %%' % (100 * (int(sz[(c, k)]['bytes']) / int(sz[(c, 'dcxv_v2')]['bytes']) - 1))),
      lambda cl, k: '-' if not have(cl, k) else ('**%.1f MB**' % (tot(cl, k, 'bytes') / 1e6) if k == 'dcxv_v2'
                    else '**%+.2f %%**' % (100 * (tot(cl, k, 'bytes') / tot(cl, 'dcxv_v2', 'bytes') - 1))))
table('Encode: frames/s (wall, all threads) / CPU seconds per frame',
      lambda c, k: '-' if (c, k) not in sz or float(sz[(c, k)]['enc_wall_s']) <= 0 else '%.1f / %.2f' % (
          int(sz[(c, k)]['frames']) / float(sz[(c, k)]['enc_wall_s']), float(sz[(c, k)]['enc_cpu_s']) / int(sz[(c, k)]['frames'])),
      lambda cl, k: '-' if not have(cl, k) else '**%.1f / %.2f (CPU %.2fx v2)**' % (
          tot(cl, k, 'frames') / tot(cl, k, 'enc_wall_s'), tot(cl, k, 'enc_cpu_s') / tot(cl, k, 'frames'),
          tot(cl, k, 'enc_cpu_s') / tot(cl, 'dcxv_v2', 'enc_cpu_s')))


def dtot(cl, k, t):
    v = [fps(c, k, t) for c in cl]
    return None if None in v or not v else sum(int(sz[(c, k)]['frames']) for c in cl) / sum(int(sz[(c, k)]['frames']) / x for c, x in zip(cl, v))


table('Decode frames/s: 1 thread / all threads (median of rounds; dcxv through libdcx)',
      lambda c, k: '%s / %s' % (f(fps(c, k, '1')), f(fps(c, k, '0'))),
      lambda cl, k: '**%s / %s**' % (f(dtot(cl, k, '1')), f(dtot(cl, k, '0'))))
if 'av' in kinds and any(k[1].startswith('dcxv') and k[2] == 'av' for k in dec):
    print('\n### dcxv through the FFmpeg decoder (libavcodec), frames/s 1 thread / all threads')
    print('| clip | dcxv_v2 | dcxv_v3 |'); print('|---|---|---|')
    for b in ('8', '10'):
        for c in clips[b]:
            print('| %s | %s |' % (c.split('_')[0], ' | '.join('%s / %s' % (f(fps(c, k, '1', 'av')), f(fps(c, k, '0', 'av'))) for k in CODECS[:2])))
print('\n### dcxv v3 decode speed against the others, one thread (v3 fps / other fps)')
others = [c for c in CODECS if c != 'dcxv_v3']
print('| clip | ' + ' | '.join(others) + ' |'); print('|---' * (len(others) + 1) + '|')
for b in ('8', '10'):
    for c in clips[b]:
        a = fps(c, 'dcxv_v3', '1')
        print('| %s | %s |' % (c.split('_')[0], ' | '.join(f(a / fps(c, k, '1') if a and fps(c, k, '1') else None, '%.2fx') for k in others)))
