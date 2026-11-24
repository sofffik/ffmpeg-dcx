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

## Default CPU load (follow-up, same day)

The table above shows the problem: with default settings the faster encoder kept MORE of the CPU busy while running
(51 % -> 54 %, 4 slices 27 % -> 40 %), although the goal was less CPU. Fix: option `-workers`, default 0 = a third of
the CPU's threads (4 of 12 here) take the jobs, pulling them longest first; `-workers 64` = every thread.

Measured on a different clip (D: offline): the 12 bbb12 frames scaled up 3x to 1920x1080, looped to 240 frames,
`-g 250 -slices 8`, mean of 2 interleaved runs, CPU load = CPU-seconds / (time x 12 threads):

| encoder | time | frames/s | CPU-seconds | CPU load |
| --- | --- | --- | --- | --- |
| before speed-up | 15.1 s | 15.9 | 87.4 | 48 % |
| speed-up, all threads (commit 6e2b284) | 5.6 s | 42.7 | 39.8 | 59 % |
| **now, default** | **8.1 s** | **29.7** | **30.6** | **32 %** |
| now, `-workers 64` | 5.3 s | 45.0 | 38.2 | 60 % |

Default is now better than before on both: one third less CPU load and 1.9x faster. Output is byte-identical for
`-workers` 0/1/2/3/5/64 with `-threads` auto/1/4; old-vs-new stress test 45/45 (4 pixel formats, odd sizes, 1-3
frame clips, `-g 1`/`-g 2`, `-me 1`, motion past the frame edge); `test/ci_test.sh` 15/15.

## Still possible

- Range coding is now over half the time and is sequential inside a slice. More speed there means a cheaper
  symbol coder, which changes the bitstream (a version 3).
- With 8 slices about 6.5 of 12 threads stay busy: each frame waits for its slowest coding job, and the
  efficiency cores are slower. More slices give more parallel jobs but bigger files (16 slices: about +0.7 %).

## Decoder speed (2026-11-21, version 1.2.1)

Harness `decspeed.c` (libdcx: encodes a clip with 8 slices, then times single-thread decoding, checks every frame
against the source and prints a hash of the packets). Comparisons are alternating pairs (old, new, new, old ...)
because other work on the laptop moves single runs by +-5 %. `dec_ab.sh` runs the two FFmpeg builds the same way.

| idea | result | status |
|---|---|---|
| Statistics of one bit side by side / most-used bits in one cache line (2 layouts) | within +-5 % noise | dropped |
| `-O3`, `-march=native` | within noise | dropped |
| **Branch-free bit decode** (the decoded bit is hard to predict, so the branch was mispredicted) | see below | **in 1.2.1** |
| Branch-free byte refill (at most one byte per bit, since p stays in 31..2017) | -1 to +1 % | dropped |
| Slices: the slowest of 8 slices takes 1.09-1.19x the mean | load is already balanced | -- |

Branch-free bit decode, single thread, median of 4 pairs, 12 frames:

