/*
 * dcxa core: lossless multichannel PCM audio coding (adaptive least squares + innovation sharing + one-step coder)
 *
 * Copyright (c) 2026 Sofia Budman
 *
 * Dual-licensed. You may redistribute and/or modify this file under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 2 of the License or
 * (at your option) any later version; OR under a commercial license from the author. See LICENSE.md.
 *
 * Per channel c, per sample t:
 *   stage 1  exponentially weighted least squares over K own lags, plus (c >= 1) channel c-1's value and residual
 *            now and one step back; exact covariance statistics kept in O(K) per sample through the shift
 *            structure; Cholesky solve every B samples
 *   stage 2  optional long NLMS filter (L2 taps), stage 3 short NLMS filter (L3 taps)
 *   coder    scale from running means of |e| -> shift k; q = e >> k with one adaptive table per context; low bits raw
 * The decoder repeats the same arithmetic. FMA contraction is switched off inside this header (see the pragmas
 * below) so that encoder and decoder round alike; -ffp-contract=off in the build is kept as a second guard.
 * Self-contained (only libc + libm); every name is prefixed dxa_.
 */
#ifndef DCXAUDIO_CORE_H
#define DCXAUDIO_CORE_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* The encoder and decoder must round every a*b+c alike on every machine, so the dxa_ code below is compiled
 * without fused multiply-add (FMA) contraction, whatever the build flags. The setting is restored at the end. */
#if defined(__clang__)
#pragma float_control(push)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

#define DXA_MAXK 64
#define DXA_MAXM (DXA_MAXK + 4)

/* 1 when this build rounds a*a-c as two operations, 0 when the compiler fused it into one FMA. The pragmas
 * above cannot stop clang -ffp-contract=fast, which ignores them; such a build would write and read files
 * that do not match other machines, so the codec refuses to run. a = 1+2^-27: a*a = 1+2^-26+2^-54 exactly,
 * which rounds to c = 1+2^-26 when unfused (result 0) and keeps the 2^-54 when fused. */
static int dxa_fp_unfused(void)
{
    volatile double va = 1.0 + 1.0 / 134217728.0, vc = 1.0 + 1.0 / 67108864.0;
    double a = va, c = vc;
    return a * a - c == 0.0;
}

/* ---------------- range coder (LZMA style carry handling) ---------------- */
typedef struct DxaBuf { uint8_t *d; size_t n, cap; int err; } DxaBuf;
/* a range coder for the modelled symbols plus a plain bitstream for the bypass bits (signs, low bits, escapes):
   bits with uniform probability cost the same either way, and reading them by shifts avoids a division each */
typedef struct DxaRC {
    uint64_t low; uint32_t range; uint8_t cache; uint64_t csize; DxaBuf *out;
    uint32_t code; const uint8_t *p, *end;
    DxaBuf *bout; uint64_t bacc; int bn; const uint8_t *bp, *bend;
} DxaRC;

