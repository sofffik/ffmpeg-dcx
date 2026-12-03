/* Stand-alone check of the dcxa version-3 core (dcx/dcxaudio3_core.h), without FFmpeg.
   usage: dxa3_check in.i32 T C [K B L3 L2 ridge packet reps repeat avx2]
     in.i32  T x C interleaved little-endian int32 samples (channel 1 is coded with links to channel 0, and so on)
     repeat  0 off, 1 repeat stage with the search of dcxaudio3_repeat.h
     avx2    x86-64 builds without AVX hold a second copy of the predictor for AVX2: 1 runs it, 0 (default) does not
   Encodes in packets as the FFmpeg encoder does, decodes from the bytes, compares every sample. Prints the size in
   bytes (streams + the packet overhead of the FFmpeg layout), an FNV-1a hash of all stream bytes (to compare builds
   and machines), and best-of-reps times. With DXA3_DIAG=1 in the environment it also lists residuals above 2^22. Also runs the version-2 core on the same data for the size reference.
   build: cc -O3 -ffp-contract=off -I../../dcx dxa3_check.c -lm
   Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (see LICENSE.md). */
#include <stdio.h>
#include <time.h>
#include "dcxaudio3_core.h"
#include "dcxaudio3_repeat.h"

static double now(void)
{
#if defined(_WIN32)
    return (double)clock() / CLOCKS_PER_SEC;
#else
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + 1e-9 * ts.tv_nsec;
#endif
}

