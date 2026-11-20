"""Add a fourth block mode to the experimental dcxv: a blend of the spatial and the temporal prediction.

  DX_M3     0 = off (dcxv), 1 = mode 3 on: prediction = (w * MED + (4 - w) * MC + 2) / 4 with w = DX_W (default 2)
  DX_M3CTX  context set of mode 3: 0 = temporal style (L-qL, T-qT, TR-qTR, 666), 1 = spatial style (DX_SPATIAL_CTX)
Mode tree with DX_M3: bit (mode != 0), then (mode >= 2), then (mode == 3); 16 neighbour contexts.
Arg: variant dir (edited in place).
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
    ('#define DCXV_NCTX (DCXV_NSP + 2 * 666 + 1)',
     '#ifndef DX_M3\n#define DX_M3 0\n#endif\n#ifndef DX_W\n#define DX_W 2\n#endif\n#ifndef DX_M3CTX\n#define DX_M3CTX 0\n#endif\n'
     '#define DCXV_NCTX (2 * DCXV_NSP + 3 * 666 + 1)', 1),
    ('typedef struct DcxvModel { DcxvSt *st; DcxvSt ms[9]; DcxvSt mv[2]; } DcxvModel;',
     'typedef struct DcxvModel { DcxvSt *st; DcxvSt ms[16]; DcxvSt mv[2]; } DcxvModel;', 1),
    ('    for (i = 0; i < 9; i++) dcxv_st_reset(&m->ms[i]);', '    for (i = 0; i < 16; i++) dcxv_st_reset(&m->ms[i]);', 1),
])

T = d + '/dcxv_template.h'
edit(T, [
    # encoder cost of mode 3
    ('                                   int x0, int y0, int x1, int y1, long cost[3])',
     '                                   int x0, int y0, int x1, int y1, long cost[4])', 1),
    ('    long c0 = 0, c1 = 0, c2 = 0; int x, y;', '    long c0 = 0, c1 = 0, c2 = 0, c3 = 0; int x, y;', 1),
    ('            c0 += abs(v - dcxv_med(L, T, TL));\n            c1 += abs(v - q[0]);',
     '            c0 += abs(v - dcxv_med(L, T, TL));\n            c1 += abs(v - q[0]);\n'
     '            c3 += abs(v - ((DX_W * dcxv_med(L, T, TL) + (4 - DX_W) * q[0] + 2) >> 2));', 1),
    ('    cost[0] = c0; cost[1] = c1; cost[2] = c2;', '    cost[0] = c0; cost[1] = c1; cost[2] = c2; cost[3] = c3;', 1),
    ('            long best, c, cost[3], vb;', '            long best, c, cost[4], vb;', 1),
    ('            cost[2] += vb;\n            for (m = 1; m < 3; m++) if (cost[m] < cost[bestm]) bestm = m;',
     '            cost[2] += vb;\n            cost[3] += vb;\n            for (m = 1; m < (DX_M3 ? 4 : 3); m++) if (cost[m] < cost[bestm]) bestm = m;', 1),
    # fallback predictor (no patch)
    ('    if (mode == 1) return q;\n    p = q + dcxv_med',
     '    if (mode == 1) return q;\n    if (mode == 3) return (DX_W * dcxv_med(L, T, TL) + (4 - DX_W) * q + 2) >> 2;\n    p = q + dcxv_med', 1),
    # mode coding
    ('''                    int k = mL * 3 + mU, md = enc ? modes[b] : 0;
                    if (dcxv_bit(c, &m->ms[k], 0, enc ? (md != 0) : 0, enc))
                        md = 1 + dcxv_bit(c, &m->ms[k], 1, enc ? (md == 2) : 0, enc);
                    else
                        md = 0;''',
     '''                    int k = DX_M3 ? mL * 4 + mU : mL * 3 + mU, md = enc ? modes[b] : 0;
                    if (dcxv_bit(c, &m->ms[k], 0, enc ? (md != 0) : 0, enc)) {
                        if (DX_M3) {
                            if (dcxv_bit(c, &m->ms[k], 1, enc ? (md >= 2) : 0, enc))
                                md = 2 + dcxv_bit(c, &m->ms[k], 2, enc ? (md == 3) : 0, enc);
                            else
                                md = 1;
                        } else
                            md = 1 + dcxv_bit(c, &m->ms[k], 1, enc ? (md == 2) : 0, enc);
                    } else
                        md = 0;''', 1),
    # prediction and context, patch path
    ('''                if (mode == 1) pred = q[0];
                else {''',
     '''                if (mode == 1) pred = q[0];
                else if (mode == 3) pred = (DX_W * dcxv_med(L, T, TL) + (4 - DX_W) * q[0] + 2) >> 2;
                else {''', 1),
    ('''                ctx = (DCXV_Q11(L - qL) * 11 + DCXV_Q11(T - qT)) * 11 + DCXV_Q11(TR - q[-DCXV_PS + 1]);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
                ctx += DCXV_NSP + (mode - 1) * 666;''',
     '''                if (mode == 3 && DX_M3CTX == 1) {
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                    if (ctx < 0) { ctx = -ctx; sgn = -1; }
                    ctx += DCXV_NSP + 3 * 666;
                } else {
                    ctx = (DCXV_Q11(L - qL) * 11 + DCXV_Q11(T - qT)) * 11 + DCXV_Q11(TR - q[-DCXV_PS + 1]);
                    if (ctx < 0) { ctx = -ctx; sgn = -1; }
                    ctx += DCXV_NSP + (mode - 1) * 666;
                }''', 1),
    ('''                ctx = (DCXV_Q11(L - dcxv_R(r, x, y, -1, 0)) * 11 + DCXV_Q11(T - dcxv_R(r, x, y, 0, -1))) * 11
                    + DCXV_Q11(TR - dcxv_R(r, x, y, 1, -1));
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
                ctx += DCXV_NSP + (mode - 1) * 666;''',
     '''                if (mode == 3 && DX_M3CTX == 1) {
                    ctx = DX_SPATIAL_CTX(L, T, TL, TR, LL, TT);
                    if (ctx < 0) { ctx = -ctx; sgn = -1; }
                    ctx += DCXV_NSP + 3 * 666;
                } else {
                    ctx = (DCXV_Q11(L - dcxv_R(r, x, y, -1, 0)) * 11 + DCXV_Q11(T - dcxv_R(r, x, y, 0, -1))) * 11
                        + DCXV_Q11(TR - dcxv_R(r, x, y, 1, -1));
                    if (ctx < 0) { ctx = -ctx; sgn = -1; }
                    ctx += DCXV_NSP + (mode - 1) * 666;
                }''', 1),
])
print('mode 3 (spatial/temporal blend) added')
