# dcxv bitstream 3: a NEON decoder for ARM — results

Branch `dcxv-neon`. Written 2026-12-17. Predictions were written first, before any code, in `PREDICTIONS.md` at the
root of this branch; this file reports against them.

Every figure marked *measured* comes from a GitHub runner job (`ubuntu-24.04-arm`, ARM Neoverse-N2, 4 vCPU, gcc
13.3.0) or, where said, `ubuntu-24.04` (x86-64). Figures marked *computed* are arithmetic on measured figures and
were not themselves run. Nothing here was simulated.

## Verdict against the bar

**The bar is not met.** The bar was: dcxv v3 decoding faster than x264 ultrafast on a clear majority of 14 clips on
ARM, which needs about **1.96x** the scalar v3 decoder (the clip-by-clip scalar/x264-ultrafast ratios recorded in
`research/dcxv-v3/BENCH_2026-12-03.md` are 0.43-0.54, and the median clip needs 1/0.51). The NEON decoder reaches
**1.69x** *(measured, two independent runs of the same build: 1.692x and 1.699x)*.

What it does deliver: the ARM decoder is **69 % faster** than it was, bit-for-bit identical output, no bitstream
change, and the whole x86 side untouched. Where version 3 scalar sat at 0.43-0.54x of x264 ultrafast, NEON sits at
about 0.73-0.91x *(computed from the two per-clip tables)*. Section "Where the remaining time goes" says, from
measurements rather than guesses, exactly what the missing ~16 % would cost.

## What was built

`dcx/dcxv3_neon.h` (249 lines) plus a block of shared helpers in `dcx/dcxv3.h`: the AVX2 kernels of
`dcx/dcxv3_avx2.h` ported to AArch64 Advanced SIMD. Same residual layout, same static per-frame probability tables,
**no format change**. The eight rows of a wavefront group live in two 128-bit registers instead of one 256-bit one.
Two decoder kinds are selectable at run time, `DCXV3_SIMD_NEON` (3, one slice-plane per step) and
`DCXV3_SIMD_NEON2` (4, two in lockstep, which is what AVX2 does).

Three things in the port differ from a literal translation, each for a measured reason:

1. **The quantisers are a count of leading zeros, not a run of comparisons.** Both quantiser ladders have
   thresholds `(2^k - 1) << SH` (8-bit: 0, 1, 3, 7, 15 and 0, 4; 10-bit: 0, 4, 12, 28, 60 and 0, 16), so the level
   is `K - max(clz(|d| + (1 << SH) - 1), K - LMAX)` with `K = 32 - SH`: four instructions per eight lanes instead of
   eleven. `research/dcxv-neon/qtest.c` checks this against the threshold form for every difference a sample pair
   can produce — 2558 of them, 0 wrong.
2. **The spatial predictor is not computed inside an all-temporal step.** The AVX2 code computes the spatial
   prediction and its five quantised gradients, computes the displaced-patch ones, and blends. Measured on
   Neoverse-N2 that wasted 18 % of a temporal step. A group of eight rows spans at most two 16-wide blocks, so when
   both are temporal — the common case in a moving picture — none of the spatial work is needed. When the two
   blocks also carry the same mode, the lane mask is a scalar test instead of a vector compare and reduction.
3. **The branch-free renormalisation word fetch is a TBL permute** by a per-mask byte-index table built next to the
   existing `pfx` table, since AVX2's `vpermd` has no NEON twin. Indices of 16 or more give zero, which is what the
   masked-off lanes need.

## Correctness

| check | where | result |
|---|---|---|
| NEON output against the scalar decoder, 9 sample formats x 3 keyframe intervals x 3 slice counts (10-bit, grey, 4:2:2, 4:4:4, 317x181, 9x64, 33x35), both kinds, 1 and all threads | ARM runner, real intrinsics | *measured*: 90 cases, **0 not bit-exact** |
| the same matrix on this laptop through a plain-C stand-in for the intrinsics (`research/dcxv-neon/shim/`, test only) | x86 | *measured*: 81 cases, **0 not bit-exact** |
| CLZ quantisers against the threshold form, every difference | both | *measured*: 2558 values, **0 wrong** |
| 1080p real video, 12 slices and 1 slice, both kinds, 1 and all threads | ARM runner | *measured*: **bit-exact** every run |
| x86 AVX2 gathers and permutes still bit-exact, NEON kinds correctly reported unavailable | x86 | *measured*: **bit-exact** |
| T1-T28 | see the bench section | |

## Where the remaining time goes — measured, not guessed

The inner step was timed on its own (`research/dcxv-neon/bench/kernbench.c`, 3 000 000 steps, median of 3 runs,
one build per ablation with one part of the step removed by `ablate.py`; ablated builds decode nonsense and only
their timing is read). Scalar in the same harness is the same per-sample work written the way the scalar decoder
writes it.

| | ns per sample | against scalar |
|---|---|---|
| scalar, per-sample work | 17.0-17.7 | 1.00x |
| NEON step, spatial block | 7.10 | **2.41x** |
| NEON step, temporal block | 8.40 | **2.04x** |
| whole decoder, 1080p | 12.0 | **1.69x** |

