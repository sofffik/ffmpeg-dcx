/* build: python -m ziglang cc -O2 -ffp-contract=off -I../../.. -I. v3lab.c -o v3lab.exe
 * run:   v3lab clip.y4m frames format slices MB rate_cap search  (e.g. 6 1 8 1 7 1) */
/* dcxv version-3 coder prototype: same prediction, block modes, motion vectors and contexts as version 2; only the
 * residual binarization changes. Per residual: a size class t (0 = zero, else 1 + floor(log2 |e|)) as ONE adaptive
 * 12-way symbol, the sign as an adaptive bit, the top MB mantissa bits as adaptive bits, the rest raw into a separate
 * bit stream (read without waiting for the range coder).
 * Reports: size vs version 2 (same decisions), bit-exact decode, single-thread decode cycles vs version 2 (in-process,
 * alternating per frame, cycles of this thread only).
 * usage: v3lab clip.y4m frames format slices MB rate_cap search   (search: 0 linear, 1 divide + count) */
#include <stdio.h>
#include <windows.h>
#include "lib/dcx.c"

#define V3NT 11                  /* classes of nonzero residuals: t-1 = floor(log2 |e|) */
#define V3W 16
#define V3TOT 32768
#define V3CT (V3TOT - V3NT - 1)           /* stored CDF total; effective CDF c[i] + i <= 32766, so every symbol keeps freq >= 1 */
static int MB = 1, RCAP = 7, SEARCH = 1;

typedef struct V3Cdf { int16_t c[V3W]; uint8_t n; } V3Cdf;   /* c[0] = 0, c[1..NT-1], c[NT..15] = CT */
typedef struct V3Model { DcxvSt *st; V3Cdf *cdf; DcxvSt ms[9], mv[2]; } V3Model;
typedef struct V3Coder {
    DcxCoder rc;
    uint64_t acc; int nb; DcxBuf *raw;            /* raw bits, LSB first */
    const uint8_t *rp, *rend;
} V3Coder;

static int v3_model_alloc(V3Model *m) { m->st = malloc(sizeof(DcxvSt) * DCXV_NCTX); m->cdf = malloc(sizeof(V3Cdf) * DCXV_NCTX); return m->st && m->cdf ? 0 : -1; }
static void v3_model_free(V3Model *m) { free(m->st); free(m->cdf); }
static void v3_model_reset(V3Model *m)
{
    int i, j;
    for (i = 0; i < DCXV_NCTX; i++) {
        dcxv_st_reset(&m->st[i]);
        m->cdf[i].c[0] = 0;
        for (j = 1; j < V3W; j++) m->cdf[i].c[j] = (int16_t)(j < V3NT ? V3CT - (V3CT >> j) : 32767 - j);  /* geometric start; padding lanes: c + i = 32767, never counted */
        m->cdf[i].n = 0;
    }
    for (i = 0; i < 9; i++) dcxv_st_reset(&m->ms[i]);
    for (i = 0; i < 2; i++) dcxv_st_reset(&m->mv[i]);
}

static inline void raw_put(V3Coder *c, uint32_t v, int k)
{
    c->acc |= (uint64_t)v << c->nb; c->nb += k;
    while (c->nb >= 8) { dcx_put(c->raw, (uint8_t)c->acc); c->acc >>= 8; c->nb -= 8; }
}
static inline void raw_flush(V3Coder *c) { if (c->nb > 0) dcx_put(c->raw, (uint8_t)c->acc); c->acc = 0; c->nb = 0; }
static inline uint32_t raw_get(V3Coder *c, int k)
{
    uint32_t v;
    if (c->nb < k) while (c->nb <= 56) { c->acc |= (uint64_t)(c->rp < c->rend ? *c->rp++ : 0) << c->nb; c->nb += 8; }
    v = (uint32_t)(c->acc & ((1u << k) - 1)); c->acc >>= k; c->nb -= k;
    return v;
}

static const int16_t v3_idx[V3W] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
static const int16_t v3_live[V3W] = { 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0, 0 };   /* lanes 1..NT-1 adapt */
static inline void v3_adapt(V3Cdf *f, int s)
{
    int n = f->n, k = n < 1 ? 1 : n < 3 ? 2 : n < 7 ? 3 : n < 15 ? 4 : n < 31 ? 5 : n < 63 ? 6 : 7, i;
    if (k > RCAP) k = RCAP;
    for (i = 0; i < V3W; i++) {                       /* 16 lanes of int16: one SIMD step; lanes 0 and >= NT stay fixed */
        int16_t t = v3_idx[i] > s ? (int16_t)V3CT : 0, v = f->c[i];
        f->c[i] = (int16_t)(v + ((int16_t)((int16_t)(t - v) >> k) & v3_live[i]));
    }
    if (n < 255) f->n = (uint8_t)(n + 1);
}

