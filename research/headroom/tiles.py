"""GPU-decoder feasibility: what does splitting a frame into many INDEPENDENT tiles cost in size, and do
starting tables ("keep context") make it affordable?

Each tile is cut out of the clip and coded as its own little video (1 slice) with the dcxv-today harness
(i8_base.exe / i10_base.exe, which also round-trips every tile bit-exact). That is an exact emulation of fully
independent tiles (no statistics, no prediction and no motion across tile borders -- slightly pessimistic,
dcxv slices may reference the whole previous frame). With LOAD the tile starts from the starting table (KN=4).
Baselines: whole frame with 1 slice and with 8 slices (today's default).
Args: frames.
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

NF = int(sys.argv[1])
SP = '..'
CLIPS = [('pedestrian', SP + '/derf/pedestrian_area_1080p25.y4m'), ('ed1000', SP + '/ed/ed_f1000.y4m'),
         ('Boat10', SP + '/long/Boat_1920x1080_5994_10bit_420.y4m'),
         ('Toddler10', SP + '/long/ToddlerFountain_1920x1080_2997fps_10bit_420.y4m')]
GRIDS = [(4, 4), (8, 9), (12, 18)]            # columns x rows -> 16, 72, 216 tiles; all tile sizes even
os.makedirs('tiles', exist_ok=True)


def run(exe, path, slices, table):
    env = dict(os.environ)
    env.pop('LOAD', None)
    if table:
        env['LOAD'] = table
        env['KN'] = '4'
    out = subprocess.run([exe, path, str(NF), str(slices), '250', '0'], capture_output=True, text=True, env=env).stdout
    part = out.split(': ')[1]
    return int(part.split(' bytes')[0]), int(part.split(', ')[1].split(' ')[0])


print('%-10s %12s | %10s | %-22s | %-22s | %-22s' % ('clip', '1 slice', '8 slices', '16 tiles: cold / warm', '72 tiles: cold / warm', '216 tiles: cold / warm'))
for name, path in CLIPS:
    f = open(path, 'rb')
    hdr = f.readline().decode().split()
    W = int([h for h in hdr if h[0] == 'W'][0][1:])
    H = int([h for h in hdr if h[0] == 'H'][0][1:])
    ten = any('p10' in h for h in hdr)
    dt = '<u2' if ten else np.uint8
    bps = 2 if ten else 1
    fr = []
    for i in range(NF):
        f.readline()
        a = np.frombuffer(f.read(W * H * 3 // 2 * bps), dtype=dt)
        fr.append((a[:W * H].reshape(H, W), a[W * H:W * H * 5 // 4].reshape(H // 2, W // 2), a[W * H * 5 // 4:].reshape(H // 2, W // 2)))
    f.close()
    exe = './i10_base.exe' if ten else './i8_base.exe'
    table = 'tab10_base.bin' if ten else 'tab8_base.bin'
    one, bad = run(exe, path, 1, None)
    eight, b2 = run(exe, path, 8, None)
    bad += b2
    cells = []
    for gx, gy in GRIDS:
        tw, th = W // gx, H // gy
        paths = []
        for ty in range(gy):
            for tx in range(gx):
                p = 'tiles/%s_%d_%d_%d.y4m' % (name, gx * gy, ty, tx)
                with open(p, 'wb') as o:
                    o.write(('YUV4MPEG2 W%d H%d F25:1 Ip A1:1 %s' % (tw, th, 'C420p10 XYSCSS=420P10' if ten else 'C420')).encode() + b'\n')
                    for Y, U, V in fr:
                        o.write(b'FRAME\n')
                        o.write(np.ascontiguousarray(Y[ty * th:(ty + 1) * th, tx * tw:(tx + 1) * tw]).tobytes())
                        o.write(np.ascontiguousarray(U[ty * th // 2:(ty + 1) * th // 2, tx * tw // 2:(tx + 1) * tw // 2]).tobytes())
                        o.write(np.ascontiguousarray(V[ty * th // 2:(ty + 1) * th // 2, tx * tw // 2:(tx + 1) * tw // 2]).tobytes())
                paths.append(p)
        res = []
        for tb in (None, table):
            with ThreadPoolExecutor(8) as ex:
                r = list(ex.map(lambda p: run(exe, p, 1, tb), paths))
            res.append(sum(x[0] for x in r))
            bad += sum(x[1] for x in r)
        for p in paths:
            os.remove(p)
        cells.append('%+6.2f%% / %+6.2f%%' % ((res[0] - one) / one * 100, (res[1] - one) / one * 100))
    print('%-10s %12d | %+9.2f%% | %-22s | %-22s | %-22s %s' % (name, one, (eight - one) / one * 100, cells[0], cells[1], cells[2],
                                                               'ok' if bad == 0 else 'NOT BIT-EXACT'), flush=True)
print('(all percentages: size versus the whole frame coded as 1 slice; cold = tiles start from scratch, warm = from the starting table)')
