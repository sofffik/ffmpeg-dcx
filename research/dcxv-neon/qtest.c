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
    int d, bad = 0, n = 0;
    for (d = -255; d <= 255; d++) {
        int32_t o[8]; Dcxv3V v = dcxv3n_dup(d);
        dcxv3n_store(o, dcxv3x_q11_8(v)); n++; if (o[0] != lev(d, t11, 5)) { bad++; printf("q11 8-bit d=%d got %d want %d\n", d, o[0], lev(d, t11, 5)); }
        dcxv3n_store(o, dcxv3x_q5_8(v));        if (o[0] != lev(d, t5, 2))  { bad++; printf("q5 8-bit d=%d got %d want %d\n", d, o[0], lev(d, t5, 2)); }
    }
    for (d = -1023; d <= 1023; d++) {
        int32_t o[8]; Dcxv3V v = dcxv3n_dup(d);
        dcxv3n_store(o, dcxv3x_q11_10(v)); n++; if (o[0] != lev(d, t11a, 5)) { bad++; printf("q11 10-bit d=%d got %d want %d\n", d, o[0], lev(d, t11a, 5)); }
        dcxv3n_store(o, dcxv3x_q5_10(v));       if (o[0] != lev(d, t5a, 2))  { bad++; printf("q5 10-bit d=%d got %d want %d\n", d, o[0], lev(d, t5a, 2)); }
    }
    printf("QTEST %d differences, %d wrong: %s\n", n, bad, bad ? "FAIL" : "all equal to the threshold form");
    return bad != 0;
}
