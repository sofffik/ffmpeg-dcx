# ffmpeg-dcx: lossless depth, video and audio compression for Python

Lossless compression of 32-bit float depth frames (dcx), 8/10-bit video (dcxv) and 16/24/32-bit audio (dcxa) from NumPy, by Sofia Budman.
Dual-licensed: GPL-2.0-or-later or a commercial license from the author (see `LICENSE.md` in the repository).

## Install (from the repository)

```bash
cd python
python build_lib.py        # builds the C library into dcx/_lib (needs a C compiler; `pip install ziglang` works)
pip install .
```

## Depth

```python
import dcx
blob = dcx.encode_depth(depth)                 # 2-D float32 -> bytes, bit-exact
depth2 = dcx.decode_depth(blob, width, height)
dcx.save_depth("clip.dcx", frames)             # same .dcx format as the command-line tool
frames = list(dcx.load_depth("clip.dcx"))
```

## Video

```python
enc = dcx.VideoEncoder(1920, 1080, "yuv420p10", gop=250, slices=8)   # also yuv420p, yuv422p(10), yuv444p(10), gray(10)
packet, keyframe = enc.encode(y, u, v)         # uint8 planes for 8-bit formats, uint16 for 10-bit
dec = dcx.VideoDecoder(1920, 1080)            # threads=0 (default): the slices of a frame decode in parallel
y2, u2, v2 = dec.decode(packet)
```

Packets are byte-identical to `ffmpeg -c:v dcxv -g <gop> -slices <slices>` (tested), so the same data can be
written to .mp4 with the FFmpeg build. `save_video` / `load_video` store packets in a simple `.dcxv` stream file.

Decoding uses one thread per slice (up to one per CPU; `threads=1` for the calling thread only). A stream with 8
slices decodes about 5x faster than on one thread (1080p, 12-thread laptop); the decoded frames are the same for any
thread count. The encoder's default is 12 slices (4 before 1.3), so a stream can use up to 12 decoding threads.

## Audio

Integer PCM, 1 to 64 channels, any sample rate. No FFmpeg is needed.

```python
dcx.save_audio("take.mp4", pcm, 48000)         # (samples,) or (samples, channels), int16 or int32
pcm2, rate = dcx.load_audio("take.mp4")        # the same array, bit for bit
dcx.audio_info("take.mp4")                     # AudioInfo(sample_rate, channels, bits, samples)
```

| your audio | pass | you get back |
|---|---|---|
| 16-bit | int16 | int16 |
| 24-bit | int32 with the value in the upper 24 bits (low 8 bits zero), as `soundfile`, `scipy.io.wavfile` and FFmpeg's s32 give it | the same |
| 32-bit | int32 | int32 |

For int32 arrays the width is chosen from the data: 24 bits if the low 8 bits of every sample are zero, else 32; `bits=24` or `bits=32` sets it.
24-bit values that sit in the low end of the int32 (-8388608 .. 8388607) must be shifted first: `pcm << 8`. Floating-point audio is refused:
dcxa stores integers only.

The files are ordinary MP4 with a `dcxa` track. FFmpeg with the dcx patch decodes them (`ffmpeg -i take.mp4 -c:a pcm_s24le take.wav`; name the
format, or FFmpeg writes 16-bit), and `load_audio` reads what `ffmpeg -c:a dcxa` writes to .mp4 and .mov, also next to a video track and after
`-ss ... -c copy`. Fragmented MP4 is not read. Other players do not know the codec.

Options are those of the FFmpeg encoder, with the same defaults, and the packets are byte-identical to it (tested):
`dcx.save_audio(path, pcm, rate, repeat=True)` for loops and separated stems (smaller, much slower to encode), `order=32, long_taps=256` for
the smallest files (much slower both ways), `version=2` for decoders built before bitstream 3. Packets of 131072 samples are coded in parallel
(`threads=0`: one per CPU); the file is the same for any thread count. One packet on its own:

```python
packet = dcx.encode_audio(pcm[:131072])        # the channel count is not stored in a packet
block = dcx.decode_audio(packet, channels=2)
```

Sizes and speeds against FLAC, WavPack and Monkey's Audio, with the losses: [docs/DCXA.md](https://github.com/sofffik/ffmpeg-dcx/blob/main/docs/DCXA.md)
(measured through FFmpeg).

Damaged files raise `dcx.DcxError` in the cases tested, but the decoders are not fuzzed, and a damaged file can also decode to wrong samples
without an error: keep a checksum of what you need to trust.

Tests: `python tests/test_dcx.py` and `python tests/test_dcxa.py` (round trips, and packets compared with the FFmpeg build if one is found).
