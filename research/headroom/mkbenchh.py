"""benchh.c = bench10.c with a history-built reference ("frames change little, so reuse and average the past").

Before each non-key frame, encoder and decoder each build the reference from their own past frames (same data,
lossless), with no flag in the file:
  - a 16x16 luma block (and the matching chroma area) is STATIC if the mean absolute change of the luma between
    frames t-1 and t-2, and between t-2 and t-3, are both <= HT (env, in 8-bit sample units; x4 for 10-bit);
  - in static blocks the reference is the rounded average of the last HK frames (env, default 4) of this GOP;
  - everywhere else the reference is the previous frame (dcxv today).
dcxv's own motion search and mode decision then run against this reference unchanged.
Env: HT (default 2), HK (default 4), HOFF=1 to switch the history reference off (= dcxv).
"""
import io

NL = chr(10)
s = io.open('bench10.c', encoding='utf-8').read().replace(chr(13) + NL, NL)


def rep(a, b):
    global s
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b)


rep('#define MAXS 16\n', '''#define MAXS 16
#define HMAX 4
/* history: ring of the last HMAX frames of this GOP per plane, and the reference built from it */
static void build_ref(pix *const hist[HMAX][3], int nh, pix *ref[3], const int pw[3], const int ph[3], double ht, int hk)
{
    int p, bx, by, x, y, k;
    int bw = (pw[0] + 15) / 16, bh = (ph[0] + 15) / 16;
    for (p = 0; p < 3; p++) memcpy(ref[p], hist[0][p], (size_t)pw[p] * ph[p] * sizeof(pix));
    if (nh < 3) return;
    for (by = 0; by < bh; by++)
        for (bx = 0; bx < bw; bx++) {
            int x0 = bx * 16, y0 = by * 16, x1 = x0 + 16 < pw[0] ? x0 + 16 : pw[0], y1 = y0 + 16 < ph[0] ? y0 + 16 : ph[0];
            long d1 = 0, d2 = 0, n = (long)(x1 - x0) * (y1 - y0);
            int use = nh < hk ? nh : hk;
            for (y = y0; y < y1; y++)
                for (x = x0; x < x1; x++) {
                    size_t o = (size_t)y * pw[0] + x;
                    d1 += abs((int)hist[0][0][o] - (int)hist[1][0][o]);
                    d2 += abs((int)hist[1][0][o] - (int)hist[2][0][o]);
                }
            if (d1 > ht * n || d2 > ht * n) continue;           /* not static: keep the previous frame */
            for (p = 0; p < 3; p++) {
                int sh = p ? 1 : 0, cx0 = x0 >> sh, cy0 = y0 >> sh, cx1 = p ? (x1 + 1) >> 1 : x1, cy1 = p ? (y1 + 1) >> 1 : y1;
                for (y = cy0; y < cy1; y++)
                    for (x = cx0; x < cx1; x++) {
                        size_t o = (size_t)y * pw[p] + x;
                        int sum = 0;
                        for (k = 0; k < use; k++) sum += hist[k][p][o];
                        ref[p][o] = (pix)((sum + use / 2) / use);
                    }
            }
        }
}
''')
rep('    pix *cur[3], *prev[3], *dec[3], *pdec[3];',
    '    pix *cur[3], *prev[3], *dec[3], *pdec[3], *eh[HMAX][3], *dh[HMAX][3], *eref[3], *dref[3];\n'
    '    int nh = 0, hk = getenv("HK") ? atoi(getenv("HK")) : 4, hoff = getenv("HOFF") != NULL;\n'
    '    double ht = getenv("HT") ? atof(getenv("HT")) : 2.0;')
rep('        cur[p] = malloc(n); prev[p] = malloc(n); dec[p] = malloc(n); pdec[p] = malloc(n);',
    '        cur[p] = malloc(n); prev[p] = malloc(n); dec[p] = malloc(n); pdec[p] = malloc(n);\n'
    '        eref[p] = malloc(n); dref[p] = malloc(n);\n'
    '        { int k_; for (k_ = 0; k_ < HMAX; k_++) { eh[k_][p] = malloc(n); dh[k_][p] = malloc(n); } }')
rep('        if (fr >= nf) break;\n', '''        if (fr >= nf) break;
        if (key) nh = 0;                                     /* history restarts at a keyframe (seeking) */
        if (!key && !hoff) {
            build_ref(eh, nh, eref, pw, ph, ht * (BITS == 10 ? 4 : 1), hk);
            build_ref(dh, nh, dref, pw, ph, ht * (BITS == 10 ? 4 : 1), hk);
        }
''')
rep('                    r.Q = prev[p]; r.qs = pw[p];', '                    r.Q = hoff ? prev[p] : eref[p]; r.qs = pw[p];')
rep('                    r.Q = pdec[p]; r.qs = pw[p];', '                    r.Q = hoff ? pdec[p] : dref[p]; r.qs = pw[p];')
rep('''        for (p = 0; p < 3; p++) {
            pix *t;
            if (memcmp(dec[p], cur[p], (size_t)pw[p] * ph[p] * sizeof(pix))) frame_bad = 1;''',
'''        {                                                    /* push this frame into both histories */
            int k_;
            for (p = 0; p < 3; p++) {
                pix *te = eh[HMAX - 1][p], *td = dh[HMAX - 1][p];
                for (k_ = HMAX - 1; k_ > 0; k_--) { eh[k_][p] = eh[k_ - 1][p]; dh[k_][p] = dh[k_ - 1][p]; }
                eh[0][p] = te; dh[0][p] = td;
                memcpy(eh[0][p], cur[p], (size_t)pw[p] * ph[p] * sizeof(pix));
                memcpy(dh[0][p], dec[p], (size_t)pw[p] * ph[p] * sizeof(pix));
            }
            if (nh < HMAX) nh++;
        }
        for (p = 0; p < 3; p++) {
            pix *t;
            if (memcmp(dec[p], cur[p], (size_t)pw[p] * ph[p] * sizeof(pix))) frame_bad = 1;''')
io.open('benchh.c', 'w', encoding='utf-8', newline=NL).write(s)
print('benchh.c written')
