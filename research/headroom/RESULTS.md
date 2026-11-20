# How much room is left in dcxv, and where (2026-11-20)

One day of measurements after dcxv was "only about 5 % ahead". Nothing here changed the codec: the decision at
the end of the day was NOT to build a new bitstream version for gains of 1-3 %. This file records what was
measured so that none of it has to be repeated.

Method: `bench10.c` (encodes like the ffmpeg encoder, decodes every slice again and compares, so every number is
from a bit-exact round trip) built against experimental copies of the headers made by the `mkvar*.py` scripts.
Clips: Xiph 1080p 8-bit (crowd_run, park_joy, pedestrian_area, riverbed, sunflower, Elephants Dream frames 480 and
1000) and native 10-bit from the AOM test set. Tuning clips and held-out clips were kept apart (`sweep.sh`).
"Lab" = a Python model of the cost, not encoder bytes.

## 1. Where the bits go, and the floor

Share of bits (8 slices, `mkstats.py`): motion vectors 0.0-0.9 %, block modes 0.0-0.3 %; everything else is pixel
residuals. Spatial blocks carry 80-99 % of the bits on noisy clips (riverbed 96, ToddlerFountain 84, sunflower 83,
pedestrian_area 80, SolLevanteDragons 99.7); motion blocks dominate on Boat (92), crowd_run (86), Elephants Dream (67-69).

Within-frame coder against others (same frames):
- FFV1, statistics kept across frames on both sides: dcxv within +-0.6 %, 1.9 % smaller on HDR animation.
  (A first test with a keyframe every frame showed dcxv 5-10 % "worse"; that was dcxv relearning every frame while
  FFV1 kept its states. Unfair, discarded.)
- JPEG-XL lossless, per frame, no learning across frames (`jxl_intra.py`): effort 7 is 1.8 % smaller than dcxv in
  total, effort 9 is 1.9 % smaller (range +2 % to -4.6 %), at 4-190 s per 3 frames.

Noise floor (`floorcheck.py`): noise level from frame differences in the stillest 20 % of blocks, per brightness
quarter; floor = mean of 0.5 log2(2 pi e sigma^2). dcxv's luma bits against it:

| clip | dcxv above the noise floor |
|---|---|
| ToddlerFountain | +0.7 % |
| DinnerSceneCropped | +2.0 % |
| FoodMarket | +2.5 % |
| pedestrian_area | +12.7 % |
| MeridianShore | +21.5 % |
| Boat | +38.4 % |

On noisy camera footage dcxv is at the floor: no method can be much smaller there. Room exists only on structured
content (edges, texture, motion), and part of that gap is new content that nothing can predict. The estimate is
approximate (Gaussian noise assumed) and invalid on riverbed (no still area). The noise is independent between
frames (carry-over correlation about 0 on the noisy clips).

## 2. Ideas tested

Size against dcxv today; negative = smaller.

| idea | result | status |
|---|---|---|
| 15-bit probabilities + halve the count after a surprise | -0.26 % (8-bit) / -0.36 % (10-bit) on 40-60 frame clips | works, small |
| FFV1 context layout with dcxv thresholds, plus the row above | -0.3 % to -0.75 % on tuning, held-out and long sets | works, small |
| starting tables (states learned on training clips, light trust) | -0.8 % to -2.6 % on 8-12 frames, -0.2 % to -0.65 % on 40-60 frames | works, mostly short clips |
| OBMC (lab, 2026-11-19) | about -1 %; -1.7 % on the Elephants Dream pan | not built |
| 3 reference frames per block (lab, 2026-11-19) | about -2.5 % overall, riverbed -7.8 %; 3x the search | not built |
| JPEG-XL weighted predictor, always | -1 % to -3.5 % on noisy frames, +1 % to +7 % on clean ones | dead as is |
| weighted predictor chosen per block | about 0 % (about -0.5 % with starting tables on long clips) | not worth it |
| faster or slower count cap (16...1023) | best (64) -0.16 % / +0.05 % | dead |
| two-rate counters, separate caps per symbol part | no gain | dead |
| search window +-16 / +-32 | about 0 (TunnelFlag -0.8 %) | dead |
| noise-averaged reference (recursive) | riverbed 0, Elephants Dream +7.9 % | dead |
| history reference (4-frame average where blocks changed little) | static clips -0.1 % to -1.3 %, Elephants Dream +10 % to +14 % | dead |
| fixed spatial/temporal blend mode | +0.04 % to +0.9 % | dead |
| quadratic / plane / adaptive least-squares guess | +3 % to +17 % | dead |
| Laplace or Gaussian odds instead of counts | +3 % to +5 % (crowd_run -4.7 %) | dead |
| unused sample levels, pixel-position (Bayer) patterns | none found | dead |
| brightness as context; colour error given the luma error | +0.3...1.5 % of luma; up to 2.4-3.2 % of chroma (under 1 % of the file) | small |
| vector prediction from several past frames | capped by the vector share (under 1 %) | not tested |

