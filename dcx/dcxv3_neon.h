/*
 * dcxv bitstream version 3, NEON (AArch64 Advanced SIMD) decoder of one sample size. Included by dcxv3.h once per
 * sample size with PIX, PMAX, PHALF, the quantiser threshold shifts QSH11 and QSH5, REF, PATCH and N(name).
 * No include guard.
 *
 * Same layout and same decisions as the AVX2 decoder (dcxv3_avx2.h): the 8 rows of a group sit in the 8 lanes of one
 * vector, row k runs 2 samples behind row k-1, and the neighbours of row k come from row k-1's earlier outputs
 * shifted by one lane. A NEON register holds 4 lanes, so every vector here is a pair (Dcxv3V) of two 128-bit
 * registers. NEON has no gather: each table lookup is 8 scalar address computations whose values are loaded straight
 * into the vector lanes (LD1 (single structure)), which costs about as much as one AVX2 vpgatherdd.
 *
 * Copyright (c) 2026 Sofia Budman
 *
 * Dual-licensed. You may redistribute and/or modify this file under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 2 of the License or
 * (at your option) any later version; OR under a commercial license from the author. See LICENSE.md.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
 * even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License (COPYING.GPLv2) for more details.
 */

/* Quantised gradient with the sign of d. The thresholds of both quantisers are (2^k - 1) << SH for k = 0, 1, 2...
 * (8-bit: 0, 1, 3, 7, 15 with SH = 0 and 0, 4 with SH = 2; 10-bit: 0, 4, 12, 28, 60 with SH = 2 and 0, 16 with
 * SH = 4), so the level is a count of leading zeros, not a run of comparisons:
 *     level = min(LMAX, (32 - SH) - clz(|d| + (1 << SH) - 1)) = K - max(clz(...), K - LMAX),  K = 32 - SH
 * which is 4 instructions instead of 11 per 8 lanes. Checked against the threshold form over every |d| in
 * research/dcxv-neon/qtest.c. d == 0 still gives 0 (threshold A is 0 in both quantisers). */
#define DCXV3_QK11 (32 - QSH11)
#define DCXV3_QK5  (32 - QSH5)
static inline Dcxv3V N(dcxv3x_q11)(Dcxv3V d)
{
    Dcxv3V a = dcxv3n_abs(d), l, m;
    l = dcxv3n_sub(dcxv3n_dup(DCXV3_QK11),
                   dcxv3n_max(dcxv3n_clz(dcxv3n_add(a, dcxv3n_dup((1 << QSH11) - 1))), dcxv3n_dup(DCXV3_QK11 - 5)));
    m = dcxv3n_sra(d, 31);
    return dcxv3n_sub(dcxv3n_eor(l, m), m);
}
static inline Dcxv3V N(dcxv3x_q5)(Dcxv3V d)
{
    Dcxv3V a = dcxv3n_abs(d), l, m;
    l = dcxv3n_sub(dcxv3n_dup(DCXV3_QK5),
                   dcxv3n_max(dcxv3n_clz(dcxv3n_add(a, dcxv3n_dup((1 << QSH5) - 1))), dcxv3n_dup(DCXV3_QK5 - 2)));
    m = dcxv3n_sra(d, 31);
    return dcxv3n_sub(dcxv3n_eor(l, m), m);
}

/* the five patch samples of each lane (q0, qL, qT, qTL, qTR); qL q0 and qTL qT qTR are adjacent in memory, so one
 * unaligned 32-bit load serves two or three of them (8-bit samples: 2 loads per lane, 10-bit: 3) */
#if PMAX == 255
#define DCXV3_PATCH5(pt, idx, q0, qL, qT, qTL, qTR) do {                                                            \
        Dcxv3V g0_ = dcxv3n_gw((const uint8_t *)(const void *)(pt), dcxv3n_sub(idx, dcxv3n_dup(1)), 0);             \
        Dcxv3V g1_ = dcxv3n_gw((const uint8_t *)(const void *)(pt), dcxv3n_sub(idx, dcxv3n_dup(DCXV_PS + 1)), 0);   \
        qL = dcxv3n_and(g0_, dcxv3n_dup(255)); q0 = dcxv3n_and(dcxv3n_srl(g0_, 8), dcxv3n_dup(255));                \
        qTL = dcxv3n_and(g1_, dcxv3n_dup(255)); qT = dcxv3n_and(dcxv3n_srl(g1_, 8), dcxv3n_dup(255));               \
        qTR = dcxv3n_and(dcxv3n_srl(g1_, 16), dcxv3n_dup(255));                                                     \
    } while (0)
