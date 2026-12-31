/*
 * libdcx: standalone C library for the dcx, dcxv and dcxa lossless codecs (no FFmpeg needed).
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
 * Packets are the same bytes the FFmpeg encoders write: a dcx depth frame from dcx_depth_encode() equals an
 * FFmpeg "dcx" packet (grayf32le), and a dcxv packet equals the FFmpeg "dcxv" packet for the same frames, format,
 * keyframe interval (-g) and slice count (-slices). All functions return 0 or a positive count on success and a
 * negative DCX_E... code on error. Buffers returned through uint8_t ** are released with dcx_free().
 */
#ifndef LIBDCX_H
#define LIBDCX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(LIBDCX_BUILD)
#define DCX_API __declspec(dllexport)
#elif defined(_WIN32) && defined(LIBDCX_DLL)
#define DCX_API __declspec(dllimport)
#elif defined(__GNUC__)
#define DCX_API __attribute__((visibility("default")))
#else
#define DCX_API
#endif

#define DCX_VERSION_MAJOR 1
#define DCX_VERSION_MINOR 6
#define DCX_VERSION_PATCH 0

#define DCX_E_ARG     (-1)    /* invalid argument */
#define DCX_E_MEM     (-2)    /* out of memory */
#define DCX_E_DATA    (-3)    /* corrupt or unsupported data */
#define DCX_E_ORDER   (-4)    /* a dcxv decoder got a non-key packet before its first keyframe */
#define DCX_E_BUILD   (-5)    /* dcxa: the library was compiled with fused multiply-add and refuses to run */

/* dcxv sample formats; the numbers are the format codes stored in every dcxv packet */
enum DcxvFormat {
    DCXV_YUV420P = 1, DCXV_YUV422P = 2, DCXV_YUV444P = 3, DCXV_GRAY = 4,               /* 8-bit samples */
    DCXV_YUV420P10 = 5, DCXV_YUV422P10 = 6, DCXV_YUV444P10 = 7, DCXV_GRAY10 = 8        /* 10-bit, in uint16 */
};

DCX_API const char *dcx_version(void);
DCX_API void dcx_free(void *p);

/* ---- dcx: one 32-bit float depth frame, coded on its own ----
 * stride is in floats. The bit patterns are kept exactly (any float, including NaN and -0). */
DCX_API int dcx_depth_encode(const float *px, int width, int height, ptrdiff_t stride, uint8_t **out, size_t *out_size);
DCX_API int dcx_depth_decode(const uint8_t *in, size_t size, int width, int height, float *px, ptrdiff_t stride);

/* ---- dcxv: video, frames coded in order, a keyframe every `gop` frames ----
 * Planes: Y, then U and V (not for GRAY formats). Chroma size: 4:2:0 = ((w+1)/2, (h+1)/2), 4:2:2 = ((w+1)/2, h).
 * 8-bit formats take uint8 samples, 10-bit formats uint16 samples (0..1023). Strides are in BYTES.
 * gop <= 0 means 12 and slices <= 0 means 12 (the FFmpeg defaults; a stream decodes on at most `slices` threads);
 * exhaustive = 1 is FFmpeg's -me 1. */
typedef struct DcxvEncoder DcxvEncoder;
typedef struct DcxvDecoder DcxvDecoder;

DCX_API DcxvEncoder *dcxv_encoder_create(int width, int height, int format, int gop, int slices, int exhaustive);
/* encodes the next frame; *keyframe is set to 1 for keyframes */
DCX_API int dcxv_encode(DcxvEncoder *e, const void *const planes[3], const ptrdiff_t strides[3],
                        uint8_t **packet, size_t *packet_size, int *keyframe);
DCX_API void dcxv_encoder_free(DcxvEncoder *e);
/* bitstream version of the packets: 3 (the default since 1.4; decodes 5-14x faster than 2 on x86-64 with AVX2, about
 * +0.5 % size) or 2. Only before the first frame. Every decoder of libdcx >= 1.3 reads both. */
