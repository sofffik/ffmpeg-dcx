# dcxv bitstream 3: a NEON decoder for ARM — results

Branch `dcxv-neon`. Written 2026-12-17. Predictions were written first, before any code, in `PREDICTIONS.md` at the
root of this branch; this file reports against them.

Provenance is labelled on every figure. *measured* = a GitHub runner job (`ubuntu-24.04-arm`, 4 vCPU, gcc 13.3.0)
or, where said, `ubuntu-24.04` (x86-64). *computed* = arithmetic on measured figures, not itself run. *static* = an
instruction count from a local cross-compile (clang via `python -m ziglang cc`), which is not a timing. *laptop* = a
run on the author's own x86 machine, a different machine class from the runners. Nothing here was simulated.

**The ARM runner pool is not one CPU.** Of the eleven ARM jobs run for this work, **eight landed on Neoverse-N2 and
three on Neoverse-V3**, a wider core: `kern3`, the merge gate, and the first full bench. They are not consecutive in
time (the V3 job at 11:25Z sits between N2 jobs at 11:06Z and 11:31Z), so the pool hands out whichever core it
likes — which is why the full bench was simply run again until an N2 job came up. Both cores are reported in full;
every ARM figure below names its core.

## Verdict against the bar

**The bar is met.** The bar was: dcxv v3 decoding faster than x264 ultrafast on a clear majority (8) of the 14 clips
on ARM. *Measured* on **Neoverse-N2**, the core the task was framed against:

| | NEON / scalar v3 | faster than x264 ultrafast |
|---|---|---|
| one thread | **1.88-2.31x**, median 2.06 | **10 of 14** |
| all threads | **1.84-2.26x**, median 2.02 | **10 of 14** |

It was 0 of 14 before this work. A neutral control built in the same job agrees with the real build to within
**-0.5 % to +0.9 %**, and every win but one sits outside that band, so the majority is not a code-movement artefact.

That took three stages, each chosen from a measurement rather than a guess: the port itself reached 1.30x, counting
leading zeros instead of comparing against thresholds took it to 1.48x, not computing the spatial predictor inside
an all-temporal step took it to 1.69-1.79x, and moving the pixel part of the step into 16-bit lanes took it to
**2.06x**. The fourth was decided only after a measurement killed the obvious candidate: an SVE2 gather, 1.28x as a
primitive, is **0.83x in the form that would actually ship** (see below), so it was never built.

**The task's 2.5-4x target for NEON/scalar is still not reached**: median 2.06, best clip 2.31. In the x86 job of
the same bench run the AVX2 decoder is **2.64-4.19x, median 3.15x** scalar, so NEON now gets about **65 %** of the
x86 vector gain on a vector half as wide with no gather. The gap that remains is the vector width itself.

What it delivers: the ARM decoder is **88-131 % faster** than it was, bit-for-bit identical output, no bitstream
change, and the whole x86 side untouched. dcxv went from losing to x264 ultrafast on 14 of 14 clips to winning on
10 of 14, while staying **2.81-4.90x** FFV1 and **2.69-4.79x** x265 on 14 of 14.

### The measured 14-clip bench, Neoverse-N2, one thread

Run 50078079352. Control column is the do-nothing build timed in the same rounds.

| clip | v3 scalar | v3 NEON | control | NEON/scalar | control/NEON | x264 ultrafast | NEON/x264uf |
|---|---|---|---|---|---|---|---|
| crowd | 15.7 | 30.4 | 30.4 | 1.93x | +0.1 % | 30.7 | 0.99x |
| park | 16.3 | 32.6 | 32.6 | 1.99x | +0.1 % | 31.3 | **1.04x** |
| pedestrian | 17.7 | 36.2 | | 2.05x | | 40.5 | 0.89x |
| riverbed | 17.7 | 39.7 | | 2.24x | | 35.7 | **1.11x** |
| OldTownCross | 16.1 | 30.1 | | 1.88x | | 31.2 | 0.96x |
| Aerial3200 | 14.7 | 29.4 | | 2.00x | | 28.8 | **1.02x** |
| Boat | 15.0 | 30.9 | | 2.07x | | 30.0 | **1.03x** |
| DinnerSceneCropped | 16.2 | 34.7 | | 2.14x | | 29.9 | **1.16x** |
| FoodMarket | 15.8 | 33.2 | | 2.11x | | 29.7 | **1.12x** |
| RitualDance | 17.6 | 35.1 | | 1.99x | | 38.8 | 0.91x |
| ToddlerFountain | 15.9 | 35.0 | | 2.20x | | 28.9 | **1.21x** |
| TunnelFlag | 15.3 | 31.7 | | 2.07x | | 28.9 | **1.10x** |
| MeridianShore | 15.6 | 31.1 | | 2.00x | | 30.2 | **1.03x** |
| SolLevanteDragons | 17.2 | 39.9 | | 2.31x | | 31.8 | **1.26x** |

NEON / scalar **1.88-2.31x, median 2.06**. NEON / x264 ultrafast 0.89-1.26x, median 1.04: **10 of 14** one thread,
and **10 of 14** all threads (1.84-2.26x, median 2.02). Also NEON / x265 **2.69-4.79x** and NEON / FFV1
**2.81-4.90x**, on 14 of 14.

The control, from the same run, per thread setting:

| | NEON | scalar | lockstep |
|---|---|---|---|
| one thread | **-0.52 % to +0.86 %** | -0.29 % to +0.41 % | — |
| all threads | **-1.74 % to +1.79 %** | -2.17 % to +0.79 % | -1.49 % to +1.29 % |

