/*
 * lenlab: why does dcxv version 3 grow against version 2 as the distance from the keyframe grows?
 * Streams a y4m clip frame by frame through one encoder variant and prints, per frame, the packet bytes and (version 3)
 * their parts: maps, tables, side info, rANS words, raw bits. Every packet is decoded by libdcx and compared with the
 * source frame. With "oracle", also prints ideal code lengths of the version-3 samples of each frame under other maps:
 *   A  the map actually used, per-frame quantised tables (should match the words + raw bits)
 *   B  a map learned on this frame alone (best a fresh map can do; map bytes not counted)
 *   C  a map learned on every frame since the keyframe, this one included (= a new map on every frame, no forgetting)
 *   D  every one of the ~18,000 version-2 contexts with its own per-frame table, unquantised (lower bound for static tables)
 * usage: lenlab clip.y4m frames gop variant [oracle|learn]
 *   variant: v2 | v3 | v3:P:D  (P = new map every P frames, D = statistics shifted right by D after each new map)
 * output lines: F frame bytes map tables side words raw ok | O frame A B C D mapB_bytes (bits) | T total_bytes frames bad
 * Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
 */
#include "../../../lib/dcx.c"
#include <stdio.h>
#include <math.h>
#include <time.h>
static double wclock(void) { struct timespec t; timespec_get(&t, TIME_UTC); return t.tv_sec + t.tv_nsec * 1e-9; }

static int read_hdr(FILE *f, int *w, int *h, int *fmt, size_t *fsz)
{
    char hdr[1024], *s;
    int ten, kind;
    if (!fgets(hdr, sizeof hdr, f)) return -1;
    *w = atoi(strstr(hdr, " W") + 2); *h = atoi(strstr(hdr, " H") + 2);
    s = strstr(hdr, " C");
    ten = s && strstr(s, "p10") != NULL;
    kind = !s || !strncmp(s, " C420", 5) ? 0 : !strncmp(s, " C422", 5) ? 1 : !strncmp(s, " C444", 5) ? 2 : -1;
    if (kind != 0) return -1;                                       /* 4:2:0 only here */
    *fmt = 1 + (ten ? 4 : 0);
    *fsz = ((size_t)*w * *h + 2 * (size_t)((*w + 1) / 2) * ((*h + 1) / 2)) * (ten ? 2 : 1);
    return 0;
}

