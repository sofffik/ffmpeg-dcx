/* Is an SVE2 gather cheaper than the hand-made NEON one? Table lookups are 42 % of the dcxv version-3 NEON step
 * (research/dcxv-neon/RESULTS.md), and every one of them is 8 vector-to-GPR moves plus 8 loads because NEON has no
 * gather. Neoverse-N2 has SVE2 at 128 bits, whose LD1W does 4 lanes in one instruction. This times the two forms on
 * the three tables the decoder actually uses, with the same indices and the same dependency shape as the decoder
 * (each round's indices come from the previous round's values, as the context chain does).
 *   gatherbench [rounds]
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include <arm_neon.h>
#ifdef WITH_SVE
#include <arm_sve.h>
#endif

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

#define NMAP  (16650u + 1333u)                 /* the context map, as in the decoder */
#define NLUT  (16u * 4096u)                    /* the symbol table, 256 KiB */
static uint8_t *cmap;
static int32_t *lut;

#define IDX(i, k) ((uint32_t)vgetq_lane_s32(i, k))
static inline int32x4_t g8_neon(const uint8_t *b, int32x4_t i)
{
    int32x4_t x = vdupq_n_s32((int32_t)b[IDX(i, 0)]);
    x = vsetq_lane_s32((int32_t)b[IDX(i, 1)], x, 1);
    x = vsetq_lane_s32((int32_t)b[IDX(i, 2)], x, 2);
    x = vsetq_lane_s32((int32_t)b[IDX(i, 3)], x, 3);
    return x;
}
static inline int32x4_t g32_neon(const int32_t *b, int32x4_t i)
{
    int32x4_t x = vdupq_n_s32(0);
    x = vld1q_lane_s32(b + IDX(i, 0), x, 0);
    x = vld1q_lane_s32(b + IDX(i, 1), x, 1);
    x = vld1q_lane_s32(b + IDX(i, 2), x, 2);
    x = vld1q_lane_s32(b + IDX(i, 3), x, 3);
    return x;
}

#ifdef WITH_SVE
/* The decoder's step is NEON; only the lookups would be SVE2, so the result has to reach a NEON register. With
 * svget_neonq/svset_neonq (ACLE bridging, GCC 14+/clang 18+) that is free. Without them it is a 16-byte store and
 * load through the stack, which is what this measures -- the question is whether the gather still pays after it. */
#ifdef HAVE_NEONQ_BRIDGE
static inline int32x4_t sve_g32_bridged(const int32_t *b, int32x4_t idx)
{
    svbool_t pg = svptrue_pat_b32(SV_VL4);
    return svget_neonq_s32(svld1_gather_u32index_s32(pg, b, svset_neonq_u32(svundef_u32(), vreinterpretq_u32_s32(idx))));
}
static inline int32x4_t sve_g8_bridged(const uint8_t *b, int32x4_t idx)
{
    svbool_t pg = svptrue_pat_b32(SV_VL4);
    return vreinterpretq_s32_u32(svget_neonq_u32(svld1ub_gather_u32offset_u32(pg, b, svset_neonq_u32(svundef_u32(), vreinterpretq_u32_s32(idx)))));
}
#else
static inline int32x4_t sve_g32_bridged(const int32_t *b, int32x4_t idx)
{
    svbool_t pg = svptrue_pat_b32(SV_VL4);
    int32_t t[4];
    uint32_t ix[4];
    vst1q_u32(ix, vreinterpretq_u32_s32(idx));
    svst1_s32(pg, t, svld1_gather_u32index_s32(pg, b, svld1_u32(pg, ix)));
    return vld1q_s32(t);
}
static inline int32x4_t sve_g8_bridged(const uint8_t *b, int32x4_t idx)
{
    svbool_t pg = svptrue_pat_b32(SV_VL4);
    uint32_t t[4], ix[4];
    vst1q_u32(ix, vreinterpretq_u32_s32(idx));
    svst1_u32(pg, t, svld1ub_gather_u32offset_u32(pg, b, svld1_u32(pg, ix)));
    return vreinterpretq_s32_u32(vld1q_u32(t));
}
#endif
#endif

