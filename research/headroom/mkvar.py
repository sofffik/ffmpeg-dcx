"""Make an experimental copy of the dcxv headers whose probability layer is controlled by build flags.

  DX_CAP   count cap of the 1/(n+2) adaptation (dcxv: 120)
  DX_PB    probability precision in bits (dcxv: 11)
  DX_PMIN  smallest probability, in units of 2^-DX_PB (dcxv: 31 at 11 bits = 1.5 %)
  DX_FAST  if > 0: a second probability per state with fixed rate 1/DX_FAST; the coder uses the average
           of the slow (counted) and the fast one -- the "two-rate counter" of context-mixing coders
With the defaults the output is byte-identical to dcxv. Exact division replaces the reciprocal table
(slower, same values). Args: base dir, output dir.
"""
import io
import sys

src, out = sys.argv[1], sys.argv[2]
NL = chr(10)
s = io.open(src + '/dcxv_core.h', encoding='utf-8').read().replace(chr(13) + NL, NL)


def rep(a, b):
    global s
    if s.count(a) != 1:
        raise SystemExit('anchor count %d: %r' % (s.count(a), a[:60]))
    s = s.replace(a, b)


rep('#define DCXV_CAP  120', '''#ifndef DX_CAP
#define DX_CAP 120
#endif
#ifndef DX_PB
#define DX_PB 11
#endif
#ifndef DX_PMIN
#define DX_PMIN 31
#endif
#ifndef DX_FAST
#define DX_FAST 0
#endif
#ifndef DX_CAPZ
#define DX_CAPZ DX_CAP   /* cap for the zero flag (state 0) */
#endif
#ifndef DX_CAPE
#define DX_CAPE DX_CAP   /* cap for the size (exponent) bits, states 1-10 */
#endif
#ifndef DX_CAPM
#define DX_CAPM DX_CAP   /* cap for sign and mantissa bits, states 11-31 */
#endif
#ifndef DX_SURP
#define DX_SURP 0        /* >0: when the coded bit had probability below DX_SURP/64, halve the count (adapt faster) */
#endif
#define DCXV_CAP  120''')
rep('typedef struct DcxvSt { uint16_t p[32], n[32]; } DcxvSt;', 'typedef struct DcxvSt { uint16_t p[32], n[32], f[32]; } DcxvSt;')
rep('    for (j = 0; j < 32; j++) { s->p[j] = 1024; s->n[j] = 0; }',
    '    for (j = 0; j < 32; j++) { s->p[j] = s->f[j] = 1 << (DX_PB - 1); s->n[j] = 0; }')
a = s.index('/* adaptive bit: probability of 0 in 11 bits')
b = s.index('/* FFV1-style symbol')
s = s[:a] + '''/* adaptive bit, experimental probability layer (see mkvar.py) */
DCX_INLINE int dcxv_bit(DcxCoder *c, DcxvSt *s, int i, int bit, const int enc)
{
    const int one = 1 << DX_PB, pmax = one - DX_PMIN;
    int pu = DX_FAST > 0 ? (s->p[i] + s->f[i] + 1) >> 1 : s->p[i];
    uint32_t bound;
    int b, n, d, p;
    if (pu < DX_PMIN) pu = DX_PMIN;
    if (pu > pmax) pu = pmax;
    bound = (c->range >> DX_PB) * (uint32_t)pu;
    if (enc) {
        b = bit;
        if (!b) c->range = bound; else { c->low += bound; c->range -= bound; }
        while (c->range < (1u << 24)) { c->range <<= 8; dcx_shift_low(c); }
    } else {
        if (c->code < bound) { c->range = bound; b = 0; } else { c->code -= bound; c->range -= bound; b = 1; }
        while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | dcx_next(c); }
    }
    n = s->n[i];
    p = s->p[i];
    d = (b ? 0 : one) - p;
    p += d < 0 ? -((-d) / (n + 2)) : d / (n + 2);
    if (p < DX_PMIN) p = DX_PMIN;
    if (p > pmax) p = pmax;
    s->p[i] = (uint16_t)p;
    {
        int cap = i == 0 ? DX_CAPZ : i <= 10 ? DX_CAPE : DX_CAPM;
        int pb = b ? one - pu : pu;                 /* probability the model gave to the bit that came */
        if (DX_SURP > 0 && (long)pb * 64 < (long)DX_SURP * one) n >>= 1;
        else if (n < cap) n++;
        s->n[i] = (uint16_t)n;
    }
    if (DX_FAST > 0) {
        int f = s->f[i], e = (b ? 0 : one) - f;
        f += e < 0 ? -((-e) / DX_FAST) : e / DX_FAST;
        if (f < DX_PMIN) f = DX_PMIN;
        if (f > pmax) f = pmax;
        s->f[i] = (uint16_t)f;
    }
    return b;
}
''' + s[b:]
io.open(out + '/dcxv_core.h', 'w', encoding='utf-8', newline=NL).write(s)
print('variant header written')
