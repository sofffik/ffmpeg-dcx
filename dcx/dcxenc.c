/*
 * dcx lossless encoder: 32-bit float depth (grayf32le) and 8-bit planar colour video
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
 * Packet layouts:
 *   grayf32le : [predictor byte 0..2][range-coder bytes]                 (original dcx sample)
 *   8-bit planar (yuv420p, yuv422p, yuv444p, gray):
 *               [0x80 | format code] then per plane: [u32le size][dcx sample of that plane]
 *               each 8-bit sample is coded as the same integer in a 32-bit word.
 */

#include "dcx_core.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "encode.h"
#include "dcx_formats.h"

static int dcx_encode_planar(AVCodecContext *avctx, AVPacket *pkt, const AVFrame *frame, int code)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(avctx->pix_fmt);
    DcxBuf all, b;
    uint32_t *w = NULL;
    int p, x, y, pw, ph, ret = 0;

    memset(&all, 0, sizeof(all));
    dcx_put(&all, (uint8_t)(0x80 | code));
    for (p = 0; p < d->nb_components; p++) {
        dcx_plane_dims(d, avctx->width, avctx->height, p, &pw, &ph);
        w = av_malloc_array((size_t)pw * ph, sizeof(*w));
        if (!w) { ret = AVERROR(ENOMEM); goto end; }
        for (y = 0; y < ph; y++)
            for (x = 0; x < pw; x++)
                w[(size_t)y * pw + x] = frame->data[p][(ptrdiff_t)y * frame->linesize[p] + x];
        if (dcx_encode_frame(w, pw, ph, pw, &b) < 0) { free(b.d); ret = AVERROR(ENOMEM); goto end; }
        av_freep(&w);
        dcx_put(&all, (uint8_t)b.n); dcx_put(&all, (uint8_t)(b.n >> 8));
        dcx_put(&all, (uint8_t)(b.n >> 16)); dcx_put(&all, (uint8_t)(b.n >> 24));
        for (x = 0; x < (int)b.n; x++)
            dcx_put(&all, b.d[x]);
        free(b.d);
    }
    if (all.err) { ret = AVERROR(ENOMEM); goto end; }
    if ((ret = ff_get_encode_buffer(avctx, pkt, all.n, 0)) < 0)
        goto end;
    memcpy(pkt->data, all.d, all.n);
end:
    av_freep(&w);
    free(all.d);
    return ret;
}

static int dcx_encode(AVCodecContext *avctx, AVPacket *pkt,
                      const AVFrame *frame, int *got_packet)
{
    DcxBuf b;
    int ret, code = dcx_format_code(avctx->pix_fmt);

    if (code > 0) {
        if ((ret = dcx_encode_planar(avctx, pkt, frame, code)) < 0)
            return ret;
    } else {
        if (dcx_encode_frame((const uint32_t *)frame->data[0], avctx->width, avctx->height,
                             frame->linesize[0] / 4, &b) < 0) {
            free(b.d);
            return AVERROR(ENOMEM);
        }
        if ((ret = ff_get_encode_buffer(avctx, pkt, b.n, 0)) < 0) {
            free(b.d);
            return ret;
        }
        memcpy(pkt->data, b.d, b.n);
        free(b.d);
    }
    pkt->flags |= AV_PKT_FLAG_KEY;
    *got_packet = 1;
    return 0;
}

const FFCodec ff_dcx_encoder = {
    .p.name         = "dcx",
    CODEC_LONG_NAME("dcx lossless (float32 depth, 8-bit planar colour)"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_DCX,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_FRAME_THREADS |
                      AV_CODEC_CAP_ENCODER_REORDERED_OPAQUE,
    FF_CODEC_ENCODE_CB(dcx_encode),
    .p.pix_fmts     = (const enum AVPixelFormat[]){
        AV_PIX_FMT_GRAYF32LE, AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV422P,
        AV_PIX_FMT_YUV444P, AV_PIX_FMT_GRAY8, AV_PIX_FMT_NONE
    },
};