static inline void dxa_put(DxaBuf *b, uint8_t v)
{
    if (b->n == b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 65536;
        uint8_t *nd = (uint8_t *)realloc(b->d, nc);
        if (!nd) { b->err = 1; return; }
        b->d = nd; b->cap = nc;
    }
    b->d[b->n++] = v;
}
static inline void dxa_shift_low(DxaRC *c)
{
    if ((uint32_t)c->low < 0xFF000000u || (c->low >> 32) != 0) {
        uint8_t carry = (uint8_t)(c->low >> 32), temp = c->cache;
        do { dxa_put(c->out, (uint8_t)(temp + carry)); temp = 0xFF; } while (--c->csize != 0);
        c->cache = (uint8_t)(c->low >> 24);
    }
    c->csize++;
    c->low = (c->low & 0x00FFFFFFu) << 8;
}
static inline void dxa_enc_init(DxaRC *c, DxaBuf *out, DxaBuf *bout)
{
    memset(c, 0, sizeof(*c)); c->range = 0xFFFFFFFFu; c->csize = 1; c->out = out; c->bout = bout;
}
static inline void dxa_enc_flush(DxaRC *c)
{
    int i; for (i = 0; i < 5; i++) dxa_shift_low(c);
    if (c->bn) dxa_put(c->bout, (uint8_t)(c->bacc << (8 - c->bn)));
    c->bn = 0;
}
static inline uint8_t dxa_next(DxaRC *c) { return c->p < c->end ? *c->p++ : 0; }
static inline void dxa_dec_init(DxaRC *c, const uint8_t *b, size_t n, const uint8_t *bb, size_t bn)
{
    int i; memset(c, 0, sizeof(*c)); c->range = 0xFFFFFFFFu; c->p = b; c->end = b + n; c->bp = bb; c->bend = bb + bn;
    for (i = 0; i < 5; i++) c->code = (c->code << 8) | dxa_next(c);
}
static inline void dxa_wbits32(DxaRC *c, uint32_t v, int nb)       /* nb 1..32, MSB first */
{
    c->bacc = (c->bacc << nb) | v; c->bn += nb;
    while (c->bn >= 8) { c->bn -= 8; dxa_put(c->bout, (uint8_t)(c->bacc >> c->bn)); }
}
static inline uint32_t dxa_rbits32(DxaRC *c, int nb)
{
    while (c->bn < nb) { c->bacc = (c->bacc << 8) | (c->bp < c->bend ? *c->bp++ : 0); c->bn += 8; }
    c->bn -= nb;
    return (uint32_t)((c->bacc >> c->bn) & (((uint64_t)1 << nb) - 1));
}
static inline void dxa_wbits(DxaRC *c, uint64_t v, int nb)
{
    while (nb > 32) { nb -= 32; dxa_wbits32(c, (uint32_t)(v >> nb), 32); }
    if (nb > 0) dxa_wbits32(c, (uint32_t)(v & (((uint64_t)1 << nb) - 1)), nb);
}
static inline uint64_t dxa_rbits(DxaRC *c, int nb)
{
    uint64_t v = 0;
    while (nb > 32) { nb -= 32; v = (v << 32) | dxa_rbits32(c, 32); }
    if (nb > 0) v = (v << nb) | dxa_rbits32(c, nb);
    return v;
}
static inline void dxa_norm_enc(DxaRC *c) { while (c->range < (1u << 24)) { c->range <<= 8; dxa_shift_low(c); } }
static inline void dxa_norm_dec(DxaRC *c) { while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | dxa_next(c); } }

/* ---------------- one-step-per-sample residual coder ---------------- */
#define DXA_QMAX 24
#define DXA_NS (2 * DXA_QMAX + 2)
#define DXA_ESC (2 * DXA_QMAX + 1)
#define DXA_TB 12
#define DXA_TOT (1 << DXA_TB)
#define DXA_NCTX 32
#define DXA_REBUILD 512

typedef struct DxaTable { uint32_t cnt[DXA_NS]; uint16_t cum[DXA_NS + 1], freq[DXA_NS]; uint8_t look[DXA_TOT]; int since; } DxaTable;

static void dxa_rebuild(DxaTable *t)
{
    uint64_t tot = 0; int i, j, s = 0, best = 0; uint32_t f[DXA_NS], used = 0;
    for (i = 0; i < DXA_NS; i++) tot += t->cnt[i];
    for (i = 0; i < DXA_NS; i++) { f[i] = 1 + (uint32_t)(((uint64_t)t->cnt[i] * (DXA_TOT - DXA_NS)) / (tot ? tot : 1)); used += f[i]; }
    for (i = 1; i < DXA_NS; i++) if (f[i] > f[best]) best = i;
    f[best] += DXA_TOT - used;
    for (i = 0; i < DXA_NS; i++) { t->freq[i] = (uint16_t)f[i]; t->cum[i] = (uint16_t)s; for (j = 0; j < (int)f[i]; j++) t->look[s + j] = (uint8_t)i; s += f[i]; }
    t->cum[DXA_NS] = (uint16_t)s;
    for (i = 0; i < DXA_NS; i++) t->cnt[i] = (t->cnt[i] + 1) >> 1;
    t->since = 0;
}
#include "dcxaudio_tables.h"
/* start every table from the built-in learned shape (scale-normalised residuals look alike across music),
   so a keyframe costs almost nothing to warm up; the tables then adapt to the file */
