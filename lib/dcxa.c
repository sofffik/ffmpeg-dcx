/*
 * libdcx, audio part: the dcxa lossless audio codec without FFmpeg, on the same core headers (dcx/dcxaudio*.h) as the
 * FFmpeg encoder and decoder. A packet from dcxa_encode() equals the FFmpeg "dcxa" packet for the same samples and
 * options; dcx/dcxaenc.c and dcx/dcxadec.c are the reference for every step here.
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
 *
 * A call codes one packet on the calling thread and keeps no state between calls (every dcxa packet is
 * self-contained), so packets may be coded on as many threads as the caller likes. FFmpeg also spreads the channels
 * of one packet over threads; that changes no bytes and is not done here.
 */
#define LIBDCX_BUILD
#include <stdlib.h>
#include <string.h>
#include "dcx.h"
#include "../dcx/dcxaudio_core.h"
#include "../dcx/dcxaudio3_core.h"
#include "../dcx/dcxaudio3_repeat.h"
#if DXA3_HAVE_AVX2_COPY
#include <cpuid.h>
#endif

#define DXA_BLOCK 1024                  /* samples per channel and call, as DXA_MT_BS in dcx/dcxaudio_mt.h */
#define DXA_PAD   64                    /* the decoders read a few bytes past a stream's end, as FFmpeg packets allow */

static int dcxa_simd = -1;              /* -1: the fastest for this CPU; 0: the copy built for the baseline */

void dcxa_set_simd(int simd) { dcxa_simd = simd; }

/* AVX2 present and its registers saved by the system */
static int cpu_has_avx2(void)
{
#if DXA3_HAVE_AVX2_COPY
    unsigned a, b, c, d, lo, hi;
    if (__get_cpuid_max(0, NULL) < 7) return 0;
    __cpuid_count(1, 0, a, b, c, d);
    if (!(c & (1u << 27)) || !(c & (1u << 28))) return 0;           /* OSXSAVE, AVX */
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    if ((lo & 6) != 6) return 0;
    __cpuid_count(7, 0, a, b, c, d);
    return (b >> 5) & 1;
#else
    return 0;
#endif
}

static int use_avx2(void) { return dcxa_simd != 0 && cpu_has_avx2(); }

