"""Add spatial-context variants to the experimental template (applies on top of mkvar.py's copy).

  DX_SPCTX 0  dcxv: q11(L-TL), q11(TL-T), q11(T-TR), q5(LL-L), q5(TT-T)            (16,638 contexts)
           1  FFV1 "context 1": q11 q11 q5 q5 q5 with FFV1's own thresholds        (7,563;  10-bit: q9 q9 q5, 5,063)
           2  FFV1 layout with dcxv's thresholds (q11 q11 q5 q5 q5)
Only the SPATIAL path changes (keyframes and spatial blocks). Arg: variant dir (edited in place).
"""
import io
import sys

d = sys.argv[1]
NL = chr(10)
p = d + '/dcxv_template.h'
s = io.open(p, encoding='utf-8').read().replace(chr(13) + NL, NL)
old = '''                pred = dcxv_med(L, T, TL);
                ctx = (DCXV_Q11(L - TL) * 11 + DCXV_Q11(TL - T)) * 11 + DCXV_Q11(T - TR);
                ctx = (ctx * 5 + DCXV_Q5(LL - L)) * 5 + DCXV_Q5(TT - T);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }'''
n = s.count(old)
if n != 2:
    raise SystemExit('expected the spatial context twice (v1 and v2 coder), found %d' % n)
new = '''                pred = dcxv_med(L, T, TL);
                ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }'''
s = s.replace(old, new)
io.open(p, 'w', encoding='utf-8', newline=NL).write(s)

p = d + '/dcxv_core.h'
s = io.open(p, encoding='utf-8').read().replace(chr(13) + NL, NL)
anchor = '/* 8-bit samples: the original coder, names unchanged */'
assert s.count(anchor) == 1
add = '''#ifndef DX_SPCTX
#define DX_SPCTX 0
#endif
static inline int dx_t(int d, int t0, int t1, int t2, int t3, int t4)   /* sign * number of thresholds |d| exceeds */
{
    int a = d < 0 ? -d : d, l = (a > t0) + (a > t1) + (a > t2) + (a > t3) + (a > t4);
    return d < 0 ? -l : l;
}
#define FQ11(d)    dx_t(d, 0, 1, 4, 11, 34)          /* FFV1 quant11 */
#define FQ5(d)     dx_t(d, 0, 3, 1 << 30, 1 << 30, 1 << 30)   /* FFV1 quant5 */
#define FQ9_10(d)  dx_t(d, 4, 12, 26, 55, 1 << 30)   /* FFV1 quant9_10bit */
#define FQ5_10(d)  dx_t(d, 10, 49, 1 << 30, 1 << 30, 1 << 30)  /* FFV1 quant5_10bit */
#if DX_SPCTX == 0
#define DX_SPATIAL_CTX(L, T, TL, TR, LL, TT) \\
    (((DCXV_Q11((L) - (TL)) * 11 + DCXV_Q11((TL) - (T))) * 11 + DCXV_Q11((T) - (TR))) * 25 + DCXV_Q5((LL) - (L)) * 5 + DCXV_Q5((TT) - (T)))
#elif DX_SPCTX == 1
#define DX_SPATIAL_CTX(L, T, TL, TR, LL, TT) (DCXV_PMAX == 255 ? \\
    FQ11((L) - (TL)) + 11 * FQ11((TL) - (T)) + 121 * FQ5((T) - (TR)) + 605 * FQ5((LL) - (L)) + 3025 * FQ5((TT) - (T)) : \\
    FQ9_10((L) - (TL)) + 9 * FQ9_10((TL) - (T)) + 81 * FQ5_10((T) - (TR)) + 405 * FQ5_10((LL) - (L)) + 2025 * FQ5_10((TT) - (T)))
#else
#define DX_SPATIAL_CTX(L, T, TL, TR, LL, TT) \\
    (DCXV_Q11((L) - (TL)) + 11 * DCXV_Q11((TL) - (T)) + 121 * DCXV_Q5((T) - (TR)) + 605 * DCXV_Q5((LL) - (L)) + 3025 * DCXV_Q5((TT) - (T)))
#endif

'''
s = s.replace(anchor, add + anchor)
io.open(p, 'w', encoding='utf-8', newline=NL).write(s)
print('spatial context variants added')
