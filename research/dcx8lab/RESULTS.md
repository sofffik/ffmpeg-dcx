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