**One thread**, resolvable to about 1 %: all ten wins are clear (the narrowest, Aerial3200, by 2.1 %) and so are the
four losses — pedestrian 0.894x and RitualDance 0.905x by a wide margin, OldTownCross 0.965x by 3.5 %, crowd 0.987x
by 1.3 %, narrow but outside the band. Ten clear wins, three clear losses, one narrow loss; no ties.

**All threads**, resolvable only to about 1.8 %: the ten wins are still all clear (the narrowest, park, by 5.0 %),
but of the losses crowd at 0.987x is **inside** the band and is not resolvable. Ten clear wins, three clear losses,
one unresolved — the majority holds either way. The x86 job of the same run has a wider vector control still,
-1.29 % to +2.41 % on one thread and -2.08 % to +7.08 % on all threads (one outlier clip).

The two heaviest losses are the two clips where x264 ultrafast is fastest in absolute terms (pedestrian 40.5 fps and
RitualDance 38.8, against 29-36 for the rest) — but that is not the whole story, since riverbed at 35.7 fps and
SolLevanteDragons at 31.8 are the third and fourth fastest for x264 and dcxv wins both.

Bit-exactness in the same run: 28 files, **0 disagreements between decoder kinds, 0 encoded files not bit-exact**.
`ci_test` did not execute in this run through a fault in my launcher (see "Tests"); it passes 28 of 28 on both
architectures in run 50091860794 on the final commit.

### Which decoder kind should be the default

The bench gives 28 paired comparisons of single-job against lockstep on the 16-bit kernel:

| | lockstep ahead | spread | median |
|---|---|---|---|
| one thread | 6 of 14 | -2.84 % to +3.31 % | **-1.27 %** |
| all threads | 11 of 14 | -1.13 % to +4.56 % | +0.76 % |

They point opposite ways. One thread favours single-job by a median 1.27 %, which is outside the +/-0.9 % control
band; all threads favours lockstep by 0.76 %, which is inside it. So `DCXV3_NEON_DEFAULT` stays
`DCXV3_SIMD_NEON` (single-job) — the only configuration where the difference is resolvable prefers it. On the
32-bit kernel single-job won on both; the 16-bit kernel spills nothing, which is what let lockstep catch up at all.

### Repeats and spread (the 32-bit kernel, superseded)

**These are the kernel BEFORE the 16-bit lanes** (`dcx/dcxv3_neon.h` was rewritten in `ce191cd`); the shipped
decoder is 2.06x, not 1.56-1.70x. They are kept because they are the only place the two cores are compared on the
same clip. Same clip (crowd_run 1080p, 20 frames), one thread, median of 5 rounds:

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

`dcx/dcxv3_neon.h` (265 lines) plus a block of shared helpers in `dcx/dcxv3.h`: the AVX2 kernels of
`dcx/dcxv3_avx2.h` ported to AArch64 Advanced SIMD. Same residual layout, same static per-frame probability tables,
**no format change**. The eight rows of a wavefront group live in two 128-bit registers instead of one 256-bit one.
Two decoder kinds are selectable at run time, `DCXV3_SIMD_NEON` (3, one slice-plane per step) and
`DCXV3_SIMD_NEON2` (4, two in lockstep, which is what AVX2 does).

Four things differ from a literal translation, each for a measured reason:

0. **The pixel part of the step runs in 16-bit lanes, so all eight rows sit in one register.** Samples,
   predictions, quantised gradients and the context all fit: the widest spatial context is 16 637 and the widest
   temporal one 17 994, against int16's 32 767. Only the rANS state, the bit positions and the table indices stay
   32 bits, with narrowing at the four places the domains meet (the context into the map lookup, the residual back
   out, the lane mask for the edge rules, and the patch samples). *Measured* on the generated code: the interior
   step falls from 679 to 480 instructions and the edge-and-first-group step from 785 to 586, with register spills
   from 4 and 12 to **zero** — the spills were what the register pair cost. On the real decoder on Neoverse-N2 this
   is worth **1.69x -> 1.944x** on crowd_run. A plane wider than `DCXV3_NEON_MAXW` falls back to scalar, because the
   16-bit lanes hold the sample index; the fallback is chosen in `dcxv3_pick_simd`, the single place any caller can
   get a kind from. One property this change relies on that the 32-bit version did not: `dcxv3_patches` fills only
   temporal blocks, so in a **mixed** step the lanes in a spatial block read uninitialised patch memory, and in
   16-bit lanes a difference like `L - qL` can wrap where it previously had 32 bits of headroom. The wrap is
   confined — `p2` is clamped before use, `eq(Mv, 1)` is false for a spatial lane so the unclamped `q0` is never
   selected, and both `pred` and `c` are blended back by `isT` — so nothing escapes to the one index derived from
   the 16-bit domain. An independent reviewer tested exactly this by poisoning the patch buffers with 0x00, 0x80,
   0x7f, 0xff and 0x01 and running 30 mixed-path cases of each: **150 cases, 0 failures**.

