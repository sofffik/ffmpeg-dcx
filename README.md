# ffmpeg-dcx

**dcx**, **dcxv** and **dcxa**: lossless codecs for depth, video and audio, designed and written by **Sofia Budman** (2026).
Dual-licensed: GPL-2.0-or-later (`COPYING.GPLv2`) **or** a commercial license from the author; see `LICENSE.md` and `AUTHORS`.

## Results at a glance

All numbers are bit-exact lossless round trips measured on public test material (video: Xiph and AOM test sets; audio: MUSDB18-HQ); depth (dcx) results were measured on private capture data and are not listed here:

| codec | compared with | result |
| --- | --- | --- |
| **dcxv** (8/10-bit colour video) | x264 veryslow, x265, FFV1, AV1 (libaom, SVT), VP9 lossless; 10 clips at 1080p | every one of them is bigger in total: x264 +7.6 %, x265 +12.7 %, FFV1 +7.1 %, AV1 +9.6 to +16.6 %, VP9 +13.0 % |
| **dcxv** encoding | x264 veryslow / x265; 14 clips x 60 frames at 1080p on two x86 servers | dcxv needs 4.5-6.2x less CPU time than x264 veryslow and 4.1-5.3x less than x265, for smaller files (table below) |
| **dcxv** decoding, version 2 (`-dcxv_version 2`) | x264, x265 and FFV1 decoders, one thread, three servers | dcxv decodes **slower**: x264 veryslow / medium files 1.1-1.7x faster, x265 1.6-1.9x, FFV1 1.4-1.6x, x264 ultrafast files 5.4-6.9x; 1080p at 14-24 frames/s on 4 server threads (not real-time 60) |
| **dcxv** decoding, version 3 (the default since 2026-12-03) | same | Intel: 4.1-9.4x faster than x265 and FFV1, faster than x264 ultrafast on 14 of 14 clips. AMD Zen 4: 2.8-6.3x faster than x265 and FFV1, about level with x264 ultrafast (faster on 9 of 14). ARM: **half the speed** of x264 ultrafast (no vector decoder yet). Files +0.5 % against version 2 at 60 frames, +0.8..+1.9 % at 250 |
| **dcxv** | the noise floor of noisy camera footage | within 1-2.5 % of what any lossless coder can reach |
| **dcxa** (16/24-bit audio) | FLAC 1.5.0, WavPack 5.9.0 (official tools), 16 full songs, whole processes on one Intel server | FLAC `-8` +2.97 %, WavPack `-hh` +1.52 %, `-hhx4` +1.20 % bigger than dcxa; dcxa smaller on 16 of 16 songs |
| **dcxa** | Monkey's Audio extra high / insane, same songs | Monkey's Audio is **0.77 % / 0.98 % smaller** than dcxa (on 14 / 15 of 16 songs); extra high decodes about as fast (161x real time against 167x) |
| **dcxa** separated stems | the same tools on the 64 stems of the 16 songs | with `-repeat 1` dcxa is 8.7 % smaller than FLAC `-8`, 9.6 % smaller than WavPack `-hh` (on 64 of 64 stems) and 5.9 % smaller than Monkey's Audio extra high (which is smaller on 8 of 64) |
| **dcxa** decoding | FLAC and WavPack decoders, one thread | dcxa decodes **4.5-5x slower**: 167x real time against 760-850x (334x on 4 threads) |

dcxv size figures are bitstream version 2 (`-dcxv_version 2`). Version 3, the default since 2026-12-03, trades about
0.5 % size at 60 frames (0.8-1.9 % at 250) for 5-14x faster decoding on x86-64.

Details: `research/headroom/RESULTS.md`, `research/tenbit/RESULTS.md`, `research/floor/RESULTS.md`,
`research/dcxv-v3/BENCH_2026-12-03.md`.

Lossless codecs for FFmpeg 7.1, added to the official source by a small patch:

| codec | for | how |
| --- | --- | --- |
| **dcx** | 32-bit float depth (`grayf32le`), also 8-bit planar colour | every frame on its own; value-plane prediction + context-modelled range coder |
| **dcxv** | 8-bit and 10-bit colour video (`yuv420p`, `yuv422p`, `yuv444p`, `gray`, and the same four with `10le`) | per 16x16 block: own-frame prediction or the previous frame moved by a half-pixel motion vector; keyframe every `-g` frames; slice threads; `-me 1` = exhaustive search |

