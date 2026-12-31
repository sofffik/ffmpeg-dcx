# Contributing

## Report a problem

Open [an issue](https://github.com/sofffik/ffmpeg-dcx/issues) with:

- the commit or version, the operating system and the CPU,
- the whole `ffmpeg` command and the whole error message,
- the pixel format of video, or the sample format and number of channels of audio, or the width and height of depth maps,
- a short file that shows the problem. If you cannot share it, describe it: where it came from, its size and its length.

A decoded file that differs from its source is a bug, if `ffmpeg` did not convert the format on the way. Check the two warnings in
[Quick start](README.md#quick-start) first. Keep your source file.

For a security problem, read [SECURITY.md](SECURITY.md) first.

## Change the code

Talk about larger changes in an issue first.

To keep dual licensing possible, contributions can only be accepted from contributors who agree in writing that the
author may distribute them under both licenses. The two licences are described in [LICENSE.md](LICENSE.md).

## Build

You need git, Python 3, make, a C compiler and, on x86-64, nasm. Windows and package names: [docs/BUILD.md](docs/BUILD.md).

```bash
./rebuild.sh --no-pull        # FFmpeg 7.1 with your copy of the codecs, then the video and audio tests
```

`--no-pull` builds your checkout as it is. Without it the script runs `git pull` first. The script also resets the source files in the
`ffmpeg/` folder, so do not edit the codecs there. Edit them in `dcx/`.

## Test

```bash
bash test/ci_test.sh ffmpeg             # video and depth
bash test/ci_test_audio.sh ffmpeg       # audio
```

The library and the Python package (needs NumPy):

```bash
make -C lib
python3 python/build_lib.py
python3 python/tests/test_dcx.py        # compares packets with the FFmpeg build if it finds one
python3 python/tests/test_dcxa.py       # the same for audio
```

The depth tool:

```bash
cc -O2 -std=c11 -ffp-contract=off -o dcxcli cli/dcx.c -pthread
bash test/cli_test.sh ./dcxcli
```

## Rules for a change

1. All tests pass. Always compile with `-ffp-contract=off`.
2. The bitstreams are fixed. The hashes in `test/*.sha256` must not change. A new layout needs a new version number, and old files must
   still decode.
3. A new number about size or speed has its script and raw output in `research/`.
4. `CHANGELOG.md` has a line about the change.

Where the source files are: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).
