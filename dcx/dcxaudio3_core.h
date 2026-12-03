/*
 * dcxa core, bitstream version 3: the predictor of version 2 with its arithmetic re-ordered for speed, a 64-bit
 * rANS residual coder with integer contexts, an absolute ridge floor in the least-squares solve, and an optional
 * repeat stage (a 3-tap prediction of the residual from the residual one lag back in the same packet).
 *
 * Copyright (c) 2026 Sofia Budman
 *
 * Dual-licensed. You may redistribute and/or modify this file under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 2 of the License or
 * (at your option) any later version; OR under a commercial license from the author. See LICENSE.md.
 *
 * What differs from version 2 (dcxaudio_core.h), and why:
 *   predictor  same model. The newest history term is added last, the filter update is applied one step late with
 *              a correction term, the gain uses a reciprocal, rounding is by a magic constant: each shortens the
 *              chain of operations between one sample and the next. Loops run four doubles at a time, element-wise,
 *              so SSE2, AVX2, NEON and plain scalar code give the same bytes. Every running value of the per-sample
 *              loop is a local variable (a store to an array of doubles makes the compiler reload doubles kept in
 *              a structure).
 *   solve      root-free elimination on the upper triangle (no square root). The diagonal gets
 *              1e-9 * mean diagonal + ridge. The absolute ridge keeps the weights finite after long exact digital
 *              silence, where the relative term alone goes to zero.
 *   coder      scale and context are 16.16 integers; modelled symbols go through 64-bit rANS (the decoder has no
 *              division; the encoder writes the stream backwards at the end of the packet); a symbol is found by
 *              counting table bounds; raw bits are read with one load.
 *   decoder    a packet is rejected only when a reconstructed sample leaves the 32-bit range (version-2 lab code
 *              also rejected large residuals that its own encoder could write).
 * FMA contraction is switched off as in dcxaudio_core.h; dxa_fp_unfused() guards a build that fused anyway.
 * Self-contained (libc + libm); every name is prefixed dxa3_.
 */
#ifndef DCXAUDIO3_CORE_H
#define DCXAUDIO3_CORE_H

#include "dcxaudio_core.h"

#if defined(__clang__)
#pragma float_control(push)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

#if defined(__GNUC__)
#define DXA3_INLINE static inline __attribute__((always_inline))
#define DXA3_NOINLINE static __attribute__((noinline))
#define DXA3_UNUSED __attribute__((unused))          /* used by the encoder only or by the decoder only */
#define DXA3_UNLIKELY(x) __builtin_expect(!!(x), 0)
static inline int dxa3_log2(uint64_t v) { return 63 - __builtin_clzll(v); }       /* v > 0 */
#else
#define DXA3_INLINE static inline
#define DXA3_NOINLINE static
#define DXA3_UNUSED
#define DXA3_UNLIKELY(x) (x)
static inline int dxa3_log2(uint64_t v) { int n = 0; while (v >>= 1) n++; return n; }
#endif
/* vector code needs the GNU vector extension; DXA3_SCALAR forces the plain loops (same bytes, used by the tests) */
#if defined(__GNUC__) && !defined(DXA3_SCALAR)
#define DXA3_VEC 1
#else
#define DXA3_VEC 0
#endif

