/*
 * dcxv lossless planar video encoder, 8-bit and 10-bit samples (part of dcx)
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
 * Packet, version 3 (the default since libdcx 1.4): the fast-decoding layout of dcxv3.h (same modes, vectors and
 * contexts as version 2; decodes 5-14x faster on x86-64 with AVX2, about +0.5 % size at 60 frames).
 * Version 2 (option dcxv_version 2): [flags: bit0 keyframe][version 2][format code][slices] then per slice
 * [u32le size][range-coder bytes].
 * The format code also gives the sample size: codes 5-8 are 10-bit (dcx_formats.h); 8-bit packets are unchanged.
 * A keyframe resets all learned state and uses no previous frame. Other frames code, per 16x16 block, either the
 * spatial prediction or the previous frame displaced by a half-pixel motion vector (plus optional spatial change).
 *
 * Threads: the encoder holds one frame back. While the slices of frame N are range coded, the motion search
 * of frame N+1 runs on other threads (it needs only frames N and N+1, which in lossless coding are the input
 * frames). Each call therefore has up to 2 x slices independent jobs. The bitstream is the same as coding the
 * frames one after the other.
 * By default only a third of the CPU's threads take jobs (option workers): lower CPU load than the old encoder
 * and still faster. The number of threads never changes the bitstream.
 */

#include <stdatomic.h>
#include <stddef.h>
#include "dcxv_core.h"
#include "dcxv3.h"
#include "libavutil/cpu.h"
#include "libavutil/imgutils.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/pixdesc.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "encode.h"
#include "dcx_formats.h"

#define MAXS 16

typedef struct DcxvSlice {
    DcxvModel m[3];
    uint8_t *modes[2][3];             /* two sets: one for the frame being coded, one for the frame being searched */
    int8_t *mvx[2][3], *mvy[2][3];
    DcxBuf out;
    int y0[3], y1[3];
} DcxvSlice;

typedef struct DcxvJob {
    DcxvSlice *sl;
    int search;                       /* 1 = motion search of the newest frame, 0 = code the pending frame (version 3:
                                         analyse it), 2 = version 3: write the slice's streams */
    int plane;                        /* plane searched (searches are split by plane: more, smaller jobs) */
} DcxvJob;

typedef struct DcxvEncContext {
    const AVClass *class;
    int me;                           /* 0 fast motion search, 1 exhaustive */
    int version;                      /* bitstream version: 2 or 3 */
    Dcxv3Enc *v3;
    int workers;                      /* threads that take jobs; 0 = a third of the CPU's threads */
    int njobs;
    atomic_int next_job;              /* next job a worker takes */
    int wargs[4 * MAXS];
    int nslices, gop, code, bits, planes, pw[3], ph[3];
    AVFrame *ref;                     /* frame before the pending one: the pending frame's reference */
    AVFrame *pend;                    /* received, searched, not yet coded */
    AVFrame *next;                    /* received in this call; searched while the pending frame is coded */
    int64_t pend_no;                  /* frame number of the pending frame */
    DcxvJob jobs[4 * MAXS];
    DcxvSlice sl[MAXS];
} DcxvEncContext;

static int is_key(const DcxvEncContext *s, int64_t n) { return n % s->gop == 0; }

static av_cold int dcxv_encode_close(AVCodecContext *avctx)
{
    DcxvEncContext *s = avctx->priv_data;
    int i, p, k;
    for (i = 0; i < MAXS; i++)
        for (p = 0; p < 3; p++) {
            dcxv_model_free(&s->sl[i].m[p]);
            for (k = 0; k < 2; k++) {
                av_freep(&s->sl[i].modes[k][p]);
                av_freep(&s->sl[i].mvx[k][p]);
                av_freep(&s->sl[i].mvy[k][p]);
            }
        }
    av_frame_free(&s->ref);
    av_frame_free(&s->pend);
    av_frame_free(&s->next);
    if (s->v3) {
        dcxv3_enc_free(s->v3);
        av_freep(&s->v3);
    }
    return 0;
}

