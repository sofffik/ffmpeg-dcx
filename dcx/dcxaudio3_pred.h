/*
 * dcxa core, bitstream version 3: the per-sample predictor code, as a template.
 *
 * Copyright (c) 2026 Sofia Budman
 *
 * Dual-licensed. You may redistribute and/or modify this file under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 2 of the License or
 * (at your option) any later version; OR under a commercial license from the author. See LICENSE.md.
 *
 * Included by dcxaudio3_core.h only, once or twice, with three macros set:
 *   DXA3_W    doubles per vector operation (2: SSE2, NEON; 4: AVX)
 *   DXA3_SUF  suffix of every function name of this copy (empty, or _avx2)
 *   DXA3_TGT  function attribute of this copy (empty, or the AVX2 target attribute)
 * Every copy computes the same values: the bytes do not depend on which one runs.
 */
/* The loop shapes of the predictor. Vector form: DXA3_W doubles per operation, 4 with AVX and 2 otherwise
   (SSE2, NEON); a wider vector type than the machine has makes gcc fall back to slow code. Scalar form: the
   same operations one by one. All of them work element by element, and the dot product keeps the same sixteen
   partial sums in every form, so the results are identical bit for bit. */
#if DXA3_VEC
typedef double DXA3_N(dxa3_vw) __attribute__((vector_size(8 * DXA3_W), aligned(8), may_alias));
/* macros, not functions: a function that takes or returns a vector wider than the build's registers makes gcc warn
   about the calling convention */