#else
#define DCXV3_PATCH5(pt, idx, q0, qL, qT, qTL, qTR) do {                                                            \
        Dcxv3V g0_ = dcxv3n_gw((const uint8_t *)(const void *)(pt), dcxv3n_sub(idx, dcxv3n_dup(1)), 1);             \
        Dcxv3V g1_ = dcxv3n_gw((const uint8_t *)(const void *)(pt), dcxv3n_sub(idx, dcxv3n_dup(DCXV_PS + 1)), 1);   \
        Dcxv3V g2_ = dcxv3n_gw((const uint8_t *)(const void *)(pt), dcxv3n_sub(idx, dcxv3n_dup(DCXV_PS - 1)), 1);   \
        qL = dcxv3n_and(g0_, dcxv3n_dup(0xffff)); q0 = dcxv3n_srl(g0_, 16);                                         \
        qTL = dcxv3n_and(g1_, dcxv3n_dup(0xffff)); qT = dcxv3n_srl(g1_, 16);                                        \
        qTR = dcxv3n_and(g2_, dcxv3n_dup(0xffff));                                                                  \
    } while (0)
#endif

typedef struct N(Dcxv3Job) {
    PIX *P; ptrdiff_t ls; int w, y0, y1, ngroups;
    const REF *r; const uint8_t *modes; PIX *pt; const PIX *zrow;
    const uint8_t *cmap; const int32_t *lut; const uint8_t *words, *raw; const uint8_t (*nbx)[32];
    const Dcxv3Plane *sp;
    const PIX *up, *up2; const uint8_t *mrow; PIX *rows[DCXV3_KL]; Dcxv3V RP; Dcxv3St s; int first, nk;
} N(Dcxv3Job);

