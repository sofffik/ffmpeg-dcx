/* decbench: time video decoding only. All packets are read into memory first; the timed loop is send packet /
 * receive frame (libavcodec) or dcxv_decode (libdcx), nothing else: no file reading, no output stage.
 * Bit-exactness: a separate untimed pass hashes every decoded sample (rows of Y, U, V, frame after frame); the same
 * hash of the source y4m (decoded by libavcodec's rawvideo path) must match.
 *   decbench hash <file>                       -> HASH <file> av <hex> <frames>
 *   decbench time <file> <rounds> <lib> <t1> [t2..]  -> TIME <file> av|lib <threads> <round> <frames> <wall_s> <cpu_s>
 *     lib = 1 (dcxv files): each round also runs libdcx with the same thread counts; its hash is printed (LIBHASH).
 *     DCXSIMD="0 3 4": run libdcx once per decoder kind instead of once, and tag the rows lib<kind> (LIBHASH too,
 *     so that every kind is checked bit-exact against the source in the same run). Default: the CPU's own pick, "lib".
 *     The libavcodec path is skipped when this libavcodec has no decoder for the file (e.g. dcxv in a stock FFmpeg).
 * Rounds are the outer loop so that slow phases of a shared machine hit every setting alike.
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>
#ifdef WITH_LIBDCX
#include "lib/dcx.h"
#endif

static double wall(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static double cpu(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static uint64_t hbytes(uint64_t h, const uint8_t *p, size_t n)
{
    size_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, p + i, 8); h = (h ^ w) * 0x100000001b3ull; h ^= h >> 29; }
    for (; i < n; i++) { h = (h ^ p[i]) * 0x100000001b3ull; h ^= h >> 29; }
    return h;
}
static uint64_t hframe(uint64_t h, const AVFrame *f)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(f->format);
    int p, y, bps = d->comp[0].depth > 8 ? 2 : 1, np = d->nb_components > 3 ? 3 : d->nb_components;
    for (p = 0; p < np; p++) {
        int w = p ? AV_CEIL_RSHIFT(f->width, d->log2_chroma_w) : f->width;
        int hh = p ? AV_CEIL_RSHIFT(f->height, d->log2_chroma_h) : f->height;
        for (y = 0; y < hh; y++) h = hbytes(h, f->data[p] + (ptrdiff_t)y * f->linesize[p], (size_t)w * bps);
    }
    return h;
}

typedef struct Clip { AVPacket **pk; int n; AVCodecParameters *par; const AVCodec *codec; } Clip;

static int load(const char *fn, Clip *c)
{
    AVFormatContext *fc = NULL;
    int si, cap = 0;
    if (avformat_open_input(&fc, fn, NULL, NULL) < 0 || avformat_find_stream_info(fc, NULL) < 0) return -1;
    si = av_find_best_stream(fc, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (si < 0) return -1;
    c->par = avcodec_parameters_alloc();
    avcodec_parameters_copy(c->par, fc->streams[si]->codecpar);
    c->codec = avcodec_find_decoder(c->par->codec_id);
    c->n = 0; c->pk = NULL;
    for (;;) {
        AVPacket *p = av_packet_alloc();
        if (av_read_frame(fc, p) < 0) { av_packet_free(&p); break; }
        if (p->stream_index != si) { av_packet_free(&p); continue; }
        if (c->n == cap) { cap = cap ? 2 * cap : 256; c->pk = realloc(c->pk, cap * sizeof *c->pk); }
        c->pk[c->n++] = p;
    }
    avformat_close_input(&fc);
    return c->n > 0 ? 0 : -1;
}

/* decode every packet once; returns frames, or -1. If hash != NULL, hashes each frame (only in untimed passes). */
static int run_av(const Clip *c, int threads, uint64_t *hash, double *tw, double *tc)
{
    AVCodecContext *ctx = avcodec_alloc_context3(c->codec);
    AVFrame *fr = av_frame_alloc();
    int i, ret, nf = 0;
    double w0, c0;
    avcodec_parameters_to_context(ctx, c->par);
    ctx->thread_count = threads;
    ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    if (avcodec_open2(ctx, c->codec, NULL) < 0) return -1;
    w0 = wall(); c0 = cpu();
    for (i = 0; i <= c->n; i++) {
        const AVPacket *p = i < c->n ? c->pk[i] : NULL;        /* NULL = flush */
        for (;;) {
            ret = avcodec_send_packet(ctx, p);
            while (avcodec_receive_frame(ctx, fr) == 0) { if (hash) *hash = hframe(*hash, fr); nf++; av_frame_unref(fr); }
            if (ret != AVERROR(EAGAIN)) break;
        }
        if (ret < 0 && ret != AVERROR_EOF) { fprintf(stderr, "decode error %d at packet %d\n", ret, i); nf = -1; break; }
    }
    *tw = wall() - w0; *tc = cpu() - c0;
    av_frame_free(&fr); avcodec_free_context(&ctx);
    return nf;
}