1. **The quantisers are a count of leading zeros, not a run of comparisons.** Both quantiser ladders have
   thresholds `(2^k - 1) << SH` (8-bit: 0, 1, 3, 7, 15 and 0, 4; 10-bit: 0, 4, 12, 28, 60 and 0, 16), so the level
   is `K - max(clz(|d| + (1 << SH) - 1), K - LMAX)` with `K = 16 - SH` for the 16-bit lanes the step now uses
   (`32 - SH` while it was 32-bit): four instructions per eight lanes instead of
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
| **the same matrix on the shipped kernels** | ARM runner, real intrinsics, commit `efe185b`, the final one (Neoverse-N2) | *measured*: 90 cases, **0 not bit-exact** — this is the merge gate, and it passes. It also passed at `87bc20f` (Neoverse-V3) and `eceaff2` (N2), so both cores have run it |
| the quantiser ladders, all eight lanes, on real intrinsics | ARM runner, commit `efe185b` | *measured*: 2558 differences x 8 lanes, **0 wrong** |
| the width guard: every request value at a width past the limit | ARM runner, commit `efe185b` | *measured*: **all six requests fall back to scalar**; nothing tested this until the bypass below was found |
| every file in `dcx/` reaches the FFmpeg tree | ARM runner, commit `efe185b` | *measured*: **all copied** |
| the same matrix, 9 clips, on this laptop through a plain-C stand-in for the intrinsics (`research/dcxv-neon/shim/`, test only) | *laptop* | *measured*: 81 cases, **0 not bit-exact**, on the shipped kernels |
| 252 further cases by an independent reviewer through the same shim: odd and 1x1 geometries, randomised widths and heights 1-65, every chroma layout, plus branch counters showing the all-temporal, mixed, no-temporal, edge and partial-store paths are all exercised on 8-bit, 10-bit and 4:4:4 | *laptop* | *measured*: **0 failures** |
| CLZ quantisers against the threshold form, every difference | both | *measured*: 2558 values, **0 wrong** |
| 1080p real video, 12 slices and 1 slice, both kinds, 1 and all threads | ARM runner | *measured*: **bit-exact** every run |
| x86 AVX2 gathers and permutes still bit-exact, NEON kinds correctly reported unavailable | x86 | *measured*: **bit-exact** |
| T1-T28 | ARM Neoverse-N2 and x86-64 runners | *measured*: **28 pass, 0 fail on both** |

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

## What would close the gap — written BEFORE the 16-bit lanes were built (superseded)

**This whole section predates the change that closed the gap.** Item 2 proposes the 16-bit lanes as an estimate;
they are now built, shipped and measured at median 2.06x, and its "~1.69x -> ~1.89x" undershot the real +15 %.
Item 1 is SVE2, withdrawn on measurement. Item 3's conclusion ("the two together land at ~2.0x, i.e. at the bar and
not past it") is wrong in both halves. It is kept because item 2's estimate is the one forward estimate in this work
that pointed the right way, and because the reasoning is the record of how the decision was made.