| clip | GCC -O3 (FFmpeg's compiler) | Clang -O2 (zig, Python package) |
|---|---|---|
| crowd_run | +5.8 % | +17.5 % |
| Boat 10-bit | +9.5 % | +23.5 % |
| Elephants Dream f1000 | +0.6 % | +10.3 % |

Clang's build was already 5-12 % faster than GCC's before the change. Packets are byte-identical (encoder untouched),
every decoded frame is bit-exact, all 24 Python tests pass.

In the FFmpeg build (GCC, `dec_ab.sh`, files from the decode-speed table): single thread +2 % crowd, +17 % Boat,
+12 % DinnerScene, -5 % Elephants Dream; **with all threads no change** (-5 to +3 %, noise). With 12 threads the
stalls of a mispredicted branch are largely hidden (two threads per core, efficiency cores), so the change helps
single-threaded decoding (libdcx, Python, small CPUs) but not FFmpeg playback on this laptop.

What does speed up FFmpeg playback today: encoding with **12 slices instead of 8**: +17 % decode frames/s with all
threads (crowd 29.2 -> 34.2, Boat 27.3 -> 32.1), files +0.2 %; 16 slices was no faster on 12 threads.

## Decoding speed, part 2 (2026-11-24)

Test clips (the 1080p Xiph clips were not on this machine): a 640x360 camera clip scaled up 3x to 1080p, once as is
(smooth, 0.4-0.5 bits per sample) and once with temporal noise added (`noise=alls=10:allf=t`: 4.7 bits per sample
8-bit, 6.8 bits 10-bit, close to real camera footage such as crowd_run). Other work kept the laptop at 80-99 % CPU during
these runs, so wall-clock figures move by +-20 %; comparisons of two versions of the code use `abin.c`-style in-process
pairs instead (both versions in one program, alternating per frame, timed in cycles of the decoding thread only).

Where single-thread decoding time goes (sampling profile of libdcx, noisy 1080p): binary range decoding 64 %,
turning bits into numbers (`dcxv_sym`) 11 %, context quantizer 6 %, neighbours / prediction / motion patches 12 %.
The noisy clip needs 6.0 binary decisions per sample (10-bit: 9.5), the smooth one 1.25. One slice's statistics are
small in practice (90 % of accesses go to ~800 context records, ~100 KB), so they stay in the core's cache: the time is
the serial chain (each sample's context needs the sample before it, then ~6 dependent binary decisions).

| idea | result | status |
|---|---|---|
| **libdcx / Python: decode the slices of a frame on parallel threads** (`dcxv_decoder_set_threads`, default one per CPU) | noisy 1080p 8 slices 4.9 -> 26.2 fps (5.3x), 12 slices 5.0 -> 25.1 fps, 360p 4 slices 2.6x; same frames, all 43 Python tests incl. `threads=1/2/3` | **done** |
| context quantizer as a bit length (`clz`) instead of 5 compares | exact on all inputs; +1.6 to +2.7 % on 8-bit, -4 % on 10-bit, same-code control +-1.5 % | dropped |

| **encoder default 12 slices instead of 4** (FFmpeg, libdcx, Python; a file decodes on at most as many threads as it has slices) | FFmpeg decode, all threads, 4 -> 12 slices: noisy 1080p 15.7 -> 27.4 fps (1.75x), smooth 1080p 32.8 -> 67.6 (2.06x), smooth 4K 9.9 -> 18.1 (1.83x); files +0.30 / +0.41 / +0.18 %. 16 slices: no faster on this laptop | **done** |
| version-3 coder prototype: size class as one 11-way adaptive symbol (instead of zero flag + unary exponent), sign adaptive, top 0-1 mantissa bits adaptive, the rest raw in a second stream | bit-exact; 8-bit 0.94-1.06x decode speed, 10-bit 1.21-1.34x, files -0.8 to +1.6 %. Not worth a new bitstream | dropped |
| Python `load_depth`: frames decoded on parallel threads (`threads=0` = one per CPU) | 960x540 real depth frames: 21 -> 122-142 frames/s, same frames | **done** |

`libdec_threads.c` is the harness for the first row; the v3 prototype (`v3lab.c`, `v3_plane.h`) is in `research/speed/v3/`.

Why version 3 does not pay: the profile charges 64 % to the binary decoder, but most of those samples are the CPU
waiting on the chain sample -> context -> statistics -> decision -> next sample. A multi-way symbol replaces about two
of the six decisions of a noisy sample and costs about as much as they did (a division and a 16-lane compare and
update), while the chain stays. Faster single-thread decoding would need contexts that do not depend on the sample just
decoded. That was not measured for these contexts; the closest test (the neural predictor without the left
neighbour, `research/headroom/RESULTS.md`) lost 7-23 %. The speed has to come from threads.