The step is 2.0-2.4x; the decoder is 1.69x. The difference is **~3.6 ns per sample that does not vectorise at all**,
and the scalar decoder carries almost the same amount (its real figure is 20.3 ns/sample against 17.1 for the same
work in a cache-resident microbenchmark). Two candidates for it were measured and both came back small:

- the scalar patch builder, shared by every decoder kind: **0.492 ns/sample**, about 4 % of decode time;
- the picture-edge path: **764 instructions against 679** for the interior step, i.e. ~13 % heavier, over ~22 % of
  steps at 12 slices — about 3 % of decode time. (An earlier inference of "2.2x" came from comparing two clips
  measured before and after the day's fixes; the instruction count refuted it.)

What is left is the real working set: 768 KiB of symbol tables across three planes, a 2 MB output plane and the
reference reads, none of which the cache-resident microbenchmark has. It is a floor under both decoders, so it caps
the ratio however fast the step becomes.

Inside a temporal step (8.40 ns/sample), measured shares:

| part | share of the step |
|---|---|
| displaced-patch sample lookups | 17.6 % |
| symbol table (256 KiB) | 11.4 % |
| the three patch quantised gradients | 11.0 % |
| context map | 7.0 % |
| raw-bit-count / magnitude-base table | 5.9 % |
| renormalisation word fetch | 3.6 % |
| raw-bit read | 2.3 % |
| the eight sample stores | 2.1 % |
| median predictor | ~0 % |
| rest: rANS arithmetic, edge rules, blends | ~39 % |

Table lookups are **42 %** of the step, and on NEON each one is eight vector-to-GPR moves plus eight loads because
there is no gather.

## What would close the gap (each costed from a measurement, none of it built)

To reach 1.96x the step has to come down about 22 % (*computed*: 20.3 ns/sample scalar, 3.6 ns/sample floor).

1. **SVE2 gathers.** Neoverse-N2 has SVE2 at 128 bits, whose `LD1W` gathers four lanes in one instruction.
   `research/dcxv-neon/bench/gatherbench.c` times the decoder's own two-level dependent lookup both ways:
   *measured* **SVE2 10.18 ns per round against NEON 13.01, = 1.28x**, three runs each, 1.278-1.280x, with the same
   NEON code inside the SVE2 binary as a control (13.005-13.025 against 13.096-13.129 in the NEON-only build, 0.8 %
   apart). Applied to the 42 % lookup share that is ~9 % of the step, ~7 % of decode: *computed* **1.69x -> ~1.81x**.
   It needs a third kind and run-time `HWCAP_SVE2` detection, and it does nothing for Apple silicon, which has no SVE.
2. **16-bit lanes for the pixel part of the step.** Samples, predictions, gradients and the context all fit in
   int16 (the widest intermediate is 16 637, and 17 994 with the temporal offset), so all eight lanes would sit in
   one register instead of two and that arithmetic would roughly halve. *Computed* from the measured shares:
   ~15 % of the step, **~1.69x -> ~1.89x**. It also drops the live state from 14 vector registers to 9, which is
   what makes lockstep spill today.
3. The two together land at *computed* **~2.0x**, i.e. at the bar and not past it. Nothing here suggests the 2.5-4x
   that the x86 port implied is reachable on a 128-bit vector: AVX2 does the same eight lanes in one register and
   has a hardware gather, and 2.65x (x86, *measured* on the author's laptop) divided by that handicap is about 1.7x.

## Predictions against outcomes

| # | prediction | outcome |
|---|---|---|
| P1 | prediction+context part 3-6x scalar | **held**: the spatial step, which is mostly that, is 2.41x, and with the context removed 3.47x |
| P2 | full NEON decode 2.0-3.2x scalar, point estimate 2.5x | **refuted**: 1.69x |
| P3 | beats x264 ultrafast on 9-14 of 14 clips, P(majority) 0.6 | **refuted** (see the bench section) |
| P4 | lockstep is not a win on ARM; single-job 1.0-1.3x faster | **held**: single-job ahead in every run, by 0.3-4 % |
| P5 | output byte-identical, x86 unchanged, encoded files unchanged | **held** |
| P6 | the neutral control lands within +/-2 % | see the bench section |
| P7 | the all-threads majority equals or is one clip worse than the one-thread majority | see the bench section |

The earlier estimate in `research/dcxv-v3/BENCH_2026-12-03.md` — "NEON 1.5-2.2x the scalar decoder, chance of
beating x264 ultrafast on most clips about 1 in 3" — was **right**, and my revision of it upward was wrong. Its
reason (128-bit registers, no gather) was the correct one; mine (that AVX2 is gather-throughput-bound, so NEON's
cheaper hand-made gather would make up for the doubled arithmetic) was wrong on both halves: the hand-made gather
is not cheaper than a real one even on ARM (SVE2 beats it by 1.28x on the same machine), and the doubled arithmetic
is the whole story.

## What this does not cover

- **Apple silicon.** GitHub's macOS ARM runners are not in this harness, so no Apple figure exists. Apple cores are
  much wider than Neoverse-N2 and have no SVE, so neither the result nor the SVE2 recommendation transfers.
- **SVE2 as a decoder path.** Only the gather primitive was measured, not a working SVE2 decoder.
- **32-bit ARM** (armv7 NEON) is neither targeted nor measured.
- **Encoding on ARM** is untouched; only the decoder changed.
- The 16-bit-lane redesign is an estimate from measured shares, not a built-and-timed result.
