/*
 * dcx: lossless coder for 32-bit float depth frames (C port of dcx.cpp, single mode).
 * Every frame is coded on its own. Sample layout: [1 byte predictor id][range-coder bytes].
 * No dependencies beyond libc, so the same file is used by the FFmpeg codec and by the test harness.
 */
#ifndef DCX_CORE_H
#define DCX_CORE_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DCX_BIG ((int64_t)1 << 40)
#define DCX_NA 17
#define DCX_NN 17
#define DCX_C0 (DCX_NA * DCX_NN * 2)

static inline int dcx_bitlen(uint64_t v) { return v ? 64 - __builtin_clzll(v) : 0; }
static inline int64_t dcx_abs(int64_t v) { return v < 0 ? -v : v; }
static inline int64_t dcx_min64(int64_t a, int64_t b) { return a < b ? a : b; }
static inline int64_t dcx_max64(int64_t a, int64_t b) { return a > b ? a : b; }
static inline int dcx_mini(int a, int b) { return a < b ? a : b; }

/* ---------------- growable byte buffer ---------------- */
typedef struct DcxBuf { uint8_t *d; size_t n, cap; int err; } DcxBuf;
static inline void dcx_put(DcxBuf *b, uint8_t v) {
    if (b->n == b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 65536; uint8_t *nd = (uint8_t *)realloc(b->d, nc);
        if (!nd) { b->err = 1; return; }
        b->d = nd; b->cap = nc;
    }
    b->d[b->n++] = v;
}

/* ---------------- range coder (LZMA style, 11-bit probabilities) ---------------- */
typedef struct DcxCoder {
    /* encoder */
    uint64_t low; uint32_t range; uint8_t cache; uint64_t csize; DcxBuf *out;
    /* decoder */
    uint32_t code; const uint8_t *p, *end;
} DcxCoder;

static inline void dcx_shift_low(DcxCoder *c) {
    if ((uint32_t)c->low < 0xFF000000u || (c->low >> 32) != 0) {
        uint8_t carry = (uint8_t)(c->low >> 32), temp = c->cache;
        do { dcx_put(c->out, (uint8_t)(temp + carry)); temp = 0xFF; } while (--c->csize != 0);
        c->cache = (uint8_t)(c->low >> 24);
    }
    c->csize++; c->low = (c->low & 0x00FFFFFFu) << 8;
}
static inline void dcx_enc_init(DcxCoder *c, DcxBuf *out) { memset(c, 0, sizeof(*c)); c->range = 0xFFFFFFFFu; c->csize = 1; c->out = out; }
static inline void dcx_enc_flush(DcxCoder *c) { for (int i = 0; i < 5; i++) dcx_shift_low(c); }
static inline uint8_t dcx_next(DcxCoder *c) { return c->p < c->end ? *c->p++ : 0; }
static inline void dcx_dec_init(DcxCoder *c, const uint8_t *b, size_t n) {
    memset(c, 0, sizeof(*c)); c->range = 0xFFFFFFFFu; c->p = b; c->end = b + n;
    for (int i = 0; i < 5; i++) c->code = (c->code << 8) | dcx_next(c);
}
/* enc != 0: code `bit`; enc == 0: decode and return it. `enc` is a compile-time constant at every call site. */
static inline __attribute__((always_inline)) int dcx_bit(DcxCoder *c, uint16_t *pr, int bit, const int enc) {
    uint32_t bound = (c->range >> 11) * *pr;
    if (enc) {
        if (!bit) { c->range = bound; *pr += (2048 - *pr) >> 5; }
        else { c->low += bound; c->range -= bound; *pr -= *pr >> 5; }
        while (c->range < (1u << 24)) { c->range <<= 8; dcx_shift_low(c); }
        return bit;
    } else {
        int b;
        if (c->code < bound) { c->range = bound; *pr += (2048 - *pr) >> 5; b = 0; }
        else { c->code -= bound; c->range -= bound; *pr -= *pr >> 5; b = 1; }
        while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | dcx_next(c); }
        return b;
    }
}