/* one 12-way symbol; effective cumulative E[i] = c[i] + i, E[NT] = 32768 (the last symbol takes the rounding rest) */
DCX_INLINE int v3_token(DcxCoder *c, V3Cdf *f, int t, const int enc)
{
    uint32_t r = c->range >> 15, lo, hi;
    int s;
    if (enc) {
        s = t;
        lo = r * (uint32_t)(f->c[s] + s);
        hi = s == V3NT - 1 ? c->range : r * (uint32_t)(f->c[s + 1] + s + 1);
        c->low += lo; c->range = hi - lo;
        while (c->range < (1u << 24)) { c->range <<= 8; dcx_shift_low(c); }
    } else {
        if (SEARCH == 0) {
            s = 0;
            while (s < V3NT - 1 && c->code >= r * (uint32_t)(f->c[s + 1] + s + 1)) s++;
        } else {
            uint32_t q = c->code / r;
            int16_t qq = (int16_t)(q > 32766 ? 32766 : q);
            int i;
            s = 0;
            for (i = 1; i < V3W; i++) s += (int16_t)(f->c[i] + v3_idx[i]) <= qq;
        }
        lo = r * (uint32_t)(f->c[s] + s);
        hi = s == V3NT - 1 ? c->range : r * (uint32_t)(f->c[s + 1] + s + 1);
        c->code -= lo; c->range = hi - lo;
        while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | dcx_next(c); }
    }
    v3_adapt(f, s);
    return s;
}

/* residual e (already sign-folded by the context): class, sign, mantissa */
DCX_INLINE int v3_res(V3Coder *c, V3Model *m, int ctx, int e, const int enc)
{
    int a = enc ? (e < 0 ? -e : e) : 0, t = enc ? (a ? dcx_bitlen((uint64_t)a) : 0) : 0, nm, i, neg, v;
    DcxvSt *s = &m->st[ctx];
    if (dcxv_bit(&c->rc, s, 0, enc ? (e == 0) : 0, enc)) return 0;
    t = 1 + v3_token(&c->rc, &m->cdf[ctx], t - 1, enc);
    nm = t - 1;                                       /* mantissa bits below the leading 1 */
    v = 1;
    for (i = nm - 1; i >= 0 && i >= nm - MB; i--)     /* top MB mantissa bits: adaptive, by class and position */
        v = (v << 1) | dcxv_bit(&c->rc, s, 22 + (nm - 1 - i < 2 ? (t < 5 ? t : 5) * 2 - 2 + (nm - 1 - i) : 9), enc ? (a >> i) & 1 : 0, enc);
    if (i >= 0) {                                     /* the rest raw */
        int k = i + 1;
        if (enc) raw_put(c, (uint32_t)a & ((1u << k) - 1), k);
        else v = (v << k) | (int)raw_get(c, k);
    }
    neg = dcxv_bit(&c->rc, s, 11 + (t - 1 < 10 ? t - 1 : 10), enc ? (e < 0) : 0, enc);
    return neg ? -v : v;
}

/* 8-bit and 10-bit instances */
#define V3P uint8_t
#define V3PMAX 255
#define V3PHALF 128
#define V3Q11 dcxv_q11
#define V3Q5 dcxv_q5
#define V3REF DcxvRef
#define V3NBRS dcxv_nbrs
#define V3MVPRED dcxv_mvpred
#define V3PATCH dcxv_patch
#define V3NAME v3_code_plane
#include "v3_plane.h"
#undef V3P
#undef V3PMAX
#undef V3PHALF
#undef V3Q11
#undef V3Q5
#undef V3REF
#undef V3NBRS
#undef V3MVPRED
#undef V3PATCH
#undef V3NAME
#define V3P uint16_t
#define V3PMAX 1023
#define V3PHALF 512
#define V3Q11 dcxv_q11_10
#define V3Q5 dcxv_q5_10
#define V3REF DcxvRef_10
#define V3NBRS dcxv_nbrs_10
#define V3MVPRED dcxv_mvpred_10
#define V3PATCH dcxv_patch_10
#define V3NAME v3_code_plane_10
#include "v3_plane.h"

typedef struct V3Slice { V3Model m[3]; uint8_t *modes[3]; int8_t *mvx[3], *mvy[3]; } V3Slice;

