"""Step 2: a network trained as dcxv's COMPLEMENT, which also decides how much to trust itself.

Per luma pixel it sees what a decoder has: the 20 inputs of nn_bound.py (causal neighbours, motion-compensated
previous-frame patch), plus dcxv's own guess, dcxv's block mode, and the cost dcxv had on the 4 causal neighbours.
It outputs (a) odds for every value of r = pixel - dcxv's guess (+-64 and an escape class) and (b) a trust w in
[0, 1]. The pixel is coded with the mixture  w * p_net + (1 - w) * p_dcxv ; training minimises exactly that code
length, so the network only gains where it adds something dcxv does not already know.
PRE-REGISTERED: trained on the 4 training clips' dumps only, scored once on riverbed, pedestrian, ed1000.
Compared with dcxv alone and with step 1's best (dcxv + network, neighbour-weighted, -2.26 %).
Args: device, epochs.
"""
import os
import sys
import time
import numpy as np
import torch
import torch.nn as nn

_argv = sys.argv
sys.argv = [_argv[0], 'cpu', '1', 'unused']
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nn_bound as NB
sys.argv = _argv

dev, EPOCHS = sys.argv[1], int(sys.argv[2])
W, H = 1920, 1080
K = 64
NCLS = 2 * K + 2
ESC = NCLS - 1
ESCBITS = float(np.log2(511.0))
TRAIN = [('tr_crowd', '../long/crowd_run_1080p50.y4m', 16), ('tr_sunflower', '../derf/sunflower_1080p25.y4m', 12),
         ('tr_ed480', '../ed/ed_f480.y4m', 16), ('tr_parkjoy', '../derf/park_joy_1080p50.y4m', 12)]
TEST = [('te_riverbed', '../long/riverbed_1080p25.y4m', 8), ('te_pedestrian', '../derf/pedestrian_area_1080p25.y4m', 8),
        ('te_ed1000', '../ed/ed_f1000.y4m', 8)]


def shift(a, dy, dx):
    p = np.pad(a, 1, mode='edge')
    return p[1 + dy:1 + dy + H, 1 + dx:1 + dx + W]


def frame_data(cur, mcp, pred, mode, cost):
    F, _ = NB.feats(cur, mcp)                                   # 20 inputs, relative to MED, /32
    L, T, TL = shift(cur, 0, -1), shift(cur, -1, 0), shift(cur, -1, -1)
    mx, mn = np.maximum(L, T), np.minimum(L, T)
    med = np.where(TL >= mx, mn, np.where(TL <= mn, mx, L + T - TL))
    extra = [(pred - med) / 32.0, (mode == 0) * 1.0, (mode == 1) * 1.0, (mode == 2) * 1.0]
    extra += [shift(cost, dy, dx) / 8.0 for dy, dx in ((0, -1), (-1, 0), (-1, -1), (-1, 1))]
    X = np.concatenate([F.astype(np.float32), np.stack(extra, -1).reshape(-1, len(extra)).astype(np.float32)], 1)
    r = (cur - pred).reshape(-1)
    t = np.clip(r, -K, K) + K
    t[np.abs(r) > K] = ESC
    return X.astype(np.float16), t.astype(np.int64), cost.reshape(-1).astype(np.float32)


def clip_iter(name, path, n):
    fr = NB.frames(path, 0, n)
    pred = np.fromfile('dump2/%s.pred' % name, dtype=np.int16).reshape(n, H, W).astype(np.int32)
    mode = np.fromfile('dump2/%s.mode' % name, dtype=np.uint8).reshape(n, H, W)
    cost = np.fromfile('dump2/%s.cost' % name, dtype=np.float32).reshape(n, H, W)
    for i, cur in enumerate(fr):
        yield frame_data(cur, NB.mc(cur, fr[i - 1]) if i > 0 else None, pred[i], mode[i], cost[i])


