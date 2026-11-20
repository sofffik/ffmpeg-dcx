"""Which referee should combine dcxv and the network? Exact code lengths from both models' per-pixel costs.

Inputs: dump/dcxv_<clip>.f32 and dump/nn_<clip>.f32, 8 luma frames 1920x1080 each, cost in bits per pixel
(the probability each model gave the true value is 2^-cost). Side information of dcxv (block modes and
vectors, <0.5 % of its bits) is not in the dumps and is left out for both.

  per clip     smaller total, 1 flag
  per frame    smaller per frame, 1 bit per frame
  per block    smaller per 16x16 block; flags charged at their empirical entropy (an adaptive coder gets that)
  mixing       p = w * p_net + (1 - w) * p_dcxv for every pixel; w from the costs both models had on the four
               causal neighbours (L, T, TL, TR), w = s_net / (s_net + s_dcxv), s = 2^(-beta * mean neighbour cost).
               Exact code length -log2(p); a decoder can compute the same w. beta scanned 0.5 / 1 / 2.
"""
import numpy as np

W, H, NF = 1920, 1080, 8
B = 16


def ent(p):
    p = min(max(p, 1e-12), 1 - 1e-12)
    return -(p * np.log2(p) + (1 - p) * np.log2(1 - p))


def mix_bits(d, n, beta):
    """exact mixture code length for one frame (arrays H x W)"""
    def nb(c):
        p = np.pad(c, 1, mode='edge')
        return (p[1:-1, :-2] + p[:-2, 1:-1] + p[:-2, :-2] + p[:-2, 2:]) / 4.0
    md, mn = nb(d), nb(n)
    # weights in the log domain for stability: w_net = 1 / (1 + 2^(beta * (mn - md)))
    z = np.clip(beta * (mn - md), -60, 60)
    w = 1.0 / (1.0 + np.exp2(z))
    p = w * np.exp2(-n.astype(np.float64)) + (1 - w) * np.exp2(-d.astype(np.float64))
    return float(-np.log2(np.maximum(p, 1e-300)).sum())


tot = {}
print('%-11s %10s %10s | %9s %9s %9s %12s %12s %12s' % ('clip (MB)', 'dcxv', 'network', 'per clip', 'per frame', 'per block',
                                                      'mix beta .5', 'mix beta 1', 'mix beta 2'))
for name in ('riverbed', 'pedestrian', 'ed1000'):
    d = np.fromfile('dump/dcxv_%s.f32' % name, dtype=np.float32).reshape(NF, H, W)
    n = np.fromfile('dump/nn_%s.f32' % name, dtype=np.float32).reshape(NF, H, W)
    D, N = float(d.sum()), float(n.sum())
    clip = min(D, N) + 1
    frame = sum(min(float(d[i].sum()), float(n[i].sum())) + 1 for i in range(NF))
    hb, wb = H // B, W // B
    db = d[:, :hb * B, :wb * B].reshape(NF, hb, B, wb, B).sum(axis=(2, 4))
    nbk = n[:, :hb * B, :wb * B].reshape(NF, hb, B, wb, B).sum(axis=(2, 4))
    pick = nbk < db
    rest = float(d[:, hb * B:, :].sum() + d[:, :hb * B, wb * B:].sum())       # edge strips: dcxv
    block = float(np.minimum(db, nbk).sum()) + rest + ent(pick.mean()) * pick.size
    mixes = [sum(mix_bits(d[i], n[i], b) for i in range(NF)) for b in (0.5, 1.0, 2.0)]
    r = [D, N, clip, frame, block] + mixes
    for k, v in zip(('D', 'N', 'clip', 'frame', 'block', 'm05', 'm1', 'm2'), r):
        tot[k] = tot.get(k, 0.0) + v
    print('%-11s %10.3f %+9.1f%% | %+8.1f%% %+8.1f%% %+8.1f%% %+11.1f%% %+11.1f%% %+11.1f%%   (net wins %.0f%% of blocks)'
          % (name, D / 8e6, (N - D) / D * 100, (clip - D) / D * 100, (frame - D) / D * 100, (block - D) / D * 100,
             (mixes[0] - D) / D * 100, (mixes[1] - D) / D * 100, (mixes[2] - D) / D * 100, 100 * pick.mean()))
D = tot['D']
print('%-11s %10.3f %+9.1f%% | %+8.1f%% %+8.1f%% %+8.1f%% %+11.1f%% %+11.1f%% %+11.1f%%' % (
    'ALL THREE', D / 8e6, (tot['N'] - D) / D * 100, (tot['clip'] - D) / D * 100, (tot['frame'] - D) / D * 100,
    (tot['block'] - D) / D * 100, (tot['m05'] - D) / D * 100, (tot['m1'] - D) / D * 100, (tot['m2'] - D) / D * 100))
print('(all percentages are size versus dcxv alone; negative = smaller)')
