"""Build hooks for the dcx package: compile libdcx into dcx/_lib during the build, and tag the wheel for the
platform (the library is native code, but it does not use the Python C API, so one wheel works for every Python 3).
Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (LICENSE.md).
"""
import os
import shutil
import subprocess
import sys

from setuptools import Distribution, setup
from setuptools.command.build_py import build_py

try:
    from setuptools.command.bdist_wheel import bdist_wheel
except ImportError:                       # older setuptools
    from wheel.bdist_wheel import bdist_wheel

HERE = os.path.dirname(os.path.abspath(__file__))


class BuildPyWithLib(build_py):
    def run(self):
        subprocess.check_call([sys.executable, os.path.join(HERE, 'build_lib.py')])
        stale = os.path.join(self.build_lib, 'dcx', '_lib')   # files left by an earlier build must not ship
        if os.path.isdir(stale):
            shutil.rmtree(stale)
        super().run()
        for name in ('LICENSE.md', 'COPYING.GPLv2', 'AUTHORS'):     # the licence travels inside the wheel
            source = os.path.join(HERE, '..', name)
            if os.path.isfile(source):
                shutil.copy(source, os.path.join(self.build_lib, 'dcx', name))


class BinaryDistribution(Distribution):
    def has_ext_modules(self):            # native library inside: platform-specific, installed to platlib
        return True


class PlatformWheel(bdist_wheel):
    def get_tag(self):
        _python, _abi, plat = super().get_tag()
        return 'py3', 'none', plat


def pypi_readme():
    """README.md for the PyPI page, where the package is installed by name."""
    with open(os.path.join(HERE, 'README.md'), encoding='utf-8') as f:
        text = f.read()
    install = ('## Install\n\n```bash\npip install ffmpeg-dcx\n```\n\nThe module is `import dcx`. Ready packages exist for Linux (x86-64 and ARM64), macOS '
               'and 64-bit Windows. The codecs also work inside FFmpeg, and there is a lossless audio codec there: '
               '[the repository](https://github.com/sofffik/ffmpeg-dcx).\n\n')
    return text.replace('## Install (from the repository)', install + '## Install from the repository', 1)


setup(long_description=pypi_readme(), long_description_content_type='text/markdown', distclass=BinaryDistribution, cmdclass={'build_py': BuildPyWithLib, 'bdist_wheel': PlatformWheel})
