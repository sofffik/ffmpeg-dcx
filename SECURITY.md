# Security

## Supported versions

Fixes go into the latest version.

## Report a problem

Please do not describe a vulnerability in public. Open [an issue](https://github.com/sofffik/ffmpeg-dcx/issues) that only says that you found a
security problem and in which part. The author answers there and agrees with you on a private way to send the details.

## What to know before you open files from others

The decoders are written in C. A file from a stranger is untrusted input to them. A fault in a decoder can mean a crash or worse. If you
must open such files, do it in a separate process with limited rights.

What the tests check about bad input:

- dcxa: test A15 in `test/ci_test_audio.sh` changes one byte at up to eight places of one version-3 file. It passes if `ffmpeg` ends
  without a crash. It runs without memory checkers, so a bad read that does not crash goes unnoticed.
- dcxv in FFmpeg: `test/dcxv_ref_test.c` checks that a frame is refused when its format, size, slice count or bitstream version differs from
  the frame it needs, and that decoding then goes on.
- dcxa without FFmpeg: `python/tests/test_dcxa.py` gives the library 1,200 damaged or cut packets (both versions) and 600 damaged or cut files and
  passes if each ends in an error or in samples. It also runs without memory checkers.
- dcxv: the Python test checks that a frame which needs an earlier keyframe is refused when the keyframe is missing.
- The depth tool: `test/cli_test.sh` checks that a wrong size or a missing input leaves the old output in place.

What they do not check:

- There is no fuzzing and there are no sanitizer builds.
- No test gives randomly damaged data to the dcxv or dcx decoders.
- dcxa version 2 files are not tested with damaged data inside FFmpeg.

A decoder can accept a damaged file and return wrong samples without an error. To find damage, keep a checksum of the file or of the
decoded data.
