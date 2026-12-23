/*
 * dcx command-line tool (C). Lossless 32-bit float depth frames <-> .dcx files.
 *   dcx encode <in.raw> <W> <H> <out.dcx> [-j N]   raw float32 frames, W*H*4 bytes each
 *   dcx decode <in.dcx> <out.raw> [-j N]
 *   dcx verify <in.raw> <in.dcx> [-j N]            decode and compare every bit
 *   dcx info   <in.dcx>
 * .dcx file: "DCX1" | u32 W | u32 H | u32 flags (0) | then per frame: u32 size | sample   (little-endian)
 * A file cut short (crash) keeps every complete frame: the reader stops at the first incomplete one.
 * Build: cc -O2 -ffp-contract=off -o dcx dcx.c  (Windows: add nothing; POSIX: add -pthread)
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
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L   /* clock_gettime, pthreads under strict -std=c11 */
#endif
#include <stdio.h>
#include <time.h>
#include "../dcx/dcx_core.h"

#ifdef _WIN32
#include <windows.h>
typedef HANDLE dcx_thread;
#define DCX_THREAD_FN DWORD WINAPI
static int dcx_thread_start(dcx_thread *t, LPTHREAD_START_ROUTINE fn, void *arg) { *t = CreateThread(NULL, 0, fn, arg, 0, NULL); return *t ? 0 : -1; }
static void dcx_thread_join(dcx_thread t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
#else
#include <pthread.h>
#include <sys/stat.h>
typedef pthread_t dcx_thread;
#define DCX_THREAD_FN void *
static int dcx_thread_start(dcx_thread *t, void *(*fn)(void *), void *arg) { return pthread_create(t, NULL, fn, arg); }
static void dcx_thread_join(dcx_thread t) { pthread_join(t, NULL); }
#endif

#define CHUNK 64
#define MAXJ 64

static double now_s(void) { return (double)clock() / CLOCKS_PER_SEC; }
static double wall_s(void)
{
#ifdef _WIN32
    LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / (double)f.QuadPart;
#else
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9;
#endif
}
static void put32(FILE *f, uint32_t v) { uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }; fwrite(b, 1, 4, f); }
static int get32(FILE *f, uint32_t *v) { uint8_t b[4]; if (fread(b, 1, 4, f) != 4) return -1; *v = b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24); return 0; }

/* ---- a chunk of up to CHUNK frames, worked on by J threads, thread t takes frames t, t+J, ... ---- */
typedef struct Job {
    int W, H, n, J, t, err;
    uint32_t *raw;          /* n frames */
    DcxBuf *smp;            /* n samples */
    int decode;
} Job;

static DCX_THREAD_FN worker(void *arg)
{
    Job *j = (Job *)arg; size_t N = (size_t)j->W * j->H; int i;
    for (i = j->t; i < j->n; i += j->J) {
        if (j->decode) { if (dcx_decode_frame(j->smp[i].d, j->smp[i].n, j->W, j->H, j->raw + i * N, j->W) < 0) j->err = 1; }
        else if (dcx_encode_frame(j->raw + i * N, j->W, j->H, j->W, &j->smp[i]) < 0) j->err = 1;
    }
    return 0;
}
static int run_chunk(int W, int H, int n, int J, uint32_t *raw, DcxBuf *smp, int decode)
{
    Job jobs[MAXJ]; dcx_thread th[MAXJ]; int t, err = 0;
    if (J > n) J = n;
    for (t = 0; t < J; t++) {
        jobs[t].W = W; jobs[t].H = H; jobs[t].n = n; jobs[t].J = J; jobs[t].t = t; jobs[t].err = 0;
        jobs[t].raw = raw; jobs[t].smp = smp; jobs[t].decode = decode;
        if (dcx_thread_start(&th[t], worker, &jobs[t]) < 0) return -1;
    }
    for (t = 0; t < J; t++) { dcx_thread_join(th[t]); err |= jobs[t].err; }
    return err ? -1 : 0;
}

