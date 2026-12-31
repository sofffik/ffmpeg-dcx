# ffmpeg-dcx

**Lossless video, audio and float depth codecs for FFmpeg.**

[![Licence: GPL-2.0-or-later or commercial](https://img.shields.io/badge/licence-GPL--2.0--or--later%20or%20commercial-blue.svg)](LICENSE.md)
![FFmpeg 7.1](https://img.shields.io/badge/FFmpeg-7.1-green.svg)

| Codec | For | Input |
|---|---|---|
| **dcxv** | Video | 8- and 10-bit YUV 4:2:0, 4:2:2, 4:4:4 and grey |
| **dcxa** | Audio | 16-, 24- and 32-bit PCM, multichannel |
| **dcx** | Depth maps | 32-bit float |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/video-dark.svg">
  <img src="docs/video-light.svg" width="880" alt="File size above dcxv on 14 clips: FFV1, long GOP, 4 slices +5.2 %, x264, veryslow +5.9 %, x265, veryslow +7.2 %, x265, medium +9.6 %, x264, ultrafast +25.5 %. Decoding frames per second on one thread: dcxv 53, FFV1, long GOP, 4 slices 8, x264, veryslow 6, x265, veryslow 9, x264, ultrafast 35.">
</picture>

dcxv is not the smallest on every clip: FFV1 with a long GOP is 0.6 % smaller on `riverbed`, and lossless x265 is 0.6-1.9 % smaller on `Boat`. FFV1
and the fast x264 presets encode faster.

## When to use it, and when not to

| Use it | Do not use it |
|---|---|
| You archive 8- or 10-bit video and want small files that decode fast | Others must open the files: normal players and FFmpeg builds do not know these codecs, FFV1 and FLAC are the safe choice |
| You store separated audio stems or loops | Your video is 12-bit or RGB, or your audio is floating-point |
| You store 32-bit float depth maps, from rendering or simulation | Your depth comes from a camera as 16-bit numbers: FFV1 is smaller |
| You can build FFmpeg from source | You need the fastest encoding |

## How it works

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/how-it-works-dark.svg">
  <img src="docs/how-it-works-light.svg" width="880" alt="Each codec predicts the next value from data that is already decoded and stores only the error: dcxv from its own or the previous frame, dcxa from earlier samples, dcx from neighbouring values. The decoder repeats the prediction and adds the error.">
</picture>

The decoder repeats the prediction by itself, so no predictor has to be stored for audio. dcxv decodes eight picture rows
together with AVX2 or NEON instructions.

## Install

On Linux and macOS you need git, Python 3, make, a C compiler and, on x86-64, nasm. This downloads FFmpeg 7.1, adds the codecs,
builds it and runs the tests:

```bash
git clone https://github.com/sofffik/ffmpeg-dcx
cd ffmpeg-dcx
./rebuild.sh
```

The new program is `./ffmpeg/ffmpeg`. Your installed FFmpeg does not change and does not know these codecs. Windows and package names:
[docs/BUILD.md](docs/BUILD.md).

## Quick start

```bash
./ffmpeg/ffmpeg -i film.y4m -pix_fmt + -c:v dcxv -g 250 film.mp4     # video, a keyframe every 250 frames
./ffmpeg/ffmpeg -i song.wav -c:a dcxa song.mp4                       # audio
./ffmpeg/ffmpeg -i song.mp4 -c:a pcm_s16le back.wav                  # 16-bit audio back; pcm_s24le for 24-bit
```

**FFmpeg converts formats without asking, and a conversion loses bits:**

- **Video:** keep `-pix_fmt +`. It stops with an error when the input is not 8- or 10-bit YUV or grey. Without it, 12-bit and RGB
  video is converted first.
- **Audio:** name the format when you decode. Without `-c:a pcm_s24le`, FFmpeg writes a 16-bit WAV from a 24-bit file. Do not give
  dcxa floating-point audio.

Float depth comes in as raw frames, so FFmpeg needs their size and rate:

```bash
./ffmpeg/ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i depth.raw -c:v dcx depth.mp4
```

Scripts that pack a file, unpack it and compare every sample: [`examples/`](examples). `ffplay` and `ffmpeg` from this build play and decode the files. Other FFmpeg builds cannot read them.

<details>
<summary><b>More examples and options</b></summary>

`ffmpeg` below means `./ffmpeg/ffmpeg` from this build.

```bash
# video, lossless, plays in ffplay
ffmpeg -i film.y4m -pix_fmt + -c:v dcxv -g 250 -slices 12 film.mp4
ffplay film.mp4

# 10-bit works the same way (yuv420p10le, yuv422p10le, yuv444p10le, gray10le)
ffmpeg -i master10.y4m -pix_fmt + -c:v dcxv -g 250 -slices 12 master10.mp4

# smallest file instead of fastest decode
ffmpeg -i film.y4m -pix_fmt + -c:v dcxv -dcxv_version 2 film_v2.mp4

# 32-bit float depth
ffmpeg -f rawvideo -pix_fmt grayf32le -s 960x540 -r 60 -i depth.raw -c:v dcx depth.mp4
ffmpeg -i depth.mp4 -f rawvideo -pix_fmt grayf32le depth_out.raw

# audio, lossless
ffmpeg -i song.wav -c:a dcxa song.mp4
ffmpeg -i stem.wav -c:a dcxa -repeat 1 stem.mp4        # stems and loops: smaller, slower to encode
ffmpeg -i song24.mp4 -c:a pcm_s24le song24_out.wav      # 24-bit: name the format
```

- `-g`: frames per group (keyframe interval, seek points).
- `-slices`: parallel slices per frame, up to 16, default 12. A file decodes on at most as many threads as it has
  slices; set it near the number of threads that will play the file.
- `-workers`: encoder threads; default 0 = a third of the CPU's threads, `-workers 64` = full speed. The file is the
  same for any value.
- `-dcxv_version`: 3 (default) or 2. `-dcxa_version`: 3 (default) or 2. Files of every version keep decoding.

</details>

There is also a [Python package](python/README.md) and a C library ([`lib/`](lib)) for video, audio and depth without FFmpeg.

## What to expect

| | Better than | Worse than |
|---|---|---|
| **dcxv** | On 14 clips together the files of FFV1 are 5.2 % bigger, of x264 veryslow 5.9 %, of x265 veryslow 7.2 %. Decodes 4-9 times faster than FFV1 | FFV1 and the fast x264 presets encode faster; FFV1 is smaller on 1 clip of 14, x265 on 1 |
| **dcxa** | Files about 3 % smaller than FLAC and 1.5 % than WavPack on songs, 9 % and 10 % on separate stems | Monkey's Audio files are 0.8 % smaller on songs. FLAC decodes 4.5 times faster |
| **dcx** | Smallest on all 23 scenes of MPI Sintel: JPEG XL is 10 % bigger, fpzip 13 %, pcodec 17 %, OpenEXR 151-178 % | fpzip encodes 2.5 times faster, pcodec decodes 30 times faster. For 16-bit depth from cameras FFV1 is smaller |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/depth-dark.svg">
  <img src="docs/depth-light.svg" width="880" alt="File size above dcx: JPEG XL, effort 9 +10 %, fpzip +13 %, pcodec, level 12 +17 %, TIFF float, zstd 19 +35 %, OpenEXR, PIZ +151 %, OpenEXR, ZIP +178 %.">
</picture>

Video: 14 clips at 1080p. Audio: 16 songs of MUSDB18-HQ and their 64 stems. Depth: rendered maps, not camera depth. All tables, and
the commands to repeat them: [docs/BENCHMARKS.md](docs/BENCHMARKS.md).

## Documentation

| Read | For |
|---|---|
| [Build](docs/BUILD.md) | Linux, macOS and Windows |
| [Benchmarks](docs/BENCHMARKS.md) | Results per codec and machine |
| [dcxa design](docs/DCXA.md) | How the audio codec works |
| [Tests and source files](docs/DEVELOPMENT.md) | Working on the code |
| [Contributing](CONTRIBUTING.md) | Reporting a problem, changing the code |
| [Security](SECURITY.md) | Reporting a security problem, files from strangers |

## Licence

[GPL-2.0-or-later](COPYING.GPLv2), or a commercial licence from the author: see [LICENSE.md](LICENSE.md).

Copyright © 2026 Sofia Budman. Not part of official FFmpeg. The test clip `test/bbb12.y4m` is from Big Buck Bunny, © 2008 Blender
Foundation, CC-BY 3.0.
Built with AI coding agents under my direction. Design, research questions and validation are mine.