/* ---------------- adaptive model ---------------- */
typedef struct DcxModel {
    uint16_t rep[DCX_C0 * 2], zero[DCX_C0], sign[DCX_C0 * 3], un[41 * DCX_C0], man[34 * 8 * 4];
} DcxModel;
static inline void dcx_model_init(DcxModel *m) {
    uint16_t *p = (uint16_t *)m; size_t n = sizeof(*m) / sizeof(uint16_t);
    for (size_t i = 0; i < n; i++) p[i] = 1024;
}
static inline int dcx_ctx0(int64_t act, int64_t eL, int64_t eU) {
    int ab = dcx_mini(dcx_bitlen((uint64_t)act) / 2, DCX_NA - 1);
    int nb = dcx_mini((dcx_bitlen((uint64_t)dcx_abs(eL)) + dcx_bitlen((uint64_t)dcx_abs(eU))) / 2, DCX_NN - 1);
    return (ab * DCX_NN + nb) * 2;   /* +cl, always 0 in single mode */
}

static inline __attribute__((always_inline))
int64_t dcx_code_pixel(DcxCoder *c, DcxModel *m, int64_t e, int64_t eL, int64_t eU, int c0, const int enc) {
    const int64_t lo_e = -DCX_BIG, hi_e = DCX_BIG;
    if (eL != 0) {
        int r = dcx_bit(c, &m->rep[c0 * 2 + (eL == eU)], enc ? (e == eL) : 0, enc);
        if (r) return eL;
    }
    if (dcx_bit(c, &m->zero[c0], enc ? (e == 0) : 0, enc)) return 0;
    int sc = eL < 0 ? 0 : (eL == 0 ? 1 : 2);
    int neg = dcx_bit(c, &m->sign[c0 * 3 + sc], enc ? (e < 0) : 0, enc);
    int64_t M = neg ? -lo_e : hi_e; int LM = dcx_bitlen((uint64_t)M);
    uint64_t mag = enc ? (uint64_t)dcx_abs(e) : 0; int Lt = enc ? dcx_bitlen(mag) : 0;
    int L = 1;
    while (L < LM) {
        int b = dcx_bit(c, &m->un[dcx_mini(L, 40) * DCX_C0 + c0], enc ? (Lt > L) : 0, enc);
        if (!b) break;
        L++;
    }
    uint64_t aL = (uint64_t)dcx_abs(eL), aU = (uint64_t)dcx_abs(eU);
    uint64_t cur = (uint64_t)1 << (L - 1);
    for (int j = L - 2; j >= 0; j--) {
        uint64_t cand = cur | ((uint64_t)1 << j);
        if (L == LM && cand > (uint64_t)M) continue;
        int ci = ((dcx_mini(L, 33) * 8 + dcx_mini(L - 2 - j, 7)) * 2 + (int)((aL >> j) & 1)) * 2 + (int)((aU >> j) & 1);
        int b = dcx_bit(c, &m->man[ci], enc ? (int)((mag >> j) & 1) : 0, enc);
        if (b) cur = cand;
    }
    return neg ? -(int64_t)cur : (int64_t)cur;
}

/* ---------------- prediction: 0 = MED on bit patterns, 1 = plane on float values, 2 = LEFT ---------------- */
static inline int64_t dcx_predict(const int64_t *U, int W, int y, int x, int pm, int64_t *act) {
    int64_t a = x > 0 ? U[(int64_t)y * W + x - 1] : 0, b = y > 0 ? U[(int64_t)(y - 1) * W + x] : 0;
    int64_t c = (x > 0 && y > 0) ? U[(int64_t)(y - 1) * W + x - 1] : 0;
    *act = dcx_abs(a - c) + dcx_abs(b - c);
    int64_t mx = dcx_max64(a, b), mn = dcx_min64(a, b);
    int64_t p = c >= mx ? mn : (c <= mn ? mx : a + b - c);
    if (pm == 2) return x > 0 ? a : b;
    if (pm == 1 && a > 0 && b > 0 && c > 0) {
        uint32_t ua = (uint32_t)a, ub = (uint32_t)b, uc = (uint32_t)c; float fa, fb, fc;
        memcpy(&fa, &ua, 4); memcpy(&fb, &ub, 4); memcpy(&fc, &uc, 4);
        volatile double v = (double)fa + (double)fb;   /* volatile: force IEEE double rounding, no fusing */
        v = v - (double)fc;
        if (v > 0.0) { float fo = (float)v; uint32_t q; memcpy(&q, &fo, 4); if (q < 0x7F800000u) p = (int64_t)q; }
    }
    return p;
}

