"""Build libdcx (lib/dcx.c) as a shared library into dcx/_lib/, for the Python package.

Uses the first compiler that works: zig (pip install ziglang), cc, gcc, clang.
Encoder and decoder must do the same floating-point arithmetic, so -ffp-contract=off is required.
Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (LICENSE.md).
"""
import os
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
src = os.path.join(here, '..', 'lib', 'dcx.c')
outdir = os.path.join(here, 'dcx', '_lib')
os.makedirs(outdir, exist_ok=True)
name = {'win32': 'dcx.dll', 'darwin': 'libdcx.dylib'}.get(sys.platform, 'libdcx.so')
out = os.path.join(outdir, name)
flags = ['-shared', '-O2', '-ffp-contract=off', '-fvisibility=hidden', '-o', out, src]
if sys.platform != 'win32':
    flags.insert(0, '-fPIC')
for cc in ([sys.executable, '-m', 'ziglang', 'cc'], ['cc'], ['gcc'], ['clang']):
    try:
        r = subprocess.run(cc + flags, capture_output=True, text=True)
    except OSError:
        continue
    if r.returncode == 0 and os.path.exists(out):
        print('built', out, 'with', ' '.join(cc))
        break
    print('compiler', ' '.join(cc), 'failed:', (r.stderr or '')[:300])
else:
    sys.exit('no working C compiler found (try: pip install ziglang)')
