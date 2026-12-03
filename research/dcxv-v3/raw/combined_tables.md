## Sizes are the same on every machine for dcxv: True

### Totals, 8-bit (5 clips)
| machine | codec | size vs dcxv v2 | encode fps | encode CPU s/frame (x dcxv v2) | decode fps 1 thread | decode fps all threads |
|---|---|---|---|---|---|---|
| Intel Xeon 6975P (Linux) | dcxv_v2 | 397.0 MB | 13.8 | 0.28 (1.00x) | 6.3 | 17.2 |
| Intel Xeon 6975P (Linux) | dcxv_v3 | +0.55 % | 18.6 | 0.20 (0.70x) | 51.4 | 120.3 |
| Intel Xeon 6975P (Linux) | x264_veryslow | +4.78 % | 3.0 | 1.29 (4.54x) | 9.6 | 32.0 |
| Intel Xeon 6975P (Linux) | x264_medium | +5.39 % | 10.5 | 0.37 (1.31x) | 9.6 | 32.5 |
| Intel Xeon 6975P (Linux) | x264_ultrafast | +24.13 % | 125.8 | 0.03 (0.10x) | 36.8 | 115.5 |
| Intel Xeon 6975P (Linux) | x265 | +11.27 % | 2.7 | 1.38 (4.87x) | 10.3 | 30.4 |
| Intel Xeon 6975P (Linux) | ffv1 | +13.44 % | 28.3 | 0.13 (0.44x) | 8.8 | 27.2 |
| AMD EPYC 9V74 (Windows) | dcxv_v2 | 397.0 MB | 13.8 | 0.27 (1.00x) | 5.9 | 16.2 |
| AMD EPYC 9V74 (Windows) | dcxv_v3 | +0.55 % | 17.7 | 0.20 (0.74x) | 39.1 | 108.2 |
| AMD EPYC 9V74 (Windows) | x264_veryslow | +4.78 % | 2.7 | 1.40 (5.13x) | 10.0 | 34.1 |
| AMD EPYC 9V74 (Windows) | x264_medium | +5.39 % | 9.8 | 0.39 (1.43x) | 10.1 | 34.9 |
| AMD EPYC 9V74 (Windows) | x264_ultrafast | +24.13 % | 113.1 | 0.03 (0.11x) | 38.6 | 116.2 |
| AMD EPYC 9V74 (Windows) | x265 | +11.27 % | 2.6 | 1.45 (5.29x) | 10.9 | 32.3 |
| AMD EPYC 9V74 (Windows) | ffv1 | +13.44 % | 34.7 | 0.10 (0.38x) | 9.4 | 30.1 |
| ARM Neoverse-N2 (Linux) | dcxv_v2 | 397.0 MB | 22.0 | 0.17 (1.00x) | 6.2 | 23.9 |
| ARM Neoverse-N2 (Linux) | dcxv_v3 | +0.55 % | 28.7 | 0.12 (0.69x) | 16.5 | 63.0 |
| ARM Neoverse-N2 (Linux) | x264_veryslow | +4.78 % | 2.9 | 1.33 (7.65x) | 9.5 | 36.3 |
| ARM Neoverse-N2 (Linux) | x264_medium | +5.39 % | 11.4 | 0.34 (1.94x) | 9.6 | 36.7 |
| ARM Neoverse-N2 (Linux) | x264_ultrafast | +24.13 % | 113.9 | 0.03 (0.18x) | 33.6 | 124.9 |
| ARM Neoverse-N2 (Linux) | x265 | +11.27 % | 1.3 | 2.97 (17.06x) | 11.1 | 40.6 |
| ARM Neoverse-N2 (Linux) | ffv1 | +13.44 % | 38.4 | 0.09 (0.52x) | 9.5 | 36.6 |

