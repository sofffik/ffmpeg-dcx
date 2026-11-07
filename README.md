# ffmpeg-dcx

Lossless codecs for FFmpeg 7.1, added to the official source by a small patch:

| codec | for | how |
| --- | --- | --- |
| **dcx** | 32-bit float depth (`grayf32le`), also 8-bit planar colour | every frame on its own; value-plane prediction + context-modelled range coder |
| **dcxv** | 8-bit colour video (`yuv420p`, `yuv422p`, `yuv444p`, `gray`) | per 16x16 block: own-frame or previous-frame prediction; keyframe every `-g` frames; slice threads |

Both decode back to the exact original bits. ffplay plays both as normal video.

## Measured (2026-11-07)

| test | result |
| --- | --- |
| dcx vs original C++ coder, 20 real depth frames | byte-identical 20/20, bit-exact |
| dcx depth vs other lossless coders (same 20 frames) | 7 % smaller than the production coder; only JPEG-XL effort 10 is smaller (4.6 %), at 13-52 s per frame |
| dcxv, Big Buck Bunny 360p, two held-out 240-frame clips | **37-39 % smaller than FFV1 at its best settings**; 4-17 % bigger than x264 lossless; bit-exact |
| FFmpeg tests (`test/ci_test.sh`) | 12/12 pass |

## Build

**Quickest:** `./rebuild.sh` (Linux, macOS). It pulls the latest commits, gets or resets FFmpeg 7.1, adds dcx + dcxv,
configures, builds and runs the 12 tests. A second run only rebuilds what changed. Options: `--no-pull`, `--clean`
(fresh FFmpeg clone), `--no-test`; extra configure options via `CONFIGURE_FLAGS="..." ./rebuild.sh`.

### By hand

You need git, Python 3 and a C compiler. The patch is applied to the official FFmpeg 7.1 source.

### Linux (Ubuntu/Debian)

```bash
sudo apt-get install -y build-essential nasm pkg-config git python3 libsdl2-dev   # libsdl2-dev only for ffplay
git clone https://github.com/sofffik/ffmpeg-dcx.git && cd ffmpeg-dcx
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg
./configure --extra-cflags=-ffp-contract=off          # add --enable-ffplay if SDL2 is installed
make -j"$(nproc)"
./ffmpeg -hide_banner -encoders | grep dcx            # should list dcx and dcxv
bash ../test/ci_test.sh .                             # 12 tests, all PASS
```

This full build keeps all of FFmpeg's normal codecs and formats, so dcx/dcxv work next to H.264, AV1, FFV1 and so on.

### macOS

```bash
brew install nasm pkg-config sdl2 python
git clone https://github.com/sofffik/ffmpeg-dcx.git && cd ffmpeg-dcx
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg && ./configure --extra-cflags=-ffp-contract=off && make -j"$(sysctl -n hw.ncpu)"
```

### Windows

Easiest: Docker Desktop. From a Git Bash or PowerShell prompt in the cloned folder:

```bash
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build_win.sh          # -> out-win/ffmpeg.exe, ffprobe.exe
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build_ffplay_win.sh   # -> out-win/ffplay.new.exe (rename to ffplay.exe)
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build.sh              # Linux build + the 12 tests
```

These Docker builds are minimal (only the formats the tests need: mov/mp4, y4m, raw). For a full Windows build use MSYS2 with
the Linux steps above.

Build note: always keep `-ffp-contract=off`; encoder and decoder must do the same floating-point arithmetic (dcx depth).

## Use

```bash
# colour video, lossless, plays in ffplay
ffmpeg -i film.y4m -c:v dcxv -g 12 -slices 8 film.mp4
ffplay film.mp4

# 32-bit float depth
ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i depth.raw -c:v dcx depth.mp4
ffmpeg -i depth.mp4 -f rawvideo -pix_fmt grayf32le depth_out.raw
ffplay -vf "format=gray,lutyuv=y=val*16" depth.mp4     # brightened for viewing only
```

`-g`: frames per group (keyframe interval, seek points). `-slices`: parallel slices per frame (more = faster, ~1-2 % bigger).

## Files

| path | what |
| --- | --- |
| `dcx/dcx_core.h` | dcx coder (C, no dependencies, usable from C and C++) |
| `dcx/dcxv_core.h` | dcxv coder |
| `dcx/dcxdec.c`, `dcxenc.c`, `dcxvdec.c`, `dcxvenc.c`, `dcx_formats.h` | FFmpeg decoders/encoders |
| `apply.py` | adds dcx + dcxv to an FFmpeg 7.1 tree (9 files) |
| `cli/dcx.c` | stand-alone C tool for depth (`.dcx` files) |
| `test/` | depth test file, Big Buck Bunny 12-frame clip, `ci_test.sh` |

Test clip `test/bbb12.y4m`: Big Buck Bunny, (c) copyright 2008 Blender Foundation, www.bigbuckbunny.org, CC-BY 3.0.

Private repository; not part of official FFmpeg.
