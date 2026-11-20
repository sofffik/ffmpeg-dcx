"""B, Sofi's idea: a network that decides WHICH neighbours contribute to the prediction, and how much.

For every luma pixel the network sees the same 20 decoder-side inputs as nn_bound.py and outputs 20 weights
(softmax) over 20 candidate values: the 10 causal neighbours of the current frame, the 3x3 motion-compensated
previous-frame patch and MED. Prediction = weighted sum, rounded. The residual is then coded the dcxv way:
an ADAPTIVE coder with dcxv's spatial contexts (exact prequential cost), so dcxv's adaptivity is kept and only
the predictor changes. Baseline: MED with the same adaptive coder.

Pixels are identical for both (the Y plane taken directly from the y4m, no conversion).
PRE-REGISTERED: train on TRAIN clips only, score once on riverbed, pedestrian, ed1000 (8 frames each).
Args: device, epochs, out-json.
"""
import sys
import os
import json
import time
import numpy as np
import torch
import torch.nn as nn
from math import log

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nn_bound as NB

try:
    from scipy.special import gammaln
except Exception:
    from math import lgamma
    gammaln = np.vectorize(lgamma)

dev, EPOCHS, OUT = sys.argv[1], int(sys.argv[2]), sys.argv[3]
KS, ESC = 32, 31
ESCBITS = log(480.0) / log(2.0)


def cands(cur, mcp):
    H, W = cur.shape
    p = np.pad(cur, 2, mode='edge')
    g = lambda dy, dx: p[2 + dy:2 + dy + H, 2 + dx:2 + dx + W]
    L, T, TL, TR = g(0, -1), g(-1, 0), g(-1, -1), g(-1, 1)
    nb = [L, T, TL, TR, g(0, -2), g(-2, 0), g(-1, -2), g(-1, 2), g(-2, -1), g(-2, 1)]
    mx, mn = np.maximum(L, T), np.minimum(L, T)
    med = np.where(TL >= mx, mn, np.where(TL <= mn, mx, L + T - TL))
    if mcp is None:
        mp = [med] * 9
    else:
        q = np.pad(mcp, 1, mode='edge')
        mp = [q[1 + dy:1 + dy + H, 1 + dx:1 + dx + W] for dy in (-1, 0, 1) for dx in (-1, 0, 1)]
    C = np.stack(nb + mp + [med], axis=-1).reshape(-1, 20).astype(np.float32)
    return C, med, (L, T, TL, TR, nb[4], nb[5])


def q11(d):
    a = np.abs(d)
    l = (a > 0).astype(np.int32) + (a > 1) + (a > 3) + (a > 7) + (a > 15)
    return np.where(d < 0, -l, l)


def q5(d):
    a = np.abs(d)
    l = (a > 0).astype(np.int32) + (a > 4)
    return np.where(d < 0, -l, l)


def ctx_cost(res_frames, nbr_frames):
    """exact prequential cost of dcxv-style coding: spatial context (5 gradients, sign folded), one model over
    all frames of the clip (as dcxv keeps its statistics until the next keyframe)"""
    ctxs, syms = [], []
    for r, (L, T, TL, TR, LL, TT) in zip(res_frames, nbr_frames):
        c = (((q11(L - TL) * 11 + q11(TL - T)) * 11 + q11(T - TR)) * 5 + q5(LL - L)) * 5 + q5(TT - T)
        sg = np.where(c < 0, -1, 1)
        rr = (r * sg).ravel()
        s = (np.clip(rr, -15, 15) + 15).astype(np.int64)
        s[np.abs(rr) > 15] = ESC
        ctxs.append(np.abs(c).ravel().astype(np.int64))
        syms.append(s)
    c = np.concatenate(ctxs)
    s = np.concatenate(syms)
    nc = int(c.max()) + 1
    j = np.bincount(c * KS + s, minlength=nc * KS).reshape(nc, KS).astype(np.float64)
    n = j.sum(axis=1)
    use = n > 0
    a = 0.5
    cost = float((gammaln(a * KS + n[use]) - gammaln(a * KS)).sum() - (gammaln(a + j[use]) - gammaln(a)).sum())
    return cost / log(2.0) + float((s == ESC).sum()) * ESCBITS


