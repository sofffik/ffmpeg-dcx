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

/* ---- 16-bit lanes: all eight rows of a group in one register ---- */
typedef struct { int16_t v[8]; } int16x8_t;
typedef struct { uint16_t v[8]; } uint16x8_t;
typedef struct { int16_t v[4]; } int16x4_t;
NS_ int16x8_t vdupq_n_s16(int16_t x) { int16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = x; return r; }
#define NS_BIN16(name, op) NS_ int16x8_t name(int16x8_t a, int16x8_t b) { int16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = (int16_t)(op); return r; }
NS_BIN16(vaddq_s16, (uint16_t)a.v[i] + (uint16_t)b.v[i])
NS_BIN16(vsubq_s16, (uint16_t)a.v[i] - (uint16_t)b.v[i])
NS_BIN16(vandq_s16, a.v[i] & b.v[i])
NS_BIN16(vorrq_s16, a.v[i] | b.v[i])
NS_BIN16(veorq_s16, a.v[i] ^ b.v[i])
NS_BIN16(vminq_s16, a.v[i] < b.v[i] ? a.v[i] : b.v[i])
NS_BIN16(vmaxq_s16, a.v[i] > b.v[i] ? a.v[i] : b.v[i])
NS_ int16x8_t vabsq_s16(int16x8_t a) { int16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = (int16_t)(a.v[i] < 0 ? (uint16_t)(0u - (uint16_t)a.v[i]) : (uint16_t)a.v[i]); return r; }
NS_ int16x8_t vclzq_s16(int16x8_t a) { int16x8_t r; int i, k; for (i = 0; i < 8; i++) { uint16_t v = (uint16_t)a.v[i]; for (k = 0; k < 16 && !(v >> (15 - k)); k++) {} r.v[i] = (int16_t)k; } return r; }
NS_ uint16x8_t vcgtq_s16(int16x8_t a, int16x8_t b) { uint16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = (uint16_t)(a.v[i] > b.v[i] ? 0xffffu : 0); return r; }
NS_ uint16x8_t vceqq_s16(int16x8_t a, int16x8_t b) { uint16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = (uint16_t)(a.v[i] == b.v[i] ? 0xffffu : 0); return r; }
NS_ int16x8_t vbslq_s16(uint16x8_t m, int16x8_t t, int16x8_t f)
{
    int16x8_t r; int i;
    for (i = 0; i < 8; i++) r.v[i] = (int16_t)(((uint16_t)t.v[i] & m.v[i]) | ((uint16_t)f.v[i] & (uint16_t)~m.v[i]));
    return r;
}
NS_ int16x8_t vshlq_n_s16_f(int16x8_t a, int n) { int16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = (int16_t)((uint16_t)a.v[i] << n); return r; }
NS_ int16x8_t vshrq_n_s16_f(int16x8_t a, int n) { int16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = (int16_t)(a.v[i] < 0 ? ~(~a.v[i] >> n) : a.v[i] >> n); return r; }
#define vshlq_n_s16(a, n) vshlq_n_s16_f((a), (n))
#define vshrq_n_s16(a, n) vshrq_n_s16_f((a), (n))
NS_ int16x8_t vmulq_n_s16(int16x8_t a, int16_t b) { int16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = (int16_t)((uint16_t)a.v[i] * (uint16_t)b); return r; }
/* result[i] = i + n < 8 ? a[i + n] : b[i + n - 8] */
NS_ int16x8_t vextq_s16_f(int16x8_t a, int16x8_t b, int n) { int16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = i + n < 8 ? a.v[i + n] : b.v[i + n - 8]; return r; }
#define vextq_s16(a, b, n) vextq_s16_f((a), (b), (n))
NS_ int16x8_t vld1q_s16(const int16_t *p) { int16x8_t r; memcpy(r.v, p, 16); return r; }
NS_ void vst1q_s16(int16_t *p, int16x8_t a) { memcpy(p, a.v, 16); }
NS_ int16_t vgetq_lane_s16_f(int16x8_t a, int k) { return a.v[k]; }
NS_ int16x8_t vsetq_lane_s16_f(int16_t x, int16x8_t a, int k) { a.v[k] = x; return a; }
#define vgetq_lane_s16(a, k)    vgetq_lane_s16_f((a), (k))
#define vsetq_lane_s16(x, a, k) vsetq_lane_s16_f((x), (a), (k))
/* widen the low / high four lanes to 32 bits, and narrow two 32-bit vectors back to one 16-bit one */
NS_ int32x4_t vmovl_s16(int16x4_t a) { int32x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i]; return r; }
NS_ int16x4_t vget_low_s16(int16x8_t a) { int16x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i]; return r; }
NS_ int16x4_t vget_high_s16(int16x8_t a) { int16x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = a.v[i + 4]; return r; }
NS_ int16x4_t vmovn_s32(int32x4_t a) { int16x4_t r; int i; for (i = 0; i < 4; i++) r.v[i] = (int16_t)a.v[i]; return r; }
NS_ int16x8_t vcombine_s16(int16x4_t a, int16x4_t b) { int16x8_t r; int i; for (i = 0; i < 4; i++) { r.v[i] = a.v[i]; r.v[i + 4] = b.v[i]; } return r; }
NS_ uint16_t vaddvq_u16(uint16x8_t a) { uint16_t s = 0; int i; for (i = 0; i < 8; i++) s = (uint16_t)(s + a.v[i]); return s; }
NS_ uint16x8_t vandq_u16(uint16x8_t a, uint16x8_t b) { uint16x8_t r; int i; for (i = 0; i < 8; i++) r.v[i] = a.v[i] & b.v[i]; return r; }
NS_ uint16x8_t vld1q_u16(const uint16_t *p) { uint16x8_t r; memcpy(r.v, p, 16); return r; }
NS_ uint16x8_t vreinterpretq_u16_s16(int16x8_t a) { uint16x8_t r; memcpy(r.v, a.v, 16); return r; }
NS_ int16x8_t vreinterpretq_s16_u16(uint16x8_t a) { int16x8_t r; memcpy(r.v, a.v, 16); return r; }
#undef NS_BIN16
#undef NS_BIN
#undef NS_
#endif
