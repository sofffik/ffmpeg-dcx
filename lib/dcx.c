/*
 * libdcx implementation: the same coders as the FFmpeg dcx/dcxv codecs (the headers in dcx/), without FFmpeg.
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
 * The encoder codes frames one after the other; the FFmpeg encoder overlaps the motion search of frame N+1 with
 * the coding of frame N, which (by design) does not change the bytes, so both write identical packets.
 */
#define LIBDCX_BUILD
#include <stdlib.h>
#include <string.h>
#include "dcx.h"
#include "../dcx/dcx_core.h"
#include "../dcx/dcxv_core.h"

#define MAXS 16

const char *dcx_version(void) { return "1.2.1"; }
void dcx_free(void *p) { free(p); }

/* ------------------------------------------------------------------ depth */
int dcx_depth_encode(const float *px, int width, int height, ptrdiff_t stride, uint8_t **out, size_t *out_size)
{
    DcxBuf b;
    if (!px || width <= 0 || height <= 0 || stride < width || !out || !out_size) return DCX_E_ARG;
    memset(&b, 0, sizeof(b));
    if (dcx_encode_frame((const uint32_t *)px, width, height, (int)stride, &b) < 0 || b.err) { free(b.d); return DCX_E_MEM; }
    *out = b.d;
    *out_size = b.n;
    return 0;
}

int dcx_depth_decode(const uint8_t *in, size_t size, int width, int height, float *px, ptrdiff_t stride)
{
    if (!in || !size || width <= 0 || height <= 0 || stride < width || !px) return DCX_E_ARG;
    return dcx_decode_frame(in, size, width, height, (uint32_t *)px, (int)stride) < 0 ? DCX_E_DATA : 0;
}

/* ------------------------------------------------------------------ video: layout shared by encoder and decoder */
typedef struct Layout {
    int w, h, format, bits, planes, lcw, lch, ns, pw[3], ph[3], y0[MAXS][3], y1[MAXS][3];
} Layout;

static int format_info(int f, int *bits, int *planes, int *lcw, int *lch)
{
    if (f < 1 || f > 8) return -1;
    *bits = f >= 5 ? 10 : 8;
    switch ((f - 1) % 4) {
    case 0: *planes = 3; *lcw = 1; *lch = 1; break;     /* 4:2:0 */
    case 1: *planes = 3; *lcw = 1; *lch = 0; break;     /* 4:2:2 */
    case 2: *planes = 3; *lcw = 0; *lch = 0; break;     /* 4:4:4 */
    default: *planes = 1; *lcw = 0; *lch = 0; break;    /* grey */
    }
    return 0;
}

/* the slice split of libavcodec/dcxvenc.c and dcxvdec.c */
static int layout(Layout *L, int w, int h, int format, int ns)
{
    int i, p;
    if (w <= 0 || h <= 0 || format_info(format, &L->bits, &L->planes, &L->lcw, &L->lch) < 0) return -1;
    L->w = w; L->h = h; L->format = format;
    if (ns > MAXS) ns = MAXS;
    if (ns > h / (2 * DCXV_BS)) ns = h / (2 * DCXV_BS);
    if (ns < 1) ns = 1;
    L->ns = ns;
    for (p = 0; p < L->planes; p++) {
        L->pw[p] = p ? (w + (1 << L->lcw) - 1) >> L->lcw : w;
        L->ph[p] = p ? (h + (1 << L->lch) - 1) >> L->lch : h;
    }
    for (i = 0; i < ns; i++) {
        int m = ~((1 << L->lch) - 1);
        int y0 = (h * i / ns) & m, y1 = i == ns - 1 ? h : (h * (i + 1) / ns) & m;
        for (p = 0; p < L->planes; p++) {
            int sh = p ? L->lch : 0;
            L->y0[i][p] = y0 >> sh;
            L->y1[i][p] = i == ns - 1 ? L->ph[p] : y1 >> sh;
        }
    }
    return 0;
}

typedef struct SliceState {
    DcxvModel m[3];
    uint8_t *modes[3];
    int8_t *mvx[3], *mvy[3];
} SliceState;