On Neoverse-V3 the bench says the gap to 8 of 14 is **+4.2 %** (the 8th-best clip is at 0.96x). On Neoverse-N2 it
is wider: *computed* from the December ratios, the step would have to come down about **20 %** (a 20.3 ns/sample
scalar decoder at the 1.96x an N2 majority needs is 10.36 ns/sample; less the ~3.6 ns/sample floor leaves 6.76
against today's 8.40).

1. **SVE2 gathers — MEASURED AND WITHDRAWN. Do not build this.** Neoverse-N2 has SVE2 at 128 bits, whose `LD1W`
   gathers four lanes in one instruction, and on a chain that stays in SVE registers it is *measured* **1.28x the
   hand-made NEON gather on N2 and 1.46x on V3**. But the decoder's step is NEON, so a gathered value has to reach
   a NEON register. The free way is `svget_neonq` / `svset_neonq`, which is GCC 14+ / clang 18+ — **the runner's gcc
   13.3 does not have them**, and nor does the local toolchain. Without them the bridge is a 16-byte store and load
   through the stack per gather, and there are three to five gathers per step. Measured in the shippable form:
   **17.22 ns per round against NEON's 14.27 = 0.83x, i.e. 17 % SLOWER**, reproducible to 0.001 ns over three runs
   with the NEON control inside the same binary (`gather2`, Neoverse-V3). So the +7 % this section previously
   claimed is **wrong and withdrawn**: bolting an SVE2 gather onto a NEON kernel costs speed, it does not buy it.
   SVE2 pays only if the *whole* step is SVE — a rewrite, not a port, with its own bit-exactness work — and it would
   still do nothing for Apple silicon. What follows is the original reasoning, kept because the primitive
   measurement stands and because the mistake (timing a primitive in isolation and assuming it composes) is the
   same one this file records elsewhere.

   Original reasoning, superseded:
   `research/dcxv-neon/bench/gatherbench.c` times the decoder's own two-level dependent lookup both ways:
   *measured* **SVE2 10.18 ns per round against NEON 13.01, = 1.28x**, three runs each, 1.278-1.280x, with the same
   NEON code inside the SVE2 binary as a control (13.005-13.025 against 13.096-13.129 in the NEON-only build, 0.8 %
   apart). Applied to the 42 % lookup share that is ~9 % of the step, ~7 % of decode: *computed* **1.69x -> ~1.81x**.
   It needs a third kind and run-time `HWCAP_SVE2` detection, and it does nothing for Apple silicon, which has no
   SVE. The "+7 % of decode" is derived on **N2** (step 8.40 of 12.0 ns/sample = 70 % of decode); carried to **V3**
   it is if anything conservative, since there the step is 8.78 of 11.03 ns/sample = 80 % of decode and the same
   saving is worth ~7.3 %. Applied per clip to the V3 bench table, +7 % puts exactly **10 of 14** clips past x264
   ultrafast — a clear majority — so this one change, already measured as a primitive, is the whole remaining
   distance on that core.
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

## The 14-clip bench on the 32-bit kernel (superseded, kept for the record)

**Everything in this section measures the kernel BEFORE the 16-bit lanes.** The verdict section above has the final
numbers. It is kept because the two cores behave differently in a way the final single-core run does not show, and
because the N2-against-V3 reasoning here is still the best account of that.

Run 50047660677, `research/dcxv-neon/bench/full.sh`, commit `b0dd53b`. 1080p 4:2:0, first 60 frames of each clip:
the same 5 Xiph 8-bit and 9 AOM 10-bit clips as `research/dcxv-v3/BENCH_2026-12-03.md`. FFmpeg n7.1 + dcx +
libx264 + libx265 built in the job; decode timed by `decbench` with the packets already in memory, dcxv through
libdcx once per decoder kind, the rivals through libavcodec; median of 3 rounds; every decode hashed against the
source in an untimed pass. **The ARM job landed on Neoverse-V3, not Neoverse-N2** — see "Which ARM core" below.

### Decode frames per second, one thread, ARM Neoverse-V3

| clip | v3 scalar | v3 NEON | NEON/scalar | x264 ultrafast | NEON/x264uf | x265 | FFV1 |
|---|---|---|---|---|---|---|---|
| crowd | 18.7 | 29.1 | 1.56x | 31.1 | 0.93x | 10.8 | 7.9 |
| park | 19.6 | 30.8 | 1.57x | 31.6 | 0.98x | 11.1 | 8.2 |
| pedestrian | 22.1 | 33.8 | 1.53x | 40.7 | 0.83x | 14.0 | 12.9 |
| riverbed | 22.2 | 37.0 | 1.66x | 35.8 | **1.03x** | 10.9 | 11.1 |
| OldTownCross | 19.0 | 29.3 | 1.54x | 31.5 | 0.93x | 11.5 | 8.3 |
| Aerial3200 | 17.5 | 28.6 | 1.63x | 29.7 | 0.96x | 9.0 | 7.1 |
| Boat | 17.5 | 29.3 | 1.67x | 30.9 | 0.95x | 9.6 | 7.0 |
| DinnerSceneCropped | 19.5 | 32.4 | 1.66x | 30.5 | **1.06x** | 8.7 | 7.4 |
| FoodMarket | 18.8 | 31.3 | 1.67x | 30.4 | **1.03x** | 8.2 | 7.4 |
| RitualDance | 21.3 | 32.5 | 1.53x | 39.4 | 0.82x | 12.6 | 11.8 |
| ToddlerFountain | 19.2 | 33.4 | 1.74x | 29.4 | **1.14x** | 7.7 | 7.0 |
| TunnelFlag | 18.1 | 29.7 | 1.64x | 29.7 | **1.00x** | 8.7 | 7.5 |
| MeridianShore | 18.5 | 29.4 | 1.58x | 30.8 | 0.96x | 9.7 | 8.8 |
| SolLevanteDragons | 20.5 | 37.1 | 1.81x | 31.9 | **1.16x** | 10.9 | 10.6 |

NEON / scalar **1.53-1.81x, median 1.64**. NEON / x264 ultrafast 0.82-1.16x, median 0.97: **faster on 6 of 14**
(lockstep 5 of 14). Read against the control band below (+/-0.4 % one thread), that is **five clear wins and one
tie**: TunnelFlag is 1.003x. NEON / x265 **2.41-4.33x** and NEON / FFV1 **2.63-4.81x**, on 14 of 14 both.

### Decode frames per second, one thread, ARM Neoverse-N2

Run 50059218194, the same script and the same clips, repeated until the pool gave an N2 job. **This is the core the
task was framed against**, and the December record's machine.

| clip | v3 scalar | v3 NEON | NEON/scalar | x264 ultrafast | NEON/x264uf | x265 | FFV1 |
|---|---|---|---|---|---|---|---|
| crowd | 15.7 | 26.5 | 1.69x | 30.7 | 0.86x | 10.4 | 8.2 |
| park | 16.5 | 28.4 | 1.73x | 31.3 | 0.91x | 10.7 | 8.5 |
| pedestrian | 17.8 | 31.5 | 1.77x | 40.5 | 0.78x | 13.3 | 12.9 |
| riverbed | 17.8 | 34.4 | 1.93x | 35.7 | 0.96x | 10.3 | 11.3 |
| OldTownCross | 16.3 | 26.9 | 1.66x | 31.3 | 0.86x | 11.3 | 8.5 |
| Aerial3200 | 14.7 | 26.1 | 1.78x | 28.7 | 0.91x | 8.6 | 7.2 |
| Boat | 14.9 | 27.0 | 1.81x | 29.9 | 0.90x | 9.0 | 7.1 |
| DinnerSceneCropped | 15.9 | 29.7 | 1.86x | 29.8 | 0.99x | 8.3 | 7.6 |
| FoodMarket | 15.6 | 28.7 | 1.84x | 29.5 | 0.97x | 7.8 | 7.6 |
| RitualDance | 17.5 | 30.3 | 1.73x | 38.8 | 0.78x | 11.7 | 11.9 |
| ToddlerFountain | 16.0 | 30.8 | 1.93x | 28.9 | **1.07x** | 7.4 | 7.1 |
| TunnelFlag | 15.3 | 27.6 | 1.80x | 28.9 | 0.95x | 8.2 | 7.7 |
| MeridianShore | 15.5 | 27.0 | 1.74x | 30.3 | 0.89x | 9.2 | 9.0 |
| SolLevanteDragons | 17.2 | 34.7 | **2.02x** | 31.9 | **1.09x** | 10.2 | 10.8 |

NEON / scalar **1.66-2.02x, median 1.79** — *higher* than on V3. NEON / x264 ultrafast 0.78-1.09x, median 0.91:
**faster on 2 of 14** (lockstep 2 of 14). All threads: NEON / scalar **1.61-1.96x, median 1.76**; NEON / x264
ultrafast 0.79-1.10x, median 0.92; **faster on 3 of 14** (lockstep 4 of 14). Neutral control in the same job: NEON
-0.5 % to +0.3 %, scalar -0.5 % to +0.5 %. Bit-exactness: 28 files, **0 disagreements between kinds, 0 encoded
files not bit-exact**. `ci_test`: **28 pass, 0 fail** — the launcher's CRLF fault is gone, so **T1-T28 pass on ARM**.

**The two cores disagree in opposite directions and both matter.** N2 gives the bigger *vector* gain (1.79 against
1.64 median) because a narrower machine has more for vectorisation to recover; V3 gives more *wins against x264*
(6 of 14 against 2 of 14) because on V3 the scalar decoder is already relatively closer to x264 (scalar/x264
0.54-0.66 against 0.51 on N2, while x264 itself decodes within 3 % as fast on both). So:

| | Neoverse-N2 (measured) | Neoverse-V3 (measured) |
|---|---|---|
| NEON / scalar, one thread | **1.66-2.02x** (median 1.79) | 1.53-1.81x (median 1.64) |
| faster than x264 ultrafast, one thread | **2 of 14** | **6 of 14** |
| faster than x264 ultrafast, all threads | 3 of 14 | 6 of 14 |
| gap to 8 of 14 | **+10.0 %** (8th-best clip 0.909x) | +4.2 % (8th-best clip 0.960x) |

My earlier projection of "0 of 14 on N2" was **too pessimistic**: it multiplied the December N2 x264 ratios by the
*V3* per-clip vector gains, and the N2 gains are larger. The measured answer is 2 of 14, and the gap to a majority
on N2 is **+10.0 %**, not the +22.7 % that projection implied. That is inside what SVE2 (*computed* +7 %) and the
16-bit redesign (*computed* +12-15 %) together are worth, so the bar looks reachable on N2 too — by two changes
rather than one. **Every N2 figure in this section supersedes the projection further down; I have left the
projection and its error in place rather than deleting it.**

### Decode frames per second, all threads (4 vCPU), ARM Neoverse-V3

NEON / scalar **1.50-1.78x, median 1.62**. NEON / x264 ultrafast 0.85-1.18x, median 0.99: **faster on 6 of 14**
(lockstep 6 of 14) — and here the control band is +/-3.4 %, so the 6th win (1.027x) is inside noise: five clear,
one unresolved. NEON / x265 2.52-4.26x, NEON / FFV1 2.60-4.65x. Per clip, NEON fps: crowd 110.8, park 118.2, pedestrian 128.6, riverbed 142.2, OldTownCross
112.3, Aerial3200 108.6, Boat 112.1, DinnerSceneCropped 123.8, FoodMarket 120.4, RitualDance 123.8,
ToddlerFountain 121.4, TunnelFlag 114.1, MeridianShore 113.0, SolLevanteDragons 140.6; x264 ultrafast 115.4, 119.5,
151.1, 129.2, 119.5, 112.3, 113.5, 113.8, 115.4, 146.1, 111.9, 111.1, 113.6, 119.1. **P7 held**: the all-threads
count equals the one-thread count.

### Neutral control

A second harness built in the same job from a copy of the source in which two independent statement groups of the
NEON step are written in the other order (the group that rotates `O1`/`O2` and the group that rotates `R1`/`R2`/`R3`
touch disjoint fields), with a never-called function linked ahead of the library so the hot code lands at different
addresses. Timed in the same rounds as the real build, so machine noise hits both.

Every kind the run produced, control against real, spread over the 14 clips:

| machine | kind | one thread | all threads |
|---|---|---|---|
| ARM Neoverse-V3 | NEON | **-0.42 % to +0.23 %** (median +0.04 %) | **-3.42 % to +1.23 %** (median -0.22 %) |
| ARM Neoverse-V3 | NEON lockstep | -0.13 % to +0.29 % | -0.90 % to +1.63 % |
| ARM Neoverse-V3 | scalar | -0.15 % to +0.18 % | -0.98 % to +0.69 % |
| x86-64 AMD EPYC | AVX2 permutes | **-2.29 % to +2.86 %** | **-3.66 % to +1.84 %** |
| x86-64 AMD EPYC | AVX2 gathers | -1.64 % to +1.43 % | -1.65 % to +1.67 % |
| x86-64 AMD EPYC | scalar | -1.47 % to +1.75 % | -0.60 % to +1.32 % |

**P6 holds for the one-thread ARM figures and fails elsewhere.** The one-thread ARM NEON control is +/-0.4 %, which
is what the headline 1.53-1.81x and the one-thread 6-of-14 rest on, and that is tight. But the all-threads ARM
control is +/-3.4 % and both x86 vector controls reach +/-2.9 %, so **in those tables a clip-level difference under
about 3 % is not resolvable** — which is why the all-threads 6th win and parts of the x86 ratio below are flagged
rather than asserted. (What this controls for is code placement and statement order, not a compiler loop-shape
change caused by a larger edit.)

### Bit-exactness in the bench

| | ARM | x86-64 |
|---|---|---|
| files decoded through libdcx by every available kind | 28 | 28 |
| files where two decoder kinds disagreed | **0** | **0** |
| encoded files not reproducing their source exactly | **0** | **0** |
| kinds this build refused, as it should | 1, 2 (AVX2) | 3, 4 (NEON) |

**P5 held**: scalar, NEON and NEON-lockstep agree on every clip on ARM; scalar and both AVX2 kinds agree on every
clip on x86; every encoded file is bit-exact; and `dcxv_decoder_set_simd` refuses a kind the build cannot run.

### The x86 vector decoder on the same clips

The bench's `dcxv_best` row is the same bitstream as the `dcxv_v3` row (byte-identical, checked) decoded by the kind
the CPU picks for itself, so it gives the vector-against-scalar figure on the real clips:

| machine | vector / scalar, one thread |
|---|---|
| x86-64 AMD EPYC 9V74 (AVX2) | **2.65-4.15x, median 3.17x** |
| ARM Neoverse-V3 (NEON) | **1.53-1.81x, median 1.64x** |

On the **final** 16-bit kernel ARM reaches a median 2.06x against the x86 job of that same run's **2.64-4.19x,
median 3.15x**, so NEON gets **65 %** of the x86 vector gain (*computed*, 2.06/3.15) — up from 52 % on the 32-bit
kernel. Both halves of that ratio now come from the same bench run, which the 52 % figure could not claim.
Three caveats, since this is the one figure that compares machines: the x86 kind here is **permutes** on AMD (the
explicit-kind rows in the same job agree — `lib2`/`lib0` is 2.651-4.146, median 3.208, and permutes beat gathers on
14 of 14 clips on this AMD part, as `dcxv3_avx2.h` says they should; the gathers kind is 2.569-3.949, median 3.103,
and the December record has Intel faster still), so this is one AMD configuration, not x86 in general; the x86
vector control band is +/-2.9 %; and the x86 scalar baseline is 11.8-13.7 fps against ARM V3's 17.5-22.2, so the
x86 ratio has more headroom over a slower scalar decoder. It is a ratio of ratios across machines — the same
construction the laptop figure was withdrawn for — and is quoted to show the order of the gap, nothing finer.

### Which ARM core

`ubuntu-24.04-arm` is not one CPU, and the difference changes the answer:

| | Neoverse-N2 (Dec 2026 record) | Neoverse-V3 (this bench) |
|---|---|---|
| x264 ultrafast decode | 28.8-40.6 fps | 29.4-40.7 fps |
| dcxv v3 scalar decode | 14.6-17.5 fps | 17.5-22.2 fps |
| scalar / x264 ultrafast | 0.43-0.54x | 0.54-0.66x |

**This subsection has been superseded by the measured N2 bench above.** It is kept because the projection it makes
was wrong in a way worth recording, and because its paired cross-core figures are still the clearest statement of
how the two cores differ.

Paired per clip against the December N2 raw (`research/dcxv-v3/raw/`, same harness, same FFmpeg n7.1, same gcc,
same clips): x264 ultrafast on V3 is **1.001-1.032x** its N2 speed (median +1.7 %, faster on 14 of 14 — a small but
perfectly systematic edge, not literally "the same"), while the dcxv scalar decoder is **1.174-1.275x**
(median **+21.6 %**). So the comparison against x264 is **harsher on N2**. Multiplying the December N2 per-clip
scalar/x264 ratios by this bench's per-clip NEON/scalar ratios gives NEON on N2 at *computed*
**0.66-0.96x** of x264 ultrafast — **0 of 14**, not 6 of 14. (A cruder method, a flat 1.69x on the December ratios,
gives 0.73-0.92x, also 0 of 14. Neither reaches 1.0 on any clip.) No N2 full-bench job was obtained.

**That projection was wrong: the measured N2 answer is 2 of 14, not 0.** It multiplied the December N2 x264 ratios
by the *V3* per-clip vector gains, and the N2 gains turn out to be larger (median 1.79 against 1.64), so it
understated N2 by about 10 %. The lesson is the obvious one: a cross-core projection has to carry the vector gain of
the core it is projecting onto, and that gain was exactly the unknown. What neither log records is the libx264
package version; that the x264 figures land within 3 % on 14 of 14 clips is itself evidence the binary did not
change, but `full.sh` should print it in future.

### How far the bar was, as it stood on the 32-bit kernel — and what closed it

Winning 8 of 14 needed the 8th-best clip above 1.0:

| | 8th-best clip | uplift needed | what closed it |
|---|---|---|---|
| Neoverse-N2 | 0.909x | **+10.0 %** | the 16-bit lanes, *measured* **+15 %** on crowd_run |
| Neoverse-V3 | 0.960x | **+4.2 %** | the same change, *measured* +12 % on V3 |

With SVE2 withdrawn (below), the 16-bit-lane redesign was the only remaining measured route, and it turned out to be
enough for both cores by more than the margin: N2 went from 2 of 14 to **10 of 14**. Its *computed* +12-15 % is the
one forward estimate in this file that came out right; the two before it (NEON 2.0-3.2x, SVE2 +7 %) did not.

### Tests

**T1-T28: 28 pass, 0 fail on ARM (Neoverse-N2) and 28 pass, 0 fail on x86-64 (AMD EPYC 7763)** — run
**50127347385** on commit `0c9fe76`, **the final tip**, together with the quantiser ladders (2558 differences x 8
lanes, 0 wrong) and the kind-selection cases (all six requests past the width limit fall back to scalar) on the ARM
job.

A correction to what an earlier commit message claimed: it said the tests job runs those cases "on both
architectures". On x86 it ran **neither** — `qtest` could not compile there, because the quantisers and the
`Dcxv3W` type exist only under NEON — and the job stayed green anyway, for the `|| true` reason below. The
quantiser ladder genuinely has nothing to test on x86, but `dcxv3_pick_simd` is shared code, so the kind-selection
half now builds everywhere and asserts the opposite property there: with 32-bit lanes there is no width limit, and
a wide plane must change the chosen kind not at all.

An earlier green run, 50091860794 on `87bc20f`, is **not** sufficient on its own: `f2b7ab8` afterwards changed the
decoder's kind-selection path, so the gate had to run on the tip. (Runs 50071317310 and 50059218194 also reported
28 of 28, but both are the 32-bit kernel.)

