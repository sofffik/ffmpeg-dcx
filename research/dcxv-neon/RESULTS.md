# dcxv bitstream 3: a NEON decoder for ARM — results

Branch `dcxv-neon`. Written 2026-12-17. Predictions were written first, before any code, in `PREDICTIONS.md` at the
root of this branch; this file reports against them.

Provenance is labelled on every figure. *measured* = a GitHub runner job (`ubuntu-24.04-arm`, 4 vCPU, gcc 13.3.0)
or, where said, `ubuntu-24.04` (x86-64). *computed* = arithmetic on measured figures, not itself run. *static* = an
instruction count from a local cross-compile (clang via `python -m ziglang cc`), which is not a timing. *laptop* = a
run on the author's own x86 machine, a different machine class from the runners. Nothing here was simulated.

**The ARM runner pool is not one CPU.** Seven of the eight ARM jobs landed on **Neoverse-N2**; one (`kern3`) landed
on **Neoverse-V3**, a wider core. Every ARM figure below is from an N2 job unless it says otherwise, and the V3 job
is reported, not dropped, in "Repeats and spread".

## Verdict against the bar

**The bar is not met.** The bar was: dcxv v3 decoding faster than x264 ultrafast on a clear majority of 14 clips on
ARM, which needs about **1.96x** the scalar v3 decoder (the clip-by-clip scalar/x264-ultrafast ratios recorded in
`research/dcxv-v3/BENCH_2026-12-03.md` are 0.43-0.54, and the median clip needs 1/0.51). The NEON decoder reaches
**1.69x** *(measured, two independent runs of the same build: 1.692x and 1.699x)*.

What it does deliver: the ARM decoder is **69 % faster** than it was, bit-for-bit identical output, no bitstream
change, and the whole x86 side untouched. Where version 3 scalar sat at 0.43-0.54x of x264 ultrafast, NEON sits at
about 0.73-0.91x *(computed from the two per-clip tables)*. Section "Where the remaining time goes" says, from
measurements rather than guesses, exactly what the missing ~16 % would cost.

### Repeats and spread