static int slices_alloc(SliceState *s, const Layout *L)
{
    int i, p;
    for (i = 0; i < L->ns; i++)
        for (p = 0; p < L->planes; p++) {
            size_t nb = (size_t)((L->pw[p] + DCXV_BS - 1) / DCXV_BS) * ((L->y1[i][p] - L->y0[i][p] + DCXV_BS - 1) / DCXV_BS + 1);
            if (dcxv_model_alloc(&s[i].m[p]) < 0) return -1;
            s[i].modes[p] = calloc(nb, 1); s[i].mvx[p] = calloc(nb, 1); s[i].mvy[p] = calloc(nb, 1);
            if (!s[i].modes[p] || !s[i].mvx[p] || !s[i].mvy[p]) return -1;
        }
    return 0;
}

static void slices_free(SliceState *s)
{
    int i, p;
    for (i = 0; i < MAXS; i++)
        for (p = 0; p < 3; p++) {
            dcxv_model_free(&s[i].m[p]);
            free(s[i].modes[p]); free(s[i].mvx[p]); free(s[i].mvy[p]);
            s[i].modes[p] = NULL; s[i].mvx[p] = s[i].mvy[p] = NULL;
        }
}

/* frame buffers owned by the library: tightly packed planes */
static int frames_alloc(void *buf[3], const Layout *L)
{
    int p;
    for (p = 0; p < L->planes; p++)
        if (!(buf[p] = calloc((size_t)L->pw[p] * L->ph[p], L->bits == 10 ? 2 : 1))) return -1;
    return 0;
}

static void copy_in(void *dst[3], const void *const src[3], const ptrdiff_t st[3], const Layout *L)
{
    int p, y, bps = L->bits == 10 ? 2 : 1;
    for (p = 0; p < L->planes; p++)
        for (y = 0; y < L->ph[p]; y++)
            memcpy((uint8_t *)dst[p] + (size_t)y * L->pw[p] * bps, (const uint8_t *)src[p] + y * st[p], (size_t)L->pw[p] * bps);
}

/* code one plane of one slice; ref == NULL for keyframes. enc = 1 encode, 0 decode. */
static void code_slice_plane(DcxCoder *c, SliceState *s, const Layout *L, int i, int p, void *cur, const void *ref, int enc)
{
    int bw = (L->pw[p] + DCXV_BS - 1) / DCXV_BS;
    if (L->bits == 10) {
        DcxvRef_10 r;
        if (ref) {
            r.Q = (const uint16_t *)ref; r.qs = L->pw[p]; r.w = L->pw[p]; r.h = L->ph[p];
            r.mvx = s[i].mvx[p]; r.mvy = s[i].mvy[p]; r.bw = bw; r.y0 = L->y0[i][p];
        }
        dcxv2_code_plane_10(c, &s[i].m[p], (uint16_t *)cur, L->pw[p], L->pw[p], L->y0[i][p], L->y1[i][p], ref ? &r : NULL,
                            s[i].modes[p], enc);
    } else {
        DcxvRef r;
        if (ref) {
            r.Q = (const uint8_t *)ref; r.qs = L->pw[p]; r.w = L->pw[p]; r.h = L->ph[p];
            r.mvx = s[i].mvx[p]; r.mvy = s[i].mvy[p]; r.bw = bw; r.y0 = L->y0[i][p];
        }
        dcxv2_code_plane(c, &s[i].m[p], (uint8_t *)cur, L->pw[p], L->pw[p], L->y0[i][p], L->y1[i][p], ref ? &r : NULL,
                         s[i].modes[p], enc);
    }
}

