/*
 * dcx lossless float32 depth encoder
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#include "dcx_core.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "encode.h"

static int dcx_encode(AVCodecContext *avctx, AVPacket *pkt,
                      const AVFrame *frame, int *got_packet)
{
    DcxBuf b;
    int ret;

    memset(&b, 0, sizeof(b));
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
    pkt->flags |= AV_PKT_FLAG_KEY;
    *got_packet = 1;
    return 0;
}

const FFCodec ff_dcx_encoder = {
    .p.name         = "dcx",
    CODEC_LONG_NAME("dcx lossless float32 depth"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_DCX,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_FRAME_THREADS |
                      AV_CODEC_CAP_ENCODER_REORDERED_OPAQUE,
    FF_CODEC_ENCODE_CB(dcx_encode),
    .p.pix_fmts     = (const enum AVPixelFormat[]){
        AV_PIX_FMT_GRAYF32LE, AV_PIX_FMT_NONE
    },
};
