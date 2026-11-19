/* dcxv encoder harness: same slice split and frame logic as libavcodec/dcxvenc.c, single thread, timed stages.
 * Writes every slice's coded bytes to <out> so two builds can be compared byte for byte.
 * build: zig cc -O3 -I<folder with dcxv_core.h> encbench.c -o encbench
 * usage: encbench in.y4m out.bin [frames] [slices] [gop] [me]   (yuv420p only) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "dcxv_core.h"

static double now(void) { return (double)clock() / CLOCKS_PER_SEC; }   /* single thread: CPU time = wall time */

int main(int argc, char **argv)
{
    FILE *f, *o;
    char hdr[256];
    int W = 0, H = 0, nf, ns, gop, me, i, p, fr;
    int pw[3], ph[3], y0s[16][3], y1s[16][3];
    uint8_t *cur[3], *prev[3], *modes[16][3];
    int8_t *mvx[16][3], *mvy[16][3];
    DcxvModel m[16][3];
    double t_dec = 0, t_code = 0, t0;
    long long total = 0, frbytes = 0;
    long cnt[2][3] = { { 0, 0, 0 }, { 0, 0, 0 } };
    if (argc < 3) { fprintf(stderr, "usage: encbench in.y4m out.bin [frames] [slices] [gop] [me]\n"); return 2; }
    nf = argc > 3 ? atoi(argv[3]) : 1 << 30;
    ns = argc > 4 ? atoi(argv[4]) : 8;
    gop = argc > 5 ? atoi(argv[5]) : 250;
    me = argc > 6 ? atoi(argv[6]) : 0;
    f = fopen(argv[1], "rb"); o = fopen(argv[2], "wb");
    if (!f || !o || !fgets(hdr, sizeof(hdr), f)) return 1;
    { char *s = strstr(hdr, " W"); if (s) W = atoi(s + 2); s = strstr(hdr, " H"); if (s) H = atoi(s + 2); }
    if (W <= 0 || H <= 0) return 1;
    if (ns > H / (2 * DCXV_BS)) ns = H / (2 * DCXV_BS);
    if (ns < 1) ns = 1;
    for (p = 0; p < 3; p++) {
        pw[p] = p ? (W + 1) >> 1 : W; ph[p] = p ? (H + 1) >> 1 : H;
        cur[p] = malloc((size_t)pw[p] * ph[p]); prev[p] = malloc((size_t)pw[p] * ph[p]);
    }
    for (i = 0; i < ns; i++) {
        int y0 = (H * i / ns) & ~1, y1 = i == ns - 1 ? H : (H * (i + 1) / ns) & ~1;
        for (p = 0; p < 3; p++) {
            size_t nb;
            int sh = p ? 1 : 0;
            y0s[i][p] = y0 >> sh; y1s[i][p] = i == ns - 1 ? ph[p] : y1 >> sh;
            dcxv_model_alloc(&m[i][p]);
            nb = (size_t)((pw[p] + DCXV_BS - 1) / DCXV_BS) * ((y1s[i][p] - y0s[i][p] + DCXV_BS - 1) / DCXV_BS + 1);
            modes[i][p] = calloc(nb, 1); mvx[i][p] = calloc(nb, 1); mvy[i][p] = calloc(nb, 1);
        }
    }
    for (fr = 0; fr < nf; fr++) {
        char line[64];
        int key = fr % gop == 0;
        if (!fgets(line, sizeof(line), f)) break;
        for (p = 0; p < 3; p++)
            if (fread(cur[p], 1, (size_t)pw[p] * ph[p], f) != (size_t)pw[p] * ph[p]) { fr = nf; break; }
        if (fr >= nf) break;
        for (i = 0; i < ns; i++) {
            DcxBuf out; DcxCoder c;
            memset(&out, 0, sizeof(out));
            dcx_enc_init(&c, &out);
            for (p = 0; p < 3; p++) {
                if (key) {
                    dcxv_model_reset(&m[i][p]);
                    t0 = now();
                    dcxv2_code_plane(&c, &m[i][p], cur[p], pw[p], pw[p], y0s[i][p], y1s[i][p], NULL, modes[i][p], 1);
                    t_code += now() - t0;
                } else {
                    DcxvRef r;
                    r.Q = prev[p]; r.qs = pw[p]; r.w = pw[p]; r.h = ph[p];
                    r.mvx = mvx[i][p]; r.mvy = mvy[i][p]; r.bw = (pw[p] + DCXV_BS - 1) / DCXV_BS; r.y0 = y0s[i][p];
                    t0 = now();
                    dcxv2_decide(cur[p], pw[p], pw[p], y1s[i][p], &r, modes[i][p], me);
                    { int nb_ = r.bw * ((y1s[i][p] - y0s[i][p] + DCXV_BS - 1) / DCXV_BS), q_;
                      for (q_ = 0; q_ < nb_; q_++) cnt[p ? 1 : 0][modes[i][p][q_]]++; }
                    t_dec += now() - t0; t0 = now();
                    dcxv2_code_plane(&c, &m[i][p], cur[p], pw[p], pw[p], y0s[i][p], y1s[i][p], &r, modes[i][p], 1);
                    t_code += now() - t0;
                }
            }
            dcx_enc_flush(&c);
            fwrite(out.d, 1, out.n, o); total += (long long)out.n; frbytes += (long long)out.n;
            free(out.d);
        }
        printf("FR %d %lld%c", fr, frbytes, 10); frbytes = 0;
        for (p = 0; p < 3; p++) memcpy(prev[p], cur[p], (size_t)pw[p] * ph[p]);
    }
    fclose(o);
    for (p = 0; p < 2; p++) { double t_ = (double)(cnt[p][0] + cnt[p][1] + cnt[p][2]); if (t_ < 1) t_ = 1;
        printf("MODES %s spatial %.1f copy %.1f copychange %.1f%c", p ? "colour" : "luma", 100 * cnt[p][0] / t_, 100 * cnt[p][1] / t_, 100 * cnt[p][2] / t_, 10); }
    printf("%d frames %dx%d, %d slices: %lld bytes | motion search+mode decision %.2fs, coding %.2fs, total %.2fs (single thread)\n",
           fr, W, H, ns, total, t_dec, t_code, t_dec + t_code);
    return 0;
}
