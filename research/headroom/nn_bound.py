"""Upper bound for a neural approach: the code length of a learned per-pixel model on held-out clips.

For every luma pixel the network sees what a decoder would already have: 10 causal neighbours of the current
frame and a 3x3 patch of the motion-compensated previous frame (16x16 blocks, +-8 px, half-pixel, the same
search dcxv uses). It outputs a probability for every residual value r = pixel - MED(L, T, TL) in [-64, 64]
plus one escape class (escape then costs log2(511) bits). The code length is the exact cross-entropy in bits,
i.e. what an arithmetic coder driven by this network would write. Frame 0 of each clip gets no previous frame.

PRE-REGISTERED (before any number): trained only on TRAIN clips, scored once on TEST clips; reported against
dcxv's real luma bytes on the same frames (ffmpeg build, -g 250, 1 slice, grey input).
Args: device, epochs, out-json.
"""
import sys
import os
import json
import time
import numpy as np
import torch
import torch.nn as nn

dev = sys.argv[1]
EPOCHS = int(sys.argv[2])
OUT = sys.argv[3]
SP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TRAIN = [('crowd_run', SP + '/long/crowd_run_1080p50.y4m', 0, 16), ('sunflower', SP + '/derf/sunflower_1080p25.y4m', 0, 12),
         ('ed480', SP + '/ed/ed_f480.y4m', 0, 16), ('park_joy', SP + '/derf/park_joy_1080p50.y4m', 0, 12)]
TEST = [('riverbed', SP + '/long/riverbed_1080p25.y4m', 0, 8), ('pedestrian', SP + '/derf/pedestrian_area_1080p25.y4m', 0, 8),
        ('ed1000', SP + '/ed/ed_f1000.y4m', 0, 8), ('crowd_late', SP + '/long/crowd_run_1080p50.y4m', 40, 8)]
K = 64
NCLS = 2 * K + 2
ESC = NCLS - 1
ESCBITS = float(np.log2(511.0))
R, BS = 8, 16
ROWPAR = os.environ.get('ROWPAR') == '1'   # 1: no current-row inputs, so a whole row decodes in parallel


def frames(path, skip, n):
    f = open(path, 'rb')
    hdr = f.readline().decode().split()
    W = int([h for h in hdr if h[0] == 'W'][0][1:])
    H = int([h for h in hdr if h[0] == 'H'][0][1:])
    fs = W * H * 3 // 2
    out = []
    for i in range(skip + n):
        if not f.readline().startswith(b'FRAME'):
            break
        a = np.frombuffer(f.read(fs), dtype=np.uint8)
        if i >= skip:
            out.append(a[:W * H].reshape(H, W).astype(np.int32))
    return out


