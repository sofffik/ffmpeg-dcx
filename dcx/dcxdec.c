/*
 * dcx lossless decoder: 32-bit float depth (grayf32le) and 8-bit planar colour video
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

#include "dcx_core.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "decode.h"
#include "thread.h"
#include "dcx_formats.h"

static av_cold int dcx_decode_init(AVCodecContext *avctx)
{
    /* the pixel format is in each packet's first byte; leaving it unset makes probing decode a frame to find it */
    avctx->pix_fmt = AV_PIX_FMT_NONE;
    return 0;
}

static int dcx_decode_planar(AVCodecContext *avctx, AVFrame *frame, const uint8_t *s, int n)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(avctx->pix_fmt);
    uint32_t *w, len;
    int p, x, y, pw, ph, pos = 1, ret;

    if ((ret = ff_thread_get_buffer(avctx, frame, 0)) < 0)
        return ret;
    for (p = 0; p < d->nb_components; p++) {
        dcx_plane_dims(d, avctx->width, avctx->height, p, &pw, &ph);
        if (n - pos < 4)
            return AVERROR_INVALIDDATA;
        len = AV_RL32(s + pos);
        pos += 4;
        if (len > (uint32_t)(n - pos))
            return AVERROR_INVALIDDATA;
        w = av_malloc_array((size_t)pw * ph, sizeof(*w));
        if (!w)
            return AVERROR(ENOMEM);
        if (dcx_decode_frame(s + pos, len, pw, ph, w, pw) < 0) {
            av_free(w);
            return AVERROR_INVALIDDATA;
        }
        for (y = 0; y < ph; y++)
            for (x = 0; x < pw; x++) {
                uint32_t v = w[(size_t)y * pw + x];
                if (v > 255) {
                    av_free(w);
                    return AVERROR_INVALIDDATA;
                }
                frame->data[p][(ptrdiff_t)y * frame->linesize[p] + x] = (uint8_t)v;
            }
        av_free(w);
        pos += len;
    }
    return 0;
}

static int dcx_decode(AVCodecContext *avctx, AVFrame *frame,
                      int *got_frame, AVPacket *avpkt)
{
    int ret;

    if (avpkt->size < 1 || avctx->width <= 0 || avctx->height <= 0)
        return AVERROR_INVALIDDATA;
    if (avpkt->data[0] & 0x80) {                 /* 8-bit planar colour */
        int code = avpkt->data[0] & 0x7F;
        if (code < 1 || code >= DCX_NFMT8)             /* dcx has no 10-bit mode */
            return AVERROR_INVALIDDATA;
        avctx->pix_fmt = dcx_code_fmt[code];
        if ((ret = dcx_decode_planar(avctx, frame, avpkt->data, avpkt->size)) < 0)
            return ret;
    } else {                                     /* float32 depth */
        avctx->pix_fmt = AV_PIX_FMT_GRAYF32LE;
        if ((ret = ff_thread_get_buffer(avctx, frame, 0)) < 0)
            return ret;
        if (dcx_decode_frame(avpkt->data, avpkt->size, avctx->width, avctx->height,
                             (uint32_t *)frame->data[0], frame->linesize[0] / 4) < 0)
            return AVERROR_INVALIDDATA;
    }
    frame->pict_type = AV_PICTURE_TYPE_I;
    frame->flags    |= AV_FRAME_FLAG_KEY;
    *got_frame       = 1;
    return avpkt->size;
}

const FFCodec ff_dcx_decoder = {
    .p.name         = "dcx",
    CODEC_LONG_NAME("dcx lossless (float32 depth, 8-bit planar colour)"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_DCX,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_FRAME_THREADS,
    .init           = dcx_decode_init,
    FF_CODEC_DECODE_CB(dcx_decode),
};