int main(int argc, char **argv)
{
    int T, C, PK, NP, REPS, REP, c, i, t, rep, ok = 1, used = 0, nblk = 0;
    Dxa3Par p; DxaPar p2;
    size_t N, tot3 = 0, tot2 = 0;
    int32_t *X, **x, **y, **e, **e2, *par; int *rflag;
    DxaBuf *rb, *bb; Dxa3Chan *ch; Dxa3RC *rc;
    double benc = 1e30, bdec = 1e30, t0;
    unsigned long long hsh = 1469598103934665603ULL;
    FILE *f;
    if (argc < 4) { fprintf(stderr, "usage: dxa3_check in.i32 T C [K B L3 L2 ridge packet reps repeat]\n"); return 2; }
    if (!dxa_fp_unfused()) { printf("this build fuses multiply-add: results would not match other machines\n"); return 4; }
    T = atoi(argv[2]); C = atoi(argv[3]);
    memset(&p, 0, sizeof(p));
    p.K = argc > 4 ? atoi(argv[4]) : 12; p.B = argc > 5 ? atoi(argv[5]) : 64; p.L3 = argc > 6 ? atoi(argv[6]) : 32;
    p.L2 = argc > 7 ? atoi(argv[7]) : 0; p.ridge = argc > 8 ? atoi(argv[8]) : 100;
    PK = argc > 9 ? atoi(argv[9]) : 131072; REPS = argc > 10 ? atoi(argv[10]) : 1; REP = argc > 11 ? atoi(argv[11]) : 0;
    p.lam = 0.997; p.mu2 = 0.004; p.mu3 = 0.008; p.flags = 0;
    p.isa = DXA3_HAVE_AVX2_COPY && argc > 12 && atoi(argv[12]);
    p2.K = p.K; p2.B = p.B; p2.L2 = p.L2; p2.L3 = p.L3; p2.lam = p.lam; p2.mu2 = p.mu2; p2.mu3 = p.mu3;
    NP = (T + PK - 1) / PK; N = (size_t)T * C;
    X = malloc(N * 4); x = malloc(C * sizeof(*x)); y = malloc(C * sizeof(*y)); e = malloc(C * sizeof(*e)); e2 = malloc(C * sizeof(*e2));
    rb = calloc((size_t)NP * C, sizeof(*rb)); bb = calloc((size_t)NP * C, sizeof(*bb));
    rflag = calloc((size_t)NP * C, sizeof(*rflag));
    ch = malloc(sizeof(*ch)); rc = calloc(1, sizeof(*rc)); par = calloc((size_t)(PK / DXA3_RB + 1) * 4, sizeof(*par));
    f = fopen(argv[1], "rb");
    if (!f || fread(X, 4, N, f) != N) { fprintf(stderr, "read failed\n"); return 1; }
    fclose(f);
    for (c = 0; c < C; c++) {
        x[c] = malloc((size_t)T * 4); y[c] = malloc((size_t)T * 4); e[c] = malloc((size_t)T * 4); e2[c] = malloc((size_t)T * 4);
        for (t = 0; t < T; t++) x[c][t] = X[(size_t)t * C + c];
    }
    {   /* version-2 size on the same data */
        DxaChan *c2 = malloc(sizeof(*c2)); DxaBuf r2 = { 0 }, b2 = { 0 };
        for (i = 0; i < NP; i++) {
            int o = i * PK, n = T - o < PK ? T - o : PK;
            for (c = 0; c < C; c++) {
                DxaRC q; r2.n = b2.n = 0;
                dxa_enc_init(&q, &r2, &b2); dxa_chan_init(c2, &p2, c);
                dxa_code_block(c2, &p2, &q, x[c] + o, e[c] + o, n, c ? x[c - 1] + o : NULL, c ? e[c - 1] + o : NULL, 0, 0, 1);
                dxa_chan_free(c2); dxa_enc_flush(&q);
                tot2 += r2.n + b2.n + 8;
            }
            tot2 += 1 + DXA_HDR + 4;
        }
        free(c2); free(r2.d); free(b2.d);
    }
    for (rep = 0; rep < REPS; rep++) {
        tot3 = 0; used = nblk = 0; t0 = now();
        for (i = 0; i < NP; i++) {
            int o = i * PK, n = T - o < PK ? T - o : PK, k8;
            for (c = 0; c < C; c++) {
                DxaBuf *r = &rb[i * C + c], *b = &bb[i * C + c]; int rep_on = 0;
                const int32_t *xn = c ? x[c - 1] + o : NULL, *en = c ? e[c - 1] + o : NULL;
                r->n = b->n = 0;
                dxa3_enc_init(rc, r, b); dxa3_chan_init(ch, &p, c);
                if (REP) {
                    if (dxa3_code_block(ch, &p, rc, x[c] + o, e[c] + o, n, xn, en, 0, 0, 3) == 0) {
                        int u = dxa3_repeat_search(x[c] + o, e[c] + o, n, par);
                        if (u > 0) { rep_on = 1; used += u; dxa3_code_residuals(ch, rc, e[c] + o, en, n, par); }
                    }
                    nblk += (n + DXA3_RB - 1) / DXA3_RB;
                    if (!rep_on) { dxa3_chan_free(ch); dxa3_chan_init(ch, &p, c); }
                }
                if (!rep_on) dxa3_code_block(ch, &p, rc, x[c] + o, e[c] + o, n, xn, en, 0, 0, 1);
                dxa3_chan_free(ch); dxa3_enc_finish(rc);
                if (getenv("DXA3_DIAG") && rep == 0) {                  /* where does a residual get large? */
                    int tt, z, shown = 0, big = 0; int64_t worst = 0;
                    for (tt = 0; tt < n; tt++) {
                        const int64_t ev = e[c][o + tt], av = ev < 0 ? -ev : ev;
                        if (av <= (1 << 22)) continue;
                        big++; if (av > worst) worst = av;
                        if (shown++ >= 2) continue;
                        for (z = 0; tt - 1 - z >= 0 && x[c][o + tt - 1 - z] == 0; z++);
                        printf("DIAG packet %d channel %d sample %d: residual %lld, %d zero samples just before, samples %d %d %d %d | other channel %d %d\n",
                               i, c, tt, (long long)ev, z, x[c][o + tt], tt + 1 < n ? x[c][o + tt + 1] : 0, tt + 2 < n ? x[c][o + tt + 2] : 0,
                               tt + 3 < n ? x[c][o + tt + 3] : 0, C > 1 ? x[1 - c][o + tt] : 0, C > 1 && tt ? x[1 - c][o + tt - 1] : 0);
                    }
                    if (big) printf("DIAG packet %d channel %d: %d residuals above 2^22, largest %lld\n", i, c, big, (long long)worst);
                }
                for (k8 = 0; k8 < 8; k8++) { dxa_put(r, 0); dxa_put(b, 0); } r->n -= 8; b->n -= 8;   /* 8 readable bytes after the end */
                rflag[i * C + c] = rep_on;
                if (rc->err || r->err || b->err) ok = 0;
                tot3 += r->n + b->n + 8;
            }
            tot3 += 1 + DXA3_HDR + 4;
        }
        t0 = now() - t0; if (t0 < benc) benc = t0;
        for (c = 0; c < C; c++) memset(y[c], 0, (size_t)T * 4);
        t0 = now();
        for (i = 0; i < NP; i++) {
            int o = i * PK, n = T - o < PK ? T - o : PK, bad;
            for (c = 0; c < C; c++) {
                DxaBuf *r = &rb[i * C + c], *b = &bb[i * C + c]; Dxa3Par pd = p;
                pd.flags = rflag[i * C + c] ? DXA3_FLAG_REPEAT : 0;
                dxa3_dec_init(rc, r->d, r->n, b->d, b->n); dxa3_chan_init(ch, &pd, c);
                bad = dxa3_code_block(ch, &pd, rc, y[c] + o, e2[c] + o, n, c ? y[c - 1] + o : NULL, c ? e2[c - 1] + o : NULL, 0, 0, 0);
                if (bad || rc->err) ok = 0;
                dxa3_chan_free(ch);
            }
        }
        t0 = now() - t0; if (t0 < bdec) bdec = t0;
        for (c = 0; c < C; c++) if (memcmp(x[c], y[c], (size_t)T * 4)) ok = 0;
    }
    for (i = 0; i < NP * C; i++) {
        size_t q;
        for (q = 0; q < rb[i].n; q++) hsh = (hsh ^ rb[i].d[q]) * 1099511628211ULL;
        for (q = 0; q < bb[i].n; q++) hsh = (hsh ^ bb[i].d[q]) * 1099511628211ULL;
    }
    printf("K=%d B=%d L3=%d L2=%d ridge=%d packet=%d repeat=%d avx2-copy=%d | v2 %zu bytes, v3 %zu bytes (%+.3f%%), %.4f bits/sample | repeat blocks %d/%d | "
           "enc %.3f s dec %.3f s | hash %016llx | %s\n",
           p.K, p.B, p.L3, p.L2, p.ridge, PK, REP, p.isa, tot2, tot3, 100.0 * ((double)tot3 / tot2 - 1), 8.0 * tot3 / N, used, nblk,
           benc, bdec, hsh, ok ? "BIT-EXACT" : "MISMATCH");
    return ok ? 0 : 3;
}
