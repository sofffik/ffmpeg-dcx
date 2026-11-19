"""Three changes to dcxv that cost no extra motion search and no extra side information.

1. RICHER INTER CONTEXT. dcxv's SPATIAL context uses five neighbours (L,T,TL,TR + LL,TT at a
   coarser quantiser, 666*25 contexts). Its INTER context uses only three (dL,dT,dTR, 666).
   Test: give the inter path the same second-order neighbours.
2. BLOCK SIZE. 16x16 today. Test 8x8 (finer motion, 4x the vectors) and 32x32.
3. OBMC. Each pixel is predicted by its own block's vector AND its neighbours' vectors, blended
   with a smooth window. No new vectors are coded; it removes block-edge discontinuities and
   averages independent reference noise, which is the same mechanism that made multi-reference
   averaging work.
"""
import sys
import numpy as np
from math import lgamma, log

try:
    from scipy.special import gammaln
except Exception:
    gammaln = np.vectorize(lgamma)

R = 8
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
    return np.where(fx == 0,
                    np.where(fy == 0, A, (A + C + 1) >> 1),
                    np.where(fy == 0, (A + B + 1) >> 1, (A + B + C + D + 2) >> 2)).astype(np.int32)


HP = [(0, 0), (0, 1), (0, -1), (1, 0), (-1, 0), (1, 1), (1, -1), (-1, 1), (-1, -1)]


def mc_halfpel(cur, refpad, Hc, Wc, BS):
    bh, bw = Hc // BS, Wc // BS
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
    return pred, 2 * fy + ay[kf], 2 * fx + ax[kf]


def obmc(refpad, Hc, Wc, hy, hx, BS):
    """blend the own-block prediction with the four neighbouring blocks' vectors, smooth window"""
    def shift(a, dy, dx):
        b = a.copy()
        if dx > 0:
            b[:, dx:] = a[:, :-dx]
        elif dx < 0:
            b[:, :dx] = a[:, -dx:]
        if dy > 0:
            b[dy:, :] = b[:-dy, :].copy()
        elif dy < 0:
            b[:dy, :] = b[-dy:, :].copy()
        return b
    i = np.arange(Wc) % BS
    j = np.arange(Hc) % BS
    ax = (i + 0.5) / BS
    ay = (j + 0.5) / BS
    wl = np.maximum(0.0, 0.5 - ax)[None, :] * np.ones((Hc, 1))
    wr = np.maximum(0.0, ax - 0.5)[None, :] * np.ones((Hc, 1))
    wu = np.maximum(0.0, 0.5 - ay)[:, None] * np.ones((1, Wc))
    wd = np.maximum(0.0, ay - 0.5)[:, None] * np.ones((1, Wc))
    P0 = sample_hp(refpad, Hc, Wc, hy, hx).astype(np.float64)
    PL = sample_hp(refpad, Hc, Wc, shift(hy, 0, BS), shift(hx, 0, BS)).astype(np.float64)
    PR = sample_hp(refpad, Hc, Wc, shift(hy, 0, -BS), shift(hx, 0, -BS)).astype(np.float64)
    PU = sample_hp(refpad, Hc, Wc, shift(hy, BS, 0), shift(hx, BS, 0)).astype(np.float64)
    PD = sample_hp(refpad, Hc, Wc, shift(hy, -BS, 0), shift(hx, -BS, 0)).astype(np.float64)
    w0 = 1.0 - wl - wr - wu - wd
    return np.rint(w0 * P0 + wl * PL + wr * PR + wu * PU + wd * PD).astype(np.int32)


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
    return np.where(d < 0, -1, 1) * ((a > 0).astype(np.int32) + (a > 1) + (a > 3) + (a > 7) + (a > 15))


def q5(d):
    a = np.abs(d)
    return np.where(d < 0, -1, 1) * ((a > 0).astype(np.int32) + (a > 4))


def cost_of(Y, P, rich=False):
    r = (Y - P)[2:, 2:-2]
    d = (Y - P).astype(np.int32)
    dL = d[2:, 1:-3]
    dT = d[1:-1, 2:-2]
    dTR = d[1:-1, 3:-1]
    a = (q11(dL) * 11 + q11(dT)) * 11 + q11(dTR)
    if rich:
        dLL = d[2:, 0:-4]
        dTT = d[0:-2, 2:-2]
        a = (a * 5 + q5(dLL)) * 5 + q5(dTT)
    sgn = np.where(a < 0, -1, 1).astype(np.int16)
    return preq(symbolise(r * sgn), np.abs(a).astype(np.int32))


def run(path, nframes, skip, label):
    W, H, Ys = read_y4m(path, nframes + skip, skip)
    Hc, Wc = (H // 32) * 32, (W // 32) * 32
    print('== ' + label + '  ' + str(W) + 'x' + str(H) + '  ' + str(len(Ys)) + ' frames')
    acc = {}
    nf = 0
    for t in range(1, len(Ys)):
        cur = Ys[t][:Hc, :Wc]
        pd = np.pad(Ys[t - 1], PAD, mode='edge').astype(np.int32)
        out = {}
        for BS in (8, 16, 32):
            p, hy, hx = mc_halfpel(cur, pd, Hc, Wc, BS)
            tag = '%2dx%-2d ' % (BS, BS)
            out[tag + 'plain          ctx3'] = cost_of(cur, p.astype(np.int16))
            out[tag + 'plain          ctx5'] = cost_of(cur, p.astype(np.int16), rich=True)
            o = np.clip(obmc(pd, Hc, Wc, hy, hx, BS), 0, 255)
            out[tag + 'OBMC           ctx3'] = cost_of(cur, o.astype(np.int16))
            out[tag + 'OBMC           ctx5'] = cost_of(cur, o.astype(np.int16), rich=True)
        for k, v in out.items():
            acc[k] = acc.get(k, 0.0) + v
        nf += 1
    base = acc['16x16 plain          ctx3'] / nf
    print('  %-28s %9s %9s' % ('variant', 'bits/px', 'vs dcxv'))
    for k in sorted(acc):
        b = acc[k] / nf
        print('  %-28s %9.4f %8.2f%%' % (k, b, (b - base) / base * 100.0))


if __name__ == '__main__':
    run(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4])
