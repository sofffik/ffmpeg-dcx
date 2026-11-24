/* libdcx decoder threads: encode a y4m clip (gop 250, S slices), then decode it with 1 thread and with T threads,
 * alternating runs (the laptop is shared, so single runs move). Every decoded frame is compared with the source.
 * usage: libdec_threads clip.y4m frames format slices threads runs      (format 1 = yuv420p, 5 = yuv420p10)
 * build: python -m ziglang cc -O2 -ffp-contract=off -I../.. libdec_threads.c ../../lib/dcx.c -o libdec_threads.exe */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "lib/dcx.h"

static double now(void) { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }
static double cpu(void) { FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    return ((double)(((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime) + (double)(((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime)) * 1e-7; }

int main(int argc, char **argv)
{
    FILE *f;
    char hdr[512];
    int nf, fmt, ns, nt, runs, w, h, i, r, bps;
    size_t ys, cs, fs, tot = 0;
    uint8_t *raw, **pk, *out;
    size_t *pn;
    double best[2] = { 1e9, 1e9 }, bcpu[2] = { 0, 0 };
    if (argc < 7) { fprintf(stderr, "usage: clip.y4m frames format slices threads runs\n"); return 1; }
    nf = atoi(argv[2]); fmt = atoi(argv[3]); ns = atoi(argv[4]); nt = atoi(argv[5]); runs = atoi(argv[6]);
    if (!(f = fopen(argv[1], "rb")) || !fgets(hdr, sizeof hdr, f)) return 1;
    w = atoi(strstr(hdr, " W") + 2); h = atoi(strstr(hdr, " H") + 2);
    bps = fmt >= 5 ? 2 : 1;
    ys = (size_t)w * h * bps; cs = (size_t)((w + 1) / 2) * ((h + 1) / 2) * bps; fs = ys + 2 * cs;
    raw = malloc(fs * nf); pk = malloc(nf * sizeof *pk); pn = malloc(nf * sizeof *pn); out = malloc(fs);
    if (!raw || !pk || !pn || !out) return 2;
    for (i = 0; i < nf; i++) { char l[64]; if (!fgets(l, sizeof l, f) || fread(raw + fs * i, 1, fs, f) != fs) { nf = i; break; } }
    {
        DcxvEncoder *e = dcxv_encoder_create(w, h, fmt, 250, ns, 0);
        for (i = 0; i < nf; i++) {
            const void *pl[3] = { raw + fs * i, raw + fs * i + ys, raw + fs * i + ys + cs };
            ptrdiff_t st[3] = { w * bps, (w + 1) / 2 * bps, (w + 1) / 2 * bps };
            int key; uint8_t *o;
            if (dcxv_encode(e, pl, st, &o, &pn[i], &key)) return 3;
            pk[i] = malloc(pn[i]); memcpy(pk[i], o, pn[i]); dcx_free(o); tot += pn[i];
        }
        dcxv_encoder_free(e);
    }
    for (r = 0; r < 2 * runs; r++) {
        int which = (r % 4 == 0 || r % 4 == 3) ? 0 : 1;          /* 1T, T, T, 1T, ... */
        DcxvDecoder *d = dcxv_decoder_create(w, h);
        double t0, c0, t, c;
        int bad = 0;
        dcxv_decoder_set_threads(d, which ? nt : 1);
        t0 = now(); c0 = cpu();
        for (i = 0; i < nf; i++) {
            void *pl[3] = { out, out + ys, out + ys + cs };
            ptrdiff_t st[3] = { w * bps, (w + 1) / 2 * bps, (w + 1) / 2 * bps };
            int ff;
            if (dcxv_decode(d, pk[i], pn[i], pl, st, &ff)) { printf("decode error frame %d\n", i); return 4; }
            if (memcmp(out, raw + fs * i, fs)) bad++;
        }
        t = now() - t0; c = cpu() - c0;
        dcxv_decoder_free(d);
        if (bad) { printf("NOT EXACT: %d frames differ (threads %d)\n", bad, which ? nt : 1); return 5; }
        if (t < best[which]) { best[which] = t; bcpu[which] = c; }
    }
    printf("%dx%d fmt %d, %d frames, %d slices, %.2f bits/sample | exact on every frame | 1 thread %.1f fps | threads=%d %.1f fps "
           "(%.2fx, CPU %.1f s vs %.1f s)\n", w, h, fmt, nf, ns, 8.0 * tot / ((double)nf * fs / bps), nf / best[0], nt,
           nf / best[1], best[0] / best[1], bcpu[1], bcpu[0]);
    return 0;
}