The same build (`3a64c63`'s kernels), same clip (crowd_run 1080p, 20 frames), one thread, median of 5 rounds:

| job | CPU | slices | scalar v3 | NEON | ratio |
|---|---|---|---|---|---|
| kern4 | Neoverse-N2 | 12 | 15.94 fps | 27.08 fps | **1.699x** |
| kern5 | Neoverse-N2 | 12 | 15.83 fps | 26.79 fps | **1.692x** |
| kern3 | Neoverse-V3 | 12 | 18.71 fps | 29.16 fps | **1.559x** |
| smoke2 | Neoverse-V3 | 12 | 18.74 fps | 29.27 fps | **1.562x** |
| smoke2 | Neoverse-V3 | 1 | 18.84 fps | 31.68 fps | **1.682x** |

The two N2 runs agree to 0.4 % and the two V3 runs at 12 slices agree to 0.2 %. The V3 figure was **not** an
outlier to be dropped: the vector gain really is **8 % smaller on the wider core**, reproducibly, because a wider
machine helps the scalar decoder more. That is the same direction the Apple-silicon caveat at the end of this file
argues, and it is cited there for that. So "1.69x" means "on Neoverse-N2 at 12 slices", not "on ARM"; the honest
range over the two cores is **1.56-1.70x**. The 1-slice figure is higher because fewer wavefront groups fall on the
heavier picture-edge path.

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
| NEON against scalar, 10 clips x 3 keyframe intervals x 3 slice counts (10-bit, grey, grey 10-bit, 4:2:2, 4:4:4, 317x181, 9x64, 33x35), both kinds, 1 and all threads | ARM runner, real intrinsics, commit `c87ab0e` | *measured*: 90 cases, **0 not bit-exact** — but this is the port **before** the CLZ quantisers and the skip-spatial change |
| **the same matrix on the shipped kernels** | ARM runner, real intrinsics, commit `282c2a6` (Neoverse-V3) | *measured*: 90 cases, **0 not bit-exact** — this is the merge gate, and it passes |
| every file in `dcx/` reaches the FFmpeg tree (the check the first full bench failed for want of) | ARM runner | *measured*: **all copied** |
| the same matrix, 9 clips, on this laptop through a plain-C stand-in for the intrinsics (`research/dcxv-neon/shim/`, test only) | *laptop* | *measured*: 81 cases, **0 not bit-exact**, on the shipped kernels |
| 252 further cases by an independent reviewer through the same shim: odd and 1x1 geometries, randomised widths and heights 1-65, every chroma layout, plus branch counters showing the all-temporal, mixed, no-temporal, edge and partial-store paths are all exercised on 8-bit, 10-bit and 4:4:4 | *laptop* | *measured*: **0 failures** |
| CLZ quantisers against the threshold form, every difference | both | *measured*: 2558 values, **0 wrong** |
| 1080p real video, 12 slices and 1 slice, both kinds, 1 and all threads | ARM runner | *measured*: **bit-exact** every run |
| x86 AVX2 gathers and permutes still bit-exact, NEON kinds correctly reported unavailable | x86 | *measured*: **bit-exact** |
| T1-T28 | see the bench section | |

## Where the remaining time goes — measured, not guessed

The inner step was timed on its own (`research/dcxv-neon/bench/kernbench.c`, 3 000 000 steps, median of 3 runs,
one build per ablation with one part of the step removed by `ablate.py`; ablated builds decode nonsense and only
their timing is read). Scalar in the same harness is the same per-sample work written the way the scalar decoder
writes it.

**What this instrument cannot tell you**, stated before its numbers are used:

- Its header claims the step is branch-free and so costs the same whatever the data. That stopped being true in the
  same change that produced most of the speed-up: the step now branches on whether every lane is temporal, on
  whether the two blocks carry the same mode, and on whether every lane is inside the plane.
- Its temporal loop sets every block temporal, so **every** step takes the new all-temporal fast path and the mixed
  path is never timed. On real content the mixed path is 2-5 % of steps (counted by an independent reviewer on
  bbb12: 67 742 mixed against 2 024 245 all-temporal and 258 868 no-temporal). Its spatial loop passes no mode row
  at all, so it skips work a real spatial step in an inter frame still does. **Both loops are synthetic extremes
  that flatter the change**, which is why the whole-decoder figure, not the step figure, is what the verdict uses.
- Its one scalar figure is the **spatial** scalar predictor, and it is the denominator for both NEON columns. The
  scalar temporal path is cheaper than the scalar spatial one (three gradients and patch reads instead of five
  gradients and two more), so the 2.04x temporal ratio **overstates** the temporal gain by an unmeasured margin.
  Its scalar loop also carries a `volatile` store per sample that the NEON loops do not: another bias the same way.
- Everything in it is cache-resident, which is the point of the "floor" argument below but also its weakness.

| | ns per sample | against scalar |
|---|---|---|
| scalar, per-sample work (spatial predictor) | 16.82-17.79 over all runs | 1.00x |
| NEON step, spatial block, no mode row (`kern5`) | 7.10 | **2.41x** |
| NEON step, temporal block, every lane temporal (`kern4`) | 8.40 | **2.04x**, and overstated: see the caveats above |
| whole decoder, 1080p crowd_run, N2 (`kern4`, `kern5`) | 12.0 | **1.69x** |

The step is 2.0-2.4x; the decoder is 1.69x. The difference is **~3.6 ns per sample that does not vectorise at all**,
and the scalar decoder carries almost the same amount (its real figure is 20.3 ns/sample against 17.1 for the same
work in a cache-resident microbenchmark). Two candidates for it were measured and both came back small:

- the scalar patch builder, shared by every decoder kind: *measured* **0.492 ns/sample**, about 4 % of decode time.
  This is a **lower bound**, not the figure the argument wants: its reference plane is 256 KiB and therefore
  cache-resident, so it cannot by itself rule the patch builder out of the real working set.
- the picture-edge path: *static* **764 instructions against 679** for the interior step, i.e. ~13 % heavier, over
  ~22-24 % of steps at 12 slices — so about 3 % of decode time *if* instructions stood for time, which for a path
  with a data-dependent store loop they only roughly do. (An earlier inference of "2.2x" came from comparing two
  clips measured before and after the day's fixes; the instruction count refuted it.)
- **Two decoder-level ablations meant to settle both of these failed and produced no number**: removing the patch
  builder or the edge path makes the decoder read past the ends of the streams, and the corrupt-data guard
  correctly refuses (23 and 18 `decode error -3`). So the attribution of the ~3.6 ns rests on the two bounds above
  plus the subtraction below, and that subtraction — a cache-resident microbenchmark against a real decoder on a
  different working set — is the weakest evidence in this file. It is a plausible account, not a measurement.

What is left is the real working set: 768 KiB of symbol tables across three planes, a 2 MB output plane and the
reference reads, none of which the cache-resident microbenchmark has. It is a floor under both decoders, so it caps
the ratio however fast the step becomes.

Inside a temporal step (8.40 ns/sample, N2, `kern4`), measured shares. **These are not a partition**: each ablated
build changes the data flow, not just the instruction mix (removing the symbol table makes `e` an arithmetic value,
so the symbol stream, the raw-bit counts and the cache pattern all change), so the deltas are neither independent
nor additive. Read them as "what removing this one part saved", in rank order, not as percentages that sum.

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

To reach 1.96x the step has to come down about **20 %** (*computed*: a 20.3 ns/sample scalar decoder at 1.96x is
10.36 ns/sample; less the ~3.6 ns/sample floor leaves 6.76 against today's 8.40).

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
   what makes lockstep spill today. Two things the estimate leaves out: the CLZ constant changes with lane width
   (`K = 32 - SH` becomes `16 - SH` for a 16-bit count of leading zeros) and `|d| + (1 << SH) - 1` must still not
   overflow the narrower lane.
3. The two together land at *computed* **~2.0x**, i.e. at the bar and not past it. Nothing here suggests the 2.5-4x
   that the x86 port implied is reachable on a 128-bit vector. AVX2 does the same eight lanes in one register and
   has a hardware gather; on the author's own x86 machine the AVX2 decoder is *laptop, measured* **2.27-2.47x**
   (median 2.38x, three runs of five rounds, bbb12 640x360) the scalar one — not the 2.65x an earlier single
   one-round run of mine suggested, which I have withdrawn. That figure is a different machine class and a
   different clip size from the ARM figures and is quoted only to show the order of the gap, not as a ratio of
   ratios.

## Predictions against outcomes

| # | prediction | outcome |
|---|---|---|
| P1 | prediction+context part 3-6x scalar, as a gate to run **before** writing the rest of the port | **refuted, and the gate was skipped**: the nearest thing measured, the spatial step, is 2.41x, below the 3x floor. (The 3.47x in the tables is the step with the context *removed* — the opposite quantity.) PREDICTIONS.md said a failure here meant stopping to measure with `perf stat` before continuing; the port was already written when the first measurement ran. The later ablations did the diagnosis the gate was for, but out of order. |
| P2 | full NEON decode 2.0-3.2x scalar, point estimate 2.5x | **refuted**: 1.69x |
| P3 | beats x264 ultrafast on 9-14 of 14 clips, P(majority) 0.6 | **refuted** (see the bench section) |
| P4 | lockstep is not a win on ARM; single-job 1.0-1.3x faster | **direction held, magnitude not established**: single-job ahead in 6 of 7 comparisons, but by 0.3-4 %, which is inside build-to-build noise. The one case where lockstep led (crowd at 1 slice, 22.61 against 22.21 fps, +1.8 %) is a case where lockstep has nothing to pair with — the driver passes `B = NULL` when a plane has one slice — so it is the same code and that 1.8 % is pure layout noise. The ordering of kinds 3 and 4 is not settled; what is settled is that lockstep is not the win it is on AVX2. |
| P5 | output byte-identical, x86 unchanged, encoded files unchanged | **held** |
| P6 | the neutral control lands within +/-2 % | see the bench section |
| P7 | the all-threads majority equals or is one clip worse than the one-thread majority | see the bench section |

The earlier estimate in `research/dcxv-v3/BENCH_2026-12-03.md` — "NEON 1.5-2.2x the scalar decoder, chance of
beating x264 ultrafast on most clips about 1 in 3" — was **right**, and my revision of it upward was wrong. Its
reason (128-bit registers, no gather) was the correct one; mine (that AVX2 is gather-throughput-bound, so NEON's
cheaper hand-made gather would make up for the doubled arithmetic) was wrong on both halves: the hand-made gather
is not cheaper than a real one even on ARM (SVE2 beats it by 1.28x on the same machine), and the doubled arithmetic
is the whole story.

## Risks in shipping this, found in review

1. **The repository's own CI does not build or test the NEON path.** `.github/workflows/build.yml` runs on
   `ubuntu-24.04` only, so every NEON figure and every NEON bit-exactness check in this file came from the private
   bench runner, not from CI. Adding an `ubuntu-24.04-arm` job that runs T1-T28 is the obvious fix and is **not**
   done on this branch.
2. **A release would make NEON the default on Apple silicon, where it has never run.** `.github/workflows/release.yml`
   builds `libdcx.dylib` with `clang -arch arm64`, and `dcxv3_cpu_simd()` returns a NEON kind unconditionally on
   AArch64. No Apple core has executed this code. Either measure it on a macOS ARM runner first, or ship with
   `DCXV3_NEON_DEFAULT` set to the scalar kind on Apple until it has been.
3. **Nothing statically ties the CLZ quantiser constants to the threshold ladders.** `DCXV_T10` / `DCXV_T10B` are
   `#ifndef`-overridable. If the thresholds ever stop being `(2^k - 1) << SH`, AVX2 and the scalar decoder need new
   constants and would be caught, while NEON would diverge **silently**. A compile-time assertion over the ladder
   would close it; also not done on this branch.
4. `README.md` still calls the version-3 files "scalar and AVX2 decoders" and does not list `dcx/dcxv3_neon.h`.

## What this does not cover

- **Apple silicon.** GitHub's macOS ARM runners are not in this harness, so no Apple figure exists. Apple cores are
  much wider than Neoverse-N2 and have no SVE, so neither the result nor the SVE2 recommendation transfers.
- **SVE2 as a decoder path.** Only the gather primitive was measured, not a working SVE2 decoder.
- **32-bit ARM** (armv7 NEON) is neither targeted nor measured.
- **Encoding on ARM** is untouched; only the decoder changed.
- The 16-bit-lane redesign is an estimate from measured shares, not a built-and-timed result.
- `research/dcxv-neon/qtest.c` reads only lane 0, so a quantiser bug confined to the upper half of the register
  pair would not show there. The format matrices would catch it, and have.
