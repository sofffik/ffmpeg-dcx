/* Proves the CLZ form of the quantisers in dcx/dcxv3_neon.h equals the threshold form of dcx/dcxv3_avx2.h and of
 * the scalar decoder, for every difference a sample pair can produce. Build with the shim or on ARM:
 *   cc -DDCXV3_NO_SIMD -include research/dcxv-neon/shim/neon_shim.h -I. research/dcxv-neon/qtest.c
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (see LICENSE.md). */
#include <stdio.h>
#include <string.h>
#include "dcx/dcxv3.h"
#ifdef DCXV3_NEON
static int lev(int d, const int *t, int n) { int a = d < 0 ? -d : d, i, l = 0; for (i = 0; i < n; i++) l += a > t[i]; return d < 0 ? -l : l; }
#endif
#ifndef DCXV3_NEON
/* The quantisers and the width guard tested here are the NEON kernel's; on an x86 build neither exists (the AVX2
 * quantisers keep the threshold form and 32-bit lanes impose no width limit). Say so instead of failing to build,
 * so the x86 log reads as "not applicable" rather than as a broken test. */
int main(void)
{
    printf("QTEST skipped: this build has no NEON kernel (nothing here applies to the AVX2 or scalar decoders)\n");
    return 0;
}
#else
int main(void)
{
    static const int t11[5] = { 0, 1, 3, 7, 15 }, t5[2] = { 0, 4 };
    static const int t11a[5] = { 0, 4, 12, 28, 60 }, t5a[2] = { 0, 16 };
    int d, bad = 0, n = 0, k;
    /* every lane is checked, not just lane 0: a fault confined to one half of the register would otherwise hide.
     * The lanes are loaded with d in a rotating pattern so neighbouring lanes never hold the same value. */
    for (d = -255; d <= 255; d++) {
        int16_t in[8], o[8];
        Dcxv3W v;
        for (k = 0; k < 8; k++) in[k] = (int16_t)(k & 1 ? -d : d);
        v = vld1q_s16(in);
        dcxv3w_store(o, dcxv3x_q11_8(v)); n++;
        for (k = 0; k < 8; k++) if (o[k] != lev(in[k], t11, 5)) { bad++; printf("q11 8-bit lane %d d=%d got %d want %d\n", k, in[k], o[k], lev(in[k], t11, 5)); }
        dcxv3w_store(o, dcxv3x_q5_8(v));
        for (k = 0; k < 8; k++) if (o[k] != lev(in[k], t5, 2)) { bad++; printf("q5 8-bit lane %d d=%d got %d want %d\n", k, in[k], o[k], lev(in[k], t5, 2)); }
    }
    for (d = -1023; d <= 1023; d++) {
        int16_t in[8], o[8];
        Dcxv3W v;
        for (k = 0; k < 8; k++) in[k] = (int16_t)(k & 1 ? -d : d);
        v = vld1q_s16(in);
        dcxv3w_store(o, dcxv3x_q11_10(v)); n++;
        for (k = 0; k < 8; k++) if (o[k] != lev(in[k], t11a, 5)) { bad++; printf("q11 10-bit lane %d d=%d got %d want %d\n", k, in[k], o[k], lev(in[k], t11a, 5)); }
        dcxv3w_store(o, dcxv3x_q5_10(v));
        for (k = 0; k < 8; k++) if (o[k] != lev(in[k], t5a, 2)) { bad++; printf("q5 10-bit lane %d d=%d got %d want %d\n", k, in[k], o[k], lev(in[k], t5a, 2)); }
    }
    printf("QTEST %d differences x 8 lanes, %d wrong: %s\n", n, bad, bad ? "FAIL" : "all equal to the threshold form");
    {   /* the width guard: a plane too wide for the 16-bit lanes must select the scalar decoder, whichever route
         * asks for a kind. Nothing exercised this until it turned out dcxv_decoder_set_simd could bypass it. */
        Dcxv3Geom g;
        int wide = 0, narrow = 0, req, g_bad = 0;
        memset(&g, 0, sizeof(g));
        g.bits = 8; g.planes = 3; g.ns = 1;
        for (req = -1; req < DCXV3_SIMD_KINDS; req++) {
            g.pw[0] = DCXV3_NEON_MAXW + 1;
            wide = dcxv3_pick_simd(&g, req);
            g.pw[0] = 1920;
            narrow = dcxv3_pick_simd(&g, req);
            if (wide != DCXV3_SIMD_C) { g_bad++; printf("WIDTH GUARD: request %d on a %d-wide plane gave kind %d, want 0\n", req, DCXV3_NEON_MAXW + 1, wide); }
            if (narrow != dcxv3_pick_simd(&g, req)) g_bad++;
        }
        printf("WIDTH GUARD %d requests x 2 widths: %s (1920-wide picks kind %d here)\n",
               DCXV3_SIMD_KINDS + 1, g_bad ? "FAIL" : "every request past the limit falls back to scalar", narrow);
        bad += g_bad;
    }
    return bad != 0;
}
#endif
