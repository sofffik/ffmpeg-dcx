# dcx8lab -- make dcx's 8-bit colour mode beat FFV1 (PREREG 2026-11-07)
Data: Big Buck Bunny 360p lossless y4m (Xiph), 4:2:0. Three 240-frame clips:
  TUNE  = from 120 s (all tuning decisions on this clip only)
  HOLD1 = from 60 s, HOLD2 = from 400 s (scored once, after tuning is frozen)
Baselines (all lossless, intra-only): current dcx colour mode; FFV1 level 3 at default settings (-slices 16, what the
360p run used); FFV1 at its BEST settings (-level 3 -coder 2 -context 1 -slices 4).
Coder variants (8-bit planar only; the float32 depth path is not touched): MED prediction, FFV1-style quantised-gradient
contexts, JPEG-LS-style bias correction, cross-plane contexts (luma activity for chroma, U residual for V).
Keep rule while tuning: keep a change only if TUNE bytes drop.
GATE (decides whether it ships into ffmpeg): smaller than BEST FFV1 on BOTH held-out clips, bit-exact decode on every
frame, and >= 100 fps encode at 360p with 8 threads.

## Addendum A (2026-11-07, before any temporal result): previous-frame prediction inside 12-frame groups
Per 16x16 block the encoder picks one of: spatial MED / previous frame same place / previous frame + spatial
gradient change (prev + L - prevL); the choice is coded with an adaptive bit context (mode of left and upper block);
residual contexts are split by mode. Same tuning rule on TUNE, then HOLD1/HOLD2 scored once.
GATE A: >= 10 % smaller than FFV1 best on BOTH held-out clips, bit-exact. x264 lossless (-qp 0, preset medium) reported too.

## Addendum B (2026-11-07, before any motion result): motion search
Per 16x16 block the encoder searches integer motion vectors (default +-8 px) in the previous frame; modes 1 and 2
use the displaced position (2 = displaced + spatial change). Vectors are coded as the difference from the median of
the left, upper and upper-right blocks' vectors, with adaptive contexts. Tuning on TUNE only (search range, cost
weight for vector bits); HOLD1/HOLD2 scored once.
GATE B: smaller than x264 lossless (-qp 0 -preset medium) on BOTH held-out clips, bit-exact.

## Addendum C (2026-11-07, after the full-1080p film lost to x264 by 4.3 %): diagnose at 1080p, then decide
Diagnostic only (no gate): 96-frame 1080p clips from 120 s (TUNE1080), 60 s and 400 s (HOLD1080a/b). Measure on TUNE1080:
dcxv in ffmpeg with 1 vs 8 slices; lab without motion vs motion search +-8 / +-16; x264 lossless default.
Decision gate for the next codec version: smaller than x264 lossless default on the FULL 1080p film, bit-exact.

## Addendum D (2026-11-07, before any B-frame result): B-frames
lab2.c = dcxv coder + motion (+-8, half pixel) with optional B-frames (I P B P B ...; B blocks: past copy, past+change,
future copy, average of both). TUNE1080 for checks; HOLD1080a/b scored once.
GATE D: dcxv with B-frames >= 10 % smaller than x264 lossless veryslow on BOTH held-out 1080p clips, bit-exact
(stretch goal from Sofi: 20 %).
