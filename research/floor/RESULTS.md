# Is the "+-1 flicker floor" real, and what is still on the table? (2026-11-19)

Re-opens the 2026-11-07 conclusion in `research/dcx8lab/RESULTS.md` that the random +-1 frame-to-frame
flicker is a floor. Two things were wrong with how that was stated: it measured only the SIGNED spatial
correlation of the residual, and it generalised from one predictor family to "every exact codec".

Data: the three 360p Big Buck Bunny clips from the dcx8lab pre-registration (`C:\tmp\dcx8lab`),
TUNE = 120 s, HOLD1 = 60 s, HOLD2 = 400 s. 12 frames each. Luma only.
Method: real integer +-8 search plus half-pixel refinement per block, i.e. what dcxv actually does, then
the EXACT prequential (Dirichlet/KT) codelength of an adaptive coder using dcxv's own context. Prequential
cost charges for context dilution, so a context with more bins cannot win by overfitting the sample.
Scripts: `floor.py` (context designs), `multiref2.py` (multi-reference), `obmc.py` (block size / OBMC),
`final.py` (the only honest table: residual bits PLUS motion-vector bits).

## 1. The floor was measured on the wrong statistic

| | 2026-11-07 | re-measured |
|---|---|---|
| how much a residual resembles its left neighbour, SIGNED | 0.03 | 0.19 |
| how much it resembles it in MAGNITUDE | not measured | **0.59** |

Zero signed correlation does not mean the residual field is structureless: the noise is heteroscedastic
(loud where the picture is busy, quiet where it is flat). So the ceiling argument did not hold as written.

It does not follow that there is free money, because dcxv's context already exploits it -- see 2.

## 2. Context changes: all dead

Residual bits per pixel, TUNE clip, 1 reference. dcxv's context today = signed quantised temporal change at
the three causal neighbours (dL, dT, dTR), sign folded, 666 contexts.

| context design | bits/px | vs dcxv |
|---|---|---|
| **A dcxv today (signed q11 x3)** | **2.833** | **0** |
| B magnitude/activity instead of signed | 2.916 | +2.9 % |
| C luma level of the prediction (signal-dependent noise) | 3.350 | +18.2 % |
| D A x luma | 2.974 | +5.0 % |
| E activity x luma | 2.916 | +2.9 % |
| F A x activity | 2.873 | +1.4 % |
| G A x activity x luma | 3.042 | +7.4 % |
| Z no context at all | 3.547 | +25.2 % |
| A + second-order neighbours dLL, dTT (as the spatial path has) | -- | **+5 to +9 %** on all 3 clips |

DEAD, all of them. The signed q11 quantiser is already a magnitude code (its levels are |d| thresholds), so
the activity context is redundant with it; everything richer dilutes faster than it informs. The inter path
should NOT be given the spatial path's five-neighbour context.

Also dead: blending the spatial MED prediction with the temporal one, (MED + ref)/2 -- residual VARIANCE drops
(18.4 vs 22.7) but bits go UP 11 %, because the blended residual no longer matches the temporal context.
Lower variance is not lower entropy.

## 3. Prediction changes: measured WITH the vector cost

This is the table that counts. Earlier passes counted only residual bits, which silently subsidises every
variant that codes more vectors. Vectors are charged as dcxv charges them: vector minus the median of the
left/upper/upper-right blocks' vectors, adaptively coded.

TOTAL bits per pixel (residual + vectors), vs `1ref 16x16 plain` = dcxv today:

| variant | TUNE | HOLD1 | HOLD2 | verdict |
|---|---|---|---|---|
| 1ref 16x16 plain (dcxv today) | 0 | 0 | 0 | -- |
| **1ref 16x16 + OBMC** | **-1.99 %** | **-0.41 %** | **-0.23 %** | **only change positive on all three** |
| 1ref 8x8 plain | +0.74 % | +1.71 % | +4.81 % | DEAD |
| 1ref 8x8 + OBMC | -1.33 % | +2.78 % | +6.69 % | DEAD |
| 1ref 32x32 plain | +0.85 % | +1.37 % | +0.89 % | DEAD |
| 2ref average | -2.50 % | +2.59 % | +0.98 % | DEAD held-out |
| 2ref average + OBMC | -3.49 % | +2.61 % | +1.08 % | DEAD held-out |
| **3ref average** | **-5.64 %** | **-1.06 %** | **-2.67 %** | positive on all three, weak held-out |
| 4ref average | -5.18 % | +2.45 % | +2.83 % | DEAD held-out |

Before the vector cost was charged, 8x8 looked like -1.3 / -4.7 / -6.0 % and 4ref like -7.3 / -2.5 / -7.4 %.
Both were artefacts of not paying for side information. 8x8 quadruples the vector field (0.0745-0.1381 b/px
against a 0.95-2.65 b/px total) and that is larger than everything finer motion buys.