This took **three** goes, and all three failures were my bench launcher shipping Windows line endings, never the
codec:

1. The `.sha256` reference files were in the verbatim-copy list, so they reached the Linux runner with CRLF and T1,
   T3, T4, T6 and T7 — all *dcx* still-image tests, nothing to do with dcxv — compared two identical hashes and
   failed on a trailing carriage return (`e2bebe9c... != e2bebe9c...^M`). Fixed by classifying files by content
   rather than extension.
2. That content test was `grep -qU $'\x00'` — and **a shell string cannot hold a NUL**, so it searched for the
   empty pattern and matched every file. Everything was classed as binary and copied verbatim, and `ci_test.sh`
   itself arrived with CRLF (`syntax error near unexpected token '|'`, 0 pass 0 fail, run 50078079352 — the run the
   headline bench numbers come from; the decoder was unaffected because C sources tolerate CR).
3. Worse than the bug: the verification added in the same commit called the same `is_binary`, so it classed
   everything as binary, checked only "binaries byte-identical", and passed. **A check that shares a predicate with
   the thing it checks cannot fail.** There are now two checks, one by extension and one by classification, and
   only the extension one is independent — which is the one that covers `*.sh`.

`.github/workflows/build.yml` would also run T1-T28 on `ubuntu-24.04-arm` from a clean LF checkout, but see risk 1:
that workflow could not be made to run on this repository.