static void v3_slice_plane(V3Coder *c, V3Slice *s, SliceState *ss, const Layout *L, int i, int p, void *cur, const void *ref, int enc)
{
    int bw = (L->pw[p] + DCXV_BS - 1) / DCXV_BS;
    if (L->bits == 10) {
        DcxvRef_10 r;
        if (ref) { r.Q = ref; r.qs = L->pw[p]; r.w = L->pw[p]; r.h = L->ph[p]; r.mvx = ss[i].mvx[p]; r.mvy = ss[i].mvy[p]; r.bw = bw; r.y0 = L->y0[i][p]; }
        v3_code_plane_10(c, &s[i].m[p], cur, L->pw[p], L->pw[p], L->y0[i][p], L->y1[i][p], ref ? &r : NULL, ss[i].modes[p], enc);
    } else {
        DcxvRef r;
        if (ref) { r.Q = ref; r.qs = L->pw[p]; r.w = L->pw[p]; r.h = L->ph[p]; r.mvx = ss[i].mvx[p]; r.mvy = ss[i].mvy[p]; r.bw = bw; r.y0 = L->y0[i][p]; }
        v3_code_plane(c, &s[i].m[p], cur, L->pw[p], L->pw[p], L->y0[i][p], L->y1[i][p], ref ? &r : NULL, ss[i].modes[p], enc);
    }
    (void)s;
}

