/*
 * dcxa lossless audio encoder (16-bit and 24-bit PCM, any number of channels)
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
 * Packet: u8 flags (bit 0 = keyframe, always set; bit 1 = stereo coded as mid/side) | 24-byte header |
 *         u32 samples per channel | per channel: u32 length + range-coder bytes, u32 length + bypass bits.
 * Every packet is self-contained (default 131072 samples, ~3 s at 44.1 kHz; +0.1% size against one endless
 * stream), so packets encode and decode on separate cores (frame threads) and every packet is a seek point.
 */

#include "dcxaudio_core.h"
#include "dcxaudio_mt.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "encode.h"

typedef struct DcxaEncContext {
    const AVClass *class;
    int order, refresh, long_taps, short_taps, mid_side;
    DxaPar par;
    int bits, shift, nch, alloc;
    DxaChan *ch;
    int32_t **x, **e;
    DxaBuf *buf;
    DxaMT mt;
} DcxaEncContext;

static void free_state(DcxaEncContext *s)
{
    int c;
    if (s->ch) for (c = 0; c < s->nch; c++) dxa_chan_free(&s->ch[c]);
}

static av_cold int dcxa_encode_init(AVCodecContext *avctx)
{
    DcxaEncContext *s = avctx->priv_data;
    int c;
    if (!dxa_fp_unfused()) {
        av_log(avctx, AV_LOG_ERROR, "this build fuses floating-point multiply-add (FMA); rebuild with -ffp-contract=off\n");
        return AVERROR_BUG;
    }
    s->nch = avctx->ch_layout.nb_channels;
    if (s->nch < 1 || s->nch > 64)
        return AVERROR(EINVAL);
    if (avctx->sample_fmt == AV_SAMPLE_FMT_S16) {
        s->bits = 16; s->shift = 0;
    } else {
        s->bits = avctx->bits_per_raw_sample > 0 && avctx->bits_per_raw_sample <= 24 ? 24 : 32;
        s->shift = 32 - s->bits;
        if (s->bits == 32)
            av_log(avctx, AV_LOG_WARNING, "32-bit input: coded as 32-bit integers\n");
    }
    avctx->bits_per_raw_sample = s->bits;
    /* stereo as mid/side: channel 1 (side) then models L-R directly; needs one spare bit, so not for 32-bit input */
    s->mid_side = s->mid_side && s->nch == 2 && s->bits < 32;
    if (avctx->frame_size <= 0)
        avctx->frame_size = 131072;
    s->par.K = s->order; s->par.B = s->refresh; s->par.L2 = s->long_taps; s->par.L3 = s->short_taps;
    s->par.lam = 0.997; s->par.mu2 = 0.004; s->par.mu3 = 0.008;
    s->ch  = av_calloc(s->nch, sizeof(*s->ch));
    s->x   = av_calloc(s->nch, sizeof(*s->x));
    s->e   = av_calloc(s->nch, sizeof(*s->e));
    s->buf = av_calloc(2 * s->nch, sizeof(*s->buf));   /* [c] range coder, [nch + c] bypass bits */
    if (!s->ch || !s->x || !s->e || !s->buf || dxa_mt_init(&s->mt, s->nch) < 0)
        return AVERROR(ENOMEM);
    for (c = 0; c < s->nch; c++) {
        s->x[c] = av_malloc_array(avctx->frame_size, sizeof(int32_t));
        s->e[c] = av_malloc_array(avctx->frame_size, sizeof(int32_t));
        if (!s->x[c] || !s->e[c])
            return AVERROR(ENOMEM);
    }
    s->alloc = avctx->frame_size;
    return 0;
}

