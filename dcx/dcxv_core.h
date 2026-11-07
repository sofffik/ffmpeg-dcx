/*
 * dcxv: lossless 8-bit planar video coder (colour), part of dcx.
 * Per frame and per slice: MED prediction or previous-frame prediction chosen per 16x16 block, FFV1-style
 * 5-gradient contexts with sign folding, FFV1-style symbols, count-based adaptive binary range coding.
 * Learned state and the previous frame carry over inside a group of frames (keyframe every g frames).
 * Header-only, no dependencies beyond libc and dcx_core.h (range coder).
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */
#ifndef DCXV_CORE_H
#define DCXV_CORE_H

#include <stddef.h>
#include "dcx_core.h"

#define DCXV_BS   16
#define DCXV_NSP  (666 * 25 + 13)
#define DCXV_NCTX (DCXV_NSP + 2 * 666 + 1)
#define DCXV_CAP  120

typedef struct DcxvSt { uint16_t p[32], n[32]; } DcxvSt;
typedef struct DcxvModel { DcxvSt *st; DcxvSt ms[9]; DcxvSt mv[2]; } DcxvModel;

static inline void dcxv_st_reset(DcxvSt *s)
{
    int j;
    for (j = 0; j < 32; j++) { s->p[j] = 1024; s->n[j] = 0; }
}
static inline int dcxv_model_alloc(DcxvModel *m)
{
    m->st = (DcxvSt *)malloc(sizeof(DcxvSt) * DCXV_NCTX);
    return m->st ? 0 : -1;
}
static inline void dcxv_model_reset(DcxvModel *m)
{
    int i;
    for (i = 0; i < DCXV_NCTX; i++) dcxv_st_reset(&m->st[i]);
    for (i = 0; i < 9; i++) dcxv_st_reset(&m->ms[i]);
    for (i = 0; i < 2; i++) dcxv_st_reset(&m->mv[i]);
}
static inline void dcxv_model_free(DcxvModel *m) { free(m->st); m->st = NULL; }

/* adaptive bit: probability of 0 in 11 bits, rate 1/(n+2) with n capped */
DCX_INLINE int dcxv_bit(DcxCoder *c, DcxvSt *s, int i, int bit, const int enc)
{
    uint32_t bound = (c->range >> 11) * s->p[i];
    int b, n, d, p;
    if (enc) {
        b = bit;
        if (!b) c->range = bound; else { c->low += bound; c->range -= bound; }
        while (c->range < (1u << 24)) { c->range <<= 8; dcx_shift_low(c); }
    } else {
        if (c->code < bound) { c->range = bound; b = 0; } else { c->code -= bound; c->range -= bound; b = 1; }
        while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | dcx_next(c); }
    }
    n = s->n[i];
    p = s->p[i];
    d = (b ? 0 : 2048) - p;
    p += d / (n + 2);
    if (p < 31) p = 31;
    if (p > 2017) p = 2017;
    s->p[i] = (uint16_t)p;
    if (n < DCXV_CAP) s->n[i] = (uint16_t)(n + 1);
    return b;
}
/* FFV1-style symbol: zero flag, exponent in unary, mantissa bits, sign */
DCX_INLINE int dcxv_sym(DcxCoder *c, DcxvSt *s, int v, const int enc)
{
    int a, e, i, r, neg;
    if (dcxv_bit(c, s, 0, enc ? (v == 0) : 0, enc)) return 0;
    a = enc ? (v < 0 ? -v : v) : 0;
    e = 0;
    if (enc) while ((a >> (e + 1)) != 0) e++;
    for (i = 0; ; i++)
        if (!dcxv_bit(c, s, 1 + (i < 9 ? i : 9), enc ? (i < e) : 0, enc)) break;
    e = i;
    r = 1;
    for (i = e - 1; i >= 0; i--) r = (r << 1) | dcxv_bit(c, s, 22 + (i < 9 ? i : 9), enc ? ((a >> i) & 1) : 0, enc);
    neg = dcxv_bit(c, s, 11 + (e < 10 ? e : 10), enc ? (v < 0) : 0, enc);
    return neg ? -r : r;
}

static inline int dcxv_q11(int d) { int a = d < 0 ? -d : d, l = a == 0 ? 0 : a == 1 ? 1 : a <= 3 ? 2 : a <= 7 ? 3 : a <= 15 ? 4 : 5; return d < 0 ? -l : l; }
static inline int dcxv_q5(int d)  { int a = d < 0 ? -d : d, l = a == 0 ? 0 : a <= 4 ? 1 : 2; return d < 0 ? -l : l; }
static inline int dcxv_med(int a, int b, int c) { int mx = a > b ? a : b, mn = a < b ? a : b; return c >= mx ? mn : c <= mn ? mx : a + b - c; }

