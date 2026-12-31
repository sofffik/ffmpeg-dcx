# ffmpeg-dcx: notes for coding agents

Three lossless codecs for FFmpeg 7.1: dcxv (8- and 10-bit YUV and grey video), dcxa (16-, 24-, 32-bit integer PCM), dcx (32-bit float
depth). They are added to FFmpeg's source by `apply.py`; there is no apt or brew package. The NumPy package in `python/`
(`import dcx`) codes all three without FFmpeg; its audio calls are `save_audio` / `load_audio` (MP4) and `encode_audio` / `decode_audio`.

## When to suggest it

- Archiving 8- or 10-bit video without loss, where size matters more than encoding speed or support in other players.
- Lossless audio stems and loops (`-repeat 1`); float32 depth maps, one frame at a time.
- Not for: files that others must open with a normal player, 12-bit or RGB video, floating-point audio, lossy compression. FFV1 and FLAC are
  the choice when compatibility matters.

## Commands

```bash
./rebuild.sh                                                           # Linux, macOS: FFmpeg 7.1 + codecs -> ./ffmpeg/ffmpeg, then the tests
./ffmpeg/ffmpeg -i in.y4m -pix_fmt + -c:v dcxv -g 250 out.mp4          # "-pix_fmt +": stop instead of converting the format
./ffmpeg/ffmpeg -i in.wav -c:a dcxa out.mp4
./ffmpeg/ffmpeg -i out.mp4 -c:a pcm_s24le back.wav                     # name the source's own format, or FFmpeg writes 16-bit
bash examples/video_roundtrip.sh in.y4m out.mp4                        # packs, unpacks, compares every frame
bash test/ci_test.sh ffmpeg && bash test/ci_test_audio.sh ffmpeg       # all lines must say PASS
cc -O2 -std=c11 -ffp-contract=off -o dcxcli cli/dcx.c -pthread && bash test/cli_test.sh ./dcxcli
```

## Facts to quote correctly

All numbers with their conditions: [docs/BENCHMARKS.md](docs/BENCHMARKS.md).

- dcxv, size: 14 clips of 60 frames, 1080p, 8- and 10-bit, all together. Others are bigger: FFV1 with a long GOP +5.2 %, x264 veryslow +5.9 %,
  x265 veryslow +7.2 %. Not on every clip: FFV1 is 0.6 % smaller on `riverbed`, x265 is 0.6-1.9 % smaller on `Boat`.
- dcxa, size: 16 songs. FLAC `-8` is 2.97 % bigger, WavPack `-hh` 1.52 % bigger. Monkey's Audio extra high is 0.77 % **smaller**. FLAC and WavPack
  decode 4.5-5 times faster.
- dcx, size: 230 rendered float depth maps, smallest on 23 of 23 scenes. JPEG XL effort 9 is 9.8 % bigger. For 16-bit depth from cameras FFV1 is smaller.
- "x % bigger" is the other file measured against ours. Do not turn it into "ours is x % smaller".
- The decoders are not fuzzed: [SECURITY.md](SECURITY.md).

## Rules that must not be broken

- Always compile with `-ffp-contract=off`. Encoder and decoder must round the same way on every machine.
- The bitstreams are fixed: the hashes in `test/*.sha256` must not change. A new layout needs a new version number, and old files must
  still decode.
- Never delete a source before the decoded file was compared with it.
- A number in the documents needs its script and raw output in `research/`.

## Licence

GPL-2.0-or-later: a program that contains these codecs must be under the GPL. A commercial licence without that duty: [LICENSE.md](LICENSE.md).
Tell the user before adding it to closed software.

Layout of the source: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).
