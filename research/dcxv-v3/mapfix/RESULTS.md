# Why dcxv version 3 grows against version 2 with the distance from the keyframe (2026-12-03)

Measured on the server run 47111697103 of `sofffik/video-bench-runner` (source 0e17235 + the encoder knobs of this
branch): Intel Xeon 6975P (3 Xiph 8-bit clips, 250 frames) and ARM Neoverse-N2 (3 AOM 10-bit clips, 130 frames,
all they have), `-g 250` (one keyframe), 12 slices. Tool `lenlab.c`: per frame the version-3 packet split into maps,
tables, side info, rANS words and raw bits, plus ideal code lengths of the same frame under other choices. Every
packet of every variant decoded by libdcx and compared with the source: all bit-exact (6 clips x 3 variants).
Raw output: `raw_len1_linux_x64.txt`, `raw_len1_linux_arm.txt`; tables made by `ana.py`.

## Prediction (written before the run, after one local 60-frame clip)

The growth comes from version 2 continuing to learn through the group of frames. Map staleness (a fresh map on
every frame, map bytes free) worth at most 0.2 % of the version-2 size; better k-means at most 0.1 %; low bits sent
raw 0.4-0.8 %. If staleness or clustering were worth 1 point or more on the losing clips, the fix would be an
encoder-only map refresh; otherwise the target (+0.5 % at 250 frames) needs a format change.

## Measured, in % of the version-2 bytes of the same frames (first and last fifth of each clip)

| clip | v3 against v2 | fresh map on this frame (A-B) | map learned on all frames so far (A-C) | same + 30 more k-means rounds (A-G) | 18,000 contexts, one table each (A-D) | low bits sent raw | v3 samples minus v2 samples |
|---|---|---|---|---|---|---|---|
| crowd_run | +0.49 -> +0.94 % | 0.40 -> 0.46 | 0.09 -> 0.13 | 0.15 -> 0.19 | 2.63 -> 2.75 | 0.41 -> 0.42 | 0.42 -> 0.91 |
| pedestrian_area | +1.31 -> +2.43 % | 0.58 -> 0.96 | 0.27 -> 0.60 | 0.35 -> 0.60 | 2.97 -> 3.40 | 0.42 -> 0.39 | 1.22 -> 2.39 |
| riverbed | +0.83 -> +1.40 % | 0.42 -> 0.45 | 0.20 -> 0.20 | 0.28 -> 0.27 | 2.78 -> 2.78 | 0.48 -> 0.49 | 0.77 -> 1.37 |
| SolLevanteDragons 10-bit | +1.32 -> +2.07 % | 0.73 -> 1.42 | 0.47 -> 0.88 | 0.53 -> 0.97 | 2.43 -> 3.05 | 0.40 -> 0.43 | 1.24 -> 2.03 |
| Boat 10-bit | +1.04 -> +1.25 % | 0.20 -> 0.25 | 0.22 -> 0.15 | 0.24 -> 0.26 | 1.48 -> 1.53 | 0.36 -> 0.36 | 0.96 -> 1.22 |
| DinnerSceneCropped 10-bit | -0.62 -> +0.29 % | 0.16 -> 0.19 | 0.07 -> 0.04 | 0.10 -> 0.09 | 1.94 -> 2.10 | 0.39 -> 0.39 | -0.66 -> +0.28 |

Other parts are constant and small: tables 0.00-0.07 %, side info coded as in version 2, table quantisation
0.01-0.04 %, rANS overhead 0.06-0.14 %. One new map costs 7-23 KB, 0.5-1.6 % of one frame.

Measured encoder-only refresh (a new map every 16 frames, learned on every frame since the keyframe), whole clip:

| clip | v3 | v3, new map every 16 frames | gain |
|---|---|---|---|
| crowd_run, 250 frames | +0.78 % | +0.74 % | 0.04 points |
| pedestrian_area, 250 | +1.92 % | +1.60 % | 0.32 |
| riverbed, 250 | +1.20 % | +1.14 % | 0.06 |
| SolLevanteDragons, 130 | +2.08 % | +1.59 % | 0.49 |
| Boat, 130 | +1.10 % | +1.00 % | 0.10 |
| DinnerSceneCropped, 130 | -0.00 % | +0.02 % | -0.02 |

## What this says

