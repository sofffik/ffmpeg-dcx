/* dcx8 lab: lossless 8-bit planar (yuv420p) coder variants, measured against FFV1. See PREREG.md.
 * usage: lab clip.y4m flags [verify]
 * flags bits: 1 bias correction (JPEG-LS), 2 large context (5 gradients), 4 luma activity context for chroma,
 *             8 U-residual context for V, 16 faster adaptation (shift 4), 32 two-rate probabilities,
 *             64 carry learned state from frame to frame (not independent; for reference only) */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static int G_CAT; static double G_COST[6]; static long long G_NPX[6];
#include <time.h>
#include "../../dcx/dcx_core.h"   /* range coder + DcxBuf */

#define F_BIAS 1
#define F_BIG 2
#define F_LUMA 4
#define F_UV 8
#define F_FAST 16
#define F_TWO 32
#define F_CARRY 64
#define F_PRIOR 128
#define F_TRAIN 256
#define F_COUNT 512
#define F_GAP 1024
#define F_P15 2048
#define PB ((FLAGS & F_P15) ? 15 : 11)
#define PONE (1 << PB)
static int CAP = 40;
static int PRIORN = 4;
static int GOP = 0;
static uint16_t *PRI[3]; static int PRIN[3];

static int FLAGS;
typedef struct { uint16_t p[32]; uint16_t q[32]; } St;     /* p: main prob of 0, q: slow prob (two-rate) */
typedef struct { int B, N, C; } Bias;

static inline int bitc(DcxCoder *c, St *s, int i, int bit, const int enc)
{
    int pb = PB, one = 1 << pb, b, lo = one >> 6 > 1 ? (one >> 11) * 2 : 31;
    uint32_t pr = (FLAGS & F_TWO) ? (uint32_t)((s->p[i] + s->q[i]) >> 1) : s->p[i];
    uint32_t bound = (c->range >> pb) * pr;
    if (enc) {
        b = bit;
        if (!b) c->range = bound; else { c->low += bound; c->range -= bound; }
        while (c->range < (1u << 24)) { c->range <<= 8; dcx_shift_low(c); }
    } else {
        if (c->code < bound) { c->range = bound; b = 0; } else { c->code -= bound; c->range -= bound; b = 1; }
        while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | dcx_next(c); }
    }
    { double q = (double)pr / one; G_COST[G_CAT] += b ? -log2(1.0 - q) : -log2(q); }
    lo = (FLAGS & F_P15) ? 2 : 31;
    if (FLAGS & F_COUNT) {
        int n = s->q[i], t = b ? 0 : one;
        s->p[i] = (uint16_t)((int)s->p[i] + (t - (int)s->p[i]) / (n + 2));
        if (n < CAP) s->q[i] = (uint16_t)(n + 1);
    } else {
        int sh = (FLAGS & F_FAST) ? 4 : 5;
        if (b) { s->p[i] -= s->p[i] >> sh; s->q[i] -= s->q[i] >> 7; }
        else   { s->p[i] += (one - s->p[i]) >> sh; s->q[i] += (one - s->q[i]) >> 7; }
        if (s->q[i] < lo) s->q[i] = lo; if (s->q[i] > one - lo) s->q[i] = one - lo;
    }
    if (s->p[i] < lo) s->p[i] = lo; if (s->p[i] > one - lo) s->p[i] = one - lo;
    return b;
}
/* FFV1-style symbol: zero flag, exponent in unary, mantissa, sign */
static inline int sym(DcxCoder *c, St *s, int v, const int enc)
{
    int a, e, i, neg;
    if (bitc(c, s, 0, enc ? (v == 0) : 0, enc)) return 0;
    a = enc ? (v < 0 ? -v : v) : 0;
    e = 0;
    if (enc) { while ((a >> (e + 1)) != 0) e++; }
    for (i = 0; ; i++) {
        int more = bitc(c, s, 1 + (i < 9 ? i : 9), enc ? (i < e) : 0, enc);
        if (!more) break;
    }
    e = i;
    {
        int r = 1;
        for (i = e - 1; i >= 0; i--) r = (r << 1) | bitc(c, s, 22 + (i < 9 ? i : 9), enc ? ((a >> i) & 1) : 0, enc);
        a = r;
    }
    neg = bitc(c, s, 11 + (e < 10 ? e : 10), enc ? (v < 0) : 0, enc);
    return neg ? -a : a;
}

