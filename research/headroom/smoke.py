"""Smoke tests: is there information dcxv does not look at? (statistics only, no codec change)

Residuals: spatial MED per plane (dcxv's guess for spatial blocks, which carry most bits on noisy footage).
Bits: exact prequential cost of an adaptive coder with dcxv-style spatial contexts (5 quantised gradients, sign
folded); adding a context input pays its own learning cost, so a "gain" is real for an adaptive coder.
  1 cross-plane: corr of U/V errors with the co-located Y error (2x2 mean); bits saved for U and V when the context
    also knows the quantised Y error (and for V: the U error); reported as % of the whole frame (Y+U+V)
  2 brightness: mean |error| in the darkest vs brightest quarter of pixels; bits saved with 4 brightness bins
  3 levels: share of the 256/1024 levels that occur in Y; spread of counts over value mod 4
  4 pixel position: bits saved with (x mod 2, y mod 2) in the context; mean |error| per position
  5 carry-over: corr of a pixel's error with its error at the same place in the previous frame
Args: frames per clip.
"""
import sys
import numpy as np
from math import log

try:
    from scipy.special import gammaln
except Exception:
    from math import lgamma
    gammaln = np.vectorize(lgamma)

NF = int(sys.argv[1])
SP = '..'
CLIPS = [('riverbed', SP + '/long/riverbed_1080p25.y4m'), ('pedestrian', SP + '/derf/pedestrian_area_1080p25.y4m'),
         ('crowd', SP + '/long/crowd_run_1080p50.y4m'), ('sunflower', SP + '/derf/sunflower_1080p25.y4m'),
         ('Dinner10', SP + '/native10/DinnerSceneCropped_1920x1080_2997fps_10bit_420.y4m'),
         ('Toddler10', SP + '/long/ToddlerFountain_1920x1080_2997fps_10bit_420.y4m'),
         ('Boat10', SP + '/long/Boat_1920x1080_5994_10bit_420.y4m'),
         ('FoodMarket10', SP + '/native10/FoodMarket_1920x1080_5994_10bit_420.y4m'),
         ('ED-anim', SP + '/ed/ed_f1000.y4m')]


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


def q(d, t):
    a = np.abs(d)
    l = sum((a > x).astype(np.int32) for x in t)
    return np.where(d < 0, -l, l)


def med_res(P):
    L, T, TL = sh(P, 0, -1), sh(P, -1, 0), sh(P, -1, -1)
    mx, mn = np.maximum(L, T), np.minimum(L, T)
    return P - np.where(TL >= mx, mn, np.where(TL <= mn, mx, L + T - TL))


def ctx_of(P, ten):
    s = 4 if ten else 1
    L, T, TL, TR, LL, TT = sh(P, 0, -1), sh(P, -1, 0), sh(P, -1, -1), sh(P, -1, 1), sh(P, 0, -2), sh(P, -2, 0)
    t11 = [x * s for x in (0, 1, 3, 7, 15)]
    t5 = [x * s for x in (0, 4)]
    return (((q(L - TL, t11) * 11 + q(TL - T, t11)) * 11 + q(T - TR, t11)) * 5 + q(LL - L, t5)) * 5 + q(TT - T, t5)


def cost(res_list, ctx_list, extra_list=None, ten=False):
    """prequential KT cost (bits) of residuals with sign-folded contexts, optional extra context (non-negative ints)"""
    KM = 127 if ten else 31
    KS = 2 * KM + 2
    esc_bits = log(2 * (1023 if ten else 255) + 1) / log(2)
    C, S = [], []
    for i, (r, c) in enumerate(zip(res_list, ctx_list)):
        sg = np.where(c < 0, -1, 1)
        rr = (r * sg).ravel()
        s = (np.clip(rr, -KM, KM) + KM).astype(np.int64)
        s[np.abs(rr) > KM] = KS - 1
        cc = np.abs(c).ravel().astype(np.int64)
        if extra_list is not None:
            cc = cc * 64 + extra_list[i].ravel().astype(np.int64)
        C.append(cc)
        S.append(s)
    c = np.concatenate(C)
    s = np.concatenate(S)
    u, ci = np.unique(c, return_inverse=True)
    j = np.bincount(ci * KS + s, minlength=len(u) * KS).reshape(len(u), KS).astype(np.float64)
    n = j.sum(1)
    a = 0.5
    tot = float((gammaln(a * KS + n) - gammaln(a * KS)).sum() - (gammaln(a + j) - gammaln(a)).sum()) / log(2)
    return tot + float((s == KS - 1).sum()) * esc_bits


