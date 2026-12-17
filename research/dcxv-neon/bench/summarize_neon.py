"""Turn a full.sh result file into the tables RESULTS.md needs: decode frames per second per clip for every decoder
kind and every rival, the ratio against x264 ultrafast, and the neutral control against the real build.
usage: python summarize_neon.py <result file> [more result files]
Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (see LICENSE.md)."""
import collections, re, sys, statistics

KIND = {'lib0': 'v3 scalar', 'lib3': 'v3 NEON', 'lib4': 'v3 NEON lockstep', 'lib': 'v3 libdcx',
        'ctl0': 'control scalar', 'ctl3': 'control NEON', 'ctl4': 'control NEON lockstep'}
SHORT = {'crowd_run_1080p50': 'crowd', 'park_joy_1080p50': 'park', 'pedestrian_area_1080p25': 'pedestrian',
         'riverbed_1080p25': 'riverbed', 'OldTownCross_1920x1080p50': 'OldTownCross'}

def short(c):
    if c in SHORT: return SHORT[c]
    return c.split('_19')[0].split('_1920')[0]

def load(path):
    t = collections.defaultdict(list)      # (clip, codec, who, threads) -> [fps]
    sizes, hashes, nokind, ci = {}, collections.defaultdict(set), set(), []
    for line in open(path, encoding='utf-8', errors='replace'):
        f = line.split()
        if line.startswith('TIME ') and len(f) >= 8:
            name = f[1]
            if '__' not in name: continue
            clip, codec = name.split('__', 1)
            codec = codec.rsplit('.', 1)[0]
            try: frames, wall = int(f[5]), float(f[6])
            except ValueError: continue
            if wall > 0: t[(clip, codec, f[2], f[3])].append(frames / wall)
        elif line.startswith('LIBHASH') and len(f) >= 5:
            hashes[f[1]].add(f[2])
        elif line.startswith('NOKIND'):
            nokind.add(line.strip())
        elif line.startswith(('PASS', 'FAIL')) or line.startswith('ci_test'):
            ci.append(line.rstrip())
        elif ',' in line and line.count(',') == 5 and not line.startswith('clip,'):
            p = line.strip().split(',')
            if len(p) == 6 and p[3].isdigit(): sizes[(p[0], p[2])] = (int(p[3]), p[5])
    return t, sizes, hashes, nokind, ci

def med(v): return statistics.median(v) if v else 0.0

for path in sys.argv[1:]:
    t, sizes, hashes, nokind, ci = load(path)
    clips = []
    for (clip, codec, who, th) in t:
        if clip not in clips: clips.append(clip)
    print('=' * 100)
    print(path)
    for th, thname in (('1', 'one thread'), ('0', 'all threads')):
        rows, wins, winsl = [], 0, 0
        print('\n### decode frames per second, %s (median of the rounds)' % thname)
        hdr = ['clip', 'v3 scalar', 'v3 NEON', 'NEON/scalar', 'x264 ultrafast', 'NEON/x264uf', 'x265', 'ffv1', 'v2']
        print('| ' + ' | '.join(hdr) + ' |')
        print('|' + '---|' * len(hdr))
        for c in clips:
            sc = med(t.get((c, 'dcxv_v3', 'lib0', th), []))
            ne = med(t.get((c, 'dcxv_v3', 'lib3', th), []))
            nl = med(t.get((c, 'dcxv_v3', 'lib4', th), []))
            x2 = med(t.get((c, 'x264_ultrafast', 'av', th), []))
            x5 = med(t.get((c, 'x265', 'av', th), []))
            fv = med(t.get((c, 'ffv1', 'av', th), []))
            v2 = med(t.get((c, 'dcxv_v2', 'lib', th), [])) or med(t.get((c, 'dcxv_v2', 'lib0', th), []))
            if not sc: continue
            if ne > x2 > 0: wins += 1
            if nl > x2 > 0: winsl += 1
            rows.append((c, sc, ne, nl, x2))
            print('| %s | %.1f | %.1f | %.2fx | %.1f | %.2fx | %.1f | %.1f | %.1f |'
                  % (short(c), sc, ne, ne / sc if sc else 0, x2, ne / x2 if x2 else 0, x5, fv, v2))
        if rows:
            r = [ne / sc for _, sc, ne, _, _ in rows]
            rx = [ne / x2 for _, _, ne, _, x2 in rows if x2]
            print('\nNEON / scalar: %.2f-%.2fx (median %.2f). NEON / x264 ultrafast: %.2f-%.2fx (median %.2f).'
                  % (min(r), max(r), statistics.median(r), min(rx), max(rx), statistics.median(rx)))
            print('dcxv v3 NEON faster than x264 ultrafast on **%d of %d** clips (lockstep: %d of %d).'
                  % (wins, len(rows), winsl, len(rows)))
    print('\n### neutral control (same algorithm, two independent statement groups reordered, code at other addresses)')
    print('| clip | NEON real | NEON control | control/real | scalar real | scalar control | control/real |')
    print('|---|---|---|---|---|---|---|')
    d3, d0 = [], []
    for c in clips:
        a = med(t.get((c, 'dcxv_v3', 'lib3', '1'), [])); b = med(t.get((c, 'dcxv_v3', 'ctl3', '1'), []))
        p = med(t.get((c, 'dcxv_v3', 'lib0', '1'), [])); q = med(t.get((c, 'dcxv_v3', 'ctl0', '1'), []))
        if not (a and b): continue
        d3.append(b / a)
        if p and q: d0.append(q / p)
        print('| %s | %.1f | %.1f | %+.1f %% | %.1f | %.1f | %+.1f %% |'
              % (short(c), a, b, 100 * (b / a - 1), p, q, 100 * (q / p - 1) if p and q else 0))
    if d3:
        print('\nControl against the real build: NEON %+.1f to %+.1f %% (median %+.1f %%), scalar %+.1f to %+.1f %% (median %+.1f %%).'
              % (100 * (min(d3) - 1), 100 * (max(d3) - 1), 100 * (statistics.median(d3) - 1),
                 100 * (min(d0) - 1) if d0 else 0, 100 * (max(d0) - 1) if d0 else 0,
                 100 * (statistics.median(d0) - 1) if d0 else 0))
    bad = {k: v for k, v in hashes.items() if len(v) > 1}
    print('\n### bit-exactness')
    print('files decoded by libdcx: %d; files where the decoder kinds disagreed: %d %s'
          % (len(hashes), len(bad), sorted(bad) if bad else ''))
    wrong = [k for k, v in sizes.items() if v[1] != 'yes']
    print('encoded files not bit-exact against the source: %d %s' % (len(wrong), wrong if wrong else ''))
    if nokind: print('kinds this build could not run: %s' % ', '.join(sorted({n.split()[-1] for n in nokind})))
    for line in ci:
        if line.startswith('ci_test') or line.startswith('FAIL'): print(line)
