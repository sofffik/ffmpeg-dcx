/*
 * dcxa lossless audio decoder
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

#include "dcxaudio_core.h"
#include "dcxaudio3_core.h"
#include "dcxaudio_mt.h"
#include "libavutil/cpu.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "decode.h"
#include "thread.h"

typedef struct DcxaDecContext {
    DxaPar par;
    Dxa3Par par3;
    int bits, shift, nch, have_key, alloc, live, live3;
    DxaChan *ch;
    Dxa3Chan *ch3;
    int32_t **x, **e;
    DxaMT mt;
} DcxaDecContext;

static void free_state(DcxaDecContext *s)
{
    int c;
    if (s->ch && s->live) for (c = 0; c < s->nch; c++) dxa_chan_free(&s->ch[c]);
    if (s->ch3 && s->live3) for (c = 0; c < s->nch; c++) dxa3_chan_free(&s->ch3[c]);
    s->live = s->live3 = 0;
}

static av_cold int dcxa_decode_init(AVCodecContext *avctx)
{
    DcxaDecContext *s = avctx->priv_data;
    if (!dxa_fp_unfused()) {
        av_log(avctx, AV_LOG_ERROR, "this build fuses floating-point multiply-add (FMA); rebuild with -ffp-contract=off\n");
        return AVERROR_BUG;
    }
    s->nch = avctx->ch_layout.nb_channels;
    if (s->nch < 1 || s->nch > 64)
        return AVERROR_INVALIDDATA;
    s->ch = av_calloc(s->nch, sizeof(*s->ch));
    s->ch3 = av_calloc(s->nch, sizeof(*s->ch3));
    s->x  = av_calloc(s->nch, sizeof(*s->x));
    s->e  = av_calloc(s->nch, sizeof(*s->e));
    if (!s->ch || !s->ch3 || !s->x || !s->e || dxa_mt_init(&s->mt, s->nch) < 0)
        return AVERROR(ENOMEM);
    s->par3.isa = DXA3_HAVE_AVX2_COPY && (av_get_cpu_flags() & AV_CPU_FLAG_AVX2);       /* same samples either way */
    /* the real format is in each keyframe header; S16 until the first one is seen */
    avctx->sample_fmt = avctx->bits_per_coded_sample > 16 ? AV_SAMPLE_FMT_S32 : AV_SAMPLE_FMT_S16;
    return 0;
}

