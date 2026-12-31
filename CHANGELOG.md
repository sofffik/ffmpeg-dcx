# Changelog

## Unreleased

- **Fixed: a crafted dcxv file could make the FFmpeg decoder read outside its buffers.** A frame that is not a keyframe could announce another pixel format,
  slice count or bitstream version than the frame before it. The decoder then used reference planes that were missing or too small, or
  statistics that were never set. Such a frame is now refused with an error. libdcx already refused it.
- Fixed: damaged dcxv version-1 and version-2 data could ask for a number with more bits than an `int` has. The decoders now stop at 16 bits.
- New test: `test/dcxv_ref_test.c`. Valid files decode as before, and the encoders write the same packets.

## 1.6.0 - 2026-12-31

- **Lossless audio in the Python package and in libdcx**, without FFmpeg: `save_audio` / `load_audio` write and read .mp4 / .mov files with a dcxa
  track, `encode_audio` / `decode_audio` work on single packets; 16-, 24- and 32-bit, 1 to 64 channels. Packets are byte-identical to
  `ffmpeg -c:a dcxa`, and files pass in both directions (`python/tests/test_dcxa.py`). The format is unchanged.

## 1.5.1 - 2026-12-30

- The Python package is renamed `ffmpeg-dcx` for PyPI (`import dcx` as before).
- Fixed: a library built with Zig, as on Windows, used every instruction of the processor that built it and could stop with an illegal instruction on another
  computer. The files are the same.

## 1.5.0 - 2026-12-24

- **New: NEON decoder for dcxv bitstream 3 on ARM64.** On a Neoverse-N2 it is 1.88-2.31x faster than the scalar decoder. On Apple silicon the scalar
  decoder stays the default. Figures and limits: `docs/BENCHMARKS.md`.
- **Fixed: dcxv did not work when built with GCC 10 or older on x86-64** (for example Ubuntu 20.04, Debian 11). The AVX2 decoder used an instruction
  name that these compilers do not have. The decoded output is the same.
- **Corrected benchmarks.** FFV1 had been measured with `-g 1`. With a long GOP its files are 5 % bigger than those of dcxv, not 9-13 %. x265 was measured
  with the preset veryslow as well. dcx was measured on public depth maps. Scripts and raw outputs: `research/fair-2026-12-23`.
- **Fixed: `cli/dcx.c` could destroy files.** An output with the name of the input erased it, a failed run left a broken file in place of a good one, and a
  full disk was reported as success. New test: `test/cli_test.sh`. The `.dcx` format is unchanged.
- **Instructions that keep every bit.** FFmpeg converts 12-bit and RGB video, and writes 24-bit audio as 16-bit, without asking. The commands now prevent both.
- `dcx-ffmpeg-n7.1.patch` was made again: the old one had neither dcxa nor bitstream 3.
- New: `examples/`, `AGENTS.md`, animated diagrams. `LICENSE.md` names all three codecs and the test material of others.

## 1.4.0 - 2026-12-03

- dcxv bitstream 3 is the default: decodes 2-14 times faster than bitstream 2, files about 0.4 % larger. Older files keep decoding.

Earlier versions: see the tags v1.0 to v1.2.1.