def corr(a, b):
    a = a.ravel().astype(np.float64)
    b = b.ravel().astype(np.float64)
    return float(np.corrcoef(a, b)[0, 1])


print('%-12s | %-34s | %-26s | %-22s | %-24s | %s' % ('clip', '1 cross-plane: corr U/V-Y, saving',
      '2 dark/bright err, saving', '3 levels used, mod4', '4 position: saving, spread', '5 carry-over corr'))
for name, path in CLIPS:
    fr, ten = read(path, NF)
    RY = [med_res(Y) for Y, U, V in fr]
    RU = [med_res(U) for Y, U, V in fr]
    RV = [med_res(V) for Y, U, V in fr]
    CY = [ctx_of(Y, ten) for Y, U, V in fr]
    CU = [ctx_of(U, ten) for Y, U, V in fr]
    CV = [ctx_of(V, ten) for Y, U, V in fr]
    ry2 = [r.reshape(r.shape[0] // 2, 2, r.shape[1] // 2, 2).mean(axis=(1, 3)) for r in RY]   # Y error at chroma grid
    by, bu, bv = cost(RY, CY, ten=ten), cost(RU, CU, ten=ten), cost(RV, CV, ten=ten)
    total = by + bu + bv
    tq = [x * (4 if ten else 1) for x in (0, 1, 2, 4, 8)]
    eY = [q(np.rint(r).astype(np.int32), tq) + 6 for r in ry2]
    bu2 = cost(RU, CU, eY, ten)
    eU = [q(r, tq) + 6 for r in RU]
    bv2 = cost(RV, CV, [a * 11 + b for a, b in zip(eY, eU)], ten)
    s1 = (bu + bv - bu2 - bv2) / total * 100
    cu, cv, cuv = corr(np.concatenate([r.ravel() for r in RU]), np.concatenate([r.ravel() for r in ry2])), \
        corr(np.concatenate([r.ravel() for r in RV]), np.concatenate([r.ravel() for r in ry2])), \
        corr(np.concatenate([r.ravel() for r in RU]), np.concatenate([r.ravel() for r in RV]))
    # 2 brightness: bin by the causal neighbourhood mean (decoder-known), 4 quantile bins from the first frame
    nbm = [(sh(Y, 0, -1) + sh(Y, -1, 0) + sh(Y, -1, -1) + sh(Y, -1, 1)) / 4.0 for Y, U, V in fr]
    edges = np.percentile(nbm[0], [25, 50, 75])
    bb = [np.searchsorted(edges, m) for m in nbm]
    ar = np.concatenate([np.abs(r).ravel() for r in RY])
    bball = np.concatenate([b.ravel() for b in bb])
    dark, bright = ar[bball == 0].mean(), ar[bball == 3].mean()
    s2 = (by - cost(RY, CY, bb, ten)) / total * 100
    # 3 levels
    Yall = np.concatenate([Y.ravel() for Y, U, V in fr])
    levels = len(np.unique(Yall))
    rng = 1024 if ten else 256
    m4 = np.bincount(Yall % 4, minlength=4)
    # 4 position
    H, W = fr[0][0].shape
    ph = (np.arange(H)[:, None] % 2) * 2 + (np.arange(W)[None, :] % 2)
    s4 = (by - cost(RY, CY, [ph] * len(RY), ten)) / total * 100
    pm = [float(np.mean([np.abs(r)[ph == k].mean() for r in RY])) for k in range(4)]
    # 5 carry-over
    c5 = corr(np.concatenate([r.ravel() for r in RY[1:]]), np.concatenate([r.ravel() for r in RY[:-1]])) if len(RY) > 1 else float('nan')
    print('%-12s | U %+.2f V %+.2f UV %+.2f  save %5.2f%% | %5.2f / %5.2f  save %5.2f%% | %4d/%4d  %4.2f..%4.2f | save %5.2f%%  %4.2f..%4.2f | %+.2f'
          % (name, cu, cv, cuv, s1, dark, bright, s2, levels, rng, m4.min() / m4.mean(), m4.max() / m4.mean(),
             s4, min(pm), max(pm), c5), flush=True)
