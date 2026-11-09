# dcxv encoder speed-up (2026-11-09)

Goal: less CPU for the same file. Rule: the encoder must write the exact same bytes as before
(checked on every change; test T15 now guards this).

## Where the time went (before)

`encbench.c` runs the encoder's two stages on one thread and times them (60 frames of 1080p, 8 slices):

| stage | time |
| --- | --- |
| motion search + block mode decision | 71 % |
| range coding | 29 % |

## What changed (all bit-exact)

1. **Motion search compares whole rows.** When a block and its vector stay inside the frame (almost always), the
   block difference reads rows directly instead of clamping and interpolating every pixel; the compiler turns the
   loop into 16-pixels-at-a-time instructions.
2. **Each block's displaced reference is built once** (an 18x17 patch: the block plus one pixel left, right and
   above) instead of being re-sampled 7 times per pixel. Used by the mode decision, the encoder's coding and the decoder.
3. **No division in the bit coder.** `p += d / (n + 2)` became a multiply by a stored reciprocal; exact for every
   d and n the coder can see (checked exhaustively).
4. **Branch-free context quantizers** (`dcxv_q11`, `dcxv_q5`).
5. **Threads: the encoder holds one frame back.** In lossless coding the reference frame is the input frame, so
   the motion search of frame N+1 runs on other threads while frame N is range coded. Searches are split per
   plane, giving 8 coding + 24 search jobs per frame instead of 8.
6. **Vectorizing switched back on for the dcx files.** FFmpeg's configure passes `-fno-tree-vectorize` to gcc;
   `apply.py` adds `-ftree-vectorize` for the four dcx objects only.

## Measured

Laptop: Intel i5-12450HX (4 performance + 4 efficiency cores, 12 threads), Windows, mingw-gcc FFmpeg build.
Clip: 240 frames 1920x1080 yuv420p. Same output bytes in every row of a pair.

| encoder | slices / threads | time | frames/s | CPU-seconds | encoder's share of CPU |
| --- | --- | --- | --- | --- | --- |
| before | 8 / auto | 11.1 s | 21.7 | 68.2 | 51 % |
| **after** | **8 / auto** | **5.0 s** | **47.6** | **32.8** | 54 % |
| before | 4 / auto | 17.1 s | 14.0 | 54.6 | 27 % |
| after | 4 / auto | 6.0 s | 39.7 | 29.2 | 40 % |
| after | 8 / 4 threads | 7.0 s | 34.1 | 24.7 | 29 % |
| before | 1 / 1 | 47.9 s | 5.0 | | 8 % |
| after | 1 / 1 | 32.0 s | 7.5 | | 8 % |

Single thread, same gcc flags as FFmpeg, harness only (no file reading): 31.6 s -> 24.7 s (1.28x). An earlier
"2.9x" figure compared against the old code built with clang, which compiled the old motion search badly; it is
not the right comparison.

Decoding is unchanged in practice (65 -> 71 frames/s with 12 threads on an 8-slice file): its time is in range
decoding, which these changes do not touch. Decoding with threads needs a file with several slices; a 1-slice
file decodes on one thread.

## Byte-identical checks

Old (`out-win-v2a`) vs new encoder, packet hashes compared: bbb12 `-g 5 -slices 3`, `-g 5 -slices 3 -me 1`,
`-g 1 -slices 2`; 1080p `-g 250 -slices 8`, `-g 12 -slices 4`; 360p `-g 250 -slices 1`: all identical, and
packet timestamps identical. `test/ci_test.sh` 15/15 on Windows and on a fresh Linux build.

## Still possible

- Range coding is now over half the time and is sequential inside a slice. More speed there means a cheaper
  symbol coder, which changes the bitstream (a version 3).
- With 8 slices about 6.5 of 12 threads stay busy: each frame waits for its slowest coding job, and the
  efficiency cores are slower. More slices give more parallel jobs but bigger files (16 slices: about +0.7 %).
