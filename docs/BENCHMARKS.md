# Benchmarks

**Corrected on 2026-12-23.** Until then FFV1 had been measured with `-g 1`, which costs it about 5 %, x265 only with the preset medium, and dcx only
on frames that are not public. The three were measured again: [`research/fair-2026-12-23`](../research/fair-2026-12-23) holds the scripts, the
predictions and the raw outputs, and `python docs/make_charts.py` prints the tables from them.

## Summary

Every number is a bit-exact round trip on public test material (video: Xiph and AOM test sets; audio: MUSDB18-HQ).

| codec | against | result |
|---|---|---|
| **dcxv** size | 14 clips x 60 frames, 1080p, 8- and 10-bit, all together | theirs are bigger: FFV1 with a long GOP +5.2 %, x264 veryslow +5.9 %, x265 veryslow +7.2 %, x265 medium +9.6 % |
| **dcxv** size, clip by clip | the same 14 clips | smaller than x264 veryslow on 14, than x265 veryslow on 13, than FFV1 on 13 (12 with 12 slices) |
| **dcxv** encoding | same 14 clips, Intel and AMD servers | 6.5-8.8x less CPU time than x264 veryslow, 6.4-7.2x less than x265 medium. **FFV1 needs 0.6x and x264 ultrafast 0.2x of our CPU time** |
| **dcxv** decoding (bitstream 3, the default) | one thread | Intel: faster than x264 ultrafast on 14 of 14 clips, 4-9x faster than x265 and FFV1. AMD Zen 4: about level with x264 ultrafast. ARM Neoverse-N2 (NEON decoder): faster than x264 ultrafast on 10 of 14 clips, 2.7-4.9x faster than x265 and FFV1 |
| **dcxa** size, 16 songs | FLAC `-8`, WavPack `-hh`, official tools | theirs are bigger: +2.97 %, +1.52 %; dcxa smaller on 16 of 16 |
| **dcxa** size, 16 songs | Monkey's Audio extra high | **Monkey's is 0.77 % smaller**, at about the same decoding speed |
| **dcxa** size, 64 stems | FLAC, WavPack, Monkey's Audio (dcxa `-repeat 1`) | theirs are bigger: +9.5 %, +10.6 %, +6.3 % |
| **dcxa** decoding | FLAC, WavPack | **dcxa is 4.5-5x slower**: 167x real time against 760-850x |
| **dcx** size | ten settings of six other coders, 230 float depth maps of MPI Sintel, 23 scenes | dcx smallest on 23 of 23 scenes: JPEG XL effort 9 +9.8 %, fpzip +12.5 %, pcodec +17.2 %, TIFF float with zstd 19 +34.7 %, OpenEXR PIZ +151 %, ZIP +178 % |
| **dcx** speed | the same maps, one thread | 37 ms to encode, 39 ms to decode a map. **fpzip 15 and 16 ms; pcodec decodes in 1.2 ms**; JPEG XL effort 9 encodes in 876 ms |

## dcxv against the strongest settings (2026-12-23)

126 files, every one decoded and compared with its source. Bitstream 3, `-g 250`. The 8-bit clips ran on an AMD EPYC 9V74, the 10-bit clips on an
Intel Xeon 6975P, so compare speeds only within a column. Sizes are above dcxv; decoding is frames per second on one thread.

| codec | size, 5 clips 8-bit | size, 9 clips 10-bit | size, all 14 | encode CPU against dcxv | decode 8-bit | decode 10-bit |
|---|---|---|---|---|---|---|
| **dcxv** | 398.9 MB | 946.8 MB | 1345.7 MB | 1 | 40.2 | 53.1 |
| dcxv bitstream 2 | -0.5 % | -0.3 % | -0.4 % | 1.5x | 5.6 | 5.4 |
| FFV1, `-g 250`, 4 slices | +5.2 % | +5.2 % | +5.2 % | 0.6x | 9.1 | 7.7 |
| FFV1, `-g 250`, 12 slices | +5.4 % | +5.0 % | +5.1 % | 0.6x | 8.9 | 7.7 |
| FFV1, `-g 1`, 12 slices | +12.9 % | +9.2 % | +10.3 % | 0.6x | 8.8 | 7.7 |
| x264 veryslow | +4.3 % | +6.6 % | +5.9 % | 8.0x | 10.3 | 6.0 |
| x265 veryslow | +8.1 % | +6.9 % | +7.2 % | 73x | 10.7 | 8.6 |
| x265 medium | +10.7 % | +9.1 % | +9.6 % | 6.7x | 11.0 | 9.0 |
| x264 ultrafast | +23.5 % | +26.4 % | +25.5 % | 0.2x | 38.4 | 34.9 |

**Where dcxv loses:** on `riverbed` FFV1 is 0.6 % smaller, and on `Boat` x265 is 0.6 % (medium) to 1.9 % (veryslow) smaller. On `SolLevanteDragons`
FFV1 with 12 slices is 0.1 % smaller. AV1 and VP9 were not measured again and are left out.

## dcx on public depth maps (2026-12-23)

MPI Sintel, training set, depth as 32-bit float, 1024 x 436; 10 maps of each of 23 scenes, 410.7 MB. AMD EPYC 9V74, one thread, one run for the times.
These maps are rendered. Depth from real cameras is mostly 16-bit; there FFV1 is smaller.

| coder | size | against dcx | encode, ms a map | decode, ms a map |
|---|---|---|---|---|
| **dcx** | 30.6 % of raw | | 36.9 | 39.1 |
| JPEG XL, effort 9 | 33.6 % | +9.8 % | 876 | 34.6 |
| fpzip | 34.4 % | +12.5 % | 15.0 | 16.2 |
| pcodec, level 12 | 35.8 % | +17.2 % | 184 | 1.2 |
| JPEG XL, effort 7 | 36.8 % | +20.4 % | 100 | 27.9 |
| TIFF float predictor, zstd 19 | 41.2 % | +34.7 % | 314 | 5.6 |
| TIFF float predictor, deflate 9 | 44.7 % | +46.4 % | 52.3 | 6.3 |
| OpenEXR PIZ | 76.6 % | +151 % | 56.2 | 13.4 |
| zstd 19 | 77.0 % | +152 % | 224 | 3.0 |
| OpenEXR ZIP | 85.1 % | +178 % | 20.7 | 5.7 |

## dcxv on three kinds of machines (2026-12-03)

Sizes here are relative to dcxv bitstream 2; bitstream 3 is about 0.4 % larger. **FFV1 ran with `-g 1` and x265 with the preset medium: for sizes use the
table above.**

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