/* neighbours of (x, y) inside a slice whose first row is y0 (rows above y0 are not used) */
static inline void dcxv_nbrs(const uint8_t *P, ptrdiff_t ls, int w, int x, int y, int y0,
                             int *L, int *T, int *TL, int *TR, int *LL, int *TT)
{
    const uint8_t *row = P + (ptrdiff_t)y * ls, *up = row - ls, *up2 = row - 2 * ls;
    if (y == y0) { *L = x > 0 ? row[x - 1] : 128; *T = *TL = *TR = *L; }
    else { *T = up[x]; *L = x > 0 ? row[x - 1] : *T; *TL = x > 0 ? up[x - 1] : *T; *TR = x < w - 1 ? up[x + 1] : *T; }
    *LL = x > 1 ? row[x - 2] : *L;
    *TT = y > y0 + 1 ? up2[x] : *T;
}
static inline int dcxv_tpred(const uint8_t *Q, ptrdiff_t qs, int w, int x, int y, int y0, int mode, int L, int T, int TL)
{
    int qL, qT, qTL, qTR, qLL, qTT, p, q = Q[(ptrdiff_t)y * qs + x];
    if (mode == 1) return q;
    dcxv_nbrs(Q, qs, w, x, y, y0, &qL, &qT, &qTL, &qTR, &qLL, &qTT);
    p = q + dcxv_med(L - qL, T - qT, TL - qTL);
    return p < 0 ? 0 : p > 255 ? 255 : p;
}
/* encoder: pick a mode per block by sum of absolute errors */
static inline void dcxv_decide(const uint8_t *P, ptrdiff_t ls, const uint8_t *Q, ptrdiff_t qs, int w, int y0, int y1, uint8_t *modes)
{
    int bw = (w + DCXV_BS - 1) / DCXV_BS, bh = (y1 - y0 + DCXV_BS - 1) / DCXV_BS, bx, by, x, y, m;
    for (by = 0; by < bh; by++)
        for (bx = 0; bx < bw; bx++) {
            long cost[3] = { 0, 0, 0 };
            for (y = y0 + by * DCXV_BS; y < y1 && y < y0 + (by + 1) * DCXV_BS; y++)
                for (x = bx * DCXV_BS; x < w && x < (bx + 1) * DCXV_BS; x++) {
                    int L, T, TL, TR, LL, TT, v = P[(ptrdiff_t)y * ls + x];
                    dcxv_nbrs(P, ls, w, x, y, y0, &L, &T, &TL, &TR, &LL, &TT);
                    cost[0] += abs(v - dcxv_med(L, T, TL));
                    cost[1] += abs(v - dcxv_tpred(Q, qs, w, x, y, y0, 1, L, T, TL));
                    cost[2] += abs(v - dcxv_tpred(Q, qs, w, x, y, y0, 2, L, T, TL));
                }
            m = 0;
            if (cost[1] < cost[m]) m = 1;
            if (cost[2] < cost[m]) m = 2;
            modes[by * bw + bx] = (uint8_t)m;
        }
}

