"""Sofi's idea: guess with a quadratic surface, model the error with a Gaussian. Exact code lengths, luma, intra.

GUESSES (all from already-decoded pixels only):
  MED        dcxv today
  plane-fix  least-squares PLANE through 10 causal neighbours, read at the pixel (a fixed filter)
  quad-fix   least-squares QUADRATIC through the same 10 neighbours (a fixed filter)
  ls-adapt   per pixel: weights for 6 neighbours (L, T, TL, TR, LL, TT) + constant, fitted by least squares on the
             window of the 6 rows above (x-6..x+6) -- the classic edge-directed LS predictor; falls back to MED
             where the fit is unavailable or ill-conditioned
ODDS MODELS for the error r = pixel - guess:
  count      dcxv's way: adaptive counts per context (5 quantised gradients, sign folded), exact prequential cost
  laplace    discretised Laplace curve, width = a * (mean |error| of the 4 causal neighbours) + b
  gauss      the same with a Gaussian curve
  (a, b chosen on a training clip, park_joy; never on a test clip)
Pixels: the Y plane cut directly from the y4m. Args: nframes.
"""
import os
import sys
import time
import numpy as np
from math import log

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
_argv = sys.argv
sys.argv = [_argv[0], 'cpu', '1', 'unused']   # the helper modules read arguments at import
import nn_weights as NW
sys.argv = _argv

SP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NF = int(sys.argv[1])
CLIPS = [('riverbed', SP + '/long/riverbed_1080p25.y4m', 0), ('pedestrian', SP + '/derf/pedestrian_area_1080p25.y4m', 0),
         ('sunflower', SP + '/derf/sunflower_1080p25.y4m', 0), ('crowd', SP + '/long/crowd_run_1080p50.y4m', 40),
         ('ed1000', SP + '/ed/ed_f1000.y4m', 0)]
TRAIN = ('park_joy', SP + '/derf/park_joy_1080p50.y4m', 0)
OFFS = [(0, -1), (-1, 0), (-1, -1), (-1, 1), (0, -2), (-2, 0), (-1, -2), (-1, 2), (-2, -1), (-2, 1)]   # (dy, dx)