#define dxa3_ld(p) (*(const DXA3_N(dxa3_vw) *)(p))
#define dxa3_st(p, v) (*(DXA3_N(dxa3_vw) *)(p) = (v))
#if DXA3_W == 4
#define dxa3_set1(v) ((DXA3_N(dxa3_vw)){ (v), (v), (v), (v) })
#else
#define dxa3_set1(v) ((DXA3_N(dxa3_vw)){ (v), (v) })
#endif
DXA3_TGT static inline double DXA3_N(dxa3_dot)(const double *a, const double *b, int n)
{
    int i = 0; double s0, v1, v2, v3;
#if DXA3_W == 4
    DXA3_N(dxa3_vw) a0 = { 0, 0, 0, 0 }, a1 = a0, a2 = a0, a3 = a0, v;
    for (; i + 16 <= n; i += 16) {
        a0 += dxa3_ld(a + i) * dxa3_ld(b + i);           a1 += dxa3_ld(a + i + 4) * dxa3_ld(b + i + 4);
        a2 += dxa3_ld(a + i + 8) * dxa3_ld(b + i + 8);   a3 += dxa3_ld(a + i + 12) * dxa3_ld(b + i + 12);
    }
    if (i + 4 <= n) { a0 += dxa3_ld(a + i) * dxa3_ld(b + i); i += 4; }
    if (i + 4 <= n) { a1 += dxa3_ld(a + i) * dxa3_ld(b + i); i += 4; }
    if (i + 4 <= n) { a2 += dxa3_ld(a + i) * dxa3_ld(b + i); i += 4; }
    v = (a0 + a1) + (a2 + a3);
    s0 = v[0]; v1 = v[1]; v2 = v[2]; v3 = v[3];
#else                                                /* the same sixteen sums in eight pairs */
    DXA3_N(dxa3_vw) a0 = { 0, 0 }, b0 = a0, a1 = a0, b1 = a0, a2 = a0, b2 = a0, a3 = a0, b3 = a0, lo, hi;
    for (; i + 16 <= n; i += 16) {
        a0 += dxa3_ld(a + i) * dxa3_ld(b + i);           b0 += dxa3_ld(a + i + 2) * dxa3_ld(b + i + 2);
        a1 += dxa3_ld(a + i + 4) * dxa3_ld(b + i + 4);   b1 += dxa3_ld(a + i + 6) * dxa3_ld(b + i + 6);
        a2 += dxa3_ld(a + i + 8) * dxa3_ld(b + i + 8);   b2 += dxa3_ld(a + i + 10) * dxa3_ld(b + i + 10);
        a3 += dxa3_ld(a + i + 12) * dxa3_ld(b + i + 12); b3 += dxa3_ld(a + i + 14) * dxa3_ld(b + i + 14);
    }
    if (i + 4 <= n) { a0 += dxa3_ld(a + i) * dxa3_ld(b + i); b0 += dxa3_ld(a + i + 2) * dxa3_ld(b + i + 2); i += 4; }
    if (i + 4 <= n) { a1 += dxa3_ld(a + i) * dxa3_ld(b + i); b1 += dxa3_ld(a + i + 2) * dxa3_ld(b + i + 2); i += 4; }
    if (i + 4 <= n) { a2 += dxa3_ld(a + i) * dxa3_ld(b + i); b2 += dxa3_ld(a + i + 2) * dxa3_ld(b + i + 2); i += 4; }
    lo = (a0 + a1) + (a2 + a3); hi = (b0 + b1) + (b2 + b3);
    s0 = lo[0]; v1 = lo[1]; v2 = hi[0]; v3 = hi[1];
#endif
    for (; i < n; i++) s0 += a[i] * b[i];
    return (s0 + v1) + (v2 + v3);
}
/* y[i] = lam * yo[i] + c * x[i] for i in [0, n): scalars for i < head, vectors after */
DXA3_TGT static inline void DXA3_N(dxa3_decay_add)(double *y, const double *yo, const double *x, double lam, double c, int head, int n)
{
    const DXA3_N(dxa3_vw) l4 = dxa3_set1(lam), c4 = dxa3_set1(c); int i;
    if (head > n) head = n;
    for (i = 0; i < head; i++) y[i] = lam * yo[i] + c * x[i];
    for (; i + DXA3_W <= n; i += DXA3_W) dxa3_st(y + i, l4 * dxa3_ld(yo + i) + c4 * dxa3_ld(x + i));
    for (; i < n; i++) y[i] = lam * yo[i] + c * x[i];
}
/* w[i] += g * x[i] for i in [0, n); the first four as scalars (x there may still sit in the store buffer) */
DXA3_TGT static inline void DXA3_N(dxa3_axpy)(double *w, double g, const double *x, int n)
{
    const DXA3_N(dxa3_vw) g4 = dxa3_set1(g); int i;
    for (i = 0; i < 4 && i < n; i++) w[i] += g * x[i];
    for (; i + DXA3_W <= n; i += DXA3_W) dxa3_st(w + i, dxa3_ld(w + i) + g4 * dxa3_ld(x + i));
    for (; i < n; i++) w[i] += g * x[i];
}
/* rows of the solve, k in [lo, hi) with lo and hi multiples of 4: f[k] = r[k] * c, and r[k] -= c * p[k] */
DXA3_TGT static inline void DXA3_N(dxa3_row_scale)(double *f, const double *r, double c, int lo, int hi)
{
    const DXA3_N(dxa3_vw) c4 = dxa3_set1(c); int k;
    for (k = lo; k < hi; k += DXA3_W) dxa3_st(f + k, dxa3_ld(r + k) * c4);
}
DXA3_TGT static inline void DXA3_N(dxa3_row_sub)(double *r, const double *p, double c, int lo, int hi)
{
    const DXA3_N(dxa3_vw) c4 = dxa3_set1(c); int k;
    for (k = lo; k < hi; k += DXA3_W) dxa3_st(r + k, dxa3_ld(r + k) - c4 * dxa3_ld(p + k));
}
#else
DXA3_TGT static inline double DXA3_N(dxa3_dot)(const double *a, const double *b, int n)
{
    double s[16] = { 0 }, v[4]; int i = 0, j;
    for (; i + 16 <= n; i += 16) for (j = 0; j < 16; j++) s[j] += a[i + j] * b[i + j];
    if (i + 4 <= n) { for (j = 0; j < 4; j++) s[j] += a[i + j] * b[i + j]; i += 4; }
    if (i + 4 <= n) { for (j = 0; j < 4; j++) s[4 + j] += a[i + j] * b[i + j]; i += 4; }
    if (i + 4 <= n) { for (j = 0; j < 4; j++) s[8 + j] += a[i + j] * b[i + j]; i += 4; }
    for (j = 0; j < 4; j++) v[j] = (s[j] + s[4 + j]) + (s[8 + j] + s[12 + j]);
    for (; i < n; i++) v[0] += a[i] * b[i];
    return (v[0] + v[1]) + (v[2] + v[3]);
}
DXA3_TGT static inline void DXA3_N(dxa3_decay_add)(double *y, const double *yo, const double *x, double lam, double c, int head, int n)
{
    int i; (void)head;
    for (i = 0; i < n; i++) y[i] = lam * yo[i] + c * x[i];
}
DXA3_TGT static inline void DXA3_N(dxa3_axpy)(double *w, double g, const double *x, int n)
{
    int i;
    for (i = 0; i < n; i++) w[i] += g * x[i];
}
DXA3_TGT static inline void DXA3_N(dxa3_row_scale)(double *f, const double *r, double c, int lo, int hi)
{
    int k;
    for (k = lo; k < hi; k++) f[k] = r[k] * c;
}
DXA3_TGT static inline void DXA3_N(dxa3_row_sub)(double *r, const double *p, double c, int lo, int hi)
{
    int k;
    for (k = lo; k < hi; k++) r[k] = r[k] - c * p[k];
}
#endif

