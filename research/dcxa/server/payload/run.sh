#!/usr/bin/env bash
cd "$(dirname "$0")"
python -m pip install --quiet numpy > /dev/null 2>&1 || true
BENCH_MODE=${BENCH_MODE:-avx2} BENCH_BUDGET_S=${BENCH_BUDGET_S:-15000} python -I bench4.py 2>&1