static inline int q11(int d) { int a = d < 0 ? -d : d, l = a == 0 ? 0 : a == 1 ? 1 : a <= 3 ? 2 : a <= 7 ? 3 : a <= 15 ? 4 : 5; return d < 0 ? -l : l; }
static inline int q5(int d)  { int a = d < 0 ? -d : d, l = a == 0 ? 0 : a <= 4 ? 1 : 2; return d < 0 ? -l : l; }
static inline int med(int a, int b, int c) { int mx = a > b ? a : b, mn = a < b ? a : b; return c >= mx ? mn : c <= mn ? mx : a + b - c; }

typedef struct { St *st; Bias *bi; int nctx; int lw[3][16]; } Model;
static void model_init(Model *m, int nctx)
{
    int i, j;
    m->nctx = nctx;
    m->st = (St *)malloc(sizeof(St) * nctx); m->bi = (Bias *)calloc(nctx, sizeof(Bias)); memset(m->lw, 0, sizeof m->lw);
    for (i = 0; i < nctx; i++) { for (j = 0; j < 32; j++) { m->st[i].p[j] = PONE / 2; m->st[i].q[j] = (FLAGS & F_COUNT) ? 0 : PONE / 2; } m->bi[i].N = 1; }
}
static void model_prior(Model *m, int pl)
{
    int i, j;
    if (!PRI[pl] || PRIN[pl] != m->nctx) return;
    for (i = 0; i < m->nctx; i++) for (j = 0; j < 32; j++) { m->st[i].p[j] = PRI[pl][(size_t)i * 32 + j]; m->st[i].q[j] = (FLAGS & F_COUNT) ? (uint16_t)PRIORN : m->st[i].p[j]; }
}
static void model_free(Model *m) { free(m->st); free(m->bi); }

/* previous-frame prediction (Addendum A) */
#define F_TEMP 4096
static int BS = 16;
static const uint8_t *G_PREV;     /* previous frame's plane, or NULL (first frame of a group) */
static uint8_t *G_MODES;          /* one mode per BS x BS block: 0 spatial, 1 previous, 2 previous + spatial change */
static St G_MS[9];                /* mode-coding states (per plane call) */
static long long G_MODECOUNT[3];
#define F_MV 8192
static int R = 8, LAMBDA = 4, G_H, HP = 0, MU = 256, NF = 9;
#define F_LMS 16384   /* HP: vectors in half pixels */
static int8_t *G_MVX, *G_MVY;     /* one vector per block */
static St G_MVS[2];
static inline int qget(const uint8_t *Q, int w, int h, int x, int y);
static inline int qs2(const uint8_t *Q, int w, int h, int x2, int y2)
{
    int x = x2 >> 1, y = y2 >> 1, fx = x2 & 1, fy = y2 & 1;
    if (!fx && !fy) return qget(Q, w, h, x, y);
    if (fx && !fy) return (qget(Q, w, h, x, y) + qget(Q, w, h, x + 1, y) + 1) >> 1;
    if (!fx && fy) return (qget(Q, w, h, x, y) + qget(Q, w, h, x, y + 1) + 1) >> 1;
    return (qget(Q, w, h, x, y) + qget(Q, w, h, x + 1, y) + qget(Q, w, h, x, y + 1) + qget(Q, w, h, x + 1, y + 1) + 2) >> 2;
}
static inline int qget(const uint8_t *Q, int w, int h, int x, int y) { x = x < 0 ? 0 : x >= w ? w - 1 : x; y = y < 0 ? 0 : y >= h ? h - 1 : y; return Q[(size_t)y * w + x]; }