static int dcxa_decode(AVCodecContext *avctx, AVFrame *frame, int *got_frame, AVPacket *avpkt)
{
    DcxaDecContext *s = avctx->priv_data;
    const uint8_t *p = avpkt->data;
    const int size = avpkt->size, C = s->nch;
    int pos = 0, key, ms, n, c, t, ret, v3 = 0;

    if (size < 5)
        return AVERROR_INVALIDDATA;
    key = p[pos] & 1;
    ms  = (p[pos++] >> 1) & 1;
    if (ms && C != 2)
        return AVERROR_INVALIDDATA;
    if (key) {
        v3 = size - pos >= 4 && p[pos + 3] == 3;         /* the header's version byte: 2 or 3 */
        if (v3) {
            if (size - pos < DXA3_HDR + 4 || dxa3_read_header(p + pos, &s->bits, &s->shift, &s->par3) < 0)
                return AVERROR_INVALIDDATA;
            pos += DXA3_HDR;
            free_state(s);
            for (c = 0; c < C; c++)
                if (dxa3_chan_init(&s->ch3[c], &s->par3, c) < 0) { s->live3 = c; free_state(s); return AVERROR(ENOMEM); }
            s->live3 = 1;
        } else {
            if (size - pos < DXA_HDR + 4 || dxa_read_header(p + pos, &s->bits, &s->shift, &s->par) < 0)
                return AVERROR_INVALIDDATA;
            pos += DXA_HDR;
            free_state(s);
            for (c = 0; c < C; c++)
                if (dxa_chan_init(&s->ch[c], &s->par, c) < 0) { s->live = c; free_state(s); return AVERROR(ENOMEM); }
            s->live = 1;
        }
        s->have_key = 1;
        avctx->sample_fmt = s->bits == 16 ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_S32;
        avctx->bits_per_raw_sample = s->bits;
    } else {
        return AVERROR_INVALIDDATA;          /* every packet is self-contained */
    }
    if (size - pos < 4)
        return AVERROR_INVALIDDATA;
    n = AV_RL32(p + pos); pos += 4;
    if (n < 1 || n > (1 << 20))
        return AVERROR_INVALIDDATA;
    if (n > s->alloc) {
        for (c = 0; c < C; c++) {
            av_freep(&s->x[c]); av_freep(&s->e[c]);
            s->x[c] = av_malloc_array(n, sizeof(int32_t)); s->e[c] = av_malloc_array(n, sizeof(int32_t));
            if (!s->x[c] || !s->e[c]) return AVERROR(ENOMEM);
        }
        s->alloc = n;
    }
    for (c = 0; c < C; c++) {                /* find every channel's stream first, then decode them as a pipeline */
        uint32_t len, blen;
        const uint8_t *rcb;
        if (size - pos < 4)
            return AVERROR_INVALIDDATA;
        len = AV_RL32(p + pos); pos += 4;
        if (len > (uint32_t)(size - pos))
            return AVERROR_INVALIDDATA;
        rcb = p + pos; pos += len;
        if (size - pos < 4)
            return AVERROR_INVALIDDATA;
        blen = AV_RL32(p + pos); pos += 4;
        if (blen > (uint32_t)(size - pos))
            return AVERROR_INVALIDDATA;
        if (v3) dxa3_dec_init(&s->mt.rc3[c], rcb, len, p + pos, blen);   /* coder bytes, bypass bits; the packet's */
        else    dxa_dec_init(&s->mt.rc[c], rcb, len, p + pos, blen);     /* padding covers the reads past the end  */
        pos += blen;
    }
    if (v3 ? dxa3_mt_run(avctx, &s->mt, s->ch3, &s->par3, s->x, s->e, C, n, 0) < 0
           : dxa_mt_run(avctx, &s->mt, s->ch, &s->par, s->x, s->e, C, n, 0) < 0) {
        s->have_key = 0;
        return AVERROR_INVALIDDATA;
    }
    if (!v3)
        for (c = 0; c < C; c++) { s->ch[c].lastx = s->x[c][n - 1]; s->ch[c].laste = s->e[c][n - 1]; }
    if (ms)                                  /* mid/side back to left/right (state above stays in mid/side) */
        for (t = 0; t < n; t++) {
            int64_t side = s->x[1][t], mid = ((int64_t)s->x[0][t] * 2) | (side & 1);
            s->x[0][t] = (int32_t)((mid + side) >> 1);
            s->x[1][t] = (int32_t)((mid - side) >> 1);
        }

    frame->nb_samples = n;
    if ((ret = ff_thread_get_buffer(avctx, frame, 0)) < 0)
        return ret;
    if (s->bits == 16) {
        int16_t *o = (int16_t *)frame->data[0];
        for (t = 0; t < n; t++) for (c = 0; c < C; c++) o[(size_t)t * C + c] = (int16_t)s->x[c][t];
    } else {
        int32_t *o = (int32_t *)frame->data[0];
        for (t = 0; t < n; t++) for (c = 0; c < C; c++) o[(size_t)t * C + c] = (int32_t)((uint32_t)s->x[c][t] << s->shift);
    }
    *got_frame = 1;
    return size;
}

static void dcxa_flush(AVCodecContext *avctx)
{
    DcxaDecContext *s = avctx->priv_data;
    s->have_key = 0;                         /* a seek: decode resumes at the next keyframe */
}

static av_cold int dcxa_decode_close(AVCodecContext *avctx)
{
    DcxaDecContext *s = avctx->priv_data;
    int c;
    free_state(s);
    if (s->x) for (c = 0; c < s->nch; c++) av_freep(&s->x[c]);
    if (s->e) for (c = 0; c < s->nch; c++) av_freep(&s->e[c]);
    av_freep(&s->x); av_freep(&s->e); av_freep(&s->ch); av_freep(&s->ch3);
    dxa_mt_uninit(&s->mt);
    return 0;
}

const FFCodec ff_dcxa_decoder = {
    .p.name         = "dcxa",
    CODEC_LONG_NAME("dcxa lossless audio"),
    .p.type         = AVMEDIA_TYPE_AUDIO,
    .p.id           = AV_CODEC_ID_DCXA,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_SLICE_THREADS | AV_CODEC_CAP_FRAME_THREADS,
    .priv_data_size = sizeof(DcxaDecContext),
    .init           = dcxa_decode_init,
    FF_CODEC_DECODE_CB(dcxa_decode),
    .flush          = dcxa_flush,
    .close          = dcxa_decode_close,
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
};
