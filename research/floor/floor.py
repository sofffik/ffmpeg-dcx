"""Where do dcxv's inter-frame bits actually go, and what context could take more out?

Measures, on real frames with real integer motion compensation, the exact prequential
(adaptive-coder) cost of the residual under different context designs, including the one
dcxv uses today. Prequential/Dirichlet cost penalises context dilution automatically, so a
context with more bins does not win just by overfitting the sample.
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
LN2 = log(2.0)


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
    if C.startswith('420'):
        cw, ch = W // 2, H // 2
    elif C.startswith('422'):
        cw, ch = W // 2, H
    else:
        cw, ch = W, H
    ysz = W * H
    csz = cw * ch
    fsz = ysz + 2 * csz
    Ys, Us, Vs = [], [], []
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
        a = np.frombuffer(buf, dtype=np.uint8)
        Ys.append(a[:ysz].reshape(H, W).astype(np.int16))
        Us.append(a[ysz:ysz + csz].reshape(ch, cw).astype(np.int16))
        Vs.append(a[ysz + csz:].reshape(ch, cw).astype(np.int16))
    f.close()
    return W, H, Ys, Us, Vs


def mc(cur, ref):
    """Integer full-search +-R on BSxBS blocks. Returns compensated ref, cropped cur, mv."""
    H, W = cur.shape
    bh, bw = H // BS, W // BS
    Hc, Wc = bh * BS, bw * BS
    c = cur[:Hc, :Wc]
    pad = np.pad(ref, R, mode='edge')
    n = 2 * R + 1
    sads = np.empty((n * n, bh, bw), dtype=np.int32)
    for dy in range(-R, R + 1):
        for dx in range(-R, R + 1):
            sh = pad[R + dy:R + dy + Hc, R + dx:R + dx + Wc]
            d = np.abs(c - sh).astype(np.int32)
            sads[(dy + R) * n + (dx + R)] = d.reshape(bh, BS, bw, BS).sum(axis=(1, 3))
    idx = sads.argmin(axis=0)
    mvy = idx // n - R
    mvx = idx % n - R
    pred = np.empty((Hc, Wc), dtype=np.int16)
    for by in range(bh):
        for bx in range(bw):
            dy = int(mvy[by, bx])
            dx = int(mvx[by, bx])
            pred[by * BS:(by + 1) * BS, bx * BS:(bx + 1) * BS] = pad[
                R + dy + by * BS:R + dy + (by + 1) * BS,
                R + dx + bx * BS:R + dx + (bx + 1) * BS]
    return pred, c, mvy, mvx


KSYM = 32
ESC = 31
ESCBITS = log(480.0) / LN2


def symbolise(r):
    s = (np.clip(r, -15, 15) + 15).astype(np.int32)
    s[np.abs(r) > 15] = ESC
    return s


def preq(sym, ctx, alpha=0.5):
    """Exact prequential (Dirichlet/KT) codelength per pixel of an adaptive coder."""
    ctx = ctx.astype(np.int64).ravel()
    sym = sym.astype(np.int64).ravel()
    ctx = ctx - ctx.min()
    nc = int(ctx.max()) + 1
    j = np.bincount(ctx * KSYM + sym, minlength=nc * KSYM)
    j = j.reshape(nc, KSYM).astype(np.float64)
    n = j.sum(axis=1)
    use = n > 0
    cost = float((gammaln(alpha * KSYM + n[use]) - gammaln(alpha * KSYM)).sum())
    cost -= float((gammaln(alpha + j[use]) - gammaln(alpha)).sum())
    bits = cost / LN2 + float((sym == ESC).sum()) * ESCBITS
    return bits / sym.size, int(use.sum())


def q11(d):
    a = np.abs(d)
    l = (a > 0).astype(np.int32) + (a > 1) + (a > 3) + (a > 7) + (a > 15)
    return np.where(d < 0, -l, l)


ACT_EDGES = np.array([0, 1, 2, 3, 4, 6, 8, 11, 15, 20, 27, 36, 48, 64, 96], dtype=np.int32)


def designs(Y, P, tag, out):
    """Y current (cropped), P prediction plane. Fills out[] with (bits/px, n_contexts)."""
    r = (Y - P)[1:, 1:-1]
    dL = Y[1:, :-2] - P[1:, :-2]
    dT = Y[:-1, 1:-1] - P[:-1, 1:-1]
    dTR = Y[:-1, 2:] - P[:-1, 2:]
    a = (q11(dL) * 11 + q11(dT)) * 11 + q11(dTR)
    sgn = np.where(a < 0, -1, 1).astype(np.int16)
    ctxA = np.abs(a).astype(np.int32)
    symA = symbolise(r * sgn)
    symP = symbolise(r)
    act = (np.abs(dL) + np.abs(dT) + np.abs(dTR)).astype(np.int32)
    ctxB = np.searchsorted(ACT_EDGES, act, side='right').astype(np.int32)
    ctxC = (P[1:, 1:-1] >> 5).astype(np.int32)
    out[tag + 'A  dcxv today: signed q11 x3'] = preq(symA, ctxA)
    out[tag + 'B  activity |dL|+|dT|+|dTR|'] = preq(symP, ctxB)
    out[tag + 'C  luma level only (8 bins)'] = preq(symP, ctxC)
    out[tag + 'D  A x luma'] = preq(symA, ctxA * 8 + ctxC)
    out[tag + 'E  activity x luma'] = preq(symP, ctxB * 8 + ctxC)
    out[tag + 'F  A x activity'] = preq(symA, ctxA * 16 + ctxB)
    out[tag + 'G  A x activity x luma'] = preq(symA, (ctxA * 16 + ctxB) * 8 + ctxC)
    out[tag + 'Z  no context (order-0)'] = preq(symP, np.zeros(symP.shape, dtype=np.int32))
    return r


def run(path, nframes, skip, label):
    W, H, Ys, Us, Vs = read_y4m(path, nframes + skip, skip)
    print('== ' + label + '  ' + str(W) + 'x' + str(H) + '  ' + str(len(Ys)) + ' frames')
    tot, ncs, st = {}, {}, {}
    nf = 0
    zero = 0.0
    for t in range(2, len(Ys)):
        p1, c, mvy, mvx = mc(Ys[t], Ys[t - 1])
        p2, _, _, _ = mc(Ys[t], Ys[t - 2])
        out = {}
        r = designs(c, p1, '1ref ', out)
        avg = ((p1.astype(np.int32) + p2.astype(np.int32) + 1) >> 1).astype(np.int16)
        designs(c, avg, '2ref ', out)
        for k, v in out.items():
            tot[k] = tot.get(k, 0.0) + v[0]
            ncs[k] = v[1]
        rl = r[:, :-1].ravel().astype(np.float64)
        rr = r[:, 1:].ravel().astype(np.float64)
        st['signed corr(res, res_left)'] = st.get('signed corr(res, res_left)', 0.0) + np.corrcoef(rl, rr)[0, 1]
        st['MAGNITUDE corr(|res|, |res_left|)'] = st.get('MAGNITUDE corr(|res|, |res_left|)', 0.0) + np.corrcoef(np.abs(rl), np.abs(rr))[0, 1]
        st['pct residual == 0'] = st.get('pct residual == 0', 0.0) + float((r == 0).mean()) * 100
        st['pct residual == +-1'] = st.get('pct residual == +-1', 0.0) + float((np.abs(r) == 1).mean()) * 100
        st['mean |residual|'] = st.get('mean |residual|', 0.0) + float(np.abs(r).mean())
        zero += float(((mvy == 0) & (mvx == 0)).mean()) * 100
        nf += 1
    print('  pixels in zero-motion blocks: %.1f %%' % (zero / nf))
    for k in sorted(st):
        print('  %-36s %9.4f' % (k, st[k] / nf))
    base = tot['1ref A  dcxv today: signed q11 x3'] / nf
    print('  %-36s %9s %9s %8s' % ('context design', 'bits/px', 'vs dcxv', 'ctxs'))
    for k in sorted(tot):
        b = tot[k] / nf
        print('  %-36s %9.4f %8.2f%% %8d' % (k, b, (b - base) / base * 100.0, ncs[k]))
    return base


if __name__ == '__main__':
    run(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4])
