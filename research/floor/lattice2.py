"""GATE (v2) for the lossy-origin idea: does the quantiser lattice survive into the decoded pixels?

v1 was VACUOUS: its statistic (mean distance to the nearest multiple of q) passed the clean,
never-compressed source as well, because a large enough q puts almost all the mass on level 0 and
drives the distance to zero. Discarded.

v2 uses the standard lattice test, the empirical characteristic function:
    S(q) = | mean( exp(2*pi*i*c/q) ) |
S -> 1 when the values c sit on multiples of q, S -> 0 when they are continuous. The trivial large-q
solution is excluded by searching only q <= std(c): a lattice coarser than the spread of the data is
not a lattice. The clean source is carried through the whole measurement as the null.

GATE: the lattice counts as RECOVERABLE if median S over mid-frequency positions is >= 0.50 AND at
least double the clean source's S measured the same way.
"""
import sys
import os
import numpy as np

GATE_S = 0.50


def read_y4m(path, maxf):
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
    cw, ch = (W // 2, H // 2) if C.startswith('420') else ((W // 2, H) if C.startswith('422') else (W, H))
    ysz = W * H
    fsz = ysz + 2 * cw * ch
    Ys = []
    while len(Ys) < maxf:
        line = f.readline()
        if not line.startswith(b'FRAME'):
            break
        buf = f.read(fsz)
        if len(buf) < fsz:
            break
        Ys.append(np.frombuffer(buf, dtype=np.uint8)[:ysz].reshape(H, W).astype(np.float64))
    f.close()
    return W, H, Ys


def dctmat(N):
    k = np.arange(N)
    M = np.cos(np.pi * (2 * k[None, :] + 1) * k[:, None] / (2.0 * N))
    M *= np.sqrt(2.0 / N)
    M[0] *= np.sqrt(0.5)
    return M


def blocks_dct(Y, N):
    H, W = Y.shape
    bh, bw = H // N, W // N
    B = Y[:bh * N, :bw * N].reshape(bh, N, bw, N).transpose(0, 2, 1, 3)
    M = dctmat(N)
    return np.einsum('ij,abjk,lk->abil', M, B, M)


def lattice_strength(c):
    """max over q <= std(c) of the characteristic-function magnitude; returns (S, q)"""
    c = c.ravel()
    s = float(c.std())
    if s < 1.0:
        return 0.0, 0.0
    qs = np.arange(1.0, s, 0.05)
    if qs.size == 0:
        return 0.0, 0.0
    best = (0.0, 0.0)
    for q in qs:
        v = float(np.abs(np.mean(np.exp(2j * np.pi * c / q))))
        if v > best[0]:
            best = (v, float(q))
    return best


def analyse(path, N, label, nframes=3):
    W, H, Ys = read_y4m(path, nframes)
    Ss = []
    Qs = []
    for Y in Ys[:nframes]:
        C = blocks_dct(Y, N)
        for u in range(N):
            for v in range(N):
                if u + v < 1 or u + v > N:
                    continue
                S, q = lattice_strength(C[:, :, u, v])
                Ss.append(S)
                Qs.append(q)
    Ss = np.array(Ss)
    med = float(np.median(Ss))
    print('  %-30s DCT %dx%d  median S %.3f  max S %.3f  typical step %.1f'
          % (label, N, N, med, float(Ss.max()), float(np.median(Qs))))
    return med


if __name__ == '__main__':
    L = sys.argv[1]
    print('Lattice strength S: 1.0 = values sit exactly on multiples of a step, 0.0 = continuous.')
    print('GATE: median S >= %.2f AND at least 2x the clean source measured the same way.' % GATE_S)
    print('')
    print(' NULL -- clean source, never lossy (this is what "no lattice" looks like)')
    n8 = analyse(os.path.join(L, 'clean.y4m'), 8, 'clean source')
    n4 = analyse(os.path.join(L, 'clean.y4m'), 4, 'clean source')
    print('')
    print(' POSITIVE CONTROL -- JPEG family: no prediction, no loop filter')
    a1 = analyse(os.path.join(L, 'dec_a_mjpeg_q5.y4m'), 8, 'MJPEG q5 (high quality)')
    a2 = analyse(os.path.join(L, 'dec_a_mjpeg_q12.y4m'), 8, 'MJPEG q12 (lower quality)')
    print('')
    print(' VIDEO -- H.264 transforms the PREDICTION RESIDUAL, not the pixels')
    b = analyse(os.path.join(L, 'dec_b_h264_intra_nodb.y4m'), 4, 'H.264 intra, deblock OFF')
    c = analyse(os.path.join(L, 'dec_c_h264_intra_db.y4m'), 4, 'H.264 intra, deblock ON')
    d = analyse(os.path.join(L, 'dec_d_h264_normal.y4m'), 4, 'H.264 normal (inter+deblock)')
    print('')
    print(' VERDICT')
    for name, v, null in (('MJPEG q5', a1, n8), ('MJPEG q12', a2, n8),
                          ('H.264 intra no-deblock', b, n4), ('H.264 intra deblock', c, n4),
                          ('H.264 normal', d, n4)):
        ok = (v >= GATE_S) and (v >= 2 * null)
        print('  %-26s S %.3f  vs null %.3f   %s' % (name, v, null, 'PASS' if ok else 'FAIL'))