static inline uint32_t dxa3_rl32(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline uint64_t dxa3_rb64(const uint8_t *p)
{
    return ((uint64_t)p[0] << 56) | ((uint64_t)p[1] << 48) | ((uint64_t)p[2] << 40) | ((uint64_t)p[3] << 32) |
           ((uint64_t)p[4] << 24) | ((uint64_t)p[5] << 16) | ((uint64_t)p[6] << 8) | p[7];
}

/* ================================ coder ================================ */
#define DXA3_L ((uint64_t)1 << 31)
#define DXA3_FB 16                                   /* fraction bits of the running means */
#define DXA3_RB 4096                                 /* repeat stage: samples per block */
#define DXA3_LAGBITS 20                              /* repeat stage: bits of a lag (a packet has at most 2^20 samples) */
#define DXA3_MAXMAG 36                               /* a coded value has fewer than this many bits */

/* 512 bytes, so a context is found by a shift. ub: upper bound of each symbol (0x7FFF beyond the alphabet) */
typedef struct Dxa3Table { uint16_t ub[64], start[DXA_NS], freq[DXA_NS], cnt[DXA_NS], since, pad[41]; } Dxa3Table;

static void dxa3_rebuild(Dxa3Table *t)
{
    uint64_t tot = 0; int i, s = 0, best = 0; uint32_t f[DXA_NS], used = 0;
    for (i = 0; i < DXA_NS; i++) tot += t->cnt[i];
    { const uint64_t rcp = ((uint64_t)(DXA_TOT - DXA_NS) << 32) / (tot ? tot : 1);
      for (i = 0; i < DXA_NS; i++) { f[i] = 1 + (uint32_t)((t->cnt[i] * rcp) >> 32); used += f[i]; } }
    for (i = 1; i < DXA_NS; i++) if (f[i] > f[best]) best = i;
    f[best] += DXA_TOT - used;
    for (i = 0; i < DXA_NS; i++) { t->freq[i] = (uint16_t)f[i]; t->start[i] = (uint16_t)s; s += f[i]; if (i < DXA_NS - 1) t->ub[i] = (uint16_t)s; }
    for (i = DXA_NS - 1; i < 64; i++) t->ub[i] = 0x7FFF;
    for (i = 0; i < DXA_NS; i++) t->cnt[i] = (uint16_t)((t->cnt[i] + 1) >> 1);
    t->since = 0;
}
static void dxa3_tables_init(Dxa3Table *t, int n)
{
    int i, k;
    for (k = 0; k < n; k++) {
        for (i = 0; i < DXA_NS; i++) t[k].cnt[i] = dxa_default_cnt[k][i];
        dxa3_rebuild(&t[k]);
    }
}

typedef struct Dxa3RC {
    uint32_t *sym; size_t ns, scap; DxaBuf *out, *bout; uint64_t bacc; int bn, err;        /* encoder */
    uint64_t x; const uint8_t *p, *end, *bp; uint64_t bitpos, bitend;                        /* decoder */
} Dxa3RC;

/* ---- encoder ---- */
static inline void dxa3_enc_init(Dxa3RC *c, DxaBuf *out, DxaBuf *bout)
{
    uint32_t *keep = c->sym; size_t cap = c->scap;
    memset(c, 0, sizeof(*c)); c->sym = keep; c->scap = cap; c->out = out; c->bout = bout;
}
static inline void dxa3_enc_sym(Dxa3RC *c, Dxa3Table *t, int s)
{
    if (DXA3_UNLIKELY(c->ns == c->scap)) {
        size_t nc = c->scap ? c->scap * 2 : 131072; uint32_t *nd = (uint32_t *)realloc(c->sym, nc * 4);
        if (!nd) { c->err = 1; return; }
        c->sym = nd; c->scap = nc;
    }
    c->sym[c->ns++] = ((uint32_t)t->start[s] << 16) | t->freq[s];
    t->cnt[s] += 2; if (++t->since >= DXA_REBUILD) dxa3_rebuild(t);
}
static inline void dxa3_wbits32(Dxa3RC *c, uint32_t v, int nb)       /* nb 1..32, MSB first */
{
    c->bacc = (c->bacc << nb) | v; c->bn += nb;
    while (c->bn >= 8) { c->bn -= 8; dxa_put(c->bout, (uint8_t)(c->bacc >> c->bn)); }
}
static inline void dxa3_wbits(Dxa3RC *c, uint64_t v, int nb)
{
    while (nb > 32) { nb -= 32; dxa3_wbits32(c, (uint32_t)(v >> nb), 32); }
    if (nb > 0) dxa3_wbits32(c, (uint32_t)(v & (((uint64_t)1 << nb) - 1)), nb);
}
/* end of packet: the rANS stream (8-byte state, then 32-bit words in the order the decoder reads them) and the bit tail */
DXA3_UNUSED static void dxa3_enc_finish(Dxa3RC *c)
{
    uint64_t x = DXA3_L; size_t i, nw = 0; uint32_t *wv = (uint32_t *)malloc((c->ns + 4) * 4);
    int k;
    if (!wv) { c->err = 1; return; }
    for (i = c->ns; i-- > 0;) {
        uint32_t fc = c->sym[i], freq = fc & 0xFFFF, start = fc >> 16;
        uint64_t xmax = ((DXA3_L >> DXA_TB) << 32) * freq;
        if (x >= xmax) { wv[nw++] = (uint32_t)x; x >>= 32; }
        x = ((x / freq) << DXA_TB) + (x % freq) + start;
    }
    for (k = 0; k < 8; k++) dxa_put(c->out, (uint8_t)(x >> (8 * k)));
    for (i = nw; i-- > 0;) for (k = 0; k < 4; k++) dxa_put(c->out, (uint8_t)(wv[i] >> (8 * k)));
    free(wv);
    if (c->bn) dxa_put(c->bout, (uint8_t)(c->bacc << (8 - c->bn)));
    c->bn = 0; c->ns = 0;
}

/* ---- decoder (both buffers must have 8 readable bytes after their end) ---- */
static inline void dxa3_dec_init(Dxa3RC *c, const uint8_t *b, size_t n, const uint8_t *bb, size_t bn)
{
    uint32_t *keep = c->sym; size_t cap = c->scap; int k;
    memset(c, 0, sizeof(*c)); c->sym = keep; c->scap = cap;
    c->p = b; c->end = b + n; c->bp = bb; c->bitend = (uint64_t)bn * 8;
    if (n < 8) { c->err = 1; c->x = DXA3_L; c->p = c->end; return; }
    for (k = 0; k < 8; k++) c->x |= (uint64_t)b[k] << (8 * k);
    c->p = b + 8;
}
/* number of bounds <= slot = the symbol whose range holds slot (ub[63] is never <= slot) */
#if defined(__SSE2__) && !defined(DXA3_SCALAR)
#include <emmintrin.h>
static inline int dxa3_find(const uint16_t *ub, uint32_t slot)
{
    const __m128i sv = _mm_set1_epi16((short)(slot + 1));
    const __m128i a = _mm_packs_epi16(_mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub))), _mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub + 8))));
    const __m128i b = _mm_packs_epi16(_mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub + 16))), _mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub + 24))));
    const __m128i c = _mm_packs_epi16(_mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub + 32))), _mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub + 40))));
    const __m128i d = _mm_packs_epi16(_mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub + 48))), _mm_cmpgt_epi16(sv, _mm_loadu_si128((const __m128i *)(ub + 56))));
    const uint64_t m = (uint64_t)(uint32_t)_mm_movemask_epi8(a) | ((uint64_t)(uint32_t)_mm_movemask_epi8(b) << 16) |
                       ((uint64_t)(uint32_t)_mm_movemask_epi8(c) << 32) | ((uint64_t)(uint32_t)_mm_movemask_epi8(d) << 48);
    return __builtin_ctzll(~m);
}
#else
static inline int dxa3_find(const uint16_t *ub, uint32_t slot)
{
    int i, n = 0;
    for (i = 0; i < 64; i++) n += ub[i] <= slot;
    return n;
}
#endif
static inline int dxa3_dec_sym(Dxa3RC *c, Dxa3Table *t)
{
    const uint32_t slot = (uint32_t)c->x & (DXA_TOT - 1); const int s = dxa3_find(t->ub, slot); uint64_t x, nx; uint32_t w32; int need;
    x = (uint64_t)t->freq[s] * (c->x >> DXA_TB) + slot - t->start[s];
    w32 = dxa3_rl32(c->p);
    need = x < DXA3_L;
    nx = (x << 32) | w32;
    c->x = need ? nx : x;
    c->p += need ? 4 : 0;
    if (DXA3_UNLIKELY(c->p > c->end)) { c->p = c->end; c->err = 1; }
    t->cnt[s] += 2; if (++t->since >= DXA_REBUILD) dxa3_rebuild(t);
    return s;
}
static inline uint64_t dxa3_peek(const Dxa3RC *c, int nb)          /* next nb bits (0..56), MSB first, without advancing */
{
    uint64_t v = dxa3_rb64(c->bp + (c->bitpos >> 3));
    v <<= (c->bitpos & 7);
    return (v >> 1) >> (63 - nb);
}
static inline void dxa3_skip(Dxa3RC *c, int nb)
{
    c->bitpos += (uint64_t)nb;
    if (DXA3_UNLIKELY(c->bitpos > c->bitend)) { c->bitpos = c->bitend; c->err = 1; }
}