static void dxa_tables_init(DxaTable *t, int n)
{
    int i, k;
    for (k = 0; k < n; k++) {
        for (i = 0; i < DXA_NS; i++) t[k].cnt[i] = dxa_default_cnt[k][i];
        dxa_rebuild(&t[k]);
    }
}
static inline void dxa_enc_sym(DxaRC *c, DxaTable *t, int s)
{
    uint32_t r = c->range >> DXA_TB;
    c->low += (uint64_t)r * t->cum[s]; c->range = r * t->freq[s]; dxa_norm_enc(c);
    t->cnt[s] += 2; if (++t->since >= DXA_REBUILD) dxa_rebuild(t);
}
static inline int dxa_dec_sym(DxaRC *c, DxaTable *t)
{
    uint32_t r = c->range >> DXA_TB, v = c->code / r; int s;
    if (v >= DXA_TOT) v = DXA_TOT - 1;
    s = t->look[v];
    c->code -= r * t->cum[s]; c->range = r * t->freq[s]; dxa_norm_dec(c);
    t->cnt[s] += 2; if (++t->since >= DXA_REBUILD) dxa_rebuild(t);
    return s;
}
static inline int dxa_bitlen(uint64_t v) { int n = 0; while (v) { n++; v >>= 1; } return n; }
/* number of halvings that bring scale below 8, read from the exponent bits (scale is a normal number >= 0.3):
   scale = 1.f * 2^E gives max(0, E - 2). Inline bit arithmetic: frexp/ldexp are library calls on some compilers */
static inline int dxa_shift(double scale)
{
    uint64_t b; int E;
    memcpy(&b, &scale, 8);
    E = (int)((b >> 52) & 0x7FF) - 1023;
    return E > 2 ? E - 2 : 0;
}
/* llround (half away from zero) without the library call; exact for |x| <= 2^31 */
static inline int64_t dxa_round(double x)
{
    int64_t i = (int64_t)x; double f = x - (double)i;
    return f >= 0.5 ? i + 1 : f <= -0.5 ? i - 1 : i;
}
static inline double dxa_pow2neg(int k)               /* exactly 2^-k, 0 <= k < 1000 */
{
    uint64_t b = (uint64_t)(1023 - k) << 52; double d;
    memcpy(&d, &b, 8);
    return d;
}

static inline int64_t dxa_code(DxaRC *c, DxaTable *tabs, int ctx, int k, int64_t e, const int enc)
{
    DxaTable *t = &tabs[ctx];
    if (enc) {
        int64_t q = e >= 0 ? (e >> k) : -((-e) >> k);
        uint64_t lowbits = (uint64_t)(e >= 0 ? e : -e) & (((uint64_t)1 << k) - 1);
        if (q > DXA_QMAX || q < -DXA_QMAX) {
            uint64_t ex = (uint64_t)((q < 0 ? -q : q) - DXA_QMAX - 1); int nb = dxa_bitlen(ex + 1) - 1;
            dxa_enc_sym(c, t, DXA_ESC);
            dxa_wbits(c, ((uint64_t)(q < 0) << 6) | (uint64_t)nb, 7); dxa_wbits(c, (ex + 1) & (((uint64_t)1 << nb) - 1), nb);
        } else
            dxa_enc_sym(c, t, (int)(q + DXA_QMAX));
        if (k) { if (q == 0) dxa_wbits(c, ((uint64_t)(e < 0) << k) | lowbits, k + 1); else dxa_wbits(c, lowbits, k); }
        return e;
    } else {
        int s = dxa_dec_sym(c, t), neg; int64_t q, mag;
        if (s == DXA_ESC) {
            int sn = (int)dxa_rbits(c, 7), nb = sn & 63;
            uint64_t ex = (((uint64_t)1 << nb) | dxa_rbits(c, nb)) - 1;
            q = (int64_t)(ex + DXA_QMAX + 1); if (sn >> 6) q = -q;
        } else q = s - DXA_QMAX;
        neg = q < 0;
        if (k) {
            if (q == 0) { uint64_t v = dxa_rbits(c, k + 1); neg = (int)(v >> k); mag = (int64_t)(v & (((uint64_t)1 << k) - 1)); }
            else mag = ((neg ? -q : q) << k) | (int64_t)dxa_rbits(c, k);
        }
        else mag = neg ? -q : q;
        return neg ? -mag : mag;
    }
}

/* ---------------- predictor ---------------- */
typedef struct DxaPar { int K, B, L2, L3; double lam, mu2, mu3; } DxaPar;

