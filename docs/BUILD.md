# Build

**Quickest:** `./rebuild.sh` (Linux, macOS). It fetches FFmpeg 7.1, adds the codecs, configures, builds and runs the
tests. Options: `--no-pull`, `--clean`, `--no-test`; extra configure options via `CONFIGURE_FLAGS="..."`.

## Linux (Ubuntu/Debian)

```bash
sudo apt-get install -y build-essential nasm pkg-config git python3 libsdl2-dev   # libsdl2-dev only for ffplay
git clone https://github.com/sofffik/ffmpeg-dcx.git && cd ffmpeg-dcx
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg
./configure --enable-gpl --extra-cflags=-ffp-contract=off          # add --enable-ffplay if SDL2 is installed
make -j"$(nproc)"
./ffmpeg -hide_banner -encoders | grep dcx            # lists dcx, dcxv and dcxa
bash ../test/ci_test.sh .                             # video and depth tests: 28 PASS
bash ../test/ci_test_audio.sh .                       # audio tests: 18 PASS
```

`--enable-gpl` is needed because these codecs are under the GPL. The full build keeps all of FFmpeg's own codecs, so the dcx family works next to H.264, AV1, FFV1 and the rest.

## macOS

```bash
brew install nasm pkg-config sdl2 python
git clone https://github.com/sofffik/ffmpeg-dcx.git && cd ffmpeg-dcx
git clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
python3 apply.py ffmpeg
cd ffmpeg && ./configure --enable-gpl --extra-cflags=-ffp-contract=off && make -j"$(sysctl -n hw.ncpu)"
```

## Windows

Easiest with Docker Desktop, from a Git Bash or PowerShell prompt in the cloned folder:

```bash
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build_win.sh          # -> out-win/ffmpeg.exe, ffprobe.exe
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build_ffplay_win.sh   # -> out-win/ffplay.new.exe
docker run --rm -v "$(pwd):/src" alpine:3.20 sh /src/local_build.sh              # Linux build + the tests
```

These builds hold only the formats the tests need (mov/mp4, y4m, raw). For a full Windows build use MSYS2 with the
Linux steps.

**Keep `-ffp-contract=off`.** Encoder and decoder must do the same floating-point arithmetic on every machine, and a
fused multiply-add rounds differently. dcxa also switches fusion off in its own source and refuses to run if a build
fused it anyway. Files are byte-identical on x86-64 and ARM64.
