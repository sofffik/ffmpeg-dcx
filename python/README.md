# dcx for Python

Lossless compression of 32-bit float depth frames (dcx) and 8/10-bit video (dcxv) from NumPy, by Sofia Budman.
Dual-licensed: GPL-2.0-or-later or a commercial license from the author (see `LICENSE.md` in the repository).

## Install (from the repository)

```bash
cd python
python build_lib.py        # builds the C library into dcx/_lib (needs a C compiler; `pip install ziglang` works)
pip install .
```

## Depth

```python
import dcx
blob = dcx.encode_depth(depth)                 # 2-D float32 -> bytes, bit-exact
depth2 = dcx.decode_depth(blob, width, height)
dcx.save_depth("clip.dcx", frames)             # same .dcx format as the command-line tool
frames = list(dcx.load_depth("clip.dcx"))
```

## Video

```python
enc = dcx.VideoEncoder(1920, 1080, "yuv420p10", gop=250, slices=8)   # also yuv420p, yuv422p(10), yuv444p(10), gray(10)
packet, keyframe = enc.encode(y, u, v)         # uint8 planes for 8-bit formats, uint16 for 10-bit
dec = dcx.VideoDecoder(1920, 1080)
y2, u2, v2 = dec.decode(packet)
```

Packets are byte-identical to `ffmpeg -c:v dcxv -g <gop> -slices <slices>` (tested), so the same data can be
written to .mp4 with the FFmpeg build. `save_video` / `load_video` store packets in a simple `.dcxv` stream file.

Tests: `python tests/test_dcx.py` (round trips, and packets compared with the FFmpeg build if one is found).