static uint64_t cost_tables(const uint32_t *h)                     /* 16 clusters x 32 symbols, per-frame tables */
{
    uint64_t b = 0, lq4096 = dcxv3_lq(4096);
    int c, s;
    for (c = 0; c < DCXV3_NCL; c++) {
        uint16_t fq[DCXV3_NS];
        dcxv3_quantise(h + c * DCXV3_NS, DCXV3_NS, fq);
        for (s = 0; s < DCXV3_NS; s++) if (h[c * DCXV3_NS + s]) b += (uint64_t)h[c * DCXV3_NS + s] * (lq4096 - dcxv3_lq(fq[s]));
    }
    return b;
}
/* k-means as dcxv3_learn_map, but started from the clusters of an existing map and run for `iters` rounds */
static void learn_from(uint8_t *map, const uint32_t *cc, int iters)
{
    static uint64_t cent[DCXV3_NCL * DCXV3_NS];
    static uint32_t lg[DCXV3_NCL * DCXV3_NS];
    int it, c, m, k;
    for (it = 0; it < iters; it++) {
        memset(cent, 0, sizeof cent);
        for (c = 0; c < DCXV_NCTX; c++) for (k = 0; k < DCXV3_NS; k++) cent[map[c] * DCXV3_NS + k] += cc[(size_t)c * DCXV3_NS + k];
        for (m = 0; m < DCXV3_NCL; m++) {
            uint64_t s = 0;
            for (k = 0; k < DCXV3_NS; k++) s += 20 * cent[m * DCXV3_NS + k] + 1;
            for (k = 0; k < DCXV3_NS; k++) lg[m * DCXV3_NS + k] = dcxv3_lq(s) - dcxv3_lq(20 * cent[m * DCXV3_NS + k] + 1);
        }
        for (c = 0; c < DCXV_NCTX; c++) {
            const uint32_t *h = cc + (size_t)c * DCXV3_NS;
            uint64_t bc = ~(uint64_t)0, n = 0;
            int best = map[c];
            for (k = 0; k < DCXV3_NS; k++) n += h[k];
            if (!n) continue;
            for (m = 0; m < DCXV3_NCL; m++) {
                uint64_t b = 0;
                for (k = 0; k < DCXV3_NS; k++) b += (uint64_t)h[k] * lg[m * DCXV3_NS + k];
                if (b < bc) { bc = b; best = m; }
            }
            map[c] = (uint8_t)best;
        }
    }
}
/* k-means with k clusters (k <= 64), same distance and start as dcxv3_learn_map */
static void learn_k(uint8_t *map, const uint32_t *cc, int k)
{
    static uint64_t cent[64 * DCXV3_NS];
    static uint32_t lg[64 * DCXV3_NS];
    static Dcxv3Ord o[DCXV_NCTX];
    int nused = 0, N, it, c, m, s;
    memset(map, 0, DCXV_NCTX);
    for (c = 0; c < DCXV_NCTX; c++) {
        uint32_t n = 0;
        for (s = 0; s < DCXV3_NS; s++) n += cc[(size_t)c * DCXV3_NS + s];
        if (n) { o[nused].n = n; o[nused].c = c; nused++; }
    }
    qsort(o, (size_t)nused, sizeof(*o), dcxv3_ord_cmp);
    N = nused < k ? nused : k;
    memset(cent, 0, sizeof cent);
    for (m = 0; m < N; m++) for (s = 0; s < DCXV3_NS; s++) cent[m * DCXV3_NS + s] = cc[(size_t)o[m].c * DCXV3_NS + s];
    for (it = 0; it < 12 && N > 0; it++) {
        for (m = 0; m < N; m++) {
            uint64_t t = 0;
            for (s = 0; s < DCXV3_NS; s++) t += 20 * cent[m * DCXV3_NS + s] + 1;
            for (s = 0; s < DCXV3_NS; s++) lg[m * DCXV3_NS + s] = dcxv3_lq(t) - dcxv3_lq(20 * cent[m * DCXV3_NS + s] + 1);
        }
        for (c = 0; c < nused; c++) {
            const uint32_t *h = cc + (size_t)o[c].c * DCXV3_NS;
            uint64_t bc = ~(uint64_t)0;
            int best = 0;
            for (m = 0; m < N; m++) {
                uint64_t b = 0;
                for (s = 0; s < DCXV3_NS; s++) b += (uint64_t)h[s] * lg[m * DCXV3_NS + s];
                if (b < bc) { bc = b; best = m; }
            }
            map[o[c].c] = (uint8_t)best;
        }
        memset(cent, 0, sizeof cent);
        for (c = 0; c < nused; c++) for (s = 0; s < DCXV3_NS; s++) cent[map[o[c].c] * DCXV3_NS + s] += cc[(size_t)o[c].c * DCXV3_NS + s];
    }
}
/* bytes of a map with k clusters coded as dcxv3_map_write does: k frequencies, 4 state bytes, ideal rANS of the ids */
static double map_bytes_k(const uint8_t *map, int k)
{
    uint32_t h[64] = { 0 };
    double b = 0;
    int c;
    for (c = 0; c < DCXV_NCTX; c++) h[map[c]]++;
    for (c = 0; c < k; c++) if (h[c]) b += h[c] * -log2((double)h[c] / DCXV_NCTX);
    return 2.0 * k + 4 + b / 8;
}
/* "learned tables" (a format change, computed): the tables of frame t come from the counts of frames before t since
 * the keyframe, Krichevsky-Trofimov estimate, nothing sent; the map (k clusters) is sent as now, learned on the frames
 * up to t, renewed on frame 1 and every 16 frames. Variant "b": every context mixes its own past counts with its
 * cluster's (weight 32), which needs no map at all beyond the one sent. Bits of this frame's samples, raw bits excluded. */
