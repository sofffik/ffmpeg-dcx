/* dcxv harness for 8-bit and 10-bit 4:2:0 y4m: encodes like libavcodec/dcxvenc.c (same slice split and frame
 * logic, single thread), then DECODES every slice again and compares with the input, so each run is also a
 * round-trip test.
 * build: zig cc -O3 -ffp-contract=off -DBITS=10 -I<folder with dcxv_core.h> bench10.c -o bench10
 * usage: bench10 in.y4m [frames] [slices] [gop] [me] [intra]   intra=1: never use the previous frame, but keep the
 * learned statistics until the next keyframe (as FFV1 does). prints: frames, bytes, mismatching frames, seconds */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "dcxv_core.h"

#ifndef BITS
#define BITS 10
#endif
#if BITS == 10
typedef uint16_t pix;
#define REF    DcxvRef_10
#define DECIDE dcxv2_decide_10
#define CODE   dcxv2_code_plane_10
#else
typedef uint8_t pix;
#define REF    DcxvRef
#define DECIDE dcxv2_decide
#define CODE   dcxv2_code_plane
#endif
#define MAXS 16

int main(int argc, char **argv)
{
    FILE *f;
    char hdr[256];
    int W = 0, H = 0, nf, ns, gop, me, intra, i, p, fr, bad = 0;
    int pw[3], ph[3], y0s[MAXS][3], y1s[MAXS][3];
    pix *cur[3], *prev[3], *dec[3], *pdec[3];
    uint8_t *modes[MAXS][3], *dmodes[MAXS][3];
    int8_t *mvx[MAXS][3], *mvy[MAXS][3], *dmvx[MAXS][3], *dmvy[MAXS][3];
    static DcxvModel m[MAXS][3], dm[MAXS][3];
    long long total = 0;
    double t0 = (double)clock() / CLOCKS_PER_SEC;
    if (argc < 2) { fprintf(stderr, "usage: bench10 in.y4m [frames] [slices] [gop] [me]\n"); return 2; }
    nf = argc > 2 ? atoi(argv[2]) : 1 << 30;
    ns = argc > 3 ? atoi(argv[3]) : 8;
    gop = argc > 4 ? atoi(argv[4]) : 250;
    me = argc > 5 ? atoi(argv[5]) : 0;
    intra = argc > 6 ? atoi(argv[6]) : 0;
    f = fopen(argv[1], "rb");
    if (!f || !fgets(hdr, sizeof(hdr), f)) return 1;
    { char *s = strstr(hdr, " W"); if (s) W = atoi(s + 2); s = strstr(hdr, " H"); if (s) H = atoi(s + 2); }
    if (W <= 0 || H <= 0) return 1;
    if ((BITS == 10) != (strstr(hdr, "p10") != NULL)) { fprintf(stderr, "sample size of the file does not match this build\n"); return 1; }
    if (ns > H / (2 * DCXV_BS)) ns = H / (2 * DCXV_BS);
    if (ns < 1) ns = 1;
    if (ns > MAXS) ns = MAXS;
    for (p = 0; p < 3; p++) {
        size_t n;
        pw[p] = p ? (W + 1) >> 1 : W; ph[p] = p ? (H + 1) >> 1 : H;
        n = (size_t)pw[p] * ph[p] * sizeof(pix);
        cur[p] = malloc(n); prev[p] = malloc(n); dec[p] = malloc(n); pdec[p] = malloc(n);
    }
    for (i = 0; i < ns; i++) {
        int y0 = (H * i / ns) & ~1, y1 = i == ns - 1 ? H : (H * (i + 1) / ns) & ~1;
        for (p = 0; p < 3; p++) {
            size_t nb;
            int sh = p ? 1 : 0;
            y0s[i][p] = y0 >> sh; y1s[i][p] = i == ns - 1 ? ph[p] : y1 >> sh;
            dcxv_model_alloc(&m[i][p]); dcxv_model_alloc(&dm[i][p]);
            nb = (size_t)((pw[p] + DCXV_BS - 1) / DCXV_BS) * ((y1s[i][p] - y0s[i][p] + DCXV_BS - 1) / DCXV_BS + 1);
            modes[i][p] = calloc(nb, 1); mvx[i][p] = calloc(nb, 1); mvy[i][p] = calloc(nb, 1);
            dmodes[i][p] = calloc(nb, 1); dmvx[i][p] = calloc(nb, 1); dmvy[i][p] = calloc(nb, 1);
        }
    }
    for (fr = 0; fr < nf; fr++) {
        char line[64];
        int key = fr % gop == 0, frame_bad = 0;
        if (!fgets(line, sizeof(line), f)) break;
        for (p = 0; p < 3; p++)
            if (fread(cur[p], sizeof(pix), (size_t)pw[p] * ph[p], f) != (size_t)pw[p] * ph[p]) { fr = nf; break; }
        if (fr >= nf) break;
        for (i = 0; i < ns; i++) {
            DcxBuf out; DcxCoder c, d;
            memset(&out, 0, sizeof(out));
            dcx_enc_init(&c, &out);
            for (p = 0; p < 3; p++) {
                if (key || intra) {
                    if (key) dcxv_model_reset(&m[i][p]);
                    CODE(&c, &m[i][p], cur[p], pw[p], pw[p], y0s[i][p], y1s[i][p], NULL, modes[i][p], 1);
                } else {
                    REF r;
                    r.Q = prev[p]; r.qs = pw[p]; r.w = pw[p]; r.h = ph[p];
                    r.mvx = mvx[i][p]; r.mvy = mvy[i][p]; r.bw = (pw[p] + DCXV_BS - 1) / DCXV_BS; r.y0 = y0s[i][p];
                    DECIDE(cur[p], pw[p], pw[p], y1s[i][p], &r, modes[i][p], me);
                    CODE(&c, &m[i][p], cur[p], pw[p], pw[p], y0s[i][p], y1s[i][p], &r, modes[i][p], 1);
                }
            }
            dcx_enc_flush(&c);
            total += (long long)out.n;
            dcx_dec_init(&d, out.d, out.n);              /* decode the slice again from its own bytes */
            for (p = 0; p < 3; p++) {
                if (key || intra) {
                    if (key) dcxv_model_reset(&dm[i][p]);
                    CODE(&d, &dm[i][p], dec[p], pw[p], pw[p], y0s[i][p], y1s[i][p], NULL, dmodes[i][p], 0);
                } else {
                    REF r;
                    r.Q = pdec[p]; r.qs = pw[p]; r.w = pw[p]; r.h = ph[p];
                    r.mvx = dmvx[i][p]; r.mvy = dmvy[i][p]; r.bw = (pw[p] + DCXV_BS - 1) / DCXV_BS; r.y0 = y0s[i][p];
                    CODE(&d, &dm[i][p], dec[p], pw[p], pw[p], y0s[i][p], y1s[i][p], &r, dmodes[i][p], 0);
                }
            }
            free(out.d);
        }
        for (p = 0; p < 3; p++) {
            pix *t;
            if (memcmp(dec[p], cur[p], (size_t)pw[p] * ph[p] * sizeof(pix))) frame_bad = 1;
            memcpy(prev[p], cur[p], (size_t)pw[p] * ph[p] * sizeof(pix));
            t = pdec[p]; pdec[p] = dec[p]; dec[p] = t;
        }
        bad += frame_bad;
    }
    fclose(f);
    printf("%d frames %dx%d %d-bit, %d slices: %lld bytes, %d frames NOT bit-exact, %.2fs\n",
           fr, W, H, BITS, ns, total, bad, (double)clock() / CLOCKS_PER_SEC - t0);
    return bad ? 1 : 0;
}