static void search_slice_plane(SliceState *s, const Layout *L, int i, int p, const void *cur, const void *ref, int full)
{
    int bw = (L->pw[p] + DCXV_BS - 1) / DCXV_BS;
    if (L->bits == 10) {
        DcxvRef_10 r;
        r.Q = (const uint16_t *)ref; r.qs = L->pw[p]; r.w = L->pw[p]; r.h = L->ph[p];
        r.mvx = s[i].mvx[p]; r.mvy = s[i].mvy[p]; r.bw = bw; r.y0 = L->y0[i][p];
        dcxv2_decide_10((const uint16_t *)cur, L->pw[p], L->pw[p], L->y1[i][p], &r, s[i].modes[p], full);
    } else {
        DcxvRef r;
        r.Q = (const uint8_t *)ref; r.qs = L->pw[p]; r.w = L->pw[p]; r.h = L->ph[p];
        r.mvx = s[i].mvx[p]; r.mvy = s[i].mvy[p]; r.bw = bw; r.y0 = L->y0[i][p];
        dcxv2_decide((const uint8_t *)cur, L->pw[p], L->pw[p], L->y1[i][p], &r, s[i].modes[p], full);
    }
}

/* ------------------------------------------------------------------ encoder */
struct DcxvEncoder {
    Layout L;
    int gop, full;
    long long n;
    void *cur[3], *prev[3];
    SliceState s[MAXS];
};

void dcxv_encoder_free(DcxvEncoder *e)
{
    int p;
    if (!e) return;
    slices_free(e->s);
    for (p = 0; p < 3; p++) { free(e->cur[p]); free(e->prev[p]); }
    free(e);
}

DcxvEncoder *dcxv_encoder_create(int width, int height, int format, int gop, int slices, int exhaustive)
{
    DcxvEncoder *e = calloc(1, sizeof(*e));
    if (!e) return NULL;
    if (layout(&e->L, width, height, format, slices > 0 ? slices : 4) < 0) { free(e); return NULL; }
    e->gop = gop > 0 ? gop : 12;
    e->full = exhaustive ? 1 : 0;
    if (slices_alloc(e->s, &e->L) < 0 || frames_alloc(e->cur, &e->L) < 0 || frames_alloc(e->prev, &e->L) < 0) {
        dcxv_encoder_free(e);
        return NULL;
    }
    return e;
}

int dcxv_encode(DcxvEncoder *e, const void *const planes[3], const ptrdiff_t strides[3],
                uint8_t **packet, size_t *packet_size, int *keyframe)
{
    const Layout *L;
    DcxBuf out[MAXS];
    int i, p, key;
    size_t size = 4;
    uint8_t *q;
    if (!e || !planes || !strides || !packet || !packet_size) return DCX_E_ARG;
    L = &e->L;
    for (p = 0; p < L->planes; p++) if (!planes[p]) return DCX_E_ARG;
    copy_in(e->cur, planes, strides, L);
    key = e->n % e->gop == 0;
    memset(out, 0, sizeof(out));
    for (i = 0; i < L->ns; i++) {
        DcxCoder c;
        if (!key)
            for (p = 0; p < L->planes; p++) search_slice_plane(e->s, L, i, p, e->cur[p], e->prev[p], e->full);
        dcx_enc_init(&c, &out[i]);
        for (p = 0; p < L->planes; p++) {
            if (key) dcxv_model_reset(&e->s[i].m[p]);
            code_slice_plane(&c, e->s, L, i, p, e->cur[p], key ? NULL : e->prev[p], 1);
        }
        dcx_enc_flush(&c);
        if (out[i].err) { for (p = 0; p <= i; p++) free(out[p].d); return DCX_E_MEM; }
        size += 4 + out[i].n;
    }
    if (!(q = malloc(size))) { for (i = 0; i < L->ns; i++) free(out[i].d); return DCX_E_MEM; }
    *packet = q;
    *packet_size = size;
    *q++ = (uint8_t)key;
    *q++ = 2;                                  /* bitstream version 2 */
    *q++ = (uint8_t)L->format;
    *q++ = (uint8_t)L->ns;
    for (i = 0; i < L->ns; i++) {
        uint32_t n = (uint32_t)out[i].n;
        q[0] = (uint8_t)n; q[1] = (uint8_t)(n >> 8); q[2] = (uint8_t)(n >> 16); q[3] = (uint8_t)(n >> 24);
        q += 4;
        memcpy(q, out[i].d, out[i].n);
        q += out[i].n;
        free(out[i].d);
    }
    for (p = 0; p < L->planes; p++) { void *t = e->prev[p]; e->prev[p] = e->cur[p]; e->cur[p] = t; }
    e->n++;
    if (keyframe) *keyframe = key;
    return 0;
}

