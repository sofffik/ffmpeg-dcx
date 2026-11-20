"""Extend the per-pixel dump (v7) with dcxv's prediction and block mode for every luma pixel, and write
benchd2.c, which saves three files per run: <out>.cost (float32 bits), <out>.pred (int16), <out>.mode (uint8).
Args: v7 dir, output dir."""
import io
import shutil
import sys

src, out = sys.argv[1], sys.argv[2]
NL = chr(10)
for f in ('dcx_core.h', 'dcxv_core.h', 'dcxv_template.h'):
    shutil.copy(src + '/' + f, out + '/' + f)


def edit(path, pairs):
    s = io.open(path, encoding='utf-8').read().replace(chr(13) + NL, NL)
    for a, b, n in pairs:
        c = s.count(a)
        if c != n:
            raise SystemExit('%s: anchor count %d (want %d): %r' % (path, c, n, a[:70]))
        s = s.replace(a, b)
    io.open(path, 'w', encoding='utf-8', newline=NL).write(s)


edit(out + '/dcxv_core.h', [
    ('static float *g_dump;', 'static int16_t *g_dpred;         /* dcxv prediction of every pixel of this plane */\n'
     'static uint8_t *g_dmode;         /* block mode of every pixel */\nstatic float *g_dump;', 1),
])
edit(out + '/dcxv_template.h', [
    ('            if (enc && g_dump) g_dump[(size_t)y * w + x] = (float)g_pix;\n',
     '            if (enc && g_dump) { size_t o_ = (size_t)y * w + x; g_dump[o_] = (float)g_pix; g_dpred[o_] = (int16_t)pred; g_dmode[o_] = (uint8_t)mode; }\n', 2),
])

s = io.open('benchd.c', encoding='utf-8').read().replace(chr(13) + NL, NL)


def rep(a, b):
    global s
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b)


rep('    FILE *dumpf = argc > 7 ? fopen(argv[7], "wb") : NULL;\n    float *dbuf = NULL;',
    '    FILE *dumpf = NULL, *dumpp = NULL, *dumpm = NULL;\n    float *dbuf = NULL;\n    int16_t *pbuf = NULL;\n    uint8_t *mbuf = NULL;\n'
    '    if (argc > 7) { char nm[1024]; snprintf(nm, sizeof nm, "%s.cost", argv[7]); dumpf = fopen(nm, "wb");\n'
    '        snprintf(nm, sizeof nm, "%s.pred", argv[7]); dumpp = fopen(nm, "wb"); snprintf(nm, sizeof nm, "%s.mode", argv[7]); dumpm = fopen(nm, "wb"); }')
rep('                if (!dbuf) dbuf = calloc((size_t)pw[0] * ph[0], sizeof(float));\n                g_dump = (p == 0 && dumpf) ? dbuf : NULL;',
    '                if (!dbuf) { dbuf = calloc((size_t)pw[0] * ph[0], sizeof(float)); pbuf = calloc((size_t)pw[0] * ph[0], 2); mbuf = calloc((size_t)pw[0] * ph[0], 1); }\n'
    '                g_dump = (p == 0 && dumpf) ? dbuf : NULL; g_dpred = pbuf; g_dmode = mbuf;')
rep('        if (dumpf) fwrite(dbuf, sizeof(float), (size_t)pw[0] * ph[0], dumpf);',
    '        if (dumpf) { fwrite(dbuf, sizeof(float), (size_t)pw[0] * ph[0], dumpf); fwrite(pbuf, 2, (size_t)pw[0] * ph[0], dumpp); fwrite(mbuf, 1, (size_t)pw[0] * ph[0], dumpm); }')
rep('    if (dumpf) fclose(dumpf);', '    if (dumpf) { fclose(dumpf); fclose(dumpp); fclose(dumpm); }')
io.open('benchd2.c', 'w', encoding='utf-8', newline=NL).write(s)
print('dump with prediction and mode ready')