## Predictions against outcomes

| # | prediction | outcome |
|---|---|---|
| P1 | prediction+context part 3-6x scalar, as a gate to run **before** writing the rest of the port | **refuted, and the gate was skipped**: the nearest thing measured, the spatial step, is 2.41x, below the 3x floor. (The 3.47x in the tables is the step with the context *removed* — the opposite quantity.) PREDICTIONS.md said a failure here meant stopping to measure with `perf stat` before continuing; the port was already written when the first measurement ran. The later ablations did the diagnosis the gate was for, but out of order. |
| P2 | full NEON decode 2.0-3.2x scalar, point estimate 2.5x | **held on the final kernel**: 1.88-2.31x over 14 clips, median **2.06**, on Neoverse-N2. It was refuted on the 32-bit kernel (1.66-2.02x, median 1.79) and became true with the 16-bit lanes. The point estimate of 2.5x was still too high |
| P3 | beats x264 ultrafast on 9-14 of 14 clips, P(majority) 0.6 | **held on the final kernel**: **10 of 14** on Neoverse-N2, one thread and all threads. It was refuted on the 32-bit kernel (2 of 14 on N2, 6 of 14 on V3) |
| P4 | lockstep is not a win on ARM; single-job 1.0-1.3x faster | **the 1.0-1.3x is refuted; "not a win" holds, and the reason changed.** On the final kernel single-job leads by a median 1.27 % on one thread (outside the control band) and trails by 0.76 % on all threads (inside it) — see "Which decoder kind". The prediction's *reason* was right for the wrong kernel: lockstep spilled because two jobs' 32-bit state did not fit, and on the 16-bit kernel nothing spills, which is why it caught up from clearly-behind to level. |
| P5 | output byte-identical, x86 unchanged, encoded files unchanged | **held throughout, on every kernel**: 0 disagreements among kinds on 28 files per architecture, 0 encoded files not bit-exact, 90 ARM format cases on real intrinsics and 333 shim cases clean, T1-T28 28 of 28 on ARM and x86 |
| P6 | the neutral control lands within +/-2 % | **held for the one-thread ARM figures, which is what the verdict rests on**: -0.5 % to +0.9 % on the final run. It fails elsewhere: ARM all threads reached -3.42 % on the 32-bit run and the x86 permutes kind -2.29 % to +2.86 %. See the control table |
| P7 | the all-threads majority equals or is one clip worse than the one-thread majority | **held**: 10 of 14 on both, on the final kernel |