/* scale state -> context and shift. sfi, s8i: running means of |coded value| (rates 1/8 and 1/256) with DXA3_FB
   fraction bits; m = |residual of channel c-1 now| + |previous residual of this channel| */
static inline int dxa3_ctx(int64_t sfi, int64_t s8i, uint64_t m, int *kk)
{
    const uint64_t sci = (uint64_t)((sfi + s8i) >> 1) + 19661;             /* (sf + s8) / 2 + 0.3 */
    const int lg = dxa3_log2(sci);
    const int k = lg > DXA3_FB + 2 ? lg - (DXA3_FB + 2) : 0;
    const uint64_t b = sci >> (DXA3_FB + k), D = 2 * sci + ((uint64_t)1 << DXA3_FB), M = m << DXA3_FB;
    const int bk = b > 7 ? 7 : (int)b;
    *kk = k;
    return bk * 4 + (2 * M >= D) + (M >= D) + (M >= 2 * D);
}
static inline int64_t dxa3_mean(int64_t s, uint64_t a, int rate) { return s + ((((int64_t)a << DXA3_FB) - s) >> rate); }

static inline void dxa3_enc(Dxa3RC *c, Dxa3Table *t, int k, int64_t e)
{
    int64_t q = e >= 0 ? (e >> k) : -((-e) >> k);
    uint64_t lowbits = (uint64_t)(e >= 0 ? e : -e) & (((uint64_t)1 << k) - 1);
    if (q > DXA_QMAX || q < -DXA_QMAX) {
        uint64_t ex = (uint64_t)((q < 0 ? -q : q) - DXA_QMAX - 1); int nb = dxa_bitlen(ex + 1) - 1;
        dxa3_enc_sym(c, t, DXA_ESC);
        dxa3_wbits(c, ((uint64_t)(q < 0) << 6) | (uint64_t)nb, 7); dxa3_wbits(c, (ex + 1) & (((uint64_t)1 << nb) - 1), nb);
    } else
        dxa3_enc_sym(c, t, (int)(q + DXA_QMAX));
    if (k) { if (q == 0) dxa3_wbits(c, ((uint64_t)(e < 0) << k) | lowbits, k + 1); else dxa3_wbits(c, lowbits, k); }
}
/* any value the encoder can write has fewer than DXA3_MAXMAG bits; a larger one marks the stream as bad */
static inline int64_t dxa3_dec(Dxa3RC *c, Dxa3Table *t, int k)
{
    const int s = dxa3_dec_sym(c, t); int64_t q; int nb, neg; uint64_t v, mag;
    if (DXA3_UNLIKELY(s == DXA_ESC)) {
        int sn = (int)dxa3_peek(c, 7), n2 = sn & 63; uint64_t ex;
        dxa3_skip(c, 7);
        if (n2 > 40) { c->err = 1; n2 = 40; }
        ex = (((uint64_t)1 << n2) | dxa3_peek(c, n2)) - 1; dxa3_skip(c, n2);
        q = (int64_t)(ex + DXA_QMAX + 1); if (sn >> 6) q = -q;
    } else q = s - DXA_QMAX;
    nb = k ? k + (q == 0) : 0;
    v = dxa3_peek(c, nb); dxa3_skip(c, nb);
    neg = (q < 0) | (int)((v >> k) & 1);
    mag = ((uint64_t)(q < 0 ? -q : q) << k) | (v & (((uint64_t)1 << k) - 1));
    if (DXA3_UNLIKELY(mag >> DXA3_MAXMAG)) { c->err = 1; mag = 0; }
    return neg ? -(int64_t)mag : (int64_t)mag;
}

