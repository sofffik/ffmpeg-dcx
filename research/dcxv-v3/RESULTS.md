# dcxv bitstream version 3 in libdcx 1.3.0: server check (2026-12-01)

GitHub runners, one job per OS: `test/v3_check.c` (libdcx, generic x86-64 -O2 build, AVX2 picked at run time) and the
lab decoders fast8 / fast8p (branch dcxv-fast-decode-lab) on the SAME machine. 9 Xiph clips, 30 frames, -g 250,
12 slices, median of 5 rounds, one thread unless noted. Every decode checked bit-exact against the source: all bit-exact
(scalar, AVX2 gathers, AVX2 permutes; 1 thread and all threads) on all three machines.

| clip | size v3 vs v2 | Intel 6975P: libdcx (gathers) vs v2 / lab fast8 fps vs libdcx | AMD 9V45: libdcx (permutes) vs v2 / lab fast8p | ARM N2 scalar vs v2 | x264 ultrafast vs v2 (Intel / AMD, earlier runs) |
|---|---|---|---|---|---|
| crowd_run | -0.15 % | 6.49x / 48.1 vs 47.5 | 6.06x / 46.2 vs 44.8 | 2.58x | 6.0 / 6.4 |
| park_joy | -0.11 % | 8.67x / 57.8 vs 57.4 | 8.23x / 55.0 vs 56.8 | 2.85x | 6.3 / 6.7 |
| pedestrian | +0.82 % | 7.88x / 72.0 vs 68.5 | 7.41x / 66.3 vs 66.8 | 2.25x | 5.8 / 6.4 |
| riverbed | +0.26 % | 10.68x / 80.4 vs 78.8 | 10.06x / 76.5 vs 77.5 | 2.64x | 5.9 / 6.3 |
| OldTownCross | -0.08 % | 5.69x / 47.3 vs 46.8 | 4.98x / 45.0 vs 46.3 | 2.36x | 5.6 / 5.7 |
| Boat 10-bit | +0.56 % | 6.96x / 50.3 vs 48.5 | 6.19x / 47.2 vs 46.6 | 2.37x | 6.1 / 5.9 |
| DinnerScene 10-bit | -0.82 % | 11.82x / 69.0 vs 65.2 | 11.71x / 65.0 vs 65.0 | 3.21x | 7.2 / 7.3 |
| FoodMarket 10-bit | -0.52 % | 10.46x / 62.3 vs 59.5 | 10.11x / 58.5 vs 57.7 | 3.06x | 7.0 / 7.1 |
| RitualDance 10-bit | +0.80 % | 7.94x / 68.0 vs 64.6 | 7.47x / 64.2 vs 63.8 | 2.28x | 6.3 / 6.5 |

- libdcx vs the lab decoder on the same machine: Intel -1..-5.5 %, AMD -3..+3 % (prediction was within ~5 %).
  Extra work in libdcx: packet copy into a padded buffer, lookup tables built per frame, output frame copy.
- Faster than x264 ultrafast on 9/9 clips (Intel) and 7/9 (AMD: crowd_run 6.06 vs 6.4, OldTownCross 4.98 vs 5.7), as in the lab.
- All threads (4 vCPU): v3 4.6-8.8x v2 (Intel), 4.6-10.7x (AMD).
- Scalar decoder: 2.1-3.3x v2 on x86, 2.3-3.2x on ARM.
- Sizes equal the lab's whole-file numbers within 0.03 points. Small or very easy clips grow (laptop clips: 360p +9.2 %,
  easy 10-bit 1080p +3.8 %): fixed table costs per frame, as measured in the lab.
- Laptop (i5-12450HX), 7 local clips incl. 4K and 360p: all bit-exact. FFmpeg Linux and Windows builds: ci_test.sh T1-T27 pass.

## Later run (2026-12-03)

The full comparison with encode speed, x265 and FFV1 in the same job, 60 frames, nine native 10-bit clips, per-clip ARM
numbers and the size against clip length is in `BENCH_2026-12-03.md`. Two figures above changed with it: on an AMD
EPYC 9V74 (Zen 4) version 3 is faster than x264 ultrafast on 5 of the 9 clips, not 7; and the size against version 2
is -0.33..+1.25 % at 60 frames and +0.78..+1.92 % at 250 frames, not -0.82..+0.82 %.
