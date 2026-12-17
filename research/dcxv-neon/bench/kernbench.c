/*
 * kernbench: time one wavefront step of the dcxv version-3 NEON decoder, and the same work done per sample by the
 * scalar decoder, on synthetic data. It decodes nonsense -- the point is the cost of the step, which is branch-free
 * and so costs the same whatever the data. Built once per ablation (research/dcxv-neon/bench/ablate.py removes one
 * part of the step at a time) to measure where the time goes. NEVER part of the library.
 *   kernbench [steps]   ->  NEON <ns/step> <ns/sample>   and   SCALAR <ns/sample>
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "dcx/dcxv3.h"

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

#define WID   4096
#define NRAW  (64u << 20)
#define NWORD (16u << 20)

static uint8_t *plane, *cmap, *raw, *words, *pt, *zrow;
static int32_t *lut;

static void setup(void)
{
    size_t i;
    plane = (uint8_t *)calloc((size_t)WID * 32, 1);
    zrow  = (uint8_t *)calloc(WID + 64, 1);
    cmap  = (uint8_t *)calloc(DCXV_NCTX + 64, 1);
    pt    = (uint8_t *)calloc((size_t)(WID / DCXV_BS + 2) * DCXV_PSZ + 256, 1);
    raw   = (uint8_t *)calloc(NRAW, 1);
    words = (uint8_t *)calloc(NWORD, 1);
    lut   = (int32_t *)calloc((size_t)DCXV3_NCL * 4096 + 64, sizeof(int32_t));
    if (!plane || !zrow || !cmap || !pt || !raw || !words || !lut) exit(2);
    for (i = 0; i < (size_t)WID * 32; i++) plane[i] = (uint8_t)(i * 37 + (i >> 5) * 11);
    for (i = 0; i < DCXV_NCTX + 64u; i++) cmap[i] = (uint8_t)(i % DCXV3_NCL);
    for (i = 0; i < NRAW; i++) raw[i] = (uint8_t)(i * 97);
    for (i = 0; i < NWORD; i++) words[i] = (uint8_t)(i * 53);
    /* a plausible table: symbol in bits 0-4, start in 5-16, frequency in 17-31 (never 0, so the state stays legal) */
    for (i = 0; i < (size_t)DCXV3_NCL * 4096; i++) {
        uint32_t slot = (uint32_t)(i & 4095), sy = (uint32_t)((i * 7 + (i >> 12)) % 31);
        lut[i] = (int32_t)(sy | (slot & 0xff0) << 5 | (uint32_t)(64 + (i % 97)) << 17);
    }
}