static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get_le32(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

/* one packet's worth of state, for either direction */
typedef struct Packet {
    int C, n, v3;
    DxaPar par;
    Dxa3Par par3;
    int32_t *mem, **x, **e;
    DxaChan *ch;
    Dxa3Chan *ch3;
    DxaRC *rc;
    Dxa3RC *rc3;
} Packet;

static void packet_free_channels(Packet *k)
{
    int c;
    for (c = 0; c < k->C; c++) {
        if (k->ch) dxa_chan_free(&k->ch[c]);
        if (k->ch3) dxa3_chan_free(&k->ch3[c]);
    }
}

static int packet_init_channels(Packet *k)
{
    int c;
    for (c = 0; c < k->C; c++)
        if (k->v3 ? dxa3_chan_init(&k->ch3[c], &k->par3, c) < 0 : dxa_chan_init(&k->ch[c], &k->par, c) < 0)
            return DCX_E_MEM;
    return 0;
}

static void packet_free(Packet *k)
{
    int c;
    packet_free_channels(k);
    if (k->rc3) for (c = 0; c < k->C; c++) free(k->rc3[c].sym);
    free(k->mem); free(k->x); free(k->e); free(k->ch); free(k->ch3); free(k->rc); free(k->rc3);
}

/* channel states, coder states and the sample and residual arrays; k->C, k->n, k->v3 and the parameters are set */
static int packet_alloc(Packet *k)
{
    const int C = k->C;
    int c;
    k->mem = (int32_t *)malloc((size_t)k->n * C * 2 * sizeof(int32_t));
    k->x = (int32_t **)calloc(C, sizeof(*k->x));
    k->e = (int32_t **)calloc(C, sizeof(*k->e));
    if (k->v3) {
        k->ch3 = (Dxa3Chan *)calloc(C, sizeof(*k->ch3));
        k->rc3 = (Dxa3RC *)calloc(C, sizeof(*k->rc3));
        if (!k->ch3 || !k->rc3) return DCX_E_MEM;
    } else {
        k->ch = (DxaChan *)calloc(C, sizeof(*k->ch));
        k->rc = (DxaRC *)calloc(C, sizeof(*k->rc));
        if (!k->ch || !k->rc) return DCX_E_MEM;
    }
    if (!k->mem || !k->x || !k->e) return DCX_E_MEM;
    for (c = 0; c < C; c++) {
        k->x[c] = k->mem + (size_t)k->n * (2 * c);
        k->e[c] = k->mem + (size_t)k->n * (2 * c + 1);
    }
    return packet_init_channels(k);
}

/* code every channel, one after the other (channel c reads channel c-1's samples and residuals).
   mode: 0 decode, 1 encode, 3 version-3 prediction pass. Returns 0, 1 (prediction pass: a residual did not fit
   32 bits) or DCX_E_DATA. */
static int packet_run(Packet *k, int mode)
{
    int c, o, r, wide = 0;
    for (c = 0; c < k->C; c++) {
        for (o = 0; o < k->n; o += DXA_BLOCK) {
            const int m = k->n - o < DXA_BLOCK ? k->n - o : DXA_BLOCK;
            const int32_t *xn = c ? k->x[c - 1] + o : NULL, *en = c ? k->e[c - 1] + o : NULL;
            const int32_t xp = c && o ? k->x[c - 1][o - 1] : 0, ep = c && o ? k->e[c - 1][o - 1] : 0;
            r = k->v3 ? dxa3_code_block(&k->ch3[c], &k->par3, &k->rc3[c], k->x[c] + o, k->e[c] + o, m, xn, en, xp, ep, mode)
                      : dxa_code_block(&k->ch[c], &k->par, &k->rc[c], k->x[c] + o, k->e[c] + o, m, xn, en, xp, ep, mode);
            if (r < 0) return DCX_E_DATA;
            wide |= r > 0;
        }
        if (k->v3 && k->rc3[c].err) return DCX_E_DATA;
    }
    return wide;
}

/* ------------------------------------------------------------------ encoder */
int dcxa_encode(const void *pcm, int samples, int channels, int bits, const DcxaParams *params,
                uint8_t **out, size_t *out_size)
{
    static const DcxaParams defaults = DCXA_DEFAULTS;
    const DcxaParams *o = params ? params : &defaults;
    Packet k;
    DxaBuf *buf = NULL;                  /* [c] coder bytes, [channels + c] raw bits */
    int32_t **rpar = NULL;               /* repeat stage: 4 values per block, per channel */
    int ret = DCX_E_MEM, mid_side, shift, c, t, hdr, rep = 0;
    size_t size, pos, i;
    uint8_t *p;

    if (!pcm || !out || !out_size || samples < 1 || samples > DCXA_MAX_SAMPLES || channels < 1 || channels > 64 ||
        (bits != 16 && bits != 24 && bits != 32))
        return DCX_E_ARG;
    if (o->order < 1 || o->order > DXA_MAXK || o->short_taps < 0 || o->short_taps > 255 || o->refresh < 1 ||
        o->refresh > 65535 || o->long_taps < 0 || o->long_taps > 4096 || o->ridge < 0 || o->ridge > 65535 ||
        (o->version != 2 && o->version != 3) || (o->repeat && o->version < 3))
        return DCX_E_ARG;
    if (!dxa_fp_unfused()) return DCX_E_BUILD;

    memset(&k, 0, sizeof(k));
    k.C = channels; k.n = samples; k.v3 = o->version == 3;
    shift = bits == 16 ? 0 : 32 - bits;
    mid_side = o->mid_side && channels == 2 && bits < 32;
    k.par.K = o->order; k.par.B = o->refresh; k.par.L2 = o->long_taps; k.par.L3 = o->short_taps;
    k.par.lam = 0.997; k.par.mu2 = 0.004; k.par.mu3 = 0.008;
    if (k.v3) {                          /* the parameters as the decoder will read them from the header */
        uint8_t h[DXA3_HDR]; int b, sh;
        k.par3.K = o->order; k.par3.B = o->refresh; k.par3.L2 = o->long_taps; k.par3.L3 = o->short_taps;
        k.par3.lam = k.par.lam; k.par3.mu2 = k.par.mu2; k.par3.mu3 = k.par.mu3;
        k.par3.ridge = o->ridge; k.par3.flags = 0;
        dxa3_write_header(h, bits, shift, &k.par3);
        if (dxa3_read_header(h, &b, &sh, &k.par3) < 0) return DCX_E_ARG;
        k.par3.isa = use_avx2();
    }
    if ((ret = packet_alloc(&k)) < 0) goto end;
    ret = DCX_E_MEM;
    buf = (DxaBuf *)calloc(2 * (size_t)channels, sizeof(*buf));
    if (!buf) goto end;

    if (bits == 16) {
        const int16_t *in = (const int16_t *)pcm;
        for (t = 0; t < samples; t++) for (c = 0; c < channels; c++) k.x[c][t] = in[(size_t)t * channels + c];
    } else {
        const int32_t *in = (const int32_t *)pcm;
        for (t = 0; t < samples; t++) for (c = 0; c < channels; c++) {
            const int32_t v = in[(size_t)t * channels + c];
            if (shift && (v & ((1 << shift) - 1))) { ret = DCX_E_ARG; goto end; }
            k.x[c][t] = v >> shift;
        }
    }
    if (mid_side)                        /* lossless: mid = (L+R)>>1, side = L-R (side's low bit restores mid) */
        for (t = 0; t < samples; t++) {
            const int32_t l = k.x[0][t], r = k.x[1][t];
            k.x[0][t] = (l + r) >> 1;
            k.x[1][t] = l - r;
        }
    for (c = 0; c < channels; c++) {
        if (k.v3) dxa3_enc_init(&k.rc3[c], &buf[c], &buf[channels + c]);
        else      dxa_enc_init(&k.rc[c], &buf[c], &buf[channels + c]);
    }
    if (k.v3 && o->repeat) {             /* pass 1: residuals of the packet; then the search; pass 2: the coder */
        if ((ret = packet_run(&k, 3)) < 0) goto end;
        if (ret == 0) {
            int used = 0;
            ret = DCX_E_MEM;
            if (!(rpar = (int32_t **)calloc(channels, sizeof(*rpar)))) goto end;
            for (c = 0; c < channels; c++) {
                int u;
                if (!(rpar[c] = (int32_t *)calloc(samples / DXA3_RB + 1, 4 * sizeof(int32_t)))) goto end;
                if ((u = dxa3_repeat_search(k.x[c], k.e[c], samples, rpar[c])) < 0) goto end;
                used += u;
            }
            rep = used > 0;
        }
        if (rep) {
            for (c = 0; c < channels; c++)
                dxa3_code_residuals(&k.ch3[c], &k.rc3[c], k.e[c], c ? k.e[c - 1] : NULL, samples, rpar[c]);
        } else {                         /* nothing to gain (or a residual wider than 32 bits): plain packet */
            packet_free_channels(&k);
            if ((ret = packet_init_channels(&k)) < 0) goto end;
        }
    }
    if (!rep && (ret = packet_run(&k, 1)) < 0) goto end;
    ret = DCX_E_MEM;
    if (k.v3) k.par3.flags = rep ? DXA3_FLAG_REPEAT : 0;
    for (c = 0; c < channels; c++) {
        if (k.v3) {
            dxa3_enc_finish(&k.rc3[c]);
            if (k.rc3[c].err) goto end;
        } else
            dxa_enc_flush(&k.rc[c]);
        if (buf[c].err || buf[channels + c].err) goto end;
    }

    hdr = k.v3 ? DXA3_HDR : DXA_HDR;
    size = 1 + hdr + 4;
    for (c = 0; c < channels; c++) size += 8 + buf[c].n + buf[channels + c].n;
    if (!(p = (uint8_t *)malloc(size))) goto end;
    pos = 0;
    p[pos++] = (uint8_t)(1 | (mid_side << 1));
    if (k.v3) dxa3_write_header(p + pos, bits, shift, &k.par3);
    else      dxa_write_header(p + pos, bits, shift, &k.par);
    pos += hdr;
    put_le32(p + pos, (uint32_t)samples); pos += 4;
    for (c = 0; c < channels; c++)       /* coder bytes, then raw bits */
        for (i = c; i <= (size_t)channels + c; i += channels) {
            put_le32(p + pos, (uint32_t)buf[i].n); pos += 4;
            if (buf[i].n) memcpy(p + pos, buf[i].d, buf[i].n);
            pos += buf[i].n;
        }
    *out = p;
    *out_size = size;
    ret = 0;
end:
    if (buf) for (c = 0; c < 2 * channels; c++) free(buf[c].d);
    if (rpar) for (c = 0; c < channels; c++) free(rpar[c]);
    free(buf); free(rpar);
    packet_free(&k);
    return ret;
}

/* ------------------------------------------------------------------ decoder */
/* header of a packet: offset of the sample count, bits per sample, samples per channel */
static int packet_header(const uint8_t *p, size_t size, DxaPar *par, Dxa3Par *par3, int *v3, int *bits, int *samples)
{
    int shift;
    size_t pos = 1;
    uint32_t n;

    if (size < 5 || !(p[0] & 1)) return DCX_E_DATA;              /* every packet is self-contained */
    *v3 = size - pos >= 4 && p[pos + 3] == 3;                    /* the header's version byte: 2 or 3 */
    if (*v3) {
        if (size - pos < DXA3_HDR + 4 || dxa3_read_header(p + pos, bits, &shift, par3) < 0) return DCX_E_DATA;
        pos += DXA3_HDR;
    } else {
        if (size - pos < DXA_HDR + 4 || dxa_read_header(p + pos, bits, &shift, par) < 0) return DCX_E_DATA;
        pos += DXA_HDR;
    }
    if (!((*bits == 16 && shift == 0) || (*bits == 24 && shift == 8) || (*bits == 32 && shift == 0))) return DCX_E_DATA;
    n = get_le32(p + pos);
    if (n < 1 || n > DCXA_MAX_SAMPLES) return DCX_E_DATA;
    *samples = (int)n;
    return (int)pos;
}

int dcxa_packet_info(const uint8_t *packet, size_t size, int *samples, int *bits)
{
    DxaPar par; Dxa3Par par3; int v3, b, n, r;
    if (!packet) return DCX_E_ARG;
    if ((r = packet_header(packet, size, &par, &par3, &v3, &b, &n)) < 0) return r;
    if (samples) *samples = n;
    if (bits) *bits = b;
    return 0;
}

int dcxa_decode(const uint8_t *packet, size_t size, int channels, void *pcm, size_t capacity)
{
    Packet k;
    uint8_t *in = NULL;
    int ret, pos, bits, c, t, ms;
    size_t at;

    if (!packet || !pcm || channels < 1 || channels > 64 || size > 0x7FFFFFFF - DXA_PAD) return DCX_E_ARG;
    if (!dxa_fp_unfused()) return DCX_E_BUILD;
    memset(&k, 0, sizeof(k));
    k.C = channels;
    if ((pos = packet_header(packet, size, &k.par, &k.par3, &k.v3, &bits, &k.n)) < 0) return pos;
    ms = (packet[0] >> 1) & 1;
    if (ms && channels != 2) return DCX_E_DATA;
    if ((size_t)k.n > capacity) return DCX_E_ARG;
    if (k.v3) k.par3.isa = use_avx2();

    if (!(in = (uint8_t *)calloc(size + DXA_PAD, 1))) return DCX_E_MEM;
    memcpy(in, packet, size);
    if ((ret = packet_alloc(&k)) < 0) goto end;
    ret = DCX_E_DATA;
    at = (size_t)pos + 4;
    for (c = 0; c < channels; c++) {
        uint32_t len, blen;
        const uint8_t *coded;
        if (size - at < 4) goto end;
        len = get_le32(in + at); at += 4;
        if (len > size - at) goto end;
        coded = in + at; at += len;
        if (size - at < 4) goto end;
        blen = get_le32(in + at); at += 4;
        if (blen > size - at) goto end;
        if (k.v3) dxa3_dec_init(&k.rc3[c], coded, len, in + at, blen);
        else      dxa_dec_init(&k.rc[c], coded, len, in + at, blen);
        at += blen;
    }
    if (at != size) goto end;           /* bytes left over: not this channel count */
    if ((ret = packet_run(&k, 0)) < 0) goto end;
    if (ms)                              /* mid/side back to left/right */
        for (t = 0; t < k.n; t++) {
            const int64_t side = k.x[1][t], mid = ((int64_t)k.x[0][t] * 2) | (side & 1);
            k.x[0][t] = (int32_t)((mid + side) >> 1);
            k.x[1][t] = (int32_t)((mid - side) >> 1);
        }
    if (bits == 16) {
        int16_t *o = (int16_t *)pcm;
        for (t = 0; t < k.n; t++) for (c = 0; c < channels; c++) o[(size_t)t * channels + c] = (int16_t)k.x[c][t];
    } else {
        int32_t *o = (int32_t *)pcm;
        for (t = 0; t < k.n; t++) for (c = 0; c < channels; c++)
            o[(size_t)t * channels + c] = (int32_t)((uint32_t)k.x[c][t] << (32 - bits));
    }
    ret = k.n;
end:
    free(in);
    packet_free(&k);
    return ret;
}
