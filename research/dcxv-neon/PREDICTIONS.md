# dcxv bitstream 3: a NEON decoder for ARM — predictions and plan

Written 2026-12-17, before any NEON code existed. Every number below is a **prediction**, not a measurement;
each one names the run that confirms or refutes it. Measured starting points are marked *measured* and come
from `research/dcxv-v3/BENCH_2026-12-03.md` (GitHub runners, 14 clips x 60 frames, 1080p 4:2:0).

## The bar

*Measured* on ARM Neoverse-N2 (GitHub `ubuntu-24.04-arm`), one thread, version 3 scalar:

| against | ratio (v3 fps / other fps) |
|---|---|
| dcxv v2 | 2.22-3.65x |
| FFV1 | 1.35-2.21x |
| x265 | 1.31-2.13x |
| **x264 ultrafast** | **0.43-0.54x — loses on 14 of 14 clips** |

v3 scalar decodes at 14.6-17.5 fps whatever the clip; x264 ultrafast at 28.8-40.6 fps. So the bar is
**1.9-2.3x the scalar decoder on every clip** to pass x264 ultrafast everywhere, and about 1.9x on the
easiest clip to pass it on a clear majority. The task's target is 2.5-4x scalar.

## What the earlier estimate said, and why I am revising it

`BENCH_2026-12-03.md` (written before any port) predicted **NEON 1.5-2.2x scalar**, "chance of beating x264
ultrafast on most clips: about 1 in 3", on the grounds that NEON has no gather and only 128-bit registers.

I think that estimate is too pessimistic, for one reason it did not use: **the AVX2 decoder is
gather-throughput-bound, not vector-throughput-bound.** Arithmetic from the *measured* numbers:

- 1080p 4:2:0 = 3.11 Msamples/frame. AVX2 on Intel Xeon 6975P reaches 35-82 fps one thread (x264 ultrafast
  28.8-40.6 fps x 1.23-2.02) = 110-255 Msamples/s. At ~3.5 GHz that is **14-28 cycles/sample**, i.e. 110-220
  cycles per 8-sample group — with only ~70 intrinsics in the group step. That is well under 1 IPC, so the
  step is waiting, not issuing.
- What it waits on: 3-4 `vpgatherdd` per step (context map, symbol LUT, raw-bit word, plus 2-3 patch gathers
  in temporal blocks). `vpgatherdd` costs ~20-25 cycles of throughput each on this class of core. 6-8 gathers
  per lockstep pair ≈ 150-200 cycles — which is the measured figure.
- A hand-made 8-lane gather on NEON is 8 `umov` (index to a GPR) + 8 `ld1 {v.s}[k]` (table value straight
  into a lane): ~16 ops using the load and the vector-transfer pipes, which on Neoverse-N2 retire 2/cycle
  each, so ~8-12 cycles — **cheaper than one `vpgatherdd`**, not more expensive. NEON's handicap is the
  doubled arithmetic (8 lanes = two 128-bit registers, so ~140 vector ops instead of ~70), which at 2 NEON
  pipes is ~70 cycles per group. Against a scalar baseline of ~58 cycles/sample (*measured*: 16 fps at ~2.9
  GHz) = ~465 cycles per 8 samples, that is the whole argument.

So I expect NEON to land **vector-throughput-bound at roughly 90-160 cycles per 8-sample group**, i.e.
**2.9-5.2x scalar on paper**. Paper never survives register allocation, so my stated prediction discounts it.

## Predictions

