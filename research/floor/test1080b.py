"""3-reference averaging and OBMC, retested at 1080p on the Xiph clips from the headline benchmark.

The 360p run said OBMC is small but free and 3-reference averaging is worth 1-3 % held-out, with the
caveat that those clips sit at ~0.95 bits/px where the vector field is an unusually large share of the
file. Vector cost per pixel does not change with resolution at a fixed block size, so at 1080p rates
both should look better. This checks that.

Everything is charged: residual bits AND motion-vector bits, prequential (Dirichlet/KT) so that a
variant cannot win by overfitting the sample.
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
PAD = 3 * R + 6
LN2 = log(2.0)
KSYM = 32
ESC = 31
ESCBITS = log(480.0) / LN2
MVK = 80
MVESC = 79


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
        Ys.append(np.frombuffer(buf, dtype=np.uint8)[:ysz].reshape(H, W).astype(np.int16))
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
    d = (Y.astype(np.int32) - P.astype(np.int32))
    r = d[1:, 1:-1]
    a = (q11(d[1:, :-2]) * 11 + q11(d[:-1, 1:-1])) * 11 + q11(d[:-1, 2:])
    sgn = np.where(a < 0, -1, 1)
    rr = r * sgn
    s = (np.clip(rr, -15, 15) + 15).astype(np.int64)
    esc = np.abs(rr) > 15
    s[esc] = ESC
    return preq_generic(s, np.abs(a).astype(np.int32), KSYM, escmask=esc, escbits=ESCBITS)


def mv_bits(mvy, mvx):
    tot = 0.0
    for M in (mvy, mvx):
        L = np.zeros_like(M)
        L[:, 1:] = M[:, :-1]
        U = np.zeros_like(M)
        U[1:] = M[:-1]
        UR = np.zeros_like(M)
        UR[1:, :-1] = M[:-1, 1:]
        pred = np.median(np.stack([L, U, UR]), axis=0).astype(np.int32)
        dd = (M - pred).ravel()
        s = (np.clip(dd, -39, 39) + 39).astype(np.int64)
        esc = np.abs(dd) > 39
        s[esc] = MVESC
        tot += preq_generic(s, np.zeros_like(s), MVK, escmask=esc, escbits=8.0)
    return tot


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


def mc_halfpel(cur, refpad, Hc, Wc, RR=R):
    bh, bw = Hc // BS, Wc // BS
    c = cur.astype(np.int32)
    n = 2 * RR + 1
    sads = np.empty((n * n, bh, bw), dtype=np.int32)
    for dy in range(-RR, RR + 1):
        for dx in range(-RR, RR + 1):
            sh = refpad[PAD + dy:PAD + dy + Hc, PAD + dx:PAD + dx + Wc]
            sads[(dy + RR) * n + (dx + RR)] = np.abs(c - sh).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
    idx = sads.argmin(axis=0)
    mvy = (idx // n - RR).astype(np.int32)
    mvx = (idx % n - RR).astype(np.int32)
    fy = np.repeat(np.repeat(mvy, BS, axis=0), BS, axis=1)
    fx = np.repeat(np.repeat(mvx, BS, axis=0), BS, axis=1)
    st = np.stack([sample_hp(refpad, Hc, Wc, 2 * fy + a, 2 * fx + b) for a, b in HP], axis=0)
    s2 = np.abs(c[None] - st).reshape(len(HP), bh, BS, bw, BS).sum(axis=(2, 4))
    k = s2.argmin(axis=0)
    kf = np.repeat(np.repeat(k, BS, axis=0), BS, axis=1)
    pred = np.take_along_axis(st, kf[None], axis=0)[0]
    ay = np.array([a for a, b in HP], dtype=np.int32)
    ax = np.array([b for a, b in HP], dtype=np.int32)
    return pred, 2 * fy + ay[kf], 2 * fx + ax[kf], 2 * mvy + ay[k], 2 * mvx + ax[k]


def obmc(refpad, Hc, Wc, hy, hx):
    def shift(a, dy, dx):
        b = a.copy()
        if dx > 0:
            b[:, dx:] = a[:, :-dx]
        elif dx < 0:
            b[:, :dx] = a[:, -dx:]
        c = b.copy()
        if dy > 0:
            c[dy:, :] = b[:-dy, :]
        elif dy < 0:
            c[:dy, :] = b[-dy:, :]
        return c
    ax = ((np.arange(Wc) % BS) + 0.5) / BS
    ay = ((np.arange(Hc) % BS) + 0.5) / BS
    wl = np.tile(np.maximum(0.0, 0.5 - ax), (Hc, 1))
    wr = np.tile(np.maximum(0.0, ax - 0.5), (Hc, 1))
    wu = np.tile(np.maximum(0.0, 0.5 - ay)[:, None], (1, Wc))
    wd = np.tile(np.maximum(0.0, ay - 0.5)[:, None], (1, Wc))
    P0 = sample_hp(refpad, Hc, Wc, hy, hx).astype(np.float64)
    PL = sample_hp(refpad, Hc, Wc, shift(hy, 0, BS), shift(hx, 0, BS)).astype(np.float64)
    PR = sample_hp(refpad, Hc, Wc, shift(hy, 0, -BS), shift(hx, 0, -BS)).astype(np.float64)
    PU = sample_hp(refpad, Hc, Wc, shift(hy, BS, 0), shift(hx, BS, 0)).astype(np.float64)
    PD = sample_hp(refpad, Hc, Wc, shift(hy, -BS, 0), shift(hx, -BS, 0)).astype(np.float64)
    return np.rint((1 - wl - wr - wu - wd) * P0 + wl * PL + wr * PR + wu * PU + wd * PD).astype(np.int32)


VARIANTS = ['1ref plain (dcxv today)', '1ref + OBMC', '3ref average', '3ref average + OBMC',
            'per-block 1ref vs 3ref', 'per-block + OBMC']
MODEBIT = 1.0 / (BS * BS)   # one coded mode bit per 16x16 block


def pick_per_block(cur, Pa, Pb, Hc, Wc):
    """choose, per block, whichever of two predictions costs less (dcxv picks modes by SAD)"""
    bh, bw = Hc // BS, Wc // BS
    sa = np.abs(cur.astype(np.int32) - Pa).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
    sb = np.abs(cur.astype(np.int32) - Pb).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
    m = np.repeat(np.repeat((sb < sa), BS, axis=0), BS, axis=1)
    return np.where(m, Pb, Pa)


def run_clip(path, nframes, label):
    W, H, Ys = read_y4m(path, nframes)
    Hc, Wc = (H // BS) * BS, (W // BS) * BS
    npx = float((Hc - 1) * (Wc - 2))
    acc = {v: [0.0, 0.0] for v in VARIANTS}
    nf = 0
    for t in range(3, len(Ys)):
        cur = Ys[t][:Hc, :Wc]
        preds = []
        obs = []
        mvtot = 0.0
        for k in (1, 2, 3):
            pd = np.pad(Ys[t - k], PAD, mode='edge').astype(np.int32)
            p, hy, hx, by, bx = mc_halfpel(cur, pd, Hc, Wc, R * k)
            preds.append(p)
            obs.append(obmc(pd, Hc, Wc, hy, hx))
            mvtot += mv_bits(by, bx)
            if k == 1:
                mv1 = mvtot
        def put(name, P, mvb):
            acc[name][0] += res_bits(cur, np.clip(P, 0, 255).astype(np.int16))
            acc[name][1] += mvb
        put('1ref plain (dcxv today)', preds[0], mv1)
        put('1ref + OBMC', obs[0], mv1)
        put('3ref average', (preds[0] + preds[1] + preds[2] + 1) // 3, mvtot)
        put('3ref average + OBMC', (obs[0] + obs[1] + obs[2] + 1) // 3, mvtot)
        a3 = (preds[0] + preds[1] + preds[2] + 1) // 3
        o3 = (obs[0] + obs[1] + obs[2] + 1) // 3
        put('per-block 1ref vs 3ref', pick_per_block(cur, preds[0], a3, Hc, Wc), mvtot + MODEBIT * npx)
        put('per-block + OBMC', pick_per_block(cur, obs[0], o3, Hc, Wc), mvtot + MODEBIT * npx)
        nf += 1
    out = {}
    for v in VARIANTS:
        out[v] = (acc[v][0] / nf / npx, acc[v][1] / nf / npx)
    print('== %-26s %dx%d  %d frames' % (label, W, H, len(Ys)))
    base = out[VARIANTS[0]][0] + out[VARIANTS[0]][1]
    for v in VARIANTS:
        tb = out[v][0] + out[v][1]
        print('   %-24s res %7.4f  mv %6.4f  TOTAL %7.4f  %+7.2f%%'
              % (v, out[v][0], out[v][1], tb, (tb - base) / base * 100.0))
    return out


if __name__ == '__main__':
    d = sys.argv[1]
    nfr = int(sys.argv[2])
    tot = {v: [0.0, 0.0] for v in VARIANTS}
    for fn in sorted(os.listdir(d)):
        if not fn.endswith('.y4m'):
            continue
        o = run_clip(os.path.join(d, fn), nfr, fn[:-4])
        for v in VARIANTS:
            tot[v][0] += o[v][0]
            tot[v][1] += o[v][1]
    print('')
    print('== ALL CLIPS (mean bits/pixel)')
    base = tot[VARIANTS[0]][0] + tot[VARIANTS[0]][1]
    for v in VARIANTS:
        tb = tot[v][0] + tot[v][1]
        print('   %-24s TOTAL %7.4f   %+7.2f%%' % (v, tb / 6.0, (tb - base) / base * 100.0))
