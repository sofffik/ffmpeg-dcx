"""Charts of the README, light and dark, and the tables behind them, from the raw outputs in research/fair-2026-12-23/raw.
Run: python docs/make_charts.py     Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)"""
import collections, os, re, statistics
H = os.path.dirname(os.path.abspath(__file__)); RAW = os.path.join(H, '..', 'research', 'fair-2026-12-23', 'raw')
FONT = "-apple-system,BlinkMacSystemFont,'Segoe UI','Noto Sans',Helvetica,Arial,sans-serif"
C = {'light': dict(t='#1f2328', m='#59636e', track='#eff2f5', own='#0969da', other='#afb8c1', bg='#ffffff', edge='#d1d9e0'),
     'dark': dict(t='#f0f6fc', m='#9198a1', track='#21262d', own='#4493f8', other='#656c76', bg='#0d1117', edge='#3d444d')}
def chart(name, title, sub, panels, alt):
    """panels: [(heading, max, format, [(label, value, own)])]; the bars grow once when the reader allows motion"""
    h = 76 + sum(38 + 30 * len(p[3]) for p in panels)
    for mode, c in C.items():
        o = ['<svg xmlns="http://www.w3.org/2000/svg" width="880" height="%d" viewBox="0 0 880 %d" font-family="%s" role="img" aria-label="%s">' % (h, h, FONT, alt),
             '<style>@media (prefers-reduced-motion:no-preference){.b{transform-box:fill-box;transform-origin:left;animation:g 8s infinite}@keyframes g{0%,4%{transform:scaleX(1)}6%{transform:scaleX(.02)}22%,100%{transform:scaleX(1)}}}</style>',
             '<rect x=".5" y=".5" width="879" height="%d" rx="10" fill="%s" stroke="%s"/>' % (h - 1, c['bg'], c['edge'])]
        T = lambda x, y, s, z, f, w=400, a='start': o.append('<text x="%s" y="%s" font-size="%s" font-weight="%s" text-anchor="%s" fill="%s">%s</text>' % (x, y, z, w, a, f, s))
        T(24, 34, title, 17, c['t'], 600); T(24, 56, sub, 13, c['m']); y = 88
        for head, mx, fmt, rows in panels:
            T(24, y, head, 13, c['m'], 600); y += 24
            for lab, v, own in rows:
                T(24, y + 5, lab, 14, c['t'], 600 if own else 400); o.append('<rect x="250" y="%s" width="480" height="12" rx="6" fill="%s"/>' % (y - 6, c['track']))
                o.append('<rect class="b" x="250" y="%s" width="%.1f" height="12" rx="6" fill="%s"/>' % (y - 6, max(480 * v / mx, 6), c['own'] if own else c['other']))
                T(856, y + 5, fmt % v if v else 'smallest', 14, c['t'], 600 if own else 400, 'end'); y += 30
            y += 14
        o.append('</svg>')
        with open(os.path.join(H, '%s-%s.svg' % (name, mode)), 'w', encoding='utf-8', newline='\n') as f: f.write('\n'.join(o) + '\n')
rows, dec = [], collections.defaultdict(list)
for part in ('video8', 'video10'):
    t = open(os.path.join(RAW, part + '.txt'), encoding='utf-8', errors='replace').read()
    for l in t[t.index('== raw'):].split('\n'):
        f, w = l.strip().split(','), l.split()
        if len(f) == 9 and f[1] in ('8', '10'): rows.append(dict(clip=f[0].split('_')[0], bits=f[1], codec=f[2], bytes=int(f[3]), cpu=float(f[6]), wall=float(f[5]), frames=int(f[7]), ok=f[8]))
        if w and w[0] == 'TIME':
            c, k = w[1].split('__'); dec[c.split('_')[0], k.rsplit('.', 1)[0], w[2], w[3]].append(int(w[5]) / float(w[6]))