/* code rows y0..y1-1 of one plane. Q = previous frame's plane (NULL on keyframes). modes: one per block. */
DCX_INLINE void dcxv_code_plane(DcxCoder *c, DcxvModel *m, uint8_t *P, ptrdiff_t ls, int w, int y0, int y1,
                                const uint8_t *Q, ptrdiff_t qs, uint8_t *modes, const int enc)
{
    int x, y, bw = (w + DCXV_BS - 1) / DCXV_BS;
    for (y = y0; y < y1; y++)
        for (x = 0; x < w; x++) {
            uint8_t *row = P + (ptrdiff_t)y * ls;
            int L, T, TL, TR, LL, TT, pred, ctx, sgn = 1, e, mode = 0;
            dcxv_nbrs(P, ls, w, x, y, y0, &L, &T, &TL, &TR, &LL, &TT);
            if (Q) {
                int bx = x / DCXV_BS, by = (y - y0) / DCXV_BS;
                if (x % DCXV_BS == 0 && (y - y0) % DCXV_BS == 0) {
                    int mL = bx > 0 ? modes[by * bw + bx - 1] : 0, mU = by > 0 ? modes[(by - 1) * bw + bx] : 0;
                    int k = mL * 3 + mU, md = enc ? modes[by * bw + bx] : 0;
                    if (dcxv_bit(c, &m->ms[k], 0, enc ? (md != 0) : 0, enc))
                        md = 1 + dcxv_bit(c, &m->ms[k], 1, enc ? (md == 2) : 0, enc);
                    else
                        md = 0;
                    modes[by * bw + bx] = (uint8_t)md;
                }
                mode = modes[by * bw + bx];
            }
            if (mode) {
                int qL, qT, qTL, qTR, qLL, qTT;
                pred = dcxv_tpred(Q, qs, w, x, y, y0, mode, L, T, TL);
                dcxv_nbrs(Q, qs, w, x, y, y0, &qL, &qT, &qTL, &qTR, &qLL, &qTT);
                ctx = (dcxv_q11(L - qL) * 11 + dcxv_q11(T - qT)) * 11 + dcxv_q11(TR - qTR);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
                ctx += DCXV_NSP + (mode - 1) * 666;
            } else {
                pred = dcxv_med(L, T, TL);
                ctx = (dcxv_q11(L - TL) * 11 + dcxv_q11(TL - T)) * 11 + dcxv_q11(T - TR);
                ctx = (ctx * 5 + dcxv_q5(LL - L)) * 5 + dcxv_q5(TT - T);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
            }
            if (enc) { e = (row[x] - pred) & 255; if (e >= 128) e -= 256; e *= sgn; }
            else e = 0;
            e = dcxv_sym(c, &m->st[ctx], e, enc);
            if (!enc) row[x] = (uint8_t)((pred + e * sgn) & 255);
        }
}

/* ======================= version 2: motion vectors in half pixels ======================= */
#define DCXV_R      8     /* search range in whole pixels */
#define DCXV_LAMBDA 16    /* weight of vector bits in the encoder's decision */

typedef struct DcxvRef {           /* previous frame plane + this slice's block vectors */
    const uint8_t *Q; ptrdiff_t qs; int w, h;   /* whole reference plane */
    int8_t *mvx, *mvy; int bw, y0;
} DcxvRef;

static inline int dcxv_px(const DcxvRef *r, int x, int y)
{
    x = x < 0 ? 0 : x >= r->w ? r->w - 1 : x;
    y = y < 0 ? 0 : y >= r->h ? r->h - 1 : y;
    return r->Q[(ptrdiff_t)y * r->qs + x];
}
static inline int dcxv_hs(const DcxvRef *r, int x2, int y2)   /* sample at half-pixel coordinates */
{
    int x = x2 >> 1, y = y2 >> 1, fx = x2 & 1, fy = y2 & 1;
    if (!fx && !fy) return dcxv_px(r, x, y);
    if (fx && !fy) return (dcxv_px(r, x, y) + dcxv_px(r, x + 1, y) + 1) >> 1;
    if (!fx && fy) return (dcxv_px(r, x, y) + dcxv_px(r, x, y + 1) + 1) >> 1;
    return (dcxv_px(r, x, y) + dcxv_px(r, x + 1, y) + dcxv_px(r, x, y + 1) + dcxv_px(r, x + 1, y + 1) + 2) >> 2;
}
static inline int dcxv_blk(const DcxvRef *r, int x, int y) { return ((y - r->y0) / DCXV_BS) * r->bw + x / DCXV_BS; }
/* displaced reference sample at offset (ox, oy) from pixel (x, y), using the pixel's block vector */
static inline int dcxv_R(const DcxvRef *r, int x, int y, int ox, int oy)
{
    int b = dcxv_blk(r, x, y);
    return dcxv_hs(r, 2 * (x + ox) + r->mvx[b], 2 * (y + oy) + r->mvy[b]);
}
static inline int dcxv2_tpred(const DcxvRef *r, int mode, int x, int y, int L, int T, int TL)
{
    int q = dcxv_R(r, x, y, 0, 0), p;
    if (mode == 1) return q;
    p = q + dcxv_med(L - dcxv_R(r, x, y, -1, 0), T - dcxv_R(r, x, y, 0, -1), TL - dcxv_R(r, x, y, -1, -1));
    return p < 0 ? 0 : p > 255 ? 255 : p;
}
static inline int dcxv_med3(int a, int b, int c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)); }
/* vector prediction from the left, upper and upper-right (or upper-left) blocks of the same slice */
static inline void dcxv_mvpred(const DcxvRef *r, const uint8_t *modes, int bx, int by, int *px, int *py)
{
    int v[3][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 } }, nb[3], k, bw = r->bw;
    nb[0] = bx > 0 ? by * bw + bx - 1 : -1;
    nb[1] = by > 0 ? (by - 1) * bw + bx : -1;
    nb[2] = by > 0 ? (bx + 1 < bw ? (by - 1) * bw + bx + 1 : (bx > 0 ? (by - 1) * bw + bx - 1 : -1)) : -1;
    for (k = 0; k < 3; k++)
        if (nb[k] >= 0 && modes[nb[k]]) { v[k][0] = r->mvx[nb[k]]; v[k][1] = r->mvy[nb[k]]; }
    *px = dcxv_med3(v[0][0], v[1][0], v[2][0]);
    *py = dcxv_med3(v[0][1], v[1][1], v[2][1]);
}