| # | prediction | run that decides it |
|---|---|---|
| P1 | The prediction+context part alone (the part that was ~13x on AVX2) is **3-6x** the scalar code on Neoverse-N2 | gate run: kernel-only microbench on the ARM runner |
| P2 | Full NEON v3 decode, one thread, is **2.0-3.2x** scalar v3 (point estimate 2.5x) | full bench, ARM runner |
| P3 | NEON beats x264 ultrafast on **9-14 of 14** clips one thread; **P(majority, i.e. >= 8 of 14) = 0.6** | full bench |
| P4 | Lockstep (two slice-planes in one step, as AVX2 does) is **not** a win on ARM: 16 live state registers per job x 2 jobs > 32 NEON registers, so it spills. I predict single-job NEON is **1.0-1.3x faster** than lockstep NEON | both kinds timed in the same run |
| P5 | Output stays byte-identical to the scalar decoder on every clip and every format, and x86 output and all encoded files are unchanged | T1-T27 on ARM and x86 + per-clip hash check in the bench |
| P6 | The neutral control (a do-nothing source edit, same build) lands within **+/-2 %** of the unmodified build; anything larger means the run cannot support a speed claim | control build in the same job |
| P7 | All-threads ratios move less than one-thread ratios (both codecs scale), so the all-threads majority is **equal to or one clip worse** than the one-thread majority | full bench |

### What each result changes

- P1 fails (< 3x): the arithmetic above is wrong, the step is bound by something else. Measure *what* with
  `perf stat` on the runner before writing the rest of the port — do not continue on guesswork.
- P2 lands 1.5-2.0x: NEON ties x264 ultrafast on the hard clips only. That is still worth merging (it is free
  speed on Graviton and Apple silicon) but the "fast on every architecture" claim stays unsupported on ARM,
  and the report must say so.
- P2 >= 2.3x on the worst clip: the bar is met and the claim holds on ARM.
- P4 either way only decides which kind `dcxv3_cpu_simd()` picks on ARM.
- P5 fails: stop. Bit-exactness is a recorded property of this codec; a fast path that breaks it is not
  shippable and the branch does not merge.

## Plan

1. `dcx/dcxv3_neon.h`: port of `dcxv3_avx2.h`'s kernels, 8 lanes as two `int32x4_t`. Same residual layout,
   same static per-frame tables, **no format change**. Specific choices:
   - lane shift `dcxv3x_sh1` -> two `vextq_s32`
   - `_mm256_blendv_epi8` -> `vbslq_s32`; `_mm256_sign_epi32(0-l, d)` -> negate-where-`d<0` (the zero case
     cannot occur: threshold A is 0, so `|d| > 0` is false exactly when `d == 0`)
   - `_mm256_srlv/sllv_epi32` -> `vshlq_u32` with negated / positive shift counts
   - `_mm256_movemask_ps` -> narrow to 8 bytes and horizontal-add a bit-weight vector
   - gathers -> `umov` + `vld1q_lane_s32` (no stack round trip)
   - the branch-free word fetch (`pfx` permute of 8 words) -> two `vqtbl2q_u8` with a per-mask byte-index
     table; out-of-range indices give 0, which is what the masked-off lanes need
2. Run-time selection in `dcxv3.h` / `dcxv3_drv.h`: new kinds `DCXV3_SIMD_NEON` and `DCXV3_SIMD_NEON2`
   (lockstep). x86 paths untouched; `dcxv3_cpu_simd()` returns a NEON kind only on aarch64.
3. Local correctness before spending runner time: a small scalar shim for the NEON intrinsics
   (`research/dcxv-neon/shim/`, test-only, never compiled into the library) so the NEON code can run on this
   laptop and be checked byte-for-byte against the scalar decoder.
4. Smoke-test the runner plumbing on one clip (build + T21-T27 + v3_check) before the full job.
5. Gate run (P1), then the full 14-clip job: NEON v3, scalar v3, x264 ultrafast, FFV1, x265, one thread and
   all threads, plus the neutral control build.
6. `RESULTS.md` with prediction vs outcome, per clip, and what is not covered.

## What this will not cover (stated in advance)

- Apple silicon: GitHub's macOS ARM runners are not in this harness; no Apple measurement will exist.
- SVE2: Neoverse-N2 has it (128-bit) and it *does* have real gathers. Out of scope here; if NEON lands short
  of the bar, SVE2 is the named next step, not a guess to bundle in.
- Encoding on ARM is untouched; only the decoder changes.
- 32-bit ARM (armv7/NEON without aarch64) is not targeted or measured.