static unsigned long long cyc(void) { ULONG64 c; QueryThreadCycleTime(GetCurrentThread(), &c); return c; }

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    int nf = atoi(argv[2]), fmt = atoi(argv[3]), ns = atoi(argv[4]), i, j, p, bad = 0;
    char hdr[512];
    Layout L;
    SliceState se[MAXS], sd[MAXS];
    V3Slice ve[MAXS], vd[MAXS];
    void *ecur[3], *eprev[3], *dcur[3], *dprev[3];
    size_t v2tot = 0, v3tot = 0, v3raw = 0;
    unsigned long long c2 = 0, c3 = 0;
    MB = atoi(argv[5]); RCAP = atoi(argv[6]); SEARCH = atoi(argv[7]);
    if (!f || !fgets(hdr, 512, f)) return 1;
    int w = atoi(strstr(hdr, " W") + 2), h = atoi(strstr(hdr, " H") + 2), bps = fmt >= 5 ? 2 : 1;
    size_t ys = (size_t)w * h * bps, cs = (size_t)((w + 1) / 2) * ((h + 1) / 2) * bps, fs = ys + 2 * cs;
    uint8_t *raw = malloc(fs), *out = malloc(fs), **pk2 = malloc(nf * sizeof *pk2), **pk3 = malloc(nf * sizeof *pk3);
    size_t *pn2 = malloc(nf * sizeof *pn2), *pn3 = malloc(nf * sizeof *pn3), *praw = malloc(nf * sizeof *praw * MAXS), *prc = malloc(nf * sizeof *prc * MAXS);
    uint8_t **frames = malloc(nf * sizeof *frames);
    DcxvEncoder *e2 = dcxv_encoder_create(w, h, fmt, 250, ns, 0);
    memset(se, 0, sizeof se); memset(sd, 0, sizeof sd); memset(ve, 0, sizeof ve); memset(vd, 0, sizeof vd);
    layout(&L, w, h, fmt, ns);
    slices_alloc(se, &L); slices_alloc(sd, &L); frames_alloc(ecur, &L); frames_alloc(eprev, &L); frames_alloc(dcur, &L); frames_alloc(dprev, &L);
    for (i = 0; i < L.ns; i++) for (p = 0; p < L.planes; p++) { v3_model_alloc(&ve[i].m[p]); v3_model_alloc(&vd[i].m[p]); }
    /* encode: version 2 (libdcx) and version 3 with the same decisions */
    for (j = 0; j < nf; j++) {
        char l[64];
        if (!fgets(l, 64, f) || fread(raw, 1, fs, f) != fs) { nf = j; break; }
        frames[j] = malloc(fs); memcpy(frames[j], raw, fs);
        const void *pl[3] = { raw, raw + ys, raw + ys + cs };
        ptrdiff_t st[3] = { w * bps, (w + 1) / 2 * bps, (w + 1) / 2 * bps };
        int key = j % 250 == 0, kk;
        uint8_t *o;
        dcxv_encode(e2, pl, st, &o, &pn2[j], &kk); pk2[j] = o; v2tot += pn2[j];
        copy_in(ecur, pl, st, &L);
        {
            DcxBuf rb[MAXS], wb[MAXS]; size_t tot = 4; uint8_t *q;
            memset(rb, 0, sizeof rb); memset(wb, 0, sizeof wb);
            for (i = 0; i < L.ns; i++) {
                V3Coder c; memset(&c, 0, sizeof c);
                if (!key) for (p = 0; p < L.planes; p++) search_slice_plane(se, &L, i, p, ecur[p], eprev[p], 0);
                dcx_enc_init(&c.rc, &rb[i]); c.raw = &wb[i];
                for (p = 0; p < L.planes; p++) { if (key) v3_model_reset(&ve[i].m[p]); v3_slice_plane(&c, ve, se, &L, i, p, ecur[p], key ? NULL : eprev[p], 1); }
                dcx_enc_flush(&c.rc); raw_flush(&c);
                tot += 8 + rb[i].n + wb[i].n; v3raw += wb[i].n;
            }
            pk3[j] = q = malloc(tot); pn3[j] = tot; v3tot += tot;
            q[0] = (uint8_t)key; q[1] = 3; q[2] = (uint8_t)fmt; q[3] = (uint8_t)L.ns; q += 4;
            for (i = 0; i < L.ns; i++) {
                memcpy(q, &rb[i].n, 4); memcpy(q + 4, &wb[i].n, 4); q += 8;
                memcpy(q, rb[i].d, rb[i].n); q += rb[i].n; memcpy(q, wb[i].d, wb[i].n); q += wb[i].n;
                free(rb[i].d); free(wb[i].d);
            }
        }
        for (p = 0; p < L.planes; p++) { void *t = eprev[p]; eprev[p] = ecur[p]; ecur[p] = t; }
    }
    /* decode both, alternating per frame */
    {
        DcxvDecoder *d2 = dcxv_decoder_create(w, h);
        dcxv_decoder_set_threads(d2, 1);
        for (j = 0; j < nf; j++) {
            int k;
            for (k = 0; k < 2; k++) {
                int which = (j & 1) ^ k;
                unsigned long long t0 = cyc();
                if (which == 0) {
                    void *po[3] = { out, out + ys, out + ys + cs };
                    ptrdiff_t st[3] = { w * bps, (w + 1) / 2 * bps, (w + 1) / 2 * bps };
                    int ff;
                    dcxv_decode(d2, pk2[j], pn2[j], po, st, &ff);
                    c2 += cyc() - t0;
                    if (memcmp(out, frames[j], fs)) { bad++; printf("v2 mismatch frame %d\n", j); }
                } else {
                    const uint8_t *b = pk3[j] + 4; int key = pk3[j][0] & 1;
                    for (i = 0; i < L.ns; i++) {
                        uint32_t nr, nw; V3Coder c; memset(&c, 0, sizeof c);
                        memcpy(&nr, b, 4); memcpy(&nw, b + 4, 4); b += 8;
                        dcx_dec_init(&c.rc, b, nr); c.rp = b + nr; c.rend = b + nr + nw; b += nr + nw;
                        for (p = 0; p < L.planes; p++) { if (key) v3_model_reset(&vd[i].m[p]); v3_slice_plane(&c, vd, sd, &L, i, p, dcur[p], key ? NULL : dprev[p], 0); }
                    }
                    for (p = 0; p < L.planes; p++) { void *t = dprev[p]; dprev[p] = dcur[p]; dcur[p] = t; }
                    c3 += cyc() - t0;
                    {   /* compare (outside the timing would be fairer; the copy-out of v2 is inside its timing too) */
                        size_t off = 0;
                        for (p = 0; p < L.planes; p++) { size_t n = (size_t)L.pw[p] * L.ph[p] * bps; if (memcmp(dprev[p], frames[j] + off, n)) { bad++; printf("v3 mismatch frame %d plane %d\n", j, p); } off += n; }
                    }
                }
            }
        }
    }
    printf("%-14s MB=%d cap=%d search=%d | v2 %zu B, v3 %zu B (%+.2f %%, raw stream %.1f %% of v3) | %s | decode 1 thread: v2 %.0f, v3 %.0f Mcycles/frame -> v3 %.2fx faster\n",
           strrchr(argv[1], '/') ? strrchr(argv[1], '/') + 1 : argv[1], MB, RCAP, SEARCH, v2tot, v3tot, 100.0 * ((double)v3tot / v2tot - 1),
           100.0 * v3raw / v3tot, bad ? "NOT EXACT" : "both exact", c2 / 1e6 / nf, c3 / 1e6 / nf, (double)c2 / c3);
    return bad != 0;
}
