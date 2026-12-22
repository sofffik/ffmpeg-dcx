# Benchmarks

Sizes of other codecs are given relative to dcxv bitstream 2. Bitstream 3, the default, is about 0.5 % larger.

## Summary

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
16-bit 44.1 kHz stereo only; 24- and 32-bit are checked for exactness. Full tables and the design: [DCXA.md](DCXA.md).
