"""Multi-reference noise averaging for dcxv, measured against half-pel MC.

dcxv predicts each block from ONE reference at half-pixel accuracy. Half-pel interpolation
already averages 2 or 4 reference pixels, so any multi-reference gain must be measured on top
of half-pel, not on top of integer MC.

Two ways to get the extra references:
  OWN    each reference frame gets its own motion search  -> best match, but N searches and N
         vector fields to code
  SCALED reference t-k is sampled at round(k * mv1), reusing the ONE vector found for t-1
         -> no extra search, no extra side info; works if motion is locally near-constant

Cost model: dcxv's own context (signed quantised neighbour temporal change, sign folded) with
an exact prequential (Dirichlet/KT) codelength, which charges for context dilution.
"""
import sys
import numpy as np
from math import lgamma, log

try:
    from scipy.special import gammaln
except Exception:
    gammaln = np.vectorize(lgamma)

R = 8
BS = 16
NREF = 4
PAD = 4 * R + 8
LN2 = log(2.0)
KSYM = 32
ESC = 31
ESCBITS = log(480.0) / LN2


def read_y4m(path, maxf, skip=0):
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
    k = 0
    while len(Ys) < maxf:
        line = f.readline()
        if not line.startswith(b'FRAME'):
            break
        buf = f.read(fsz)
        if len(buf) < fsz:
            break
        k += 1
        if k <= skip:
            continue
        Ys.append(np.frombuffer(buf, dtype=np.uint8)[:ysz].reshape(H, W).astype(np.int16))
    f.close()
    return W, H, Ys


def sample_hp(pad, Hc, Wc, hy, hx):
    """sample a padded reference at per-pixel HALF-pixel vectors (hy, hx), bilinear as dcxv_hs"""
    iy = hy >> 1
    ix = hx >> 1
    fy = (hy & 1).astype(np.int32)
    fx = (hx & 1).astype(np.int32)
    ys = np.arange(Hc)[:, None] + iy + PAD
    xs = np.arange(Wc)[None, :] + ix + PAD
    A = pad[ys, xs]
    B = pad[ys, xs + 1]
    C = pad[ys + 1, xs]
    D = pad[ys + 1, xs + 1]
    out = np.where(fx == 0,
                   np.where(fy == 0, A, (A + C + 1) >> 1),
                   np.where(fy == 0, (A + B + 1) >> 1, (A + B + C + D + 2) >> 2))
    return out.astype(np.int32)


HP = [(0, 0), (0, 1), (0, -1), (1, 0), (-1, 0), (1, 1), (1, -1), (-1, 1), (-1, -1)]


