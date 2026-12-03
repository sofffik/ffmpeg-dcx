# ffmpeg-dcx

**dcx**, **dcxv** and **dcxa**: lossless codecs for depth, video and audio, designed and written by **Sofia Budman** (2026).
Dual-licensed: GPL-2.0-or-later (`COPYING.GPLv2`) **or** a commercial license from the author; see `LICENSE.md` and `AUTHORS`.

## Results at a glance

All numbers are bit-exact lossless round trips measured on public test material (video: Xiph and AOM test sets; audio: MUSDB18-HQ) and, for depth, on real capture frames:

| codec | compared with | result |
| --- | --- | --- |
| **dcxv** (8/10-bit colour video) | x264 veryslow, x265, FFV1, AV1 (libaom, SVT), VP9 lossless; 10 clips at 1080p | every one of them is bigger in total: x264 +7.6 %, x265 +12.7 %, FFV1 +7.1 %, AV1 +9.6 to +16.6 %, VP9 +13.0 % |
| **dcxv** | x264 veryslow / x265, 9-clip benchmark | about 8x / 10x less CPU for smaller files |
| **dcxv** decoding | x264 / x265 decoders | dcxv decodes **slower**: 1.1-2.6x; 1080p at 22-45 frames/s on a laptop (not real-time 60) |
| **dcxv** | the noise floor of noisy camera footage | within 1-2.5 % of what any lossless coder can reach |
| **dcx** (32-bit float depth) | OpenEXR, the film/VFX standard | OpenEXR files are 2.5x to 3.7x bigger |
| **dcx** | TIFF float, LERC, Blosc2, production coder | 15 % to 272 % bigger; dcx runs in real time |
| **dcxa** (16/24-bit audio) | FLAC 1.5.0 `-8`, WavPack 5.9.0 `-hhx6` (official tools), 16 full songs | FLAC +2.97 %, WavPack +1.15 % bigger than dcxa; dcxa smaller on 16 of 16 songs |
| **dcxa** | Monkey's Audio 13.50 extra high, same songs | Monkey's Audio is **0.77 % smaller** than dcxa, and faster |
| **dcxa** decoding | FLAC and WavPack decoders | dcxa decodes **slower**: 127-156x real time against 610-1220x |

Details: `research/headroom/RESULTS.md`, `research/tenbit/RESULTS.md`, `research/floor/RESULTS.md`.

Lossless codecs for FFmpeg 7.1, added to the official source by a small patch:

| codec | for | how |
| --- | --- | --- |
| **dcx** | 32-bit float depth (`grayf32le`), also 8-bit planar colour | every frame on its own; value-plane prediction + context-modelled range coder |
| **dcxv** | 8-bit and 10-bit colour video (`yuv420p`, `yuv422p`, `yuv444p`, `gray`, and the same four with `10le`) | per 16x16 block: own-frame prediction or the previous frame moved by a half-pixel motion vector; keyframe every `-g` frames; slice threads; `-me 1` = exhaustive search |

| **dcxa** | 16-bit and 24-bit PCM audio, multichannel | a linear predictor re-learned from already-decoded samples every 64 samples (no coefficients in the file), a short adaptive filter, mid/side stereo, adaptive entropy coder; packets are self-contained segments of about 3 s |

All three decode back to the exact original bits. ffplay plays dcx and dcxv as normal video and dcxa as normal audio.

## dcxa (audio)

In FFmpeg since 2026-11-21 (`-c:a dcxa`, in MP4 or MOV with sample-exact seeking). Measured on a server against the
official command-line tools, 16 full songs of MUSDB18-HQ (3,471 s of 16-bit stereo), every decode checked bit-exact:
FLAC 1.5.0 `-8` files are 2.97 % bigger than dcxa and WavPack 5.9.0 `-hhx6` files 1.15 % bigger; dcxa is smaller than
FLAC and every WavPack setting on 16 of 16 songs. On separated stems (64 files: bass, drums, vocals, other) the gap is
wider: Monkey's Audio extra high +2.8 %, FLAC `-8` +5.9 %, WavPack `-hh` +7.0 % bigger than dcxa.

Where dcxa loses: Monkey's Audio 13.50 extra high is 0.77 % **smaller** than dcxa on the 16 songs and faster in both
directions. dcxa decodes at 127-156x real time, against 610-1220x for FLAC and WavPack, because its decoder repeats
all the learning the encoder did. OptimFROG and TAK were not measured. Only 16-bit 44.1 kHz stereo music was
benchmarked for size; 24-bit was checked for exactness only. Details: `docs/DCXA.md`.

## Measured (2026-11-07)

Lossless, bit-exact on every frame. Six standard Xiph 1080p test videos (crowd_run, park_joy, pedestrian_area,
riverbed, sunflower, elephants_dream; 100 frames each), all codecs with 8 threads:

| codec | total size | vs x264 veryslow | encode time (600 frames) |
| --- | --- | --- | --- |
| **dcxv** (`-g 250 -slices 8`) | **634.7 MB** | **-6.1 %** | **46 s** |
| dcxv (`-g 250 -slices 1`) | 632.5 MB | -6.4 % | 211 s |
| x264 lossless veryslow | 675.9 MB | 0 | 89 s |
| FFV1 (best settings) | 676.0 MB | +0.0 % | 17 s |
| x265 lossless | 722.1 MB | +6.8 % | 87 s |

dcxv is smallest on 5 of 6 videos (from -1.3 % on crowd_run to -12.8 % on riverbed); on the animated elephants_dream it
ties x264 (+0.4 % with 8 slices, -1.8 % with 1 slice). Full tables: `research/derf/RESULTS.md`.

Correction (2026-11-20): the table above predates the encoder change of 2026-11-19 (vector penalty 16 -> 4), and the
elephants_dream tie held only for those first 100 frames (the fade-in). On the film's opening title pan the old
encoder was about 10 % behind x264; with the change x264 veryslow and x265 are 5.7 % and 6.6 % bigger than dcxv on
that scene (`research/floor/RESULTS.md` section 7, `research/headroom/RESULTS.md` section 3).

Scope of this comparison: every codec above predicts with block motion and/or spatial gradients. JPEG-XL
(modular mode) and context-mixing coders are a different method family and have not been run, so these numbers
rank dcxv within its own family, and no result here should be read as a limit for lossless video in general.

The encode times above are from before the 2026-11-09 speed-up. Since then the encoder needs about half the CPU work and,
by default, uses only a third of the CPU's threads, writing the exact same bytes (1080p, 240 frames, 8 slices,
12-thread laptop CPU: CPU load 48 % -> 32 %, 15.9 -> 29.7 frames/s). `-workers 64` uses every thread for the most
speed (45 frames/s, 60 % load). Details: `research/speed/RESULTS.md`.

| other tests | result |
| --- | --- |
| dcx depth vs original C++ coder, 20 real frames | byte-identical, bit-exact; 7 % smaller than the production coder |
| dcx depth vs float formats, same 20 frames (2026-11-20) | OpenEXR ZIP / PIZ 2.5x / 2.8x bigger, TIFF float + zstd +15 %, LERC +272 %; JPEG-XL effort 9 +0.8 % at 6.4 s per frame |
| dcxv vs AV1 and VP9 lossless, 10 clips (2026-11-20) | libaom +16.6 %, SVT-AV1 +9.6 %, VP9 +13.0 % bigger than dcxv in total; AV1 was not bit-exact on one clip |
| how much room is left (2026-11-20) | on noisy camera footage dcxv is within 1-2.5 % of the noise floor; every idea tested is in `research/headroom/RESULTS.md` |
| Big Buck Bunny 1080p, full film | bit-exact, 14,315/14,315 frames |
| FFmpeg tests (`test/ci_test.sh`) | 20/20 pass (Linux, Windows), T16-T20 are the 10-bit tests; macOS passed T1-T14 before T15 was added |
| dcxv 10-bit (added 2026-11-19) | bit-exact on every test clip; 8-bit files are byte-identical to before. On nine native 10-bit 1080p clips (first 12 frames each): x264 veryslow +6.8 %, x265 +9.4 %, FFV1 +5.0 % bigger than dcxv in total; dcxv smaller than x264 and x265 on all nine, FFV1 0.5-0.6 % smaller on two (`research/tenbit/RESULTS.md`) |

## Without FFmpeg: C library and Python

- **C library** `lib/` (libdcx, `lib/dcx.h`): depth frames and dcxv video packets, no FFmpeg needed. `make -C lib`.
  The video decoder runs the slices of a frame on parallel threads (`dcxv_decoder_set_threads`, default one per CPU).
  `dcxv_encoder_set_version(e, 3)` writes bitstream version 3 (see below); the decoder reads versions 2 and 3.
- **Python** `python/` (NumPy): `dcx.encode_depth` / `decode_depth`, `.dcx` files, `dcx.VideoEncoder` / `VideoDecoder`.
  `cd python && pip install .` -- see `python/README.md`.
- **Ready-made packages** for Linux (x86_64, ARM64), macOS (Apple Silicon + Intel) and Windows (x64): the
  repository's Releases page -- a Python wheel (`pip install dcx-<version>-<platform>.whl`) and `libdcx-<OS>.tar.gz`
  (library + `dcx.h`). Built and tested by `.github/workflows/release.yml` on every version tag.

Packets from both are byte-identical to the FFmpeg encoders (`python python/tests/test_dcx.py` checks this against
the FFmpeg build: depth on 20 real frames, video in 8-bit 4:2:0 and 10-bit 4:2:0 / 4:2:2 / 4:4:4 / grey).