static inline void nbrs(const uint8_t *P, int w, int x, int y, int *L, int *T, int *TL, int *TR, int *LL, int *TT)
{
    const uint8_t *row = P + (size_t)y * w, *up = y > 0 ? row - w : NULL, *up2 = y > 1 ? row - 2 * w : NULL;
    if (y == 0) { *L = x > 0 ? row[x - 1] : 128; *T = *TL = *TR = *L; }
    else { *T = up[x]; *L = x > 0 ? row[x - 1] : *T; *TL = x > 0 ? up[x - 1] : *T; *TR = x < w - 1 ? up[x + 1] : *T; }
    *LL = x > 1 ? row[x - 2] : *L; *TT = up2 ? up2[x] : *T;
}
static inline int tpred(const uint8_t *P, const uint8_t *Q, int w, int x, int y, int mode, int L, int T, int TL)
{
    int dx = 0, dy = 0, h = G_H, p, q;
    if (G_MVX) { int b = (y / BS) * ((w + BS - 1) / BS) + x / BS; dx = G_MVX[b]; dy = G_MVY[b]; }
#define SAMP(ox, oy) (HP ? qs2(Q, w, h, 2 * (x + (ox)) + dx, 2 * (y + (oy)) + dy) : qget(Q, w, h, x + (ox) + dx, y + (oy) + dy))
    q = SAMP(0, 0);
    (void)P;
    if (mode == 1) return q;
    p = q + med(L - SAMP(-1, 0), T - SAMP(0, -1), TL - SAMP(-1, -1));
    return p < 0 ? 0 : p > 255 ? 255 : p;
}
static inline void tnbrs(const uint8_t *Q, int w, int x, int y, int *qL, int *qT, int *qTR)
{
    int dx = 0, dy = 0, h = G_H;
    if (G_MVX) { int b = (y / BS) * ((w + BS - 1) / BS) + x / BS; dx = G_MVX[b]; dy = G_MVY[b]; }
    *qL = SAMP(-1, 0); *qT = SAMP(0, -1); *qTR = SAMP(1, -1);
}
static inline int tsamp(const uint8_t *Q, int w, int x, int y, int ox, int oy)
{
    int dx = 0, dy = 0, h = G_H;
    if (G_MVX) { int b = (y / BS) * ((w + BS - 1) / BS) + x / BS; dx = G_MVX[b]; dy = G_MVY[b]; }
    return HP ? qs2(Q, w, h, 2 * (x + ox) + dx, 2 * (y + oy) + dy) : qget(Q, w, h, x + ox + dx, y + oy + dy);
}
static inline int med3(int a, int b, int c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)); }
static void mv_pred(int bw, int bx, int by, const uint8_t *modes, int *px, int *py)
{
    int ax = 0, ay = 0, bxv = 0, byv = 0, cx = 0, cy = 0, b;
    if (bx > 0) { b = by * bw + bx - 1; if (modes[b]) { ax = G_MVX[b]; ay = G_MVY[b]; } }
    if (by > 0) { b = (by - 1) * bw + bx; if (modes[b]) { bxv = G_MVX[b]; byv = G_MVY[b]; } }
    if (by > 0 && bx + 1 < bw) { b = (by - 1) * bw + bx + 1; if (modes[b]) { cx = G_MVX[b]; cy = G_MVY[b]; } }
    else if (by > 0 && bx > 0) { b = (by - 1) * bw + bx - 1; if (modes[b]) { cx = G_MVX[b]; cy = G_MVY[b]; } }
    *px = med3(ax, bxv, cx); *py = med3(ay, byv, cy);
}
static void decide_modes(const uint8_t *P, const uint8_t *Q, int w, int h, uint8_t *modes)
{
    int bw = (w + BS - 1) / BS, bh = (h + BS - 1) / BS, bx, by, x, y, m, dx, dy;
    G_H = h;
    for (by = 0; by < bh; by++) for (bx = 0; bx < bw; bx++) {
        long cost[3] = { 0, 0, 0 }, best = -1;
        int b = by * bw + bx, bdx = 0, bdy = 0, px = 0, py = 0, rr = (FLAGS & F_MV) ? R : 0;
        int x0 = bx * BS, y0 = by * BS, x1 = x0 + BS < w ? x0 + BS : w, y1 = y0 + BS < h ? y0 + BS : h;
        if (G_MVX) { modes[b] = 1; mv_pred(bw, bx, by, modes, &px, &py); }
        for (dy = -rr; dy <= rr; dy++) for (dx = -rr; dx <= rr; dx++) {     /* full search, copy cost + vector bits */
            int vx = HP ? 2 * dx : dx, vy = HP ? 2 * dy : dy;
            long sad = (long)LAMBDA * (abs(vx - px) + abs(vy - py));
            for (y = y0; y < y1 && (best < 0 || sad < best); y++) for (x = x0; x < x1; x++)
                sad += abs(P[(size_t)y * w + x] - qget(Q, w, h, x + dx, y + dy));
            if (best < 0 || sad < best) { best = sad; bdx = vx; bdy = vy; }
        }
        if (HP && rr) {                                                       /* half-pixel refinement */
            int cx = bdx, cy = bdy, ex, ey;
            for (ey = -1; ey <= 1; ey++) for (ex = -1; ex <= 1; ex++) {
                int vx = cx + ex, vy = cy + ey; long sad;
                if (!ex && !ey) continue;
                sad = (long)LAMBDA * (abs(vx - px) + abs(vy - py));
                for (y = y0; y < y1 && sad < best; y++) for (x = x0; x < x1; x++)
                    sad += abs(P[(size_t)y * w + x] - qs2(Q, w, h, 2 * x + vx, 2 * y + vy));
                if (sad < best) { best = sad; bdx = vx; bdy = vy; }
            }
        }
        if (G_MVX) { G_MVX[b] = (int8_t)bdx; G_MVY[b] = (int8_t)bdy; }
        for (y = y0; y < y1; y++) for (x = x0; x < x1; x++) {
            int L, T, TL, TR, LL, TT, v = P[(size_t)y * w + x];
            nbrs(P, w, x, y, &L, &T, &TL, &TR, &LL, &TT);
            cost[0] += abs(v - med(L, T, TL));
            cost[1] += abs(v - tpred(P, Q, w, x, y, 1, L, T, TL));
            cost[2] += abs(v - tpred(P, Q, w, x, y, 2, L, T, TL));
        }
        if (G_MVX) { cost[1] += (long)LAMBDA * (abs(bdx - px) + abs(bdy - py)); cost[2] += (long)LAMBDA * (abs(bdx - px) + abs(bdy - py)); }
        m = 0; if (cost[1] < cost[m]) m = 1; if (cost[2] < cost[m]) m = 2;
        modes[b] = (uint8_t)m;
        if (G_MVX && !m) { G_MVX[b] = 0; G_MVY[b] = 0; }
    }
}
static int NSPAT(void) { return (FLAGS & F_BIG) ? 666 * 25 + 13 : 666; }

