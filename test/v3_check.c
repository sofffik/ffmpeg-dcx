/*
 * libdcx check and timing for dcxv bitstream version 3, against version 2 in the same process.
 * usage: v3_check clip.y4m [frames] [rounds] [slices] [gop]
 *   encodes the clip as version 2 and version 3 (libdcx), decodes version 3 with every decoder kind (scalar, AVX2
 *   gathers, AVX2 permutes, NEON, NEON lockstep) on 1 thread and on all threads, and version 2 on 1 thread; every decoded frame is compared
 *   with the source. Then times one-thread decoding (median of `rounds`). Exit code 1 if anything is not bit-exact.
 * y4m: 4:2:0, 4:2:2, 4:4:4 or mono, 8-bit or 10-bit (C420p10 ...).
 *
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (see LICENSE.md).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../lib/dcx.h"
#ifdef _WIN32
#include <windows.h>
static double now(void) { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }
#else
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
#endif
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

typedef struct Clip { int w, h, fmt, bps, planes, pw[3], ph[3], nf; size_t psz[3], fsz; uint8_t **fr; } Clip;
typedef struct Pk { uint8_t **d; size_t *n, tot; } Pk;

static int read_y4m(const char *fn, int maxf, Clip *c)
{
    FILE *f = fopen(fn, "rb");
    char hdr[1024], *s, l[256];
    int p, ten, kind;
    if (!f || !fgets(hdr, sizeof hdr, f)) return -1;
    c->w = atoi(strstr(hdr, " W") + 2); c->h = atoi(strstr(hdr, " H") + 2);
    s = strstr(hdr, " C");
    ten = s && strstr(s, "p10") == s + 5;
    kind = !s || !strncmp(s, " C420", 5) ? 0 : !strncmp(s, " C422", 5) ? 1 : !strncmp(s, " C444", 5) ? 2 : !strncmp(s, " Cmono", 6) ? 3 : -1;
    if (kind < 0) { fprintf(stderr, "unsupported y4m colour space\n"); return -1; }
    if (s && ten == 0 && strstr(s, "p10")) ten = 1;
    c->fmt = 1 + kind + (ten ? 4 : 0); c->bps = ten ? 2 : 1;
    c->planes = kind == 3 ? 1 : 3;
    for (p = 0; p < c->planes; p++) {
        c->pw[p] = p && kind < 2 ? (c->w + 1) / 2 : c->w;
        c->ph[p] = p && kind == 0 ? (c->h + 1) / 2 : c->h;
        c->psz[p] = (size_t)c->pw[p] * c->ph[p] * c->bps;
    }
    c->fsz = 0; for (p = 0; p < c->planes; p++) c->fsz += c->psz[p];
    c->fr = calloc(maxf, sizeof(*c->fr));
    for (c->nf = 0; c->nf < maxf; c->nf++) {
        c->fr[c->nf] = malloc(c->fsz);
        if (!fgets(l, sizeof l, f) || fread(c->fr[c->nf], 1, c->fsz, f) != c->fsz) { free(c->fr[c->nf]); break; }
    }
    fclose(f);
    return c->nf > 0 ? 0 : -1;
}

static void planes_of(const Clip *c, uint8_t *b, void *pl[3], ptrdiff_t st[3])
{
    int p; size_t off = 0;
    for (p = 0; p < 3; p++) { pl[p] = NULL; st[p] = 0; }
    for (p = 0; p < c->planes; p++) { pl[p] = b + off; st[p] = (ptrdiff_t)c->pw[p] * c->bps; off += c->psz[p]; }
}

static int encode(const Clip *c, int version, int slices, int gop, Pk *pk)
{
    DcxvEncoder *e = dcxv_encoder_create(c->w, c->h, c->fmt, gop, slices, 0);
    int j, key;
    if (!e || dcxv_encoder_set_version(e, version) < 0) return -1;
    pk->d = calloc(c->nf, sizeof(*pk->d)); pk->n = calloc(c->nf, sizeof(*pk->n)); pk->tot = 0;
    for (j = 0; j < c->nf; j++) {
        void *pl[3]; ptrdiff_t st[3];
        planes_of(c, c->fr[j], pl, st);
        if (dcxv_encode(e, (const void *const *)pl, st, &pk->d[j], &pk->n[j], &key) < 0) return -1;
        pk->tot += pk->n[j];
    }
    dcxv_encoder_free(e);
    return 0;
}

/* decodes every packet; check = 1 compares with the source. Returns mismatching frames (or -1 on error) */
static int decode(const Clip *c, const Pk *pk, int threads, int simd, int check, uint8_t *out, int *used)
{
    DcxvDecoder *d = dcxv_decoder_create(c->w, c->h);
    int j, bad = 0, fmt;
    dcxv_decoder_set_threads(d, threads);
    dcxv_decoder_set_simd(d, simd);
    for (j = 0; j < c->nf; j++) {
        void *pl[3]; ptrdiff_t st[3]; int r;
        planes_of(c, out, pl, st);
        if ((r = dcxv_decode(d, pk->d[j], pk->n[j], pl, st, &fmt)) < 0) { fprintf(stderr, "decode error %d at frame %d\n", r, j); dcxv_decoder_free(d); return -1; }
        if (check && memcmp(out, c->fr[j], c->fsz)) bad++;
    }
    if (used) *used = dcxv_decoder_get_simd(d);
    dcxv_decoder_free(d);
    return bad;
}