static inline double dxa_dot4(const double *a, const double *b, int n)
{
    double s0 = 0, s1 = 0, s2 = 0, s3 = 0; int i = 0;
    for (; i + 4 <= n; i += 4) { s0 += a[i] * b[i]; s1 += a[i + 1] * b[i + 1]; s2 += a[i + 2] * b[i + 2]; s3 += a[i + 3] * b[i + 3]; }
    for (; i < n; i++) s0 += a[i] * b[i];
    return (s0 + s1) + (s2 + s3);
}
typedef struct DxaHist { double *h; int n, pos; } DxaHist;
static int dxa_hist_init(DxaHist *q, int n) { q->n = n; q->pos = 0; q->h = (double *)calloc(2 * (size_t)(n > 0 ? n : 1), 8); return q->h ? 0 : -1; }
static inline void dxa_hist_push(DxaHist *q, double v) { if (!q->n) return; q->pos = q->pos ? q->pos - 1 : q->n - 1; q->h[q->pos] = v; q->h[q->pos + q->n] = v; }
typedef struct DxaNlms { DxaHist x; double *w, pw, mu; int n; } DxaNlms;
static int dxa_nlms_init(DxaNlms *f, int n, double mu) { f->n = n; f->mu = mu; f->pw = 0; f->w = (double *)calloc(n > 0 ? n : 1, 8); return (f->w && !dxa_hist_init(&f->x, n)) ? 0 : -1; }
static inline double dxa_nlms_pred(const DxaNlms *f) { return f->n ? dxa_dot4(f->w, f->x.h + f->x.pos, f->n) : 0.0; }
static inline void dxa_nlms_update(DxaNlms *f, double err, double newest)
{
    int i, n = f->n; const double *x; double g, old;
    if (!n) return;
    x = f->x.h + f->x.pos;
    g = f->mu * err / (f->pw + 1e-3 * n + 1.0);
    for (i = 0; i < n; i++) f->w[i] += g * x[i];
    old = x[n - 1];
    dxa_hist_push(&f->x, newest);
    f->pw += newest * newest - old * old; if (f->pw < 0) f->pw = 0;
}

static int dxa_chol_solve(double *A, const double *b, int m, double *w)
{
    double y[DXA_MAXM], tr = 0, lam; int i, j;
    for (i = 0; i < m; i++) tr += A[i * m + i];
    lam = 1e-9 * tr / m + 1e-30;
    for (j = 0; j < m; j++) {
        double *Lj = A + (size_t)j * m, s = Lj[j] + lam - dxa_dot4(Lj, Lj, j), inv;
        if (!(s > 0.0)) return -1;
        Lj[j] = sqrt(s); inv = 1.0 / Lj[j];
        for (i = j + 1; i < m; i++) { double *Li = A + (size_t)i * m; Li[j] = (Li[j] - dxa_dot4(Li, Lj, j)) * inv; }
    }
    for (i = 0; i < m; i++) { const double *Li = A + (size_t)i * m; y[i] = (b[i] - dxa_dot4(Li, y, i)) / Li[i]; }
    for (i = m - 1; i >= 0; i--) { double s = y[i]; for (j = i + 1; j < m; j++) s -= A[(size_t)j * m + i] * w[j]; w[i] = s / A[(size_t)i * m + i]; }
    for (i = 0; i < m; i++) if (!isfinite(w[i])) return -1;
    return 0;
}

typedef struct DxaChan {
    int nb;                                     /* 1 if the channel uses channel c-1 */
    DxaHist hx;
    double w[DXA_MAXM];
    double *ring; int rpos;
    double *cy[2], *ce[2]; int cur;
    double t1[2], UU[16];
    DxaNlms f2, f3;
    double sf, s8;
    int64_t eprev;
    int64_t tcount;                             /* samples since the last reset (refresh timing) */
    int32_t lastx, laste;                       /* this channel's last value and residual (read by channel c+1) */
    DxaTable tab[DXA_NCTX];
} DxaChan;

static void dxa_chan_free(DxaChan *s)
{
    free(s->hx.h); free(s->ring); free(s->cy[0]); free(s->cy[1]); free(s->ce[0]); free(s->ce[1]);
    free(s->f2.w); free(s->f2.x.h); free(s->f3.w); free(s->f3.x.h);
    memset(s, 0, sizeof(*s));
}
static int dxa_chan_init(DxaChan *s, const DxaPar *p, int c)
{
    int KP = p->K + 1;
    memset(s, 0, sizeof(*s));
    s->nb = c > 0;
    s->w[0] = 1.0;
    s->ring = (double *)calloc((size_t)KP * KP, 8);
    s->cy[0] = (double *)calloc(KP, 8); s->cy[1] = (double *)calloc(KP, 8);
    s->ce[0] = (double *)calloc(KP, 8); s->ce[1] = (double *)calloc(KP, 8);
    s->sf = s->s8 = 16.0;
    dxa_tables_init(s->tab, DXA_NCTX);
    if (dxa_hist_init(&s->hx, p->K) || !s->ring || !s->cy[0] || !s->cy[1] || !s->ce[0] || !s->ce[1] ||
        dxa_nlms_init(&s->f2, p->L2, p->mu2) || dxa_nlms_init(&s->f3, p->L3, p->mu3)) { dxa_chan_free(s); return -1; }
    return 0;
}