assert len(rows) == 126 and all(r['ok'] == 'yes' for r in rows)
R = {(r['clip'], r['codec']): r for r in rows}; clips = {b: list(dict.fromkeys(r['clip'] for r in rows if r['bits'] == b)) for b in ('8', '10')}; every = clips['8'] + clips['10']
size = lambda k, cl: 100 * (sum(R[c, k]['bytes'] for c in cl) / sum(R[c, 'dcxv_v3']['bytes'] for c in cl) - 1)
speed = lambda k, cl, th: sum(R[c, k]['frames'] for c in cl) / sum(R[c, k]['frames'] / statistics.median(dec[c, k, 'lib' if k.startswith('dcxv') else 'av', th]) for c in cl)
wins = lambda k: sum(R[c, k]['bytes'] > R[c, 'dcxv_v3']['bytes'] for c in every)
N = collections.OrderedDict(dcxv_v3='dcxv', ffv1_g250_4='FFV1, long GOP, 4 slices', x264_veryslow='x264, veryslow', x265_veryslow='x265, veryslow', x265_medium='x265, medium', x264_ultrafast='x264, ultrafast')
S = {k: size(k, every) for k in N}; V = {k: speed(k, clips['10'], '1') for k in N}
chart('video', 'dcxv: lossless 1080p video', '14 clips, 60 frames each, 8- and 10-bit; every file decoded and compared with its source',
      [('File size above dcxv, lower is better', 30, '+%.1f %%', [(n, 0 if k == 'dcxv_v3' else S[k], k == 'dcxv_v3') for k, n in N.items()]),
       ('Decoding on one thread, frames per second, 9 clips in 10-bit, Intel Xeon 6975P', 60, '%.0f', [(n, V[k], k == 'dcxv_v3') for k, n in N.items() if k != 'x265_medium'])],
      'File size above dcxv on 14 clips: ' + ', '.join('%s +%.1f %%' % (N[k], S[k]) for k in N if k != 'dcxv_v3') + '. Decoding frames per second on one thread: ' + ', '.join('%s %.0f' % (N[k], V[k]) for k in N if k != 'x265_medium') + '.')
t = open(os.path.join(RAW, 'depth.txt'), encoding='utf-8', errors='replace').read()
Z = {m[0]: float(m[1]) for m in re.findall(r'^(\w+)\s+[\d.]+ MB\s+[\d.]+ % of raw\s+against dcx\s+\+([\d.]+) %', t, re.M)}
P = (('dcx', 'dcx'), ('jpegxl_e9', 'JPEG XL, effort 9'), ('fpzip', 'fpzip'), ('pcodec_l12', 'pcodec, level 12'), ('tiff_float_zstd19', 'TIFF float, zstd 19'), ('openexr_piz', 'OpenEXR, PIZ'), ('openexr_zip', 'OpenEXR, ZIP'))
chart('depth', 'dcx: lossless 32-bit float depth maps', '230 depth maps from 23 scenes of MPI Sintel, 1024 x 436; every file decoded and compared bit for bit',
      [('File size above dcx, lower is better', 200, '+%.0f %%', [(n, 0 if k == 'dcx' else Z[k], k == 'dcx') for k, n in P])], 'File size above dcx: ' + ', '.join('%s +%.0f %%' % (n, Z[k]) for k, n in P[1:]) + '.')
if __name__ == '__main__':
    for lab, cl in (('8-bit', clips['8']), ('10-bit', clips['10']), ('all', every)):
        print('\n%s, %d clips, dcxv %.1f MB' % (lab, len(cl), sum(R[c, 'dcxv_v3']['bytes'] for c in cl) / 1e6))
        for k in dict.fromkeys(r['codec'] for r in rows): print('%-15s size %+6.2f %%  bigger than dcxv on %2d of 14  encode CPU %6.2fx  encode %5.1f fps  decode %5.1f / %5.1f fps' % (k, size(k, cl), wins(k), sum(R[c, k]['cpu'] for c in cl) / sum(R[c, 'dcxv_v3']['cpu'] for c in cl), sum(R[c, k]['frames'] for c in cl) / sum(R[c, k]['wall'] for c in cl), speed(k, cl, '1'), speed(k, cl, '0')))