#ifdef WITH_LIBDCX
static int run_lib(const Clip *c, int threads, uint64_t *hash, double *tw, double *tc, int simd)
{
    int w = c->par->width, h = c->par->height, i, fmt = 0, nf = 0;
    size_t ys = (size_t)w * h * 2, cs = (size_t)((w + 1) / 2) * ((h + 1) / 2) * 2;
    uint8_t *buf = malloc(ys + 2 * cs);
    DcxvDecoder *d = dcxv_decoder_create(w, h);
    double w0, c0;
    if (!buf || !d) return -1;
    if (dcxv_decoder_set_simd(d, simd) < 0 || (simd >= 0 && dcxv_decoder_get_simd(d) != simd)) {
        dcxv_decoder_free(d); free(buf); return -2;              /* this build or this CPU has no such kind */
    }
    dcxv_decoder_set_threads(d, threads);
    fmt = dcxv_packet_format(c->pk[0]->data, c->pk[0]->size);
    if (fmt != DCXV_YUV420P && fmt != DCXV_YUV420P10) { fprintf(stderr, "lib path: only 4:2:0 here\n"); return -1; }
    {
        int bps = fmt >= 5 ? 2 : 1, cw = (w + 1) / 2, ch = (h + 1) / 2;
        void *pl[3] = { buf, buf + (size_t)w * h * bps, buf + (size_t)w * h * bps + (size_t)cw * ch * bps };
        ptrdiff_t st[3] = { (ptrdiff_t)w * bps, (ptrdiff_t)cw * bps, (ptrdiff_t)cw * bps };
        w0 = wall(); c0 = cpu();
        for (i = 0; i < c->n; i++) {
            int ff;
            if (dcxv_decode(d, c->pk[i]->data, c->pk[i]->size, pl, st, &ff)) { fprintf(stderr, "lib decode error\n"); return -1; }
            if (hash) *hash = hbytes(*hash, buf, (size_t)w * h * bps + 2 * (size_t)cw * ch * bps);
            nf++;
        }
        *tw = wall() - w0; *tc = cpu() - c0;
    }
    dcxv_decoder_free(d); free(buf);
    return nf;
}
#endif

int main(int argc, char **argv)
{
    Clip c;
    double tw, tc;
    int nf;
    if (argc < 3 || load(argv[2], &c) < 0) { fprintf(stderr, "usage: decbench hash|time <file> [rounds lib threads...]\n"); return 1; }
    if (!strcmp(argv[1], "hash")) {
        uint64_t h = 0xcbf29ce484222325ull;
        if (!c.codec) return 1;
        nf = run_av(&c, 4, &h, &tw, &tc);
        printf("HASH %s av %016llx %d\n", argv[2], (unsigned long long)h, nf);
        return nf < 0;
    }
    if (argc < 6) return 1;
    {
        int rounds = atoi(argv[3]), lib = atoi(argv[4]), r, k, kind[8], nkind = 0;
        const char *ks = getenv("DCXSIMD");
        if (ks) { char *e; long v; while (*ks && nkind < 8) { v = strtol(ks, &e, 10); if (e == ks) break; kind[nkind++] = (int)v; ks = e; while (*ks == ' ' || *ks == ',') ks++; } }
        if (!nkind) { kind[0] = -1; nkind = 1; }
        if (c.codec) {                                          /* untimed pass: hash, and warms the caches */
            uint64_t h = 0xcbf29ce484222325ull;
            nf = run_av(&c, 4, &h, &tw, &tc);
            printf("HASH %s av %016llx %d\n", argv[2], (unsigned long long)h, nf);
        }
#ifdef WITH_LIBDCX
        if (lib) {
            for (k = 0; k < nkind; k++) {
                uint64_t hl = 0xcbf29ce484222325ull;
                nf = run_lib(&c, 0, &hl, &tw, &tc, kind[k]);
                if (nf == -2) { printf("NOKIND %s %d\n", argv[2], kind[k]); kind[k] = -99; continue; }
                printf("LIBHASH %s %016llx %d kind %d\n", argv[2], (unsigned long long)hl, nf, kind[k]);
            }
        }
#else
        lib = 0;
#endif
        for (r = 1; r <= rounds; r++)
            for (k = 5; k < argc; k++) {
                int t = atoi(argv[k]);
                if (c.codec) {
                    nf = run_av(&c, t, NULL, &tw, &tc);
                    printf("TIME %s av %d %d %d %.4f %.4f\n", argv[2], t, r, nf, tw, tc);
                }
#ifdef WITH_LIBDCX
                if (lib) {
                    int q;
                    for (q = 0; q < nkind; q++) {
                        if (kind[q] == -99) continue;
                        nf = run_lib(&c, t, NULL, &tw, &tc, kind[q]);
                        if (nf < 0) continue;
                        if (nkind == 1 && kind[0] == -1) printf("TIME %s lib %d %d %d %.4f %.4f\n", argv[2], t, r, nf, tw, tc);
                        else printf("TIME %s lib%d %d %d %d %.4f %.4f\n", argv[2], kind[q], t, r, nf, tw, tc);
                    }
                }
#endif
                fflush(stdout);
            }
    }
    return 0;
}
