/*
 * dcxv decoder inside FFmpeg: a frame that needs a reference must be refused when the reference does not fit it.
 * A crafted packet can announce another pixel format, slice count or bitstream version than the frame before it; the
 * decoder then used planes that were missing or too small, or statistics that were never set.
 *
 * usage (after ./rebuild.sh, from the repository):
 *   cc -O1 -Iffmpeg -o dcxv_ref_test test/dcxv_ref_test.c ffmpeg/libavcodec/libavcodec.a ffmpeg/libavutil/libavutil.a -lm -pthread
 *   ./dcxv_ref_test        all lines must say PASS
 *   ./dcxv_ref_test N      only case N (the unfixed decoder can crash; one process per case then shows each result)
 * Built with -fsanitize=address,undefined (test and FFmpeg libraries) it also reports reads outside a buffer and undefined shifts.
 *
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (see LICENSE.md).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libavcodec/avcodec.h"
#include "libavutil/dict.h"
#include "libavutil/pixdesc.h"
#include "../dcx/dcxv_core.h"

#define NF 3                                    /* frames per stream: one keyframe, then frames that need it */

typedef struct Stream { AVPacket *pk[NF]; AVFrame *fr[NF]; } Stream;

static void die(const char *what) { printf("FAIL setup: %s\n", what); exit(2); }

static void fill(AVFrame *f, int t)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(f->format);
    int p, x, y;
    for (p = 0; p < d->nb_components; p++) {
        int w = p ? AV_CEIL_RSHIFT(f->width, d->log2_chroma_w) : f->width, h = p ? AV_CEIL_RSHIFT(f->height, d->log2_chroma_h) : f->height;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {           /* a texture that moves, so that the frames use the reference */
                unsigned v = (unsigned)((x + 2 * t) * 7919 + (y + t) * 104729 + p * 31) * 2654435761u >> 20;
                if (d->comp[0].depth > 8) ((uint16_t *)(f->data[p] + y * f->linesize[p]))[x] = v & 1023;
                else f->data[p][y * f->linesize[p] + x] = v & 255;
            }
    }
}

static Stream make(enum AVPixelFormat fmt, int w, int h, const char *version, const char *slices)
{
    const AVCodec *c = avcodec_find_encoder_by_name("dcxv");
    AVCodecContext *e = c ? avcodec_alloc_context3(c) : NULL;
    AVDictionary *o = NULL;
    Stream s;
    int i;
    if (!e) die("no dcxv encoder");
    e->width = w; e->height = h; e->pix_fmt = fmt; e->time_base = (AVRational){ 1, 25 }; e->gop_size = 12; e->thread_count = 1;
    av_dict_set(&o, "dcxv_version", version, 0);
    av_dict_set(&o, "slices", slices, 0);
    if (avcodec_open2(e, c, &o) < 0) die("encoder");
    av_dict_free(&o);
    for (i = 0; i < NF; i++) {
        s.pk[i] = av_packet_alloc();
        s.fr[i] = av_frame_alloc();
        s.fr[i]->format = fmt; s.fr[i]->width = w; s.fr[i]->height = h; s.fr[i]->pts = i;
        if (av_frame_get_buffer(s.fr[i], 0) < 0) die("frame");
        fill(s.fr[i], i);
        if (avcodec_send_frame(e, s.fr[i]) < 0 || (i && avcodec_receive_packet(e, s.pk[i - 1]) < 0)) die("encode");
    }                                           /* the encoder is one frame behind */
    if (avcodec_send_frame(e, NULL) < 0 || avcodec_receive_packet(e, s.pk[NF - 1]) < 0) die("encode");
    for (i = 0; i < NF; i++) if ((s.pk[i]->data[0] & 1) != (i == 0)) die("keyframe flag");
    avcodec_free_context(&e);
    return s;
}

static void drop(Stream *s)
{
    int i;
    for (i = 0; i < NF; i++) { av_packet_free(&s->pk[i]); av_frame_free(&s->fr[i]); }
}