### Totals, 10-bit (9 clips)
| machine | codec | size vs dcxv v2 | encode fps | encode CPU s/frame (x dcxv v2) | decode fps 1 thread | decode fps all threads |
|---|---|---|---|---|---|---|
| Intel Xeon 6975P (Linux) | dcxv_v2 | 943.5 MB | 10.8 | 0.36 (1.00x) | 5.3 | 14.6 |
| Intel Xeon 6975P (Linux) | dcxv_v3 | +0.46 % | 16.2 | 0.23 (0.63x) | 53.0 | 116.5 |
| Intel Xeon 6975P (Linux) | x264_veryslow | +7.01 % | 1.9 | 2.07 (5.71x) | 6.0 | 20.7 |
| Intel Xeon 6975P (Linux) | x264_medium | +7.73 % | 8.9 | 0.44 (1.20x) | 6.1 | 20.9 |
| Intel Xeon 6975P (Linux) | x264_ultrafast | +26.82 % | 85.8 | 0.04 (0.12x) | 34.8 | 105.9 |
| Intel Xeon 6975P (Linux) | x265 | +9.52 % | 2.5 | 1.50 (4.13x) | 8.9 | 26.5 |
| Intel Xeon 6975P (Linux) | ffv1 | +9.53 % | 23.8 | 0.15 (0.41x) | 7.7 | 24.0 |
| AMD EPYC 9V74 (Windows) | dcxv_v2 | 943.5 MB | 10.7 | 0.35 (1.00x) | 5.1 | 13.7 |
| AMD EPYC 9V74 (Windows) | dcxv_v3 | +0.46 % | 15.9 | 0.23 (0.64x) | 39.7 | 102.1 |
| AMD EPYC 9V74 (Windows) | x264_veryslow | +7.01 % | 1.7 | 2.20 (6.21x) | 6.5 | 22.6 |
| AMD EPYC 9V74 (Windows) | x264_medium | +7.73 % | 8.4 | 0.45 (1.28x) | 6.6 | 22.9 |
| AMD EPYC 9V74 (Windows) | x264_ultrafast | +26.82 % | 85.2 | 0.04 (0.12x) | 35.4 | 105.6 |
| AMD EPYC 9V74 (Windows) | x265 | +9.53 % | 2.4 | 1.55 (4.38x) | 9.7 | 28.2 |
| AMD EPYC 9V74 (Windows) | ffv1 | +9.53 % | 28.9 | 0.12 (0.35x) | 8.1 | 26.2 |
| ARM Neoverse-N2 (Linux) | dcxv_v2 | 943.5 MB | 17.9 | 0.21 (1.00x) | 5.5 | 21.3 |
| ARM Neoverse-N2 (Linux) | dcxv_v3 | +0.46 % | 25.6 | 0.14 (0.65x) | 15.6 | 59.5 |
| ARM Neoverse-N2 (Linux) | x264_veryslow | +7.01 % | 0.6 | 6.77 (31.65x) | 6.2 | 23.8 |
| ARM Neoverse-N2 (Linux) | x264_medium | +7.73 % | 5.2 | 0.74 (3.48x) | 6.3 | 24.2 |
| ARM Neoverse-N2 (Linux) | x264_ultrafast | +26.82 % | 66.9 | 0.05 (0.26x) | 30.5 | 113.5 |
| ARM Neoverse-N2 (Linux) | x265 | +9.52 % | 1.3 | 2.97 (13.90x) | 8.8 | 32.1 |
| ARM Neoverse-N2 (Linux) | ffv1 | +9.53 % | 32.1 | 0.11 (0.50x) | 8.2 | 30.7 |

### dcxv v3 decode fps / x264 ultrafast decode fps, one thread
| clip | Intel Xeon 6975P (Linux) | AMD EPYC 9V74 (Windows) | ARM Neoverse-N2 (Linux) |
|---|---|---|---|
| crowd | 1.29 | 0.92 | 0.50 |
| park | 1.41 | 1.04 | 0.51 |
| pedestrian | 1.39 | 1.02 | 0.43 |
| riverbed | 1.84 | 1.35 | 0.49 |
| OldTownCross | 1.23 | 0.88 | 0.51 |
| Aerial3200 | 1.25 | 0.94 | 0.51 |
| Boat | 1.30 | 0.96 | 0.50 |
| DinnerSceneCropped | 1.78 | 1.31 | 0.53 |
| FoodMarket | 1.64 | 1.19 | 0.52 |
| RitualDance | 1.31 | 0.97 | 0.44 |
| ToddlerFountain | 1.94 | 1.35 | 0.54 |
| TunnelFlag | 1.44 | 1.09 | 0.52 |
| MeridianShore | 1.41 | 1.01 | 0.51 |
| SolLevanteDragons | 2.02 | 1.50 | 0.53 |
| **v3 faster on** | 14 of 14 | 9 of 14 | 0 of 14 |