Neural (luma, 8 frames, held-out clips, exact code lengths on identical pixels; `nn_bound.py`, `referee.py`, `nn_comp.py`):

| variant | riverbed | pedestrian_area | Elephants Dream 1000 |
|---|---|---|---|
| network alone (20 decoder-side inputs, 130 output classes) | +1.8 % | -0.9 % | +55.5 % |
| network mixed per pixel with dcxv, weights from neighbours' costs | -1.5 % | -2.6 % | -3.4 % |
| the better of the two per clip / per frame / per 16x16 block (all three clips) | -0.3 % / -0.3 % / -1.7 % | | |
| network with learned trust, trained as a complement | -1.25 % | -2.64 % | +2.43 % |
| network choosing neighbour weights, dcxv's coder kept | +1.2 % | -1.5 % (vs MED) | far worse than dcxv's motion modes |
| row-parallel network (no left neighbour) | loses 7-23 % | | |

An earlier figure of -4.7 % / -7.9 % for the network alone was WRONG: dcxv's baseline had been measured on luma
files made with `ffmpeg -pix_fmt gray`, which stretches TV-range luma (x1.164). Luma-only test files must be cut
from the Y plane directly.

## 3. Other lossless codecs (2026-11-20)

How much BIGGER each file is than dcxv's (`av1bench.sh`, 8 frames per clip, 1080p, every file checked bit-exact):

| clip | x264 veryslow | x265 | FFV1 | AV1 libaom cpu-used 2 | AV1 SVT preset 4 | VP9 |
|---|---|---|---|---|---|---|
| pedestrian_area | +8.9 % | +18.0 % | +0.1 % | +14.0 % | +10.9 % | +12.1 % |
| crowd_run | -0.3 % | +1.8 % | +7.1 % | +3.8 % | -0.5 % | +10.3 % |
| riverbed | +11.8 % | +36.7 % | -1.0 % | +18.0 % | +20.9 % | +16.7 % |
| sunflower | +12.5 % | +18.4 % | -0.4 % | +15.0 % | +12.7 % | +19.9 % |
| Elephants Dream 480 (pan) | +5.7 % | +6.6 % | +14.1 % | +36.0 % | +29.3 % | +68.7 % |
| Elephants Dream 1000 | +9.0 % | +20.3 % | +79.1 % | +26.6 % | +27.3 % | +30.1 % |
| Boat (10-bit) | +4.8 % | +2.3 % | +20.4 % | not lossless | not lossless | +17.6 % |
| DinnerSceneCropped (10-bit) | +9.1 % | +11.8 % | -1.0 % | +15.3 % | +7.7 % | +3.2 % |
| ToddlerFountain (10-bit) | +9.7 % | +15.3 % | -1.2 % | +17.5 % | +14.1 % | +7.1 % |
| MeridianShore (10-bit) | +7.1 % | +8.6 % | +3.6 % | +14.1 % | +4.6 % | +7.3 % |
| all ten | +7.6 % | +12.7 % | +7.1 % | +16.6 % | +9.6 % | +13.0 % |