def mc_halfpel(cur, refpad, Hc, Wc, bh, bw):
    """integer full search +-R then half-pel refinement; returns prediction and half-pel MV field"""
    c = cur.astype(np.int32)
    n = 2 * R + 1
    sads = np.empty((n * n, bh, bw), dtype=np.int32)
    for dy in range(-R, R + 1):
        for dx in range(-R, R + 1):
            sh = refpad[PAD + dy:PAD + dy + Hc, PAD + dx:PAD + dx + Wc]
            sads[(dy + R) * n + (dx + R)] = np.abs(c - sh).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
    idx = sads.argmin(axis=0)
    mvy = (idx // n - R).astype(np.int32)
    mvx = (idx % n - R).astype(np.int32)
    fy = np.repeat(np.repeat(mvy, BS, axis=0), BS, axis=1)
    fx = np.repeat(np.repeat(mvx, BS, axis=0), BS, axis=1)
    st = np.stack([sample_hp(refpad, Hc, Wc, 2 * fy + a, 2 * fx + b) for a, b in HP], axis=0)
    s2 = np.abs(c[None] - st).reshape(len(HP), bh, BS, bw, BS).sum(axis=(2, 4))
    k = s2.argmin(axis=0)
    kf = np.repeat(np.repeat(k, BS, axis=0), BS, axis=1)
    pred = np.take_along_axis(st, kf[None], axis=0)[0]
    ay = np.array([a for a, b in HP], dtype=np.int32)
    ax = np.array([b for a, b in HP], dtype=np.int32)
    hy = 2 * fy + ay[kf]
    hx = 2 * fx + ax[kf]
    return pred, hy, hx


def symbolise(r):
    s = (np.clip(r, -15, 15) + 15).astype(np.int64)
    s[np.abs(r) > 15] = ESC
    return s


def preq(sym, ctx, alpha=0.5):
    ctx = ctx.astype(np.int64).ravel()
    sym = sym.astype(np.int64).ravel()
    ctx = ctx - ctx.min()
    nc = int(ctx.max()) + 1
    j = np.bincount(ctx * KSYM + sym, minlength=nc * KSYM).reshape(nc, KSYM).astype(np.float64)
    n = j.sum(axis=1)
    use = n > 0
    cost = float((gammaln(alpha * KSYM + n[use]) - gammaln(alpha * KSYM)).sum())
    cost -= float((gammaln(alpha + j[use]) - gammaln(alpha)).sum())
    return (cost / LN2 + float((sym == ESC).sum()) * ESCBITS) / sym.size


def q11(d):
    a = np.abs(d)
    l = (a > 0).astype(np.int32) + (a > 1) + (a > 3) + (a > 7) + (a > 15)
    return np.where(d < 0, -l, l)


def cost_of(Y, P):
    r = (Y - P)[1:, 1:-1]
    dL = Y[1:, :-2] - P[1:, :-2]
    dT = Y[:-1, 1:-1] - P[:-1, 1:-1]
    dTR = Y[:-1, 2:] - P[:-1, 2:]
    a = (q11(dL) * 11 + q11(dT)) * 11 + q11(dTR)
    sgn = np.where(a < 0, -1, 1).astype(np.int16)
    return preq(symbolise(r * sgn), np.abs(a).astype(np.int32)), float(np.abs(r).mean())


def run(path, nframes, skip, label):
    W, H, Ys = read_y4m(path, nframes + skip, skip)
    bh, bw = H // BS, W // BS
    Hc, Wc = bh * BS, bw * BS
    print('== ' + label + '  ' + str(W) + 'x' + str(H) + '  ' + str(len(Ys)) + ' frames, half-pel MC, +-' + str(R) + 'px')
    acc = {}
    nf = 0
    for t in range(NREF, len(Ys)):
        cur = Ys[t][:Hc, :Wc]
        pads = [np.pad(Ys[t - k], PAD, mode='edge').astype(np.int32) for k in range(1, NREF + 1)]
        own = []
        hy1 = hx1 = None
        for i, pd in enumerate(pads):
            p, hy, hx = mc_halfpel(cur, pd, Hc, Wc, bh, bw)
            own.append(p)
            if i == 0:
                hy1, hx1 = hy, hx
        scaled = [own[0]]
        for k in range(2, NREF + 1):
            sy = np.rint(hy1.astype(np.float32) * k).astype(np.int32)
            sx = np.rint(hx1.astype(np.float32) * k).astype(np.int32)
            scaled.append(sample_hp(pads[k - 1], Hc, Wc, sy, sx))
        preds = {}
        preds['1ref  half-pel  (dcxv today)'] = own[0]
        for k in (2, 3, 4):
            preds['%dref OWN search    avg' % k] = sum(own[:k]) // k if k == 3 else (sum(own[:k]) + (k // 2)) // k
            preds['%dref SCALED mv1    avg' % k] = sum(scaled[:k]) // k if k == 3 else (sum(scaled[:k]) + (k // 2)) // k
        for kname, P in preds.items():
            b, ma = cost_of(cur, np.clip(P, 0, 255).astype(np.int16))
            a = acc.setdefault(kname, [0.0, 0.0])
            a[0] += b
            a[1] += ma
        nf += 1
    base = acc['1ref  half-pel  (dcxv today)'][0] / nf
    print('  %-30s %9s %9s %10s' % ('predictor', 'bits/px', 'vs dcxv', 'mean|res|'))
    for kname in sorted(acc):
        b = acc[kname][0] / nf
        print('  %-30s %9.4f %8.2f%% %10.3f' % (kname, b, (b - base) / base * 100.0, acc[kname][1] / nf))
    return base


if __name__ == '__main__':
    run(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4])
