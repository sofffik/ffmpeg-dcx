/* Proves the CLZ form of the quantisers in dcx/dcxv3_neon.h equals the threshold form of dcx/dcxv3_avx2.h and of
 * the scalar decoder, for every difference a sample pair can produce. Build with the shim or on ARM:
 *   cc -DDCXV3_NO_SIMD -include research/dcxv-neon/shim/neon_shim.h -I. research/dcxv-neon/qtest.c
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (see LICENSE.md). */
#include <stdio.h>
#include "dcx/dcxv3.h"
static int lev(int d, const int *t, int n) { int a = d < 0 ? -d : d, i, l = 0; for (i = 0; i < n; i++) l += a > t[i]; return d < 0 ? -l : l; }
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
    return bad != 0;
}
