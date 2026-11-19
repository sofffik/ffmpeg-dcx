# dcxv 10-bit samples (2026-11-19)

dcxv now codes 10-bit video: `yuv420p10`, `yuv422p10`, `yuv444p10`, `gray10` (samples in 16-bit words).

## How it is built

- `dcx/dcxv_core.h` keeps what does not depend on the sample size (models, symbol coder, constants).
- `dcx/dcxv_template.h` is the rest of the coder with the sample type and value range as macros. `dcxv_core.h`
  includes it twice: once for 8-bit (the original names) and once for 10-bit (every name ends in `_10`).
- The 8-bit instance is token for token the old code. Checked with `research/speed/encbench.c` built against the
  old and the new header: identical bytes on 5 runs (1080p and 360p clips, 1/3/4/8 slices, fast and exhaustive
  search), same speed. Test T15 (8-bit packet hash) is unchanged.
- Bitstream: the packet header is unchanged (version 2). The format code gives the sample size: codes 1-4 are
  8-bit as before, codes 5-8 are the four 10-bit layouts. An older decoder rejects codes 5-8 as invalid data.
  The dcx (per-frame) codec does not accept the 10-bit codes.
- Differences for 10-bit, all part of the format for codes 5-8 except the last:
  residuals wrap modulo 1024; the edge default is 512; the context quantiser thresholds are 0, 4, 12, 28, 60
  (first-order) and 0, 16 (second-order), i.e. the 8-bit ones times 4 with exact zero kept as its own level;
  the encoder's vector penalty is 8 (encoder only).

## Tests

`test/ci_test.sh` T16-T20 on `test/bbb6_10bit.yuv` (6 frames 320x180 of Big Buck Bunny; each 10-bit sample is the
sum of a 2x2 group of the 8-bit clip, so the low bits are real): 4:2:0 round trip, 8-thread decode and reported
pixel format, exhaustive search, the same samples read as 4:2:2 / 4:4:4 / grey, and a packet hash that pins the
10-bit bitstream. Result: 20/20 on the Linux and the Windows build, which write identical 10-bit packets; three 8-bit
1080p clips encoded by the new build are byte-identical to the files of the build before this change. `bench10.c` (this folder) encodes and decodes every slice without FFmpeg and compares.

## Choosing the 10-bit thresholds and penalty

No native 10-bit footage was reachable on the day (media.xiph.org timed out), so 10-bit clips were made from the
8-bit 1080p clips by summing 2x2 sample groups: 960x540, real camera noise and motion, values 0-1020.
Tuning clips: crowd_run, sunflower, Elephants Dream 480. Held-out: park_joy, pedestrian_area, riverbed,
Elephants Dream 1000. Harness, 4 slices, total bytes of the three tuning clips against the 8-bit thresholds:

| first-order thresholds | second-order | total |
|---|---|---|
| 0, 1, 3, 7, 15 (the 8-bit ones) | 0, 4 | 0 |
| 0, 2, 6, 14, 30 | 0, 8 | -0.28 % |
| 0, 3, 7, 15, 31 | 0, 8 | -0.18 % |
| 1, 3, 7, 15, 31 | 1, 9 | +0.53 % |
| 3, 7, 15, 31, 63 | 3, 19 | +1.34 % |
| 0, 3, 9, 21, 45 | 0, 12 | -0.37 % |
| 1, 5, 13, 29, 61 | 3, 19 | +0.40 % |
| 0, 2, 5, 11, 23 | 0, 6 | -0.14 % |
| **0, 4, 12, 28, 60** | **0, 16** | **-0.39 %** |

Every table that merges exact zero with small values loses on the clean clip (Elephants Dream +2 to +6 %).
Held-out check of the chosen table against the 8-bit one: -1.26 % in total, better on 3 of 4 clips
(Elephants Dream 1000 is +0.7 %). Vector penalty with the chosen table, tuning clips: 16 -> 0, 8 -> -0.11 %,
4 -> -0.12 %, 32 -> +0.60 %; 8 was taken.

## First comparison (derived 10-bit clips, not native 10-bit footage)

All lossless and verified bit-exact (x264 high 4:4:4 predictive 10-bit `-qp 0`, x265 `lossless=1`, FFV1 level 3
`-coder 2 -context 1 -slices 4`). dcxv from the ffmpeg build, `-g 250 -slices 8`, every file decoded and
compared bit-exact. How much BIGGER each rival's file is:

| clip | dcxv | x264 veryslow | x264 medium | x265 | FFV1 |
|---|---|---|---|---|---|
| crowd_run | 6.83 MiB | +3.4 % | +5.2 % | +3.6 % | +8.7 % |
| sunflower | 4.72 MiB | +3.7 % | +4.3 % | +4.3 % | +8.5 % |
| Elephants Dream 480 (pan) | 5.14 MiB | -0.7 % | +0.3 % | -1.7 % | +40.2 % |
| park_joy (held-out) | 6.18 MiB | +2.2 % | +3.3 % | +1.9 % | +4.3 % |
| pedestrian_area (held-out) | 4.64 MiB | +3.4 % | +4.0 % | +7.7 % | +2.9 % |
| riverbed (held-out) | 4.20 MiB | +8.7 % | +9.3 % | +22.2 % | -3.8 % |
| Elephants Dream 1000 (held-out) | 5.45 MiB | +13.9 % | +16.1 % | +13.8 % | +91.5 % |
| all seven | 37.15 MiB | +4.8 % | +6.0 % | +6.8 % | +22.3 % |

dcxv is smallest on 5 of 7; x265 wins the pan by 1.7 % and FFV1 wins riverbed by 3.7 %.

Limits of this comparison: the clips are derived from 8-bit footage (a native 10-bit camera has more noise in
the low bits), they are 960x540 and 8-24 frames long, and three of them were used to choose the thresholds.
Superseded by the native-footage table below; still to do: 10-bit in the 9-clip benchmark.

## Native 10-bit footage (2026-11-19, later the same day)

Nine 1080p 10-bit 4:2:0 clips from the AOM common test set on media.xiph.org (a2_2k and hdr2_2k), first 12 frames
of each: seven camera clips, MeridianShore (HDR camera) and SolLevanteDragons (HDR animation). None of them was
used to choose anything. dcxv from the ffmpeg build, `-g 250 -slices 8`; every dcxv file decoded and compared
bit-exact; x264, x265 and FFV1 checked lossless on every clip. How much BIGGER each rival's file is:

| clip | dcxv | x264 veryslow | x264 medium | x265 | FFV1 |
|---|---|---|---|---|---|
| Aerial3200 | 22.42 MiB | +2.4 % | +2.8 % | +2.7 % | +11.0 % |
| Boat | 19.88 MiB | +4.4 % | +5.4 % | +1.8 % | +22.2 % |
| DinnerSceneCropped | 23.54 MiB | +9.8 % | +10.4 % | +12.5 % | -0.5 % |
| FoodMarket | 22.99 MiB | +7.6 % | +8.1 % | +10.0 % | +0.3 % |
| MeridianShore | 18.38 MiB | +7.2 % | +7.7 % | +8.6 % | +4.0 % |
| RitualDance | 13.55 MiB | +8.7 % | +9.2 % | +14.3 % | +4.3 % |
| SolLevanteDragons | 14.22 MiB | +7.9 % | +7.9 % | +16.4 % | +1.6 % |
| ToddlerFountain | 24.85 MiB | +10.6 % | +11.3 % | +16.2 % | -0.6 % |
| TunnelFlag | 21.25 MiB | +3.1 % | +4.2 % | +4.9 % | +3.5 % |
| all nine | 181.08 MiB | +6.8 % | +7.4 % | +9.4 % | +5.0 % |

dcxv is smaller than x264 and x265 on all nine and smallest overall on seven; FFV1 is 0.5 % and 0.6 % smaller on
the two noisiest clips (DinnerSceneCropped, ToddlerFountain).

Threshold check on the same nine clips (harness, 8 slices, total bytes against the chosen table 0,4,12,28,60):
the 8-bit table +1.10 %, the x2 table +0.51 %, an x8 table (0,8,24,56,120 / 0,32) -0.13 % overall but +1.43 % on
the animation. The chosen table stands; no format change.

Limits: 12 frames per clip, so one frame in twelve is a keyframe, which is far more than in a real encode
(`-g 250`) and favours the per-frame coder FFV1. Longer runs of these clips belong in the 9-clip benchmark.
