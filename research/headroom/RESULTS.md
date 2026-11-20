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

Still running when this was written: the motion-memory diagnostic (`motiondiag.py`), decode speed
(`decbench.sh`), independent tiles for a GPU decoder (`tiles.py`) and motion search on the GPU (`gpums.py`).