DXA3_TGT static inline void DXA3_N(dxa3_push)(Dxa3Slide *s, double v)
{
    if (s->pos == 0) { memcpy(s->b + s->cap, s->b, (size_t)s->keep * 8); s->pos = s->cap; }
    s->b[--s->pos] = v;
}
/* sum of w[i] * x[i] for i = n-1 .. 1 (the newest term, i = 0, is left to the caller) */
DXA3_TGT static inline double DXA3_N(dxa3_rest)(const double *w, const double *x, int n)
{
    double r = n > 4 ? DXA3_N(dxa3_dot)(w + 4, x + 4, n - 4) : 0.0; int i;
    for (i = (n < 4 ? n : 4) - 1; i >= 1; i--) r += w[i] * x[i];
    return r;
}

DXA3_TGT static inline double DXA3_N(dxa3_nlms_pred)(Dxa3Nlms *f)
{
    const double *X; double rest;
    if (!f->n) return 0.0;
    X = f->x.b + f->x.pos;
    f->rho = (f->rho - X[f->n + 1] * X[f->n]) + X[1] * X[0];
    rest = DXA3_N(dxa3_rest)(f->w, X, f->n);
    return (rest + f->w[0] * X[0]) + f->g * f->rho;
}
DXA3_TGT static inline void DXA3_N(dxa3_nlms_update)(Dxa3Nlms *f, double err, double newest)
{
    int n = f->n; const double *X; double old, inv;
    if (!n) return;
    X = f->x.b + f->x.pos;
    DXA3_N(dxa3_axpy)(f->w, f->g, X + 1, n);                 /* commit the pending update (history one step back) */
    inv = 1.0 / (f->pw + f->cst);
    f->g = (f->mu * err) * inv;
    old = X[n - 1];
    DXA3_N(dxa3_push)(&f->x, newest);
    f->pw += newest * newest - old * old; if (f->pw < 0) f->pw = 0;
}

/* Solve A w = b (A symmetric positive definite, lower triangle given as A[i * m + j], j <= i).
   Root-free elimination on the upper triangle with b carried as one more column: each step subtracts a multiple of
   the pivot row from the rows below it; one division per row, no square root. */
