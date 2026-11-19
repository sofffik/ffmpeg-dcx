"""Is dcxv's colour-plane motion the weak spot, and what would fixing it be worth?

Real-encoder split (dcxv vs x264 veryslow, P-frames): on clips with real motion dcxv does far worse on
the colour planes than on brightness (Elephants Dream pan: colour +22 %, brightness +5.5 %).

dcxv searches every plane on its own: on a 4:2:0 colour plane a 16x16 block covers 32x32 picture
pixels, and half a colour sample is a whole picture pixel. x264 instead reuses the brightness vector
for colour, on blocks covering the same picture area, at 1/8 colour-sample precision.

Colour planes (U and V), residual + vector bits, dcxv's context model, prequential cost:
  A  today: own search, 16x16 colour blocks, half-sample, own vectors coded
  B  reuse the brightness vectors: 8x8 colour blocks, quarter-sample, NO colour vectors coded
  C  own search, 8x8 colour blocks, half-sample, own vectors coded
"""
import sys
import os
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qpel as Q


def read_yuv(path, maxf):
    f = open(path, 'rb')
    hdr = f.readline().decode('ascii').split()
    W = H = 0
    for p in hdr[1:]:
        if p[0] == 'W':
            W = int(p[1:])
        elif p[0] == 'H':
            H = int(p[1:])
    cw, ch = W // 2, H // 2
    ysz, csz = W * H, cw * ch
    fr = []
    while len(fr) < maxf:
        line = f.readline()
        if not line.startswith(b'FRAME'):
            break
        buf = f.read(ysz + 2 * csz)
        if len(buf) < ysz + 2 * csz:
            break
        a = np.frombuffer(buf, dtype=np.uint8)
        fr.append((a[:ysz].reshape(H, W).astype(np.int32),
                   a[ysz:ysz + csz].reshape(ch, cw).astype(np.int32),
                   a[ysz + csz:].reshape(ch, cw).astype(np.int32)))
    f.close()
    return W, H, fr


def own_search(cur, ref, Hc, Wc, bs):
    Q.BS = bs
    my, mx = Q.int_search(cur, ref, Hc, Wc)
    G4 = Q.up4(Q.up2(ref, False))
    qy, qx = Q.refine(cur, G4, Hc, Wc, 4 * my, 4 * mx, 2)
    P = Q.gather(G4, Hc, Wc, Q.full(qy), Q.full(qx))
    return P, qy, qx, G4


def run_clip(path, nframes):
    W, H, fr = read_yuv(path, nframes)
    LH, LW = (H // 32) * 32, (W // 32) * 32      # brightness area that maps onto whole colour blocks
    CH, CW = LH // 2, LW // 2
    npx = float((CH - 1) * (CW - 2)) * 2
    acc = {'A': 0.0, 'B': 0.0, 'C': 0.0}
    nf = 0
    for t in range(1, len(fr)):
        Yc, Uc, Vc = fr[t]
        Yr, Ur, Vr = fr[t - 1]
        _, ly, lx, _ = own_search(Yc[:LH, :LW], Yr, LH, LW, 16)       # brightness vectors, half-pel
        for cur, ref in ((Uc[:CH, :CW], Ur), (Vc[:CH, :CW], Vr)):
            P, qy, qx, G4 = own_search(cur, ref, CH, CW, 16)
            acc['A'] += Q.res_bits(cur, P) + Q.mv_bits(qy, qx)
            Q.BS = 8
            PB = Q.gather(G4, CH, CW, Q.full(ly // 2), Q.full(lx // 2))
            acc['B'] += Q.res_bits(cur, PB)
            P, qy, qx, _ = own_search(cur, ref, CH, CW, 8)
            acc['C'] += Q.res_bits(cur, P) + Q.mv_bits(qy, qx)
        nf += 1
    a = acc['A'] / nf / npx
    print('%-26s  A today %.4f b/sample   B brightness vectors %+6.2f%%   C own 8x8 search %+6.2f%%'
          % (os.path.basename(path)[:-4], a, (acc['B'] - acc['A']) / acc['A'] * 100,
             (acc['C'] - acc['A']) / acc['A'] * 100))
    sys.stdout.flush()


if __name__ == '__main__':
    for p in sys.argv[2:]:
        run_clip(p, int(sys.argv[1]))