/* ================================ predictor ================================ */
typedef struct Dxa3Par { int K, B, L2, L3, ridge, flags; double lam, mu2, mu3; } Dxa3Par;
#define DXA3_FLAG_REPEAT 2                           /* header flags: bit 0 is reserved, bit 1 = repeat stage */

#define DXA3_MAGIC 6755399441055744.0        /* 1.5 * 2^52: (v + M) - M rounds v to the nearest integer for |v| < 2^51 */

/* The loop shapes of the predictor. Vector form: DXA3_W doubles per operation, 4 when the build has AVX and 2
   otherwise (SSE2, NEON); a wider vector type than the machine has makes gcc fall back to slow code. Scalar form: the
   same operations one by one. All of them work element by element, and the dot product keeps the same sixteen
   partial sums in every form, so the results are identical bit for bit. */
#if DXA3_VEC
#if defined(__AVX__)
#define DXA3_W 4
#else
#define DXA3_W 2
#endif
typedef double dxa3_vw __attribute__((vector_size(8 * DXA3_W), aligned(8), may_alias));
/* macros, not functions: a function that takes or returns a vector wider than the build's registers makes gcc warn
   about the calling convention */
#define dxa3_ld(p) (*(const dxa3_vw *)(p))
#define dxa3_st(p, v) (*(dxa3_vw *)(p) = (v))
#if DXA3_W == 4
#define dxa3_set1(v) ((dxa3_vw){ (v), (v), (v), (v) })
#else
#define dxa3_set1(v) ((dxa3_vw){ (v), (v) })
#endif
static inline double dxa3_dot(const double *a, const double *b, int n)
{
    int i = 0; double s0, v1, v2, v3;
#if DXA3_W == 4
    dxa3_vw a0 = { 0, 0, 0, 0 }, a1 = a0, a2 = a0, a3 = a0, v;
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
    dxa3_vw a0 = { 0, 0 }, b0 = a0, a1 = a0, b1 = a0, a2 = a0, b2 = a0, a3 = a0, b3 = a0, lo, hi;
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
static inline void dxa3_decay_add(double *y, const double *yo, const double *x, double lam, double c, int head, int n)
{
    const dxa3_vw l4 = dxa3_set1(lam), c4 = dxa3_set1(c); int i;
    if (head > n) head = n;
    for (i = 0; i < head; i++) y[i] = lam * yo[i] + c * x[i];
    for (; i + DXA3_W <= n; i += DXA3_W) dxa3_st(y + i, l4 * dxa3_ld(yo + i) + c4 * dxa3_ld(x + i));
    for (; i < n; i++) y[i] = lam * yo[i] + c * x[i];
}
/* w[i] += g * x[i] for i in [0, n); the first four as scalars (x there may still sit in the store buffer) */
static inline void dxa3_axpy(double *w, double g, const double *x, int n)
{
    const dxa3_vw g4 = dxa3_set1(g); int i;
    for (i = 0; i < 4 && i < n; i++) w[i] += g * x[i];
    for (; i + DXA3_W <= n; i += DXA3_W) dxa3_st(w + i, dxa3_ld(w + i) + g4 * dxa3_ld(x + i));
    for (; i < n; i++) w[i] += g * x[i];
}
/* rows of the solve, k in [lo, hi) with lo and hi multiples of 4: f[k] = r[k] * c, and r[k] -= c * p[k] */
static inline void dxa3_row_scale(double *f, const double *r, double c, int lo, int hi)
{
    const dxa3_vw c4 = dxa3_set1(c); int k;
    for (k = lo; k < hi; k += DXA3_W) dxa3_st(f + k, dxa3_ld(r + k) * c4);
}
static inline void dxa3_row_sub(double *r, const double *p, double c, int lo, int hi)
{
    const dxa3_vw c4 = dxa3_set1(c); int k;
    for (k = lo; k < hi; k += DXA3_W) dxa3_st(r + k, dxa3_ld(r + k) - c4 * dxa3_ld(p + k));
}
#else
static inline double dxa3_dot(const double *a, const double *b, int n)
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
static inline void dxa3_decay_add(double *y, const double *yo, const double *x, double lam, double c, int head, int n)
{
    int i; (void)head;
    for (i = 0; i < n; i++) y[i] = lam * yo[i] + c * x[i];
}
static inline void dxa3_axpy(double *w, double g, const double *x, int n)
{
    int i;
    for (i = 0; i < n; i++) w[i] += g * x[i];
}
static inline void dxa3_row_scale(double *f, const double *r, double c, int lo, int hi)
{
    int k;
    for (k = lo; k < hi; k++) f[k] = r[k] * c;
}
static inline void dxa3_row_sub(double *r, const double *p, double c, int lo, int hi)
{
    int k;
    for (k = lo; k < hi; k++) r[k] = r[k] - c * p[k];
}
#endif

/* history window: newest value at b[pos]; one store per sample, a copy of `keep` values every `cap` samples */
typedef struct Dxa3Slide { double *b; int pos, cap, keep; } Dxa3Slide;
static int dxa3_slide_init(Dxa3Slide *s, int keep)
{
    s->keep = keep; s->cap = keep + 256; s->pos = s->cap;
    s->b = (double *)calloc((size_t)s->cap + keep + 8, 8);
    return s->b ? 0 : -1;
}
static inline void dxa3_push(Dxa3Slide *s, double v)
{
    if (s->pos == 0) { memcpy(s->b + s->cap, s->b, (size_t)s->keep * 8); s->pos = s->cap; }
    s->b[--s->pos] = v;
}
/* sum of w[i] * x[i] for i = n-1 .. 1 (the newest term, i = 0, is left to the caller) */
static inline double dxa3_rest(const double *w, const double *x, int n)
{
    double r = n > 4 ? dxa3_dot(w + 4, x + 4, n - 4) : 0.0; int i;
    for (i = (n < 4 ? n : 4) - 1; i >= 1; i--) r += w[i] * x[i];
    return r;
}

/* NLMS filter. The weight update of step t is applied at step t+1 (g holds the pending gain); the prediction adds
   g * rho, rho = sum x[i] * x[i+1], which is what the pending update would have contributed. */
typedef struct Dxa3Nlms { Dxa3Slide x; double *w, pw, mu, g, rho, cst; int n; } Dxa3Nlms;
static int dxa3_nlms_init(Dxa3Nlms *f, int n, double mu)
{
    f->n = n; f->mu = mu; f->pw = f->g = f->rho = 0; f->cst = 1e-3 * n + 1.0;
    f->w = (double *)calloc((size_t)(n > 0 ? n : 1) + 8, 8);
    return (f->w && !dxa3_slide_init(&f->x, n + 2)) ? 0 : -1;
}
static inline double dxa3_nlms_pred(Dxa3Nlms *f)
{
    const double *X; double rest;
    if (!f->n) return 0.0;
    X = f->x.b + f->x.pos;
    f->rho = (f->rho - X[f->n + 1] * X[f->n]) + X[1] * X[0];
    rest = dxa3_rest(f->w, X, f->n);
    return (rest + f->w[0] * X[0]) + f->g * f->rho;
}
static inline void dxa3_nlms_update(Dxa3Nlms *f, double err, double newest)
{
    int n = f->n; const double *X; double old, inv;
    if (!n) return;
    X = f->x.b + f->x.pos;
    dxa3_axpy(f->w, f->g, X + 1, n);                 /* commit the pending update (history one step back) */
    inv = 1.0 / (f->pw + f->cst);
    f->g = (f->mu * err) * inv;
    old = X[n - 1];
    dxa3_push(&f->x, newest);
    f->pw += newest * newest - old * old; if (f->pw < 0) f->pw = 0;
}

typedef struct Dxa3Chan {
    int nb;                                     /* 1 if the channel uses channel c-1 */
    Dxa3Slide hx;
    double w[DXA_MAXM];
    double *ring; int rpos;
    double *cy[2], *ce[2]; int cur;
    double t1[2], UU[16];
    Dxa3Nlms f2, f3;
    int64_t sfi, s8i, eprev, tcount;            /* tcount: samples since the reset = position in the packet */
    int rl, rg[3];                              /* repeat stage: lag (0 = off) and gains (x 64) of the current block */
    Dxa3Table tab[DXA_NCTX];
} Dxa3Chan;

DXA3_UNUSED static void dxa3_chan_free(Dxa3Chan *s)
{
    free(s->hx.b); free(s->ring); free(s->cy[0]); free(s->cy[1]); free(s->ce[0]); free(s->ce[1]);
    free(s->f2.w); free(s->f2.x.b); free(s->f3.w); free(s->f3.x.b);
    memset(s, 0, sizeof(*s));
}
DXA3_UNUSED static int dxa3_chan_init(Dxa3Chan *s, const Dxa3Par *p, int c)
{
    int KP = p->K + 1;
    memset(s, 0, sizeof(*s));
    s->nb = c > 0;
    s->w[0] = 1.0;
    s->ring = (double *)calloc((size_t)KP * KP + 8, 8);
    s->cy[0] = (double *)calloc(KP + 8, 8); s->cy[1] = (double *)calloc(KP + 8, 8);
    s->ce[0] = (double *)calloc(KP + 8, 8); s->ce[1] = (double *)calloc(KP + 8, 8);
    s->sfi = s->s8i = (int64_t)16 << DXA3_FB;
    dxa3_tables_init(s->tab, DXA_NCTX);
    if (dxa3_slide_init(&s->hx, p->K + 1) || !s->ring || !s->cy[0] || !s->cy[1] || !s->ce[0] || !s->ce[1] ||
        dxa3_nlms_init(&s->f2, p->L2, p->mu2) || dxa3_nlms_init(&s->f3, p->L3, p->mu3)) { dxa3_chan_free(s); return -1; }
    return 0;
}

/* Solve A w = b (A symmetric positive definite, lower triangle given as A[i * m + j], j <= i).
   Root-free elimination on the upper triangle with b carried as one more column: each step subtracts a multiple of
   the pivot row from the rows below it; one division per row, no square root. */
DXA3_INLINE int dxa3_solve_any(const double *A, const double *b, const int m, double ridge, double *w)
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
        dxa3_row_scale(f, Rj, inv, (j + 1) & ~3, S);
        for (i = j + 1; i < m; i++) dxa3_row_sub(R + (size_t)i * S, Rj, f[i], i & ~3, S);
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
DXA3_NOINLINE int dxa3_solve(const double *A, const double *b, int m, double ridge, double *w)
{
    if (m == 12) return dxa3_solve_any(A, b, 12, ridge, w);
    if (m == 16) return dxa3_solve_any(A, b, 16, ridge, w);
    return dxa3_solve_any(A, b, m, ridge, w);
}
DXA3_NOINLINE void dxa3_refresh(Dxa3Chan *s, const Dxa3Par *p)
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
    if (dxa3_solve(A, b, m, (double)p->ridge, wn) == 0) memcpy(s->w, wn, (size_t)m * 8);
}

