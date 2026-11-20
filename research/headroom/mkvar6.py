"""Add JPEG-XL's self-correcting weighted predictor (WP) to the spatial path of the experimental dcxv.

  DX_WP     0 = MED (dcxv), 1 = WP for spatial pixels (keyframes and spatial blocks)
  DX_WPCTX  0 = keep the spatial context; 1 = replace its 5th component (TT - T) by the WP's largest recent
            error, as JPEG-XL's context tree does with "max_error"; 2 = the same at twice the resolution
Four sub-predictions in 1/8 sample units (W + NE - N, and N / W / N corrected by the neighbours' recent true
errors), weighted by 1/(sum of their recent errors); clamped to [min, max] of W, N, NE unless the recent errors
agree in sign. Errors are tracked for EVERY pixel (whatever its block mode), so the decoder can do the same.
Integer arithmetic only. Arg: variant dir (edited in place).
"""
import io
import sys

d = sys.argv[1]
NL = chr(10)


def edit(path, pairs):
    s = io.open(path, encoding='utf-8').read().replace(chr(13) + NL, NL)
    for a, b, n in pairs:
        c = s.count(a)
        if c != n:
            raise SystemExit('%s: anchor count %d (want %d): %r' % (path, c, n, a[:70]))
        s = s.replace(a, b)
    io.open(path, 'w', encoding='utf-8', newline=NL).write(s)


edit(d + '/dcxv_core.h', [
    ('#ifndef DX_SPCTX\n', '''#ifndef DX_WP
#define DX_WP 0
#endif
#ifndef DX_WPCTX
#define DX_WPCTX 0
#endif
#ifndef DX_SPCTX
''', 1),
])

T = d + '/dcxv_template.h'
s = io.open(T, encoding='utf-8').read().replace(chr(13) + NL, NL)
a = s.index('DCX_INLINE void dcxv2_code_plane(')
head, body = s[:a], s[a:]


def rep(x, y, n=1):
    global body
    c = body.count(x)
    if c != n:
        raise SystemExit('anchor count %d (want %d): %r' % (c, n, x[:70]))
    body = body.replace(x, y)


rep('''    DCXV_PIXEL *pt = r ? (DCXV_PIXEL *)malloc((size_t)r->bw * DCXV_PSZ * sizeof(DCXV_PIXEL)) : NULL;
''', '''    DCXV_PIXEL *pt = r ? (DCXV_PIXEL *)malloc((size_t)r->bw * DCXV_PSZ * sizeof(DCXV_PIXEL)) : NULL;
    const int wpw = w + 4;
    int *wpb = DX_WP ? (int *)calloc((size_t)wpw * 10, sizeof(int)) : NULL;   /* 2 rows x (true error + 4 sub-errors) */
''')
rep('''            int L, T, TL, TR, LL, TT, pred, ctx, sgn = 1, e, mode = 0;
            dcxv_nbrs(P, ls, w, x, y, y0, &L, &T, &TL, &TR, &LL, &TT);
''', '''            int L, T, TL, TR, LL, TT, pred, ctx, sgn = 1, e, mode = 0;
            int *teC = NULL, *teP = NULL, *seC[4], *seP[4], wpred = 0, maxerr = 0;
            int64_t wp[4], pr8 = 0;
            dcxv_nbrs(P, ls, w, x, y, y0, &L, &T, &TL, &TR, &LL, &TT);
            if (wpb) {
                static const int64_t WT[4] = { 13, 12, 12, 12 };
                int cp = (y - y0) & 1, pp = cp ^ 1, i, N8 = T << 3, W8 = L << 3, NE8 = TR << 3, NW8 = TL << 3;
                int teW, teN, teNW, teNE;
                int64_t sw = 0, acc = 0;
                teC = wpb + (size_t)(cp * 5) * wpw + 2;
                teP = wpb + (size_t)(pp * 5) * wpw + 2;
                for (i = 0; i < 4; i++) {
                    seC[i] = wpb + (size_t)(cp * 5 + 1 + i) * wpw + 2;
                    seP[i] = wpb + (size_t)(pp * 5 + 1 + i) * wpw + 2;
                }
                if (y == y0) teW = teN = teNW = teNE = 0;
                else { teN = teP[x]; teNW = teP[x - 1]; teNE = teP[x + 1]; }
                teW = teC[x - 1];
                if (y == y0) { teN = teNW = teNE = 0; }
                wp[0] = W8 + NE8 - N8;
                wp[1] = N8 - (((int64_t)(teW + teN + teNE) * 16) >> 5);
                wp[2] = W8 - (((int64_t)(teW + teN + teNW) * 10) >> 5);
                wp[3] = N8 - (((int64_t)(teNW + teN + teNE) * 7) >> 5);
                for (i = 0; i < 4; i++) {
                    int64_t es = (y == y0 ? 0 : (int64_t)seP[i][x] + seP[i][x - 1] + seP[i][x + 1]) + seC[i][x - 1] + seC[i][x - 2];
                    int64_t wt = (WT[i] << 24) / (es + 1);
                    sw += wt;
                    acc += wt * wp[i];
                }
                pr8 = acc >= 0 ? (acc + sw / 2) / sw : -((-acc + sw / 2) / sw);
                if (((teN ^ teW) | (teN ^ teNW)) < 0) {          /* recent errors disagree in sign: clamp */
                    int lo = W8 < N8 ? W8 : N8, hi = W8 < N8 ? N8 : W8;
                    if (NE8 < lo) lo = NE8;
                    if (NE8 > hi) hi = NE8;
                    if (pr8 < lo) pr8 = lo;
                    if (pr8 > hi) pr8 = hi;
                }
                wpred = (int)((pr8 + 4) >> 3);
                wpred = wpred < 0 ? 0 : wpred > DCXV_PMAX ? DCXV_PMAX : wpred;
                maxerr = teW;
                if (abs(teN) > abs(maxerr)) maxerr = teN;
                if (abs(teNW) > abs(maxerr)) maxerr = teNW;
                if (abs(teNE) > abs(maxerr)) maxerr = teNE;
            }
''')
rep('''            } else {
                pred = dcxv_med(L, T, TL);
                ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
            }''', '''            } else {
                pred = wpb ? wpred : dcxv_med(L, T, TL);
                if (wpb && DX_WPCTX)       /* 5th context input = the largest recent WP error (1/8 units -> samples) */
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, T + (DX_WPCTX == 2 ? maxerr / 4 : maxerr / 8));
                else
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
            }''')
rep('''            if (!enc) row[x] = (DCXV_PIXEL)((pred + e * sgn) & DCXV_PMAX);
        }
    free(pt);''', '''            if (!enc) row[x] = (DCXV_PIXEL)((pred + e * sgn) & DCXV_PMAX);
            if (wpb) {                     /* update the WP errors with the now known sample (every mode) */
                int v8 = row[x] << 3, i;
                teC[x] = (int)(pr8 - v8);
                for (i = 0; i < 4; i++) {
                    int64_t ae = wp[i] - v8;
                    seC[i][x] = (int)(((ae < 0 ? -ae : ae) + 3) >> 3);
                }
            }
        }
    free(pt);
    free(wpb);''')
io.open(T, 'w', encoding='utf-8', newline=NL).write(head + body)
print('weighted predictor added')