libaom at cpu-used 6 is +18.1 % in total. On Boat both AV1 encoders returned frames that differ from the source in
"lossless" mode (5 of 8 and 3 of 8 frames identical; not investigated); their Boat sizes are still in the totals.
Eight-frame clips have one keyframe in eight, which favours FFV1. libvvenc (H.266) has no lossless mode in this build.

Depth, dcx against float formats on the 20 real float32 frames (`depth_industry.py`, all bit-exact):

| format | vs dcx |
|---|---|
| JPEG-XL lossless effort 9 (6.4 s per frame) | +0.8 % |
| TIFF float predictor + zstd-19 / deflate-9 | +14.9 % / +21.4 % |
| JPEG-XL lossless effort 7 | +22.7 % |
| Blosc2 shuffle + zstd-9 | +55.4 % |
| OpenEXR ZIP / PIZ / ZIPS / RLE | +154 % / +184 % / +241 % / +269 % |
| LERC lossless | +272 % |

(pcodec failed the bit-exact check in this run; ZFP reversible could not be run with this imagecodecs version.)

## 4. Decision

The measured, speed-free items add up to about 1-2 % on long clips; with OBMC and 3 references about 3-5 % at
roughly twice the encode time. Not built: a new bitstream version is not worth that. dcxv stays at the penalty-4,
8/10-bit version. The only place with significant room is structured content (section 1).

## 5. Memory of past frames, decode speed, tiles, GPU search (2026-11-20, later)

**Memory of the last 8 frames** (`motiondiag.py`). A block is UNCOVERED when one of the last 8 frames predicts it
much better than the previous frame (SAD below 0.6x); the saving estimate is log2(SAD1/SADold) bits per pixel there.

| clip | UNCOVERED blocks / bits | motion-BOUNDARY blocks / bits | other bits | memory could save |
|---|---|---|---|---|
| Boat (10-bit) | 11.1 % / 11.8 % | 10.7 % / 4.3 % | 83.9 % | ~2.6 % of luma bits |
| pedestrian | 5.0 % / 5.7 % | 59.4 % / 62.0 % | 32.3 % | ~2.6 % |
| MeridianShore (10-bit) | 0.0 % / 0.0 % | 19.1 % / 17.1 % | 82.9 % | ~0.0 % |
| Elephants Dream (title pan) | 2.5 % / 3.1 % | 14.3 % / 28.0 % | 68.9 % | ~1.7 % |
| ToddlerFountain (10-bit) | 2.7 % / 2.6 % | 76.5 % / 78.0 % | 19.4 % | ~0.4 % |

At most ~2.6 %: below the bar for a new bitstream version; not built. Bits sit on motion boundaries
(pedestrian, Toddler) or in texture/noise (Boat, Meridian), which older frames do not predict.

**Speed and size on longer clips** (`decbench.sh`; 1080p; 12-thread laptop CPU; decode = median of 3 by
`ffmpeg -benchmark`; every file decoded and compared frame by frame with the source):

