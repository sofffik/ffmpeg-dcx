/*
 * dcxv lossless planar video decoder, 8-bit and 10-bit samples (part of dcx)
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
 */

#include "dcxv_core.h"
#include "dcxv3.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "decode.h"
#include "dcx_formats.h"

#define MAXS 16

typedef struct DcxvDecSlice {
    DcxvModel m[3];
    uint8_t *modes[3];
    int8_t *mvx[3], *mvy[3];
    const uint8_t *data;
    uint32_t size;
    int y0[3], y1[3], err;
} DcxvDecSlice;

typedef struct DcxvDecContext {
    AVFrame *last;                    /* previous output frame (reference) */
    AVFrame *cur;
    int key, planes, pw[3], ph[3], nslices, ready, w, h, version, bits;
    enum AVPixelFormat fmt;
    DcxvDecSlice sl[MAXS];
    Dcxv3Dec *v3;                     /* version 3 */
    int v3ver, v3pairs, v3err[MAXS];
} DcxvDecContext;

static void free_slices(DcxvDecContext *s)
{
    int i, p;
    for (i = 0; i < MAXS; i++)
        for (p = 0; p < 3; p++) {
            dcxv_model_free(&s->sl[i].m[p]);
            av_freep(&s->sl[i].modes[p]);
            av_freep(&s->sl[i].mvx[p]);
            av_freep(&s->sl[i].mvy[p]);
        }
    if (s->v3) {
        dcxv3_dec_free(s->v3);
        av_freep(&s->v3);
    }
    s->ready = 0;
}

static av_cold int dcxv_decode_init(AVCodecContext *avctx)
{
    DcxvDecContext *s = avctx->priv_data;
    s->last = av_frame_alloc();
    if (!s->last)
        return AVERROR(ENOMEM);
    avctx->pix_fmt = AV_PIX_FMT_NONE;
    return 0;
}

static av_cold int dcxv_decode_close(AVCodecContext *avctx)
{
    DcxvDecContext *s = avctx->priv_data;
    free_slices(s);
    av_frame_free(&s->last);
    return 0;
}

/* 1 if the state (statistics, vectors, s->last) belongs to this layout; only then can a frame without the key flag use it */
static int same_layout(const AVCodecContext *avctx, const DcxvDecContext *s, enum AVPixelFormat fmt, int nslices, int version)
{
    return s->ready && s->fmt == fmt && s->nslices == nslices && s->w == avctx->width && s->h == avctx->height &&
           (version == 3) == (s->v3ver == 3);
}

static int setup(AVCodecContext *avctx, DcxvDecContext *s, enum AVPixelFormat fmt, int nslices)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(fmt);
    int i, p, lch = d->log2_chroma_h;
    if (same_layout(avctx, s, fmt, nslices, s->version))
        return 0;
    free_slices(s);
    av_frame_unref(s->last);                  /* the old picture does not fit the new layout */
    s->fmt = fmt; s->nslices = nslices; s->w = avctx->width; s->h = avctx->height;
    s->planes = d->nb_components;
    for (p = 0; p < s->planes; p++)
        dcx_plane_dims(d, avctx->width, avctx->height, p, &s->pw[p], &s->ph[p]);
    for (i = 0; i < nslices; i++) {
        int y0 = (avctx->height * i / nslices) & ~((1 << lch) - 1);
        int y1 = i == nslices - 1 ? avctx->height : (avctx->height * (i + 1) / nslices) & ~((1 << lch) - 1);
        for (p = 0; p < s->planes; p++) {
            int sh = (p == 1 || p == 2) ? lch : 0;
            s->sl[i].y0[p] = y0 >> sh;
            s->sl[i].y1[p] = i == nslices - 1 ? s->ph[p] : (y1 >> sh);
            if (s->version == 3)
                continue;
            if (dcxv_model_alloc(&s->sl[i].m[p]) < 0)
                return AVERROR(ENOMEM);
            {
                size_t nb = (size_t)((s->pw[p] + DCXV_BS - 1) / DCXV_BS) * ((s->sl[i].y1[p] - s->sl[i].y0[p] + DCXV_BS - 1) / DCXV_BS + 1);
                s->sl[i].modes[p] = av_mallocz(nb);
                s->sl[i].mvx[p] = av_mallocz(nb);
                s->sl[i].mvy[p] = av_mallocz(nb);
                if (!s->sl[i].modes[p] || !s->sl[i].mvx[p] || !s->sl[i].mvy[p])
                    return AVERROR(ENOMEM);
            }
        }
    }
    if (s->version == 3) {                    /* version 3: its own decoder state (dcxv3.h) */
        Dcxv3Geom g;
        memset(&g, 0, sizeof(g));
        g.bits = s->bits; g.planes = s->planes; g.ns = nslices;
        for (p = 0; p < s->planes; p++) { g.pw[p] = s->pw[p]; g.ph[p] = s->ph[p]; }
        for (i = 0; i < nslices; i++)
            for (p = 0; p < s->planes; p++) { g.y0[i][p] = s->sl[i].y0[p]; g.y1[i][p] = s->sl[i].y1[p]; }
        if (!(s->v3 = av_malloc(sizeof(*s->v3))))
            return AVERROR(ENOMEM);
        if (dcxv3_dec_init(s->v3, &g, -1) < 0)
            return AVERROR(ENOMEM);
    }
    s->v3ver = s->version;
    s->ready = 1;
    return 0;
}

