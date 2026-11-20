"""benchs.c = bench10.c + a printout of where the bits go (needs headers patched by mkstats.py)."""
import io

NL = chr(10)
s = io.open('bench10.c', encoding='utf-8').read().replace(chr(13) + NL, NL)
a = '    printf("%d frames %dx%d %d-bit, %d slices'
assert s.count(a) == 1, 'anchor'
add = ('#ifdef STATS\n'
       '    { double t = g_bits[0] + g_bits[1] + g_bits[2] + g_bits[3];\n'
       '      printf("SHARE spatial-residual %5.1f  motion-residual %5.1f  modes %4.1f  vectors %4.1f  (%% of bits)\\n",\n'
       '             100 * g_bits[0] / t, 100 * g_bits[1] / t, 100 * g_bits[2] / t, 100 * g_bits[3] / t); }\n'
       '#endif\n')
s = s.replace(a, add + a)
io.open('benchs.c', 'w', encoding='utf-8', newline=NL).write(s)
print('benchs.c written')