def mc(cur, ref):
    """integer full search +-R then half-pixel refinement per 16x16 block, bilinear like dcxv"""
    H, W = cur.shape
    bh, bw = H // BS, W // BS
    Hc, Wc = bh * BS, bw * BS
    P = R + 2
    pad = np.pad(ref, P, mode='edge')
    c = cur[:Hc, :Wc]
    n = 2 * R + 1
    sads = np.empty((n * n, bh, bw), dtype=np.int64)
    for dy in range(-R, R + 1):
        for dx in range(-R, R + 1):
            sh = pad[P + dy:P + dy + Hc, P + dx:P + dx + Wc]
            sads[(dy + R) * n + dx + R] = np.abs(c - sh).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
    idx = sads.argmin(axis=0)
    fy = np.repeat(np.repeat(idx // n - R, BS, 0), BS, 1)
    fx = np.repeat(np.repeat(idx % n - R, BS, 0), BS, 1)
    ys = np.arange(Hc)[:, None] + fy + P
    xs = np.arange(Wc)[None, :] + fx + P
    G = {(a, b): pad[ys + a, xs + b] for a in (-1, 0, 1) for b in (-1, 0, 1)}
    A = G[(0, 0)]
    cand = [A, (A + G[(0, 1)] + 1) >> 1, (A + G[(0, -1)] + 1) >> 1, (A + G[(1, 0)] + 1) >> 1, (A + G[(-1, 0)] + 1) >> 1,
            (A + G[(0, 1)] + G[(1, 0)] + G[(1, 1)] + 2) >> 2, (A + G[(0, -1)] + G[(1, 0)] + G[(1, -1)] + 2) >> 2,
            (A + G[(0, 1)] + G[(-1, 0)] + G[(-1, 1)] + 2) >> 2, (A + G[(0, -1)] + G[(-1, 0)] + G[(-1, -1)] + 2) >> 2]
    st = np.stack(cand)
    s2 = np.abs(c[None] - st).reshape(9, bh, BS, bw, BS).sum(axis=(2, 4))
    k = np.repeat(np.repeat(s2.argmin(axis=0), BS, 0), BS, 1)
    pred = np.take_along_axis(st, k[None], 0)[0]
    out = np.pad(pred, ((0, H - Hc), (0, W - Wc)), mode='edge')
    return out


def feats(cur, mcp):
    """features (N, 19) as float16 and targets (N,) for every pixel of one frame"""
    H, W = cur.shape
    p = np.pad(cur, 2, mode='edge')
    g = lambda dy, dx: p[2 + dy:2 + dy + H, 2 + dx:2 + dx + W]
    L, T, TL, TR, LL, TT = g(0, -1), g(-1, 0), g(-1, -1), g(-1, 1), g(0, -2), g(-2, 0)
    TLL, TRR, TTL, TTR = g(-1, -2), g(-1, 2), g(-2, -1), g(-2, 1)
    mx, mn = np.maximum(L, T), np.minimum(L, T)
    med = np.where(TL >= mx, mn, np.where(TL <= mn, mx, L + T - TL))
    nb = [L, T, TL, TR, LL, TT, TLL, TRR, TTL, TTR]
    if ROWPAR:                       # base = the pixel above (or the motion-compensated value); no L, LL
        med = T.copy() if mcp is None else mcp.copy()
        nb = [T, T, TL, TR, T, TT, TLL, TRR, TTL, TTR]
        if mcp is not None:          # previous-frame patch only from rows above and the current position
            q = np.pad(mcp, 1, mode='edge')
            mp_rows = [q[1 + dy:1 + dy + H, 1 + dx:1 + dx + W] for dy in (-1, 0, 1) for dx in (-1, 0, 1)]
    if mcp is None:
        mp = [med] * 9
        has = np.zeros_like(med)
    else:
        q = np.pad(mcp, 1, mode='edge')
        mp = [q[1 + dy:1 + dy + H, 1 + dx:1 + dx + W] for dy in (-1, 0, 1) for dx in (-1, 0, 1)]
        has = np.ones_like(med)
    F = np.stack([(v - med) for v in nb + mp] + [has * 32], axis=-1).reshape(-1, 20).astype(np.float32) / 32.0
    r = (cur - med).reshape(-1)
    t = np.clip(r, -K, K) + K
    t[np.abs(r) > K] = ESC
    return F.astype(np.float16), t.astype(np.int64)


def clip_iter(path, skip, n):
    """yields (features, targets) one frame at a time (keeps memory low)"""
    fr = frames(path, skip, n)
    for i, cur in enumerate(fr):
        yield feats(cur, mc(cur, fr[i - 1]) if i > 0 else None)


class Net(nn.Module):
    def __init__(self):
        super().__init__()
        self.f = nn.Sequential(nn.Linear(20, 256), nn.SiLU(), nn.Linear(256, 256), nn.SiLU(),
                               nn.Linear(256, 128), nn.SiLU(), nn.Linear(128, NCLS))

    def forward(self, x):
        return self.f(x)


def bits_map(net, F, t):
    """per-pixel cost in bits (float32 array)"""
    net.eval()
    out = []
    with torch.no_grad():
        for i in range(0, len(t), 1 << 20):
            x = torch.from_numpy(F[i:i + (1 << 20)].astype(np.float32)).to(dev)
            y = torch.from_numpy(t[i:i + (1 << 20)]).to(dev)
            lp = torch.log_softmax(net(x), dim=1).gather(1, y[:, None])[:, 0]
            out.append((-lp / np.log(2.0) + (y == ESC).float() * ESCBITS).float().cpu().numpy())
    return np.concatenate(out)


def bits(net, F, t):
    net.eval()
    tot = 0.0
    with torch.no_grad():
        for i in range(0, len(t), 1 << 20):
            x = torch.from_numpy(F[i:i + (1 << 20)].astype(np.float32)).to(dev)
            y = torch.from_numpy(t[i:i + (1 << 20)]).to(dev)
            lp = torch.log_softmax(net(x), dim=1).gather(1, y[:, None])[:, 0]
            b = -lp / np.log(2.0) + (y == ESC).float() * ESCBITS
            tot += float(b.sum())
    return tot


if __name__ == '__main__':
    t0 = time.time()
    torch.manual_seed(1)
    rng = np.random.default_rng(1)
    TF, TT = [], []
    for name, path, skip, n in TRAIN:
        per = 6_000_000 // n
        for F, t in clip_iter(path, skip, n):
            sel = rng.choice(len(t), size=min(len(t), per), replace=False)
            TF.append(F[sel])
            TT.append(t[sel])
        print('train %-10s %d frames, %.0fs' % (name, n, time.time() - t0), flush=True)
    TF = np.concatenate(TF)
    TT = np.concatenate(TT)
    print('training samples %d' % len(TT), flush=True)
    net = Net().to(dev)
    opt = torch.optim.Adam(net.parameters(), lr=2e-3)
    N = len(TT)
    steps = EPOCHS * (N // 65536)
    sched = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=2e-3, total_steps=steps)
    Xg = torch.from_numpy(TF).to(dev)
    Yg = torch.from_numpy(TT).to(dev)
    net.train()
    for s in range(steps):
        idx = torch.randint(0, N, (65536,), device=dev)
        loss = nn.functional.cross_entropy(net(Xg[idx].float()), Yg[idx])
        opt.zero_grad()
        loss.backward()
        opt.step()
        sched.step()
        if s % 2000 == 0:
            print('step %d/%d loss %.4f bits/px (train batch) %.0fs' % (s, steps, float(loss) / np.log(2.0), time.time() - t0), flush=True)
    res = {}
    for name, path, skip, n in TEST:
        b, k, npx = 0.0, 0, 0
        dumpf = open(os.path.join(os.path.dirname(OUT) or '.', 'dump', 'nn_%s.f32' % name), 'wb') if os.environ.get('DUMP') == '1' else None
        for F, t in clip_iter(path, skip, n):
            if dumpf:
                m = bits_map(net, F, t)
                m.tofile(dumpf)
                b += float(m.astype(np.float64).sum())
            else:
                b += bits(net, F, t)
            k += 1
            npx = len(t)
        res[name] = {'frames': k, 'nn_bytes': b / 8.0, 'skip': skip, 'path': path}
        print('test %-10s %d frames: network %.0f bytes (%.3f bits/px)' % (name, k, b / 8.0, b / (k * npx)), flush=True)
    json.dump(res, open(OUT, 'w'), indent=1)
    torch.save(net.state_dict(), OUT + '.pt')
    print('done %.0fs' % (time.time() - t0))