/* version 3: one slice, or two slices decoded in lockstep */
static int decode_v3_job(AVCodecContext *avctx, void *arg)
{
    DcxvDecContext *s = avctx->priv_data;
    int j = *(const int *)arg, i0 = s->v3pairs ? 2 * j : j, cnt = s->v3pairs && i0 + 1 < s->nslices ? 2 : 1, p;
    void *cur[3];
    const void *ref[3];
    ptrdiff_t cs[3], rs[3];
    for (p = 0; p < 3; p++) {
        int sh = s->bits == 10;
        cur[p] = p < s->planes ? s->cur->data[p] : NULL;
        cs[p] = p < s->planes ? s->cur->linesize[p] >> sh : 0;
        ref[p] = !s->key && p < s->planes ? s->last->data[p] : NULL;
        rs[p] = !s->key && p < s->planes ? s->last->linesize[p] >> sh : 0;
    }
    s->v3err[j] = dcxv3_dec_slices(s->v3, i0, cnt, cur, cs, ref, rs) < 0;
    return 0;
}

static int decode_slice(AVCodecContext *avctx, void *arg)
{
    DcxvDecContext *s = avctx->priv_data;
    DcxvDecSlice *sl = arg;
    DcxCoder c;
    int p;
    dcx_dec_init(&c, sl->data, sl->size);
    for (p = 0; p < s->planes; p++) {
        if (s->key)
            dcxv_model_reset(&sl->m[p]);
        if (s->bits == 10) {                     /* 10-bit samples: 16-bit words, strides counted in samples */
            uint16_t *P = (uint16_t *)s->cur->data[p];
            ptrdiff_t ls = s->cur->linesize[p] / 2;
            if (s->key) {
                dcxv2_code_plane_10(&c, &sl->m[p], P, ls, s->pw[p], sl->y0[p], sl->y1[p], NULL, sl->modes[p], 0);
            } else {
                DcxvRef_10 r;
                r.Q = (const uint16_t *)s->last->data[p]; r.qs = s->last->linesize[p] / 2; r.w = s->pw[p]; r.h = s->ph[p];
                r.mvx = sl->mvx[p]; r.mvy = sl->mvy[p]; r.bw = (s->pw[p] + DCXV_BS - 1) / DCXV_BS; r.y0 = sl->y0[p];
                dcxv2_code_plane_10(&c, &sl->m[p], P, ls, s->pw[p], sl->y0[p], sl->y1[p], &r, sl->modes[p], 0);
            }
            continue;
        }
        if (s->version == 1) {                   /* version 1 files: previous frame at the same place */
            const uint8_t *Q = s->key ? NULL : s->last->data[p];
            dcxv_code_plane(&c, &sl->m[p], s->cur->data[p], s->cur->linesize[p], s->pw[p], sl->y0[p], sl->y1[p],
                            Q, Q ? s->last->linesize[p] : 0, sl->modes[p], 0);
        } else if (s->key) {
            dcxv2_code_plane(&c, &sl->m[p], s->cur->data[p], s->cur->linesize[p], s->pw[p], sl->y0[p], sl->y1[p],
                             NULL, sl->modes[p], 0);
        } else {
            DcxvRef r;
            r.Q = s->last->data[p]; r.qs = s->last->linesize[p]; r.w = s->pw[p]; r.h = s->ph[p];
            r.mvx = sl->mvx[p]; r.mvy = sl->mvy[p]; r.bw = (s->pw[p] + DCXV_BS - 1) / DCXV_BS; r.y0 = sl->y0[p];
            dcxv2_code_plane(&c, &sl->m[p], s->cur->data[p], s->cur->linesize[p], s->pw[p], sl->y0[p], sl->y1[p],
                             &r, sl->modes[p], 0);
        }
    }
    return 0;
}