Multi-reference works by NOISE AVERAGING, not by finding better motion: averaging N independently searched
references drives reference noise variance from 2*sigma^2 towards sigma^2. The gain saturates at 3 and
reverses at 4, where the fourth vector field costs more than the shrinking variance saves. Note this is a
DIFFERENT design from the Addendum D B-frame test that failed on 2026-11-07: no reordering, no B-frames, and
averaging is the default prediction rather than one competing block mode.

Also dead: sampling references t-2..t-4 at `round(k * mv1)` to avoid searching and coding extra vectors
(+7 to +26 % on all three clips). Motion is not locally linear enough over 4 frames for vector reuse.

## 4. What this leaves

OBMC at 16x16 is free (no new side information) and positive on all three clips, but small.
3-reference averaging is worth 1-3 % held-out here, and costs 3x the motion search.
Neither is near the 20 % stretch goal, and nothing in this family looks like it ever will be.

CAVEAT on these numbers: 360p Big Buck Bunny is CGI, calm, and two of the three clips sit at ~0.95 bits/px,
where the vector field is 3 % of the file. Vector cost per pixel is independent of resolution at a fixed block
size, so the expectation was that multi-reference would look BETTER at 1080p. Section 5 tested that and it
did not hold.

## 5. 1080p retest on five Xiph clips (2026-11-19, `test1080b.py`)

First 8 frames of each clip, luma, residual + vector bits. Two changes against section 3: the search range
grows with temporal distance (+-8 / +-16 / +-24 for t-1 / t-2 / t-3), and a per-block variant chooses between
the 1-reference and the 3-reference-average prediction by absolute error (one mode bit per block charged).

| clip | 1ref + OBMC | 3ref average (whole frame) | per-block 1ref vs 3ref | per-block + OBMC |
|---|---|---|---|---|
| riverbed | -1.40 % | -6.88 % | **-7.77 %** | -6.45 % |
| pedestrian_area | -1.12 % | +4.54 % | **-3.01 %** | -3.63 % |
| crowd_run | -0.38 % | +1.99 % | -0.57 % | -0.33 % |
| park_joy | -0.27 % | +6.57 % | -0.49 % | -0.06 % |
| sunflower | -2.49 % | +5.19 % | +0.99 % | -0.77 % |
| **all five (total bits)** | **-1.03 %** | +1.7 % (four clips) | **-2.51 %** | -2.39 % |

- 3-reference averaging on the whole frame is DEAD: it loses on four of five clips. With the +-8 search of
  section 3 it lost 4.32 % on crowd_run; the wider search reduced that to 1.99 % but did not reverse it.
- Per-block selection is positive on four of five and worth 2.5 % overall, almost all of it on the two
  noisy, slow clips (riverbed, pedestrian_area). It needs three motion searches per frame.
