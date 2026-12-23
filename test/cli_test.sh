#!/usr/bin/env bash
# Tests of the stand-alone depth tool (cli/dcx.c): exact round trip, and no file of the user is ever lost.
# usage: bash test/cli_test.sh PATH/TO/dcx
# Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md)
set -u
D=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); T=$(mktemp -d); cd "$T" || exit 1; F=0
ok() { if [ "$2" = 0 ]; then echo "PASS $1"; else echo "FAIL $1"; F=$((F + 1)); fi; }
yes() { "$@" > /dev/null 2>&1; }
no() { ! "$@" > /dev/null 2>&1; }
for c in python3 python; do "$c" -c "" 2> /dev/null && { PY=$c; break; }; done; [ -n "${PY:-}" ] || { echo "python is needed"; exit 1; }
"$PY" -c "
import struct, math
v = [math.sin(i * .01) * 5 + 9 for i in range(64 * 48 * 70)]; v[5] = float('nan'); v[6] = float('inf'); v[7] = -0.0
open('a.raw', 'wb').write(struct.pack('<%df' % len(v), *v))"
cp a.raw keep.raw
yes "$D" encode a.raw 64 48 a.dcx; ok "C1 encode" $?
yes "$D" verify a.raw a.dcx; ok "C2 verify" $?
yes "$D" decode a.dcx b.raw && cmp -s a.raw b.raw; ok "C3 decode gives the same bytes" $?
no "$D" encode a.raw 64 48 a.raw && cmp -s a.raw keep.raw; ok "C4 encode onto its own input is refused, the input is unchanged" $?
no "$D" encode ./a.raw 64 48 "$PWD/a.raw" && cmp -s a.raw keep.raw; ok "C5 the same with another spelling of the path" $?
cp a.dcx keep.dcx
no "$D" decode a.dcx ./a.dcx && cmp -s a.dcx keep.dcx; ok "C6 decode onto its own input is refused" $?
no "$D" encode a.raw 65 48 a.dcx && cmp -s a.dcx keep.dcx; ok "C7 a wrong size is an error, the old output stays" $?
no "$D" encode missing.raw 64 48 a.dcx && cmp -s a.dcx keep.dcx; ok "C8 a missing input leaves the old output" $?
no "$D" encode a.raw 0 48 z.dcx && [ ! -e z.dcx ]; ok "C9 width 0 is refused" $?
yes "$D" encode a.raw 64 48 a.dcx && cmp -s a.dcx keep.dcx; ok "C10 an old output is replaced by a complete one" $?
if [ -w /dev/full ]; then ln -s /dev/full f.dcx.part; no "$D" encode a.raw 64 48 f.dcx && [ ! -e f.dcx ]; ok "C11 a full disk is an error" $?; fi
rm -f f.dcx.part; [ -z "$(ls | grep part)" ]; ok "C12 no unfinished file is left" $?
cd / && rm -rf "$T"; echo "cli tests: $F failed"; [ $F = 0 ]
