"""Honest total: residual bits PLUS motion-vector bits, for every dcxv variant worth shipping.

The earlier runs only counted residual bits. 8x8 blocks carry 4x as many vectors as 16x16, and
N-reference prediction carries N vector fields, so the side information has to be in the total or
the comparison is rigged in favour of the expensive variants.

Vector cost is charged the way dcxv charges it: the vector minus the median of the left, upper and
upper-right blocks' vectors, coded with an adaptive model (prequential/Dirichlet, so no free lunch).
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


KSYM = 32
ESC = 31


def res_bits(Y, P):
    r = (Y - P)[1:, 1:-1]
    d = (Y - P).astype(np.int32)
    dL = d[1:, :-2]
    dT = d[:-1, 1:-1]
    dTR = d[:-1, 2:]

    def q11(x):
        a = np.abs(x)
        return np.where(x < 0, -1, 1) * ((a > 0).astype(np.int32) + (a > 1) + (a > 3) + (a > 7) + (a > 15))
    a = (q11(dL) * 11 + q11(dT)) * 11 + q11(dTR)
    sgn = np.where(a < 0, -1, 1).astype(np.int16)
    rr = r * sgn
    s = (np.clip(rr, -15, 15) + 15).astype(np.int64)
    esc = np.abs(rr) > 15
    s[esc] = ESC
    return preq_generic(s, np.abs(a).astype(np.int32), KSYM, escmask=esc, escbits=ESCBITS)


MVK = 80
MVESC = 79


def mv_bits(mvy, mvx):
    """cost of coding one half-pel vector field, predicted from the neighbour median (as dcxv does)"""
    tot = 0.0
    for M in (mvy, mvx):
        bh, bw = M.shape
        L = np.zeros_like(M)
        L[:, 1:] = M[:, :-1]
        U = np.zeros_like(M)
        U[1:] = M[:-1]
        UR = np.zeros_like(M)
        UR[1:, :-1] = M[:-1, 1:]
        pred = np.median(np.stack([L, U, UR]), axis=0).astype(np.int32)
        d = (M - pred).ravel()
        s = (np.clip(d, -39, 39) + 39).astype(np.int64)
        esc = np.abs(d) > 39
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
    by = 2 * mvy + ay[k]
    bx = 2 * mvx + ax[k]
    return pred, 2 * fy + ay[kf], 2 * fx + ax[kf], by, bx


def obmc(refpad, Hc, Wc, hy, hx, BS):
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


def run(path, nframes, skip, label):
    W, H, Ys = read_y4m(path, nframes + skip, skip)
    Hc, Wc = (H // 32) * 32, (W // 32) * 32
    npx = float((Hc - 1) * (Wc - 2))
    print('== ' + label + '  ' + str(W) + 'x' + str(H) + '  ' + str(len(Ys)) + ' frames   (residual + vector bits)')
    acc = {}
    nf = 0
    for t in range(4, len(Ys)):
        cur = Ys[t][:Hc, :Wc]
        pads = [np.pad(Ys[t - k], PAD, mode='edge').astype(np.int32) for k in (1, 2, 3, 4)]
        res = {}
        # block-size / OBMC sweep, 1 reference
        for BS in (8, 16, 32):
            p, hy, hx, by, bx = mc_halfpel(cur, pads[0], Hc, Wc, BS)
            mvb = mv_bits(by, bx)
            res['1ref %2dx%-2d plain' % (BS, BS)] = (res_bits(cur, p.astype(np.int16)), mvb)
            o = np.clip(obmc(pads[0], Hc, Wc, hy, hx, BS), 0, 255)
            res['1ref %2dx%-2d OBMC ' % (BS, BS)] = (res_bits(cur, o.astype(np.int16)), mvb)
        # multi-reference at 16x16, own search per reference
        preds = []
        mvtot = 0.0
        for i in range(4):
            p, hy, hx, by, bx = mc_halfpel(cur, pads[i], Hc, Wc, 16)
            preds.append(p)
            mvtot += mv_bits(by, bx)
            n = i + 1
            if n > 1:
                avg = (sum(preds) + (n // 2)) // n
                res['%dref 16x16 avg  ' % n] = (res_bits(cur, np.clip(avg, 0, 255).astype(np.int16)), mvtot)
        # best combination: 2 references + OBMC at 16x16
        p1, hy1, hx1, by1, bx1 = mc_halfpel(cur, pads[0], Hc, Wc, 16)
        p2, hy2, hx2, by2, bx2 = mc_halfpel(cur, pads[1], Hc, Wc, 16)
        o1 = obmc(pads[0], Hc, Wc, hy1, hx1, 16)
        o2 = obmc(pads[1], Hc, Wc, hy2, hx2, 16)
        res['2ref 16x16 avg+OBMC'] = (res_bits(cur, np.clip((o1 + o2 + 1) // 2, 0, 255).astype(np.int16)),
                                      mv_bits(by1, bx1) + mv_bits(by2, bx2))
        for k, v in res.items():
            a = acc.setdefault(k, [0.0, 0.0])
            a[0] += v[0]
            a[1] += v[1]
        nf += 1
    base = (acc['1ref 16x16 plain'][0] + acc['1ref 16x16 plain'][1]) / nf / npx
    print('  %-22s %9s %9s %9s %9s' % ('variant', 'res b/px', 'mv b/px', 'TOTAL', 'vs dcxv'))
    for k in sorted(acc):
        rb = acc[k][0] / nf / npx
        mb = acc[k][1] / nf / npx
        tb = rb + mb
        print('  %-22s %9.4f %9.4f %9.4f %8.2f%%' % (k, rb, mb, tb, (tb - base) / base * 100.0))


if __name__ == '__main__':
    run(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4])