| **dcxa** | 16-bit and 24-bit PCM audio, multichannel | a linear predictor re-learned from already-decoded samples every 64 samples (no coefficients in the file), a short adaptive filter, mid/side stereo, adaptive entropy coder; packets are self-contained segments of about 3 s |

All three decode back to the exact original bits. ffplay plays dcx and dcxv as normal video and dcxa as normal audio.

## dcxa (audio)

In FFmpeg since 2026-11-21 (`-c:a dcxa`, in MP4 or MOV with sample-exact seeking). Bitstream version 3 is the default
since 2026-12-03: the same size as version 2, decoding 1.35-1.44x faster; `-dcxa_version 2` still writes the old
format, and old files still decode. Measured on a server (Intel Xeon Platinum 8573C, GitHub runner) against the
official command-line tools, all as whole processes with file reading and writing, every decode checked bit-exact,
on 16 full songs of MUSDB18-HQ (3,471 s of 16-bit stereo) and their 64 separated stems:

| | dcxa | FLAC `-8` | WavPack `-hh` | Monkey's Audio extra high |
|---|---|---|---|---|
| 16 mixes, size | 340.45 MB | +2.97 % | +1.52 % | **-0.77 %** |
| 64 stems, size (dcxa `-repeat 1`) | 742.98 MB | +9.50 % | +10.61 % | +6.28 % |
| encode / decode on the mixes, x real time, one thread | 134 / 167 (`-repeat 1` on stems: 10 / 139) | 246 / 760 | 204 / 477 | 165 / 161 |

Where dcxa loses: on finished mixes Monkey's Audio extra high is 0.77 % **smaller** (insane 0.98 %) and decodes about
as fast; no dcxa setting measured closes that. dcxa decodes 4.5-5x slower than FLAC and WavPack, because its decoder
repeats all the learning the encoder did, and `-repeat 1` encodes at only 10x real time. OptimFROG and TAK were not
measured (their sites failed from the server). Only 16-bit 44.1 kHz stereo music was benchmarked for size; 24-bit was
checked for exactness only. Details: `docs/DCXA.md`.

## Measured on a laptop (2026-11-07)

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
| dcxv vs AV1 and VP9 lossless, 10 clips (2026-11-20) | libaom +16.6 %, SVT-AV1 +9.6 %, VP9 +13.0 % bigger than dcxv in total; AV1 was not bit-exact on one clip |
| how much room is left (2026-11-20) | on noisy camera footage dcxv is within 1-2.5 % of the noise floor; every idea tested is in `research/headroom/RESULTS.md` |
| Big Buck Bunny 1080p, full film | bit-exact, 14,315/14,315 frames |
| FFmpeg tests (`test/ci_test.sh`) | 28/28 pass on Linux x64, Windows x64 and Linux ARM64 (real servers, 2026-12-03); T10-T20 pin bitstream version 2 (T16-T20 10-bit), T21-T27 version 3, T28 checks that version 3 is the default; macOS passed T1-T14 before T15 was added |
| FFmpeg audio tests (`test/ci_test_audio.sh`) | 18/18 pass on Linux x64 (Intel and AMD), Windows x64 and Linux ARM64 (real servers, 2026-12-03): dcxa versions 2 and 3, a stored version-2 file, 16/24/32-bit, 1/2/6 channels, threads, long silence, the repeat stage, damaged files, packets byte-identical on every machine, A18 checks that version 3 is the default |
| dcxv 10-bit (added 2026-11-19) | bit-exact on every test clip; 8-bit files are byte-identical to before. On nine native 10-bit 1080p clips (first 12 frames each): x264 veryslow +6.8 %, x265 +9.4 %, FFV1 +5.0 % bigger than dcxv in total; dcxv smaller than x264 and x265 on all nine, FFV1 0.5-0.6 % smaller on two (`research/tenbit/RESULTS.md`). At 60 frames of the same nine clips (2026-12-03): x264 veryslow +7.0 %, x265 +9.5 %, FFV1 +9.5 %; dcxv smallest on all nine (`research/dcxv-v3/BENCH_2026-12-03.md`) |

## Measured on servers (2026-12-03): size, encode speed, decode speed