static void dxa_refresh(DxaChan *s, const DxaPar *p)
{
    const int K = p->K, KP = K + 1, nu = s->nb ? 4 : 0, m = K + nu;
    double A[DXA_MAXM * DXA_MAXM], b[DXA_MAXM], wn[DXA_MAXM];
    int i, j;
    for (j = 0; j < K; j++) {
        int slot = s->rpos - (j + 1); const double *row;
        if (slot < 0) slot += KP;
        row = s->ring + (size_t)slot * KP;
        for (i = j; i < K; i++) A[i * m + j] = row[i - j];
    }
    for (i = 0; i < K; i++) b[i] = s->ring[(size_t)s->rpos * KP + i + 1];
    if (nu) {
        const double *yc = s->cy[s->cur], *yp = s->cy[s->cur ^ 1], *ec = s->ce[s->cur], *ep = s->ce[s->cur ^ 1];
        for (i = 0; i < K; i++) { A[K * m + i] = yc[i + 1]; A[(K + 1) * m + i] = yp[i]; A[(K + 2) * m + i] = ec[i + 1]; A[(K + 3) * m + i] = ep[i]; }
        for (i = 0; i < 4; i++) for (j = 0; j <= i; j++) A[(K + i) * m + K + j] = s->UU[i * 4 + j];
        b[K] = yc[0]; b[K + 1] = s->t1[0]; b[K + 2] = ec[0]; b[K + 3] = s->t1[1];
    }
    if (dxa_chol_solve(A, b, m, wn) == 0) memcpy(s->w, wn, (size_t)m * 8);
}

/*
 * Code n samples of one channel. x: this channel's samples (input when enc, output when !enc); e: residuals out.
 * xn/en: channel c-1's samples and residuals for the same n samples (NULL for channel 0);
 * xn_prev/en_prev: channel c-1's last value/residual before this block. Returns 0, or -1 on bad data.
 */
static int dxa_code_block(DxaChan *s, const DxaPar *p, DxaRC *rc, int32_t *x, int32_t *e_out, int n,
                          const int32_t *xn, const int32_t *en, int32_t xn_prev, int32_t en_prev, const int enc)
{
    const int K = p->K, KP = K + 1; const double lam = p->lam;
    int t, d;
    for (t = 0; t < n; t++) {
        const double *h = s->hx.h + s->hx.pos;
        double u[4] = { 0, 0, 0, 0 }, p1, p2, p3, pt, xv, e1, e2, e3, sc, nbm;
        int64_t pr, e, xi, eL = 0; int kk, bk, cl;
        p1 = dxa_dot4(s->w, h, K);
        if (s->nb) {
            u[0] = xn[t]; u[1] = t ? xn[t - 1] : xn_prev; u[2] = en[t]; u[3] = t ? en[t - 1] : en_prev;
            p1 += s->w[K] * u[0] + s->w[K + 1] * u[1] + s->w[K + 2] * u[2] + s->w[K + 3] * u[3];
            eL = en[t];
        }
        p2 = dxa_nlms_pred(&s->f2); p3 = dxa_nlms_pred(&s->f3);
        pt = p1 + p2 + p3;
        if (pt > 2147483647.0) pt = 2147483647.0;
        if (pt < -2147483648.0) pt = -2147483648.0;
        pr = dxa_round(pt);
        sc = 0.5 * s->sf + 0.5 * s->s8 + 0.3;
        kk = dxa_shift(sc); bk = (int)(sc * dxa_pow2neg(kk)); if (bk > 7) bk = 7;
        nbm = (double)((eL < 0 ? -eL : eL) + (s->eprev < 0 ? -s->eprev : s->eprev)) / (2.0 * sc + 1.0);
        cl = nbm < 0.5 ? 0 : nbm < 1.0 ? 1 : nbm < 2.0 ? 2 : 3;
        if (enc) { xi = x[t]; e = dxa_code(rc, s->tab, bk * 4 + cl, kk, xi - pr, 1); }
        else {
            e = dxa_code(rc, s->tab, bk * 4 + cl, kk, 0, 0); xi = pr + e;
            if (xi > INT32_MAX || xi < INT32_MIN) return -1;
            x[t] = (int32_t)xi;
        }
        e_out[t] = (int32_t)e; s->eprev = e;
        s->sf += (fabs((double)e) - s->sf) * 0.125;
        s->s8 += (fabs((double)e) - s->s8) * (1.0 / 256);
        xv = (double)xi; e1 = xv - p1; e2 = e1 - p2; e3 = e2 - p3;
        dxa_nlms_update(&s->f2, e2, e1);
        dxa_nlms_update(&s->f3, e3, e2);
        {
            const double *ro = s->ring + (size_t)s->rpos * KP;
            int np = s->rpos + 1 == KP ? 0 : s->rpos + 1;
            double *rn = s->ring + (size_t)np * KP;
            rn[0] = lam * ro[0] + xv * xv;
            for (d = 1; d < KP; d++) rn[d] = lam * ro[d] + xv * h[d - 1];
            s->rpos = np;
        }
        if (s->nb) {
            double *yo = s->cy[s->cur], *yn = s->cy[s->cur ^ 1], *eo = s->ce[s->cur], *enw = s->ce[s->cur ^ 1];
            int i, j;
            yn[0] = lam * yo[0] + u[0] * xv; enw[0] = lam * eo[0] + u[2] * xv;
            for (d = 1; d < KP; d++) { yn[d] = lam * yo[d] + u[0] * h[d - 1]; enw[d] = lam * eo[d] + u[2] * h[d - 1]; }
            s->cur ^= 1;
            s->t1[0] = lam * s->t1[0] + xv * u[1]; s->t1[1] = lam * s->t1[1] + xv * u[3];
            for (i = 0; i < 4; i++) for (j = 0; j <= i; j++) s->UU[i * 4 + j] = lam * s->UU[i * 4 + j] + u[i] * u[j];
        }
        dxa_hist_push(&s->hx, xv);
        if (++s->tcount % p->B == 0) dxa_refresh(s, p);
    }
    return 0;
}

