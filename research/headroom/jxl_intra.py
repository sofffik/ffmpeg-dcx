"""How much room is left in dcxv's within-frame (spatial) coder? JPEG-XL lossless on the same frames.

Each Y, U, V plane of each frame is coded on its own as a lossless greyscale JPEG-XL image (8- or 10-bit),
and checked bit-exact after decoding. Sizes are summed per clip. Args: nframes, effort, y4m files...
"""
import sys
import time
import numpy as np
import imagecodecs

nfr, effort = int(sys.argv[1]), int(sys.argv[2])
for path in sys.argv[3:]:
    f = open(path, 'rb')
    hdr = f.readline().decode('ascii').split()
    W = int([h for h in hdr if h[0] == 'W'][0][1:])
    H = int([h for h in hdr if h[0] == 'H'][0][1:])
    ten = any('p10' in h for h in hdr)
    bps = 2 if ten else 1
    ysz, csz = W * H, (W // 2) * (H // 2)
    total, ok, t0 = 0, True, time.time()
    for i in range(nfr):
        if not f.readline().startswith(b'FRAME'):
            break
        a = np.frombuffer(f.read((ysz + 2 * csz) * bps), dtype='<u2' if ten else np.uint8)
        planes = [a[:ysz].reshape(H, W), a[ysz:ysz + csz].reshape(H // 2, W // 2), a[ysz + csz:].reshape(H // 2, W // 2)]
        for P in planes:
            P = np.ascontiguousarray(P)
            b = imagecodecs.jpegxl_encode(P, lossless=True, effort=effort, bitspersample=10 if ten else 8)
            total += len(b)
            back = imagecodecs.jpegxl_decode(b)
            ok = ok and np.array_equal(back.reshape(P.shape).astype(P.dtype), P)
    f.close()
    name = path.replace(chr(92), '/').split('/')[-1].split('_')[0]
    print('%s %d %s %.1f' % (name, total, 'ok' if ok else 'NOT-LOSSLESS', time.time() - t0))
    sys.stdout.flush()
