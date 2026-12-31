"""Build libdcx (lib/dcx.c, lib/dcxa.c) as a shared library into dcx/_lib/, for the Python package.

Compilers tried, in order: macOS clang (honours ARCHFLAGS, e.g. "-arch arm64 -arch x86_64" for universal2),
Linux cc / gcc, then zig (pip install ziglang) everywhere. Encoder and decoder must do the same floating-point
arithmetic, so -ffp-contract=off is required.
Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (LICENSE.md).
"""
import os
import shlex
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
src = [os.path.normpath(os.path.join(here, '..', 'lib', f)) for f in ('dcx.c', 'dcxa.c')]
outdir = os.path.join(here, 'dcx', '_lib')
os.makedirs(outdir, exist_ok=True)
for old in os.listdir(outdir):                      # keep only the library itself in the package
    os.remove(os.path.join(outdir, old))
name = {'win32': 'dcx.dll', 'darwin': 'libdcx.dylib'}.get(sys.platform, 'libdcx.so')
out = os.path.join(outdir, name)
flags = ['-shared', '-O2', '-ffp-contract=off', '-fvisibility=hidden', '-o', out] + src
if sys.platform != 'win32':
    flags[:0] = ['-fPIC', '-pthread']              # the decoder runs slices on threads
    flags.append('-lm')                            # the audio codec; libraries go after the sources
zig = [sys.executable, '-m', 'ziglang', 'cc', '-mcpu=baseline']
if sys.platform == 'darwin':
    arch = shlex.split(os.environ.get('ARCHFLAGS', ''))
    compilers = [['clang'] + arch, ['cc'] + arch, zig]
elif sys.platform == 'win32':
    compilers = [zig]
else:
    compilers = [['cc'], ['gcc'], ['clang'], zig]
for cc in compilers:
    try:
        r = subprocess.run(cc + flags, capture_output=True, text=True)
    except OSError:
        continue
    if r.returncode == 0 and os.path.exists(out):
        for extra in os.listdir(outdir):            # zig on Windows also writes .lib / .pdb
            if extra != name:
                os.remove(os.path.join(outdir, extra))
        print('built', out, 'with', ' '.join(cc))
        break
    print('compiler', ' '.join(cc), 'failed:', (r.stderr or '')[:300])
else:
    sys.exit('no working C compiler found (try: pip install ziglang)')
