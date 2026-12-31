# Tests and source files

## Tests

| suite | what | status (2026-12-03) |
|---|---|---|
| `test/ci_test.sh` | video and depth: T10-T20 pin bitstream 2 (T16-T20 10-bit), T21-T27 bitstream 3, T28 checks the default | 28/28 on Linux x64, Windows x64, Linux ARM64 |
| `test/dcxv_ref_test.c` | dcxv: frames that do not fit their reference are refused, 15 cases; the build commands are in the file | runs in the Linux jobs |
| `test/ci_test_audio.sh` | audio: versions 2 and 3, a stored version-2 file, 16/24/32-bit, 1/2/6 channels, threads, long silence, the repeat stage, damaged files, packets byte-identical on every machine | 18/18 on the same machines |
| `python/tests/test_dcx.py` | Python packets byte-identical to FFmpeg's | 92/92 |
| `python/tests/test_dcxa.py` | dcxa in Python: round trips, the reference packet hashes, damaged data; with FFmpeg also packets and files in both directions | |
| Big Buck Bunny 1080p, the full film | | 14,315 of 14,315 frames bit-exact |

## Files

| path | what |
|---|---|
| `dcx/dcxv_core.h`, `dcx/dcxv_template.h` | dcxv bitstream 2 |
| `dcx/dcxv3.h`, `dcx/dcxv3_template.h`, `dcx/dcxv3_avx2.h`, `dcx/dcxv3_neon.h`, `dcx/dcxv3_drv.h` | dcxv bitstream 3: format, encoder, scalar, AVX2 and NEON decoders |
| `dcx/dcxaudio_core.h`, `dcx/dcxaudio3_core.h`, `dcx/dcxaudio3_pred.h`, `dcx/dcxaudio3_repeat.h`, `dcx/dcxaudio_tables.h`, `dcx/dcxaudio_mt.h` | dcxa bitstreams 2 and 3 |
| `dcx/dcx_core.h` | dcx depth coder (C, no dependencies) |
| `dcx/*dec.c`, `dcx/*enc.c`, `dcx/dcx_formats.h` | FFmpeg decoders and encoders |
| `apply.py` | adds the codecs to an FFmpeg 7.1 tree |
| `lib/`, `python/`, `cli/dcx.c` | C library, Python package, stand-alone depth tool |
| `test/cli_test.sh` | the depth tool: exact, and never loses a file; 12 checks |
| `examples/` | three scripts that pack, unpack and compare |
| `docs/make_charts.py` | charts and tables from the raw outputs in `research/fair-2026-12-23` |
| `test/` | test clips (`bbb12.y4m`, a 10-bit clip made from it, `synth20.mp4` from `make_synth20.py`), test scripts, `v3_check.c` |
| `research/` | every benchmark with its scripts and results |
| `docs/` | method write-ups (`DCXA.md` and others) |