static double cost_learned(const uint8_t *map, int k, const uint32_t *all, const uint32_t *cur, int mix)
{
    static double pc[64 * DCXV3_NS], nc[64], cc[64 * DCXV3_NS];
    double b = 0;
    int c, s, m;
    memset(pc, 0, sizeof pc); memset(nc, 0, sizeof nc); memset(cc, 0, sizeof cc);
    for (c = 0; c < DCXV_NCTX; c++)
        for (s = 0; s < DCXV3_NS; s++) {
            uint32_t a = all[(size_t)c * DCXV3_NS + s], u = cur[(size_t)c * DCXV3_NS + s];
            pc[map[c] * DCXV3_NS + s] += a - u; nc[map[c]] += a - u; cc[map[c] * DCXV3_NS + s] += u;
        }
    if (!mix) {
        for (m = 0; m < k; m++)
            for (s = 0; s < DCXV3_NS; s++)
                if (cc[m * DCXV3_NS + s] > 0) b += cc[m * DCXV3_NS + s] * -log2((pc[m * DCXV3_NS + s] + 0.5) / (nc[m] + 0.5 * DCXV3_NS));
        return b;
    }
    for (c = 0; c < DCXV_NCTX; c++) {
        double n = 0, cl = map[c];
        int any = 0;
        for (s = 0; s < DCXV3_NS; s++) { n += all[(size_t)c * DCXV3_NS + s] - cur[(size_t)c * DCXV3_NS + s]; any |= cur[(size_t)c * DCXV3_NS + s] != 0; }
        if (!any) continue;
        for (s = 0; s < DCXV3_NS; s++) {
            uint32_t u = cur[(size_t)c * DCXV3_NS + s];
            double own, pk;
            if (!u) continue;
            own = all[(size_t)c * DCXV3_NS + s] - u;
            pk = (pc[(int)cl * DCXV3_NS + s] + 0.5) / (nc[(int)cl] + 0.5 * DCXV3_NS);
            b += u * -log2((own + 32.0 * pk) / (n + 32.0));
        }
    }
    return b;
}
static uint64_t cost_map(const uint8_t *map, const uint32_t *cc)
{
    uint32_t h[DCXV3_NCL * DCXV3_NS];
    int c, s;
    memset(h, 0, sizeof h);
    for (c = 0; c < DCXV_NCTX; c++) for (s = 0; s < DCXV3_NS; s++) h[map[c] * DCXV3_NS + s] += cc[(size_t)c * DCXV3_NS + s];
    return cost_tables(h);
}

static uint32_t *lh[2][3];
static uint8_t *lm[2][3][3];