One job per machine on GitHub's runners (4 threads each): Intel Xeon 6975P (Linux), AMD EPYC 9V74 (Windows), ARM
Neoverse-N2 (Linux). 14 clips at 1080p 4:2:0, first 60 frames: 5 8-bit Xiph clips and 9 native 10-bit clips of the
AOM common test set. 98 files per machine, every one decoded and compared with the source: all bit-exact. dcxv files
are byte-identical on the three machines. Numbers below are the totals on the Intel machine, 8-bit / 10-bit.

| codec | file size against dcxv | encode frames/s | encode CPU time against dcxv | decode frames/s, 1 thread | decode frames/s, 4 threads |
| --- | --- | --- | --- | --- | --- |
| **dcxv** version 2 (`-dcxv_version 2`) | 397.0 MB / 943.5 MB | 13.8 / 10.8 | 1 | 6.3 / 5.3 | 17.2 / 14.6 |
| **dcxv version 3** (the default since 2026-12-03) | +0.55 % / +0.46 % | 18.6 / 16.2 | 0.70x / 0.63x | 51.4 / 53.0 | 120.3 / 116.5 |
| x264 `-qp 0` veryslow | +4.8 % / +7.0 % | 3.0 / 1.9 | 4.5x / 5.7x | 9.6 / 6.0 | 32.0 / 20.7 |
| x264 `-qp 0` medium | +5.4 % / +7.7 % | 10.5 / 8.9 | 1.3x / 1.2x | 9.6 / 6.1 | 32.5 / 20.9 |
| x264 `-qp 0` ultrafast | +24.1 % / +26.8 % | 125.8 / 85.8 | 0.10x / 0.12x | 36.8 / 34.8 | 115.5 / 105.9 |
| x265 lossless | +11.3 % / +9.5 % | 2.7 / 2.5 | 4.9x / 4.1x | 10.3 / 8.9 | 30.4 / 26.5 |
| FFV1 (level 3, 12 slices) | +13.4 % / +9.5 % | 28.3 / 23.8 | 0.44x / 0.41x | 8.8 / 7.7 | 27.2 / 24.0 |

dcxv version 2 is the smallest file on 14 of 14 clips. FFV1 and x264 medium / ultrafast encode faster than dcxv.
Every table, per clip and per machine: `research/dcxv-v3/BENCH_2026-12-03.md` (raw job outputs in
`research/dcxv-v3/raw/`).

### Bitstream version 3: what it gains and what it costs

Version 3 keeps the block modes, vectors and contexts of version 2 and stores the residuals in a layout made for fast
decoding. It is the default since 2026-12-03 (libdcx 1.4.0); `-dcxv_version 2` still writes version 2, which is about
0.5-2 % smaller and decodes 5-14x slower. Every decoder since libdcx 1.3.0 reads both; version-1 files keep decoding.

- **Decode, one thread, against version 2:** 6.8-14.4x on Intel, 5.3-10.9x on AMD Zen 4 (AVX2), 2.2-3.65x on ARM
  (scalar code).
- **Against x264 ultrafast, the fastest lossless rival:** faster on 14 of 14 clips on Intel (1.23-2.02x); on AMD
  Zen 4 about level, faster on 9 of 14 and slower on 5 (0.88-1.50x); on ARM slower on all 14 (0.43-0.54x), because
  ARM has no vector decoder yet.
- **Against x265 and FFV1:** 4.1-9.4x faster on Intel, 2.8-6.3x on AMD, 1.3-2.2x on ARM.
- **Threads:** on 4 threads of a 2-core machine version 3 gains 2.2-2.8x where x264 gains 3.0-3.1x, so on all threads
  it is ahead of x264 ultrafast on 9 of 14 clips (Intel) and 4 of 14 (AMD).
- **Encode:** 1.2-1.75x the frames per second of version 2, for 0.54-0.80x its CPU time.
- **Size:** +0.46 % (10-bit) and +0.55 % (8-bit) against version 2 at 60 frames, per clip -0.33..+1.70 % (encoder of
  2026-12-03 morning; since libdcx 1.4.0 the encoder renews the context map when that pays: whole clips of 130-250
  frames +0.99 % (8-bit) and +0.59 % (10-bit) against version 2 instead of +1.13 % and +0.76 %, bit-exact,
  `research/dcxv-v3/mapfix/RESULTS.md`). The cost
  grows with the distance from the keyframe: on three clips -0.15..+0.82 % at 30 frames, +0.31..+1.25 % at 60,
  +0.78..+1.92 % at 250. Small or very easy clips grow more (360p +9.2 %, an easy 10-bit 1080p clip +3.8 %): the
  tables stored with every frame are a fixed cost.

