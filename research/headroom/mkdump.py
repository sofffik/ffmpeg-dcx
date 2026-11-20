"""Make a copy of the stats-instrumented dcxv (v5) that writes the exact cost in bits of every LUMA residual,
pixel by pixel (block-mode and vector bits are counted separately), so it can be compared with the network.
Args: source variant dir (stats), output dir."""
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
    ('static double g_bits[4];\n', 'static double g_bits[4];\nstatic double g_pix;            /* bits of the current pixel\'s residual */\n'
     'static float *g_dump;           /* if set: cost of every residual of this plane, row-major */\n', 1),
    ('    if (enc) g_bits[g_cat] += -log2((double)(bit ? one - pu : pu) / one);\n',
     '    if (enc) { double cb = -log2((double)(bit ? one - pu : pu) / one); g_bits[g_cat] += cb; if (g_cat < 2) g_pix += cb; }\n', 1),
])
edit(out + '/dcxv_template.h', [
    ('            g_cat = mode ? 1 : 0;\n            e = dcxv_sym(c, &m->st[ctx], e, enc);\n',
     '            g_cat = mode ? 1 : 0;\n            g_pix = 0;\n            e = dcxv_sym(c, &m->st[ctx], e, enc);\n'
     '            if (enc && g_dump) g_dump[(size_t)y * w + x] = (float)g_pix;\n', 2),
])
print('per-pixel dump added')