- The growth is version 2's learning. The last column (version-3 sample bits minus version-2 sample bits) grows
  by 0.3-1.2 points from the first to the last fifth of each clip, while the version-3 parts that a map could fix grow
  by at most 0.4 points (SolLevanteDragons, which has a scene change near frame 78). Version 2 trains about 18,000
  adaptive contexts through the whole group of frames; version 3 codes every frame with 16 static tables.
- An encoder-only map refresh can recover at most "A-C" minus the map bytes: 0.1-0.9 points before map costs,
  0.04-0.49 points measured at one refresh every 16 frames. The target (version 3 within +0.5 % of version 2 at
  250 frames) needs 1.4 points on pedestrian_area and 1.6 on SolLevanteDragons. **Not reachable without a format
  change.**
- Prediction check: "staleness at most 0.2 %" **failed** on the server clips (fresh map 0.2-1.4 %, cumulative map
  0.04-0.9 %). Cause: I extrapolated from one laptop clip (n1, 0.04-0.12 %) whose content barely changes; pedestrian
  and SolLevanteDragons change over the clip (people walking through, a scene change). "Low bits raw 0.4-0.8 %" held
  (0.36-0.49 %). "Version 2's learning is the main cause" held.

## What a format change would have to do (not built; the author decides)

1. **Tables that keep learning in the decoder.** Both sides count symbols per cluster while coding and build the next
   frame's table from the counts of all frames since the keyframe (with forgetting), so no table bytes are sent and
   the model improves through the group of frames as version 2 does. With free tables the cluster count can rise
   (32-64). Upper bound from this run: 18,000 contexts with their own tables are 1.5-3.4 % smaller than today's
   version 3; how much of that 32-64 learned clusters capture is not measured. Cost: a histogram update per sample
   in the decoder's vector loop (a scatter per lane); expected decode slowdown 5-15 %, not measured.
2. **Code the first low bit through the table** instead of raw: at most 0.36-0.49 % (measured bound), extra table
   size and one more symbol per class.
3. Encoder-only, available now in this branch's knobs: a new map every 16 frames, 0.04-0.49 points; it fixes about a
   quarter of the gap at no decode cost and about 5 % more encode time (one k-means per 16 frames).

The next measurement that would decide option 1: the same oracle with 32 and 64 clusters whose tables are learned
from the previous frames (no table bytes), on these six clips; size only, about 10 minutes on the runners.

## Encoder-only fix, built and measured (2026-12-03, runs 47116734415 and 47122770155)

The encoder now checks on frames 17, 33, 49, ... after a keyframe whether a map learned on all frames since the
keyframe saves more bits, counted over the frames it will serve (16, or fewer before the next keyframe), than the map's
own bytes; only then it sends the map for that plane. No format change: decoders since libdcx 1.3.0 read maps on any
frame. `map_period = 0` gives the old bytes exactly.

Prediction (written before the run): never worse than the old encoder by more than 0.01 %, gains about those of a map
every 16 frames, encode +3-10 %, decode unchanged. Held: worse in 2 of 56 cells, by 0.01 points, both at 30 frames
(a map on frame 17 that 13 frames could not pay back: the encoder cannot know where a clip ends); encode +0-7 %
(sequential timing on one clip: +5 % AMD EPYC 7763, +3 % ARM), decode within +-4 % (noise of parallel runs; sequential
timing 3.60 -> 3.61 s and 2.058 -> 2.062 s).

All 14 benchmark clips, v3 size against v2, as on main -> with the fix (every frame of every variant decoded and
compared: bit-exact; `test/ci_test.sh` 27/27 on both machines):