static AVCodecContext *open_dec(int w, int h)
{
    const AVCodec *c = avcodec_find_decoder_by_name("dcxv");
    AVCodecContext *d = c ? avcodec_alloc_context3(c) : NULL;
    if (!d) die("no dcxv decoder");
    d->width = w; d->height = h; d->thread_count = 1;
    if (avcodec_open2(d, c, NULL) < 0) die("decoder");
    return d;
}

/* one packet: 0 = a frame came out, else the error */
static int dec(AVCodecContext *d, const AVPacket *pk, AVFrame *out)
{
    int r = avcodec_send_packet(d, pk);
    return r < 0 ? r : avcodec_receive_frame(d, out);
}

static int same(const AVFrame *a, const AVFrame *b)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(a->format);
    int p, y;
    if (a->format != b->format || a->width != b->width || a->height != b->height) return 0;
    for (p = 0; p < d->nb_components; p++) {
        int w = p ? AV_CEIL_RSHIFT(a->width, d->log2_chroma_w) : a->width, h = p ? AV_CEIL_RSHIFT(a->height, d->log2_chroma_h) : a->height;
        for (y = 0; y < h; y++)
            if (memcmp(a->data[p] + y * a->linesize[p], b->data[p] + y * b->linesize[p], (size_t)w * (d->comp[0].depth > 8 ? 2 : 1))) return 0;
    }
    return 1;
}

typedef struct Case {
    const char *name;
    enum AVPixelFormat f0; int w0, h0; const char *v0, *s0;     /* the stream whose keyframe is decoded */
    enum AVPixelFormat f1; int w1, h1; const char *v1, *s1;     /* the stream of the frame that follows it */
} Case;

#define P420 AV_PIX_FMT_YUV420P
#define P444 AV_PIX_FMT_YUV444P
#define P420T AV_PIX_FMT_YUV420P10
#define GREY AV_PIX_FMT_GRAY8
static const Case cases[] = {
    { "grey -> 4:2:0, version 2",              GREY,  320, 192, "2", "2", P420,  320, 192, "2", "2" },
    { "grey -> 4:2:0, version 3",              GREY,  320, 192, "3", "2", P420,  320, 192, "3", "2" },
    { "4:2:0 -> 4:4:4, version 2",             P420,  320, 192, "2", "2", P444,  320, 192, "2", "2" },
    { "4:2:0 -> 4:4:4, version 3",             P420,  320, 192, "3", "2", P444,  320, 192, "3", "2" },
    { "8-bit -> 10-bit, version 2",            P420,  320, 192, "2", "2", P420T, 320, 192, "2", "2" },
    { "8-bit -> 10-bit, version 3",            P420,  320, 192, "3", "2", P420T, 320, 192, "3", "2" },
    { "2 -> 3 slices, version 2",              P420,  320, 192, "2", "2", P420,  320, 192, "2", "3" },
    { "2 -> 3 slices, version 3",              P420,  320, 192, "3", "2", P420,  320, 192, "3", "3" },
    { "version 3 -> 2",                        P420,  320, 192, "3", "2", P420,  320, 192, "2", "2" },
    { "version 2 -> 3",                        P420,  320, 192, "2", "2", P420,  320, 192, "3", "2" },
    { "larger frame (set by the application), version 2", P420, 64, 64, "2", "2", P420, 640, 384, "2", "2" },
    { "larger frame (set by the application), version 3", P420, 64, 64, "3", "2", P420, 640, 384, "3", "2" },
};
#define NCASES ((int)(sizeof(cases) / sizeof(cases[0])))

