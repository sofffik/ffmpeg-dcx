/* Checks the C port against a reference file: same bytes per frame, and bit-exact decode.
 * usage: test_core frames.raw W H reference.mp4 samples.csv */
#include <stdio.h>
#include "../dcx/dcx_core.h"

int main(int argc, char **argv) {
    if (argc < 6) { fprintf(stderr, "usage: test_core frames.raw W H reference.mp4 samples.csv\n"); return 1; }
    int W = atoi(argv[2]), H = atoi(argv[3]); size_t N = (size_t)W * H;
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    size_t nf = sz / (N * 4); uint32_t *raw = malloc(nf * N * 4); fread(raw, 4, nf * N, f); fclose(f);
    FILE *m = fopen(argv[4], "rb"); fseek(m, 0, SEEK_END); long msz = ftell(m); fseek(m, 0, SEEK_SET);
    uint8_t *mp4 = malloc(msz); fread(mp4, 1, msz, m); fclose(m);
    FILE *c = fopen(argv[5], "r"); char line[256]; fgets(line, sizeof line, c);
    uint32_t *dec = malloc(N * 4); int same_bytes = 0, exact = 0; size_t i = 0; unsigned long long tot = 0;
    while (fgets(line, sizeof line, c) && i < nf) {
        unsigned long long fr, t, off, len; sscanf(line, "%llu,%llu,%llu,%llu", &fr, &t, &off, &len);
        DcxBuf b; if (dcx_encode_frame(raw + i * N, W, H, W, &b)) { printf("encode failed\n"); return 2; }
        int sb = b.n == len && !memcmp(b.d, mp4 + off, len);
        int ex = !dcx_decode_frame(b.d, b.n, W, H, dec, W) && !memcmp(dec, raw + i * N, N * 4);
        same_bytes += sb; exact += ex; tot += b.n;
        printf("frame %zu bytes %zu ref %llu same_bytes %d bitexact %d\n", i, b.n, len, sb, ex);
        free(b.d); i++;
    }
    printf("frames %zu same_bytes %d bitexact %d total_bytes %llu\n", i, same_bytes, exact, tot);
    return (same_bytes == (int)i && exact == (int)i) ? 0 : 3;
}