static int open_dcx(const char *p, FILE **f, uint32_t *W, uint32_t *H)
{
    char m[4]; uint32_t flags;
    *f = fopen(p, "rb");
    if (!*f) { fprintf(stderr, "cannot open %s\n", p); return -1; }
    if (fread(m, 1, 4, *f) != 4 || memcmp(m, "DCX1", 4) || get32(*f, W) || get32(*f, H) || get32(*f, &flags)) {
        fprintf(stderr, "%s is not a .dcx file\n", p); fclose(*f); return -1;
    }
    return 0;
}
/* read up to CHUNK samples; returns count, stops at an incomplete frame (*cut = 1) */
static int read_samples(FILE *f, DcxBuf *smp, int *cut)
{
    int n = 0; uint32_t sz;
    while (n < CHUNK && !get32(f, &sz)) {
        smp[n].d = (uint8_t *)malloc(sz ? sz : 1); smp[n].n = sz;
        if (!smp[n].d || fread(smp[n].d, 1, sz, f) != sz) { free(smp[n].d); *cut = 1; break; }
        n++;
    }
    return n;
}

/* ---- output files: written beside the target as <name>.part and renamed only when complete, so that a failed run
   never damages a file that was there, and an input is never its own output ---- */
static int same_file(const char *a, const char *b)
{
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION x, y; int r = 0;        /* the file itself, not its name: short names, links, case */
    HANDLE f = CreateFileA(a, 0, 7, NULL, OPEN_EXISTING, 0, NULL), g = CreateFileA(b, 0, 7, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE && g != INVALID_HANDLE_VALUE && GetFileInformationByHandle(f, &x) && GetFileInformationByHandle(g, &y))
        r = x.dwVolumeSerialNumber == y.dwVolumeSerialNumber && x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (g != INVALID_HANDLE_VALUE) CloseHandle(g);
    return r;
#else
    struct stat x, y; return !stat(a, &x) && !stat(b, &y) && x.st_dev == y.st_dev && x.st_ino == y.st_ino;
#endif
}
typedef struct Out { FILE *f; const char *path; char *tmp; } Out;
static int out_open(Out *o, const char *in, const char *path)
{
    o->f = NULL; o->path = path; o->tmp = NULL;
    if (same_file(in, path)) { fprintf(stderr, "%s is the input: choose another output name\n", path); return -1; }
    o->tmp = (char *)malloc(strlen(path) + 6);
    if (o->tmp) { strcpy(o->tmp, path); strcat(o->tmp, ".part"); if (!same_file(in, o->tmp)) o->f = fopen(o->tmp, "wb"); }
    if (!o->f) { fprintf(stderr, "cannot write %s.part\n", path); free(o->tmp); return -1; }
    return 0;
}
static int out_close(Out *o, int ok)
{
    int good = !ferror(o->f);
    if (fclose(o->f)) good = 0;
    if (ok && !good) fprintf(stderr, "writing %s failed (is the disk full?)\n", o->path);
    good = good && ok;
#ifdef _WIN32
    if (good && !MoveFileExA(o->tmp, o->path, MOVEFILE_REPLACE_EXISTING)) { fprintf(stderr, "cannot rename %s\n", o->tmp); good = 0; }
#else
    if (good && rename(o->tmp, o->path)) { fprintf(stderr, "cannot rename %s\n", o->tmp); good = 0; }
#endif
    if (!good) remove(o->tmp);
    free(o->tmp); return good ? 0 : 3;
}

static int cmd_encode(const char *in, int W, int H, const char *out, int J)
{
    size_t N = (size_t)W * H, got; FILE *fi, *fo; Out o; uint32_t *raw; DcxBuf smp[CHUNK];
    long long frames = 0, inb = 0, outb = 16; double t0 = wall_s(); int i, n;
    if (W < 1 || H < 1) { fprintf(stderr, "width and height must be positive\n"); return 1; }
    fi = fopen(in, "rb"); if (!fi) { fprintf(stderr, "cannot open %s\n", in); return 2; }
    if (out_open(&o, in, out)) { fclose(fi); return 2; }
    fo = o.f;
    fwrite("DCX1", 1, 4, fo); put32(fo, (uint32_t)W); put32(fo, (uint32_t)H); put32(fo, 0);
    raw = (uint32_t *)malloc(N * 4 * CHUNK);
    for (;;) {
        got = raw ? fread(raw, 1, N * 4 * CHUNK, fi) : 1; n = (int)(got / (N * 4));
        if (!raw || got % (N * 4) || ferror(fi)) {
            fprintf(stderr, raw ? "%s does not hold whole frames of %dx%d float32\n" : "%s: out of memory at %dx%d\n", in, W, H);
            fclose(fi); out_close(&o, 0); free(raw); return 3;
        }
        if (n == 0) break;
        if (run_chunk(W, H, n, J, raw, smp, 0) < 0) { fprintf(stderr, "encode failed\n"); fclose(fi); out_close(&o, 0); return 3; }
        for (i = 0; i < n; i++) { put32(fo, (uint32_t)smp[i].n); fwrite(smp[i].d, 1, smp[i].n, fo); outb += 4 + (long long)smp[i].n; free(smp[i].d); }
        fflush(fo); frames += n; inb += (long long)n * N * 4;
    }
    fclose(fi); free(raw);
    if (out_close(&o, 1)) return 3;
    printf("encoded %lld frames %dx%d: %lld -> %lld bytes (%.2fx, %.3f bits/pixel), %.1f fps with %d threads\n",
           frames, W, H, inb, outb, outb ? (double)inb / outb : 0, frames ? outb * 8.0 / (frames * (double)N) : 0, frames / (wall_s() - t0), J);
    return 0;
}