## Without FFmpeg: C library and Python

- **C library** `lib/` (libdcx, `lib/dcx.h`): depth frames and dcxv video packets, no FFmpeg needed. `make -C lib`.
  The video decoder runs the slices of a frame on parallel threads (`dcxv_decoder_set_threads`, default one per CPU).
  Bitstream version 3 is the default since 1.4.0; `dcxv_encoder_set_version(e, 2)` writes version 2. The decoder reads versions 1, 2 and 3.
- **Python** `python/` (NumPy): `dcx.encode_depth` / `decode_depth`, `.dcx` files, `dcx.VideoEncoder` / `VideoDecoder`.
  `cd python && pip install .` -- see `python/README.md`.
- **Ready-made packages** for Linux (x86_64, ARM64), macOS (Apple Silicon + Intel) and Windows (x64): the
  repository's Releases page -- a Python wheel (`pip install dcx-<version>-<platform>.whl`) and `libdcx-<OS>.tar.gz`
  (library + `dcx.h`). Built and tested by `.github/workflows/release.yml` on every version tag.

Packets from both are byte-identical to the FFmpeg encoders (`python python/tests/test_dcx.py` checks this against
the FFmpeg build: depth on 20 synthetic frames (`test/make_synth20.py`), video in 8-bit 4:2:0 and 10-bit 4:2:0 / 4:2:2 / 4:4:4 / grey).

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
ffmpeg -i stem.wav -c:a dcxa -repeat 1 stem.mp4           # separated stems and loops: smaller, slower to encode
ffmpeg -i song.mp4 song_out.wav
```

`-g`: frames per group (keyframe interval, seek points). `-slices`: parallel slices per frame, up to 16; default 12 (4 before 1.3). A file decodes on at most as many threads as it has slices: on a 12-thread laptop 12 slices decode 1.75-2x faster than 4 for +0.2-0.4 % size, and 16 is no faster there (set it near the number of CPU threads that will play the file; `research/speed/RESULTS.md`).

`-dcxv_version` (libdcx: `dcxv_encoder_set_version`, Python: `VideoEncoder(version=...)`): bitstream version, 3 by
default since 2026-12-03, or 2. Version 3 has the same block modes, vectors and contexts as version 2, laid out for fast
decoding (static per-frame tables for 16 context clusters, one rANS symbol per residual, 8 rows decoded together in AVX2
lanes). On x86-64 with AVX2 it decodes 5-14x faster than version 2 per thread; other CPUs use a scalar decoder with the
same output (2.2-3.65x version 2 on ARM, still half the speed of x264 ultrafast there). Files are about +0.5 % at 60
frames and +0.8..+1.9 % at 250 frames on 1080p camera clips, and several % bigger on small or very easy clips; use
`-dcxv_version 2` when size matters more than decode speed. Files of every version keep decoding. Measured gains and
losses: section "Bitstream version 3" above.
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
| `dcx/dcxaudio_core.h` (version 2), `dcx/dcxaudio3_core.h`, `dcx/dcxaudio3_pred.h`, `dcx/dcxaudio3_repeat.h` (version 3), `dcx/dcxaudio_tables.h`, `dcx/dcxaudio_mt.h`, `dcx/dcxadec.c`, `dcx/dcxaenc.c` | dcxa audio coder and its FFmpeg decoder/encoder; tests `test/ci_test_audio.sh` |
| `apply.py` | adds dcx, dcxv and dcxa to an FFmpeg 7.1 tree |
| `cli/dcx.c` | stand-alone C tool for depth (`.dcx` files) |
| `test/` | depth test file, Big Buck Bunny 12-frame clip and a 6-frame 10-bit clip made from it, `ci_test.sh` |

Test clip `test/bbb12.y4m`: Big Buck Bunny, (c) copyright 2008 Blender Foundation, www.bigbuckbunny.org, CC-BY 3.0.

Private repository; not part of official FFmpeg.