DXA3_TGT DXA3_INLINE int DXA3_N(dxa3_solve_any)(const double *A, const double *b, const int m, double ridge, double *w)
{
    enum { SMAX = ((DXA_MAXM + 1 + 3) & ~3) };
    double R[DXA_MAXM * SMAX], f[SMAX], invd[DXA_MAXM], y[DXA_MAXM], tr = 0, lam;
    const int S = (m + 1 + 3) & ~3;
    int i, j, k;
    for (i = 0; i < m; i++) tr += A[i * m + i];
    lam = 1e-9 * tr / m + ridge;
    for (k = 0; k < m * S; k++) R[k] = 0.0;
    for (j = 0; j < m; j++) {
        double *Rj = R + (size_t)j * S;
        Rj[j] = A[j * m + j] + lam;
        for (k = j + 1; k < m; k++) Rj[k] = A[k * m + j];
        Rj[m] = b[j];
    }
    for (j = 0; j < m; j++) {
        const double *Rj = R + (size_t)j * S; const double d = Rj[j]; double inv;
        if (!(d > 0.0)) return -1;
        inv = 1.0 / d; invd[j] = inv;
        DXA3_N(dxa3_row_scale)(f, Rj, inv, (j + 1) & ~3, S);
        for (i = j + 1; i < m; i++) DXA3_N(dxa3_row_sub)(R + (size_t)i * S, Rj, f[i], i & ~3, S);
    }
    for (i = 0; i < m; i++) y[i] = R[(size_t)i * S + m];
    for (i = m - 1; i >= 0; i--) {
        const double wi = y[i] * invd[i];
        w[i] = wi;
        for (k = 0; k < i; k++) y[k] -= R[(size_t)k * S + i] * wi;
    }
    for (i = 0; i < m; i++) if (!isfinite(w[i])) return -1;
    return 0;
}
/* the two sizes of the default settings (12 own lags; 12 + 4 links) get loops of constant length */
DXA3_TGT DXA3_NOINLINE int DXA3_N(dxa3_solve)(const double *A, const double *b, int m, double ridge, double *w)
{
    if (m == 12) return DXA3_N(dxa3_solve_any)(A, b, 12, ridge, w);
    if (m == 16) return DXA3_N(dxa3_solve_any)(A, b, 16, ridge, w);
    return DXA3_N(dxa3_solve_any)(A, b, m, ridge, w);
}
DXA3_TGT DXA3_NOINLINE void DXA3_N(dxa3_refresh)(Dxa3Chan *s, const Dxa3Par *p)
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
    if (DXA3_N(dxa3_solve)(A, b, m, (double)p->ridge, wn) == 0) memcpy(s->w, wn, (size_t)m * 8);
}

/*
 * Code n samples of one channel. x: samples (input when encoding, output when decoding); e_out: residuals out
 * (before the repeat stage), which channel c+1 reads; with the repeat stage e_out must point into the residuals of
 * the whole packet (the stage reads back from it). xn/en: channel c-1's samples and residuals for the same n samples
 * (NULL for channel 0); xn_prev/en_prev: its last value/residual before this block.
 * mode 0: decode. mode 1: encode (no repeat stage). mode 3: first pass of a repeat-stage encode: prediction only,
 * residuals to e_out, nothing coded; returns 1 if a residual does not fit 32 bits (the caller then encodes the
 * packet without the stage). Returns 0, or -1 on bad data.
 * The sizes are constants in the specialised entry points below.
 */