class Net(nn.Module):
    def __init__(self, nin):
        super().__init__()
        self.body = nn.Sequential(nn.Linear(nin, 256), nn.SiLU(), nn.Linear(256, 256), nn.SiLU(), nn.Linear(256, 128), nn.SiLU())
        self.odds = nn.Linear(128, NCLS)
        self.trust = nn.Linear(128, 1)

    def forward(self, x):
        h = self.body(x)
        return self.odds(h), self.trust(h)[:, 0]


def mix_bits(net, X, t, cd):
    """per-pixel mixture code length in bits (torch tensors on device)"""
    logits, z = net(X)
    lp_net = torch.log_softmax(logits, 1).gather(1, t[:, None])[:, 0] - (t == ESC).float() * ESCBITS * np.log(2.0)
    lp_d = -cd * np.log(2.0)
    lw, l1w = nn.functional.logsigmoid(z), nn.functional.logsigmoid(-z)
    return -torch.logaddexp(lw + lp_net, l1w + lp_d) / np.log(2.0)


if __name__ == '__main__':
    t0 = time.time()
    torch.manual_seed(1)
    rng = np.random.default_rng(1)
    Xs, Ts, Cs = [], [], []
    for name, path, n in TRAIN:
        for X, t, c in clip_iter(name, path, n):
            sel = rng.choice(len(t), size=4_000_000 // n, replace=False)
            Xs.append(X[sel]); Ts.append(t[sel]); Cs.append(c[sel])
        print('train %-12s %.0fs' % (name, time.time() - t0), flush=True)
    Xg = torch.from_numpy(np.concatenate(Xs)).to(dev)
    Tg = torch.from_numpy(np.concatenate(Ts)).to(dev)
    Cg = torch.from_numpy(np.concatenate(Cs)).to(dev)
    del Xs, Ts, Cs
    net = Net(Xg.shape[1]).to(dev)
    opt = torch.optim.Adam(net.parameters(), lr=2e-3)
    N = len(Tg)
    steps = EPOCHS * (N // 65536)
    sch = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=2e-3, total_steps=steps)
    for s in range(steps):
        i = torch.randint(0, N, (65536,), device=dev)
        loss = mix_bits(net, Xg[i].float(), Tg[i], Cg[i]).mean()
        opt.zero_grad(); loss.backward(); opt.step(); sch.step()
        if s % 2000 == 0:
            print('step %d/%d mixture %.4f bits/px vs dcxv %.4f (train batch) %.0fs'
                  % (s, steps, float(loss), float(Cg[i].mean()), time.time() - t0), flush=True)
    net.eval()
    tot_d = tot_m = 0.0
    for name, path, n in TEST:
        bd = bm = 0.0
        wsum = 0.0
        for X, t, c in clip_iter(name, path, n):
            with torch.no_grad():
                for k in range(0, len(t), 1 << 20):
                    Xb = torch.from_numpy(X[k:k + (1 << 20)].astype(np.float32)).to(dev)
                    tb = torch.from_numpy(t[k:k + (1 << 20)]).to(dev)
                    cb = torch.from_numpy(c[k:k + (1 << 20)]).to(dev)
                    bm += float(mix_bits(net, Xb, tb, cb).double().sum())
                    wsum += float(torch.sigmoid(net(Xb)[1]).double().sum())
            bd += float(c.astype(np.float64).sum())
        tot_d += bd; tot_m += bm
        print('test %-14s dcxv %.0f bytes | dcxv + complement network %.0f bytes (%+.2f%%) | mean trust in network %.2f'
              % (name, bd / 8, bm / 8, (bm - bd) / bd * 100, wsum / (n * H * W)), flush=True)
    print('ALL THREE: %+.2f%%   (step 1 best, neighbour-weighted mixing: -2.26%%)' % ((tot_m - tot_d) / tot_d * 100))
    torch.save(net.state_dict(), 'nn_comp.pt')
    print('done %.0fs' % (time.time() - t0))