static inline int dcx_choose_pred(const int64_t *U, int W, int H) {
    double best = 1e300; int bp = 0;
    for (int pm = 0; pm < 3; pm++) {
        double s = 0;
        for (int y = 0; y < H; y += 4) for (int x = 0; x < W; x++) {
            int64_t act; int64_t p = dcx_predict(U, W, y, x, pm, &act);
            s += dcx_bitlen((uint64_t)dcx_abs(U[(size_t)y * W + x] - p));
        }
        if (s < best) { best = s; bp = pm; }
    }
    return bp;
}

/* Encode one frame of W*H uint32 bit patterns (row stride `stride` in elements). Returns 0 on success.
 * On success *out holds the sample (caller frees out->d). */
static inline int dcx_encode_frame(const uint32_t *px, int W, int H, int stride, DcxBuf *out) {
    size_t N = (size_t)W * H;
    int64_t *U = (int64_t *)malloc(N * sizeof(int64_t)), *E = (int64_t *)calloc(N, sizeof(int64_t));
    DcxModel *m = (DcxModel *)malloc(sizeof(DcxModel));
    if (!U || !E || !m) { free(U); free(E); free(m); return -1; }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) U[(size_t)y * W + x] = px[(size_t)y * stride + x];
    int pm = dcx_choose_pred(U, W, H);
    dcx_model_init(m);
    memset(out, 0, sizeof(*out)); dcx_put(out, (uint8_t)pm);
    DcxCoder c; dcx_enc_init(&c, out);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        size_t k = (size_t)y * W + x; int64_t act;
        int64_t p = dcx_predict(U, W, y, x, pm, &act);
        int64_t eL = x > 0 ? E[k - 1] : 0, eU = y > 0 ? E[k - W] : 0;
        E[k] = dcx_code_pixel(&c, m, U[k] - p, eL, eU, dcx_ctx0(act, eL, eU), 1);
    }
    dcx_enc_flush(&c);
    free(U); free(E); free(m);
    return out->err ? -1 : 0;
}

/* Decode one sample into W*H uint32 bit patterns (row stride `stride` in elements). Returns 0 on success. */
static inline int dcx_decode_frame(const uint8_t *s, size_t n, int W, int H, uint32_t *px, int stride) {
    if (n < 1 || s[0] > 2) return -1;
    size_t N = (size_t)W * H;
    int64_t *U = (int64_t *)calloc(N, sizeof(int64_t)), *E = (int64_t *)calloc(N, sizeof(int64_t));
    DcxModel *m = (DcxModel *)malloc(sizeof(DcxModel));
    if (!U || !E || !m) { free(U); free(E); free(m); return -1; }
    int pm = s[0]; dcx_model_init(m);
    DcxCoder c; dcx_dec_init(&c, s + 1, n - 1);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        size_t k = (size_t)y * W + x; int64_t act;
        int64_t p = dcx_predict(U, W, y, x, pm, &act);
        int64_t eL = x > 0 ? E[k - 1] : 0, eU = y > 0 ? E[k - W] : 0;
        int64_t e = dcx_code_pixel(&c, m, 0, eL, eU, dcx_ctx0(act, eL, eU), 0);
        E[k] = e; U[k] = p + e;
    }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) px[(size_t)y * stride + x] = (uint32_t)U[(size_t)y * W + x];
    free(U); free(E); free(m);
    return 0;
}

#endif /* DCX_CORE_H */