The earlier estimate in `research/dcxv-v3/BENCH_2026-12-03.md` — "NEON 1.5-2.2x the scalar decoder, chance of
beating x264 ultrafast on most clips about 1 in 3" — was **right**, and my revision of it upward was wrong. Its
reason (128-bit registers, no gather) was the correct one; mine (that AVX2 is gather-throughput-bound, so NEON's
cheaper hand-made gather would make up for the doubled arithmetic) was wrong on both halves: the hand-made gather
is not cheaper than a real one even on ARM (SVE2 beats it by 1.28x on the same machine), and the doubled arithmetic
is the whole story.

## Risks found in review

**Fixed on this branch:**

1. The repository's own CI did not build or test the NEON path at all. `.github/workflows/build.yml` now runs on
   `ubuntu-24.04-arm` as well, so the configuration covers it, **but it has never been seen to run**: while this
   work was done the branch lived in a private repository whose Actions were unavailable, and every job of every
   workflow there failed before executing a single step — including workflows this branch does not touch, which is
   how it was identified as a repository-level condition rather than anything about the change. Every figure in this
   file therefore comes from a separate benchmark runner, and so does the T1-T28 evidence. Now that the branch is
   merged here the configured ARM job should run on a push; **nobody has seen it pass yet.**
2. Nothing statically tied the CLZ quantiser constants to the threshold ladders, and `DCXV_T10` / `DCXV_T10B` are
   `#ifndef`-overridable, so a changed ladder would have been caught in the scalar and AVX2 decoders and would have
   made NEON diverge **silently**. `dcx/dcxv3.h` now carries a compile-time assertion over both ladders, verified to
   fire when either is changed. It sits inside `#ifdef DCXV3_NEON`, so it bites on an ARM or shim build — the shim
   build, since the ARM CI job could not be made to run (risk 1).
