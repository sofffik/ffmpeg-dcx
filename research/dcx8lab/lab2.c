/* lab2: dcxv-style lossless 8-bit 4:2:0 video coder with motion (half pixel) and optional B-frames.
 * usage: lab2 clip.y4m [verify]   env: GOP (keyframe interval, default 250), BFR (1 = B-frames), R (search), LAMBDA
 * Coding order with B-frames inside each group: I0 P2 B1 P4 B3 ... (P from 2 frames back; B from both neighbours).
 * Block modes: 0 spatial (MED), 1 past copy, 2 past copy + spatial change, 3 future copy, 4 average of past and future. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../dcx/dcx_core.h"

#define BS 16
#define NSP (666 * 25 + 13)
#define NCTX (NSP + 4 * 666 + 1)
#define CAP 120
static int R = 8, LAMBDA = 16, GOP = 250, BFR = 0;

typedef struct { uint16_t p[32], n[32]; } St;
static inline void st_reset(St *s) { int j; for (j = 0; j < 32; j++) { s->p[j] = 1024; s->n[j] = 0; } }
static inline int bitc(DcxCoder *c, St *s, int i, int bit, const int enc)
{
    uint32_t bound = (c->range >> 11) * s->p[i]; int b, n, p;
    if (enc) { b = bit; if (!b) c->range = bound; else { c->low += bound; c->range -= bound; }
               while (c->range < (1u << 24)) { c->range <<= 8; dcx_shift_low(c); } }
    else { if (c->code < bound) { c->range = bound; b = 0; } else { c->code -= bound; c->range -= bound; b = 1; }
           while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | dcx_next(c); } }
    n = s->n[i]; p = s->p[i]; p += ((b ? 0 : 2048) - p) / (n + 2);
    s->p[i] = (uint16_t)(p < 31 ? 31 : p > 2017 ? 2017 : p); if (n < CAP) s->n[i] = (uint16_t)(n + 1);
    return b;
}
static inline int sym(DcxCoder *c, St *s, int v, const int enc)
{
    int a, e, i, r, neg;
    if (bitc(c, s, 0, enc ? (v == 0) : 0, enc)) return 0;
    a = enc ? (v < 0 ? -v : v) : 0; e = 0; if (enc) while ((a >> (e + 1)) != 0) e++;
    for (i = 0; ; i++) if (!bitc(c, s, 1 + (i < 9 ? i : 9), enc ? (i < e) : 0, enc)) break;
    e = i; r = 1;
    for (i = e - 1; i >= 0; i--) r = (r << 1) | bitc(c, s, 22 + (i < 9 ? i : 9), enc ? ((a >> i) & 1) : 0, enc);
    neg = bitc(c, s, 11 + (e < 10 ? e : 10), enc ? (v < 0) : 0, enc);
    return neg ? -r : r;
}
static inline int q11(int d) { int a = d < 0 ? -d : d, l = a == 0 ? 0 : a == 1 ? 1 : a <= 3 ? 2 : a <= 7 ? 3 : a <= 15 ? 4 : 5; return d < 0 ? -l : l; }
static inline int q5(int d) { int a = d < 0 ? -d : d, l = a == 0 ? 0 : a <= 4 ? 1 : 2; return d < 0 ? -l : l; }
static inline int med(int a, int b, int c) { int mx = a > b ? a : b, mn = a < b ? a : b; return c >= mx ? mn : c <= mn ? mx : a + b - c; }
static inline int med3(int a, int b, int c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)); }

typedef struct { St *st; St ms[25]; St mv[2][2]; } Model;     /* per plane */
static void model_reset(Model *m) { int i, j, k; for (i = 0; i < NCTX; i++) st_reset(&m->st[i]); for (i = 0; i < 25; i++) st_reset(&m->ms[i]);
                                    for (j = 0; j < 2; j++) for (k = 0; k < 2; k++) st_reset(&m->mv[j][k]); }

/* plane job */
typedef struct {
    uint8_t *P; int w, h;
    const uint8_t *Q[2];          /* past, future reference planes (NULL if absent) */
    uint8_t *modes; int8_t *mvx[2], *mvy[2];
} Plane;