static av_cold int dcxv_encode_init(AVCodecContext *avctx)
{
    DcxvEncContext *s = avctx->priv_data;
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(avctx->pix_fmt);
    int i, p, k, lch = d->log2_chroma_h;

    s->code = dcx_format_code(avctx->pix_fmt);
    if (s->code <= 0)
        return AVERROR(EINVAL);
    s->bits = dcx_code_bits(s->code);
    s->ref  = av_frame_alloc();
    s->pend = av_frame_alloc();
    s->next = av_frame_alloc();
    if (!s->ref || !s->pend || !s->next)
        return AVERROR(ENOMEM);
    s->planes = d->nb_components;
    s->gop = avctx->gop_size > 0 ? avctx->gop_size : 12;
    s->nslices = avctx->slices > 0 ? avctx->slices : 12;  /* a file decodes on at most `slices` threads; 4 until 2026-11-24 */
    s->nslices = FFMIN(s->nslices, MAXS);
    s->nslices = FFMAX(1, FFMIN(s->nslices, avctx->height / (2 * DCXV_BS)));
    for (p = 0; p < s->planes; p++)
        dcx_plane_dims(d, avctx->width, avctx->height, p, &s->pw[p], &s->ph[p]);
    for (i = 0; i < s->nslices; i++) {
        int y0 = (avctx->height * i / s->nslices) & ~((1 << lch) - 1);
        int y1 = i == s->nslices - 1 ? avctx->height : (avctx->height * (i + 1) / s->nslices) & ~((1 << lch) - 1);
        for (p = 0; p < s->planes; p++) {
            int sh = (p == 1 || p == 2) ? lch : 0;
            size_t nb;
            s->sl[i].y0[p] = y0 >> sh;
            s->sl[i].y1[p] = i == s->nslices - 1 ? s->ph[p] : (y1 >> sh);
            if (s->version != 3 && dcxv_model_alloc(&s->sl[i].m[p]) < 0)
                return AVERROR(ENOMEM);
            nb = (size_t)((s->pw[p] + DCXV_BS - 1) / DCXV_BS) * ((s->sl[i].y1[p] - s->sl[i].y0[p] + DCXV_BS - 1) / DCXV_BS + 1);
            for (k = 0; k < 2; k++) {
                s->sl[i].modes[k][p] = av_mallocz(nb);
                s->sl[i].mvx[k][p] = av_mallocz(nb);
                s->sl[i].mvy[k][p] = av_mallocz(nb);
                if (!s->sl[i].modes[k][p] || !s->sl[i].mvx[k][p] || !s->sl[i].mvy[k][p])
                    return AVERROR(ENOMEM);
            }
        }
    }
    if (s->version == 3) {
        Dcxv3Geom g;
        memset(&g, 0, sizeof(g));
        g.bits = s->bits; g.planes = s->planes; g.ns = s->nslices;
        for (p = 0; p < s->planes; p++) { g.pw[p] = s->pw[p]; g.ph[p] = s->ph[p]; }
        for (i = 0; i < s->nslices; i++)
            for (p = 0; p < s->planes; p++) { g.y0[i][p] = s->sl[i].y0[p]; g.y1[i][p] = s->sl[i].y1[p]; }
        if (!(s->v3 = av_malloc(sizeof(*s->v3))) || dcxv3_enc_init(s->v3, &g) < 0)
            return AVERROR(ENOMEM);
        s->v3->gop = s->gop;
    }
    return 0;
}

/* reference view of plane p of frame Q for slice sl, with the vectors of set k */
static void make_ref(const DcxvEncContext *s, DcxvSlice *sl, const AVFrame *Q, int p, int k, DcxvRef *r)
{
    r->Q = Q->data[p]; r->qs = Q->linesize[p]; r->w = s->pw[p]; r->h = s->ph[p];
    r->mvx = sl->mvx[k][p]; r->mvy = sl->mvy[k][p];
    r->bw = (s->pw[p] + DCXV_BS - 1) / DCXV_BS; r->y0 = sl->y0[p];
}

/* the same for 10-bit samples: planes are 16-bit words, strides are counted in samples */
static void make_ref10(const DcxvEncContext *s, DcxvSlice *sl, const AVFrame *Q, int p, int k, DcxvRef_10 *r)
{
    r->Q = (const uint16_t *)Q->data[p]; r->qs = Q->linesize[p] / 2; r->w = s->pw[p]; r->h = s->ph[p];
    r->mvx = sl->mvx[k][p]; r->mvy = sl->mvy[k][p];
    r->bw = (s->pw[p] + DCXV_BS - 1) / DCXV_BS; r->y0 = sl->y0[p];
}