/* ------------------------------------------------------------------ decoder */
struct DcxvDecoder {
    Layout L;
    int ready, have_ref;
    void *cur[3], *prev[3];
    SliceState s[MAXS];
};

void dcxv_decoder_free(DcxvDecoder *d)
{
    int p;
    if (!d) return;
    slices_free(d->s);
    for (p = 0; p < 3; p++) { free(d->cur[p]); free(d->prev[p]); }
    free(d);
}

DcxvDecoder *dcxv_decoder_create(int width, int height)
{
    DcxvDecoder *d;
    if (width <= 0 || height <= 0) return NULL;
    if (!(d = calloc(1, sizeof(*d)))) return NULL;
    d->L.w = width; d->L.h = height;
    return d;
}

int dcxv_packet_format(const uint8_t *b, size_t n)
{
    if (!b || n < 4 || b[1] != 2 || b[2] < 1 || b[2] > 8 || b[3] < 1 || b[3] > MAXS) return DCX_E_DATA;
    return b[2];
}

int dcxv_decode(DcxvDecoder *d, const uint8_t *b, size_t n, void *const planes[3], const ptrdiff_t strides[3], int *format)
{
    const uint8_t *data[MAXS];
    uint32_t len[MAXS];
    size_t pos = 4;
    int i, p, key, fmt, ns, bps;
    Layout *L;
    if (!d || !b || !planes || !strides) return DCX_E_ARG;
    if ((fmt = dcxv_packet_format(b, n)) < 0) return fmt;
    key = b[0] & 1;
    ns = b[3];
    L = &d->L;
    if (!d->ready || L->format != fmt || L->ns != ns) {      /* (re)build the layout for this stream */
        int w = L->w, h = L->h;
        Layout nl;
        if (layout(&nl, w, h, fmt, ns) < 0 || nl.ns != ns) return DCX_E_DATA;
        slices_free(d->s);
        for (p = 0; p < 3; p++) { free(d->cur[p]); free(d->prev[p]); d->cur[p] = d->prev[p] = NULL; }
        *L = nl;
        if (slices_alloc(d->s, L) < 0 || frames_alloc(d->cur, L) < 0 || frames_alloc(d->prev, L) < 0) { d->ready = 0; return DCX_E_MEM; }
        d->ready = 1;
        d->have_ref = 0;
    }
    if (!key && !d->have_ref) return DCX_E_ORDER;
    for (p = 0; p < L->planes; p++) if (!planes[p]) return DCX_E_ARG;
    for (i = 0; i < ns; i++) {
        if (n - pos < 4) return DCX_E_DATA;
        len[i] = b[pos] | (b[pos + 1] << 8) | (b[pos + 2] << 16) | ((uint32_t)b[pos + 3] << 24);
        pos += 4;
        if (len[i] > n - pos) return DCX_E_DATA;
        data[i] = b + pos;
        pos += len[i];
    }
    for (i = 0; i < ns; i++) {
        DcxCoder c;
        dcx_dec_init(&c, data[i], len[i]);
        for (p = 0; p < L->planes; p++) {
            if (key) dcxv_model_reset(&d->s[i].m[p]);
            code_slice_plane(&c, d->s, L, i, p, d->cur[p], key ? NULL : d->prev[p], 0);
        }
    }
    bps = L->bits == 10 ? 2 : 1;
    for (p = 0; p < L->planes; p++) {
        int y;
        for (y = 0; y < L->ph[p]; y++)
            memcpy((uint8_t *)planes[p] + y * strides[p], (uint8_t *)d->cur[p] + (size_t)y * L->pw[p] * bps, (size_t)L->pw[p] * bps);
        { void *t = d->prev[p]; d->prev[p] = d->cur[p]; d->cur[p] = t; }
    }
    d->have_ref = 1;
    if (format) *format = fmt;
    return 0;
}
