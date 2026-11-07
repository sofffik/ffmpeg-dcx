/*
 * dcxv lossless 8-bit planar video encoder (part of dcx)
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * Packet: [flags: bit0 keyframe][version 1][format code][slices] then per slice [u32le size][range-coder bytes].
 * A keyframe resets all learned state and uses no previous frame; other frames use the previous frame.
 */

#include "dcxv_core.h"
#include "libavutil/imgutils.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "encode.h"
#include "dcx_formats.h"

#define MAXS 16

typedef struct DcxvSlice {
    DcxvModel m[3];
    uint8_t *modes[3];
    DcxBuf out;
    int y0[3], y1[3];
} DcxvSlice;

typedef struct DcxvEncContext {
    int nslices, gop, frame_no, code, planes, pw[3], ph[3];
    uint8_t *prev[3];                 /* copy of the previous frame */
    const AVFrame *cur;
    int key;
    DcxvSlice sl[MAXS];
} DcxvEncContext;

static av_cold int dcxv_encode_close(AVCodecContext *avctx)
{
    DcxvEncContext *s = avctx->priv_data;
    int i, p;
    for (i = 0; i < MAXS; i++)
        for (p = 0; p < 3; p++) {
            dcxv_model_free(&s->sl[i].m[p]);
            av_freep(&s->sl[i].modes[p]);
        }
    for (p = 0; p < 3; p++)
        av_freep(&s->prev[p]);
    return 0;
}

static av_cold int dcxv_encode_init(AVCodecContext *avctx)
{
    DcxvEncContext *s = avctx->priv_data;
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(avctx->pix_fmt);
    int i, p, lch = d->log2_chroma_h;

    s->code = dcx_format_code(avctx->pix_fmt);
    if (s->code <= 0)
        return AVERROR(EINVAL);
    s->planes = d->nb_components;
    s->gop = avctx->gop_size > 0 ? avctx->gop_size : 12;
    s->nslices = avctx->slices > 0 ? avctx->slices : 4;
    s->nslices = FFMIN(s->nslices, MAXS);
    s->nslices = FFMAX(1, FFMIN(s->nslices, avctx->height / (2 * DCXV_BS)));
    for (p = 0; p < s->planes; p++) {
        dcx_plane_dims(d, avctx->width, avctx->height, p, &s->pw[p], &s->ph[p]);
        s->prev[p] = av_malloc((size_t)s->pw[p] * s->ph[p]);
        if (!s->prev[p])
            return AVERROR(ENOMEM);
    }
    for (i = 0; i < s->nslices; i++) {
        int y0 = (avctx->height * i / s->nslices) & ~((1 << lch) - 1);
        int y1 = i == s->nslices - 1 ? avctx->height : (avctx->height * (i + 1) / s->nslices) & ~((1 << lch) - 1);
        for (p = 0; p < s->planes; p++) {
            int sh = (p == 1 || p == 2) ? lch : 0;
            s->sl[i].y0[p] = y0 >> sh;
            s->sl[i].y1[p] = i == s->nslices - 1 ? s->ph[p] : (y1 >> sh);
            if (dcxv_model_alloc(&s->sl[i].m[p]) < 0)
                return AVERROR(ENOMEM);
            s->sl[i].modes[p] = av_malloc((size_t)((s->pw[p] + DCXV_BS - 1) / DCXV_BS) * ((s->sl[i].y1[p] - s->sl[i].y0[p] + DCXV_BS - 1) / DCXV_BS + 1));
            if (!s->sl[i].modes[p])
                return AVERROR(ENOMEM);
        }
    }
    return 0;
}

static int encode_slice(AVCodecContext *avctx, void *arg)
{
    DcxvEncContext *s = avctx->priv_data;
    DcxvSlice *sl = arg;
    const AVFrame *f = s->cur;
    DcxCoder c;
    int p;

    memset(&sl->out, 0, sizeof(sl->out));
    dcx_enc_init(&c, &sl->out);
    for (p = 0; p < s->planes; p++) {
        uint8_t *P = f->data[p];
        const uint8_t *Q = s->key ? NULL : s->prev[p];
        if (s->key)
            dcxv_model_reset(&sl->m[p]);
        if (Q)
            dcxv_decide(P, f->linesize[p], Q, s->pw[p], s->pw[p], sl->y0[p], sl->y1[p], sl->modes[p]);
        dcxv_code_plane(&c, &sl->m[p], P, f->linesize[p], s->pw[p], sl->y0[p], sl->y1[p], Q, s->pw[p], sl->modes[p], 1);
    }
    dcx_enc_flush(&c);
    return sl->out.err ? AVERROR(ENOMEM) : 0;
}

static int dcxv_encode(AVCodecContext *avctx, AVPacket *pkt, const AVFrame *frame, int *got_packet)
{
    DcxvEncContext *s = avctx->priv_data;
    int i, p, y, ret;
    int64_t size = 4;
    uint8_t *q;

    s->cur = frame;
    s->key = s->frame_no % s->gop == 0;
    avctx->execute(avctx, encode_slice, s->sl, NULL, s->nslices, sizeof(DcxvSlice));
    for (i = 0; i < s->nslices; i++) {
        if (s->sl[i].out.err) {
            ret = AVERROR(ENOMEM);
            goto fail;
        }
        size += 4 + s->sl[i].out.n;
    }
    if ((ret = ff_get_encode_buffer(avctx, pkt, size, 0)) < 0)
        goto fail;
    q = pkt->data;
    *q++ = (uint8_t)s->key;
    *q++ = 1;
    *q++ = (uint8_t)s->code;
    *q++ = (uint8_t)s->nslices;
    for (i = 0; i < s->nslices; i++) {
        AV_WL32(q, (uint32_t)s->sl[i].out.n);
        q += 4;
        memcpy(q, s->sl[i].out.d, s->sl[i].out.n);
        q += s->sl[i].out.n;
    }
    for (p = 0; p < s->planes; p++)
        for (y = 0; y < s->ph[p]; y++)
            memcpy(s->prev[p] + (size_t)y * s->pw[p], frame->data[p] + (ptrdiff_t)y * frame->linesize[p], s->pw[p]);
    if (s->key)
        pkt->flags |= AV_PKT_FLAG_KEY;
    s->frame_no++;
    *got_packet = 1;
    ret = 0;
fail:
    for (i = 0; i < s->nslices; i++) {
        free(s->sl[i].out.d);
        s->sl[i].out.d = NULL;
    }
    return ret;
}

const FFCodec ff_dcxv_encoder = {
    .p.name         = "dcxv",
    CODEC_LONG_NAME("dcxv lossless 8-bit video (dcx with previous-frame prediction)"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_DCXV,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_SLICE_THREADS |
                      AV_CODEC_CAP_ENCODER_REORDERED_OPAQUE,
    .priv_data_size = sizeof(DcxvEncContext),
    .init           = dcxv_encode_init,
    FF_CODEC_ENCODE_CB(dcxv_encode),
    .close          = dcxv_encode_close,
    .p.pix_fmts     = (const enum AVPixelFormat[]){
        AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV422P, AV_PIX_FMT_YUV444P, AV_PIX_FMT_GRAY8, AV_PIX_FMT_NONE
    },
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
};