int main(int argc, char **argv)
{
    long steps = argc > 1 ? atol(argv[1]) : 2000000;
    long i;
    double t0, tn = 0, tt = 0, ts = 0, tp = 0;
    uint8_t modes[WID / DCXV_BS + 4], modes_all[(WID / DCXV_BS + 4) * 4];
    memset(modes, 2, sizeof(modes));              /* every block temporal, displaced-patch prediction (the heavy branch) */
    memset(modes_all, 2, sizeof(modes_all));
    setup();
#ifdef DCXV3_NEON
    {
        Dcxv3St s;
        Dcxv3V RP;
        uint8_t *rows[DCXV3_KL];
        int32_t rp[DCXV3_KL], k;
        uint8_t nbx[256][32];
        int m;
        for (m = 0; m < 256; m++) {
            int cnt = 0;
            for (k = 0; k < 8; k++) {
                uint8_t *x = nbx[m] + 4 * k;
                x[0] = (uint8_t)(2 * cnt); x[1] = (uint8_t)(2 * cnt + 1); x[2] = 255; x[3] = 255;
                cnt += m >> k & 1;
            }
        }
        for (k = 0; k < DCXV3_KL; k++) { rows[k] = plane + (size_t)(k + 8) * WID; rp[k] = (k + 1) * DCXV_PS; }
        RP = dcxv3n_load(rp);
        s.O1 = s.O2 = s.R1 = s.R2 = s.R3 = dcxv3n_dup(0);
        for (k = 0; k < DCXV3_KL; k++) rp[k] = 0x30000 + k;
        s.X = dcxv3n_load(rp);
        for (k = 0; k < DCXV3_KL; k++) rp[k] = (int32_t)(k * 8);
        s.P = dcxv3n_load(rp);
        s.off = 16;
        t0 = now();
        for (i = 0; i < steps; i++) {
            int t = 64 + (int)(i & 1023);
            dcxv3x_step_8(0, &s, t, WID - 32, 0, 8, plane, plane + WID, rows, NULL, pt, RP, cmap, lut, words, raw, (const uint8_t (*)[32])nbx);
            if ((uint32_t)dcxv3n_mask(s.X) == 0xdeadu) break;              /* never true: keeps the loop honest */
            if (s.off > (NWORD / 2 - 64)) s.off = 16;
        }
        tn = now() - t0;
        t0 = now();
        for (i = 0; i < steps; i++) {            /* the same step inside a temporal block: patches, a second context */
            int t = 64 + (int)(i & 1023);
            dcxv3x_step_8(0, &s, t, WID - 32, 0, 8, plane, plane + WID, rows, modes + 1, pt, RP, cmap, lut, words, raw, (const uint8_t (*)[32])nbx);
            if ((uint32_t)dcxv3n_mask(s.X) == 0xdeadu) break;
            if (s.off > (NWORD / 2 - 64)) s.off = 16;
        }
        tt = now() - t0;
    }
#endif
    {   /* building the displaced-reference patches of a block row: scalar code, the same for every decoder kind,
         * so it is a floor under both. Reported per decoded sample of the rows it serves. */
        DcxvRef r;
        long rows = 0;
        uint8_t *refp = (uint8_t *)calloc((size_t)WID * 64, 1);
        int8_t *mvx = (int8_t *)calloc(WID / DCXV_BS + 4, 1), *mvy = (int8_t *)calloc(WID / DCXV_BS + 4, 1);
        if (!refp || !mvx || !mvy) exit(2);
        for (i = 0; i < (long)((size_t)WID * 64); i++) refp[i] = (uint8_t)(i * 29);
        for (i = 0; i < WID / DCXV_BS + 4; i++) { mvx[i] = (int8_t)(3 - (i & 7)); mvy[i] = (int8_t)((i & 5) - 2); }
        memset(&r, 0, sizeof(r));
        r.Q = refp; r.qs = WID; r.w = WID - 32; r.h = 48; r.mvx = mvx; r.mvy = mvy;
        r.bw = (WID - 32 + DCXV_BS - 1) / DCXV_BS; r.y0 = 0;
        t0 = now();
        for (i = 0; i < steps / 256; i++) {
            dcxv3_patches_8(&r, modes_all, WID - 32, 0, 32, 16, pt);
            rows++;
        }
        tp = now() - t0;
        /* one block row of r.bw blocks serves bw * 16 * 16 samples */
        tp = rows ? tp / (double)rows / ((double)r.bw * DCXV_BS * DCXV_BS) : 0;
    }
    {   /* the same work per sample, the way the scalar decoder does it */
        uint32_t xs = 0x30001, pos = 0, off = 16;
        volatile int sink = 0;
        t0 = now();
        for (i = 0; i < steps * DCXV3_KL; i++) {
            int x = 2 + (int)(i & 1023), y = 8 + (int)((i >> 10) & 7), pred, ctx, sgn, sy, nb, v;
            uint32_t e, slot, xn;
            dcxv3_pc_8(plane, WID, WID - 32, x, y, 8, 0, pt, &pred, &ctx, &sgn);
            slot = xs & 4095;
            e = (uint32_t)lut[(uint32_t)cmap[ctx] << 12 | slot];
            sy = (int)(e & 31);
            xn = (e >> 17) * (xs >> 12) + slot - ((e >> 5) & 4095);
            if (xn < (1u << 16)) { xn = xn << 16 | dcxv3_rd16(words + 2 * (size_t)off); off++; }
            xs = xn;
            nb = dcxv3_snb[sy];
            v = dcxv3_sbase[sy] + (int)((dcxv3_rd32(raw + (pos >> 3)) >> (pos & 7)) & ((1u << nb) - 1));
            pos += (uint32_t)nb;
            if (!(sy & 1)) v = -v;
            plane[(ptrdiff_t)y * WID + x] = (uint8_t)((pred + v * sgn) & 255);
            sink += v;
            if (pos > NRAW * 8u - 64) pos = 0;
            if (off > NWORD / 2 - 64) off = 16;
        }
        ts = now() - t0;
        (void)sink;
    }
    printf("STEPS %ld\n", steps);
#ifdef DCXV3_NEON
    printf("NEON %.3f spatial_ns_per_sample %.3f temporal_ns_per_sample\n",
           tn * 1e9 / (double)(steps * DCXV3_KL), tt * 1e9 / (double)(steps * DCXV3_KL));
#else
    printf("NEON   not built\n");
#endif
    printf("SCALAR %.3f ns_per_sample\n", ts * 1e9 / (double)(steps * DCXV3_KL));
    printf("PATCHES %.3f ns_per_sample (scalar, shared by every decoder kind)\n", tp * 1e9);
#ifdef DCXV3_NEON
    printf("RATIO %.3f spatial %.3f temporal\n", ts / (tn > 0 ? tn : 1), ts / (tt > 0 ? tt : 1));
#endif
    printf("ABLATION %s\n", DCXV3_ABL_NAME);
    return 0;
}