class WNet(nn.Module):
    def __init__(self):
        super().__init__()
        self.f = nn.Sequential(nn.Linear(20, 128), nn.SiLU(), nn.Linear(128, 128), nn.SiLU(), nn.Linear(128, 20))

    def forward(self, x, c):
        w = torch.softmax(self.f(x), dim=1)
        return (w * c).sum(dim=1)


if __name__ == '__main__':
    t0 = time.time()
    torch.manual_seed(1)
    rng = np.random.default_rng(1)
    XF, XC, Y = [], [], []
    for name, path, skip, n in NB.TRAIN:
        fr = NB.frames(path, skip, n)
        for i, cur in enumerate(fr):
            mcp = NB.mc(cur, fr[i - 1]) if i > 0 else None
            F, _ = NB.feats(cur, mcp)
            C, _, _ = cands(cur, mcp)
            sel = rng.choice(len(F), size=6_000_000 // n, replace=False)
            XF.append(F[sel]); XC.append(C[sel].astype(np.float16)); Y.append(cur.reshape(-1)[sel].astype(np.float32))
        print('train %-10s %.0fs' % (name, time.time() - t0), flush=True)
    XF = torch.from_numpy(np.concatenate(XF)).to(dev)
    XC = torch.from_numpy(np.concatenate(XC)).to(dev)
    Y = torch.from_numpy(np.concatenate(Y)).to(dev)
    net = WNet().to(dev)
    opt = torch.optim.Adam(net.parameters(), lr=2e-3)
    N = len(Y)
    steps = EPOCHS * (N // 65536)
    sch = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=2e-3, total_steps=steps)
    for s in range(steps):
        i = torch.randint(0, N, (65536,), device=dev)
        loss = (net(XF[i].float(), XC[i].float()) - Y[i]).abs().mean()
        opt.zero_grad(); loss.backward(); opt.step(); sch.step()
        if s % 2000 == 0:
            print('step %d/%d mean |error| %.4f %.0fs' % (s, steps, float(loss), time.time() - t0), flush=True)
    net.eval()
    res = {}
    for name, path, skip, n in NB.TEST[:3]:
        fr = NB.frames(path, skip, n)
        rn, rm, nbs = [], [], []
        for i, cur in enumerate(fr):
            mcp = NB.mc(cur, fr[i - 1]) if i > 0 else None
            F, _ = NB.feats(cur, mcp)
            C, med, nb6 = cands(cur, mcp)
            with torch.no_grad():
                pr = []
                for k in range(0, len(F), 1 << 20):
                    pr.append(net(torch.from_numpy(F[k:k + (1 << 20)].astype(np.float32)).to(dev),
                                  torch.from_numpy(C[k:k + (1 << 20)]).to(dev)).cpu().numpy())
            pred = np.clip(np.rint(np.concatenate(pr)), 0, 255).astype(np.int32).reshape(cur.shape)
            rn.append(cur - pred); rm.append(cur - med); nbs.append(nb6)
        bn, bm = ctx_cost(rn, nbs), ctx_cost(rm, nbs)
        res[name] = {'net_pred_bytes': bn / 8, 'med_bytes': bm / 8}
        print('test %-10s MED %.0f bytes | network-weighted neighbours %.0f bytes (%+.2f%%)' % (name, bm / 8, bn / 8, (bn - bm) / bm * 100), flush=True)
    json.dump(res, open(OUT, 'w'), indent=1)
    torch.save(net.state_dict(), OUT + '.pt')
    print('done %.0fs' % (time.time() - t0))
