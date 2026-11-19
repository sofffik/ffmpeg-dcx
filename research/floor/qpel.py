"""Would better sub-pixel motion close dcxv's gap on Elephants Dream?

x264 loses its whole lead on the panning section of Elephants Dream when its sub-pixel motion is
switched off. dcxv has half-pixel motion with a plain average of 2 or 4 pixels. x264 has
quarter-pixel motion with a 6-tap filter for the half positions. This measures, with dcxv's own
context model and block size, what each step is worth:

  A  half-pel, plain average          (dcxv today)
  B  half-pel, 6-tap filter
  C  quarter-pel, 6-tap half + average quarter   (the H.264 scheme)
  D  quarter-pel, plain averages only

Cost = residual bits + motion-vector bits, prequential (adaptive-coder) codelength, luma.
"""
import sys
import os
import numpy as np
from math import lgamma, log

try:
    from scipy.special import gammaln
except Exception:
    gammaln = np.vectorize(lgamma)

R = 8
BS = 16
M = R + 6
LN2 = log(2.0)
KSYM = 32
ESC = 31
ESCBITS = log(480.0) / LN2
MVCLIP = 79
MVK = 2 * MVCLIP + 2


def read_y4m(path, maxf):
    f = open(path, 'rb')
    hdr = f.readline().decode('ascii').split()
    W = H = 0
    C = '420'
    for p in hdr[1:]:
        if p[0] == 'W':
            W = int(p[1:])
        elif p[0] == 'H':
            H = int(p[1:])
        elif p[0] == 'C':
            C = p[1:]
    cw, ch = (W // 2, H // 2) if C.startswith('420') else ((W // 2, H) if C.startswith('422') else (W, H))
    ysz = W * H
    fsz = ysz + 2 * cw * ch
    Ys = []
    while len(Ys) < maxf:
        line = f.readline()
        if not line.startswith(b'FRAME'):
            break
        buf = f.read(fsz)
        if len(buf) < fsz:
            break
        Ys.append(np.frombuffer(buf, dtype=np.uint8)[:ysz].reshape(H, W).astype(np.int32))
    f.close()
    return W, H, Ys


def preq_generic(sym, ctx, K, alpha=0.5, escmask=None, escbits=0.0):
    ctx = ctx.astype(np.int64).ravel()
    sym = sym.astype(np.int64).ravel()
    ctx = ctx - ctx.min()
    nc = int(ctx.max()) + 1
    j = np.bincount(ctx * K + sym, minlength=nc * K).reshape(nc, K).astype(np.float64)
    n = j.sum(axis=1)
    use = n > 0
    cost = float((gammaln(alpha * K + n[use]) - gammaln(alpha * K)).sum())
    cost -= float((gammaln(alpha + j[use]) - gammaln(alpha)).sum())
    extra = 0.0 if escmask is None else float(escmask.sum()) * escbits
    return cost / LN2 + extra


def q11(x):
    a = np.abs(x)
    return np.where(x < 0, -1, 1) * ((a > 0).astype(np.int32) + (a > 1) + (a > 3) + (a > 7) + (a > 15))


def res_bits(Y, P):
    d = Y - P
    r = d[1:, 1:-1]
    a = (q11(d[1:, :-2]) * 11 + q11(d[:-1, 1:-1])) * 11 + q11(d[:-1, 2:])
    rr = r * np.where(a < 0, -1, 1)
    s = (np.clip(rr, -15, 15) + 15).astype(np.int64)
    esc = np.abs(rr) > 15
    s[esc] = ESC
    return preq_generic(s, np.abs(a), KSYM, escmask=esc, escbits=ESCBITS)


def mv_bits(mvy, mvx):
    tot = 0.0
    for Mv in (mvy, mvx):
        L = np.zeros_like(Mv)
        L[:, 1:] = Mv[:, :-1]
        U = np.zeros_like(Mv)
        U[1:] = Mv[:-1]
        UR = np.zeros_like(Mv)
        UR[1:, :-1] = Mv[:-1, 1:]
        pred = np.median(np.stack([L, U, UR]), axis=0).astype(np.int32)
        dd = (Mv - pred).ravel()
        s = (np.clip(dd, -MVCLIP, MVCLIP) + MVCLIP).astype(np.int64)
        esc = np.abs(dd) > MVCLIP
        s[esc] = MVK - 1
        tot += preq_generic(s, np.zeros_like(s), MVK, escmask=esc, escbits=9.0)
    return tot


def up2(ref, sixtap):
    """half-pixel grid of the edge-padded reference: returns (2*(H+2M), 2*(W+2M))"""
    A = np.pad(ref, M + 3, mode='edge').astype(np.int32)
    G = A[3:-3, 3:-3]
    if sixtap:
        b1 = A[:, 1:-5] - 5 * A[:, 2:-4] + 20 * A[:, 3:-3] + 20 * A[:, 4:-2] - 5 * A[:, 5:-1] + A[:, 6:]
        b = np.clip((b1[3:-3] + 16) >> 5, 0, 255)
        C = A[:, 3:-3]
        h1 = C[1:-5] - 5 * C[2:-4] + 20 * C[3:-3] + 20 * C[4:-2] - 5 * C[5:-1] + C[6:]
        h = np.clip((h1 + 16) >> 5, 0, 255)
        j1 = b1[1:-5] - 5 * b1[2:-4] + 20 * b1[3:-3] + 20 * b1[4:-2] - 5 * b1[5:-1] + b1[6:]
        j = np.clip((j1 + 512) >> 10, 0, 255)
    else:
        Hr = A[3:-3, 4:-2]
        Gd = A[4:-2, 3:-3]
        Hd = A[4:-2, 4:-2]
        b = (G + Hr + 1) >> 1
        h = (G + Gd + 1) >> 1
        j = (G + Hr + Gd + Hd + 2) >> 2
    hh, ww = G.shape
    G2 = np.empty((2 * hh, 2 * ww), dtype=np.int32)
    G2[0::2, 0::2] = G
    G2[0::2, 1::2] = b
    G2[1::2, 0::2] = h
    G2[1::2, 1::2] = j
    return G2


def up4(G2):
    """quarter-pixel grid: quarter positions are the average of the two nearest half-grid samples"""
    hh, ww = G2.shape
    R1 = np.concatenate([G2[:, 1:], G2[:, -1:]], axis=1)
    D1 = np.concatenate([G2[1:], G2[-1:]], axis=0)
    G4 = np.empty((2 * hh, 2 * ww), dtype=np.int16)
    G4[0::2, 0::2] = G2
    G4[0::2, 1::2] = (G2 + R1 + 1) >> 1
    G4[1::2, 0::2] = (G2 + D1 + 1) >> 1
    G4[1::2, 1::2] = (R1 + D1 + 1) >> 1
    return G4


def gather(G4, Hc, Wc, qy, qx):
    ys = 4 * (np.arange(Hc)[:, None] + M) + qy
    xs = 4 * (np.arange(Wc)[None, :] + M) + qx
    return G4[ys, xs].astype(np.int32)


def full(a):
    return np.repeat(np.repeat(a, BS, axis=0), BS, axis=1)


def int_search(cur, ref, Hc, Wc):
    bh, bw = Hc // BS, Wc // BS
    pad = np.pad(ref, R, mode='edge')
    n = 2 * R + 1
    sads = np.empty((n * n, bh, bw), dtype=np.int32)
    for dy in range(-R, R + 1):
        for dx in range(-R, R + 1):
            sh = pad[R + dy:R + dy + Hc, R + dx:R + dx + Wc]
            sads[(dy + R) * n + (dx + R)] = np.abs(cur - sh).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
    idx = sads.argmin(axis=0)
    return (idx // n - R).astype(np.int32), (idx % n - R).astype(np.int32)


def refine(cur, G4, Hc, Wc, qy, qx, step):
    """try the 8 neighbours at +-step quarter units around each block's vector, keep the best"""
    bh, bw = Hc // BS, Wc // BS
    best = None
    by, bx = qy.copy(), qx.copy()
    for oy in (-step, 0, step):
        for ox in (-step, 0, step):
            P = gather(G4, Hc, Wc, full(qy + oy), full(qx + ox))
            s = np.abs(cur - P).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
            if best is None:
                best = s
                by, bx = qy + oy, qx + ox
            else:
                imp = s < best
                best = np.where(imp, s, best)
                by = np.where(imp, qy + oy, by)
                bx = np.where(imp, qx + ox, bx)
    return by, bx


VARIANTS = [('A half-pel, plain average (dcxv today)', False, False),
            ('B half-pel, 6-tap filter', True, False),
            ('C quarter-pel, 6-tap (H.264 scheme)', True, True),
            ('D quarter-pel, plain averages', False, True)]


def run_clip(path, nframes, label):
    W, H, Ys = read_y4m(path, nframes)
    Hc, Wc = (H // BS) * BS, (W // BS) * BS
    npx = float((Hc - 1) * (Wc - 2))
    acc = {v[0]: 0.0 for v in VARIANTS}
    nf = 0
    for t in range(1, len(Ys)):
        cur = Ys[t][:Hc, :Wc]
        ref = Ys[t - 1]
        my, mx = int_search(cur, ref, Hc, Wc)
        grids = {False: up4(up2(ref, False)), True: up4(up2(ref, True))}
        for name, six, quarter in VARIANTS:
            G4 = grids[six]
            qy, qx = refine(cur, G4, Hc, Wc, 4 * my, 4 * mx, 2)
            if quarter:
                qy, qx = refine(cur, G4, Hc, Wc, qy, qx, 1)
            P = gather(G4, Hc, Wc, full(qy), full(qx))
            acc[name] += (res_bits(cur, P) + mv_bits(qy, qx)) / npx
        nf += 1
    base = acc[VARIANTS[0][0]] / nf
    print('== %-26s %dx%d  %d frames' % (label, W, H, len(Ys)))
    for name, _, _ in VARIANTS:
        b = acc[name] / nf
        print('   %-42s %7.4f b/px  %+6.2f%%' % (name, b, (b - base) / base * 100.0))
    sys.stdout.flush()
    return {name: acc[name] / nf for name, _, _ in VARIANTS}


if __name__ == '__main__':
    nfr = int(sys.argv[1])
    tot = {v[0]: 0.0 for v in VARIANTS}
    for p in sys.argv[2:]:
        o = run_clip(p, nfr, os.path.basename(p)[:-4])
        for k in o:
            tot[k] += o[k]
