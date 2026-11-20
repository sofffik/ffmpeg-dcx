"""Per-block choice between MED and the weighted predictor (WP), decided by the encoder, one flag per block.

Applies on a copy of v6 (which has the WP machinery, DX_WP >= 1). With DX_WPB=1:
  - every spatial block (all blocks of a keyframe, mode-0 blocks of other frames) carries a flag: 0 = MED, 1 = WP
  - the encoder sets the flag by comparing the block's absolute error under MED and under WP; WP predictions for
    the whole slice are computed first by an identical copy of the WP code (WP depends only on pixel values)
  - WP blocks use their own context set (spatial context with the WP's largest recent error as 5th input)
  - flags are coded with an adaptive bit whose context is the flags of the left and upper blocks
Arg: variant dir (edited in place).
"""
import io
import re
import sys

d = sys.argv[1]
NL = chr(10)
T = d + '/dcxv_template.h'
s = io.open(T, encoding='utf-8').read().replace(chr(13) + NL, NL)
a = s.index('DCX_INLINE void dcxv2_code_plane(')
head, body = s[:a], s[a:]

# the two WP code blocks, copied verbatim for the encoder's pre-pass
i0 = body.index('            if (wpb) {\n                static const int64_t WT[5]')
i1 = body.index('            if (r) {\n                int bx = x / DCXV_BS')
pred_block = body[i0:i1]
j0 = body.index('            if (wpb) {                     /* update the WP errors')
j1 = body.index('        }\n    free(pt);')
upd_block = body[j0:j1]

pre = pred_block.replace('wpb', 'wpq') + upd_block.replace('wpb', 'wpq')
prepass = '''    if (DX_WPB && enc && wpb) {          /* encoder: WP prediction of every pixel of the slice, to choose per block */
        int *wpq = (int *)calloc((size_t)wpw * 12, sizeof(int));
        for (y = y0; y < y1; y++)
            for (x = 0; x < w; x++) {
                DCXV_PIXEL *row = P + (ptrdiff_t)y * ls;
                int L, T, TL, TR, LL, TT;
                int *teC = NULL, *teP = NULL, *seC[5], *seP[5], wpred = 0, maxerr = 0;
                int64_t wp[5], pr8 = 0;
                dcxv_nbrs(P, ls, w, x, y, y0, &L, &T, &TL, &TR, &LL, &TT);
''' + pre + '''                {
                    int b = ((y - y0) / DCXV_BS) * nbw + x / DCXV_BS, v = row[x];
                    sad[2 * b] += abs(v - dcxv_med(L, T, TL));
                    sad[2 * b + 1] += abs(v - wpred);
                }
                (void)maxerr; (void)LL; (void)TT;
            }
        for (x = 0; x < nbw * nbh; x++) wfl[x] = sad[2 * x + 1] < sad[2 * x] ? 1 : 0;
        free(wpq);
    }
'''


def rep(x, y, n=1):
    global body
    c = body.count(x)
    if c != n:
        raise SystemExit('anchor count %d (want %d): %r' % (c, n, x[:70]))
    body = body.replace(x, y)


rep('''    int *wpb = DX_WP ? (int *)calloc((size_t)wpw * 12, sizeof(int)) : NULL;   /* 2 rows x (true error + 4 sub-errors) */
''', '''    int *wpb = DX_WP ? (int *)calloc((size_t)wpw * 12, sizeof(int)) : NULL;   /* 2 rows x (true error + 4 sub-errors) */
    const int nbw = (w + DCXV_BS - 1) / DCXV_BS, nbh = (y1 - y0 + DCXV_BS - 1) / DCXV_BS;
    uint8_t *wfl = DX_WPB ? (uint8_t *)calloc((size_t)nbw * nbh, 1) : NULL;   /* per block: 1 = WP */
    long *sad = DX_WPB ? (long *)calloc((size_t)nbw * nbh * 2, sizeof(long)) : NULL;
''' + prepass)
# flag coding: keyframes at every block start; other frames after a mode-0 decision
rep('''            if (r) {
                int bx = x / DCXV_BS, by = (y - y0) / DCXV_BS, b = by * r->bw + bx;''', '''            if (DX_WPB && wfl && x % DCXV_BS == 0 && (y - y0) % DCXV_BS == 0) {
                int bx = x / DCXV_BS, by = (y - y0) / DCXV_BS, b = by * nbw + bx, md0 = 1;
                if (r) {                         /* other frames: the block's mode is coded below; peek at it */
                    md0 = enc ? modes[b] == 0 : -1;
                }
                if (!r) {
                    int k2 = (bx > 0 ? wfl[b - 1] : 0) * 2 + (by > 0 ? wfl[b - nbw] : 0);
                    wfl[b] = (uint8_t)dcxv_bit(c, &m->ms[k2], 5, enc ? wfl[b] : 0, enc);
                }
                (void)md0;
            }
            if (r) {
                int bx = x / DCXV_BS, by = (y - y0) / DCXV_BS, b = by * r->bw + bx;''')
rep('''                    } else {
                        r->mvx[b] = 0; r->mvy[b] = 0;
                    }''', '''                    } else {
                        r->mvx[b] = 0; r->mvy[b] = 0;
                        if (DX_WPB && wfl) {     /* spatial block: MED or WP */
                            int k2 = (bx > 0 && !modes[b - 1] ? wfl[b - 1] : 0) * 2 + (by > 0 && !modes[b - r->bw] ? wfl[b - r->bw] : 0);
                            wfl[b] = (uint8_t)dcxv_bit(c, &m->ms[k2], 5, enc ? wfl[b] : 0, enc);
                        }
                    }''')
rep('''            } else {
                pred = wpb ? wpred : dcxv_med(L, T, TL);
                if (wpb && DX_WPCTX)       /* 5th context input = the largest recent WP error (1/8 units -> samples) */
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, T + (DX_WPCTX == 2 ? maxerr / 4 : maxerr / 8));
                else
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
            }''', '''            } else if (DX_WPB && wfl) {
                int useb = wfl[((y - y0) / DCXV_BS) * nbw + x / DCXV_BS];
                if (useb) {
                    pred = wpred;
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, T + maxerr / 4);
                    if (ctx < 0) { ctx = -ctx; sgn = -1; }
                    ctx += DCXV_NSP + 2 * 666;
                } else {
                    pred = dcxv_med(L, T, TL);
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                    if (ctx < 0) { ctx = -ctx; sgn = -1; }
                }
            } else {
                pred = wpb ? wpred : dcxv_med(L, T, TL);
                if (wpb && DX_WPCTX)       /* 5th context input = the largest recent WP error (1/8 units -> samples) */
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, T + (DX_WPCTX == 2 ? maxerr / 4 : maxerr / 8));
                else
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
            }''')
rep('''    free(pt);
    free(wpb);''', '''    free(pt);
    free(wpb);
    free(wfl);
    free(sad);''')
io.open(T, 'w', encoding='utf-8', newline=NL).write(head + body)

C = d + '/dcxv_core.h'
t = io.open(C, encoding='utf-8').read().replace(chr(13) + NL, NL)
for x, y in (('#define DCXV_NCTX (DCXV_NSP + 2 * 666 + 1)', '#define DCXV_NCTX (2 * DCXV_NSP + 2 * 666 + 1)'),
             ('#ifndef DX_WPCTX\n', '#ifndef DX_WPB\n#define DX_WPB 0\n#endif\n#ifndef DX_WPCTX\n')):
    assert t.count(x) == 1, x
    t = t.replace(x, y)
io.open(C, 'w', encoding='utf-8', newline=NL).write(t)
print('per-block MED/WP choice added')