- OBMC alone is positive on all five 1080p clips and all three 360p clips, with no side information.
- The two do not add up (-2.39 % together): both work by damping reference noise.
- Known pessimism: all three vector fields are charged for every block, also for blocks that choose the
  single reference. A real bitstream would send the extra vectors only where the 3-reference mode is used
  (sunflower's +0.99 % is this overcharge: residual -0.075 b/px, vectors +0.104 b/px).
- The 360p prediction that multi-reference would look better at 1080p was wrong. What decides it is how well
  the older frames still match (motion speed and noise level), not resolution.

Lab estimate (prequential cost with dcxv's context), not encoder bytes.

## 6. Lossy-origin recompression gate (2026-11-19, `lattice2.py`): JPEG family only

Question: is the quantiser lattice of an earlier lossy encode still readable in the decoded pixels?
Statistic: characteristic-function magnitude S of the block-DCT coefficients (1 = on a lattice, 0 = continuous),
step searched only up to the spread of the data. `lattice.py` (v1, distance to nearest multiple) is kept only
as a record: it was vacuous, the never-compressed source passed it.

| source (360p BBB, re-encoded then decoded) | S | verdict (gate: S >= 0.50 and >= 2x the clean source) |
|---|---|---|
| clean source, never lossy | 0.33 | null |
| MJPEG q5 / q12 | 0.97 / 0.98 | PASS |
| H.264 intra only, deblocking off | 0.52 | FAIL |
| H.264 intra only, deblocking on | 0.45 | FAIL |
| H.264 normal | 0.40 | FAIL |

The idea works only for JPEG-family sources. It does not improve dcxv on ordinary video and is PARKED.

## 7. Why dcxv loses on Elephants Dream (2026-11-19): the encoder's vector penalty

Benchmark (results.csv, 9 clips, 5 runs): dcxv is smallest on 8 clips and +8.7 % behind x264 veryslow
(+11.5 % behind x265) on elephants_dream. Two 60-frame sections of the Xiph 1080p file, real encoders:

| section | content | dcxv (1 slice) vs x264 veryslow | brightness only | colour planes only |
|---|---|---|---|---|
| frames 480-539 | steady camera pan over a smooth, clean floor | **+7.4 %** | +4.9 % | **+20.9 %** |
| frames 1000-1059 | fixed camera, moving characters | -11.0 % | -12.2 % | +0.2 % |

Ruled out on the losing section: x264 weighted prediction (off: no change), B-frames (x264 uses none here),
quarter-pixel motion for dcxv (lab, `qpel.py`: -0.4 %; the 6-tap filter is +2 to +6 % worse on every clip),
colour planes reusing brightness vectors or 8x8 colour blocks (lab, `chroma.py`: worse on 6 of 7 clips).
The dcxv keyframe is SMALLER than x264's in both sections; the loss is all in predicted frames.

Decisive test, synthetic: one frame of the section moved by an exact whole-pixel pan (prediction can be
perfect). x264 veryslow 2.4 KB per frame, dcxv 136 KB (-me 0) / 110 KB (-me 1). A frozen frame costs dcxv
7.3 KB per frame against x264's 0.06 KB (the 0.022 bit per sample floor of the probability clamp).

Cause: `DCXV_LAMBDA 16` in `dcxv2_decide`. The search and the mode decision add 16 units of absolute error
per half-pixel of vector difference from the neighbour-median prediction. On noisy footage block errors are
in the thousands and this is negligible. On clean, smooth content a block's spatial error is often below
the penalty, so the block is coded spatially with a zero vector; the zero vector then spoils the prediction
for the next block, and whole smooth regions fall out of motion compensation. Colour planes are smoothest,
hence the +21 %.

Sweep with the standalone harness (`research/speed/encbench.c`, scratch copy of the header with the penalty
as a build flag; at 16 it reproduces the ffmpeg build's bytes exactly), 1 slice, total bytes vs penalty 16:

| clip (frames) | penalty 8 | penalty 4 | penalty 2 | penalty 0 |
|---|---|---|---|---|
| synthetic exact pan (30) | -60.5 % | -71.6 % | -73.8 % | -75.4 % |
| elephants_dream 480-539 (60) | -7.35 % | **-10.97 %** | -11.34 % | -11.32 % |
| elephants_dream 1000-1059 (60) | +0.27 % | +0.47 % | +0.59 % | +0.82 % |
| crowd_run (12) | -0.05 % | -0.04 % | -0.03 % | 0.00 % |
| park_joy (12) | -0.01 % | +0.02 % | +0.08 % | +0.24 % |
| pedestrian_area (12) | +0.02 % | +0.08 % | +0.15 % | +0.40 % |
| sunflower (12) | +0.08 % | +0.26 % | +0.48 % | +1.19 % |
| riverbed (8) | +0.07 % | +0.16 % | +0.26 % | +0.48 % |

FFV1 as the yardstick (FFV1 never uses the previous frame). Share of blocks dcxv codes spatially, i.e.
without the previous frame, in predicted frames (harness with mode counters):

| section | FFV1 best | dcxv, penalty 16 | spatial blocks (brightness / colour) | dcxv, penalty 4 | spatial blocks |
|---|---|---|---|---|---|
| pan, 480-539 | 21.95 MiB | 20.86 MiB (-5.0 % vs FFV1) | **88 % / 77 %** | 18.57 MiB (-15.4 %) | 41 % / 28 % |
| fixed camera, 1000-1059 | 51.00 MiB | 24.65 MiB (-51.7 %) | 19 % / 12 % | 24.77 MiB (-51.4 %) | 17 % / 10 % |

In the pan dcxv is working as an intra codec on most of the picture, which is why it lands next to FFV1
there. The full-clip benchmark shows the same signature: dcxv is only 5.4 % smaller than FFV1 on
elephants_dream while x264 veryslow is 13 % smaller than FFV1.

Map of the first minute (ten sections of 16 frames, predicted frames only, 1 slice, vs x264 veryslow):

| first frame | scene | FFV1 | x265 | dcxv penalty 16 | dcxv penalty 4 | spatial blocks, brightness/colour: 16 -> 4 |
|---|---|---|---|---|---|---|
| 120 | title pan | +12.5 % | -2.8 % | +5.0 % | -5.0 % | 78/83 -> 26/15 |
| 240 | title pan | +19.9 % | -6.2 % | +4.5 % | -4.4 % | 61/70 -> 19/12 |
| 360 | title pan | +18.5 % | -4.9 % | +3.9 % | -4.1 % | 56/68 -> 15/7 |
| 480 | title pan | +14.4 % | -2.8 % | +7.6 % | -3.8 % | 85/78 -> 38/23 |
| 600 | pan ends, dark | +1.5 % | +7.0 % | -6.4 % | -8.8 % | 69/60 -> 58/51 |
| 720 | fast change (mean frame difference 40) | -15.6 % | +24.4 % | -19.2 % | -18.9 % | 97/97 -> 96/97 |
| 840 | characters | -10.5 % | +11.8 % | -12.9 % | -12.7 % | 73/58 -> 67/50 |
| 1000 | fixed camera | +87.8 % | +10.3 % | -10.7 % | -10.3 % | 18/11 -> 16/10 |
| 1200 | characters | +0.4 % | +6.6 % | -8.4 % | -9.4 % | 61/52 -> 54/44 |
| 1400 | characters | +17.5 % | +13.3 % | -10.6 % | -10.9 % | 45/45 -> 38/36 |
| all ten | | +16.7 % | +5.5 % | -4.5 % | **-8.7 %** | |

The loss is confined to the opening title sequence (about the first 600 frames): one long, slow camera pan
over a floor with the titles overlaid. After it dcxv is ahead in every section under both settings. The
benchmark clip matches the title sequence in every ratio (x265 below x264, FFV1 12-20 % above x264), so the
benchmark's +8.7 % is this scene.

Title sequence with 8 slices (the benchmark's default), predicted frames, vs x264 veryslow / vs x265:
today +7.8 to +11.0 % vs x264; penalty 4: -3.7 / -2.8 / -2.9 / -2.6 % vs x264 and -0.9 / +3.5 / +2.0 / +0.2 %
vs x265. So after the change dcxv is about 3 % ahead of x264 veryslow on this scene and level with x265.
8 slices cost 1.2-1.6 % against 1 slice here.
Tried and dropped: breaking ties in the mode decision in favour of the copy (no effect, -2.5 % only on a
frozen frame).

With penalty 4 the panning section goes from +7.4 % to about -4.4 % against x264 veryslow (18.57 vs 19.43 MiB)
and about -2.0 % against x265 (18.95 MiB). The penalty is encoder-only; the bitstream does not change.
CHANGE MADE 2026-11-19, kept as a SEPARATE VERSION on branch `penalty4` (main still has 16):
`DCXV_LAMBDA` 16 -> 4 in `dcx/dcxv_core.h` (and the same line in `dcx-ffmpeg-n7.1.patch`, checked with
`git apply` on a clean n7.1). Verified in the ffmpeg builds of that branch:
- `test/ci_test.sh`: Linux build 14/15 before the T15 reference was updated (T15 compares encoder bytes and
  fails by design), Windows build 15/15 after; Linux and Windows builds write identical packets.
  T15 reference: 343bdc4c... -> 35399681...
- Real clips, `-g 250 -slices 8`, old build (`out-win-penalty16`) vs new: title pan 120 / 240 / 360 (16 frames)
  -9.9 / -11.6 / -11.2 %, 480-539 -12.2 % (21.42 -> 18.80 MiB: -3.2 % vs x264 veryslow, -0.8 % vs x265),
  1000-1059 +0.45 %, crowd_run -0.15 %, park_joy -0.05 %, pedestrian_area +0.07 %, sunflower +0.12 %,
  riverbed +0.17 %. All ten decode bit-exact, also when the new files are decoded by the OLD build.
NOT yet done: the full 9-clip benchmark, and a penalty that adapts to the content (the fixed lower value
costs noisy clips about 0.1-0.2 %).

## 8. What is left on the Elephants Dream pan after the penalty change (2026-11-19)

With penalty 4 the title pan is about level with x265 instead of 10 % behind x264. The rest, measured:
- Slices. 10-bit version of the pan (960x540), harness: 1 slice -0.2 % vs x264 veryslow and +0.8 % vs x265;
  8 slices +0.7 % and +1.7 %. On the 8-bit 1080p sections 8 slices cost 1.2-1.6 % against 1 slice. Each slice
  has its own models and no prediction across its border, which weighs more on clean footage.
- Block edges. `test1080b.py` on frames 480-487 (brightness, lab): OBMC -1.65 %, per-block 1-ref vs 3-ref
  -0.04 %, both -1.72 %. Extra references do nothing on this scene; blending neighbouring blocks' predictions
  recovers about what is left against x265. OBMC is not in the codec.

NOT MEASURED, and the only families with 20 %-class headroom left:
- lossless recompression of material that has already been through a lossy codec (recover the transform and
  quantiser instead of predicting pixels) -- the one idea here that is a different method family rather than
  a better predictor;
- context mixing (blend spatial and temporal model probabilities rather than picking one per block);
- JPEG-XL modular mode as a baseline, which is the benchmark gap named in the README scope note.
