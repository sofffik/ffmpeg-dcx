/* decode-speed harness: encode a y4m clip with libdcx (gop 250, 8 slices), then time decoding.
 * Prints: packet hash (bitstream identity), decoded-frame hash, median single-thread decode fps,
 * and per-slice time share (load balance). Built per variant with -I<variant>. */
#include <stdio.h>
#include <windows.h>
#include "lib/dcx.c"
static double now(void){ LARGE_INTEGER f,c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart/f.QuadPart; }
static uint64_t fnv(uint64_t h, const uint8_t *p, size_t n){ while(n--){ h^=*p++; h*=1099511628211ull; } return h; }
int main(int argc, char **argv){
    FILE *f = fopen(argv[1], "rb"); int nf = atoi(argv[2]), fmt = atoi(argv[3]), ns = argc > 4 ? atoi(argv[4]) : 8;
    char hdr[512]; int w = 0, h = 0, i, k, rep; if (!f || !fgets(hdr, sizeof hdr, f)) return 1;
    { char *p = strstr(hdr, " W"); w = atoi(p + 2); p = strstr(hdr, " H"); h = atoi(p + 2); }
    int bps = fmt >= 5 ? 2 : 1; size_t ys = (size_t)w*h*bps, cs = (size_t)((w+1)/2)*((h+1)/2)*bps, fs = ys + 2*cs;
    uint8_t *raw = malloc(fs * nf), **pk = malloc(nf*sizeof*pk); size_t *pn = malloc(nf*sizeof*pn);
    for (i = 0; i < nf; i++){ char l[64]; fgets(l, sizeof l, f); if (fread(raw + fs*i, 1, fs, f) != fs) return 2; }
    DcxvEncoder *e = dcxv_encoder_create(w, h, fmt, 250, ns, 0); uint64_t ph = 1469598103934665603ull; size_t tot = 0;
    for (i = 0; i < nf; i++){ const void *pl[3] = { raw+fs*i, raw+fs*i+ys, raw+fs*i+ys+cs }; ptrdiff_t st[3] = { w*bps, (w+1)/2*bps, (w+1)/2*bps }; int key;
        uint8_t *o; dcxv_encode(e, pl, st, &o, &pn[i], &key); pk[i] = malloc(pn[i]); memcpy(pk[i], o, pn[i]); dcx_free(o); ph = fnv(ph, pk[i], pn[i]); tot += pn[i]; }
    dcxv_encoder_free(e);
    uint8_t *out = malloc(fs); double best[5], slt[MAXS] = {0}; uint64_t dh = 0;
    for (rep = 0; rep < 5; rep++){
        DcxvDecoder *d = dcxv_decoder_create(w, h); uint64_t hh = 1469598103934665603ull; double t0 = now();
        for (i = 0; i < nf; i++){ void *pl[3] = { out, out+ys, out+ys+cs }; ptrdiff_t st[3] = { w*bps, (w+1)/2*bps, (w+1)/2*bps }; int ff;
            /* per-slice timing: replicate the decode loop slice by slice (same code path as dcxv_decode) */
            if (rep == 0) {
                const uint8_t *b = pk[i]; size_t pos = 4; int s2, p2, key = b[0] & 1; Layout *L = &d->L;
                if (!d->ready) { dcxv_decode(d, pk[i], pn[i], pl, st, &ff); hh = fnv(hh, out, fs); continue; }
                for (s2 = 0; s2 < b[3]; s2++){ uint32_t len = b[pos]|(b[pos+1]<<8)|(b[pos+2]<<16)|((uint32_t)b[pos+3]<<24); DcxCoder c; double a = now();
                    pos += 4; dcx_dec_init(&c, b+pos, len);
                    for (p2 = 0; p2 < L->planes; p2++){ if (key) dcxv_model_reset(&d->s[s2].m[p2]); code_slice_plane(&c, d->s, L, s2, p2, d->cur[p2], key ? NULL : d->prev[p2], 0); }
                    slt[s2] += now() - a; pos += len; }
                for (p2 = 0; p2 < L->planes; p2++){ int y; for (y = 0; y < L->ph[p2]; y++) memcpy((uint8_t*)pl[p2] + y*st[p2], (uint8_t*)d->cur[p2] + (size_t)y*L->pw[p2]*bps, (size_t)L->pw[p2]*bps);
                    { void *t = d->prev[p2]; d->prev[p2] = d->cur[p2]; d->cur[p2] = t; } }
            } else dcxv_decode(d, pk[i], pn[i], pl, st, &ff);
            hh = fnv(hh, out, fs); }
        best[rep] = now() - t0; dcxv_decoder_free(d); if (rep == 0) dh = hh; else if (hh != dh) { printf("DECODE MISMATCH between runs\n"); return 3; }
    }
    uint64_t rh = 1469598103934665603ull; for (i = 0; i < nf; i++) rh = fnv(rh, raw + fs*i, fs);
    for (i = 1; i < 5; i++) for (k = i; k > 1 && best[k] < best[k-1]; k--){ double t = best[k]; best[k] = best[k-1]; best[k-1] = t; }
    double mx = 0, sm = 0; for (i = 0; i < ns; i++){ sm += slt[i]; if (slt[i] > mx) mx = slt[i]; }
    printf("pkt %016llx | exact %s | %zu bytes | decode 1 thread %.2f fps (median of 4) | slowest slice %.2fx the mean -> %d-slice ceiling %.1fx\n",
           (unsigned long long)ph, dh == rh ? "yes" : "NO", tot, nf / best[2], mx / (sm / ns), ns, sm / mx);
    return 0;
}
