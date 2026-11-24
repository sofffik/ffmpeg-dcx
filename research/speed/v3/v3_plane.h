/* v3 prototype: dcxv2_code_plane with a different residual binarization. Included once per sample size.
 * Needs: V3P (pixel type), V3PMAX, V3PHALF, V3Q11, V3Q5, V3REF, V3NBRS, V3MVPRED, V3PATCH, V3TPRED2, V3RR, V3NAME. */
DCX_INLINE void V3NAME(V3Coder *c, V3Model *m, V3P *P, ptrdiff_t ls, int w, int y0, int y1, V3REF *r, uint8_t *modes, const int enc)
{
    int x, y;
    V3P *pt = r ? (V3P *)malloc((size_t)r->bw * DCXV_PSZ * sizeof(V3P)) : NULL;
    for (y = y0; y < y1; y++)
        for (x = 0; x < w; x++) {
            V3P *row = P + (ptrdiff_t)y * ls;
            int L, T, TL, TR, LL, TT, pred, ctx, sgn = 1, e, mode = 0;
            V3NBRS(P, ls, w, x, y, y0, &L, &T, &TL, &TR, &LL, &TT);
            if (r) {
                int bx = x / DCXV_BS, by = (y - y0) / DCXV_BS, b = by * r->bw + bx;
                if (x % DCXV_BS == 0 && (y - y0) % DCXV_BS == 0) {
                    int mL = bx > 0 ? modes[b - 1] : 0, mU = by > 0 ? modes[b - r->bw] : 0;
                    int k = mL * 3 + mU, md = enc ? modes[b] : 0;
                    if (dcxv_bit(&c->rc, &m->ms[k], 0, enc ? (md != 0) : 0, enc))
                        md = 1 + dcxv_bit(&c->rc, &m->ms[k], 1, enc ? (md == 2) : 0, enc);
                    else
                        md = 0;
                    modes[b] = (uint8_t)md;
                    if (md) {
                        int px, py;
                        V3MVPRED(r, modes, bx, by, &px, &py);
                        r->mvx[b] = (int8_t)(px + dcxv_sym(&c->rc, &m->mv[0], enc ? r->mvx[b] - px : 0, enc));
                        r->mvy[b] = (int8_t)(py + dcxv_sym(&c->rc, &m->mv[1], enc ? r->mvy[b] - py : 0, enc));
                        if (pt)
                            V3PATCH(r, x, y, w - x < DCXV_BS ? w - x : DCXV_BS, y1 - y < DCXV_BS ? y1 - y : DCXV_BS,
                                    r->mvx[b], r->mvy[b], pt + (size_t)bx * DCXV_PSZ);
                    } else {
                        r->mvx[b] = 0; r->mvy[b] = 0;
                    }
                }
                mode = modes[b];
            }
            if (mode) {
                const V3P *q = pt + (size_t)(x / DCXV_BS) * DCXV_PSZ + ((y - y0) % DCXV_BS + 1) * DCXV_PS + x % DCXV_BS + 1;
                int qL = q[-1], qT = q[-DCXV_PS];
                if (mode == 1) pred = q[0];
                else {
                    pred = q[0] + dcxv_med(L - qL, T - qT, TL - q[-DCXV_PS - 1]);
                    pred = pred < 0 ? 0 : pred > V3PMAX ? V3PMAX : pred;
                }
                ctx = (V3Q11(L - qL) * 11 + V3Q11(T - qT)) * 11 + V3Q11(TR - q[-DCXV_PS + 1]);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
                ctx += DCXV_NSP + (mode - 1) * 666;
            } else {
                pred = dcxv_med(L, T, TL);
                ctx = (V3Q11(L - TL) * 11 + V3Q11(TL - T)) * 11 + V3Q11(T - TR);
                ctx = (ctx * 5 + V3Q5(LL - L)) * 5 + V3Q5(TT - T);
                if (ctx < 0) { ctx = -ctx; sgn = -1; }
            }
            if (enc) { e = (row[x] - pred) & V3PMAX; if (e >= V3PHALF) e -= V3PMAX + 1; e *= sgn; }
            else e = 0;
            e = v3_res(c, m, ctx, e, enc);
            if (!enc) row[x] = (V3P)((pred + e * sgn) & V3PMAX);
        }
    free(pt);
}