static int slice_job(AVCodecContext *avctx, void *arg)
{
    DcxvEncContext *s = avctx->priv_data;
    const DcxvJob *j = arg;
    DcxvSlice *sl = j->sl;
    DcxvRef r;
    DcxvRef_10 r10;
    DcxCoder c;
    int p;

    if (j->search == 1) {                     /* motion search of frame pend_no + 1 against the pending frame */
        int k = (int)((s->pend_no + 1) & 1);
        p = j->plane;
        if (s->bits == 10) {
            make_ref10(s, sl, s->pend, p, k, &r10);
            dcxv2_decide_10((const uint16_t *)s->next->data[p], s->next->linesize[p] / 2, s->pw[p], sl->y1[p], &r10,
                            sl->modes[k][p], s->me);
            return 0;
        }
        make_ref(s, sl, s->pend, p, k, &r);
        dcxv2_decide(s->next->data[p], s->next->linesize[p], s->pw[p], sl->y1[p], &r, sl->modes[k][p], s->me);
        return 0;
    }
    if (s->version == 3) {
        int i = (int)(sl - s->sl), key = is_key(s, s->pend_no);
        memset(&sl->out, 0, sizeof(sl->out));
        if (j->search == 2)                   /* after the frame's tables: the slice's streams */
            return dcxv3_enc_slice(s->v3, i, key, &sl->out) < 0 ? AVERROR(ENOMEM) : 0;
        {
            int k = (int)(s->pend_no & 1), sh = s->bits == 10;
            const void *cur[3], *ref[3];
            ptrdiff_t cs[3], rs[3];
            uint8_t *mo[3];
            int8_t *mx[3], *my[3];
            for (p = 0; p < 3; p++) {
                cur[p] = p < s->planes ? s->pend->data[p] : NULL;
                cs[p] = p < s->planes ? s->pend->linesize[p] >> sh : 0;
                ref[p] = !key && p < s->planes ? s->ref->data[p] : NULL;
                rs[p] = !key && p < s->planes ? s->ref->linesize[p] >> sh : 0;
                mo[p] = sl->modes[k][p]; mx[p] = sl->mvx[k][p]; my[p] = sl->mvy[k][p];
            }
            dcxv3_enc_analyse(s->v3, i, key, cur, cs, ref, rs, mo, mx, my);
        }
        return 0;
    }
    memset(&sl->out, 0, sizeof(sl->out));
    dcx_enc_init(&c, &sl->out);
    for (p = 0; p < s->planes; p++) {
        int k = (int)(s->pend_no & 1);
        uint8_t *P = s->pend->data[p];
        if (s->bits == 10) {
            uint16_t *P10 = (uint16_t *)P;
            ptrdiff_t ls = s->pend->linesize[p] / 2;
            if (is_key(s, s->pend_no)) {
                dcxv_model_reset(&sl->m[p]);
                dcxv2_code_plane_10(&c, &sl->m[p], P10, ls, s->pw[p], sl->y0[p], sl->y1[p], NULL, sl->modes[k][p], 1);
            } else {
                make_ref10(s, sl, s->ref, p, k, &r10);
                dcxv2_code_plane_10(&c, &sl->m[p], P10, ls, s->pw[p], sl->y0[p], sl->y1[p], &r10, sl->modes[k][p], 1);
            }
            continue;
        }
        if (is_key(s, s->pend_no)) {
            dcxv_model_reset(&sl->m[p]);
            dcxv2_code_plane(&c, &sl->m[p], P, s->pend->linesize[p], s->pw[p], sl->y0[p], sl->y1[p], NULL, sl->modes[k][p], 1);
        } else {
            make_ref(s, sl, s->ref, p, k, &r);
            dcxv2_code_plane(&c, &sl->m[p], P, s->pend->linesize[p], s->pw[p], sl->y0[p], sl->y1[p], &r, sl->modes[k][p], 1);
        }
    }
    dcx_enc_flush(&c);
    return sl->out.err ? AVERROR(ENOMEM) : 0;
}

/* one of k workers: takes jobs in order (longest first) until none are left */
static int worker_job(AVCodecContext *avctx, void *arg)
{
    DcxvEncContext *s = avctx->priv_data;
    int i;
    while ((i = atomic_fetch_add(&s->next_job, 1)) < s->njobs)
        slice_job(avctx, &s->jobs[i]);
    return 0;
}

/* jobs 0 .. n-1 on up to `workers` threads */
static void run_jobs(AVCodecContext *avctx, DcxvEncContext *s, int n)
{
    int k = s->workers > 0 ? s->workers : (av_cpu_count() + 2) / 3;
    k = FFMAX(1, FFMIN(k, avctx->thread_count > 0 ? avctx->thread_count : 1));
    if (k >= n)
        avctx->execute(avctx, slice_job, s->jobs, NULL, n, sizeof(DcxvJob));
    else {
        s->njobs = n;
        atomic_store(&s->next_job, 0);
        avctx->execute(avctx, worker_job, s->wargs, NULL, k, sizeof(int));
    }
}