static int cmd_decode(const char *in, const char *out, int J, const char *cmp)
{
    FILE *fi, *fo = NULL, *fc = NULL; Out o; uint32_t W, H, *raw, *ref = NULL; size_t N; DcxBuf smp[CHUNK];
    long long frames = 0, bad = 0; int i, n, cut = 0; double t0 = wall_s();
    if (open_dcx(in, &fi, &W, &H)) return 2;
    N = (size_t)W * H;
    if (out) { if (out_open(&o, in, out)) { fclose(fi); return 2; } fo = o.f; }
    if (cmp) { fc = fopen(cmp, "rb"); if (!fc) { fprintf(stderr, "cannot open %s\n", cmp); return 2; } ref = (uint32_t *)malloc(N * 4); }
    raw = (uint32_t *)malloc(N * 4 * CHUNK);
    while ((n = read_samples(fi, smp, &cut)) > 0) {
        if (run_chunk((int)W, (int)H, n, J, raw, smp, 1) < 0) { fprintf(stderr, "corrupt frame near %lld\n", frames); fclose(fi); if (fo) out_close(&o, 0); return 3; }
        for (i = 0; i < n; i++) {
            if (fo) fwrite(raw + i * N, 4, N, fo);
            if (fc && (fread(ref, 4, N, fc) != N || memcmp(ref, raw + i * N, N * 4))) bad++;
            free(smp[i].d);
        }
        frames += n;
        if (cut) break;
    }
    fclose(fi); if (fc) fclose(fc); free(raw); free(ref);
    if (fo && out_close(&o, 1)) return 3;
    if (cmp) printf("verified %lld frames %ux%u: %lld differ%s -> %s\n", frames, W, H, bad, cut ? " (file cut short, partial last frame ignored)" : "", bad ? "FAIL" : "PASS bit-exact");
    else printf("decoded %lld frames %ux%u, %.1f fps with %d threads%s\n", frames, W, H, frames / (wall_s() - t0), J, cut ? " (file cut short, partial last frame ignored)" : "");
    return bad ? 4 : 0;
}

static int cmd_info(const char *in)
{
    FILE *fi; uint32_t W, H, sz; long long frames = 0, bytes = 16;
    if (open_dcx(in, &fi, &W, &H)) return 2;
    while (!get32(fi, &sz)) { if (fseek(fi, sz, SEEK_CUR)) break; frames++; bytes += 4 + sz; }
    fclose(fi);
    printf("%s: dcx v1, %ux%u float32, %lld frames, %lld bytes, %.3f bits/pixel\n", in, W, H, frames, bytes,
           frames ? bytes * 8.0 / (frames * (double)W * H) : 0);
    return 0;
}

int main(int argc, char **argv)
{
    int J = 4, i, a = 0; char *pos[8];
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-j") && i + 1 < argc) { J = atoi(argv[++i]); if (J < 1) J = 1; if (J > MAXJ) J = MAXJ; }
        else if (a < 8) pos[a++] = argv[i];
    }
    (void)now_s;
    if (a == 5 && !strcmp(pos[0], "encode")) return cmd_encode(pos[1], atoi(pos[2]), atoi(pos[3]), pos[4], J);
    if (a == 3 && !strcmp(pos[0], "decode")) return cmd_decode(pos[1], pos[2], J, NULL);
    if (a == 3 && !strcmp(pos[0], "verify")) return cmd_decode(pos[2], NULL, J, pos[1]);
    if (a == 2 && !strcmp(pos[0], "info")) return cmd_info(pos[1]);
    fprintf(stderr, "usage:\n  dcx encode <in.raw> <W> <H> <out.dcx> [-j N]\n  dcx decode <in.dcx> <out.raw> [-j N]\n"
                    "  dcx verify <in.raw> <in.dcx> [-j N]\n  dcx info <in.dcx>\n");
    return 1;
}
