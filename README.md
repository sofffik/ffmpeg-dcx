# ffmpeg-dcx

FFmpeg 7.1 with **dcx**, a lossless coder for 32-bit float depth frames (reversed-Z game depth).
Every frame is coded on its own and decodes back to the exact original bits.

| path | what |
| --- | --- |
| `dcx/dcx_core.h` | the coder (C, no dependencies) |
| `dcx/dcxdec.c`, `dcx/dcxenc.c` | FFmpeg decoder and encoder (`-c:v dcx`, pixel format `grayf32le`) |
| `apply.py` | adds dcx to an official FFmpeg 7.1 source tree (8 files, ~310 lines) |
| `test/` | `all20.mp4` (20 real depth frames made by the original C++ tool) and the bit-exact test |
| `.github/workflows/build.yml` | builds FFmpeg with dcx for Linux and Windows and runs the tests |

## Build it yourself

```bash
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg && ./configure --extra-cflags=-ffp-contract=off && make -j8
```

## Use

```bash
# decode exact depth to raw float32
ffmpeg -i depth.mp4 -f rawvideo -pix_fmt grayf32le depth.raw
# encode raw float32 depth
ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i depth.raw -c:v dcx depth.mov
```

Build note: keep `-ffp-contract=off`; encoder and decoder must do the same floating-point arithmetic.
Private repository; not part of official FFmpeg.