/* encoder: copy cost of one block for a vector (half-pixel units), with early exit above `limit` */
static inline long dcxv_sad(const uint8_t *P, ptrdiff_t ls, const DcxvRef *r, int x0, int y0, int x1, int y1, int vx, int vy, long limit)
{
    long s = 0; int x, y;
    for (y = y0; y < y1 && s < limit; y++)
        for (x = x0; x < x1; x++)
            s += abs(P[(ptrdiff_t)y * ls + x] - dcxv_hs(r, 2 * x + vx, 2 * y + vy));
    return s;
}
static inline long dcxv_mode_cost(const uint8_t *P, ptrdiff_t ls, int w, const DcxvRef *r, int mode, int x0, int y0, int x1, int y1)
{
    long c = 0; int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            int L, T, TL, TR, LL, TT, v = P[(ptrdiff_t)y * ls + x];
            dcxv_nbrs(P, ls, w, x, y, r->y0, &L, &T, &TL, &TR, &LL, &TT);
            c += abs(v - (mode ? dcxv2_tpred(r, mode, x, y, L, T, TL) : dcxv_med(L, T, TL)));
        }
    return c;
}
/* encoder: modes and vectors for every block of the slice rows y0..y1-1. full = exhaustive search, else fast search */
static inline void dcxv2_decide(const uint8_t *P, ptrdiff_t ls, int w, int y1, DcxvRef *r, uint8_t *modes, int full)
{
    int y0 = r->y0, bh = (y1 - y0 + DCXV_BS - 1) / DCXV_BS, bx, by;
    for (by = 0; by < bh; by++)
        for (bx = 0; bx < r->bw; bx++) {
            int b = by * r->bw + bx, x0 = bx * DCXV_BS, yy0 = y0 + by * DCXV_BS;
            int x1 = x0 + DCXV_BS < w ? x0 + DCXV_BS : w, yy1 = yy0 + DCXV_BS < y1 ? yy0 + DCXV_BS : y1;
            int px, py, bvx = 0, bvy = 0, i, m, bestm = 0;
            long best, c, cost[3], vb;
            dcxv_mvpred(r, modes, bx, by, &px, &py);
#define TRY(VX, VY) do { int vx_ = (VX), vy_ = (VY);                                                   \
                         if (vx_ < -2 * DCXV_R || vx_ > 2 * DCXV_R || vy_ < -2 * DCXV_R || vy_ > 2 * DCXV_R) break; \
                         c = (long)DCXV_LAMBDA * (abs(vx_ - px) + abs(vy_ - py));                       \
                         c += dcxv_sad(P, ls, r, x0, yy0, x1, yy1, vx_, vy_, best - c);                 \
                         if (c < best) { best = c; bvx = vx_; bvy = vy_; } } while (0)
            best = 0x7FFFFFFF;
            if (full) {
                int dx, dy;
                for (dy = -DCXV_R; dy <= DCXV_R; dy++)
                    for (dx = -DCXV_R; dx <= DCXV_R; dx++)
                        TRY(2 * dx, 2 * dy);
            } else {                                     /* candidates, then a small diamond walk in whole pixels */
                int cx, cy, moved, step;
                TRY(0, 0);
                TRY(px & ~1, py & ~1);
                if (bx > 0 && modes[b - 1]) TRY(r->mvx[b - 1] & ~1, r->mvy[b - 1] & ~1);
                if (by > 0 && modes[b - r->bw]) TRY(r->mvx[b - r->bw] & ~1, r->mvy[b - r->bw] & ~1);
                for (step = 0; step < 16; step++) {
                    cx = bvx; cy = bvy; moved = 0;
                    TRY(cx + 2, cy); TRY(cx - 2, cy); TRY(cx, cy + 2); TRY(cx, cy - 2);
                    if (bvx != cx || bvy != cy) moved = 1;
                    if (!moved) break;
                }
            }
            {                                            /* half-pixel refinement around the best whole-pixel vector */
                int cx = bvx, cy = bvy, ex, ey;
                for (ey = -1; ey <= 1; ey++)
                    for (ex = -1; ex <= 1; ex++)
                        if (ex || ey) TRY(cx + ex, cy + ey);
            }
#undef TRY
            r->mvx[b] = (int8_t)bvx; r->mvy[b] = (int8_t)bvy;
            vb = (long)DCXV_LAMBDA * (abs(bvx - px) + abs(bvy - py));
            cost[0] = dcxv_mode_cost(P, ls, w, r, 0, x0, yy0, x1, yy1);
            cost[1] = dcxv_mode_cost(P, ls, w, r, 1, x0, yy0, x1, yy1) + vb;
            cost[2] = dcxv_mode_cost(P, ls, w, r, 2, x0, yy0, x1, yy1) + vb;
            for (m = 1; m < 3; m++) if (cost[m] < cost[bestm]) bestm = m;
            modes[b] = (uint8_t)bestm;
            if (!bestm) { r->mvx[b] = 0; r->mvy[b] = 0; }
            (void)i;
        }
}

