# Licensing

dcx and dcxv are Copyright (c) 2026 Sofia Budman. The code is available under **two** licenses; you choose one.

## 1. Open source: GNU General Public License, version 2 or later

You may use, modify and redistribute the code under the GPL (`COPYING.GPLv2`). If you distribute a program that
contains it (including an FFmpeg build with dcx/dcxv), the whole program must be distributed under the GPL with its
source code. FFmpeg builds that include dcx/dcxv are therefore GPL builds (configure with `--enable-gpl`), as with
x264.

## 2. Commercial license

If you want to use dcx or dcxv in a product without the GPL's obligations (for example in closed-source software,
devices or services), a commercial license is available from the author, Sofia Budman.

## What is covered

All files written for this project: `dcx/`, `cli/`, `test/`, `research/`, `apply.py` and the build scripts.
The small registration edits that `apply.py` makes to FFmpeg's own source files (codec ids, codec list, Makefile,
container tags) are part of FFmpeg and remain under FFmpeg's license (LGPL-2.1-or-later).

## Contributions

To keep dual licensing possible, contributions can only be accepted from contributors who agree in writing that the
author may distribute them under both licenses.