/* one wavefront step; EDGE = 1 applies the picture-edge / slice-top rules and masks the lanes outside the plane */
DCX_INLINE void N(dcxv3x_step)(const int EDGE, Dcxv3St *s, int t, int w, int first, int nk,
                               const PIX *up, const PIX *up2, PIX *const *rows, const uint8_t *mrow, const PIX *pt,
                               Dcxv3V RP, const uint8_t *cmap, const int32_t *lut, const uint8_t *w3, const uint8_t *r3,
                               const uint8_t (*nbx)[32])
{
    Dcxv3V X = dcxv3n_sub(dcxv3n_dup(t), dcxv3n_k2());
    Dcxv3V TRr = dcxv3n_sh1(s->O1, up[t + 1]);
    Dcxv3V L = s->O1, LL = s->O2, T = s->R1, TL = s->R2, TR = TRr, TT = dcxv3n_sh1(s->R3, up2[t]);
    Dcxv3V pred, c, m, v, O, on;
    int act = 0xff, k;
    on = dcxv3n_dup(-1);
    if (EDGE) {
        Dcxv3V x0 = dcxv3n_eq(X, dcxv3n_dup(0)), x01 = dcxv3n_gt(dcxv3n_dup(2), X), xr = dcxv3n_eq(X, dcxv3n_dup(w - 1));
        on = dcxv3n_and(dcxv3n_gt(X, dcxv3n_dup(-1)), dcxv3n_gt(dcxv3n_dup(w), X));
        on = dcxv3n_and(on, dcxv3n_gt(dcxv3n_dup(nk), dcxv3n_k1()));
        act = dcxv3n_mask(on);
        L = dcxv3n_bsl(x0, T, L); TL = dcxv3n_bsl(x0, T, TL); TR = dcxv3n_bsl(xr, T, TR);
        if (first) {
            Dcxv3V M0 = dcxv3n_lane0(), M01 = dcxv3n_lane01();
            Dcxv3V Lf = dcxv3n_bsl(x0, dcxv3n_dup(PHALF), s->O1);
            L = dcxv3n_bsl(M0, Lf, L);
            T = dcxv3n_bsl(M0, Lf, T); TL = dcxv3n_bsl(M0, Lf, TL); TR = dcxv3n_bsl(M0, Lf, TR);
            LL = dcxv3n_bsl(x01, L, LL);
            TT = dcxv3n_bsl(M01, T, TT);
        } else
            LL = dcxv3n_bsl(x01, L, LL);
    }
    /* Which lanes sit in a temporal block is known before any prediction, so when every lane is temporal (the common
     * case in a moving picture: a group spans at most two 16-wide blocks) the spatial predictor and its five
     * quantised gradients are not computed at all. They used to be computed and then blended away, which measured
     * 18 % of a temporal step on Neoverse-N2 (research/dcxv-neon/RESULTS.md). The values are unchanged. */
    Dcxv3V Mv = dcxv3n_dup(0), isT = dcxv3n_dup(0), Xc = dcxv3n_dup(0);
    int tm = 0;
    if (mrow) {
        Xc = dcxv3n_max(dcxv3n_min(X, dcxv3n_dup(w - 1)), dcxv3n_dup(0));
        if (EDGE) { Mv = dcxv3n_g8(mrow, dcxv3n_srl(Xc, 4)); isT = dcxv3n_gt(Mv, dcxv3n_dup(0)); tm = dcxv3n_mask(isT); }
        else {        /* inside the plane the lanes span 15 samples: block t / 16 for x & 15 >= 2k, else the block before */
            int b = t >> 4, ma = mrow[b], mb = mrow[b - 1];
            if (ma == mb) {       /* both blocks the same mode: no vector compare and no mask reduction */
                Mv = dcxv3n_dup(ma); tm = ma ? 0xff : 0; isT = dcxv3n_dup(ma ? -1 : 0);
            } else {
                Mv = dcxv3n_bsl(dcxv3n_gt(dcxv3n_dup((t & 15) + 1), dcxv3n_k2()), dcxv3n_dup(ma), dcxv3n_dup(mb));
                isT = dcxv3n_gt(Mv, dcxv3n_dup(0));
                tm = dcxv3n_mask(isT);
            }
        }
    }
    if (tm != 0xff) {
        pred = dcxv3n_med(L, T, TL);
        c = dcxv3n_add(dcxv3n_m11(dcxv3n_add(dcxv3n_m11(N(dcxv3x_q11)(dcxv3n_sub(L, TL))), N(dcxv3x_q11)(dcxv3n_sub(TL, T)))),
                       N(dcxv3x_q11)(dcxv3n_sub(T, TR)));
        c = dcxv3n_add(dcxv3n_m5(dcxv3n_add(dcxv3n_m5(c), N(dcxv3x_q5)(dcxv3n_sub(LL, L)))), N(dcxv3x_q5)(dcxv3n_sub(TT, T)));
    } else { pred = dcxv3n_dup(0); c = dcxv3n_dup(0); }
    if (tm) {
        Dcxv3V idx = dcxv3n_add(dcxv3n_add(dcxv3n_mul(dcxv3n_srl(Xc, 4), dcxv3n_dup(DCXV_PSZ)), RP),
                                dcxv3n_add(dcxv3n_and(Xc, dcxv3n_dup(15)), dcxv3n_dup(1)));
        Dcxv3V q0, qL, qT, qTL, qTR, p2, ct;
        DCXV3_PATCH5(pt, idx, q0, qL, qT, qTL, qTR);
        p2 = dcxv3n_add(q0, dcxv3n_med(dcxv3n_sub(L, qL), dcxv3n_sub(T, qT), dcxv3n_sub(TL, qTL)));
        ct = dcxv3n_add(dcxv3n_m11(dcxv3n_add(dcxv3n_m11(N(dcxv3x_q11)(dcxv3n_sub(L, qL))), N(dcxv3x_q11)(dcxv3n_sub(T, qT)))),
                        N(dcxv3x_q11)(dcxv3n_sub(TR, qTR)));
        p2 = dcxv3n_min(dcxv3n_max(p2, dcxv3n_dup(0)), dcxv3n_dup(PMAX));
        p2 = dcxv3n_bsl(dcxv3n_eq(Mv, dcxv3n_dup(1)), q0, p2);
        Dcxv3V off = dcxv3n_add(dcxv3n_dup(DCXV_NSP - 666), dcxv3n_mul(Mv, dcxv3n_dup(666)));
        if (tm == 0xff) {
            m = dcxv3n_sra(ct, 31);
            pred = p2; c = dcxv3n_add(dcxv3n_abs(ct), off);
        } else {
            pred = dcxv3n_bsl(isT, p2, pred); c = dcxv3n_bsl(isT, ct, c);
            m = dcxv3n_sra(c, 31); c = dcxv3n_add(dcxv3n_abs(c), dcxv3n_and(isT, off));
        }
    } else { m = dcxv3n_sra(c, 31); c = dcxv3n_abs(c); }
    {
        Dcxv3V cl = dcxv3n_g8(cmap, c), slot = dcxv3n_and(s->X, dcxv3n_dup(4095));
        Dcxv3V e = dcxv3n_g32(lut, dcxv3n_add(dcxv3n_shl(cl, 12), slot));
        Dcxv3V sy = dcxv3n_and(e, dcxv3n_dup(31)), st = dcxv3n_and(dcxv3n_srl(e, 5), dcxv3n_dup(4095)), fr = dcxv3n_srl(e, 17);
        Dcxv3V Xn = dcxv3n_add(dcxv3n_mul(fr, dcxv3n_srl(s->X, 12)), dcxv3n_sub(slot, st));
        Dcxv3V rn = dcxv3n_eq(dcxv3n_srl(Xn, 16), dcxv3n_dup(0));
        Dcxv3V nbbs = dcxv3n_g32(dcxv3_nbbs, sy), nb = dcxv3n_and(nbbs, dcxv3n_dup(15)), bs = dcxv3n_srl(nbbs, 8);
        Dcxv3V wv, rp, word, bits, sm;
        int rm;
        if (EDGE) { rn = dcxv3n_and(rn, on); nb = dcxv3n_and(nb, on); }
        rm = dcxv3n_mask(rn);
        wv = dcxv3n_words(w3 + 2 * (size_t)s->off, nbx[rm]);
        rp = s->P;
        word = dcxv3n_gw(r3, dcxv3n_srl(rp, 3), 0);
        bits = dcxv3n_and(dcxv3n_srlv(word, dcxv3n_and(rp, dcxv3n_dup(7))),
                          dcxv3n_sub(dcxv3n_shlv(dcxv3n_dup(1), nb), dcxv3n_dup(1)));
        sm = dcxv3n_sub(dcxv3n_and(sy, dcxv3n_dup(1)), dcxv3n_dup(1));
        Xn = dcxv3n_bsl(rn, dcxv3n_or(dcxv3n_shl(Xn, 16), wv), Xn);
        v = dcxv3n_add(bs, bits); v = dcxv3n_sub(dcxv3n_eor(v, sm), sm);
        s->off += (uint32_t)dcxv3_popcnt8(rm); s->P = dcxv3n_add(s->P, nb);
        if (EDGE) { s->X = dcxv3n_bsl(on, Xn, s->X); v = dcxv3n_and(v, on); } else s->X = Xn;
    }
    v = dcxv3n_sub(dcxv3n_eor(v, m), m);
    O = dcxv3n_and(dcxv3n_add(pred, v), dcxv3n_dup(PMAX));
    {
        int32_t o[DCXV3_KL];
        dcxv3n_store(o, O);
        if (act == 0xff) for (k = 0; k < DCXV3_KL; k++) rows[k][t - 2 * k] = (PIX)o[k];
        else for (k = 0; k < DCXV3_KL; k++) if (act >> k & 1) rows[k][t - 2 * k] = (PIX)o[k];
    }
    s->O2 = s->O1; s->O1 = O; s->R3 = s->R2; s->R2 = s->R1; s->R1 = TRr;
}