3. `README.md` lists `dcx/dcxv3_neon.h` and says which decoder serves which architecture.

**Still open, and the one thing here that could bite a user:**

4. **A release would make NEON the default on Apple silicon, where this code has never run.**
   `.github/workflows/release.yml` builds `libdcx.dylib` with `clang -arch arm64`, and `dcxv3_cpu_simd()` returns a
   NEON kind unconditionally on AArch64. No Apple core has executed it, and the one cross-core measurement here (the
   gain shrinking 8 % from N2 to the wider V3) suggests the gain may be smaller there, not larger. Either measure it
   on a macOS ARM runner first, or ship with `DCXV3_NEON_DEFAULT` set to the scalar kind on Apple until it has been.

## The rule this work is worth more than its numbers

Twice in one day a measurement was withdrawn, and both times for the same reason, so it is worth stating as a rule
rather than as two anecdotes:

> **A primitive measured outside the loop it has to live in is an upper bound, never an estimate.** What ships is
> the primitive *plus its data movement*, and that is a different quantity. Measure the shippable form before
> deciding anything.

- The hand-made NEON gather was assumed cheaper than a hardware one because a `vpgatherdd` costs 20-25 cycles in
  isolation. Wrong: a real gather beats it by 1.28x on the same machine.
- The SVE2 gather measured 1.28x (N2) and 1.46x (V3) on a chain that stays in SVE registers. In the decoder the
  value must cross to a NEON register three to five times per step, and this toolchain has no register bridge: the
  shippable form is **0.83x**. A 1.46x primitive is a 17 % loss once its data movement is counted.

Both numbers were right about the primitive and useless as estimates. The corollary is the cheap one: when a change
is costed, cost it in the form that would ship, and if that form cannot be built yet, say the figure is an upper
bound and not a prediction.

A second rule, from the plumbing rather than the codec:

> **A check that shares a predicate with the thing it checks cannot fail.**

The launcher's file classifier was `grep -qU $'\x00'` — a shell string cannot hold a NUL, so it matched every file.
The verification added in the same commit called the same classifier, so it checked "binaries are byte-identical",
found they were, and passed. Three CRLF faults reached the runner through that launcher in one day; the third was
only caught because a test suite that should have run reported 0 pass, 0 fail.

The same shape, in the harness rather than the launcher, and worth knowing before anyone reads a green tick as
evidence: the bench workflow runs `bash w/run.sh > result.txt 2>&1 || true`, so **the job is green whether the tests
passed, failed, or never ran**. Every test claim in this file comes from the decrypted "N pass, M fail" line, never
from the run's status. The run that reported `0 pass, 0 fail` is marked success in GitHub's UI.

## Reproducing this

`research/dcxv-neon/bench/` holds everything that ran on the runners: `full.sh` (the 14-clip bench), `smoke.sh` (the
format matrix), `kern.sh` with `kernbench.c` and `ablate.py` (the step timings and ablations), `gather.sh` with
`gatherbench.c` (the SVE2 comparison), `tests.sh` (T1-T28), `decbench.c`, `get_clip.py` and `summarize_neon.py`.
`research/dcxv-neon/qtest.c` is the quantiser and kind-selection test, and `research/dcxv-neon/shim/` is the
plain-C stand-in for the NEON intrinsics that lets the kernel be run and checked on a machine that is not ARM.

Two scripts are deliberately **not** here: the ones that packed the encrypted payload and fetched the artefacts.
They are local orchestration — paths on one machine and the handling of the runner's key — and have nothing to say
about the codec. Everything above runs standalone given a shell, a compiler and the clips.

## What this does not cover

- **Apple silicon.** GitHub's macOS ARM runners are not in this harness, so no Apple figure exists, and the one
  thing measured here points the wrong way: on the wider Neoverse-V3 the vector gain is **8 % smaller** than on N2
  (1.56x against 1.69x, two runs each), because a wider machine helps the scalar decoder more. Apple cores are much
  wider again and have no SVE, so neither the gain nor the SVE2 recommendation should be assumed to transfer.
- **SVE2 as a decoder path.** Only the gather primitive was measured, not a working SVE2 decoder.
- **32-bit ARM** (armv7 NEON) is neither targeted nor measured.
- **Encoding on ARM** is untouched; only the decoder changed.
- Nothing in the 16-bit-lane change is an estimate any more: it is built, shipped and timed on 14 clips. What is
  *not* covered is any core other than Neoverse-N2 and V3.
- `research/dcxv-neon/qtest.c` reads only lane 0, so a quantiser bug confined to the upper half of the register
  pair would not show there. The format matrices would catch it, and have.