DXA3_TGT DXA3_INLINE int DXA3_N(dxa3_block_core)(Dxa3Chan *s, const Dxa3Par *p, Dxa3RC *rcp, int32_t *x, int32_t *e_out, int n,
                                const int32_t *xn, const int32_t *en, int32_t xn_prev, int32_t en_prev, const int mode,
                                const int K, const int n2, const int n3, const int nb, const int rp)
{
    const int KP = K + 1, B = p->B; const double lam = p->lam;
    Dxa3Slide hx = s->hx; Dxa3Nlms f2 = s->f2, f3 = s->f3;
    double *const ring = s->ring; int rpos = s->rpos, cur = s->cur;
    double t10 = s->t1[0], t11 = s->t1[1], UU[16];
    int64_t sfi = s->sfi, s8i = s->s8i, eprev = s->eprev; int left = B - (int)(s->tcount % B);
    int rl = s->rl, rg0 = s->rg[0], rg1 = s->rg[1], rg2 = s->rg[2], rleft = (int)((DXA3_RB - s->tcount % DXA3_RB) % DXA3_RB);
    Dxa3RC rc; int t, ret = 0;
    f2.n = n2; f3.n = n3;
    if (rcp) rc = *rcp; else memset(&rc, 0, sizeof(rc));
    memcpy(UU, s->UU, sizeof(UU));
    for (t = 0; t < n; t++) {
        const double *h = hx.b + hx.pos, *w = s->w;
        double u0 = 0, u1 = 0, u2 = 0, u3 = 0, p1, p2, p3, pt, prd, xv, e1, e2, e3;
        int64_t e, eL = 0; int i;
        p1 = DXA3_N(dxa3_rest)(w, h, K);
        if (nb) {
            u0 = xn[t]; u1 = t ? xn[t - 1] : xn_prev; u2 = en[t]; u3 = t ? en[t - 1] : en_prev;
            p1 += w[K] * u0; p1 += w[K + 1] * u1; p1 += w[K + 2] * u2; p1 += w[K + 3] * u3;
            eL = en[t];
        }
        p1 += w[0] * h[0];
        p2 = DXA3_N(dxa3_nlms_pred)(&f2); p3 = DXA3_N(dxa3_nlms_pred)(&f3);
        pt = (p1 + p2) + p3;
        if (!(pt < 2147483647.0)) pt = 2147483647.0;
        if (!(pt > -2147483648.0)) pt = -2147483648.0;
        prd = (pt + DXA3_MAGIC) - DXA3_MAGIC;
        if (mode == 3) {
            e = (int64_t)x[t] - (int64_t)prd; xv = (double)x[t];
            ret |= e != (int32_t)e;
            e_out[t] = (int32_t)e;
        } else {
            int kk, ctx; uint64_t a; int64_t r, pp = 0;
            if (rp) {
                if (rleft == 0) {
                    int g[3];
                    if (dxa3_rep_read(&rc, s->tcount + t, &rl, g) < 0) { ret = -1; break; }
                    rg0 = g[0]; rg1 = g[1]; rg2 = g[2]; rleft = DXA3_RB;
                }
                rleft--;
                if (rl) pp = dxa3_rep_pred(e_out + t, rl, rg0, rg1, rg2);
            }
            ctx = dxa3_ctx(sfi, s8i, (uint64_t)(eL < 0 ? -eL : eL) + (uint64_t)(eprev < 0 ? -eprev : eprev), &kk);
            if (mode == 1) { e = (int64_t)x[t] - (int64_t)prd; r = e; dxa3_enc(&rc, &s->tab[ctx], kk, e); xv = (double)x[t]; }
            else {
                r = dxa3_dec(&rc, &s->tab[ctx], kk);
                e = r + pp;
                xv = prd + (double)e;
                if (!(xv <= 2147483647.0 && xv >= -2147483648.0)) { ret = -1; break; }
                x[t] = (int32_t)xv;
            }
            e_out[t] = (int32_t)e; eprev = e;
            a = (uint64_t)(r < 0 ? -r : r);
            sfi = dxa3_mean(sfi, a, 3); s8i = dxa3_mean(s8i, a, 8);
        }
        e1 = xv - p1; e2 = e1 - p2; e3 = e2 - p3;
        DXA3_N(dxa3_nlms_update)(&f2, e2, e1);
        DXA3_N(dxa3_nlms_update)(&f3, e3, e2);
        {
            const double *ro = ring + (size_t)rpos * KP;
            const int np = rpos + 1 == KP ? 0 : rpos + 1;
            double *rn = ring + (size_t)np * KP;
            rn[0] = lam * ro[0] + xv * xv;
            DXA3_N(dxa3_decay_add)(rn + 1, ro + 1, h, lam, xv, 4, K);
            rpos = np;
        }
        if (nb) {
            double *yo = s->cy[cur], *yn = s->cy[cur ^ 1], *eo = s->ce[cur], *enw = s->ce[cur ^ 1];
            const double u[4] = { u0, u1, u2, u3 }; int j;
            yn[0] = lam * yo[0] + u0 * xv; enw[0] = lam * eo[0] + u2 * xv;
            DXA3_N(dxa3_decay_add)(yn + 1, yo + 1, h, lam, u0, 4, K);
            DXA3_N(dxa3_decay_add)(enw + 1, eo + 1, h, lam, u2, 4, K);
            cur ^= 1;
            t10 = lam * t10 + xv * u1; t11 = lam * t11 + xv * u3;
            for (i = 0; i < 4; i++) for (j = 0; j <= i; j++) UU[i * 4 + j] = lam * UU[i * 4 + j] + u[i] * u[j];
        }
        DXA3_N(dxa3_push)(&hx, xv);
        if (--left == 0) {
            s->rpos = rpos; s->cur = cur; s->t1[0] = t10; s->t1[1] = t11; memcpy(s->UU, UU, sizeof(UU));
            DXA3_N(dxa3_refresh)(s, p);
            left = B;
        }
    }
    s->tcount += t;
    s->hx = hx; s->f2 = f2; s->f3 = f3;
    s->rpos = rpos; s->cur = cur; s->t1[0] = t10; s->t1[1] = t11; memcpy(s->UU, UU, sizeof(UU));
    s->sfi = sfi; s->s8i = s8i; s->eprev = eprev;
    s->rl = rl; s->rg[0] = rg0; s->rg[1] = rg1; s->rg[2] = rg2;
    if (rcp) *rcp = rc;
    return ret;
}
#define DXA3_SPEC(name, mode, rp) \
DXA3_TGT DXA3_NOINLINE int name(Dxa3Chan *s, const Dxa3Par *p, Dxa3RC *rc, int32_t *x, int32_t *e_out, int n, \
                       const int32_t *xn, const int32_t *en, int32_t xn_prev, int32_t en_prev) \
{ \
    if (p->K == 12 && p->L3 == 32 && p->L2 == 0) \
        return s->nb ? DXA3_N(dxa3_block_core)(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 0, 32, 1, rp) \
                     : DXA3_N(dxa3_block_core)(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 0, 32, 0, rp); \
    if (p->K == 12 && p->L3 == 32 && p->L2 == 256) \
        return s->nb ? DXA3_N(dxa3_block_core)(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 256, 32, 1, rp) \
                     : DXA3_N(dxa3_block_core)(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 256, 32, 0, rp); \
    return DXA3_N(dxa3_block_core)(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, p->K, p->L2, p->L3, s->nb, rp); \
}
DXA3_SPEC(DXA3_N(dxa3_decode_block), 0, 0)
DXA3_SPEC(DXA3_N(dxa3_decode_block_rep), 0, 1)
DXA3_SPEC(DXA3_N(dxa3_encode_block), 1, 0)
DXA3_SPEC(DXA3_N(dxa3_predict_block), 3, 0)

#undef DXA3_SPEC
#if DXA3_VEC
#undef dxa3_ld
#undef dxa3_st
#undef dxa3_set1
#endif
#undef DXA3_W
#undef DXA3_SUF
#undef DXA3_TGT