### dcxv v3 decode fps / x264 ultrafast decode fps, all threads
| clip | Intel Xeon 6975P (Linux) | AMD EPYC 9V74 (Windows) | ARM Neoverse-N2 (Linux) |
|---|---|---|---|
| crowd | 1.00 | 0.89 | 0.51 |
| park | 1.08 | 0.99 | 0.53 |
| pedestrian | 1.02 | 0.89 | 0.45 |
| riverbed | 1.28 | 1.11 | 0.51 |
| OldTownCross | 0.91 | 0.83 | 0.52 |
| Aerial3200 | 0.97 | 0.88 | 0.54 |
| Boat | 0.98 | 0.89 | 0.51 |
| DinnerSceneCropped | 1.28 | 1.09 | 0.55 |
| FoodMarket | 1.17 | 1.05 | 0.54 |
| RitualDance | 0.93 | 0.84 | 0.45 |
| ToddlerFountain | 1.29 | 1.00 | 0.55 |
| TunnelFlag | 1.08 | 0.99 | 0.53 |
| MeridianShore | 1.01 | 0.87 | 0.52 |
| SolLevanteDragons | 1.32 | 1.17 | 0.53 |
| **v3 faster on** | 9 of 14 | 4 of 14 | 0 of 14 |

### Ranges over the 14 clips, one thread: dcxv v3 decode fps / other decode fps
| machine | dcxv_v2 | x264_veryslow | x264_medium | x264_ultrafast | x265 | ffv1 |
|---|---|---|---|---|---|---|
| Intel Xeon 6975P (Linux) | 6.82-14.39x | 4.25-13.84x | 4.20-13.74x | 1.23-2.02x | 4.13-8.46x | 5.03-9.42x |
| AMD EPYC 9V74 (Windows) | 5.34-10.89x | 3.20-8.92x | 3.13-8.79x | 0.88-1.50x | 2.84-5.59x | 3.76-6.25x |
| ARM Neoverse-N2 (Linux) | 2.22-3.65x | 1.26-3.34x | 1.24-3.29x | 0.43-0.54x | 1.31-2.13x | 1.35-2.21x |

### Ranges over the 14 clips: encode
| machine | v3 fps / v2 fps | v3 CPU / v2 CPU | x264 veryslow CPU / v2 CPU | x265 CPU / v2 CPU | v2 fps / x264 veryslow fps | v2 fps / x265 fps |
|---|---|---|---|---|---|---|
| Intel Xeon 6975P (Linux) | 1.28-1.69x | 0.57-0.73x | 3.71-7.52x | 3.68-5.63x | 3.67-7.53x | 3.79-5.80x |
| AMD EPYC 9V74 (Windows) | 1.18-1.67x | 0.57-0.80x | 4.24-8.01x | 3.89-6.11x | 4.17-7.91x | 3.95-6.23x |
| ARM Neoverse-N2 (Linux) | 1.18-1.75x | 0.54-0.77x | 6.16-39.81x | 11.57-21.19x | 5.82-38.56x | 11.48-21.30x |

### Size ranges over the clips (same on every machine)
8-bit dcxv_v3 vs dcxv v2: +0.19..+1.25 %, smaller than v2 on 0 of 5
8-bit x264_veryslow vs dcxv v2: +0.93..+13.94 %, smaller than v2 on 0 of 5
8-bit x264_medium vs dcxv v2: +2.18..+14.03 %, smaller than v2 on 0 of 5
8-bit x264_ultrafast vs dcxv v2: +20.02..+29.01 %, smaller than v2 on 0 of 5
8-bit x265 vs dcxv v2: +2.57..+40.25 %, smaller than v2 on 0 of 5
8-bit ffv1 vs dcxv v2: +7.06..+17.75 %, smaller than v2 on 0 of 5
10-bit dcxv_v3 vs dcxv v2: -0.33..+1.70 %, smaller than v2 on 3 of 9
10-bit x264_veryslow vs dcxv v2: +2.45..+11.94 %, smaller than v2 on 0 of 9
10-bit x264_medium vs dcxv v2: +2.95..+12.66 %, smaller than v2 on 0 of 9
10-bit x264_ultrafast vs dcxv v2: +22.62..+29.15 %, smaller than v2 on 0 of 9
10-bit x265 vs dcxv v2: +0.11..+18.11 %, smaller than v2 on 0 of 9
10-bit ffv1 vs dcxv v2: +1.88..+31.12 %, smaller than v2 on 0 of 9
