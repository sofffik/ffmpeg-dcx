/*
 * TEST ONLY, never compiled into the library: a plain-C stand-in for the AArch64 NEON intrinsics that
 * dcx/dcxv3_neon.h uses, so the NEON decoder can be run and checked byte-for-byte against the scalar decoder on a
 * machine that is not ARM. Each function is the documented behaviour of the instruction written out over the lanes.
 *
 * Use: cc -DDCXV3_NO_SIMD -include research/dcxv-neon/shim/neon_shim.h ...
 * It proves the algorithm, not the instruction selection; the real intrinsics still have to be run on ARM.
 *
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (see LICENSE.md).
 */
#ifndef DCXV3_NEON_SHIM_H
#define DCXV3_NEON_SHIM_H
#include <stdint.h>
#include <string.h>
#define DCXV3_NEON 1
#define DCXV3_SIMD 1

typedef struct { int32_t v[4]; } int32x4_t;
typedef struct { uint32_t v[4]; } uint32x4_t;
typedef struct { uint8_t v[16]; } uint8x16_t;

#define NS_ static inline
NS_ int32x4_t vdupq_n_s32(int32_t x) { int32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = x; return r; }
NS_ uint32x4_t vdupq_n_u32(uint32_t x) { uint32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = x; return r; }
#define NS_BIN(name, ty, op) NS_ ty name(ty a, ty b) { ty r; int i; for (i = 0; i < 4; i++) r.v[i] = (op); return r; }
NS_BIN(vaddq_s32, int32x4_t, (int32_t)((uint32_t)a.v[i] + (uint32_t)b.v[i]))
NS_BIN(vsubq_s32, int32x4_t, (int32_t)((uint32_t)a.v[i] - (uint32_t)b.v[i]))
NS_BIN(vmulq_s32, int32x4_t, (int32_t)((uint32_t)a.v[i] * (uint32_t)b.v[i]))
NS_BIN(vandq_s32, int32x4_t, a.v[i] & b.v[i])
NS_BIN(vorrq_s32, int32x4_t, a.v[i] | b.v[i])
NS_BIN(veorq_s32, int32x4_t, a.v[i] ^ b.v[i])
NS_BIN(vminq_s32, int32x4_t, a.v[i] < b.v[i] ? a.v[i] : b.v[i])
NS_BIN(vmaxq_s32, int32x4_t, a.v[i] > b.v[i] ? a.v[i] : b.v[i])
NS_BIN(vaddq_u32, uint32x4_t, a.v[i] + b.v[i])
NS_BIN(vandq_u32, uint32x4_t, a.v[i] & b.v[i])
NS_ int32x4_t vabsq_s32(int32x4_t a) { int32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i] < 0 ? (int32_t)(0u - (uint32_t)a.v[i]) : a.v[i]; return r; }
NS_ int32x4_t vclzq_s32(int32x4_t a)
{
    int32x4_t r; int i, k;
    for (i = 0; i < 4; i++) { uint32_t v = (uint32_t)a.v[i]; for (k = 0; k < 32 && !(v >> (31 - k)); k++) {} r.v[i] = k; }
    return r;
}
NS_ int32x4_t vnegq_s32(int32x4_t a) { int32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = (int32_t)(0u - (uint32_t)a.v[i]); return r; }
NS_ uint32x4_t vcgtq_s32(int32x4_t a, int32x4_t b) { uint32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i] > b.v[i] ? 0xffffffffu : 0; return r; }
NS_ uint32x4_t vceqq_s32(int32x4_t a, int32x4_t b) { uint32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i] == b.v[i] ? 0xffffffffu : 0; return r; }
/* (t & mask) | (f & ~mask) */
NS_ int32x4_t vbslq_s32(uint32x4_t m, int32x4_t t, int32x4_t f)
{
    int32x4_t r; int i;
    for (i = 0; i < 4; i++) r.v[i] = (int32_t)(((uint32_t)t.v[i] & m.v[i]) | ((uint32_t)f.v[i] & ~m.v[i]));
    return r;
}
NS_ int32x4_t vshlq_n_s32_f(int32x4_t a, int n) { int32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = (int32_t)((uint32_t)a.v[i] << n); return r; }
NS_ uint32x4_t vshrq_n_u32_f(uint32x4_t a, int n) { uint32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i] >> n; return r; }
NS_ int32x4_t vshrq_n_s32_f(int32x4_t a, int n) { int32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i] < 0 ? ~(~a.v[i] >> n) : a.v[i] >> n; return r; }
#define vshlq_n_s32(a, n) vshlq_n_s32_f((a), (n))
#define vshrq_n_u32(a, n) vshrq_n_u32_f((a), (n))
#define vshrq_n_s32(a, n) vshrq_n_s32_f((a), (n))
/* per-lane shift: n >= 0 left, n < 0 right; |n| >= 32 clears (arithmetic right keeps the sign) */
NS_ int32x4_t vshlq_s32(int32x4_t a, int32x4_t n)
{
    int32x4_t r; int i;
    for (i = 0; i < 4; i++) {
        int s = n.v[i];
        r.v[i] = s >= 32 ? 0 : s >= 0 ? (int32_t)((uint32_t)a.v[i] << s) :
                 s <= -32 ? (a.v[i] < 0 ? -1 : 0) : (a.v[i] < 0 ? ~(~a.v[i] >> -s) : a.v[i] >> -s);
    }
    return r;
}
NS_ uint32x4_t vshlq_u32(uint32x4_t a, int32x4_t n)
{
    uint32x4_t r; int i;
    for (i = 0; i < 4; i++) {
        int s = n.v[i];
        r.v[i] = s >= 32 || s <= -32 ? 0 : s >= 0 ? a.v[i] << s : a.v[i] >> -s;
    }
    return r;
}
/* result[i] = i + n < 4 ? a[i + n] : b[i + n - 4] */
NS_ int32x4_t vextq_s32_f(int32x4_t a, int32x4_t b, int n)
{
    int32x4_t r; int i;
    for (i = 0; i < 4; i++) r.v[i] = i + n < 4 ? a.v[i + n] : b.v[i + n - 4];
    return r;
}
#define vextq_s32(a, b, n) vextq_s32_f((a), (b), (n))
NS_ int32x4_t vld1q_s32(const int32_t *p) { int32x4_t r; memcpy(r.v, p, 16); return r; }
NS_ uint32x4_t vld1q_u32(const uint32_t *p) { uint32x4_t r; memcpy(r.v, p, 16); return r; }
NS_ uint8x16_t vld1q_u8(const uint8_t *p) { uint8x16_t r; memcpy(r.v, p, 16); return r; }
NS_ void vst1q_s32(int32_t *p, int32x4_t a) { memcpy(p, a.v, 16); }
NS_ uint32_t vaddvq_u32(uint32x4_t a) { return a.v[0] + a.v[1] + a.v[2] + a.v[3]; }
NS_ int32_t vgetq_lane_s32_f(int32x4_t a, int k) { return a.v[k]; }
NS_ int32x4_t vsetq_lane_s32_f(int32_t x, int32x4_t a, int k) { a.v[k] = x; return a; }
NS_ int32x4_t vld1q_lane_s32_f(const void *p, int32x4_t a, int k) { memcpy(&a.v[k], p, 4); return a; }
NS_ uint32x4_t vld1q_lane_u32_f(const void *p, uint32x4_t a, int k) { memcpy(&a.v[k], p, 4); return a; }
#define vgetq_lane_s32(a, k)     vgetq_lane_s32_f((a), (k))
#define vsetq_lane_s32(x, a, k)  vsetq_lane_s32_f((x), (a), (k))
#define vld1q_lane_s32(p, a, k)  vld1q_lane_s32_f((p), (a), (k))
#define vld1q_lane_u32(p, a, k)  vld1q_lane_u32_f((p), (a), (k))
/* table lookup: an index of 16 or more gives 0 */
NS_ uint8x16_t vqtbl1q_u8(uint8x16_t t, uint8x16_t ix)
{
    uint8x16_t r; int i;
    for (i = 0; i < 16; i++) r.v[i] = ix.v[i] < 16 ? t.v[ix.v[i]] : 0;
    return r;
}
NS_ uint32x4_t vreinterpretq_u32_s32(int32x4_t a) { uint32x4_t r; memcpy(r.v, a.v, 16); return r; }
NS_ int32x4_t vreinterpretq_s32_u32(uint32x4_t a) { int32x4_t r; memcpy(r.v, a.v, 16); return r; }
NS_ int32x4_t vreinterpretq_s32_u8(uint8x16_t a) { int32x4_t r; memcpy(r.v, a.v, 16); return r; }
#undef NS_BIN
#undef NS_
#endif
