"""Where do dcxv's bits go in structured footage, and how much could a memory of the last X frames win?

Per 16x16 luma block of every frame t >= X (X = 8), using dcxv's real per-pixel costs (dumps, 1 slice):
  - SAD1     best motion-compensated SAD against frame t-1 (integer search +-16)
  - SADold   best over frames t-2 .. t-X (same search, each frame separately)
  - UNCOVERED  SADold < 0.6 * SAD1: an older frame holds the content much better -> what a long-term memory wins
  - BOUNDARY   not uncovered, and the block's best vector differs from a neighbour's by >= 2 px
  - OTHER      the rest (interiors of moving objects, still areas)
Estimated saving for UNCOVERED blocks: per pixel log2(SAD1 / SADold) bits (the error size shrinks by that factor;
for Laplace-like errors cost ~ log2 of the error size), capped at the block's real dcxv cost.
Args: X, then name=y4m=dumpprefix=frames ...
"""
import sys
import numpy as np

X = int(sys.argv[1])
R = 16
BS = 16


def lumas(path, n):
    f = open(path, 'rb')
    hdr = f.readline().decode().split()
    W = int([h for h in hdr if h[0] == 'W'][0][1:])
    H = int([h for h in hdr if h[0] == 'H'][0][1:])
    ten = any('p10' in h for h in hdr)
    bps = 2 if ten else 1
    out = []
    for i in range(n):
        f.readline()
        a = np.frombuffer(f.read(W * H * 3 // 2 * bps), dtype='<u2' if ten else np.uint8)
        out.append(a[:W * H].reshape(H, W).astype(np.int32))
    return out


def block_search(cur, ref):
    """best SAD and vector per block, integer full search +-R"""
    H, W = cur.shape
    bh, bw = H // BS, W // BS
    Hc, Wc = bh * BS, bw * BS
    c = cur[:Hc, :Wc]
    pad = np.pad(ref, R, mode='edge')
    best = np.full((bh, bw), np.iinfo(np.int64).max)
    vy = np.zeros((bh, bw), np.int32)
    vx = np.zeros((bh, bw), np.int32)
    for dy in range(-R, R + 1, 1):
        for dx in range(-R, R + 1, 1):
            s = np.abs(c - pad[R + dy:R + dy + Hc, R + dx:R + dx + Wc]).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
            better = s < best
            best = np.where(better, s, best)
            vy = np.where(better, dy, vy)
            vx = np.where(better, dx, vx)
    return best, vy, vx


print('%-11s | %-22s | %-22s | %-14s | %s' % ('clip', 'UNCOVERED: blocks, bits', 'BOUNDARY: blocks, bits', 'OTHER: bits', 'memory of last %d frames could save' % X))
for item in sys.argv[2:]:
    name, path, dump, n = item.split('=')
    n = int(n)
    Ys = lumas(path, n)
    H, W = Ys[0].shape
    cost = np.fromfile(dump + '.cost', dtype=np.float32).reshape(n, H, W).astype(np.float64)
    bh, bw = H // BS, W // BS
    tot = {'unc': [0, 0.0], 'bnd': [0, 0.0], 'oth': [0, 0.0]}
    save = 0.0
    allbits = 0.0
    for t in range(X, n):
        s1, vy, vx = block_search(Ys[t], Ys[t - 1])
        sold = np.full_like(s1, np.iinfo(np.int64).max)
        for k in range(2, X + 1):
            sk, _, _ = block_search(Ys[t], Ys[t - k])
            sold = np.minimum(sold, sk)
        bc = cost[t, :bh * BS, :bw * BS].reshape(bh, BS, bw, BS).sum(axis=(1, 3))
        allbits += float(bc.sum())
        unc = sold < 0.6 * s1
        dv = np.zeros((bh, bw), bool)
        for a, b in ((0, 1), (1, 0)):
            d = (np.abs(np.roll(vy, -a, 0) - vy) + np.abs(np.roll(vx, -b, 1) - vx)) >= 2 if (a, b) != (0, 0) else 0
            dv |= d
        bnd = dv & ~unc
        oth = ~unc & ~bnd
        for key, m in (('unc', unc), ('bnd', bnd), ('oth', oth)):
            tot[key][0] += int(m.sum())
            tot[key][1] += float(bc[m].sum())
        ratio = np.where(unc, np.log2(np.maximum(s1, 1) / np.maximum(sold, 1)), 0.0) * BS * BS
        save += float(np.minimum(ratio, bc)[unc].sum())
    nb = sum(v[0] for v in tot.values())
    print('%-11s | %5.1f%% blk  %5.1f%% bits | %5.1f%% blk  %5.1f%% bits | %5.1f%% bits   | ~%4.1f%% of the luma bits of these frames'
          % (name, 100 * tot['unc'][0] / nb, 100 * tot['unc'][1] / allbits, 100 * tot['bnd'][0] / nb, 100 * tot['bnd'][1] / allbits,
             100 * tot['oth'][1] / allbits, 100 * save / allbits), flush=True)