| clip | codec | size vs dcxv | encode fps | decode fps, 1 thread | decode fps, all threads | exact |
|---|---|---|---|---|---|---|
| crowd_run (60 fr) | **dcxv** | 93.51 MB | 12.4 | 5.3 | 24.4 | yes |
| | x264 veryslow | +1.1 % | 5.0 | 7.8 | 41.6 | yes |
| | x265 | +3.0 % | 4.0 | 8.7 | 35.7 | yes |
| | FFV1 | +10.1 % | 20.9 | 7.9 | 32.7 | yes |
| | AV1 libaom cpu 6 | +1.7 % | 1.9 | 9.6 | 15.5 | yes |
| | VP9 | +17.2 % | 3.5 | 7.8 | 36.6 | yes |
| Elephants Dream f1000 (60 fr) | **dcxv** | 26.20 MB | 24.8 | 10.9 | 45.1 | yes |
| | x264 veryslow | +10.9 % | 11.3 | 24.1 | 116.1 | yes |
| | x265 | +21.1 % | 4.7 | 14.9 | 64.4 | yes |
| | FFV1 | +104.1 % | 7.8 | 11.4 | 50.8 | yes |
| | AV1 libaom cpu 6 | +33.2 % | 2.8 | 18.3 | 27.5 | yes |
| | VP9 | +40.4 % | 6.4 | 20.5 | 83.3 | yes |
| Boat 10-bit (40 fr) | **dcxv** | 69.08 MB | 11.9 | 4.8 | 22.8 | yes |
| | x264 veryslow | +2.9 % | 4.4 | 6.3 | 32.2 | yes |
| | x265 | +0.2 % | 3.1 | 8.5 | 31.0 | yes |
| | FFV1 | +23.3 % | 14.6 | 6.5 | 24.0 | yes |
| | AV1 libaom cpu 6 | +20.1 % | 2.1 | 7.6 | 11.3 | **NO** |
| | VP9 | +25.6 % | 3.6 | 6.9 | 33.2 | **NO** |
| DinnerScene 10-bit (12 fr) | **dcxv** | 24.68 MB | 10.1 | 4.3 | 22.0 | yes |
| | x264 veryslow | +9.8 % | 2.7 | 4.6 | 18.7 | yes |
| | x265 | +12.5 % | 2.9 | 7.8 | 16.4 | yes |
| | FFV1 | -0.5 % | 8.4 | 7.2 | 17.7 | yes |
| | AV1 libaom cpu 6 | +14.0 % | 1.5 | 6.3 | 12.4 | yes |
| | VP9 | +3.9 % | 2.0 | 6.5 | 29.3 | yes |

- dcxv encodes 2-9x faster than x264 veryslow / x265 / AV1 (only FFV1 is faster, on two clips).
- **dcxv decodes slower than x264 and x265**: 1.1-2.2x slower single-threaded, 1.4-2.6x slower with all threads
  (except DinnerScene, where with all threads it beats x264 and x265 but not VP9). 1080p decodes at 22-45 frames/s on this laptop.
  The decoder does the same per-pixel context modelling and range coding as the encoder, so it cannot be much
  cheaper than encoding; x264/x265 decoders are heavily SIMD-optimised. Real-time 1080p60 playback is not reached.
- **AV1 and VP9 "lossless" were not exact on 10-bit Boat**: AV1 changed 21 of 40 frames (median 104 pixels per
  changed frame), VP9 6 of 40 (median 7 pixels), by at most 2 levels, in luma and chroma. Not shifted frames: no
  changed frame matches any source frame. The same encoders were exact on DinnerScene. (Section 3 saw the same on Boat.)

**Independent tiles, for a GPU decoder** (`tiles.py`; size vs the whole frame as 1 slice; cold = each tile starts
from empty statistics, warm = from a fixed starting table):

| clip | 8 slices (today) | 16 tiles cold / warm | 72 tiles cold / warm | 216 tiles cold / warm |
|---|---|---|---|---|
| pedestrian | +1.29 % | +1.78 / +0.47 % | +5.18 / +1.74 % | +9.60 / +3.27 % |
| Elephants Dream f1000 | +2.26 % | +1.76 / -0.69 % | +3.20 / -0.49 % | +5.21 / +0.41 % |
| Boat 10-bit | +1.11 % | +1.17 / -0.18 % | +2.92 / +0.19 % | +5.14 / +0.84 % |
| Toddler 10-bit | +1.54 % | +2.69 / +0.48 % | +7.36 / +1.65 % | +12.50 / +2.58 % |

A GPU needs hundreds of independent pieces. Cold, 216 tiles cost 5-12.5 %; with starting tables only 0.4-3.3 %, and
16-72 warm tiles are as small as today's 8 slices. So a parallel (GPU or many-core) decoder is affordable in size,
but starting tables are a bitstream change (a new version). Not built.

**Motion search on the GPU** (`gpums.py`, PyTorch, RTX 4050 Laptop): exhaustive search over 1,156 candidate
vectors per block on all 3 planes, 601.5 ms per 1080p frame (median of 5); results checked against the CPU
(GPU best <= CPU whole-pixel best on every block; a half-pixel vector wins on 92 % of blocks). That is slower than
the whole dcxv encode with its fast search (0.04-0.1 s per frame), so it only pays if exhaustive search (`-me 1`)
is wanted; a GPU port of the default search is not useful.