int main(int argc, char **argv)
{
    FILE *f;
    int w, h, fmt, nf, gop, j, v3, period = 0, decay = 0, oracle, learn, key, bad = 0, planes = 3;
    size_t fsz, tot = 0;
    double tenc = 0, tdec = 0, t0;
    uint8_t *fr, *out;
    DcxvEncoder *e;
    DcxvDecoder *d;
    uint32_t *cum[3] = { 0 }, *cur = NULL;
    uint8_t *mapB = NULL;
    if (argc < 5) { fprintf(stderr, "usage: lenlab clip.y4m frames gop v2|v3|v3:P:D [oracle]\n"); return 2; }
    nf = atoi(argv[2]); gop = atoi(argv[3]);
    v3 = !strncmp(argv[4], "v3", 2);
    if (v3 && argv[4][2] == ':') sscanf(argv[4] + 3, "%d:%d", &period, &decay);
    oracle = argc > 5 && v3 && !strcmp(argv[5], "oracle");
    learn = argc > 5 && v3 && !strcmp(argv[5], "learn");
    if (!(f = fopen(argv[1], "rb")) || read_hdr(f, &w, &h, &fmt, &fsz) < 0) { fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
    fr = malloc(fsz); out = malloc(fsz);
    e = dcxv_encoder_create(w, h, fmt, gop, 12, 0);
    d = dcxv_decoder_create(w, h);
    if (!e || !d || !fr || !out || dcxv_encoder_set_version(e, v3 ? 3 : 2) < 0) { fprintf(stderr, "init failed\n"); return 2; }
    if (v3 && argv[4][2] == ':') { e->v3->map_period = period; e->v3->map_decay = decay; }  /* "v3" alone = library default */
    if (v3) { period = e->v3->map_period; decay = e->v3->map_decay; }
    if (learn) {
        int p, dv, ki;
        cur = calloc((size_t)DCXV_NCTX * DCXV3_NS, 4);
        for (dv = 0; dv < 2; dv++) for (p = 0; p < 3; p++) {
            lh[dv][p] = calloc((size_t)DCXV_NCTX * DCXV3_NS, 4);
            for (ki = 0; ki < 3; ki++) lm[dv][p][ki] = calloc(DCXV_NCTX + 8, 1);
        }
    }
    if (oracle) {
        int p;
        for (p = 0; p < 3; p++) cum[p] = calloc((size_t)DCXV_NCTX * DCXV3_NS, 4);
        cur = calloc((size_t)DCXV_NCTX * DCXV3_NS, 4); mapB = calloc(DCXV_NCTX + 8, 1);
    }
    printf("# %s %dx%d format %d gop %d variant %s (period %d decay %d)\n", argv[1], w, h, fmt, gop, argv[4], period, decay);
    for (j = 0; j < nf; j++) {
        char line[256];
        uint8_t *pk;
        size_t n, pos;
        void *pl[3]; ptrdiff_t st[3];
        int bps = fmt >= 5 ? 2 : 1, ff, ok;
        uint64_t mapb = 0, tabb = 0, sideb = 0, wordb = 0, rawb = 0;
        if (!fgets(line, sizeof line, f) || fread(fr, 1, fsz, f) != fsz) break;
        pl[0] = fr; pl[1] = fr + (size_t)w * h * bps; pl[2] = (uint8_t *)pl[1] + (size_t)((w + 1) / 2) * ((h + 1) / 2) * bps;
        st[0] = (ptrdiff_t)w * bps; st[1] = st[2] = (ptrdiff_t)((w + 1) / 2) * bps;
        t0 = wclock();
        if (dcxv_encode(e, (const void *const *)pl, st, &pk, &n, &key) < 0) { fprintf(stderr, "encode failed\n"); return 1; }
        tenc += wclock() - t0;
        tot += n;
        if (v3) {                                                  /* split the packet into its parts */
            int mfl = pk[4], ns = pk[3], p, i, k;
            uint32_t v;
            pos = 5;
            for (p = 0; p < planes; p++) if (mfl >> p & 1) { size_t a = pos; dcxv3_getv(pk, n, &pos, &v); pos += v; mapb += pos - a; }
            for (p = 0; p < planes; p++) { size_t a = pos; dcxv3_getv(pk, n, &pos, &v); pos += v; tabb += pos - a; }
            for (i = 0; i < ns; i++) {
                size_t sl = (size_t)pk[pos] | (size_t)pk[pos + 1] << 8 | (size_t)pk[pos + 2] << 16 | (size_t)pk[pos + 3] << 24, end;
                pos += 4; end = pos + sl;
                for (p = 0; p < planes; p++) {
                    size_t a = pos;
                    uint32_t sd = 0, nw, r, rsum = 0;
                    if (!key) dcxv3_getv(pk, n, &pos, &sd);
                    dcxv3_getv(pk, n, &pos, &nw);
                    for (k = 0; k < DCXV3_KL; k++) { dcxv3_getv(pk, n, &pos, &r); rsum += r; }
                    sideb += sd + (pos - a); wordb += 2 * (uint64_t)nw; rawb += rsum;
                    pos += sd + 2 * (size_t)nw + rsum;
                }
                if (pos != end) { fprintf(stderr, "parse mismatch frame %d slice %d\n", j, i); return 1; }
            }
        }
        {
            void *po[3] = { out, out + (size_t)w * h * bps, out + (size_t)w * h * bps + (size_t)((w + 1) / 2) * ((h + 1) / 2) * bps };
            t0 = wclock();
            if (dcxv_decode(d, pk, n, po, st, &ff) < 0) { fprintf(stderr, "decode error frame %d\n", j); return 1; }
            tdec += wclock() - t0;
            ok = !memcmp(out, fr, fsz); bad += !ok;
        }
        free(pk);
        printf("F %d %zu %llu %llu %llu %llu %llu %d\n", j, n, (unsigned long long)mapb, (unsigned long long)tabb,
               (unsigned long long)sideb, (unsigned long long)wordb, (unsigned long long)rawb, ok);
        if (oracle) {
            Dcxv3Enc *x = e->v3;
            int p, i;
            uint64_t A = 0, B = 0, C = 0, D = 0, mB = 0, Au = 0, E = 0, R = 0, G = 0;
            for (p = 0; p < planes; p++) {
                size_t q, c;
                DcxBuf mb;
                memset(cur, 0, sizeof(uint32_t) * DCXV_NCTX * DCXV3_NS);
                if (key) memset(cum[p], 0, sizeof(uint32_t) * DCXV_NCTX * DCXV3_NS);
                for (i = 0; i < x->g.ns; i++) {
                    size_t m = (size_t)x->g.pw[p] * (x->g.y1[i][p] - x->g.y0[i][p]);
                    for (q = 0; q < m; q++) cur[(size_t)x->ctx[i][p][q] * DCXV3_NS + x->sym[i][p][q]]++;
                }
                for (q = 0; q < (size_t)DCXV_NCTX * DCXV3_NS; q++) cum[p][q] += cur[q];
                A += cost_map(x->map[p], cur);
                dcxv3_learn_map(mapB, cur); B += cost_map(mapB, cur);
                memset(&mb, 0, sizeof mb); dcxv3_map_write(&mb, mapB); mB += mb.n; free(mb.d);
                dcxv3_learn_map(mapB, cum[p]); C += cost_map(mapB, cur);
                learn_from(mapB, cum[p], 30); G += cost_map(mapB, cur);  /* G: C refined by 30 more rounds */
                for (c = 0; c < DCXV_NCTX; c++) {
                    uint64_t t = 0; int s;
                    for (s = 0; s < DCXV3_NS; s++) t += cur[c * DCXV3_NS + s];
                    if (t) for (s = 0; s < DCXV3_NS; s++) if (cur[c * DCXV3_NS + s]) D += cur[c * DCXV3_NS + s] * (uint64_t)(dcxv3_lq(t) - dcxv3_lq(cur[c * DCXV3_NS + s]));
                }
                {   /* Au: actual map, unquantised tables. E: actual map, the whole residual (class + low bits) as one symbol,
                       unquantised: what coding the low bits instead of sending them raw could reach. R: raw bits sent */
                    static uint32_t hs[DCXV3_NCL * DCXV3_NS], *he;
                    size_t ne = (size_t)DCXV3_NCL * 2 * 1024 + 64;
                    int cl, s;
                    if (!he) he = malloc(ne * 4);
                    memset(hs, 0, sizeof hs); memset(he, 0, ne * 4);
                    for (i = 0; i < x->g.ns; i++) {
                        size_t m = (size_t)x->g.pw[p] * (x->g.y1[i][p] - x->g.y0[i][p]);
                        for (q = 0; q < m; q++) {
                            int sy = x->sym[i][p][q], k = x->map[p][x->ctx[i][p][q]];
                            uint32_t v = sy ? (uint32_t)(2 * (dcxv3_sbase[sy] + x->raw[i][p][q])) - (sy & 1) : 0;
                            hs[k * DCXV3_NS + sy]++;
                            he[(size_t)k * 2048 + (v < 2047 ? v : 2047)]++;
                            R += dcxv3_snb[sy];
                        }
                    }
                    for (cl = 0; cl < DCXV3_NCL; cl++) {
                        uint64_t t = 0;
                        for (s = 0; s < DCXV3_NS; s++) t += hs[cl * DCXV3_NS + s];
                        if (!t) continue;
                        for (s = 0; s < DCXV3_NS; s++) if (hs[cl * DCXV3_NS + s]) Au += hs[cl * DCXV3_NS + s] * (uint64_t)(dcxv3_lq(t) - dcxv3_lq(hs[cl * DCXV3_NS + s]));
                        for (s = 0; s < 2048; s++) if (he[(size_t)cl * 2048 + s]) E += he[(size_t)cl * 2048 + s] * (uint64_t)(dcxv3_lq(t) - dcxv3_lq(he[(size_t)cl * 2048 + s]));
                    }
                }
            }
            printf("O %d %.0f %.0f %.0f %.0f %llu %.0f %.0f %llu %.0f\n", j, A / 65536.0, B / 65536.0, C / 65536.0, D / 65536.0, (unsigned long long)mB,
                   Au / 65536.0, E / 65536.0, (unsigned long long)R, G / 65536.0);
        }
        if (learn) {   /* L frame | per decay d0,d1: L16 L32 L64 L64mix | map bytes 16 32 64 sent on this frame */
            static const int K[3] = { 16, 32, 64 };
            Dcxv3Enc *x = e->v3;
            int p, i, dv, ki, sk = x->since_key;
            double Lc[2][4], Mb[2][3];
            memset(Lc, 0, sizeof Lc); memset(Mb, 0, sizeof Mb);
            for (p = 0; p < planes; p++) {
                size_t q, nh = (size_t)DCXV_NCTX * DCXV3_NS;
                memset(cur, 0, sizeof(uint32_t) * nh);
                for (i = 0; i < x->g.ns; i++) {
                    size_t m = (size_t)x->g.pw[p] * (x->g.y1[i][p] - x->g.y0[i][p]);
                    for (q = 0; q < m; q++) cur[(size_t)x->ctx[i][p][q] * DCXV3_NS + x->sym[i][p][q]]++;
                }
                for (dv = 0; dv < 2; dv++) {
                    uint32_t *hl = lh[dv][p];
                    if (key) memset(hl, 0, sizeof(uint32_t) * nh);
                    for (q = 0; q < nh; q++) hl[q] += cur[q];
                    if (sk == 1 || (sk > 1 && sk % 16 == 1))
                        for (ki = 0; ki < 3; ki++) { learn_k(lm[dv][p][ki], hl, K[ki]); Mb[dv][ki] += map_bytes_k(lm[dv][p][ki], K[ki]); }
                    if (!key) {
                        for (ki = 0; ki < 3; ki++) Lc[dv][ki] += cost_learned(lm[dv][p][ki], K[ki], hl, cur, 0);
                        Lc[dv][3] += cost_learned(lm[dv][p][2], 64, hl, cur, 1);
                        if (dv == 1 && sk % 16 == 0) for (q = 0; q < nh; q++) hl[q] >>= 1;
                    }
                }
            }
            printf("L %d %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f\n", j,
                   Lc[0][0], Lc[0][1], Lc[0][2], Lc[0][3], Lc[1][0], Lc[1][1], Lc[1][2], Lc[1][3],
                   Mb[0][0], Mb[0][1], Mb[0][2], Mb[1][0], Mb[1][1], Mb[1][2]);
        }
        fflush(stdout);
    }
    printf("T %zu %d %d %.3f %.3f\n", tot, j, bad, tenc, tdec);   /* + encode and decode wall seconds (decoder on all threads) */
    return 0;
}
