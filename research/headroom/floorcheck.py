"""Floor and information checks (statistics only).

A  levels: for each clip, luma levels used inside [min, max], whether the unused ones are the same in the first and
   second half of the frames, and an estimate of the bits wasted on impossible values: for a sample of pixels, a
   Laplace around MED with the local error size; waste = -log2(probability mass that falls on used levels)
B  noise floor: per-frame noise from frame differences in the 20 % stillest 16x16 blocks (sigma^2 = var(diff)/2,
   valid because the carry-over test showed the noise is independent between frames), per brightness quarter;
   floor = mean of 0.5*log2(2*pi*e*sigma^2) over pixels -- the cost of the noise alone, if it is Gaussian and
   nothing about it can be predicted. Compared with dcxv's real luma bits on the same frames (argument file).
C  information in an extra variable, measured honestly: counts trained on the first half of the frames, code
   length measured on the second half, with a coarse base context (local activity, 12 bins). Extra variables:
   brightness (4 bins) for Y; the co-located Y error (9 bins) for U and V.
Args: frames, then name=path[=dcxv_luma_bits_per_pixel] ...
"""
import sys
import numpy as np
from math import log, pi, e

NF = int(sys.argv[1])
ITEMS = [a.split('=') for a in sys.argv[2:]]


def read(path, n):
    f = open(path, 'rb')
    hdr = f.readline().decode().split()
    W = int([h for h in hdr if h[0] == 'W'][0][1:])
    H = int([h for h in hdr if h[0] == 'H'][0][1:])
    ten = any('p10' in h for h in hdr)
    bps = 2 if ten else 1
    out = []
    for i in range(n):
        f.readline()
        a = np.frombuffer(f.read(W * H * 3 // 2 * bps), dtype='<u2' if ten else np.uint8).astype(np.int32)
        out.append((a[:W * H].reshape(H, W), a[W * H:W * H * 5 // 4].reshape(H // 2, W // 2), a[W * H * 5 // 4:].reshape(H // 2, W // 2)))
    return out, ten


def sh(a, dy, dx):
    p = np.pad(a, 2, mode='edge')
    h, w = a.shape
    return p[2 + dy:2 + dy + h, 2 + dx:2 + dx + w]


def med(P):
    L, T, TL = sh(P, 0, -1), sh(P, -1, 0), sh(P, -1, -1)
    mx, mn = np.maximum(L, T), np.minimum(L, T)
    return np.where(TL >= mx, mn, np.where(TL <= mn, mx, L + T - TL))


def act_bin(P, s):
    a = np.abs(sh(P, 0, -1) - sh(P, -1, -1)) + np.abs(sh(P, -1, -1) - sh(P, -1, 0)) + np.abs(sh(P, -1, 0) - sh(P, -1, 1))
    return np.searchsorted(np.array([0, 1, 2, 3, 5, 7, 10, 14, 20, 30, 45]) * s, a)


def cv_bits(res, ctx, K):
    """train on first half of the frames, code the second half; add-0.5 smoothing; escape = log2 of the range"""
    h = len(res) // 2
    def sym(r):
        s = np.clip(r, -K, K) + K
        s[np.abs(r) > K] = 2 * K + 1
        return s.ravel()
    tr_s = np.concatenate([sym(r) for r in res[:h]])
    tr_c = np.concatenate([c.ravel() for c in ctx[:h]])
    te_s = np.concatenate([sym(r) for r in res[h:]])
    te_c = np.concatenate([c.ravel() for c in ctx[h:]])
    ns = 2 * K + 2
    nc = int(max(tr_c.max(), te_c.max())) + 1
    tab = np.bincount(tr_c * ns + tr_s, minlength=nc * ns).reshape(nc, ns).astype(np.float64) + 0.5
    p = tab / tab.sum(1, keepdims=True)
    b = -np.log2(p[te_c, te_s])
    return float(b.sum()), te_s.size


print('%-11s | %-34s | %-40s | %-30s' % ('clip', 'A levels: used/range, stable, waste', 'B floor: noise bits/px vs dcxv luma', 'C info: brightness, Y->U, Y->V'))
rng = np.random.default_rng(0)
for it in ITEMS:
    name, path = it[0], it[1]
    dcxv = float(it[2]) if len(it) > 2 else None
    fr, ten = read(path, NF)
    s = 4 if ten else 1
    Ys = [f[0] for f in fr]
    # A
    allv = np.concatenate([Y.ravel() for Y in Ys])
    lo, hi = int(allv.min()), int(allv.max())
    used = np.zeros(hi - lo + 1, bool)
    used[np.unique(allv) - lo] = True
    h = len(Ys) // 2
    u1 = np.zeros_like(used); u1[np.unique(np.concatenate([Y.ravel() for Y in Ys[:h]])) - lo] = True
    u2 = np.zeros_like(used); u2[np.unique(np.concatenate([Y.ravel() for Y in Ys[h:]])) - lo] = True
    stable = (u1 == u2).mean()
    Y = Ys[0]
    pr = med(Y)
    sc = np.maximum(0.5, (np.abs(sh(Y, 0, -1) - sh(pr, 0, -1)) + np.abs(sh(Y, -1, 0) - sh(pr, -1, 0))) / 2.0)
    idx = rng.choice(Y.size, 20000, replace=False)
    pv, sv = pr.ravel()[idx], sc.ravel()[idx]
    vals = np.arange(lo, hi + 1)
    waste = []
    for p0, s0 in zip(pv, sv):
        w = np.exp(-np.abs(vals - p0) / s0)
        waste.append(-np.log2(max(w[used].sum() / w.sum(), 1e-12)))
    A = '%4d/%4d %3.0f%% stable %4.2f b/px' % (used.sum(), hi - lo + 1, stable * 100, float(np.mean(waste)))
    # B
    d = Ys[1] - Ys[0]
    Hb, Wb = (Y.shape[0] // 16) * 16, (Y.shape[1] // 16) * 16
    bd = np.abs(d[:Hb, :Wb]).reshape(Hb // 16, 16, Wb // 16, 16).mean(axis=(1, 3))
    still = bd <= np.percentile(bd, 20)
    mask = np.repeat(np.repeat(still, 16, 0), 16, 1)
    br = ((Ys[0] + Ys[1]) / 2.0)[:Hb, :Wb]
    edges = np.percentile(br, [25, 50, 75])
    bins = np.searchsorted(edges, br)
    floor_bits = 0.0
    for k in range(4):
        sel = mask & (bins == k)
        if sel.sum() < 1000:
            sel = mask
        var = d[:Hb, :Wb][sel].astype(np.float64).var() / 2.0
        hk = 0.5 * log(2 * pi * e * max(var, 1e-3), 2)
        floor_bits += hk * (bins == k).mean()
    B = 'noise floor %5.2f' % floor_bits + (' | dcxv %5.2f (%+5.1f%% above floor)' % (dcxv, (dcxv - floor_bits) / floor_bits * 100) if dcxv else '')
    # C
    K = 40 * s
    R = [Yf - med(Yf) for Yf in Ys]
    AB = [act_bin(Yf, s) for Yf in Ys]
    bb = [np.searchsorted(edges, Yf) for Yf in Ys]
    b0, n0 = cv_bits(R, AB, K)
    b1, _ = cv_bits(R, [a * 4 + b for a, b in zip(AB, bb)], K)
    out = []
    for c in (1, 2):
        Cs = [f[c] for f in fr]
        RC = [P - med(P) for P in Cs]
        AC = [act_bin(P, s) for P in Cs]
        ry = [r.reshape(r.shape[0] // 2, 2, r.shape[1] // 2, 2).mean(axis=(1, 3)) for r in R]
        qy = [np.clip(np.rint(r / s).astype(np.int32), -4, 4) + 4 for r in ry]
        c0, _ = cv_bits(RC, AC, K)
        c1, _ = cv_bits(RC, [a * 9 + q for a, q in zip(AC, qy)], K)
        out.append((c0 - c1) / c0 * 100)
    C = 'bright %+5.2f%%  Y->U %+5.2f%%  Y->V %+5.2f%%' % ((b0 - b1) / b0 * 100, out[0], out[1])
    print('%-11s | %-34s | %-40s | %s' % (name, A, B, C), flush=True)