/* keyframe header: 'D' 'X' 'A' 1 | bits | shift | K | L3 | B u16 | L2 u16 | lam*1e6 u32 | mu2*1e6 u32 | mu3*1e6 u32 */
#define DXA_HDR 24
static void dxa_write_header(uint8_t *h, int bits, int shift, const DxaPar *p)
{
    uint32_t v[3]; int i;
    h[0] = 'D'; h[1] = 'X'; h[2] = 'A'; h[3] = 2; h[4] = (uint8_t)bits; h[5] = (uint8_t)shift; h[6] = (uint8_t)p->K; h[7] = (uint8_t)p->L3;
    h[8] = (uint8_t)p->B; h[9] = (uint8_t)(p->B >> 8); h[10] = (uint8_t)p->L2; h[11] = (uint8_t)(p->L2 >> 8);
    v[0] = (uint32_t)llround(p->lam * 1e6); v[1] = (uint32_t)llround(p->mu2 * 1e6); v[2] = (uint32_t)llround(p->mu3 * 1e6);
    for (i = 0; i < 3; i++) { h[12 + 4 * i] = (uint8_t)v[i]; h[13 + 4 * i] = (uint8_t)(v[i] >> 8); h[14 + 4 * i] = (uint8_t)(v[i] >> 16); h[15 + 4 * i] = (uint8_t)(v[i] >> 24); }
}
static int dxa_read_header(const uint8_t *h, int *bits, int *shift, DxaPar *p)
{
    uint32_t v[3]; int i;
    if (h[0] != 'D' || h[1] != 'X' || h[2] != 'A' || h[3] != 2) return -1;
    *bits = h[4]; *shift = h[5]; p->K = h[6]; p->L3 = h[7]; p->B = h[8] | (h[9] << 8); p->L2 = h[10] | (h[11] << 8);
    for (i = 0; i < 3; i++) v[i] = h[12 + 4 * i] | (h[13 + 4 * i] << 8) | (h[14 + 4 * i] << 16) | ((uint32_t)h[15 + 4 * i] << 24);
    p->lam = v[0] / 1e6; p->mu2 = v[1] / 1e6; p->mu3 = v[2] / 1e6;
    if (p->K < 1 || p->K > DXA_MAXK || p->B < 1 || p->L2 > 4096 || p->L3 > 1024 || *shift > 31 || p->lam <= 0 || p->lam > 1) return -1;
    return 0;
}

#if defined(__clang__)
#pragma float_control(pop)
#elif defined(__GNUC__)
#pragma GCC pop_options
#endif

#endif /* DCXAUDIO_CORE_H */
