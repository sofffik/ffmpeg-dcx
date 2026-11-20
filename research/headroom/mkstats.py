"""Instrument an experimental dcxv copy: count the ideal cost (-log2 p) of every coded bit, split into
residuals of spatial blocks, residuals of motion blocks, block modes, and motion vectors. Arg: variant dir."""
import io
import sys

d = sys.argv[1]
NL = chr(10)


def edit(path, pairs):
    s = io.open(path, encoding='utf-8').read().replace(chr(13) + NL, NL)
    for a, b, n in pairs:
        c = s.count(a)
        if c != n:
            raise SystemExit('%s: anchor count %d (want %d): %r' % (path, c, n, a[:70]))
        s = s.replace(a, b)
    io.open(path, 'w', encoding='utf-8', newline=NL).write(s)


edit(d + '/dcxv_core.h', [
    ('#include "dcx_core.h"\n', '#include "dcx_core.h"\n#include <math.h>\n'
     'static int g_cat;                 /* 0 spatial residual, 1 motion residual, 2 mode, 3 vector */\n'
     'static double g_bits[4];\n', 1),
    ('    bound = (c->range >> DX_PB) * (uint32_t)pu;\n',
     '    bound = (c->range >> DX_PB) * (uint32_t)pu;\n'
     '    if (enc) g_bits[g_cat] += -log2((double)(bit ? one - pu : pu) / one);\n', 1),
])
edit(d + '/dcxv_template.h', [
    ('                    int k = mL * 3 + mU, md = enc ? modes[b] : 0;\n',
     '                    int k = mL * 3 + mU, md = enc ? modes[b] : 0;\n                    g_cat = 2;\n', 1),
    ('                        dcxv_mvpred(r, modes, bx, by, &px, &py);\n                        r->mvx[b]',
     '                        dcxv_mvpred(r, modes, bx, by, &px, &py);\n                        g_cat = 3;\n                        r->mvx[b]', 1),
    ('            e = dcxv_sym(c, &m->st[ctx], e, enc);\n',
     '            g_cat = mode ? 1 : 0;\n            e = dcxv_sym(c, &m->st[ctx], e, enc);\n', 2),
])
print('stats instrumentation added')