/* code one plane. Y: plane index 0. aux = luma plane (for chroma), auxe = U residuals (for V) */
static void code_plane(DcxCoder *c, Model *m, uint8_t *P, int w, int h, int pl, const uint8_t *Y, int yw,
                       const int16_t *Ures, int16_t *res, const int enc)
{
    int x, y, bw = (w + BS - 1) / BS, mi;
    if (G_PREV) for (mi = 0; mi < 9; mi++) { int j; for (j = 0; j < 32; j++) { G_MS[mi].p[j] = PONE / 2; G_MS[mi].q[j] = 0; } }
    if (G_PREV && G_MVX) for (mi = 0; mi < 2; mi++) { int j; for (j = 0; j < 32; j++) { G_MVS[mi].p[j] = PONE / 2; G_MVS[mi].q[j] = 0; } }
    G_H = h;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        uint8_t *row = P + (size_t)y * w, *up = y > 0 ? row - w : NULL, *up2 = y > 1 ? row - 2 * w : NULL;
        int L, T, TL, TR, LL, TT, pred, ctx, sgn = 1, ctxb, e, v, mode = 0, lf[16], lk = -1, lbase = 0;
        if (y == 0) { L = x > 0 ? row[x - 1] : 128; T = TL = TR = L; }
        else { T = up[x]; L = x > 0 ? row[x - 1] : T; TL = x > 0 ? up[x - 1] : T; TR = x < w - 1 ? up[x + 1] : T; }
        LL = x > 1 ? row[x - 2] : L; TT = up2 ? up2[x] : T;
        if (G_PREV) {
            int bx = x / BS, by = y / BS;
            if (x % BS == 0 && y % BS == 0) {          /* code this block's mode */
                G_CAT = 4;
                int mL = bx > 0 ? G_MODES[by * bw + bx - 1] : 0, mU = by > 0 ? G_MODES[(by - 1) * bw + bx] : 0, k = mL * 3 + mU, md;
                md = enc ? G_MODES[by * bw + bx] : 0;
                if (bitc(c, &G_MS[k], 0, enc ? (md != 0) : 0, enc)) md = 1 + bitc(c, &G_MS[k], 1, enc ? (md == 2) : 0, enc); else md = 0;
                G_MODES[by * bw + bx] = (uint8_t)md;
                G_MODECOUNT[md]++;
                if (G_MVX) {
                    int b = by * bw + bx, px, py, vx, vy;
                    if (md) {
                        mv_pred(bw, bx, by, G_MODES, &px, &py);
                        vx = sym(c, &G_MVS[0], enc ? G_MVX[b] - px : 0, enc);
                        vy = sym(c, &G_MVS[1], enc ? G_MVY[b] - py : 0, enc);
                        G_MVX[b] = (int8_t)(px + vx); G_MVY[b] = (int8_t)(py + vy);
                    } else { G_MVX[b] = 0; G_MVY[b] = 0; }
                }
            }
            mode = G_MODES[by * bw + bx];
        }
        G_CAT = mode ? 1 + mode : (G_PREV ? 1 : 0); G_NPX[G_CAT]++;
        pred = med(L, T, TL);
        if (mode) {
            int qL, qT, qTL, qTR, qLL, qTT, tc;
            pred = tpred(P, G_PREV, w, x, y, mode, L, T, TL);
            tnbrs(G_PREV, w, x, y, &qL, &qT, &qTR); (void)qTL; (void)qLL; (void)qTT;
            if (FLAGS & F_LMS) {                 /* adaptive blend of spatial + previous-frame evidence */
                const uint8_t *Q = G_PREV; int q0 = tsamp(Q, w, x, y, 0, 0), i; long long acc = 0;
                lf[0] = L - tsamp(Q, w, x, y, -1, 0); lf[1] = T - tsamp(Q, w, x, y, 0, -1);
                lf[2] = TL - tsamp(Q, w, x, y, -1, -1); lf[3] = TR - tsamp(Q, w, x, y, 1, -1);
                lf[4] = med(L, T, TL) - q0; lf[5] = tsamp(Q, w, x, y, 1, 0) - q0; lf[6] = tsamp(Q, w, x, y, 0, 1) - q0;
                lf[7] = tsamp(Q, w, x, y, -1, 0) - q0; lf[8] = tsamp(Q, w, x, y, 0, -1) - q0;
                lk = mode; lbase = q0;
                for (i = 0; i < NF; i++) acc += (long long)m->lw[lk][i] * lf[i];
                acc = acc >= 0 ? (acc + 2048) >> 12 : -((-acc + 2048) >> 12);
                pred = q0 + (int)acc; pred = pred < 0 ? 0 : pred > 255 ? 255 : pred;
            }
            tc = (q11(L - qL) * 11 + q11(T - qT)) * 11 + q11(TR - qTR);   /* how well the previous frame matched nearby */
            if (tc < 0) { tc = -tc; sgn = -1; }
            ctxb = NSPAT() + (mode - 1) * 666 + tc;
            if (ctxb >= m->nctx) ctxb = m->nctx - 1;
            goto coded_ctx;
        }
        if (FLAGS & F_GAP) {                     /* CALIC gradient-adjusted prediction */
            int TTR = (up2 && x < w - 1) ? up2[x + 1] : TR;
            int dh = abs(L - LL) + abs(T - TL) + abs(T - TR);
            int dv = abs(L - TL) + abs(T - TT) + abs(TR - TTR);
            int d = dv - dh;
            if (d > 80) pred = L;
            else if (d < -80) pred = T;
            else {
                int pp = ((L + T) * 2 + (TR - TL)) / 4;
                if (d > 32) pp = (pp + L) / 2; else if (d > 8) pp = (3 * pp + L) / 4;
                else if (d < -32) pp = (pp + T) / 2; else if (d < -8) pp = (3 * pp + T) / 4;
                pred = pp < 0 ? 0 : pp > 255 ? 255 : pp;
            }
        }
        ctx = (q11(L - TL) * 11 + q11(TL - T)) * 11 + q11(T - TR);
        if (FLAGS & F_BIG) ctx = (ctx * 5 + q5(LL - L)) * 5 + q5(TT - T);
        if (ctx < 0) { ctx = -ctx; sgn = -1; }
        ctxb = ctx;
        if ((FLAGS & F_LUMA) && pl > 0) {          /* luma activity at the co-located 2x2 block */
            int yx = 2 * x, yy = 2 * y, a = 0;
            if (yx + 1 < yw) a = abs(Y[(size_t)yy * yw + yx] - Y[(size_t)yy * yw + yx + 1]) + abs(Y[(size_t)yy * yw + yx] - Y[(size_t)(yy + 1) * yw + yx]);
            ctxb = ctxb * 3 + (a < 4 ? 0 : a < 16 ? 1 : 2);
        }
        if ((FLAGS & F_UV) && pl == 2) { int u = Ures[(size_t)y * w + x] * sgn; ctxb = ctxb * 3 + (u < 0 ? 0 : u == 0 ? 1 : 2); }
        if (ctxb >= m->nctx) ctxb = m->nctx - 1;
coded_ctx:
        if (FLAGS & F_BIAS) { pred += sgn * m->bi[ctxb].C; pred = pred < 0 ? 0 : pred > 255 ? 255 : pred; }
        if (enc) { e = (row[x] - pred) & 255; if (e >= 128) e -= 256; e *= sgn; }
        else e = 0;
        e = sym(c, &m->st[ctxb], e, enc);
        if (!enc) row[x] = (uint8_t)((pred + e * sgn) & 255);
        if (lk >= 0) {                           /* NLMS update, integer only (identical in encoder and decoder) */
            int i, err = row[x] - pred; long long nrm = 64;
            for (i = 0; i < NF; i++) nrm += (long long)lf[i] * lf[i];
            for (i = 0; i < NF; i++) {
                long long d = (long long)err * lf[i] * MU;
                int u = (int)(d >= 0 ? d / nrm : -((-d) / nrm));
                int nw = m->lw[lk][i] + u; m->lw[lk][i] = nw > 16384 ? 16384 : nw < -16384 ? -16384 : nw;
            }
            (void)lbase;
        }
        v = e;                                   /* error in context orientation */
        if (FLAGS & F_BIAS) {
            Bias *b = &m->bi[ctxb];
            b->B += v; b->N++;
            if (b->N == 64) { b->B >>= 1; b->N >>= 1; }
            if (b->B <= -b->N) { b->C--; b->B += b->N; if (b->B <= -b->N) b->B = -b->N + 1; }
            else if (b->B > 0) { b->C++; b->B -= b->N; if (b->B > 0) b->B = 0; }
            if (b->C < -64) b->C = -64; if (b->C > 64) b->C = 64;
        }
        if (res) res[(size_t)y * w + x] = (int16_t)(e * sgn);
    }
}

