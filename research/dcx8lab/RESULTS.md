# dcx8lab RESULTS (2026-11-07; PREREG sha256 aafde906...)
Final coder: MED prediction, FFV1-style 5-gradient contexts (sign-folded), FFV1-style symbols, count-based
probability rate (1/(n+2), n<=120), starting probabilities learned on a separate training clip (250 s), confidence 8.
Dropped by the keep rule: bias correction, CALIC GAP predictor, luma/U-V contexts, two-rate, 15-bit probabilities.
| clip | dcx 12-frame groups | dcx every frame independent | FFV1 default | FFV1 best (-coder 2 -context 1 -slices 4) |
|---|---|---|---|---|
| TUNE 120 s | 26,853,512 | 28,579,198 | 29,680,160 | 27,154,756 |
| HOLD1 60 s | **20,302,173** | 21,428,625 | 23,334,734 | 20,493,720 |
| HOLD2 400 s | **17,789,413** | 19,203,316 | 20,422,925 | 17,808,672 |
All dcx runs decoded bit-exact. GATE: smaller than FFV1 best on both held-out clips: PASS (-0.9 %, -0.1 %).
Speed (lab, not optimised): 15 fps single thread at 360p; ~120 fps estimated with 8 groups in parallel (gate 100: PASS
as estimate, must be measured in the ffmpeg build). Caveat: starting probabilities trained on the same film (other scene).
Independent-frame mode beats FFV1 default by 8-9 % but loses to FFV1 best by 4.6-7.8 %.

## Addendum A result -- previous-frame blocks (16x16: spatial / previous / previous + spatial change), 12-frame groups
| clip | dcx + previous frame | FFV1 best | vs FFV1 best | x264 lossless | vs x264 |
|---|---|---|---|---|---|
| TUNE | 12,952,851 | 27,154,756 | -52.3 % | 12,212,075 | +6.1 % |
| HOLD1 | **12,589,209** | 20,493,720 | **-38.6 %** | 12,214,899 | +3.1 % |
| HOLD2 | **10,580,866** | 17,808,672 | **-40.6 %** | 9,321,568 | +13.5 % |
All bit-exact. GATE A (>= 10 % smaller than FFV1 best on both held-out clips): PASS. Lab speed 39 fps on 1 thread (360p).
Still behind x264 lossless by 3-14 %: no motion search yet (step 2).

## Addendum B result -- motion search + keyframe distance (2026-11-07)
Motion search (+-8 px, 16x16, vector = difference to neighbour median): only -0.5 % on TUNE (13.16 -> 13.09 MB).
The real gap to x264 was the KEYFRAME DISTANCE: x264 default keyint is 250, dcxv used 12. At equal distance dcxv wins:
| TUNE | x264 lossless | dcxv (+MV, LAMBDA 16) |
|---|---|---|
| keyframe every 12 | 13,840,990 | 13,081,323 (-5.5 %) |
| keyframe every 48 | 12,495,361 | 11,781,673 (-5.7 %) |
| x264 default 250 / dcxv 240 | 12,212,075 | 11,404,645 (-6.6 %) |
Held-out (scored once): HOLD1 dcxv g250 11,323,713 vs x264 default 12,214,899 (-7.3 %); g12 12,343,828 vs 13,393,698 (-7.8 %).
HOLD2 dcxv g250 9,176,118 vs 9,321,568 (-1.6 %); g12 10,315,073 vs 10,339,372 (-0.2 %). All bit-exact.
GATE B (smaller than x264 lossless default on both held-out clips): PASS.

## Addendum C result -- 1080p clip (TUNE1080, 96 frames from 120 s, one keyframe), all lossless, bit-exact
| codec | bytes | vs x264 veryslow |
|---|---|---|
| **dcxv lab: motion +-8 + half-pixel + 4-input NLMS** | **48,102,992** | **-1.1 %** |
| dcxv lab: motion +-8 + half-pixel | 48,233,021 | -0.9 % |
| x264 lossless, preset veryslow (strongest industry codec measured) | 48,646,292 | 0 |
| dcxv lab: motion +-8 (integer) | 49,050,142 | +0.8 % |
| x264 lossless, preset medium (default) | 50,083,475 | +3.0 % |
| dcxv in ffmpeg today (no motion), 1 slice / 8 slices | 50,267,630 / 50,585,664 | +3.3 / +4.0 % |
| x265 lossless medium / slow | 51,606,318 / 52,112,606 | +6.1 / +7.1 % |
| AV1 lossless (libaom, cpu-used 6) | 57,401,979 | +18.0 % |
| VP9 lossless | 66,918,154 | +37.6 % |
Where dcxv's bits go (motion, no half-pel): copied-from-previous pixels 68 % of pixels / 60 % of bits at 1.16 bits/px
(pixel noise that changes every frame); spatial pixels 23 % / 23 %; previous+change 9 % / 15 %; side info 0.3 %.
Tried and too small: search range 16 (no change), 16-input NLMS blend (worse), 4-input NLMS (-0.3 %).
Target "20 % smaller than x264" NOT reached: best is 1.1 % below x264 veryslow, 4 % below x264 default.

## Why the gains are small: the frames flicker randomly by one level (measured 2026-11-07)
1080p clip, calmest frame pair (19 -> 20, mean change 0.41 levels; busiest pair 56):
| | |
|---|---|
| pixels unchanged | 64.7 % |
| pixels changed by exactly +-1 | 32.1 % |
| changed by 2 / 3 / more | 2.1 % / 0.6 % / 0.5 % |
| how much a pixel's change resembles its neighbour's (1 same, 0 random) | 0.03 |
| flat 16x16 areas identical to the previous frame | 1.1 % of 2,029 |
| cost of storing that change with each pixel independent | 1.50 bits/pixel |
The +-1 flicker has no SIGNED spatial pattern, so no predictor of this family can guess its value; an exact codec must
store it. dcxv already spends only 1.16 bits per matched pixel, against a 1.50 bits/pixel independent-pixel cost.
SCOPE: this was measured only against block-motion + spatial-gradient predictors (dcxv, x264, x265, FFV1, AV1, VP9).
It is NOT a floor for every exact codec. It says nothing about method families that were not run here -- JPEG-XL
(modular/MA-tree), CM/mixing coders, multi-reference noise averaging, or signal-dependent (heteroscedastic) noise
models. Zero SIGNED correlation does not imply zero MAGNITUDE correlation, and only the magnitude side bounds what a
better context model can still take out. See research/floor/ for the re-measurement.

## Addendum D result -- B-frames (lab2.c), 1080p, keyframe every 250, all bit-exact
| clip | x264 veryslow | x264 medium | dcxv motion+half-pel | dcxv + B-frames | dcxv+B vs veryslow |
|---|---|---|---|---|---|
| TUNE1080 | 48,646,292 | 50,083,475 | 48,235,243 | 47,650,836 | -2.0 % |
| HOLD1080a | 42,987,939 | 43,879,216 | 43,658,508 | 43,759,114 | +1.8 % |
| HOLD1080b | 35,268,372 | 35,620,254 | 35,639,065 | 35,638,770 | +1.1 % |
GATE D (>= 10 % smaller than x264 veryslow on both held-out clips): FAIL. B-frames bought -1.2 % on TUNE and nothing on the
held-out clips. The raw -38 % of "average of previous + next frame" (zero motion, one calm frame) does not survive once
motion and half-pixel prediction are already used: they capture the same smooth change. At 1080p dcxv ~= x264 medium,
1-2 % behind x264 veryslow; the random +-1 flicker is what bounds this family of predictors on this film -- not a
floor for every exact codec (see the SCOPE note above).