static inline int px_at(const uint8_t *Q, int w, int h, int x, int y) { x = x < 0 ? 0 : x >= w ? w - 1 : x; y = y < 0 ? 0 : y >= h ? h - 1 : y; return Q[(size_t)y * w + x]; }
static inline int hs(const uint8_t *Q, int w, int h, int x2, int y2)        /* sample at half-pixel coordinates */
{
    int x = x2 >> 1, y = y2 >> 1, fx = x2 & 1, fy = y2 & 1;
    if (!fx && !fy) return px_at(Q, w, h, x, y);
    if (fx && !fy) return (px_at(Q, w, h, x, y) + px_at(Q, w, h, x + 1, y) + 1) >> 1;
    if (!fx && fy) return (px_at(Q, w, h, x, y) + px_at(Q, w, h, x, y + 1) + 1) >> 1;
    return (px_at(Q, w, h, x, y) + px_at(Q, w, h, x + 1, y) + px_at(Q, w, h, x, y + 1) + px_at(Q, w, h, x + 1, y + 1) + 2) >> 2;
}
static inline int S(const Plane *pl, int d, int x, int y, int ox, int oy)
{
    int b = (y / BS) * ((pl->w + BS - 1) / BS) + x / BS;
    return hs(pl->Q[d], pl->w, pl->h, 2 * (x + ox) + pl->mvx[d][b], 2 * (y + oy) + pl->mvy[d][b]);
}
/* reference sample for a mode at offset (ox, oy) */
static inline int REF(const Plane *pl, int mode, int x, int y, int ox, int oy)
{
    if (mode <= 2) return S(pl, 0, x, y, ox, oy);
    if (mode == 3) return S(pl, 1, x, y, ox, oy);
    return (S(pl, 0, x, y, ox, oy) + S(pl, 1, x, y, ox, oy) + 1) >> 1;
}
static inline void nbrs(const uint8_t *P, int w, int x, int y, int *L, int *T, int *TL, int *TR, int *LL, int *TT)
{
    const uint8_t *row = P + (size_t)y * w;
    if (y == 0) { *L = x > 0 ? row[x - 1] : 128; *T = *TL = *TR = *L; }
    else { *T = row[x - w]; *L = x > 0 ? row[x - 1] : *T; *TL = x > 0 ? row[x - w - 1] : *T; *TR = x < w - 1 ? row[x - w + 1] : *T; }
    *LL = x > 1 ? row[x - 2] : *L; *TT = y > 1 ? row[x - 2 * w] : *T;
}
static inline int tpred(const Plane *pl, int mode, int x, int y, int L, int T, int TL)
{
    int q = REF(pl, mode, x, y, 0, 0), p;
    if (mode != 2) return q;
    p = q + med(L - REF(pl, 2, x, y, -1, 0), T - REF(pl, 2, x, y, 0, -1), TL - REF(pl, 2, x, y, -1, -1));
    return p < 0 ? 0 : p > 255 ? 255 : p;
}
static void mvpred(const Plane *pl, int d, int bw, int bx, int by, int *px, int *py)
{
    int v[3][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 } }, k, b, nb[3];
    nb[0] = bx > 0 ? by * bw + bx - 1 : -1;
    nb[1] = by > 0 ? (by - 1) * bw + bx : -1;
    nb[2] = by > 0 ? (bx + 1 < bw ? (by - 1) * bw + bx + 1 : (bx > 0 ? (by - 1) * bw + bx - 1 : -1)) : -1;
    for (k = 0; k < 3; k++) {
        int m; b = nb[k]; if (b < 0) continue; m = pl->modes[b];
        if ((d == 0 && (m == 1 || m == 2 || m == 4)) || (d == 1 && (m == 3 || m == 4))) { v[k][0] = pl->mvx[d][b]; v[k][1] = pl->mvy[d][b]; }
    }
    *px = med3(v[0][0], v[1][0], v[2][0]); *py = med3(v[0][1], v[1][1], v[2][1]);
}
static long block_cost(const Plane *pl, int mode, int x0, int y0, int x1, int y1)
{
    long c = 0; int x, y;
    for (y = y0; y < y1; y++) for (x = x0; x < x1; x++) {
        int L, T, TL, TR, LL, TT, v = pl->P[(size_t)y * pl->w + x];
        nbrs(pl->P, pl->w, x, y, &L, &T, &TL, &TR, &LL, &TT);
        c += abs(v - (mode ? tpred(pl, mode, x, y, L, T, TL) : med(L, T, TL)));
    }
    return c;
}
static void search(Plane *pl, int d, int b, int x0, int y0, int x1, int y1, int px, int py)
{
    int dx, dy, x, y, bdx = 0, bdy = 0, ex, ey; long best = -1;
    const uint8_t *Q = pl->Q[d]; int w = pl->w, h = pl->h;
    for (dy = -R; dy <= R; dy++) for (dx = -R; dx <= R; dx++) {
        long sad = (long)LAMBDA * (abs(2 * dx - px) + abs(2 * dy - py));
        for (y = y0; y < y1 && (best < 0 || sad < best); y++) for (x = x0; x < x1; x++) sad += abs(pl->P[(size_t)y * w + x] - px_at(Q, w, h, x + dx, y + dy));
        if (best < 0 || sad < best) { best = sad; bdx = 2 * dx; bdy = 2 * dy; }
    }
    { int cx = bdx, cy = bdy;
      for (ey = -1; ey <= 1; ey++) for (ex = -1; ex <= 1; ex++) {
          int vx = cx + ex, vy = cy + ey; long sad;
          if (!ex && !ey) continue;
          sad = (long)LAMBDA * (abs(vx - px) + abs(vy - py));
          for (y = y0; y < y1 && sad < best; y++) for (x = x0; x < x1; x++) sad += abs(pl->P[(size_t)y * w + x] - hs(Q, w, h, 2 * x + vx, 2 * y + vy));
          if (sad < best) { best = sad; bdx = vx; bdy = vy; }
      } }
    pl->mvx[d][b] = (int8_t)bdx; pl->mvy[d][b] = (int8_t)bdy;
}
static void decide(Plane *pl)
{
    int bw = (pl->w + BS - 1) / BS, bh = (pl->h + BS - 1) / BS, bx, by;
    for (by = 0; by < bh; by++) for (bx = 0; bx < bw; bx++) {
        int b = by * bw + bx, x0 = bx * BS, y0 = by * BS, x1 = x0 + BS < pl->w ? x0 + BS : pl->w, y1 = y0 + BS < pl->h ? y0 + BS : pl->h;
        int nm = pl->Q[1] ? 5 : 3, m, bestm = 0, p0x, p0y, p1x = 0, p1y = 0; long cost[5], vb0, vb1 = 0;
        pl->modes[b] = 4;                                        /* so neighbours' vectors count during prediction */
        mvpred(pl, 0, bw, bx, by, &p0x, &p0y); search(pl, 0, b, x0, y0, x1, y1, p0x, p0y);
        vb0 = (long)LAMBDA * (abs(pl->mvx[0][b] - p0x) + abs(pl->mvy[0][b] - p0y));
        if (pl->Q[1]) { mvpred(pl, 1, bw, bx, by, &p1x, &p1y); search(pl, 1, b, x0, y0, x1, y1, p1x, p1y);
                        vb1 = (long)LAMBDA * (abs(pl->mvx[1][b] - p1x) + abs(pl->mvy[1][b] - p1y)); }
        cost[0] = block_cost(pl, 0, x0, y0, x1, y1);
        for (m = 1; m < nm; m++) cost[m] = block_cost(pl, m, x0, y0, x1, y1) + (m <= 2 ? vb0 : m == 3 ? vb1 : vb0 + vb1);
        for (m = 1; m < nm; m++) if (cost[m] < cost[bestm]) bestm = m;
        pl->modes[b] = (uint8_t)bestm;
        if (!(bestm == 1 || bestm == 2 || bestm == 4)) { pl->mvx[0][b] = 0; pl->mvy[0][b] = 0; }
        if (!(bestm == 3 || bestm == 4)) { pl->mvx[1][b] = 0; pl->mvy[1][b] = 0; }
    }
}
static void code_plane(DcxCoder *c, Model *m, Plane *pl, const int enc)
{
    int w = pl->w, h = pl->h, x, y, bw = (w + BS - 1) / BS, nref = pl->Q[1] ? 2 : (pl->Q[0] ? 1 : 0);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        uint8_t *row = pl->P + (size_t)y * w;
        int L, T, TL, TR, LL, TT, pred, ctx, sgn = 1, e, mode = 0, b = (y / BS) * bw + x / BS;
        nbrs(pl->P, w, x, y, &L, &T, &TL, &TR, &LL, &TT);
        if (nref && x % BS == 0 && y % BS == 0) {                /* block header: mode and vectors */
            int bx = x / BS, by = y / BS, mL = bx > 0 ? pl->modes[b - 1] : 0, mU = by > 0 ? pl->modes[b - bw] : 0, k = mL * 5 + mU, md = enc ? pl->modes[b] : 0, d;
            if (bitc(c, &m->ms[k], 0, enc ? (md != 0) : 0, enc)) {
                if (nref == 1) md = 1 + bitc(c, &m->ms[k], 1, enc ? (md == 2) : 0, enc);
                else { int hi = bitc(c, &m->ms[k], 2, enc ? (md >= 3) : 0, enc); int lo = bitc(c, &m->ms[k], 3 + hi, enc ? ((md - 1) & 1) : 0, enc); md = 1 + hi * 2 + lo; }
            } else md = 0;
            pl->modes[b] = (uint8_t)md;
            for (d = 0; d < 2; d++) {
                int use = d == 0 ? (md == 1 || md == 2 || md == 4) : (md == 3 || md == 4), px, py;
                if (!use) { pl->mvx[d][b] = 0; pl->mvy[d][b] = 0; continue; }
                mvpred(pl, d, bw, bx, by, &px, &py);
                pl->mvx[d][b] = (int8_t)(px + sym(c, &m->mv[d][0], enc ? pl->mvx[d][b] - px : 0, enc));
                pl->mvy[d][b] = (int8_t)(py + sym(c, &m->mv[d][1], enc ? pl->mvy[d][b] - py : 0, enc));
            }
        }
        if (nref) mode = pl->modes[b];
        if (mode) {
            pred = tpred(pl, mode, x, y, L, T, TL);
            ctx = (q11(L - REF(pl, mode, x, y, -1, 0)) * 11 + q11(T - REF(pl, mode, x, y, 0, -1))) * 11 + q11(TR - REF(pl, mode, x, y, 1, -1));
            if (ctx < 0) { ctx = -ctx; sgn = -1; }
            ctx += NSP + (mode - 1) * 666;
        } else {
            pred = med(L, T, TL);
            ctx = ((q11(L - TL) * 11 + q11(TL - T)) * 11 + q11(T - TR)) * 5 + q5(LL - L);
            ctx = ctx * 5 + q5(TT - T);
            if (ctx < 0) { ctx = -ctx; sgn = -1; }
        }
        if (enc) { e = (row[x] - pred) & 255; if (e >= 128) e -= 256; e *= sgn; } else e = 0;
        e = sym(c, &m->st[ctx], e, enc);
        if (!enc) row[x] = (uint8_t)((pred + e * sgn) & 255);
    }
}

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); char hdr[256]; int W, H, verify = argc > 2, n = 0, i, k, cap = 2000;
    uint8_t **fr = malloc(sizeof(uint8_t *) * cap), **dec = malloc(sizeof(uint8_t *) * cap); char *p;
    if (getenv("GOP")) GOP = atoi(getenv("GOP")); if (getenv("BFR")) BFR = atoi(getenv("BFR"));
    if (getenv("R")) R = atoi(getenv("R")); if (getenv("LAMBDA")) LAMBDA = atoi(getenv("LAMBDA"));
    if (!fgets(hdr, sizeof hdr, f)) return 1;
    p = strstr(hdr, " W"); W = atoi(p + 2); p = strstr(hdr, " H"); H = atoi(p + 2);
    {
        int cw = (W + 1) / 2, ch = (H + 1) / 2; size_t ys = (size_t)W * H, cs = (size_t)cw * ch, fsz = ys + 2 * cs;
        size_t off[3] = { 0, ys, ys + cs }; int pw[3] = { W, cw, cw }, ph[3] = { H, ch, ch };
        int *order = malloc(sizeof(int) * cap), *r0 = malloc(sizeof(int) * cap), *r1 = malloc(sizeof(int) * cap), no = 0, bad = 0;
        long long bytes[3] = { 0, 0, 0 }; int cnt[3] = { 0, 0, 0 };
        Model em[3], dm[3]; uint8_t *modes = malloc((size_t)(W / BS + 2) * (H / BS + 2) * 3); int8_t *mv = malloc((size_t)(W / BS + 2) * (H / BS + 2) * 12);
        size_t nb = (size_t)(W / BS + 2) * (H / BS + 2);
        while (fgets(hdr, sizeof hdr, f) && !strncmp(hdr, "FRAME", 5) && n < cap) {
            fr[n] = malloc(fsz); if (fread(fr[n], 1, fsz, f) != fsz) break; dec[n] = calloc(fsz, 1); n++;
        }
        for (k = 0; k < 3; k++) { em[k].st = malloc(sizeof(St) * NCTX); dm[k].st = malloc(sizeof(St) * NCTX); }
        /* coding order */
        for (i = 0; i < n; i += GOP) {
            int e = i + GOP < n ? i + GOP : n, j;
            order[no] = i; r0[no] = -1; r1[no] = -1; no++;
            if (!BFR) { for (j = i + 1; j < e; j++) { order[no] = j; r0[no] = j - 1; r1[no] = -1; no++; } continue; }
            for (j = i + 2; j < e; j += 2) {
                order[no] = j; r0[no] = j - 2; r1[no] = -1; no++;
                order[no] = j - 1; r0[no] = j - 2; r1[no] = j; no++;
            }
            if ((e - i) % 2 == 0) { order[no] = e - 1; r0[no] = e - 2; r1[no] = -1; no++; }
        }
        for (k = 0; k < no; k++) {
            int t = order[k], typ = r0[k] < 0 ? 0 : r1[k] < 0 ? 1 : 2, pl;
            DcxBuf out; DcxCoder c;
            if (typ == 0) for (pl = 0; pl < 3; pl++) { model_reset(&em[pl]); model_reset(&dm[pl]); }
            memset(&out, 0, sizeof out); dcx_enc_init(&c, &out);
            for (pl = 0; pl < 3; pl++) {
                Plane P = { fr[t] + off[pl], pw[pl], ph[pl], { r0[k] >= 0 ? fr[r0[k]] + off[pl] : NULL, r1[k] >= 0 ? fr[r1[k]] + off[pl] : NULL },
                            modes + pl * nb, { mv + pl * 4 * nb, mv + pl * 4 * nb + nb }, { mv + pl * 4 * nb + 2 * nb, mv + pl * 4 * nb + 3 * nb } };
                memset(P.modes, 0, nb); memset(P.mvx[0], 0, nb); memset(P.mvx[1], 0, nb); memset(P.mvy[0], 0, nb); memset(P.mvy[1], 0, nb);
                if (P.Q[0]) decide(&P);
                code_plane(&c, &em[pl], &P, 1);
            }
            dcx_enc_flush(&c); bytes[typ] += (long long)out.n; cnt[typ]++;
            if (verify) {
                DcxCoder d; dcx_dec_init(&d, out.d, out.n);
                for (pl = 0; pl < 3; pl++) {
                    Plane P = { dec[t] + off[pl], pw[pl], ph[pl], { r0[k] >= 0 ? dec[r0[k]] + off[pl] : NULL, r1[k] >= 0 ? dec[r1[k]] + off[pl] : NULL },
                                modes + pl * nb, { mv + pl * 4 * nb, mv + pl * 4 * nb + nb }, { mv + pl * 4 * nb + 2 * nb, mv + pl * 4 * nb + 3 * nb } };
                    memset(P.modes, 0, nb); memset(P.mvx[0], 0, nb); memset(P.mvx[1], 0, nb); memset(P.mvy[0], 0, nb); memset(P.mvy[1], 0, nb);
                    code_plane(&d, &dm[pl], &P, 0);
                }
                if (memcmp(dec[t], fr[t], fsz)) bad++;
            }
            free(out.d);
        }
        printf("frames %d  I %d: %lld  P %d: %lld  B %d: %lld  total bytes %lld%s\n", n, cnt[0], bytes[0], cnt[1], bytes[1], cnt[2], bytes[2],
               bytes[0] + bytes[1] + bytes[2], verify ? (bad ? "  VERIFY FAIL" : "  verify bit-exact") : "");
    }
    return 0;
}