int main(int argc, char **argv)
{
    long rounds = argc > 1 ? atol(argv[1]) : 20000000, i;
    double t0, tn, tsve = 0, tbr = 0;
    int32x4_t acc;
    uint32_t h = 0;
    size_t k;
    cmap = (uint8_t *)malloc(NMAP + 64);
    lut  = (int32_t *)malloc(((size_t)NLUT + 64) * sizeof(int32_t));
    if (!cmap || !lut) return 2;
    for (k = 0; k < NMAP + 64u; k++) cmap[k] = (uint8_t)(k % 16);
    for (k = 0; k < NLUT + 64u; k++) lut[k] = (int32_t)(k * 2654435761u);
    {
        const int32_t s0[4] = { 11, 2237, 9311, 15013 };
        acc = vld1q_s32(s0);
        t0 = now();
        for (i = 0; i < rounds; i++) {               /* context -> cluster -> symbol table, the decoder's chain */
            int32x4_t c = vandq_s32(acc, vdupq_n_s32((int32_t)NMAP - 1));
            int32x4_t cl = g8_neon(cmap, c);
            int32x4_t e = g32_neon(lut, vandq_s32(vaddq_s32(vshlq_n_s32(cl, 12), acc), vdupq_n_s32((int32_t)NLUT - 1)));
            acc = veorq_s32(vaddq_s32(acc, vdupq_n_s32(7)), e);
        }
        tn = now() - t0;
        h ^= (uint32_t)vgetq_lane_s32(acc, 0);
    }
#ifdef WITH_SVE
    {
        const int32_t s0[4] = { 11, 2237, 9311, 15013 };
        svbool_t pg = svptrue_pat_b32(SV_VL4);
        svint32_t a = svld1_s32(pg, s0);
        t0 = now();
        for (i = 0; i < rounds; i++) {
            svuint32_t c = svand_n_u32_x(pg, svreinterpret_u32_s32(a), NMAP - 1);
            svint32_t cl = svreinterpret_s32_u32(svld1ub_gather_u32offset_u32(pg, cmap, c));
            svuint32_t ix = svand_n_u32_x(pg, svreinterpret_u32_s32(svadd_s32_x(pg, svlsl_n_s32_x(pg, cl, 12), a)), NLUT - 1);
            svint32_t e = svld1_gather_u32index_s32(pg, lut, ix);
            a = sveor_s32_x(pg, svadd_n_s32_x(pg, a, 7), e);
        }
        tsve = now() - t0;
        h ^= (uint32_t)svlasta_s32(svpfalse_b(), a);
    }
#endif
#ifdef WITH_SVE
    {   /* the shippable form: SVE2 gather, result back in a NEON register */
        const int32_t s0[4] = { 11, 2237, 9311, 15013 };
        int32x4_t a = vld1q_s32(s0);
        double t0b = now();
        for (i = 0; i < rounds; i++) {
            int32x4_t c = vandq_s32(a, vdupq_n_s32((int32_t)NMAP - 1));
            int32x4_t cl = sve_g8_bridged(cmap, c);
            int32x4_t e = sve_g32_bridged(lut, vandq_s32(vaddq_s32(vshlq_n_s32(cl, 12), a), vdupq_n_s32((int32_t)NLUT - 1)));
            a = veorq_s32(vaddq_s32(a, vdupq_n_s32(7)), e);
        }
        tbr = now() - t0b;
        h ^= (uint32_t)vgetq_lane_s32(a, 0);
    }
#endif
    printf("ROUNDS %ld  (4 lanes each, two dependent lookups per round)\n", rounds);
    printf("NEON  %.3f ns per round\n", tn * 1e9 / (double)rounds);
#ifdef WITH_SVE
    printf("SVE2  %.3f ns per round  = %.3fx NEON   (pure SVE chain, an upper bound)\n", tsve * 1e9 / (double)rounds, tn / (tsve > 0 ? tsve : 1));
    printf("BRIDGED %.3f ns per round = %.3fx NEON   (SVE2 gather, result back in NEON -- the shippable form, %s)\n",
           tbr * 1e9 / (double)rounds, tn / (tbr > 0 ? tbr : 1),
#ifdef HAVE_NEONQ_BRIDGE
           "register bridge"
#else
           "via the stack"
#endif
           );
#else
    printf("SVE2  not built\n");
#endif
    printf("checksum %08x\n", h);
    return 0;
}
