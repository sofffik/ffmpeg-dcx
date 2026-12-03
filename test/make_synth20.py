#!/usr/bin/env python3
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
"""Synthetic depth test clip for the dcx tests: 20 float32 depth frames, 960x540, written as raw grayf32le.
A rendered scene (ground plane, walls, a ramp, spheres and boxes, far background) seen by a moving camera:
smooth surfaces with full float32 mantissas, occlusion edges, a far-plane value, and the special values the
codec must keep exactly (NaN, -0.0, +-inf). No recorded data is used.
usage: python test/make_synth20.py out.raw   then   ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i out.raw -c:v dcx test/synth20.mp4"""
import sys
import numpy as np

W, H, N, FAR = 960, 540, 20, 1000.0


def frame(t):
    cam = np.array([0.15 * t, 1.6 + 0.01 * t, -0.08 * t])                       # camera moves right, forward, slightly up
    yaw = 0.004 * t
    v, u = np.mgrid[0:H, 0:W].astype(np.float64)
    x = (u + 0.5 - W / 2) / (W / 2) * np.tan(np.radians(45)); y = -(v + 0.5 - H / 2) / (W / 2) * np.tan(np.radians(45))
    dx, dy, dz = x * np.cos(yaw) + np.sin(yaw), y, -x * np.sin(yaw) + np.cos(yaw)
    n = np.sqrt(dx * dx + dy * dy + dz * dz); dx, dy, dz = dx / n, dy / n, dz / n
    best = np.full((H, W), np.inf)

    def take(tt):
        np.minimum(best, np.where((tt > 1e-6) & np.isfinite(tt), tt, np.inf), out=best)

    with np.errstate(divide="ignore", invalid="ignore"):
        take((0.0 - cam[1]) / dy)                                                 # ground y = 0
        take((12.0 - cam[2]) / dz)                                                # back wall z = 12
        tw = (-4.0 - cam[0]) / dx; take(np.where(cam[1] + tw * dy < 3.0, tw, np.inf))   # left wall x = -4, 3 m high
        # ramp: plane y = 0.3 (z - 4) for 4 < z < 9, -1 < x < 2
        tr = (0.3 * (cam[2] - 4.0) - cam[1]) / (dy - 0.3 * dz); xr = cam[0] + tr * dx; zr = cam[2] + tr * dz
        take(np.where((zr > 4) & (zr < 9) & (xr > -1) & (xr < 2), tr, np.inf))
        for c, r in (((1.5, 0.8, 6.0), 0.8), ((-2.0, 0.5, 4.5), 0.5), ((0.4 + 0.05 * t, 1.2, 8.0), 0.6)):
            oc = cam - np.array(c); b = dx * oc[0] + dy * oc[1] + dz * oc[2]; disc = b * b - (oc @ oc - r * r)
            take(np.where(disc > 0, -b - np.sqrt(np.maximum(disc, 0)), np.inf))
        for lo, hi in (((2.5, 0.0, 3.0), (3.3, 1.1, 3.8)), ((-3.0, 0.0, 9.0), (-1.5, 2.0, 10.5))):   # boxes (slab test)
            t0 = np.full((H, W), -np.inf); t1 = np.full((H, W), np.inf)
            for a, d in zip(range(3), (dx, dy, dz)):
                ta = (lo[a] - cam[a]) / d; tb = (hi[a] - cam[a]) / d
                t0 = np.maximum(t0, np.minimum(ta, tb)); t1 = np.minimum(t1, np.maximum(ta, tb))
            take(np.where(t1 >= t0, t0, np.inf))
    z = best * dz                                                                 # depth along the view axis, metres
    z = np.where(np.isfinite(z), z, FAR)
    z = z + 0.002 * np.sin(u * 0.37 + t) * np.cos(v * 0.23)                      # fine surface detail, keeps low mantissa bits busy
    out = z.astype(np.float32)
    out[0, :4] = (np.nan, -0.0, np.inf, -np.inf)                                  # special values must survive exactly
    return out


if __name__ == "__main__":
    with open(sys.argv[1], "wb") as f:
        for t in range(N): f.write(frame(t).tobytes())
