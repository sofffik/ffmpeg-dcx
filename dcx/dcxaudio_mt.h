/*
 * dcxa channel pipeline: channel c needs channel c-1's samples and residuals, so the channels of a packet run as a
 * pipeline in blocks of DXA_MT_BS samples on FFmpeg's slice threads. Each channel has its own range-coder stream and
 * its own state, so the bytes are the same for any thread count. Jobs are claimed in channel order, so a waiting job
 * always waits on one that is already running: no deadlock with fewer threads than channels.
 *
 * Copyright (c) 2026 Sofia Budman
 *
 * Dual-licensed. You may redistribute and/or modify this file under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 2 of the License or
 * (at your option) any later version; OR under a commercial license from the author. See LICENSE.md.
 */
#ifndef DCXAUDIO_MT_H
#define DCXAUDIO_MT_H

#include <limits.h>
#include "libavutil/mem.h"
#include "libavutil/thread.h"
#include "avcodec.h"
#include "dcxaudio_core.h"
#include "dcxaudio3_core.h"

#define DXA_MT_BS 1024

typedef struct DxaMT {
    AVMutex mutex;
    AVCond cond;
    int init, err, n, enc, nch;
    int *prog;                                  /* blocks finished per channel; INT_MAX after a failure */
    DxaRC *rc;
    DxaChan *ch;
    const DxaPar *par;
    int32_t **x, **e;
    /* bitstream version 3: enc is the mode of dxa3_code_block (0 decode, 1 encode, 3 prediction pass) */
    Dxa3RC *rc3;
    Dxa3Chan *ch3;
    const Dxa3Par *par3;
    int wide;                                   /* set by a prediction pass when a residual does not fit 32 bits */
} DxaMT;

static av_cold int dxa_mt_init(DxaMT *mt, int C)
{
    mt->prog = av_calloc(C, sizeof(*mt->prog));
    mt->rc   = av_calloc(C, sizeof(*mt->rc));
    mt->rc3  = av_calloc(C, sizeof(*mt->rc3));
    mt->nch  = C;
    if (!mt->prog || !mt->rc || !mt->rc3)
        return AVERROR(ENOMEM);
    ff_mutex_init(&mt->mutex, NULL);
    ff_cond_init(&mt->cond, NULL);
    mt->init = 1;
    return 0;
}

static av_cold void dxa_mt_uninit(DxaMT *mt)
{
    if (mt->init) {
        ff_mutex_destroy(&mt->mutex);
        ff_cond_destroy(&mt->cond);
    }
    if (mt->rc3) {
        int c;
        for (c = 0; c < mt->nch; c++)
            free(mt->rc3[c].sym);
    }
    av_freep(&mt->prog);
    av_freep(&mt->rc);
    av_freep(&mt->rc3);
    mt->init = 0;
}

static void dxa_mt_post(DxaMT *mt, int c, int value, int failed, int wide)
{
    ff_mutex_lock(&mt->mutex);
    mt->prog[c] = value;
    if (failed)
        mt->err = 1;
    if (wide)
        mt->wide = 1;
    ff_cond_broadcast(&mt->cond);
    ff_mutex_unlock(&mt->mutex);
}

static int dxa_mt_job(AVCodecContext *avctx, void *arg, int c, int threadnr)
{
    DxaMT *mt = arg;
    int b, o;
    for (b = 0, o = 0; o < mt->n; b++, o += DXA_MT_BS) {
        const int m = mt->n - o < DXA_MT_BS ? mt->n - o : DXA_MT_BS;
        int stop = 0, r = 0;
        if (c) {
            ff_mutex_lock(&mt->mutex);
            while (mt->prog[c - 1] <= b && !mt->err)
                ff_cond_wait(&mt->cond, &mt->mutex);
            stop = mt->err;
            ff_mutex_unlock(&mt->mutex);
        }
        if (!stop) {
            if (mt->ch3)
                r = dxa3_code_block(&mt->ch3[c], mt->par3, &mt->rc3[c], mt->x[c] + o, mt->e[c] + o, m,
                                    c ? mt->x[c - 1] + o : NULL, c ? mt->e[c - 1] + o : NULL,
                                    c && o ? mt->x[c - 1][o - 1] : 0, c && o ? mt->e[c - 1][o - 1] : 0, mt->enc);
            else
                r = dxa_code_block(&mt->ch[c], mt->par, &mt->rc[c], mt->x[c] + o, mt->e[c] + o, m,
                                   c ? mt->x[c - 1] + o : NULL, c ? mt->e[c - 1] + o : NULL,
                                   c ? (o ? mt->x[c - 1][o - 1] : mt->ch[c - 1].lastx) : 0,
                                   c ? (o ? mt->e[c - 1][o - 1] : mt->ch[c - 1].laste) : 0, mt->enc);
        }
        if (stop || r < 0) {
            dxa_mt_post(mt, c, INT_MAX, 1, 0);
            return AVERROR_INVALIDDATA;
        }
        dxa_mt_post(mt, c, b + 1, 0, r > 0);
    }
    return 0;
}

/* code n samples of every channel; rc[c] must be initialised by the caller. Returns 0 or a negative error. */
static int dxa_mt_run(AVCodecContext *avctx, DxaMT *mt, DxaChan *ch, const DxaPar *par, int32_t **x, int32_t **e,
                      int C, int n, int enc)
{
    memset(mt->prog, 0, C * sizeof(*mt->prog));
    mt->err = 0; mt->n = n; mt->enc = enc; mt->ch = ch; mt->par = par; mt->x = x; mt->e = e; mt->ch3 = NULL;
    avctx->execute2(avctx, dxa_mt_job, mt, NULL, C);
    return mt->err ? AVERROR_INVALIDDATA : 0;
}
/* the same for bitstream version 3; rc3[c] must be initialised by the caller unless mode is 3 (prediction pass).
   Returns 0, 1 (prediction pass only: a residual did not fit 32 bits) or a negative error. */
static int dxa3_mt_run(AVCodecContext *avctx, DxaMT *mt, Dxa3Chan *ch, const Dxa3Par *par, int32_t **x, int32_t **e,
                       int C, int n, int mode)
{
    memset(mt->prog, 0, C * sizeof(*mt->prog));
    mt->err = 0; mt->wide = 0; mt->n = n; mt->enc = mode; mt->ch3 = ch; mt->par3 = par; mt->x = x; mt->e = e;
    avctx->execute2(avctx, dxa_mt_job, mt, NULL, C);
    if (mt->err)
        return AVERROR_INVALIDDATA;
    for (int c = 0; c < C; c++)
        if (mt->rc3[c].err)
            return AVERROR_INVALIDDATA;
    return mt->wide;
}

#endif /* DCXAUDIO_MT_H */
