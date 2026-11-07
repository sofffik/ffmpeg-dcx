# Lossless benchmark: 6 Xiph derf 1080p sequences (first 100 frames, 4:2:0), 2026-11-07

All 36 results decoded and checked frame by frame against the original (framemd5): all bit-exact.
dcxv_ffmpeg = dcxv as built into FFmpeg today (-g 250, 1 slice). dcxv_motion_halfpel = research/dcx8lab/lab2.c (motion +-8, half pixel, no B-frames).

| clip | x264_medium | x264_veryslow | x265_lossless | ffv1_best | dcxv_ffmpeg | dcxv_motion_halfpel | best | dcxv+motion vs x264 veryslow |
|---|---|---|---|---|---|---|---|---|
| crowd_run_1080p50 | 159.0 MB | 157.0 MB | 160.0 MB | 171.0 MB | 166.7 MB | 154.6 MB | dcxv_motion_halfpel | -1.5% |
| elephants_dream_1080p24 | 35.2 MB | 35.0 MB | 36.1 MB | 36.5 MB | 36.3 MB | 34.2 MB | dcxv_motion_halfpel | -2.2% |
| park_joy_1080p50 | 159.0 MB | 158.0 MB | 159.1 MB | 172.9 MB | 170.4 MB | 154.2 MB | dcxv_motion_halfpel | -2.4% |
| pedestrian_area_1080p25 | 100.7 MB | 100.1 MB | 107.5 MB | 94.1 MB | 91.9 MB | 91.0 MB | dcxv_motion_halfpel | -9.0% |
| riverbed_1080p25 | 127.7 MB | 127.6 MB | 157.2 MB | 112.6 MB | 111.0 MB | 111.0 MB | dcxv_ffmpeg | -13.0% |
| sunflower_1080p25 | 98.9 MB | 98.3 MB | 102.2 MB | 88.8 MB | 88.2 MB | 87.1 MB | dcxv_motion_halfpel | -11.4% |
| **all** | 680.5 MB | 675.9 MB | 722.1 MB | 676.0 MB | 664.4 MB | 632.1 MB | dcxv_motion_halfpel | -6.5% |

Speed for 100 frames (8 threads where supported): see bench.csv (seconds column). dcxv+motion is not optimised (46-110 s vs 7-16 s for x264 veryslow).

## dcxv version 2 in FFmpeg (motion + half pixel, fast search), 2026-11-07

All 12 new results bit-exact. Sizes in MB; times = encode seconds for all 600 frames, 8 threads (lab coder: 1 thread incl. decode check).

| clip | x264_veryslow | x265_lossless | ffv1_best | dcxv_ffmpeg | dcxv_motion_halfpel | dcxv2_fast_1slice | dcxv2_fast_8slices | v2 (8 slices) vs x264 veryslow |
|---|---|---|---|---|---|---|---|---|
| crowd_run_1080p50 | 157.0 | 160.0 | 171.0 | 166.7 | 154.6 | 154.6 | 155.0 | -1.3% |
| elephants_dream_1080p24 | 35.0 | 36.1 | 36.5 | 36.3 | 34.2 | 34.3 | 35.1 | +0.4% |
| park_joy_1080p50 | 158.0 | 159.1 | 172.9 | 170.4 | 154.2 | 154.3 | 154.6 | -2.1% |
| pedestrian_area_1080p25 | 100.1 | 107.5 | 94.1 | 91.9 | 91.0 | 91.0 | 91.3 | -8.8% |
| riverbed_1080p25 | 127.6 | 157.2 | 112.6 | 111.0 | 111.0 | 111.0 | 111.3 | -12.8% |
| sunflower_1080p25 | 98.3 | 102.2 | 88.8 | 88.2 | 87.1 | 87.2 | 87.5 | -11.0% |
| **all (MB)** | 675.9 | 722.1 | 676.0 | 664.4 | 632.1 | 632.5 | 634.7 | -6.1% |
| **encode time, 600 frames (s)** | 89 | 87 | 17 | 98 | 510 | 211 | 46 | |