/* start of group gi: row pointers, patches of a new block row, neighbour registers */
static inline void N(dcxv3x_group)(N(Dcxv3Job) *J, int gi)
{
    int w = J->w, y0 = J->y0, y1 = J->y1, bw = (w + DCXV_BS - 1) / DCXV_BS, g = y0 + gi * DCXV3_KL, k;
    int32_t rp[DCXV3_KL];
    J->nk = y1 - g < DCXV3_KL ? y1 - g : DCXV3_KL;
    J->first = gi == 0;
    J->up = g == y0 ? J->zrow : J->P + (ptrdiff_t)(g - 1) * J->ls;
    J->up2 = g - 2 < y0 ? J->zrow : J->P + (ptrdiff_t)(g - 2) * J->ls;
    J->mrow = J->r ? J->modes + (size_t)((g - y0) / DCXV_BS) * bw : NULL;
    for (k = 0; k < DCXV3_KL; k++) {
        J->rows[k] = J->P + (ptrdiff_t)(g + (k < J->nk ? k : 0)) * J->ls;
        rp[k] = (((g - y0 + k) & 15) + 1) * DCXV_PS;
    }
    J->RP = dcxv3n_load(rp);
    if (J->r && (g - y0) % DCXV_BS == 0) N(dcxv3_patches)(J->r, J->modes, w, y0, y1, g, J->pt);
    J->s.O1 = J->s.O2 = J->s.R2 = J->s.R3 = dcxv3n_dup(0);
    J->s.R1 = dcxv3n_and(dcxv3n_dup(J->up[0]), dcxv3n_lane0());
}
static inline void N(dcxv3x_init)(N(Dcxv3Job) *J)
{
    int32_t a[DCXV3_KL], c[DCXV3_KL]; int k;
    for (k = 0; k < DCXV3_KL; k++) {
        a[k] = (int32_t)(dcxv3_rd16(J->words + 4 * k) << 16 | dcxv3_rd16(J->words + 4 * k + 2));
        c[k] = (int32_t)(J->sp->roff[k] * 8);
    }
    J->s.X = dcxv3n_load(a);
    J->s.off = 2 * DCXV3_KL;
    J->s.P = dcxv3n_load(c);
}
/* after a group: the streams must not have been read past their ends (corrupt data) */
static inline int N(dcxv3x_check)(const N(Dcxv3Job) *J)
{
    int32_t p[DCXV3_KL]; int k;
    if (J->s.off > J->sp->nwords) return -1;
    dcxv3n_store(p, J->s.P);
    for (k = 0; k < DCXV3_KL; k++) if ((uint32_t)p[k] > J->sp->rend[k]) return -1;
    return 0;
}
#define DCXV3_JSTEP(E, J, t) N(dcxv3x_step)(E, &(J)->s, t, (J)->w, (J)->first, (J)->nk, (J)->up, (J)->up2, (J)->rows, \
                                            (J)->mrow, (J)->pt, (J)->RP, (J)->cmap, (J)->lut, (J)->words, (J)->raw, (J)->nbx)
