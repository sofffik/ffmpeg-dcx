# ffmpeg-dcx

Three lossless codecs for FFmpeg: **dcxv** for video, **dcxa** for audio and **dcx** for float depth. They give back
every bit, and they were measured against x264, x265, FFV1, AV1, VP9, FLAC, WavPack and Monkey's Audio — including the
places where they lose.

Designed and written by **Sofia Budman** ([sofffik](https://github.com/sofffik)), 2026. Licence: GPL-2.0-or-later
or a commercial licence from the author (`LICENSE.md`).

## Why

Lossless is what you keep when you will need the original later: film masters, scientific footage, sample libraries,
separated stems. The standard lossless modes were built as side modes of lossy codecs, or for speed first. These
codecs start from the other end: how small can a file get with predictors simple enough to stay fast?

## Results at a glance

Every number is a bit-exact round trip on public test material (video: Xiph and AOM test sets; audio: MUSDB18-HQ).

| codec | against | result |
|---|---|---|
| **dcxv** size | x264 veryslow, x265, FFV1 (14 clips x 60 frames, 1080p, 8- and 10-bit) | theirs are bigger: x264 +4.8 % / +7.0 %, x265 +11.3 % / +9.5 %, FFV1 +13.4 % / +9.5 %; dcxv smallest on 14 of 14 clips |
| **dcxv** size | AV1 (libaom, SVT) and VP9 lossless (10 clips, 8 frames, laptop) | +9.6 to +16.6 % and +13.0 % bigger |
| **dcxv** encoding | same 14 clips, Intel and AMD servers | 4.5-6.2x less CPU time than x264 veryslow, 4.1-5.3x less than x265. **FFV1 and x264's fast presets need less** |
| **dcxv** decoding (bitstream 3, the default) | one thread | Intel: faster than x264 ultrafast on 14 of 14 clips, 4-9x faster than x265 and FFV1. AMD Zen 4: about level with x264 ultrafast. ARM Neoverse-N2 (NEON decoder): faster than x264 ultrafast on 10 of 14 clips, 2.7-4.9x faster than x265 and FFV1 |
| **dcxa** size, 16 songs | FLAC `-8`, WavPack `-hh`, official tools | theirs are bigger: +2.97 %, +1.52 %; dcxa smaller on 16 of 16 |
| **dcxa** size, 16 songs | Monkey's Audio extra high | **Monkey's is 0.77 % smaller**, at about the same decoding speed |
| **dcxa** size, 64 stems | FLAC, WavPack, Monkey's Audio (dcxa `-repeat 1`) | theirs are bigger: +9.5 %, +10.6 %, +6.3 % |
| **dcxa** decoding | FLAC, WavPack | **dcxa is 4.5-5x slower**: 167x real time against 760-850x |
| **dcx** size | OpenEXR, TIFF float, JPEG-XL on 20 private depth frames (not reproducible here) | OpenEXR 2.5-3.7x bigger, TIFF float + zstd 15 % bigger, JPEG-XL effort 9 0.8 % bigger at 6.4 s a frame |

## The three codecs

| codec | for | how |
|---|---|---|
| **dcxv** | 8- and 10-bit colour video (`yuv420p`, `yuv422p`, `yuv444p`, `gray`, and the same in `10le`) | each 16x16 block is predicted from its own frame or from the previous frame moved by a half-pixel vector; an adaptive entropy coder takes the rest. Bitstream 3 lays the residuals out so eight rows decode together in AVX2 |
| **dcxa** | 16-, 24- and 32-bit PCM, multichannel | a linear predictor re-learned every 64 samples from already-decoded audio (nothing stored), a short adaptive filter, mid/side stereo, an optional repeat stage for loops |
| **dcx** | 32-bit float depth (`grayf32le`), also 8-bit planar colour | every frame on its own; each value predicted from its decoded neighbours, the error coded bit by bit with context from the neighbours' errors |

All three decode to the exact original bits; ffplay plays them like any other stream.

## dcxv on servers (2026-12-03)

One job per machine on GitHub runners (4 threads): Intel Xeon 6975P (Linux), AMD EPYC 9V74 (Windows), ARM
Neoverse-N2 (Linux). 14 clips at 1080p, first 60 frames: 5 8-bit Xiph clips, 9 native 10-bit AOM clips. 98 files per
machine, every one decoded and compared with the source. Totals on the Intel machine, 8-bit / 10-bit:

| codec | size against dcxv v2 | encode frames/s | encode CPU against dcxv v2 | decode frames/s, 1 thread | decode frames/s, 4 threads |
|---|---|---|---|---|---|
| dcxv bitstream 2 (`-dcxv_version 2`) | 397.0 MB / 943.5 MB | 13.8 / 10.8 | 1 | 6.3 / 5.3 | 17.2 / 14.6 |
| **dcxv bitstream 3** (default) | +0.55 % / +0.46 % | 18.6 / 16.2 | 0.70x / 0.63x | 51.4 / 53.0 | 120.3 / 116.5 |
| x264 `-qp 0` veryslow | +4.8 % / +7.0 % | 3.0 / 1.9 | 4.5x / 5.7x | 9.6 / 6.0 | 32.0 / 20.7 |
| x264 `-qp 0` medium | +5.4 % / +7.7 % | 10.5 / 8.9 | 1.3x / 1.2x | 9.6 / 6.1 | 32.5 / 20.9 |
| x264 `-qp 0` ultrafast | +24.1 % / +26.8 % | 125.8 / 85.8 | 0.10x / 0.12x | 36.8 / 34.8 | 115.5 / 105.9 |
| x265 lossless | +11.3 % / +9.5 % | 2.7 / 2.5 | 4.9x / 4.1x | 10.3 / 8.9 | 30.4 / 26.5 |
| FFV1 (level 3, 12 slices) | +13.4 % / +9.5 % | 28.3 / 23.8 | 0.44x / 0.41x | 8.8 / 7.7 | 27.2 / 24.0 |

Per clip and per machine: `research/dcxv-v3/BENCH_2026-12-03.md`; raw outputs: `research/dcxv-v3/raw/`.

### Bitstream 3: the trade

Version 3 keeps version 2's block modes, vectors and contexts and changes only how the residuals are stored. It has
been the default since 2026-12-03 (libdcx 1.4.0). Every decoder since libdcx 1.3.0 reads both versions.

- **Decode, one thread, against version 2:** 6.8-14.4x faster on Intel, 5.3-10.9x on AMD Zen 4, 2.2-3.65x on ARM
  with scalar code; the NEON decoder is a further 1.88-2.31x over scalar (median 2.06).
- **Against x264 ultrafast**, the fastest lossless rival: faster on 14 of 14 clips on Intel (1.23-2.02x); on AMD
  Zen 4 faster on 9 of 14 (0.88-1.50x); on an ARM Neoverse-N2 with the NEON decoder faster on 10 of 14
  (0.89-1.26x, median 1.04; all threads 0.88-1.25x, median 1.05). The scalar decoder there is slower on all 14
  (0.44-0.55x). Measured on Neoverse-N2 only: no 14-clip figure exists for another ARM core. On Apple silicon the
  default stays the scalar decoder, because the NEON one has never run on an Apple core;
  `dcxv_decoder_set_simd(d, 3)` selects it. Per clip, with a neutral control: `research/dcxv-neon/RESULTS.md`.
- **Encode:** 1.2-1.75x the frames per second of version 2, for 0.54-0.80x its CPU time.
- **Size:** +0.5 % against version 2 at 60 frames; whole clips of 130-250 frames +0.99 % (8-bit) and +0.59 %
  (10-bit) with the encoder's context-map refresh. Small or very easy clips grow more (a 360p clip +9 %), because the
  tables stored with every frame are a fixed cost. When size matters more than decode speed, use `-dcxv_version 2`.

### How much room is left

On noisy camera footage dcxv sits within 1-2.5 % of the measured noise floor of the footage: no lossless coder can
find much more there. The borrowed techniques that were tried — finer probabilities, FFV1-style contexts, overlapped
motion, three reference frames, a small neural predictor — added up to 1-3 % and were not built
(`research/headroom/RESULTS.md`). Context-mixing coders were not run against dcxv.

## dcxa on a server (2026-12-03)

Intel Xeon Platinum 8573C (GitHub runner), official command-line tools, every coder as a whole process reading and
writing files, every decode checked: 0 mismatches in 1,536 runs. 16 songs of MUSDB18-HQ (3,471 s of 16-bit stereo)
and their 64 separated stems. Speed in multiples of real time, one thread.

| | dcxa (bitstream 3) | FLAC `-8` | WavPack `-hh` | Monkey's Audio extra high |
|---|---|---|---|---|
| 16 songs, size | 340.45 MB | +2.97 % | +1.52 % | **-0.77 %** |
| 64 stems, size (dcxa `-repeat 1`) | 742.98 MB | +9.50 % | +10.61 % | +6.28 % |
| encode / decode, songs | 134 / 167 (stems with `-repeat 1`: 10 / 139) | 246 / 760 | 204 / 477 | 165 / 161 |

Where dcxa loses: Monkey's Audio extra high is smaller on finished songs (insane: 0.98 %) and decodes about as fast;
no dcxa setting closes that. FLAC and WavPack decode 4.5-5x faster, because dcxa's decoder repeats all the learning
the encoder did. `-repeat 1` encodes at 10x real time. OptimFROG and TAK were not measured. Size was benchmarked on
16-bit 44.1 kHz stereo only; 24- and 32-bit are checked for exactness. Full tables and the design: `docs/DCXA.md`.

## Without FFmpeg: C library and Python

- **C library** `lib/` (libdcx, `lib/dcx.h`): depth frames and dcxv packets. `make -C lib`. The video decoder runs the
  slices of a frame on parallel threads (`dcxv_decoder_set_threads`). `dcxv_encoder_set_version(e, 2)` writes
  bitstream 2; the decoder reads versions 1, 2 and 3.
- **Python** `python/` (NumPy): `dcx.encode_depth` / `decode_depth`, `.dcx` files, `dcx.VideoEncoder(version=...)` /
  `VideoDecoder`. `cd python && pip install .` — see `python/README.md`.

Packets from both are byte-identical to the FFmpeg encoders (`python python/tests/test_dcx.py` checks it).

## Build

**Quickest:** `./rebuild.sh` (Linux, macOS). It fetches FFmpeg 7.1, adds the codecs, configures, builds and runs the
tests. Options: `--no-pull`, `--clean`, `--no-test`; extra configure options via `CONFIGURE_FLAGS="..."`.

### Linux (Ubuntu/Debian)

```bash
sudo apt-get install -y build-essential nasm pkg-config git python3 libsdl2-dev   # libsdl2-dev only for ffplay
git clone https://github.com/sofffik/ffmpeg-dcx.git && cd ffmpeg-dcx
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg
./configure --extra-cflags=-ffp-contract=off          # add --enable-ffplay if SDL2 is installed
make -j"$(nproc)"
./ffmpeg -hide_banner -encoders | grep dcx            # lists dcx, dcxv and dcxa
bash ../test/ci_test.sh .                             # video and depth tests: 28 PASS
bash ../test/ci_test_audio.sh .                       # audio tests: 18 PASS
```

The full build keeps all of FFmpeg's own codecs, so the dcx family works next to H.264, AV1, FFV1 and the rest.

### macOS

```bash
brew install nasm pkg-config sdl2 python
git clone https://github.com/sofffik/ffmpeg-dcx.git && cd ffmpeg-dcx
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg && ./configure --extra-cflags=-ffp-contract=off && make -j"$(sysctl -n hw.ncpu)"
```

### Windows

Easiest with Docker Desktop, from a Git Bash or PowerShell prompt in the cloned folder:

```bash
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build_win.sh          # -> out-win/ffmpeg.exe, ffprobe.exe
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build_ffplay_win.sh   # -> out-win/ffplay.new.exe
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build.sh              # Linux build + the tests
```

These builds hold only the formats the tests need (mov/mp4, y4m, raw). For a full Windows build use MSYS2 with the
Linux steps.

**Keep `-ffp-contract=off`.** Encoder and decoder must do the same floating-point arithmetic on every machine, and a
fused multiply-add rounds differently. dcxa also switches fusion off in its own source and refuses to run if a build
fused it anyway. Files are byte-identical on x86-64 and ARM64.

## Use

```bash
# video, lossless, plays in ffplay
ffmpeg -i film.y4m -c:v dcxv -g 250 -slices 12 film.mp4
ffplay film.mp4

# 10-bit works the same way (yuv420p10le, yuv422p10le, yuv444p10le, gray10le)
ffmpeg -i master10.y4m -c:v dcxv -g 250 -slices 12 master10.mp4

# smallest file instead of fastest decode
ffmpeg -i film.y4m -c:v dcxv -dcxv_version 2 film_v2.mp4

# 32-bit float depth
ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i depth.raw -c:v dcx depth.mp4
ffmpeg -i depth.mp4 -f rawvideo -pix_fmt grayf32le depth_out.raw

# audio, lossless
ffmpeg -i song.wav -c:a dcxa song.mp4
ffmpeg -i stem.wav -c:a dcxa -repeat 1 stem.mp4        # stems and loops: smaller, slower to encode
ffmpeg -i song.mp4 song_out.wav
```

- `-g`: frames per group (keyframe interval, seek points).
- `-slices`: parallel slices per frame, up to 16, default 12. A file decodes on at most as many threads as it has
  slices; set it near the number of threads that will play the file.
- `-workers`: encoder threads; default 0 = a third of the CPU's threads, `-workers 64` = full speed. The file is the
  same for any value.
- `-dcxv_version`: 3 (default) or 2. `-dcxa_version`: 3 (default) or 2. Files of every version keep decoding.

## Tests

| suite | what | status (2026-12-03) |
|---|---|---|
| `test/ci_test.sh` | video and depth: T10-T20 pin bitstream 2 (T16-T20 10-bit), T21-T27 bitstream 3, T28 checks the default | 28/28 on Linux x64, Windows x64, Linux ARM64 |
| `test/ci_test_audio.sh` | audio: versions 2 and 3, a stored version-2 file, 16/24/32-bit, 1/2/6 channels, threads, long silence, the repeat stage, damaged files, packets byte-identical on every machine | 18/18 on the same machines |
| `python/tests/test_dcx.py` | Python packets byte-identical to FFmpeg's | 92/92 |
| Big Buck Bunny 1080p, the full film | | 14,315 of 14,315 frames bit-exact |

## Files

| path | what |
|---|---|
| `dcx/dcxv_core.h`, `dcx/dcxv_template.h` | dcxv bitstream 2 |
| `dcx/dcxv3.h`, `dcx/dcxv3_template.h`, `dcx/dcxv3_avx2.h`, `dcx/dcxv3_neon.h`, `dcx/dcxv3_drv.h` | dcxv bitstream 3: format, encoder, scalar, AVX2 and NEON decoders |
| `dcx/dcxaudio_core.h`, `dcx/dcxaudio3_core.h`, `dcx/dcxaudio3_pred.h`, `dcx/dcxaudio3_repeat.h`, `dcx/dcxaudio_tables.h`, `dcx/dcxaudio_mt.h` | dcxa bitstreams 2 and 3 |
| `dcx/dcx_core.h` | dcx depth coder (C, no dependencies) |
| `dcx/*dec.c`, `dcx/*enc.c`, `dcx/dcx_formats.h` | FFmpeg decoders and encoders |
| `apply.py` | adds the codecs to an FFmpeg 7.1 tree |
| `lib/`, `python/`, `cli/dcx.c` | C library, Python package, stand-alone depth tool |
| `test/` | test clips (`bbb12.y4m`, a 10-bit clip made from it, `synth20.mp4` from `make_synth20.py`), test scripts, `v3_check.c` |
| `research/` | every benchmark with its scripts and results |
| `docs/` | method write-ups (`DCXA.md` and others) |

Test clip `test/bbb12.y4m`: Big Buck Bunny, (c) 2008 Blender Foundation, www.bigbuckbunny.org, CC-BY 3.0.
Not part of official FFmpeg. Code written with AI coding assistants under the author's direction.
