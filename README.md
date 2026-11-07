# ffmpeg-dcx

**dcx** is a lossless coder for 32-bit float depth frames (reversed-Z game depth). Every frame is coded on its
own and decodes back to the exact original bits. This repository has it three ways: a C header, a C
command-line tool, and FFmpeg 7.1 with dcx built in.

| path | what |
| --- | --- |
| `dcx/dcx_core.h` | the coder: one C header, no dependencies, usable from C and C++ |
| `cli/dcx.c` | command-line tool: encode, decode, verify, info (`.dcx` files) |
| `dcx/dcxdec.c`, `dcx/dcxenc.c` | FFmpeg decoder and encoder (`-c:v dcx`, pixel format `grayf32le`) |
| `apply.py` | adds dcx to an official FFmpeg 7.1 source tree (9 files) |
| `test/` | `all20.mp4` (20 real depth frames made by the original C++ coder) and the bit-exact tests |
| `local_build.sh`, `local_build_win.sh` | build FFmpeg + dcx in Docker (Linux binary + tests; Windows `ffmpeg.exe`) |
| `.github/workflows/build.yml` | the same build on GitHub |

## Tested (2026-11-07)

| test | result |
| --- | --- |
| C coder vs original C++ coder, 20 real frames | byte-identical on 20/20, bit-exact decode |
| FFmpeg decodes `all20.mp4` | bit-exact |
| FFmpeg's dcx encoder vs C++ coder | identical packets, 20/20 |
| FFmpeg encode, then decode | bit-exact |
| FFmpeg 8-thread decode | bit-exact |
| ffprobe | `dcx`, `dcx1`, 960x540, `grayf32le`, 60 fps |
| FFmpeg writes `.mp4`, reads it back | bit-exact |
| C tool: encode, verify, decode, cut file | bit-exact; a cut file keeps every complete frame |

## FFmpeg

```bash
# build (Linux; or run local_build.sh in Docker)
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg && ./configure --extra-cflags=-ffp-contract=off && make -j8

# decode exact depth to raw float32
ffmpeg -i depth.mp4 -f rawvideo -pix_fmt grayf32le depth.raw
# encode raw float32 depth to mp4 (or .mov)
ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i depth.raw -c:v dcx depth.mp4
```

## C tool

```bash
cc -O2 -ffp-contract=off -o dcx cli/dcx.c -pthread      # Windows: no -pthread needed
dcx encode depth.raw 960 540 depth.dcx -j 4
dcx verify depth.raw depth.dcx
dcx decode depth.dcx depth.raw
dcx info depth.dcx
```

`.dcx` file: `DCX1`, width, height, flags (u32 little-endian each), then per frame a u32 size and the frame's bytes.

## In your own C or C++ code

```c
#include "dcx_core.h"
DcxBuf out;
dcx_encode_frame(pixels, 960, 540, 960, &out);      /* pixels = float32 bits as uint32_t */
/* ... store out.d (out.n bytes) ... */
dcx_decode_frame(out.d, out.n, 960, 540, pixels, 960);
free(out.d);
```

Frames are independent, so encode several at once on several threads.
Build note: compile with `-ffp-contract=off`; encoder and decoder must do the same floating-point arithmetic.

Private repository; not part of official FFmpeg.
