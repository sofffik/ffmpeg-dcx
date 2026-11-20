"""benchi.c = bench10.c + starting tables for the probability models (CABAC/FFV1-style "keep context").

  SAVE=<file>  after encoding, add the final probability of every visited model state to an accumulator file
               (luma and chroma kept apart); run once per training clip
  LOAD=<file>  at every keyframe, start each visited state from the table's average probability, with an initial
               confidence of KN counts (env, default 16) instead of an even 50 % with no counts
Encoder and decoder load the same table, so decoding stays exact (the round trip in bench10 checks it).
"""
import io

NL = chr(10)
s = io.open('bench10.c', encoding='utf-8').read().replace(chr(13) + NL, NL)


def rep(a, b):
    global s
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b)


rep('#define MAXS 16\n', '''#define MAXS 16
static float *g_tab[2];            /* loaded table: average probability per (context, state), < 0 = never seen */
static int g_kn = 16;
static void apply_table(DcxvModel *m, int cls)
{
    size_t k;
    int j;
    if (!g_tab[cls]) return;
    for (k = 0; k < DCXV_NCTX; k++)
        for (j = 0; j < 32; j++) {
            float v = g_tab[cls][k * 32 + j];
            if (v >= 0) { m->st[k].p[j] = (uint16_t)(v + 0.5f); m->st[k].n[j] = (uint16_t)g_kn; }
        }
}
static void save_tables(const char *path, DcxvModel (*mm)[3], int ns)
{
    double *acc = calloc((size_t)2 * DCXV_NCTX * 32 * 2, sizeof(double));   /* [cls][sum, count] */
    FILE *f = fopen(path, "rb");
    size_t k, N = (size_t)DCXV_NCTX * 32;
    int i, p, j;
    if (f) { if (fread(acc, sizeof(double), 4 * N, f) != 4 * N) memset(acc, 0, 4 * N * sizeof(double)); fclose(f); }
    for (i = 0; i < ns; i++)
        for (p = 0; p < 3; p++) {
            int cls = p ? 1 : 0;
            for (k = 0; k < DCXV_NCTX; k++)
                for (j = 0; j < 32; j++)
                    if (mm[i][p].st[k].n[j] > 0) {
                        acc[(cls * 2 + 0) * N + k * 32 + j] += mm[i][p].st[k].p[j];
                        acc[(cls * 2 + 1) * N + k * 32 + j] += 1;
                    }
        }
    f = fopen(path, "wb");
    fwrite(acc, sizeof(double), 4 * N, f);
    fclose(f);
    free(acc);
}
static void load_tables(const char *path)
{
    size_t N = (size_t)DCXV_NCTX * 32, k;
    double *acc = calloc(4 * N, sizeof(double));
    FILE *f = fopen(path, "rb");
    int cls;
    if (!f || fread(acc, sizeof(double), 4 * N, f) != 4 * N) { fprintf(stderr, "cannot read table %s\\n", path); exit(3); }
    fclose(f);
    for (cls = 0; cls < 2; cls++) {
        g_tab[cls] = malloc(N * sizeof(float));
        for (k = 0; k < N; k++) {
            double c = acc[(cls * 2 + 1) * N + k];
            g_tab[cls][k] = c > 0 ? (float)(acc[(cls * 2) * N + k] / c) : -1.0f;
        }
    }
    free(acc);
}
''')
rep('    double t0 = (double)clock() / CLOCKS_PER_SEC;',
    '    double t0 = (double)clock() / CLOCKS_PER_SEC;\n'
    '    if (getenv("KN")) g_kn = atoi(getenv("KN"));\n'
    '    if (getenv("LOAD")) load_tables(getenv("LOAD"));')
s = s.replace('                    if (key) dcxv_model_reset(&m[i][p]);',
              '                    if (key) { dcxv_model_reset(&m[i][p]); apply_table(&m[i][p], p ? 1 : 0); }')
s = s.replace('                    if (key) dcxv_model_reset(&dm[i][p]);',
              '                    if (key) { dcxv_model_reset(&dm[i][p]); apply_table(&dm[i][p], p ? 1 : 0); }')
assert s.count('apply_table(&m[i][p]') == 1 and s.count('apply_table(&dm[i][p]') == 1
rep('    fclose(f);\n    printf(', '    fclose(f);\n    if (getenv("SAVE")) save_tables(getenv("SAVE"), m, ns);\n    printf(')
io.open('benchi.c', 'w', encoding='utf-8', newline=NL).write(s)
print('benchi.c written')