def yplanes(path, skip, n):
    f = open(path, 'rb')
    hdr = f.readline().decode().split()
    W = int([h for h in hdr if h[0] == 'W'][0][1:])
    H = int([h for h in hdr if h[0] == 'H'][0][1:])
    out = []
    for i in range(skip + n):
        f.readline()
        a = np.frombuffer(f.read(W * H * 3 // 2), dtype=np.uint8)
        if i >= skip:
            out.append(a[:W * H].reshape(H, W).astype(np.float64))
    return out


def shifted(Y, dy, dx, P=8):
    p = np.pad(Y, P, mode='edge')
    H, W = Y.shape
    return p[P + dy:P + dy + H, P + dx:P + dx + W]


def fixed_filter(order):
    """weights over OFFS that extrapolate a least-squares polynomial surface to (0, 0)"""
    rows = []
    for dy, dx in OFFS:
        r = [1.0, dx, dy]
        if order == 2:
            r += [dx * dx, dx * dy, dy * dy]
        rows.append(r)
    X = np.array(rows)
    return np.linalg.pinv(X)[0]                    # coefficient 'a' = value at (0, 0)


def med_of(Y):
    L, T, TL = shifted(Y, 0, -1), shifted(Y, -1, 0), shifted(Y, -1, -1)
    mx, mn = np.maximum(L, T), np.minimum(L, T)
    return np.where(TL >= mx, mn, np.where(TL <= mn, mx, L + T - TL))


def ls_adapt(Y, R=6, STRIP=96):
    """per-pixel least squares on the R rows above (x-R..x+R), computed in horizontal strips to save memory;
    returns prediction (float) and a validity mask"""
    H, W = Y.shape
    regs = [shifted(Y, *o) for o in OFFS[:6]] + [np.ones_like(Y)]
    k = len(regs)
    pred = np.zeros((H, W))
    for ys in range(0, H, STRIP):
        ye = min(H, ys + STRIP)
        lo = max(0, ys - R)                  # first source row needed
        def boxsum(img):                     # rows y-R..y-1, cols x-R..x+R, for output rows ys..ye-1
            sub = img[lo:ye]
            p = np.pad(sub, ((1, 0), (R + 1, R)), mode='constant')
            c = p.cumsum(0).cumsum(1)
            out = np.empty((ye - ys, W))
            for yy in range(ys, ye):
                r1 = yy - lo                 # exclusive end row (row yy itself not included), in sub coords + 1
                r0 = max(0, yy - R - lo)
                x = np.arange(W)
                x1 = x + 2 * R + 1
                x0 = x
                out[yy - ys] = c[r1, x1] - c[r0, x1] - c[r1, x0] + c[r0, x0]
            return out
        A = np.empty((ye - ys, W, k, k))
        bb = np.empty((ye - ys, W, k))
        for i in range(k):
            bb[:, :, i] = boxsum(regs[i] * Y)
            for j in range(i, k):
                v = boxsum(regs[i] * regs[j])
                A[:, :, i, j] = v
                A[:, :, j, i] = v
        lam = 1e-3 * np.trace(A, axis1=2, axis2=3)[..., None, None] / k + 1e-6
        A = A + lam * np.eye(k)
        wts = np.linalg.solve(A.reshape(-1, k, k), bb.reshape(-1, k, 1)).reshape(ye - ys, W, k)
        pred[ys:ye] = sum(wts[:, :, i] * regs[i][ys:ye] for i in range(k))
    ok = np.ones((H, W), bool)
    ok[:R + 1] = False
    return pred, ok


def guesses(Y):
    med = med_of(Y)
    nb = np.stack([shifted(Y, *o) for o in OFFS], axis=-1)
    out = {'MED': med}
    out['plane-fix'] = nb @ fixed_filter(1)
    out['quad-fix'] = nb @ fixed_filter(2)
    p, ok = ls_adapt(Y)
    out['ls-adapt'] = np.where(ok, p, med)
    return {k: np.clip(np.rint(v), 0, 255).astype(np.int32) for k, v in out.items()}


def param_bits(r, kind, a, b):
    """exact code length of residuals r (H x W ints) with a discretised Laplace or Gaussian whose width comes
    from the mean |error| of the causal neighbours L, T, TL, TR"""
    ar = np.abs(r).astype(np.float64)
    s = (shifted(ar, 0, -1) + shifted(ar, -1, 0) + shifted(ar, -1, -1) + shifted(ar, -1, 1)) / 4.0
    w = a * s + b
    x = r.astype(np.float64)
    if kind == 'laplace':
        cdf = lambda t: np.where(t < 0, 0.5 * np.exp(t / w), 1 - 0.5 * np.exp(-t / w))
    else:
        from scipy.special import ndtr
        cdf = lambda t: ndtr(t / w)
    p = cdf(x + 0.5) - cdf(x - 0.5)
    return float(-np.log2(np.maximum(p, 2.0 ** -20)).sum())


def count_bits(rs, Ys):
    nbs = [tuple(shifted(Y.astype(np.int32), *o) for o in [(0, -1), (-1, 0), (-1, -1), (-1, 1), (0, -2), (-2, 0)]) for Y in Ys]
    return NW.ctx_cost(rs, nbs)


if __name__ == '__main__':
    t0 = time.time()
    # fit the width rule on the training clip
    Ytr = yplanes(TRAIN[1], 0, 2)
    best = {}
    for gname in ('MED', 'ls-adapt'):
        gs = [guesses(Y)[gname] for Y in Ytr]
        rs = [Y.astype(np.int32) - g for Y, g in zip(Ytr, gs)]
        for kind in ('laplace', 'gauss'):
            cand = [(sum(param_bits(r, kind, a, b) for r in rs), a, b) for a in (0.5, 0.7, 0.9, 1.1, 1.4) for b in (0.3, 0.6, 1.0)]
            best[(gname, kind)] = min(cand)[1:]
    print('width rules fitted on park_joy:', {'%s/%s' % k: v for k, v in best.items()}, '%.0fs' % (time.time() - t0), flush=True)
    names = ['MED', 'plane-fix', 'quad-fix', 'ls-adapt']
    print('%-11s %s' % ('clip', '  '.join('%-14s' % n for n in
          ['MED+count', 'MED+laplace', 'MED+gauss', 'plane+count', 'quad+count', 'LS+count', 'LS+laplace'])))
    tot = {}
    for cname, path, skip in CLIPS:
        Ys = yplanes(path, skip, NF)
        G = [guesses(Y) for Y in Ys]
        res = {}
        for g in names:
            rs = [Y.astype(np.int32) - gg[g] for Y, gg in zip(Ys, G)]
            res[g + '+count'] = count_bits(rs, Ys)
            if g in ('MED', 'ls-adapt'):
                for kind in ('laplace', 'gauss'):
                    a, b = best[(g, kind)]
                    res[g + '+' + kind] = sum(param_bits(r, kind, a, b) for r in rs)
        base = res['MED+count']
        cols = ['MED+count', 'MED+laplace', 'MED+gauss', 'plane-fix+count', 'quad-fix+count', 'ls-adapt+count', 'ls-adapt+laplace']
        for c in cols:
            tot[c] = tot.get(c, 0.0) + res[c]
        print('%-11s %-14s %s  (%.0fs)' % (cname, '%.3f b/px' % (base / (NF * Ys[0].size)),
              '  '.join('%+13.2f%%' % ((res[c] - base) / base * 100) for c in cols[1:]), time.time() - t0), flush=True)
    b = tot['MED+count']
    print('%-11s %-14s %s' % ('ALL', '', '  '.join('%+13.2f%%' % ((tot[c] - b) / b * 100) for c in
          ['MED+laplace', 'MED+gauss', 'plane-fix+count', 'quad-fix+count', 'ls-adapt+count', 'ls-adapt+laplace'])))