## Build

**Quickest:** `./rebuild.sh` (Linux, macOS). It pulls the latest commits, gets or resets FFmpeg 7.1, adds dcx + dcxv,
configures, builds and runs the tests. A second run only rebuilds what changed. Options: `--no-pull`, `--clean`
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
bash ../test/ci_test.sh .                             # 20 tests, all PASS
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
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build.sh              # Linux build + the tests
```

These Docker builds are minimal (only the formats the tests need: mov/mp4, y4m, raw). For a full Windows build use MSYS2 with
the Linux steps above.

Build note: keep `-ffp-contract=off`. Encoder and decoder must do the same floating-point arithmetic on every machine,
and a fused multiply-add (FMA) rounds differently. dcxa (audio) also switches FMA off in its own source, so plain GCC and
clang builds are safe without the flag, and it refuses to run if a build fused it anyway (clang `-ffp-contract=fast`).
dcx and dcxv have no arithmetic the compiler could fuse. Files are byte-identical on x86-64 and ARM64.

## Use

```bash
# colour video, lossless, plays in ffplay
ffmpeg -i film.y4m -c:v dcxv -g 250 -slices 12 film.mp4
ffplay film.mp4

# 10-bit input works the same way (yuv420p10le, yuv422p10le, yuv444p10le, gray10le)
ffmpeg -i master10.y4m -c:v dcxv -g 250 -slices 12 master10.mp4

# 32-bit float depth
ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i depth.raw -c:v dcx depth.mp4
ffmpeg -i depth.mp4 -f rawvideo -pix_fmt grayf32le depth_out.raw
ffplay -vf "format=gray,lutyuv=y=val*16" depth.mp4     # brightened for viewing only

# audio, lossless (16-bit or 24-bit)
ffmpeg -i song.wav -c:a dcxa song.mp4
ffmpeg -i song.mp4 song_out.wav
```

`-g`: frames per group (keyframe interval, seek points). `-slices`: parallel slices per frame, up to 16; default 12 (4 before 1.3). A file decodes on at most as many threads as it has slices: on a 12-thread laptop 12 slices decode 1.75-2x faster than 4 for +0.2-0.4 % size, and 16 is no faster there (set it near the number of CPU threads that will play the file; `research/speed/RESULTS.md`).

`-dcxv_version 3` (libdcx: `dcxv_encoder_set_version`): bitstream version 3, the same block modes, vectors and contexts
as version 2, laid out for fast decoding: static per-frame tables for 16 context clusters, one rANS symbol per residual,
8 rows decoded together in AVX2 lanes. On x86-64 with AVX2 it decodes 5-13x faster than version 2 per thread (faster
than x264 `-qp 0 -preset ultrafast` on most clips), at -0.8..+0.9 % size on 1080p camera clips; small or very easy clips
grow a few % (fixed table costs per frame). Other CPUs use a scalar decoder with the same output. Version 2 stays the
default; files of every version keep decoding. Measurements: `research/dcxv-decode-speed/` (branch dcxv-fast-decode-lab).
`-workers`: threads that encode; default 0 = a third of the CPU's threads (low load), `-workers 64` = full speed.
The file is the same for any `-workers` value.

## Files

| path | what |
| --- | --- |
| `dcx/dcx_core.h` | dcx coder (C, no dependencies, usable from C and C++) |
| `dcx/dcxv_core.h`, `dcx/dcxv_template.h` | dcxv coder: the shared part, and the part compiled once for 8-bit and once for 10-bit samples |
| `dcx/dcxv3.h`, `dcx/dcxv3_template.h`, `dcx/dcxv3_avx2.h`, `dcx/dcxv3_drv.h` | dcxv bitstream version 3: format, encoder, scalar and AVX2 decoders |
| `test/v3_check.c` | libdcx version-3 check: every decoder kind bit-exact against the source, size and speed against version 2 |
| `dcx/dcxdec.c`, `dcxenc.c`, `dcxvdec.c`, `dcxvenc.c`, `dcx_formats.h` | FFmpeg decoders/encoders |
| `dcx/dcxaudio_core.h`, `dcx/dcxaudio_tables.h`, `dcx/dcxaudio_mt.h`, `dcx/dcxadec.c`, `dcx/dcxaenc.c` | dcxa audio coder and its FFmpeg decoder/encoder |
| `apply.py` | adds dcx, dcxv and dcxa to an FFmpeg 7.1 tree |
| `cli/dcx.c` | stand-alone C tool for depth (`.dcx` files) |
| `test/` | depth test file, Big Buck Bunny 12-frame clip and a 6-frame 10-bit clip made from it, `ci_test.sh` |

Test clip `test/bbb12.y4m`: Big Buck Bunny, (c) copyright 2008 Blender Foundation, www.bigbuckbunny.org, CC-BY 3.0.

Private repository; not part of official FFmpeg.