/* ---- repeat stage: per block of DXA3_RB samples one flag bit; when set, a lag and three gains (x 64).
   The prediction of residual e[t] is (g0 * e[t-L-1] + g1 * e[t-L] + g2 * e[t-L+1] + 32) >> 6, from residuals of
   the same channel and packet; the value that is coded is e[t] minus that. ---- */
static inline void dxa3_rep_write(Dxa3RC *c, const int32_t *pr)                 /* pr: lag, g0, g1, g2 (lag 0 = off) */
{
    if (!pr[0]) { dxa3_wbits(c, 0, 1); return; }
    dxa3_wbits(c, ((uint64_t)1 << DXA3_LAGBITS) | (uint32_t)pr[0], 1 + DXA3_LAGBITS);
    dxa3_wbits(c, ((uint64_t)(pr[1] & 255) << 16) | ((uint64_t)(pr[2] & 255) << 8) | (uint64_t)(pr[3] & 255), 24);
}
/* pos: position of the block in the packet. Returns -1 when the lag reaches before the packet. */
static inline int dxa3_rep_read(Dxa3RC *c, int64_t pos, int *L, int *g)
{
    const uint64_t v = dxa3_peek(c, 1 + DXA3_LAGBITS + 24);
    if (!(v >> (DXA3_LAGBITS + 24))) { dxa3_skip(c, 1); *L = 0; g[0] = g[1] = g[2] = 0; return 0; }
    dxa3_skip(c, 1 + DXA3_LAGBITS + 24);
    *L = (int)((v >> 24) & (((uint64_t)1 << DXA3_LAGBITS) - 1));
    g[0] = (int8_t)(v >> 16); g[1] = (int8_t)(v >> 8); g[2] = (int8_t)v;
    return (*L >= 2 && (int64_t)*L + 1 <= pos) ? 0 : -1;
}
static inline int64_t dxa3_rep_pred(const int32_t *e, int L, int g0, int g1, int g2)   /* e: at the current sample */
{
    const int32_t *q = e - L;
    return ((int64_t)g0 * q[-1] + (int64_t)g1 * q[0] + (int64_t)g2 * q[1] + 32) >> 6;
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
DXA3_INLINE int dxa3_block_core(Dxa3Chan *s, const Dxa3Par *p, Dxa3RC *rcp, int32_t *x, int32_t *e_out, int n,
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
        p1 = dxa3_rest(w, h, K);
        if (nb) {
            u0 = xn[t]; u1 = t ? xn[t - 1] : xn_prev; u2 = en[t]; u3 = t ? en[t - 1] : en_prev;
            p1 += w[K] * u0; p1 += w[K + 1] * u1; p1 += w[K + 2] * u2; p1 += w[K + 3] * u3;
            eL = en[t];
        }
        p1 += w[0] * h[0];
        p2 = dxa3_nlms_pred(&f2); p3 = dxa3_nlms_pred(&f3);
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
        dxa3_nlms_update(&f2, e2, e1);
        dxa3_nlms_update(&f3, e3, e2);
        {
            const double *ro = ring + (size_t)rpos * KP;
            const int np = rpos + 1 == KP ? 0 : rpos + 1;
            double *rn = ring + (size_t)np * KP;
            rn[0] = lam * ro[0] + xv * xv;
            dxa3_decay_add(rn + 1, ro + 1, h, lam, xv, 4, K);
            rpos = np;
        }
        if (nb) {
            double *yo = s->cy[cur], *yn = s->cy[cur ^ 1], *eo = s->ce[cur], *enw = s->ce[cur ^ 1];
            const double u[4] = { u0, u1, u2, u3 }; int j;
            yn[0] = lam * yo[0] + u0 * xv; enw[0] = lam * eo[0] + u2 * xv;
            dxa3_decay_add(yn + 1, yo + 1, h, lam, u0, 4, K);
            dxa3_decay_add(enw + 1, eo + 1, h, lam, u2, 4, K);
            cur ^= 1;
            t10 = lam * t10 + xv * u1; t11 = lam * t11 + xv * u3;
            for (i = 0; i < 4; i++) for (j = 0; j <= i; j++) UU[i * 4 + j] = lam * UU[i * 4 + j] + u[i] * u[j];
        }
        dxa3_push(&hx, xv);
        if (--left == 0) {
            s->rpos = rpos; s->cur = cur; s->t1[0] = t10; s->t1[1] = t11; memcpy(s->UU, UU, sizeof(UU));
            dxa3_refresh(s, p);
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
DXA3_NOINLINE int name(Dxa3Chan *s, const Dxa3Par *p, Dxa3RC *rc, int32_t *x, int32_t *e_out, int n, \
                       const int32_t *xn, const int32_t *en, int32_t xn_prev, int32_t en_prev) \
{ \
    if (p->K == 12 && p->L3 == 32 && p->L2 == 0) \
        return s->nb ? dxa3_block_core(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 0, 32, 1, rp) \
                     : dxa3_block_core(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 0, 32, 0, rp); \
    if (p->K == 12 && p->L3 == 32 && p->L2 == 256) \
        return s->nb ? dxa3_block_core(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 256, 32, 1, rp) \
                     : dxa3_block_core(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, 12, 256, 32, 0, rp); \
    return dxa3_block_core(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev, mode, p->K, p->L2, p->L3, s->nb, rp); \
}
DXA3_SPEC(dxa3_decode_block, 0, 0)
DXA3_SPEC(dxa3_decode_block_rep, 0, 1)
DXA3_SPEC(dxa3_encode_block, 1, 0)
DXA3_SPEC(dxa3_predict_block, 3, 0)
static inline int dxa3_code_block(Dxa3Chan *s, const Dxa3Par *p, Dxa3RC *rc, int32_t *x, int32_t *e_out, int n,
                                  const int32_t *xn, const int32_t *en, int32_t xn_prev, int32_t en_prev, const int mode)
{
    if (mode == 1) return dxa3_encode_block(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev);
    if (mode == 3) return dxa3_predict_block(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev);
    return (p->flags & DXA3_FLAG_REPEAT) ? dxa3_decode_block_rep(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev)
                                         : dxa3_decode_block(s, p, rc, x, e_out, n, xn, en, xn_prev, en_prev);
}
/* Second pass of a repeat-stage encode: code the n residuals e of a whole packet (from dxa3_predict_block) with the
   block parameters par (4 values per block: lag, g0, g1, g2). s must be freshly initialised or come from the first
   pass (only its coder state is used). en: channel c-1's residuals (NULL for channel 0). */
DXA3_UNUSED static void dxa3_code_residuals(Dxa3Chan *s, Dxa3RC *rc, const int32_t *e, const int32_t *en, int n, const int32_t *par)
{
    int64_t sfi = s->sfi, s8i = s->s8i, eprev = s->eprev; const int32_t *pr = par; int t;
    for (t = 0; t < n; t++) {
        const int64_t eL = en ? en[t] : 0, ev = e[t]; int64_t r, pp = 0; int kk, ctx; uint64_t a;
        if (t % DXA3_RB == 0) { pr = par + (size_t)(t / DXA3_RB) * 4; dxa3_rep_write(rc, pr); }
        if (pr[0]) pp = dxa3_rep_pred(e + t, pr[0], pr[1], pr[2], pr[3]);
        ctx = dxa3_ctx(sfi, s8i, (uint64_t)(eL < 0 ? -eL : eL) + (uint64_t)(eprev < 0 ? -eprev : eprev), &kk);
        r = ev - pp;
        dxa3_enc(rc, &s->tab[ctx], kk, r);
        eprev = ev;
        a = (uint64_t)(r < 0 ? -r : r);
        sfi = dxa3_mean(sfi, a, 3); s8i = dxa3_mean(s8i, a, 8);
    }
    s->sfi = sfi; s->s8i = s8i; s->eprev = eprev;
}

/* keyframe header: 'D' 'X' 'A' 3 | bits | shift | K | L3 | B u16 | L2 u16 | lam*1e6 u32 | mu2*1e6 u32 | mu3*1e6 u32 |
   ridge u16 | flags u8 | 0 */
#define DXA3_HDR 28
DXA3_UNUSED static void dxa3_write_header(uint8_t *h, int bits, int shift, const Dxa3Par *p)
{
    uint32_t v[3]; int i;
    h[0] = 'D'; h[1] = 'X'; h[2] = 'A'; h[3] = 3; h[4] = (uint8_t)bits; h[5] = (uint8_t)shift; h[6] = (uint8_t)p->K; h[7] = (uint8_t)p->L3;
    h[8] = (uint8_t)p->B; h[9] = (uint8_t)(p->B >> 8); h[10] = (uint8_t)p->L2; h[11] = (uint8_t)(p->L2 >> 8);
    v[0] = (uint32_t)dxa_round(p->lam * 1e6); v[1] = (uint32_t)dxa_round(p->mu2 * 1e6); v[2] = (uint32_t)dxa_round(p->mu3 * 1e6);
    for (i = 0; i < 3; i++) { h[12 + 4 * i] = (uint8_t)v[i]; h[13 + 4 * i] = (uint8_t)(v[i] >> 8); h[14 + 4 * i] = (uint8_t)(v[i] >> 16); h[15 + 4 * i] = (uint8_t)(v[i] >> 24); }
    h[24] = (uint8_t)p->ridge; h[25] = (uint8_t)(p->ridge >> 8); h[26] = (uint8_t)p->flags; h[27] = 0;
}
DXA3_UNUSED static int dxa3_read_header(const uint8_t *h, int *bits, int *shift, Dxa3Par *p)
{
    uint32_t v[3]; int i;
    if (h[0] != 'D' || h[1] != 'X' || h[2] != 'A' || h[3] != 3) return -1;
    *bits = h[4]; *shift = h[5]; p->K = h[6]; p->L3 = h[7]; p->B = h[8] | (h[9] << 8); p->L2 = h[10] | (h[11] << 8);
    for (i = 0; i < 3; i++) v[i] = h[12 + 4 * i] | (h[13 + 4 * i] << 8) | (h[14 + 4 * i] << 16) | ((uint32_t)h[15 + 4 * i] << 24);
    p->lam = v[0] / 1e6; p->mu2 = v[1] / 1e6; p->mu3 = v[2] / 1e6;
    p->ridge = h[24] | (h[25] << 8); p->flags = h[26];
    if (p->K < 1 || p->K > DXA_MAXK || p->B < 1 || p->L2 > 4096 || p->L3 > 1024 || *shift > 31 || p->lam <= 0 || p->lam > 1 ||
        (p->flags & ~DXA3_FLAG_REPEAT) || h[27]) return -1;
    return 0;
}

#if defined(__clang__)
#pragma float_control(pop)
#elif defined(__GNUC__)
#pragma GCC pop_options
#endif

#endif /* DCXAUDIO3_CORE_H */
