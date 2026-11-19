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

/* dcxv_rcp[n] = floor(2^32 / (n + 2)) + 1: (|d| * dcxv_rcp[n]) >> 32 equals |d| / (n + 2) exactly for |d| <= 2048
 * (checked for every d and n), so the adaptation below needs no division */
static const uint32_t dcxv_rcp[DCXV_CAP + 1] = {
    2147483649u, 1431655766u, 1073741825u, 858993460u, 715827883u, 613566757u, 536870913u, 477218589u, 429496730u,
    390451573u, 357913942u, 330382100u, 306783379u, 286331154u, 268435457u, 252645136u, 238609295u, 226050911u,
    214748365u, 204522253u, 195225787u, 186737709u, 178956971u, 171798692u, 165191050u, 159072863u, 153391690u,
    148102321u, 143165577u, 138547333u, 134217729u, 130150525u, 126322568u, 122713352u, 119304648u, 116080198u,
    113025456u, 110127367u, 107374183u, 104755300u, 102261127u, 99882961u, 97612894u, 95443718u, 93368855u,
    91382283u, 89478486u, 87652394u, 85899346u, 84215046u, 82595525u, 81037119u, 79536432u, 78090315u, 76695845u,
    75350304u, 74051161u, 72796056u, 71582789u, 70409300u, 69273667u, 68174085u, 67108865u, 66076420u, 65075263u,
    64103990u, 63161284u, 62245903u, 61356676u, 60492498u, 59652324u, 58835169u, 58040099u, 57266231u, 56512728u,
    55778797u, 55063684u, 54366675u, 53687092u, 53024288u, 52377650u, 51746594u, 51130564u, 50529028u, 49941481u,
    49367441u, 48806447u, 48258060u, 47721859u, 47197443u, 46684428u, 46182445u, 45691142u, 45210183u, 44739243u,
    44278014u, 43826197u, 43383509u, 42949673u, 42524429u, 42107523u, 41698712u, 41297763u, 40904451u, 40518560u,
    40139882u, 39768216u, 39403370u, 39045158u, 38693400u, 38347923u, 38008561u, 37675152u, 37347542u, 37025581u,
    36709123u, 36398028u, 36092163u, 35791395u, 35495598u, 35204650u
};