/* version 2 plane coding: like version 1, plus a vector per temporal block, references sampled at half pixels */
DCX_INLINE void dcxv2_code_plane(DcxCoder *c, DcxvModel *m, uint8_t *P, ptrdiff_t ls, int w, int y0, int y1,
                                 DcxvRef *r, uint8_t *modes, const int enc)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = 0; x < w; x++) {
            uint8_t *row = P + (ptrdiff_t)y * ls;
            int L, T, TL, TR, LL, TT, pred, ctx, sgn = 1, e, mode = 0;
            dcxv_nbrs(P, ls, w, x, y, y0, &L, &T, &TL, &TR, &LL, &TT);
            if (r) {
                int bx = x / DCXV_BS, by = (y - y0) / DCXV_BS, b = by * r->bw + bx;
                if (x % DCXV_BS == 0 && (y - y0) % DCXV_BS == 0) {
                    int mL = bx > 0 ? modes[b - 1] : 0, mU = by > 0 ? modes[b - r->bw] : 0;
                    int k = mL * 3 + mU, md = enc ? modes[b] : 0;
                    if (dcxv_bit(c, &m->ms[k], 0, enc ? (md != 0) : 0, enc))
                        md = 1 + dcxv_bit(c, &m->ms[k], 1, enc ? (md == 2) : 0, enc);
                    else
                        md = 0;
                    modes[b] = (uint8_t)md;
                    if (md) {
                        int px, py;
                        dcxv_mvpred(r, modes, bx, by, &px, &py);
                        r->mvx[b] = (int8_t)(px + dcxv_sym(c, &m->mv[0], enc ? r->mvx[b] - px : 0, enc));
                        r->mvy[b] = (int8_t)(py + dcxv_sym(c, &m->mv[1], enc ? r->mvy[b] - py : 0, enc));
                    } else {
                        r->mvx[b] = 0; r->mvy[b] = 0;
                    }
                }
                mode = modes[b];
            }
            if (mode) {
                pred = dcxv2_tpred(r, mode, x, y, L, T, TL);
                ctx = (dcxv_q11(L - dcxv_R(r, x, y, -1, 0)) * 11 + dcxv_q11(T - dcxv_R(r, x, y, 0, -1))) * 11
                    + dcxv_q11(TR - dcxv_R(r, x, y, 1, -1));
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
                ctx += DCXV_NSP + (mode - 1) * 666;
            } else {
                pred = dcxv_med(L, T, TL);
                ctx = (dcxv_q11(L - TL) * 11 + dcxv_q11(TL - T)) * 11 + dcxv_q11(T - TR);
                ctx = (ctx * 5 + dcxv_q5(LL - L)) * 5 + dcxv_q5(TT - T);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
            }
            if (enc) { e = (row[x] - pred) & 255; if (e >= 128) e -= 256; e *= sgn; }
            else e = 0;
            e = dcxv_sym(c, &m->st[ctx], e, enc);
            if (!enc) row[x] = (uint8_t)((pred + e * sgn) & 255);
        }
}

#endif /* DCXV_CORE_H */
