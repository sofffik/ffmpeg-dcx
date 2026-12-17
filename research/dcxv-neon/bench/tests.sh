#!/usr/bin/env bash
# T1-T28 only: full.sh with no clips, so it builds FFmpeg + dcx + libx264 + libx265, runs test/ci_test.sh and stops.
# Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
export CLIPS8= CLIPS10=
exec bash "$(cd "$(dirname "$0")" && pwd)/full.sh"