DCX_API int dcxv_encoder_set_version(DcxvEncoder *e, int version);

DCX_API DcxvDecoder *dcxv_decoder_create(int width, int height);
/* threads that decode the slices of a frame in parallel (same output for any value): 0 = one per CPU (the default),
 * 1 = only the calling thread. A file decodes on at most as many threads as it has slices (-slices / slices=). */
DCX_API int dcxv_decoder_set_threads(DcxvDecoder *d, int threads);
/* reads the format from the packet (returned in *format); planes must be large enough for that format */
DCX_API int dcxv_decode(DcxvDecoder *d, const uint8_t *packet, size_t size, void *const planes[3],
                        const ptrdiff_t strides[3], int *format);
/* version-3 decoder kind: -1 = the fastest for this CPU (default), 0 = scalar, 1 = AVX2 with gathers (fastest on
 * Intel), 2 = AVX2 with permutes (fastest on AMD), 3 = NEON one slice-plane per step (AArch64), 4 = NEON two
 * slice-planes in lockstep. Same output for every value; a kind this build or this CPU cannot run falls back to
 * scalar. dcxv_decoder_get_simd returns the kind in use (or that will be used). */
DCX_API int dcxv_decoder_set_simd(DcxvDecoder *d, int simd);
DCX_API int dcxv_decoder_get_simd(const DcxvDecoder *d);
/* format of a packet without decoding it (or a negative error) */
DCX_API int dcxv_packet_format(const uint8_t *packet, size_t size);
DCX_API void dcxv_decoder_free(DcxvDecoder *d);

/* ---- dcxa: lossless PCM audio (lib/dcxa.c; static linking also needs -lm) ----
 * Samples are interleaved (channel 0, channel 1, ... for one instant, then the next). For bits == 16 they are int16;
 * for 24 and 32 they are int32, 24-bit ones left-justified (low 8 bits zero), as FFmpeg's s32 and most WAV readers
 * give them. One packet holds 1 .. DCXA_MAX_SAMPLES samples per channel and is decoded on its own. */
#define DCXA_MAX_SAMPLES (1 << 20)
typedef struct DcxaParams {      /* the options of the FFmpeg encoder, with the same ranges */
    int order;                   /* -order 1..64 */
    int short_taps;              /* -short_taps 0..255 */
    int long_taps;               /* -long_taps 0..4096 */
    int refresh;                 /* -refresh 1..65535 */
    int mid_side;                /* -mid_side 0/1 (16- and 24-bit stereo) */
    int version;                 /* -dcxa_version 2 or 3 */
    int ridge;                   /* -ridge 0..65535 (version 3) */
    int repeat;                  /* -repeat 0/1 (version 3; FFmpeg then makes packets of 2^20 samples) */
} DcxaParams;
#define DCXA_DEFAULTS { 12, 32, 0, 64, 1, 3, 100, 0 }

/* one packet from `samples` samples per channel; params NULL = the defaults */
DCX_API int dcxa_encode(const void *pcm, int samples, int channels, int bits, const DcxaParams *params,
                        uint8_t **packet, size_t *packet_size);
/* samples per channel and bits per sample of a packet (the channel count is not stored in it) */
DCX_API int dcxa_packet_info(const uint8_t *packet, size_t size, int *samples, int *bits);
/* returns the samples per channel written; capacity = samples per channel that pcm can hold */
DCX_API int dcxa_decode(const uint8_t *packet, size_t size, int channels, void *pcm, size_t capacity);
/* -1 = the fastest predictor copy for this CPU (default), 0 = the baseline one. Same bytes and samples; for tests.
 * Not thread-safe: set it before coding. */
DCX_API void dcxa_set_simd(int simd);

#ifdef __cplusplus
}
#endif
#endif /* LIBDCX_H */
