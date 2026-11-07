/*
 * dcx lossless float32 depth decoder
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
#include "decode.h"
#include "thread.h"

static av_cold int dcx_decode_init(AVCodecContext *avctx)
{
    avctx->pix_fmt = AV_PIX_FMT_GRAYF32LE;
    return 0;
}

static int dcx_decode(AVCodecContext *avctx, AVFrame *frame,
                      int *got_frame, AVPacket *avpkt)
{
    int ret;

    if (avpkt->size < 1 || avctx->width <= 0 || avctx->height <= 0)
        return AVERROR_INVALIDDATA;
    if ((ret = ff_thread_get_buffer(avctx, frame, 0)) < 0)
        return ret;
    if (dcx_decode_frame(avpkt->data, avpkt->size, avctx->width, avctx->height,
                         (uint32_t *)frame->data[0], frame->linesize[0] / 4) < 0)
        return AVERROR_INVALIDDATA;

    frame->pict_type = AV_PICTURE_TYPE_I;
    frame->flags    |= AV_FRAME_FLAG_KEY;
    *got_frame       = 1;
    return avpkt->size;
}

const FFCodec ff_dcx_decoder = {
    .p.name         = "dcx",
    CODEC_LONG_NAME("dcx lossless float32 depth"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_DCX,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_FRAME_THREADS,
    .init           = dcx_decode_init,
    FF_CODEC_DECODE_CB(dcx_decode),
};
