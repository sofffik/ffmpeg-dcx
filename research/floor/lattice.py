"""GATE for the lossy-origin idea: does the quantiser lattice survive into the decoded pixels?

The JPEG-XL trick (~20 % on lossless JPEG) works because a JPEG's decode path is DCT -> dequantise
-> IDCT, with no prediction and no loop filter, so the transform coefficients of the decoded pixels
still sit on multiples of the quantisation step. If that comb structure is still visible in a decoded
VIDEO frame, the same trick can be carried into dcxv. If it is smeared out, the idea collapses to
ordinary transform-domain residual coding.

Measured on the forward DCT of the decoded luma, over the coding grid:
  d(q) = mean |c - q*round(c/q)| / q    distance to the nearest multiple of q, in units of q
A perfect lattice gives d -> 0. Values with no lattice at all give d -> 0.25 (uniform between teeth).
q is searched over a sane range only, and a candidate must leave at least 4 distinct levels occupied,
so the trivial "q bigger than the data" solution cannot win.

GATE (pre-registered here, before looking at the video results): the lattice counts as RECOVERABLE if
the best d(q) <= 0.15 on at least half of the mid-frequency coefficient positions. MJPEG is the
positive control -- if MJPEG does not pass, the measurement itself is wrong.
"""
import sys
import os
import numpy as np

GATE_D = 0.15
MINLEVELS = 4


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


def best_lattice(c):
    """smallest distance-to-lattice over a sane range of steps; returns (d, q)"""
    c = c.ravel()
    s = c.std()
    if s < 1e-6:
        return 1.0, 0.0
    best = (1.0, 0.0)
    for q in np.arange(1.0, max(2.0, 3.0 * s), 0.25):
        r = c / q
        lv = np.rint(r)
        if len(np.unique(lv)) < MINLEVELS:
            continue
        d = float(np.mean(np.abs(r - lv)))
        if d < best[0]:
            best = (d, float(q))
    return best


def analyse(path, N, label, nframes=4):
    W, H, Ys = read_y4m(path, nframes)
    ds = []
    qs = []
    for Y in Ys[:nframes]:
        C = blocks_dct(Y, N)
        for u in range(N):
            for v in range(N):
                if u + v < 1 or u + v > N:        # mid frequencies only; skip DC and the far corner
                    continue
                d, q = best_lattice(C[:, :, u, v])
                ds.append(d)
                qs.append(q)
    ds = np.array(ds)
    frac = float((ds <= GATE_D).mean())
    print('  %-26s DCT %dx%d   median d %.3f   best d %.3f   positions passing %.0f %%   %s'
          % (label, N, N, float(np.median(ds)), float(ds.min()), frac * 100,
             'LATTICE RECOVERABLE' if frac >= 0.5 else 'no usable lattice'))
    return frac


if __name__ == '__main__':
    L = sys.argv[1]
    print('GATE: best d(q) <= %.2f on >= 50 %% of mid-frequency positions' % GATE_D)
    print('')
    print(' POSITIVE CONTROLS (no prediction, no loop filter -- the JPEG case)')
    analyse(os.path.join(L, 'dec_a_mjpeg_q5.y4m'), 8, 'MJPEG q5 (high quality)')
    analyse(os.path.join(L, 'dec_a_mjpeg_q12.y4m'), 8, 'MJPEG q12 (lower quality)')
    print('')
    print(' VIDEO (H.264 -- transform is applied to the PREDICTION RESIDUAL, not the pixels)')
    analyse(os.path.join(L, 'dec_b_h264_intra_nodb.y4m'), 4, 'H.264 intra, deblock OFF')
    analyse(os.path.join(L, 'dec_c_h264_intra_db.y4m'), 4, 'H.264 intra, deblock ON')
    analyse(os.path.join(L, 'dec_d_h264_normal.y4m'), 4, 'H.264 normal (inter+deblock)')
    print('')
    print(' NEGATIVE CONTROL (never lossy -- must NOT show a lattice)')
    analyse(os.path.join(L, 'clean.y4m'), 8, 'clean source, 8x8')
    analyse(os.path.join(L, 'clean.y4m'), 4, 'clean source, 4x4')
