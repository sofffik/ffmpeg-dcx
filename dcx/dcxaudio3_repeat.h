/*
 * dcxa version 3, repeat stage: the encoder's search (the decoder needs none of this).
 *
 * Copyright (c) 2026 Sofia Budman
 *
 * Dual-licensed. You may redistribute and/or modify this file under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 2 of the License or
 * (at your option) any later version; OR under a commercial license from the author. See LICENSE.md.
 *
 * Separated stems (drums most of all) repeat themselves a beat or a bar later. For every block of DXA3_RB samples
 * the search looks for an earlier place in the same packet whose samples look like the block:
 *   1. coarse: correlation of the block with all earlier samples of the packet, both averaged DXA3_REP_DEC to 1,
 *      normalised by the energy of the earlier window; computed by FFT in overlapping segments;
 *   2. fine: around the best DXA3_REP_KEEP places, every lag within +-DXA3_REP_RAD samples gets a 3-tap
 *      least-squares fit of the block's residuals from the residuals one lag back;
 *   3. the best few fits by energy are priced with the coder's cost estimate, sum log2(1 + 2|value|), with the gains
 *      rounded as they are stored; the block uses the stage only if that saves more than the side information.
 *      Pricing by variance instead lets a few peaks decide and loses on quiet stems.
 * Only +, -, *, / and sqrt are used (no library sine or logarithm), without fused multiply-add, so the same input
 * gives the same choice on every machine.
 */
#ifndef DCXAUDIO3_REPEAT_H
#define DCXAUDIO3_REPEAT_H

#include "dcxaudio3_core.h"

#if defined(__clang__)
#pragma float_control(push)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

#ifndef DXA3_REP_DEC
#define DXA3_REP_DEC 4                               /* coarse search: samples averaged into one */
#endif
#ifndef DXA3_REP_KEEP
#define DXA3_REP_KEEP 8                              /* coarse places kept per block */
#endif
#ifndef DXA3_REP_RAD
#define DXA3_REP_RAD 6                               /* fine search: lags tried on each side of a coarse place */
#endif
#define DXA3_REP_PRICE 4                             /* fits priced per block */
#define DXA3_REP_SIDE (DXA3_LAGBITS + 24)            /* bits a used block costs more than an unused one */

/* ---- radix-2 complex FFT, twiddles built from square roots only ---- */
typedef struct Dxa3Fft { int n; double *cr, *ci; int *rev; } Dxa3Fft;
static void dxa3_fft_free(Dxa3Fft *f) { free(f->cr); free(f->ci); free(f->rev); memset(f, 0, sizeof(*f)); }
static int dxa3_fft_init(Dxa3Fft *f, int lg)
{
    const int n = 1 << lg; int m, j, i; double c = 0.0, s = 1.0;      /* cos and sin of 2 pi / 4 */
    f->n = n; f->cr = (double *)malloc((size_t)(n / 2 + 1) * 8); f->ci = (double *)malloc((size_t)(n / 2 + 1) * 8);
    f->rev = (int *)malloc((size_t)n * sizeof(int));
    if (!f->cr || !f->ci || !f->rev) { dxa3_fft_free(f); return -1; }
    f->cr[0] = 1.0; f->ci[0] = 0.0;
    for (m = 4; m <= n; m <<= 1) {                   /* table entry j * (n / m) = e^(-2 pi i j / m); odd j are new */
        const int stride = n / m; double c2;
        for (j = 1; j < m / 2; j += 2) {
            const double ar = f->cr[(j - 1) * stride], ai = f->ci[(j - 1) * stride];
            f->cr[j * stride] = ar * c + ai * s; f->ci[j * stride] = ai * c - ar * s;
        }
        c2 = sqrt((1.0 + c) * 0.5); s = s / (2.0 * c2); c = c2;      /* half the angle */
    }
    for (i = 0; i < n; i++) { int r = 0; for (j = 0; j < lg; j++) r |= ((i >> j) & 1) << (lg - 1 - j); f->rev[i] = r; }
    return 0;
}
static void dxa3_fft(const Dxa3Fft *f, double *re, double *im)
{
    const int n = f->n; int len, i, j;
    for (i = 0; i < n; i++) {
        const int r = f->rev[i];
        if (r > i) { double t = re[i]; re[i] = re[r]; re[r] = t; t = im[i]; im[i] = im[r]; im[r] = t; }
    }
    for (len = 2; len <= n; len <<= 1) {
        const int half = len >> 1, step = n / len;
        for (i = 0; i < n; i += len)
            for (j = 0; j < half; j++) {
                const double wr = f->cr[j * step], wi = f->ci[j * step];
                const double xr = re[i + j + half], xi = im[i + j + half];
                const double vr = xr * wr - xi * wi, vi = xr * wi + xi * wr, ur = re[i + j], ui = im[i + j];
                re[i + j] = ur + vr; im[i + j] = ui + vi; re[i + j + half] = ur - vr; im[i + j + half] = ui - vi;
            }
    }
}

