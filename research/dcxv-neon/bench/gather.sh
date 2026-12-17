#!/usr/bin/env bash
# Does SVE2's real gather beat the hand-made NEON one on Neoverse-N2? Table lookups are 42 % of the dcxv version-3
# NEON step, so this decides whether an SVE2 path is worth building.
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
set -u
W=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$W/work" && cd "$W/work"
echo "== machine $(date -u +%FT%TZ)"; lscpu | grep -E 'Model name|^Flags' | cut -c1-260
gcc --version | head -1
echo "== build"
gcc -O2 -Wall -o gb_neon "$W/gatherbench.c" 2>&1 | head -5
echo "-- does this gcc have the SVE/NEON register bridge (svget_neonq / svset_neonq)?"
cat > bridge.c <<'BEOF'
#include <arm_neon.h>
#include <arm_sve.h>
int32x4_t f(svint32_t z);
int32x4_t f(svint32_t z) { return svget_neonq_s32(z); }
BEOF
if gcc -O2 -march=armv9-a+sve2 -c -o bridge.o bridge.c 2>bridge.log; then
  echo "BRIDGE: available"; BR=-DHAVE_NEONQ_BRIDGE
else
  echo "BRIDGE: not in this gcc, the shippable form goes through the stack"; head -3 bridge.log; BR=
fi
gcc -O2 -Wall -march=armv9-a+sve2 -DWITH_SVE $BR -o gb_sve "$W/gatherbench.c" 2>&1 | head -5 && echo "sve2 build ok" || echo "SVE2 BUILD FAILED"
echo "== NEON-only build (3 runs)"; for r in 1 2 3; do ./gb_neon 20000000 | grep -E '^NEON'; done
echo "== SVE2 build (3 runs; its NEON line is the same code, as a control)"; for r in 1 2 3; do ./gb_sve 20000000 | grep -E '^NEON|^SVE2|^BRIDGED'; done
echo "== done $(date -u +%FT%TZ)"
