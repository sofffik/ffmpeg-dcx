"""Write a copy of dcx/dcxv3_neon.h with one part of the wavefront step removed, so that kernbench can measure what
that part costs. The copies decode nonsense; they exist only to time the step and are never built into the library.
usage: python ablate.py <dcxv3_neon.h to edit in place> <name>
Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md)."""
import sys

src, name = sys.argv[1], sys.argv[2]
s = open(src, encoding='utf-8').read().replace('\r\n', '\n')

CUTS = {
    'none': [],
    # the five quantised gradients of the spatial context
    'ctx': [("""        c = dcxv3n_add(dcxv3n_m11(dcxv3n_add(dcxv3n_m11(N(dcxv3x_q11)(dcxv3n_sub(L, TL))), N(dcxv3x_q11)(dcxv3n_sub(TL, T)))),
                       N(dcxv3x_q11)(dcxv3n_sub(T, TR)));
        c = dcxv3n_add(dcxv3n_m5(dcxv3n_add(dcxv3n_m5(c), N(dcxv3x_q5)(dcxv3n_sub(LL, L)))), N(dcxv3x_q5)(dcxv3n_sub(TT, T)));""",
             """        c = dcxv3n_add(dcxv3n_sub(L, TL), dcxv3n_sub(TT, T));""")],
    # the context-map byte lookup
    'cmap': [("Dcxv3V cl = dcxv3n_g8(cmap, c), slot", "Dcxv3V cl = dcxv3n_and(c, dcxv3n_dup(15)), slot")],
    # the 256 KiB symbol-table lookup
    'lut': [("Dcxv3V e = dcxv3n_g32(lut, dcxv3n_add(dcxv3n_shl(cl, 12), slot));",
             "Dcxv3V e = dcxv3n_add(dcxv3n_shl(cl, 12), slot);")],
    # the per-lane raw-bit read
    'raw': [("word = dcxv3n_gw(r3, dcxv3n_srl(rp, 3), 0);", "word = dcxv3n_add(rp, dcxv3n_dup((int32_t)(size_t)r3));")],
    # the 32-entry raw-bit-count / magnitude-base lookup
    'nbbs': [("Dcxv3V nbbs = dcxv3n_g32(dcxv3_nbbs, sy), nb", "Dcxv3V nbbs = dcxv3n_and(sy, dcxv3n_dup(15)), nb")],
    # the eight scalar stores of the decoded samples
    'store': [("""        if (act == 0xff) for (k = 0; k < DCXV3_KL; k++) rows[k][t - 2 * k] = (PIX)o[k];
        else for (k = 0; k < DCXV3_KL; k++) if (act >> k & 1) rows[k][t - 2 * k] = (PIX)o[k];""",
               """        if (act) rows[0][t] = (PIX)o[0];""")],
    # the three quantised gradients of the displaced-patch context (temporal blocks only)
    'tctx': [("""        ct = dcxv3n_add(dcxv3n_m11(dcxv3n_add(dcxv3n_m11(N(dcxv3x_q11)(dcxv3n_sub(L, qL))), N(dcxv3x_q11)(dcxv3n_sub(T, qT)))),
                        N(dcxv3x_q11)(dcxv3n_sub(TR, qTR)));""",
              "        ct = dcxv3n_add(dcxv3n_sub(L, qL), dcxv3n_sub(TR, qTR));")],
    # the patch sample lookups (temporal blocks only)
    'patch': [("        DCXV3_PATCH5(pt, idx, q0, qL, qT, qTL, qTR);",
               "        q0 = qL = qT = qTL = qTR = dcxv3n_and(idx, dcxv3n_dup(255));")],
    # building the displaced-reference patches of a block row (scalar code, shared with the scalar decoder)
    'patches': [("    if (J->r && (g - y0) % DCXV_BS == 0) N(dcxv3_patches)(J->r, J->modes, w, y0, y1, g, J->pt);",
                 "    if (0) N(dcxv3_patches)(J->r, J->modes, w, y0, y1, g, J->pt);")],
    # the picture-edge / slice-top path: how much the steps that take it cost
    'edgeoff': [("""            for (t = 0; t < steps; t++) {
                if (ef || t < 16 || t > w - 2) DCXV3_JSTEP(1, J, t);
                else DCXV3_JSTEP(0, J, t);
            }""",
                 """            for (t = 0; t < steps; t++) { (void)ef; DCXV3_JSTEP(0, J, t); }""")],
    # the median predictor
    'med': [("        pred = dcxv3n_med(L, T, TL);", "        pred = dcxv3n_add(L, T);")],
    # the renormalisation word fetch (TBL) and the state update that needs it
    'words': [("wv = dcxv3n_words(w3 + 2 * (size_t)s->off, nbx[rm]);", "wv = dcxv3n_dup((int32_t)rm); (void)nbx; (void)w3;")],
}
if name not in CUTS:
    sys.exit('unknown ablation ' + name)
for old, new in CUTS[name]:
    if s.count(old) != 1:
        sys.exit('ablation %s: pattern found %d times, not 1' % (name, s.count(old)))
    s = s.replace(old, new)
open(src, 'w', encoding='utf-8', newline='\n').write(s)
print('ablation %s written (%d cuts)' % (name, len(CUTS[name])))