static int dcxv_encode(AVCodecContext *avctx, AVPacket *pkt, const AVFrame *frame, int *got_packet)
{
    DcxvEncContext *s = avctx->priv_data;
    int i, p, n = 0, ret = 0, coding = s->pend->buf[0] != NULL;
    int64_t size = 4;
    uint8_t *q;
    DcxBuf hdr = { 0 };

    *got_packet = 0;
    if (frame && (ret = av_frame_ref(s->next, frame)) < 0)
        return ret;
    if (coding)                                /* jobs, longest first: code every slice of the pending frame ... */
        for (i = 0; i < s->nslices; i++) {
            s->jobs[n].sl = &s->sl[i]; s->jobs[n].search = 0; s->jobs[n].plane = 0; n++;
        }
    if (frame && coding && !is_key(s, s->pend_no + 1))
        for (p = 0; p < s->planes; p++)        /* ... and search every plane of every slice of the new frame */
            for (i = 0; i < s->nslices; i++) {
                s->jobs[n].sl = &s->sl[i]; s->jobs[n].search = 1; s->jobs[n].plane = p; n++;
            }
    if (n)
        run_jobs(avctx, s, n);
    if (coding && s->version == 3) {           /* version 3: the frame's maps and tables, then the slices' streams */
        if (dcxv3_enc_frame(s->v3, is_key(s, s->pend_no), &hdr) < 0) {
            ret = AVERROR(ENOMEM);
            goto fail;
        }
        size += hdr.n;
        for (i = 0; i < s->nslices; i++) {
            s->jobs[i].sl = &s->sl[i]; s->jobs[i].search = 2; s->jobs[i].plane = 0;
        }
        run_jobs(avctx, s, s->nslices);
    }

    if (coding) {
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
        *q++ = (uint8_t)is_key(s, s->pend_no);
        *q++ = (uint8_t)s->version;            /* bitstream version 2 (motion vectors) or 3 (fast decoding) */
        *q++ = (uint8_t)s->code;
        *q++ = (uint8_t)s->nslices;
        if (hdr.n) {
            memcpy(q, hdr.d, hdr.n);
            q += hdr.n;
        }
        for (i = 0; i < s->nslices; i++) {
            AV_WL32(q, (uint32_t)s->sl[i].out.n);
            q += 4;
            memcpy(q, s->sl[i].out.d, s->sl[i].out.n);
            q += s->sl[i].out.n;
        }
        if (is_key(s, s->pend_no))
            pkt->flags |= AV_PKT_FLAG_KEY;
        pkt->pts = pkt->dts = s->pend->pts;
        pkt->duration = s->pend->duration;
        if ((ret = ff_encode_reordered_opaque(avctx, pkt, s->pend)) < 0)
            goto fail;
        *got_packet = 1;
        av_frame_unref(s->ref);                /* the coded frame becomes the next frame's reference */
        av_frame_move_ref(s->ref, s->pend);
        s->pend_no++;
    } else if (!frame)
        av_frame_unref(s->ref);
    if (frame)
        av_frame_move_ref(s->pend, s->next);   /* the new frame (already searched) is now pending */
    ret = 0;
fail:
    for (i = 0; i < s->nslices; i++) {
        free(s->sl[i].out.d);
        s->sl[i].out.d = NULL;
    }
    free(hdr.d);
    return ret;
}

#define VE AV_OPT_FLAG_VIDEO_PARAM | AV_OPT_FLAG_ENCODING_PARAM
static const AVOption options[] = {
    { "me", "motion search: 0 = fast (candidates + diamond), 1 = exhaustive +-8 px", offsetof(DcxvEncContext, me),
      AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 1, VE },
    { "workers", "threads that encode: 0 = a third of the CPU's threads (default, low CPU load), "
      "N = up to N (e.g. 64 for full speed). Output is the same for any value", offsetof(DcxvEncContext, workers),
      AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 1024, VE },
    { "dcxv_version", "bitstream version: 3 (default; decodes 5-14x faster than 2 on x86-64 with AVX2, about +0.5 % "
      "size, needs a decoder from 2026-12 or later) or 2", offsetof(DcxvEncContext, version), AV_OPT_TYPE_INT, { .i64 = 3 }, 2, 3, VE },
    { NULL }
};
static const AVClass dcxv_class = {
    .class_name = "dcxv encoder",
    .item_name  = av_default_item_name,
    .option     = options,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFCodec ff_dcxv_encoder = {
    .p.name         = "dcxv",
    CODEC_LONG_NAME("dcxv lossless video, 8-bit and 10-bit (dcx with motion-compensated prediction)"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_DCXV,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_SLICE_THREADS | AV_CODEC_CAP_DELAY |
                      AV_CODEC_CAP_ENCODER_REORDERED_OPAQUE,
    .priv_data_size = sizeof(DcxvEncContext),
    .p.priv_class   = &dcxv_class,
    .init           = dcxv_encode_init,
    FF_CODEC_ENCODE_CB(dcxv_encode),
    .close          = dcxv_encode_close,
    .p.pix_fmts     = (const enum AVPixelFormat[]){
        AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV422P, AV_PIX_FMT_YUV444P, AV_PIX_FMT_GRAY8,
        AV_PIX_FMT_YUV420P10, AV_PIX_FMT_YUV422P10, AV_PIX_FMT_YUV444P10, AV_PIX_FMT_GRAY10, AV_PIX_FMT_NONE
    },
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
};