/* one slice-plane (B == NULL) or two of the same plane in lockstep. Returns 0, or -1 on corrupt data */
DCX_INLINE int N(dcxv3x_run)(N(Dcxv3Job) *A, N(Dcxv3Job) *B)
{
    int w = A->w, steps = w + 2 * (DCXV3_KL - 1), gi, t;
    N(dcxv3x_init)(A);
    if (B) N(dcxv3x_init)(B);
    for (gi = 0; ; gi++) {
        int ha = gi < A->ngroups, hb = B && gi < B->ngroups;
        if (!ha && !hb) break;
        if (ha) N(dcxv3x_group)(A, gi);
        if (hb) N(dcxv3x_group)(B, gi);
        if (ha && hb) {
            int ef = A->first || B->first || A->nk < DCXV3_KL || B->nk < DCXV3_KL;
            for (t = 0; t < steps; t++) {
                if (ef || t < 16 || t > w - 2) { DCXV3_JSTEP(1, A, t); DCXV3_JSTEP(1, B, t); }
                else { DCXV3_JSTEP(0, A, t); DCXV3_JSTEP(0, B, t); }
            }
        } else {
            N(Dcxv3Job) *J = ha ? A : B;
            int ef = J->first || J->nk < DCXV3_KL;
            for (t = 0; t < steps; t++) {
                if (ef || t < 16 || t > w - 2) DCXV3_JSTEP(1, J, t);
                else DCXV3_JSTEP(0, J, t);
            }
        }
        if (ha && N(dcxv3x_check)(A) < 0) return -1;
        if (hb && N(dcxv3x_check)(B) < 0) return -1;
    }
    return 0;
}
#undef DCXV3_JSTEP
#undef DCXV3_PATCH5
#undef DCXV3_QK11
#undef DCXV3_QK5
static inline int N(dcxv3x_run1)(N(Dcxv3Job) *A) { return N(dcxv3x_run)(A, NULL); }
static inline int N(dcxv3x_run2)(N(Dcxv3Job) *A, N(Dcxv3Job) *B) { return N(dcxv3x_run)(A, B); }