/* estimated coded size of v in 1/256 bit: 256 * log2(1 + 2|v|), from the position of the top bit and six more bits */
static inline int dxa3_rep_bits(int64_t v)
{
    static const uint8_t frac[64] = {
        3, 9, 14, 20, 25, 30, 36, 41, 46, 51, 56, 61, 66, 71, 75, 80, 85, 89, 94, 98, 103, 107, 111, 116, 120, 124, 128, 132,
        136, 140, 144, 148, 152, 155, 159, 163, 167, 170, 174, 178, 181, 185, 188, 192, 195, 198, 202, 205, 208, 212, 215,
        218, 221, 224, 228, 231, 234, 237, 240, 243, 246, 249, 252, 255 };
    const uint64_t u = 1 + 2 * (uint64_t)(v < 0 ? -v : v);
    const int lg = dxa3_log2(u);
    if (lg == 0) return 0;
    return 256 * lg + frac[lg >= 6 ? (u >> (lg - 6)) & 63 : (u << (6 - lg)) & 63];
}
static int64_t dxa3_rep_cost(const int32_t *e, int n, int L, const int *g)        /* L 0: the block as it is */
{
    int64_t c = 0; int t;
    if (!L) { for (t = 0; t < n; t++) c += dxa3_rep_bits(e[t]); return c; }
    for (t = 0; t < n; t++) c += dxa3_rep_bits((int64_t)e[t] - dxa3_rep_pred(e + t, L, g[0], g[1], g[2]));
    return c;
}
/* 3-tap least squares of e[0..n) from e[-L-1..], e[-L..], e[-L+1..]: gains x 64 rounded into g, returns the remaining
   energy of the unrounded fit (a large value when the fit is degenerate) */
static double dxa3_rep_fit(const int32_t *e, int n, int L, double yy, int *g)
{
    const int32_t *q = e - L;
    double G00 = 0, G01 = 0, G02 = 0, G11 = 0, G12 = 0, G22 = 0, h0 = 0, h1 = 0, h2 = 0, det, tr, w[3];
    double a00, a01, a02, a11, a12, a22; int t, i;
    for (t = 0; t < n; t++) {
        const double a = q[t - 1], b = q[t], c = q[t + 1], y = e[t];
        G00 += a * a; G01 += a * b; G02 += a * c; G11 += b * b; G12 += b * c; G22 += c * c; h0 += a * y; h1 += b * y; h2 += c * y;
    }
    tr = (G00 + G11 + G22) * 1e-9 + 1e-3; G00 += tr; G11 += tr; G22 += tr;
    a00 = G11 * G22 - G12 * G12; a01 = G02 * G12 - G01 * G22; a02 = G01 * G12 - G02 * G11;
    a11 = G00 * G22 - G02 * G02; a12 = G01 * G02 - G00 * G12; a22 = G00 * G11 - G01 * G01;
    det = G00 * a00 + G01 * a01 + G02 * a02;
    g[0] = g[1] = g[2] = 0;
    if (!(det > 0.0)) return 1e300;
    w[0] = (a00 * h0 + a01 * h1 + a02 * h2) / det; w[1] = (a01 * h0 + a11 * h1 + a12 * h2) / det; w[2] = (a02 * h0 + a12 * h1 + a22 * h2) / det;
    for (i = 0; i < 3; i++) {
        double v = w[i] * 64.0;
        if (!(v > -127.0)) v = -127.0;
        if (!(v < 127.0)) v = 127.0;
        g[i] = (int)dxa_round(v);
    }
    return yy - (w[0] * h0 + w[1] * h1 + w[2] * h2);
}

/*
 * One channel of one packet: x samples, e residuals before the stage (n each). Fills par with 4 values per block
 * (lag, g0, g1, g2; lag 0 = block does not use the stage). Returns the number of blocks that use it, or -1 when
 * memory ran out.
 */