int main(int argc, char **argv)
{
    Clip c;
    Pk p2, p3;
    int nf = argc > 2 ? atoi(argv[2]) : 30, rounds = argc > 3 ? atoi(argv[3]) : 5, slices = argc > 4 ? atoi(argv[4]) : 12;
    int gop = argc > 5 ? atoi(argv[5]) : 250, fail = 0, k, best, r;
    const char *kn[5] = { "scalar", "AVX2 gathers", "AVX2 permutes", "NEON", "NEON lockstep" };
    double tk[5];
    uint8_t *out;
    if (argc < 2) { fprintf(stderr, "usage: v3_check clip.y4m [frames] [rounds] [slices] [gop]\n"); return 2; }
    if (read_y4m(argv[1], nf, &c) < 0) { fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
    out = malloc(c.fsz);
    printf("%s: %dx%d format %d, %d frames, %d slices, gop %d, libdcx %s\n", strrchr(argv[1], '/') ? strrchr(argv[1], '/') + 1 : argv[1],
           c.w, c.h, c.fmt, c.nf, slices, gop, dcx_version());
    if (encode(&c, 2, slices, gop, &p2) < 0 || encode(&c, 3, slices, gop, &p3) < 0) { printf("ENCODE FAILED\n"); return 1; }
    printf("  size: v2 %zu B, v3 %zu B = %+.2f %%\n", p2.tot, p3.tot, 100.0 * ((double)p3.tot / p2.tot - 1));
    r = decode(&c, &p2, 1, -1, 1, out, NULL);
    printf("  check v2 decode, 1 thread: %s\n", r ? "NOT EXACT" : "bit-exact"); fail |= r != 0;
    decode(&c, &p3, 1, -1, 0, out, &best);
    for (k = 0; k < 5; k++) {
        int used;
        r = decode(&c, &p3, 1, k, 1, out, &used);
        if (used != k) { printf("  check v3 %s: not available on this CPU\n", kn[k]); continue; }
        printf("  check v3 %s, 1 thread: %s\n", kn[k], r ? "NOT EXACT" : "bit-exact"); fail |= r != 0;
        r = decode(&c, &p3, 0, k, 1, out, &used);
        printf("  check v3 %s, all threads: %s\n", kn[k], r ? "NOT EXACT" : "bit-exact"); fail |= r != 0;
    }
    if (rounds > 0) {
        double *t2 = calloc(rounds, sizeof(double)), *t3 = calloc(rounds, sizeof(double)), *tc = calloc(rounds, sizeof(double)), t0;
        double *t2a = calloc(rounds, sizeof(double)), *t3a = calloc(rounds, sizeof(double)), *tv = calloc(5 * (size_t)rounds, sizeof(double));
        int q;
        for (q = 0; q < rounds; q++) {
            t0 = now(); decode(&c, &p2, 1, -1, 0, out, NULL); t2[q] = now() - t0;
            t0 = now(); decode(&c, &p3, 1, best, 0, out, NULL); t3[q] = now() - t0;
            t0 = now(); decode(&c, &p3, 1, 0, 0, out, NULL); tc[q] = now() - t0;
            t0 = now(); decode(&c, &p2, 0, -1, 0, out, NULL); t2a[q] = now() - t0;
            t0 = now(); decode(&c, &p3, 0, best, 0, out, NULL); t3a[q] = now() - t0;
            for (k = 0; k < 5; k++) {
                int used;
                t0 = now(); decode(&c, &p3, 1, k, 0, out, &used); tv[k * rounds + q] = used == k ? now() - t0 : 0;
            }
        }
        for (k = 0; k < 5; k++) { qsort(tv + k * rounds, rounds, sizeof(double), cmpd); tk[k] = tv[k * rounds + rounds / 2]; }
        qsort(t2, rounds, sizeof(double), cmpd); qsort(t3, rounds, sizeof(double), cmpd); qsort(tc, rounds, sizeof(double), cmpd);
        qsort(t2a, rounds, sizeof(double), cmpd); qsort(t3a, rounds, sizeof(double), cmpd);
        q = rounds / 2;
        printf("  1 thread, median of %d: v2 %.1f fps | v3 %s %.1f fps = %.2fx v2 | v3 scalar %.1f fps = %.2fx v2\n", rounds,
               c.nf / t2[q], kn[best], c.nf / t3[q], t2[q] / t3[q], c.nf / tc[q], t2[q] / tc[q]);
        printf("  all threads: v2 %.1f fps | v3 %.1f fps = %.2fx v2\n", c.nf / t2a[q], c.nf / t3a[q], t2a[q] / t3a[q]);
        printf("  KIND 0 scalar         %.2f fps\n", tk[0] > 0 ? c.nf / tk[0] : 0.0);
        for (k = 1; k < 5; k++)
            if (tk[k] > 0) printf("  KIND %d %-14s %.2f fps = %.3fx scalar v3\n", k, kn[k], c.nf / tk[k], tk[0] / tk[k]);
    }
    printf("  RESULT: %s\n", fail ? "FAIL" : "all bit-exact");
    return fail;
}