static int dcxv_decode(AVCodecContext *avctx, AVFrame *frame, int *got_frame, AVPacket *avpkt)
{
    DcxvDecContext *s = avctx->priv_data;
    const uint8_t *b = avpkt->data;
    int n = avpkt->size, code, nslices, i, pos = 4, ret, version, key;

    if (n < 4 || b[1] < 1 || b[1] > 3)
        return AVERROR_INVALIDDATA;
    version = b[1];
    code = b[2];
    nslices = b[3];
    if (code < 1 || code >= FF_ARRAY_ELEMS(dcx_code_fmt) || nslices < 1 || nslices > MAXS)
        return AVERROR_INVALIDDATA;
    if (version == 1 && code >= DCX_NFMT8)   /* version 1 files are 8-bit only */
        return AVERROR_INVALIDDATA;
    key = b[0] & 1;
    /* need a keyframe first, and one of the same format, size, slice count and version: all but the size come from the
     * packet, so a damaged or crafted file can change them between two frames. Checked before anything in s is changed. */
    if (!key && (!s->last->data[0] || !same_layout(avctx, s, dcx_code_fmt[code], nslices, version)))
        return AVERROR_INVALIDDATA;
    s->version = version;
    s->bits = dcx_code_bits(code);
    s->key = key;
    avctx->pix_fmt = dcx_code_fmt[code];
    avctx->bits_per_raw_sample = s->bits;
    if ((ret = setup(avctx, s, avctx->pix_fmt, nslices)) < 0)
        return ret;
    if (s->version == 3) {
        int nj, args[MAXS], r = dcxv3_dec_packet(s->v3, b, n);
        if (r == -2)
            return AVERROR(ENOMEM);
        if (r < 0)
            return AVERROR_INVALIDDATA;
        if ((ret = ff_get_buffer(avctx, frame, AV_GET_BUFFER_FLAG_REF)) < 0)
            return ret;
        s->cur = frame;
        s->v3pairs = dcxv3_use_pairs(nslices, FFMIN(avctx->thread_count > 0 ? avctx->thread_count : 1, nslices));
        nj = s->v3pairs ? (nslices + 1) / 2 : nslices;
        for (i = 0; i < nj; i++) args[i] = i;
        avctx->execute(avctx, decode_v3_job, args, NULL, nj, sizeof(int));
        for (i = 0; i < nj; i++)
            if (s->v3err[i])
                return AVERROR_INVALIDDATA;
        goto done;
    }
    for (i = 0; i < nslices; i++) {
        uint32_t len;
        if (n - pos < 4)
            return AVERROR_INVALIDDATA;
        len = AV_RL32(b + pos);
        pos += 4;
        if (len > (uint32_t)(n - pos))
            return AVERROR_INVALIDDATA;
        s->sl[i].data = b + pos;
        s->sl[i].size = len;
        pos += len;
    }
    if ((ret = ff_get_buffer(avctx, frame, AV_GET_BUFFER_FLAG_REF)) < 0)
        return ret;
    s->cur = frame;
    avctx->execute(avctx, decode_slice, s->sl, NULL, nslices, sizeof(DcxvDecSlice));
done:
    av_frame_unref(s->last);
    if ((ret = av_frame_ref(s->last, frame)) < 0)
        return ret;
    frame->pict_type = s->key ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_P;
    if (s->key)
        frame->flags |= AV_FRAME_FLAG_KEY;
    else
        frame->flags &= ~AV_FRAME_FLAG_KEY;
    *got_frame = 1;
    return avpkt->size;
}

static void dcxv_flush(AVCodecContext *avctx)
{
    DcxvDecContext *s = avctx->priv_data;
    av_frame_unref(s->last);
}

const FFCodec ff_dcxv_decoder = {
    .p.name         = "dcxv",
    CODEC_LONG_NAME("dcxv lossless video, 8-bit and 10-bit (dcx with motion-compensated prediction)"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_DCXV,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_SLICE_THREADS,
    .priv_data_size = sizeof(DcxvDecContext),
    .init           = dcxv_decode_init,
    .close          = dcxv_decode_close,
    .flush          = dcxv_flush,
    FF_CODEC_DECODE_CB(dcxv_decode),
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
};
