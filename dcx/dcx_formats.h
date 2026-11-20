/*
 * dcx: pixel formats carried in the packet's first byte (0x80 | code). Code 0 = original float32 depth sample.
 * Codes 1-4 have 8-bit samples (dcx and dcxv). Codes 5-8 have 10-bit samples in 16-bit words (dcxv only).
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
#ifndef AVCODEC_DCX_FORMATS_H
#define AVCODEC_DCX_FORMATS_H

#include "libavutil/common.h"
#include "libavutil/pixdesc.h"
#include "libavutil/pixfmt.h"

#define DCX_NFMT8 5                 /* codes below this have 8-bit samples (or are the float32 depth code 0) */
static const enum AVPixelFormat dcx_code_fmt[] = {
    AV_PIX_FMT_GRAYF32LE, AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV422P, AV_PIX_FMT_YUV444P, AV_PIX_FMT_GRAY8,
    AV_PIX_FMT_YUV420P10, AV_PIX_FMT_YUV422P10, AV_PIX_FMT_YUV444P10, AV_PIX_FMT_GRAY10,
};

static inline int dcx_code_bits(int code) { return code >= DCX_NFMT8 ? 10 : 8; }

static inline int dcx_format_code(enum AVPixelFormat f)
{
    int i;
    for (i = 1; i < FF_ARRAY_ELEMS(dcx_code_fmt); i++)
        if (dcx_code_fmt[i] == f)
            return i;
    return 0;
}

static inline void dcx_plane_dims(const AVPixFmtDescriptor *d, int W, int H, int p, int *pw, int *ph)
{
    if (p == 1 || p == 2) {
        *pw = AV_CEIL_RSHIFT(W, d->log2_chroma_w);
        *ph = AV_CEIL_RSHIFT(H, d->log2_chroma_h);
    } else {
        *pw = W;
        *ph = H;
    }
}

#endif /* AVCODEC_DCX_FORMATS_H */
