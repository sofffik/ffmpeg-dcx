"""Stores float32 depth maps with dcx from NumPy and checks every bit. Makes its own small test scene.
usage: python examples/depth_numpy.py
Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)"""
import numpy as np
import dcx

y, x = np.mgrid[0:270, 0:480].astype(np.float32)
frames = []
for i in range(5):
    depth = 4 + 0.01 * y + 0.002 * x                                       # a floor
    ball = (x - 200 - 8 * i) ** 2 + (y - 120) ** 2 < 60 ** 2
    depth[ball] = 3 - np.sqrt(60 ** 2 - (x[ball] - 200 - 8 * i) ** 2 - (y[ball] - 120) ** 2) / 100   # a moving ball
    depth[:4] = np.inf                                                     # pixels without a measurement
    frames.append(depth.astype(np.float32))

raw = packed = 0
for d in frames:
    blob = dcx.encode_depth(d)
    back = dcx.decode_depth(blob, d.shape[1], d.shape[0])
    assert back.tobytes() == d.tobytes(), "different"
    raw += d.nbytes; packed += len(blob)
print("EXACT: %d frames, %d -> %d bytes" % (len(frames), raw, packed))