static int dcxa_encode(AVCodecContext *avctx, AVPacket *pkt, const AVFrame *frame, int *got_packet)
{
    DcxaEncContext *s = avctx->priv_data;
    const int n = frame->nb_samples, C = s->nch, key = 1;
    size_t size;
    int c, t, ret, pos;
    uint8_t *p;

    if (n > s->alloc)
        return AVERROR(EINVAL);
    if (key) {
        free_state(s);
        for (c = 0; c < C; c++)
            if (dxa_chan_init(&s->ch[c], &s->par, c) < 0)
                return AVERROR(ENOMEM);
    }
    if (s->bits == 16) {
        const int16_t *in = (const int16_t *)frame->data[0];
        for (t = 0; t < n; t++) for (c = 0; c < C; c++) s->x[c][t] = in[(size_t)t * C + c];
    } else {
        const int32_t *in = (const int32_t *)frame->data[0];
        for (t = 0; t < n; t++) for (c = 0; c < C; c++) {
            int32_t v = in[(size_t)t * C + c];
            if (s->shift && (v & ((1 << s->shift) - 1))) {
                av_log(avctx, AV_LOG_ERROR, "samples have more than %d bits\n", s->bits);
                return AVERROR(EINVAL);
            }
            s->x[c][t] = v >> s->shift;
        }
    }
    if (s->mid_side)                         /* lossless: mid = (L+R)>>1, side = L-R (side's low bit restores mid) */
        for (t = 0; t < n; t++) {
            int32_t l = s->x[0][t], r = s->x[1][t];
            s->x[0][t] = (l + r) >> 1;
            s->x[1][t] = l - r;
        }
    for (c = 0; c < C; c++) {
        s->buf[c].n = s->buf[C + c].n = 0; s->buf[c].err = s->buf[C + c].err = 0;
        dxa_enc_init(&s->mt.rc[c], &s->buf[c], &s->buf[C + c]);
    }
    if ((ret = dxa_mt_run(avctx, &s->mt, s->ch, &s->par, s->x, s->e, C, n, 1)) < 0)
        return ret;
    for (c = 0; c < C; c++) {
        dxa_enc_flush(&s->mt.rc[c]);
        if (s->buf[c].err || s->buf[C + c].err)
            return AVERROR(ENOMEM);
    }
    for (c = 0; c < C; c++) { s->ch[c].lastx = s->x[c][n - 1]; s->ch[c].laste = s->e[c][n - 1]; }

    size = 1 + (key ? DXA_HDR : 0) + 4;
    for (c = 0; c < C; c++) size += 8 + s->buf[c].n + s->buf[C + c].n;
    if ((ret = ff_get_encode_buffer(avctx, pkt, size, 0)) < 0)
        return ret;
    p = pkt->data; pos = 0;
    p[pos++] = key | (s->mid_side << 1);
    if (key) { dxa_write_header(p + pos, s->bits, s->shift, &s->par); pos += DXA_HDR; }
    AV_WL32(p + pos, n); pos += 4;
    for (c = 0; c < C; c++) {                /* range-coder bytes, then bypass bits */
        int k;
        for (k = c; k <= C + c; k += C) {
            AV_WL32(p + pos, (uint32_t)s->buf[k].n); pos += 4;
            memcpy(p + pos, s->buf[k].d, s->buf[k].n); pos += (int)s->buf[k].n;
        }
    }
    if (key)
        pkt->flags |= AV_PKT_FLAG_KEY;
    *got_packet = 1;
    return 0;
}

static av_cold int dcxa_encode_close(AVCodecContext *avctx)
{
    DcxaEncContext *s = avctx->priv_data;
    int c;
    free_state(s);
    if (s->x) for (c = 0; c < s->nch; c++) av_freep(&s->x[c]);
    if (s->e) for (c = 0; c < s->nch; c++) av_freep(&s->e[c]);
    if (s->buf) for (c = 0; c < 2 * s->nch; c++) free(s->buf[c].d);
    av_freep(&s->x); av_freep(&s->e); av_freep(&s->buf); av_freep(&s->ch);
    dxa_mt_uninit(&s->mt);
    return 0;
}

#define OFFSET(x) offsetof(DcxaEncContext, x)
#define AE AV_OPT_FLAG_AUDIO_PARAM | AV_OPT_FLAG_ENCODING_PARAM
static const AVOption options[] = {
    { "order",     "own-history predictor order (12 default; 24 or 32 smaller and slower)", OFFSET(order), AV_OPT_TYPE_INT, { .i64 = 12 }, 1, DXA_MAXK, AE },
    { "short_taps", "short adaptive filter taps",                                 OFFSET(short_taps), AV_OPT_TYPE_INT, { .i64 = 32 }, 0, 255, AE },
    { "refresh",   "samples between predictor solves",                            OFFSET(refresh),   AV_OPT_TYPE_INT, { .i64 = 64 }, 1, 65535, AE },
    { "long_taps", "long adaptive filter taps (0 balanced, 256 max)",             OFFSET(long_taps), AV_OPT_TYPE_INT, { .i64 = 0 },  0, 4096, AE },
    { "mid_side",  "code stereo as mid/side (16/24-bit stereo only)",             OFFSET(mid_side),  AV_OPT_TYPE_BOOL, { .i64 = 1 }, 0, 1, AE },
    { NULL },
};
static const AVClass dcxa_class = {
    .class_name = "dcxa encoder",
    .item_name  = av_default_item_name,
    .option     = options,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFCodec ff_dcxa_encoder = {
    .p.name         = "dcxa",
    CODEC_LONG_NAME("dcxa lossless audio"),
    .p.type         = AVMEDIA_TYPE_AUDIO,
    .p.id           = AV_CODEC_ID_DCXA,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_SMALL_LAST_FRAME | AV_CODEC_CAP_ENCODER_REORDERED_OPAQUE |
                      AV_CODEC_CAP_SLICE_THREADS | AV_CODEC_CAP_FRAME_THREADS,
    .priv_data_size = sizeof(DcxaEncContext),
    .init           = dcxa_encode_init,
    FF_CODEC_ENCODE_CB(dcxa_encode),
    .close          = dcxa_encode_close,
    .p.sample_fmts  = (const enum AVSampleFormat[]){ AV_SAMPLE_FMT_S16, AV_SAMPLE_FMT_S32, AV_SAMPLE_FMT_NONE },
    .p.priv_class   = &dcxa_class,
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
};
