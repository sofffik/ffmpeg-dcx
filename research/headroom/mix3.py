"""Step 1: mix three opinions per pixel -- dcxv's counts, a Laplace bell curve around dcxv's guess, the network.

Every model gives the probability of the TRUE value of each luma pixel (2^-cost). Mixing weights per pixel come
only from the costs each model had on the four causal neighbours (L, T, TL, TR): w_k ~ 2^(-beta * mean cost),
so a decoder can compute the same weights. Exact code length = -log2(sum_k w_k p_k).
Laplace: centred on dcxv's own prediction, width = a * (mean |dcxv error| of the 4 causal neighbours) + b, with
a, b fitted on the TRAINING clip park_joy only. Test clips: riverbed, pedestrian, ed1000 (8 frames each).
"""
import numpy as np

W, H = 1920, 1080


def Yplanes(path, n, skip=0):
    f = open(path, 'rb'); f.readline()
    out = []
    for i in range(skip + n):
        f.readline()
        a = np.frombuffer(f.read(W * H * 3 // 2), dtype=np.uint8)
        if i >= skip:
            out.append(a[:W * H].reshape(H, W).astype(np.int32))
    return np.stack(out)


def nbmean(c):
    p = np.pad(c, ((0, 0), (1, 1), (1, 1)), mode='edge')
    return (p[:, 1:-1, :-2] + p[:, :-2, 1:-1] + p[:, :-2, :-2] + p[:, :-2, 2:]) / 4.0


def laplace_cost(Y, pred, a, b):
    r = (Y - pred).astype(np.float64)
    w = a * nbmean(np.abs(r)) + b
    cdf = lambda t: np.where(t < 0, 0.5 * np.exp(t / w), 1 - 0.5 * np.exp(-t / w))
    p = cdf(r + 0.5) - cdf(r - 0.5)
    return -np.log2(np.maximum(p, 2.0 ** -30))


def mix(costs, beta):
    nb = np.stack([nbmean(c) for c in costs])                 # (K, F, H, W)
    lw = -beta * nb
    lw -= lw.max(axis=0, keepdims=True)
    w = np.exp2(lw)
    w /= w.sum(axis=0, keepdims=True)
    p = (w * np.exp2(-np.stack(costs))).sum(axis=0)
    return float(-np.log2(np.maximum(p, 1e-300)).sum())


if __name__ == '__main__':
    tr = 'dump2/tr_parkjoy'
    Yt = Yplanes('../derf/park_joy_1080p50.y4m', 12)
    pt = np.fromfile(tr + '.pred', dtype=np.int16).reshape(12, H, W).astype(np.int32)
    best = min((laplace_cost(Yt[:4], pt[:4], a, b).sum(), a, b) for a in (0.6, 0.8, 1.0, 1.2) for b in (0.3, 0.6, 1.0))
    a, b = best[1], best[2]
    print('Laplace width rule from park_joy: a=%.1f b=%.1f' % (a, b))
    clips = {'riverbed': '../long/riverbed_1080p25.y4m', 'pedestrian': '../derf/pedestrian_area_1080p25.y4m', 'ed1000': '../ed/ed_f1000.y4m'}
    rows = ['dcxv alone', 'curve alone', 'network alone', 'dcxv + curve', 'dcxv + network', 'dcxv + curve + network']
    tot = {}
    out = {}
    for name, path in clips.items():
        Y = Yplanes(path, 8)
        cd = np.fromfile('dump2/te_%s.cost' % name, dtype=np.float32).reshape(8, H, W).astype(np.float64)
        pd = np.fromfile('dump2/te_%s.pred' % name, dtype=np.int16).reshape(8, H, W).astype(np.int32)
        cn = np.fromfile('dump/nn_%s.f32' % name, dtype=np.float32).reshape(8, H, W).astype(np.float64)
        cl = laplace_cost(Y, pd, a, b)
        r = {'dcxv alone': cd.sum(), 'curve alone': cl.sum(), 'network alone': cn.sum()}
        for beta in (1.0, 2.0):
            r['dcxv + curve b%g' % beta] = mix([cd, cl], beta)
            r['dcxv + network b%g' % beta] = mix([cd, cn], beta)
            r['dcxv + curve + network b%g' % beta] = mix([cd, cl, cn], beta)
        out[name] = r
        for k, v in r.items():
            tot[k] = tot.get(k, 0.0) + v
    out['ALL THREE'] = tot
    keys = list(tot.keys())
    print('%-30s' % 'size vs dcxv alone' + ''.join('%13s' % n for n in out))
    for k in keys:
        print('%-30s' % k + ''.join('%+12.2f%%' % ((out[n][k] - out[n]['dcxv alone']) / out[n]['dcxv alone'] * 100) for n in out))