| clip | frames | 30 frames | 60 frames | 120 frames | whole clip | bit-exact frames v2/old/new | encode s old -> new | decode s old -> new | new maps after frame 1 |
|---|---|---|---|---|---|---|---|---|---|
| OldTownCross | 130 | -0.08 -> -0.09 % | +0.19 -> +0.16 % | +0.33 -> +0.29 % | +0.34 -> +0.30 % | 130/130/130 | 39.4 -> 40.9 | 3.58 -> 3.52 | 1 |
| crowd | 250 | -0.15 -> -0.15 % | +0.31 -> +0.27 % | +0.60 -> +0.54 % | +0.78 -> +0.69 % | 250/250/250 | 147.5 -> 150.6 | 10.93 -> 10.90 | 2 |
| park | 250 | -0.11 -> -0.12 % | +0.60 -> +0.57 % | +1.07 -> +1.01 % | +1.36 -> +1.24 % | 250/250/250 | 152.4 -> 158.3 | 9.82 -> 10.12 | 5 |
| pedestrian | 250 | +0.82 -> +0.80 % | +1.25 -> +1.12 % | +1.57 -> +1.33 % | +1.92 -> +1.54 % | 250/250/250 | 143.0 -> 148.2 | 8.39 -> 8.44 | 9 |
| riverbed | 250 | +0.26 -> +0.24 % | +0.75 -> +0.66 % | +1.06 -> +0.93 % | +1.20 -> +1.07 % | 250/250/250 | 171.0 -> 173.6 | 7.16 -> 7.11 | 1 |
| Aerial3200 | 130 | -0.39 -> -0.39 % | -0.08 -> -0.11 % | +0.10 -> +0.04 % | +0.11 -> +0.05 % | 130/130/130 | 42.0 -> 40.3 | 7.68 -> 7.48 | 3 |
| Boat | 130 | +0.56 -> +0.48 % | +0.91 -> +0.73 % | +1.09 -> +0.86 % | +1.10 -> +0.87 % | 130/130/130 | 39.5 -> 39.4 | 7.60 -> 7.71 | 2 |
| DinnerSceneCropped | 130 | -0.82 -> -0.81 % | -0.33 -> -0.34 % | -0.03 -> -0.05 % | -0.00 -> -0.02 % | 130/130/130 | 43.9 -> 42.9 | 7.51 -> 7.21 | 2 |
| FoodMarket | 130 | -0.52 -> -0.52 % | -0.10 -> -0.14 % | +0.16 -> +0.12 % | +0.19 -> +0.15 % | 130/130/130 | 43.7 -> 46.8 | 7.48 -> 6.84 | 2 |
| MeridianShore | 130 | +0.52 -> +0.52 % | +0.70 -> +0.69 % | +0.83 -> +0.82 % | +0.84 -> +0.83 % | 130/130/130 | 39.4 -> 40.3 | 7.28 -> 7.39 | 2 |
| RitualDance | 130 | +0.80 -> +0.66 % | +1.18 -> +0.87 % | +1.51 -> +1.05 % | +1.53 -> +1.05 % | 130/130/130 | 38.0 -> 39.3 | 6.60 -> 6.71 | 4 |
| SolLevanteDragons | 130 | +1.28 -> +1.02 % | +1.70 -> +1.38 % | +2.09 -> +1.61 % | +2.08 -> +1.58 % | 130/130/130 | 28.9 -> 29.6 | 4.18 -> 4.29 | 7 |
| ToddlerFountain | 130 | -0.61 -> -0.63 % | +0.04 -> -0.03 % | +0.44 -> +0.34 % | +0.47 -> +0.37 % | 130/130/130 | 44.4 -> 43.3 | 7.25 -> 6.99 | 3 |
| TunnelFlag | 130 | +0.56 -> +0.47 % | +0.97 -> +0.78 % | +1.23 -> +0.96 % | +1.25 -> +0.98 % | 130/130/130 | 42.9 -> 45.1 | 7.32 -> 7.30 | 4 |

8-bit, whole clips: v3 as on main +1.13 %, new +0.99 % against v2
10-bit, whole clips: v3 as on main +0.76 %, new +0.59 % against v2

The target (version 3 within +0.5 % of version 2 over the whole clip) is met on 5 of 14 clips (OldTownCross, Aerial3200,
DinnerSceneCropped, FoodMarket, ToddlerFountain); the rest need the format change described above.

Estimate of that format change from the same run (computed, ideal code lengths; not built): tables learned in the
decoder from past frames, 64 clusters, each context mixing its own counts with its cluster's: v3 against v2 over the
whole clip crowd +0.28 %, pedestrian +0.67 %, riverbed +0.20 %, SolLevanteDragons +1.24 % (+0.99 % with forgetting),
Boat +0.16 %, DinnerSceneCropped -0.45 %; 64 learned clusters without the mixing: +0.51, +1.09, +0.57, +1.67, +0.43,
-0.25 %. Gains over today's v3: 0.4-1.3 points; target met on 4 of these 6. Unmeasured cost: the decoder would count
every symbol and rebuild tables per frame, and the mixing variant needs a table per context (about 1 MB per plane),
which on the lab's evidence (table memory = the largest share of the fast decoder's time) could cost a large part of
version 3's speed. Earlier prediction "at most 0.5 points" failed: the gain is larger on these clips than on the laptop
clip n1 (none there).