/* the frame of the other stream is refused, and the first stream then goes on bit-exact */
static int mismatch(const Case *c)
{
    Stream a = make(c->f0, c->w0, c->h0, c->v0, c->s0), b = make(c->f1, c->w1, c->h1, c->v1, c->s1);
    AVCodecContext *d = open_dec(c->w0, c->h0);
    AVFrame *o = av_frame_alloc();
    int ok, r;
    ok = dec(d, a.pk[0], o) == 0 && same(o, a.fr[0]);
    d->width = c->w1; d->height = c->h1;
    r = dec(d, b.pk[1], o);
    if (r != AVERROR_INVALIDDATA) { printf("  accepted, result %d\n", r); ok = 0; }
    d->width = c->w0; d->height = c->h0;
    if (dec(d, a.pk[1], o) || !same(o, a.fr[1])) { printf("  the stream does not go on after the refused frame\n"); ok = 0; }
    av_frame_free(&o);
    avcodec_free_context(&d);
    drop(&a); drop(&b);
    return ok;
}

/* a keyframe of another format that is cut off, then a frame of that format: the old picture must not be its reference;
 * a whole keyframe of the new format is a valid change and decodes */
static int broken_key(const char *version)
{
    Stream a = make(P420, 320, 192, version, "2"), b = make(P444, 320, 192, version, "2");
    AVCodecContext *d = open_dec(320, 192);
    AVFrame *o = av_frame_alloc();
    AVPacket *cut = av_packet_clone(b.pk[0]);
    int ok, i;
    cut->size = 40;
    ok = dec(d, a.pk[0], o) == 0 && dec(d, cut, o) < 0;
    if (dec(d, b.pk[1], o) != AVERROR_INVALIDDATA) { printf("  accepted after the broken keyframe\n"); ok = 0; }
    for (i = 0; i < NF; i++) if (dec(d, b.pk[i], o) || !same(o, b.fr[i])) { printf("  frame %d of the new format differs\n", i); ok = 0; }
    av_packet_free(&cut);
    av_frame_free(&o);
    avcodec_free_context(&d);
    drop(&a); drop(&b);
    return ok;
}

/* a version 2 keyframe whose first symbol has an exponent of 3000. Any picture will do, but the decoder must not shift an
 * int by more than its width (reported when it is built with -fsanitize=undefined) */
static int long_exponent(void)
{
    const uint8_t head[4] = { 1, 2, 4, 1 };     /* keyframe, version 2, grey, one slice */
    AVCodecContext *d = open_dec(64, 64);
    AVFrame *o = av_frame_alloc();
    AVPacket *p = av_packet_alloc();
    DcxBuf b = { 0 };
    DcxCoder c;
    DcxvSt st;
    int i, ok;
    dcxv_st_reset(&st);
    dcx_enc_init(&c, &b);
    dcxv_bit(&c, &st, 0, 0, 1);                 /* not zero */
    for (i = 0; i < 3000; i++) dcxv_bit(&c, &st, 1 + (i < 9 ? i : 9), 1, 1);
    dcx_enc_flush(&c);
    if (b.err || av_new_packet(p, 8 + (int)b.n) < 0) die("packet");
    memcpy(p->data, head, 4);
    for (i = 0; i < 4; i++) p->data[4 + i] = (uint8_t)(b.n >> 8 * i);
    memcpy(p->data + 8, b.d, b.n);
    free(b.d);
    ok = dec(d, p, o) == 0;
    av_packet_free(&p);
    av_frame_free(&o);
    avcodec_free_context(&d);
    return ok;
}

int main(int argc, char **argv)
{
    int i, only = argc > 1 ? atoi(argv[1]) : 0, fail = 0;
    av_log_set_level(AV_LOG_QUIET);
    for (i = 1; i <= NCASES + 3; i++) {
        const char *name = i <= NCASES ? cases[i - 1].name : i == NCASES + 1 ? "broken keyframe of another format, version 2"
                         : i == NCASES + 2 ? "broken keyframe of another format, version 3" : "exponent of 3000, version 2";
        int ok;
        if (only && i != only) continue;
        printf("R%d %s\n", i, name);
        fflush(stdout);
        ok = i <= NCASES ? mismatch(&cases[i - 1]) : i == NCASES + 1 ? broken_key("2") : i == NCASES + 2 ? broken_key("3") : long_exponent();
        printf("%s R%d\n", ok ? "PASS" : "FAIL", i);
        fflush(stdout);
        fail |= !ok;
    }
    return fail;
}