static int nctx_for(int pl)
{
    int n = 666;
    if (FLAGS & F_BIG) n = 666 * 25 + 13;
    if ((FLAGS & F_LUMA) && pl > 0) n *= 3;
    if ((FLAGS & F_UV) && pl == 2) n *= 3;
    if (FLAGS & F_TEMP) n = NSPAT() + 2 * 666;   /* temporal contexts after the spatial ones (no luma/uv with temporal) */
    return n + 1;
}

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); char hdr[256]; int W = 0, H = 0, verify = argc > 3, frames = 0, bad = 0;
    long long total = 0; char *p;
    Model mod[3], dm[3]; int have = 0, dhave = 0;
    FLAGS = atoi(argv[2]);
    if (getenv("CAP")) CAP = atoi(getenv("CAP"));
    if (getenv("GOP")) GOP = atoi(getenv("GOP"));
    if (getenv("R")) R = atoi(getenv("R"));
    if (getenv("LAMBDA")) LAMBDA = atoi(getenv("LAMBDA"));
    if (getenv("HP")) HP = atoi(getenv("HP"));
    if (getenv("MU")) MU = atoi(getenv("MU"));
    if (getenv("NF")) NF = atoi(getenv("NF"));
    if (getenv("PRIORN")) PRIORN = atoi(getenv("PRIORN"));
    if (FLAGS & F_PRIOR) {
        FILE *pf = fopen("prior.bin", "rb"); int pl;
        for (pl = 0; pl < 3; pl++) { if (fread(&PRIN[pl], 4, 1, pf) != 1) return 3; PRI[pl] = malloc((size_t)PRIN[pl] * 64); if (fread(PRI[pl], 64, PRIN[pl], pf) != (size_t)PRIN[pl]) return 3; }
        fclose(pf);
    }
    if (!fgets(hdr, sizeof hdr, f)) return 1;
    p = strstr(hdr, " W"); W = atoi(p + 2); p = strstr(hdr, " H"); H = atoi(p + 2);
    {
        int cw = (W + 1) / 2, ch = (H + 1) / 2; size_t ys = (size_t)W * H, cs = (size_t)cw * ch;
        uint8_t *fr = malloc(ys + 2 * cs), *dec = malloc(ys + 2 * cs); int16_t *ures = malloc(cs * 2);
        uint8_t *prevf = malloc(ys + 2 * cs), *prevd = malloc(ys + 2 * cs), *emodes[3], *dmodes[3];
        int8_t *emvx[3], *emvy[3], *dmvx[3], *dmvy[3];
        { int i; size_t nb = (size_t)(W / BS + 2) * (H / BS + 2);
          for (i = 0; i < 3; i++) { emodes[i] = calloc(nb, 1); dmodes[i] = calloc(nb, 1); emvx[i] = calloc(nb, 1); emvy[i] = calloc(nb, 1); dmvx[i] = calloc(nb, 1); dmvy[i] = calloc(nb, 1); } }
        while (fgets(hdr, sizeof hdr, f) && !strncmp(hdr, "FRAME", 5)) {
            DcxBuf out; DcxCoder c; int pl;
            if (fread(fr, 1, ys + 2 * cs, f) != ys + 2 * cs) break;
            if (!have || !(FLAGS & F_CARRY) || (GOP > 0 && frames % GOP == 0)) {
                if (have) for (pl = 0; pl < 3; pl++) model_free(&mod[pl]);
                for (pl = 0; pl < 3; pl++) { model_init(&mod[pl], nctx_for(pl)); if (FLAGS & F_PRIOR) model_prior(&mod[pl], pl); }
                have = 1;
            }
            memset(&out, 0, sizeof out); dcx_enc_init(&c, &out);
            {
                int usep = (FLAGS & F_TEMP) && (FLAGS & F_CARRY) && frames > 0 && !(GOP > 0 && frames % GOP == 0);
                uint8_t *pp = usep ? prevf : NULL;
                size_t off[3] = { 0, ys, ys + cs }; int pw[3] = { W, cw, cw }, ph[3] = { H, ch, ch };
                for (pl = 0; pl < 3; pl++) {
                    G_PREV = pp ? pp + off[pl] : NULL;
                    G_MVX = (FLAGS & F_MV) ? emvx[pl] : NULL; G_MVY = (FLAGS & F_MV) ? emvy[pl] : NULL;
                    if (G_PREV) decide_modes(fr + off[pl], G_PREV, pw[pl], ph[pl], emodes[pl]);
                    G_MODES = emodes[pl];
                    code_plane(&c, &mod[pl], fr + off[pl], pw[pl], ph[pl], pl, fr, W, pl == 2 ? ures : NULL, pl == 1 ? ures : NULL, 1);
                }
                G_PREV = NULL;
            }
            dcx_enc_flush(&c);
            total += (long long)out.n;
            if (verify) {
                DcxCoder d;
                if (!dhave || !(FLAGS & F_CARRY) || (GOP > 0 && frames % GOP == 0)) {
                    if (dhave) for (pl = 0; pl < 3; pl++) model_free(&dm[pl]);
                    for (pl = 0; pl < 3; pl++) { model_init(&dm[pl], nctx_for(pl)); if (FLAGS & F_PRIOR) model_prior(&dm[pl], pl); }
                    dhave = 1;
                }
                memset(dec, 0, ys + 2 * cs); dcx_dec_init(&d, out.d, out.n);
                {
                    int usep = (FLAGS & F_TEMP) && (FLAGS & F_CARRY) && frames > 0 && !(GOP > 0 && frames % GOP == 0);
                    size_t off[3] = { 0, ys, ys + cs }; int pw[3] = { W, cw, cw }, ph[3] = { H, ch, ch };
                    for (pl = 0; pl < 3; pl++) {
                        G_PREV = usep ? prevd + off[pl] : NULL;
                        G_MVX = (FLAGS & F_MV) ? dmvx[pl] : NULL; G_MVY = (FLAGS & F_MV) ? dmvy[pl] : NULL;
                        G_MODES = dmodes[pl];
                        code_plane(&d, &dm[pl], dec + off[pl], pw[pl], ph[pl], pl, dec, W, pl == 2 ? ures : NULL, pl == 1 ? ures : NULL, 0);
                    }
                    G_PREV = NULL;
                }
                if (memcmp(dec, fr, ys + 2 * cs)) bad++;
                memcpy(prevd, dec, ys + 2 * cs);
            }
            memcpy(prevf, fr, ys + 2 * cs);
            free(out.d); frames++;
        }
        if (FLAGS & F_TRAIN) {
            FILE *pf = fopen("prior.bin", "wb"); int pl, i;
            for (pl = 0; pl < 3; pl++) { fwrite(&mod[pl].nctx, 4, 1, pf); for (i = 0; i < mod[pl].nctx; i++) fwrite(mod[pl].st[i].p, 2, 32, pf); }
            fclose(pf); printf("wrote prior.bin\n");
        }
        { const char *nm[5] = { "keyframe pixels", "spatial pixels in P-frames", "copy-from-previous pixels", "previous+change pixels", "modes+vectors" }; int k; double tot = 0;
          for (k = 0; k < 5; k++) tot += G_COST[k];
          for (k = 0; k < 5; k++) printf("  %-28s %6.1f%% of bits, %10lld px, %.3f bits/px\n", nm[k], 100 * G_COST[k] / tot, G_NPX[k], G_NPX[k] ? G_COST[k] / G_NPX[k] : 0); }
        printf("flags %d frames %d bytes %lld%s\n", FLAGS, frames, total, verify ? (bad ? " VERIFY FAIL" : " verify bit-exact") : "");
    }
    return 0;
}