/* adaptive bit: probability of 0 in 11 bits, rate 1/(n+2) with n capped */
DCX_INLINE int dcxv_bit(DcxCoder *c, DcxvSt *s, int i, int bit, const int enc)
{
    uint32_t bound = (c->range >> 11) * s->p[i];
    int b, n, d, p, q;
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
    q = (int)(((uint64_t)(d < 0 ? -d : d) * dcxv_rcp[n]) >> 32);
    p += d < 0 ? -q : q;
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

static inline int dcxv_q11(int d) { int a = d < 0 ? -d : d, l = (a > 0) + (a > 1) + (a > 3) + (a > 7) + (a > 15); return d < 0 ? -l : l; }
static inline int dcxv_q5(int d)  { int a = d < 0 ? -d : d, l = (a > 0) + (a > 4); return d < 0 ? -l : l; }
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
#define DCXV_LAMBDA 4     /* weight of vector bits in the encoder's decision (encoder only; 16 until 2026-11-19, see research/floor/RESULTS.md section 7) */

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
/* out[j * os + i] = reference sample at pixel (x0 + i, y0 + j) displaced by (vx, vy) half pixels, i < nw, j < nh.
 * Same values as dcxv_hs; when every sample lies inside the plane it reads rows directly (the compiler vectorizes). */
static inline void dcxv_mc(const DcxvRef *r, int x0, int y0, int nw, int nh, int vx, int vy, uint8_t *out, int os)
{
    int kx = vx >> 1, ky = vy >> 1, fx = vx & 1, fy = vy & 1, i, j;
    if (x0 + kx >= 0 && x0 + kx + nw - 1 + fx < r->w && y0 + ky >= 0 && y0 + ky + nh - 1 + fy < r->h) {
        for (j = 0; j < nh; j++) {
            const uint8_t *a = r->Q + (ptrdiff_t)(y0 + ky + j) * r->qs + x0 + kx, *b = a + (fy ? r->qs : 0);
            uint8_t *d = out + (ptrdiff_t)j * os;
            if (!fx && !fy)  for (i = 0; i < nw; i++) d[i] = a[i];
            else if (!fy)    for (i = 0; i < nw; i++) d[i] = (uint8_t)((a[i] + a[i + 1] + 1) >> 1);
            else if (!fx)    for (i = 0; i < nw; i++) d[i] = (uint8_t)((a[i] + b[i] + 1) >> 1);
            else             for (i = 0; i < nw; i++) d[i] = (uint8_t)((a[i] + a[i + 1] + b[i] + b[i + 1] + 2) >> 2);
        }
    } else
        for (j = 0; j < nh; j++)
            for (i = 0; i < nw; i++)
                out[(ptrdiff_t)j * os + i] = (uint8_t)dcxv_hs(r, 2 * (x0 + i) + vx, 2 * (y0 + j) + vy);
}
/* a block's displaced reference with one extra column left and right and one extra row above:
 * the sample for pixel (x, y) at offset (ox, oy) is pt[(y - by0 + 1 + oy) * DCXV_PS + (x - bx0 + 1 + ox)] */
#define DCXV_PS  (DCXV_BS + 2)
#define DCXV_PSZ ((DCXV_BS + 1) * DCXV_PS)
static inline void dcxv_patch(const DcxvRef *r, int bx0, int by0, int bw, int bh, int vx, int vy, uint8_t *pt)
{
    dcxv_mc(r, bx0 - 1, by0 - 1, bw + 2, bh + 1, vx, vy, pt, DCXV_PS);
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
    int kx = vx >> 1, ky = vy >> 1, fx = vx & 1, fy = vy & 1, n = x1 - x0;
    if (x0 + kx >= 0 && x1 - 1 + kx + fx < r->w && y0 + ky >= 0 && y1 - 1 + ky + fy < r->h) {
        for (y = y0; y < y1 && s < limit; y++) {           /* whole block inside the reference: direct rows */
            const uint8_t *p = P + (ptrdiff_t)y * ls + x0, *a = r->Q + (ptrdiff_t)(y + ky) * r->qs + x0 + kx;
            const uint8_t *b = a + (fy ? r->qs : 0);
            int rs = 0;
            if (!fx && !fy)  for (x = 0; x < n; x++) rs += abs(p[x] - a[x]);
            else if (!fy)    for (x = 0; x < n; x++) rs += abs(p[x] - ((a[x] + a[x + 1] + 1) >> 1));
            else if (!fx)    for (x = 0; x < n; x++) rs += abs(p[x] - ((a[x] + b[x] + 1) >> 1));
            else             for (x = 0; x < n; x++) rs += abs(p[x] - ((a[x] + a[x + 1] + b[x] + b[x + 1] + 2) >> 2));
            s += rs;
        }
        return s;
    }
    for (y = y0; y < y1 && s < limit; y++)
        for (x = x0; x < x1; x++)
            s += abs(P[(ptrdiff_t)y * ls + x] - dcxv_hs(r, 2 * x + vx, 2 * y + vy));
    return s;
}
/* encoder: absolute prediction error of one block for mode 0 (spatial), 1 (displaced copy) and 2 (copy + spatial change) */
static inline void dcxv_mode_costs(const uint8_t *P, ptrdiff_t ls, int w, const DcxvRef *r, int vx, int vy,
                                   int x0, int y0, int x1, int y1, long cost[3])
{
    uint8_t pt[DCXV_PSZ];
    long c0 = 0, c1 = 0, c2 = 0; int x, y;
    dcxv_patch(r, x0, y0, x1 - x0, y1 - y0, vx, vy, pt);
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            int L, T, TL, TR, LL, TT, v = P[(ptrdiff_t)y * ls + x], p;
            const uint8_t *q = pt + (y - y0 + 1) * DCXV_PS + (x - x0 + 1);
            dcxv_nbrs(P, ls, w, x, y, r->y0, &L, &T, &TL, &TR, &LL, &TT);
            c0 += abs(v - dcxv_med(L, T, TL));
            c1 += abs(v - q[0]);
            p = q[0] + dcxv_med(L - q[-1], T - q[-DCXV_PS], TL - q[-DCXV_PS - 1]);
            p = p < 0 ? 0 : p > 255 ? 255 : p;
            c2 += abs(v - p);
        }
    cost[0] = c0; cost[1] = c1; cost[2] = c2;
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
            dcxv_mode_costs(P, ls, w, r, bvx, bvy, x0, yy0, x1, yy1, cost);
            cost[1] += vb;
            cost[2] += vb;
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
    /* one displaced-reference patch per block of the current block row, built when the block's vector is known
     * (pt == NULL if out of memory: then every sample is computed directly, same values) */
    uint8_t *pt = r ? (uint8_t *)malloc((size_t)r->bw * DCXV_PSZ) : NULL;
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
                        if (pt)
                            dcxv_patch(r, x, y, w - x < DCXV_BS ? w - x : DCXV_BS, y1 - y < DCXV_BS ? y1 - y : DCXV_BS,
                                       r->mvx[b], r->mvy[b], pt + (size_t)bx * DCXV_PSZ);
                    } else {
                        r->mvx[b] = 0; r->mvy[b] = 0;
                    }
                }
                mode = modes[b];
            }
            if (mode && pt) {
                const uint8_t *q = pt + (size_t)(x / DCXV_BS) * DCXV_PSZ + ((y - y0) % DCXV_BS + 1) * DCXV_PS + x % DCXV_BS + 1;
                int qL = q[-1], qT = q[-DCXV_PS];
                if (mode == 1) pred = q[0];
                else {
                    pred = q[0] + dcxv_med(L - qL, T - qT, TL - q[-DCXV_PS - 1]);
                    pred = pred < 0 ? 0 : pred > 255 ? 255 : pred;
                }
                ctx = (dcxv_q11(L - qL) * 11 + dcxv_q11(T - qT)) * 11 + dcxv_q11(TR - q[-DCXV_PS + 1]);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
                ctx += DCXV_NSP + (mode - 1) * 666;
            } else if (mode) {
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
    free(pt);
}

#endif /* DCXV_CORE_H */