static int dxa3_repeat_search(const int32_t *x, const int32_t *e, int n, int32_t *par)
{
    enum { DEC = DXA3_REP_DEC, BL = DXA3_RB / DEC, MAXL = DXA3_REP_KEEP * (2 * DXA3_REP_RAD + 1) };
    const int nblk = (n + DXA3_RB - 1) / DXA3_RB, nd = n / DEC;
    int lg = 0, M, hop, nseg, bi, a, i, k, used = 0;
    Dxa3Fft F; double *xd = NULL, *cs = NULL, *sr = NULL, *si = NULL, *qr = NULL, *qi, *zr, *zi;
    memset(par, 0, (size_t)nblk * 4 * sizeof(*par));
    memset(&F, 0, sizeof(F));
    if (n < 3 * DXA3_RB) return 0;
    while ((1 << lg) < 8 * BL) lg++;                 /* segment of 8 blocks: 7/8 of every inverse transform is used */
    M = 1 << lg; hop = M - BL; nseg = nd / hop + 1;
    xd = (double *)calloc((size_t)nd + (size_t)nseg * hop + M + 8, 8); cs = (double *)malloc(((size_t)nd + 1) * 8);
    sr = (double *)malloc((size_t)nseg * M * 8); si = (double *)malloc((size_t)nseg * M * 8);
    qr = (double *)malloc((size_t)M * 8 * 4);
    if (!xd || !cs || !sr || !si || !qr || dxa3_fft_init(&F, lg) < 0) { used = -1; goto done; }
    qi = qr + M; zr = qr + 2 * M; zi = qr + 3 * M;
    cs[0] = 0.0;
    for (i = 0; i < nd; i++) {
        double v = 0;
        for (k = 0; k < DEC; k++) v += x[i * DEC + k];
        xd[i] = v * (1.0 / DEC); cs[i + 1] = cs[i] + xd[i] * xd[i];
    }
    for (a = 0; a < nseg; a++) {                     /* transform of every segment, once per packet */
        double *r = sr + (size_t)a * M, *im = si + (size_t)a * M;
        memcpy(r, xd + (size_t)a * hop, (size_t)M * 8); memset(im, 0, (size_t)M * 8);
        dxa3_fft(&F, r, im);
    }
    for (bi = 2; bi < nblk; bi++) {
        const int s = bi * DXA3_RB, len = n - s < DXA3_RB ? n - s : DXA3_RB, bs = s / DEC, last = bs - BL;
        double best[DXA3_REP_KEEP], en[DXA3_REP_PRICE], yy = 0, fe; int bestk[DXA3_REP_KEEP], nbest = 0, lags[MAXL], nl = 0;
        int gq[DXA3_REP_PRICE][3], lq[DXA3_REP_PRICE], np = 0, g[3], bl = -1; int64_t c0, cb = 0;
        if (len < DXA3_RB) break;                    /* a short last block is left alone */
        memcpy(qr, xd + bs, (size_t)BL * 8); memset(qr + BL, 0, (size_t)(M - BL) * 8); memset(qi, 0, (size_t)M * 8);
        dxa3_fft(&F, qr, qi);
        for (a = 0; a * hop <= last; a++) {          /* correlation of the block with segment a: transform of conj(S) Q */
            const double *r = sr + (size_t)a * M, *im = si + (size_t)a * M; const int base = a * hop;
            for (i = 0; i < M; i++) { zr[i] = r[i] * qr[i] + im[i] * qi[i]; zi[i] = r[i] * qi[i] - im[i] * qr[i]; }
            dxa3_fft(&F, zr, zi);
            for (k = a ? 1 : 0; k <= M - BL && base + k <= last; k++) {   /* place 0 was the last one of segment a-1 */
                const double sc = zr[k] / sqrt(cs[base + k + BL] - cs[base + k] + 1e-9);
                if (nbest < DXA3_REP_KEEP || sc > best[nbest - 1]) {
                    int j = nbest < DXA3_REP_KEEP ? nbest++ : nbest - 1;
                    for (; j > 0 && best[j - 1] < sc; j--) { best[j] = best[j - 1]; bestk[j] = bestk[j - 1]; }
                    best[j] = sc; bestk[j] = base + k;
                }
            }
        }
        for (i = 0; i < nbest; i++) {                /* every lag near a kept place, each once */
            int d;
            for (d = -DXA3_REP_RAD; d <= DXA3_REP_RAD; d++) {
                const int m = bestk[i] * DEC + d, L = s - m; int j;
                if (m < 1 || m + len + 1 > s) continue;
                for (j = 0; j < nl && lags[j] != L; j++);
                if (j == nl) lags[nl++] = L;
            }
        }
        for (i = 0; i < len; i++) yy += (double)e[s + i] * e[s + i];
        for (i = 0; i < nl; i++) {                   /* the DXA3_REP_PRICE fits with the least energy left */
            int j;
            fe = dxa3_rep_fit(e + s, len, lags[i], yy, g);
            if (np < DXA3_REP_PRICE || fe < en[np - 1]) {
                j = np < DXA3_REP_PRICE ? np++ : np - 1;
                for (; j > 0 && en[j - 1] > fe; j--) { en[j] = en[j - 1]; lq[j] = lq[j - 1]; memcpy(gq[j], gq[j - 1], sizeof(gq[j])); }
                en[j] = fe; lq[j] = lags[i]; memcpy(gq[j], g, sizeof(g));
            }
        }
        c0 = dxa3_rep_cost(e + s, len, 0, NULL);
        for (i = 0; i < np; i++) {
            const int64_t c = dxa3_rep_cost(e + s, len, lq[i], gq[i]);
            if (bl < 0 || c < cb) { cb = c; bl = i; }
        }
        if (bl >= 0 && c0 - cb > (int64_t)DXA3_REP_SIDE * 256) {
            int32_t *pr = par + (size_t)bi * 4;
            pr[0] = lq[bl]; pr[1] = gq[bl][0]; pr[2] = gq[bl][1]; pr[3] = gq[bl][2];
            used++;
        }
    }
done:
    dxa3_fft_free(&F);
    free(xd); free(cs); free(sr); free(si); free(qr);
    return used;
}

#if defined(__clang__)
#pragma float_control(pop)
#elif defined(__GNUC__)
#pragma GCC pop_options
#endif

#endif /* DCXAUDIO3_REPEAT_H */
