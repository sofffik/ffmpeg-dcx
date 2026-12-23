# Examples

Every script packs a file, unpacks it and compares every sample. It ends with `EXACT`, or with an error and exit code 1.

| Script | Goal | Run |
|---|---|---|
| [`video_roundtrip.sh`](video_roundtrip.sh) | Store a video without loss and prove it | `bash examples/video_roundtrip.sh test/bbb12.y4m film.mp4` |
| [`audio_roundtrip.sh`](audio_roundtrip.sh) | Store a 16-, 24- or 32-bit WAV without loss and prove it | `bash examples/audio_roundtrip.sh song.wav song.mp4` |
| [`depth_numpy.py`](depth_numpy.py) | Store float32 depth maps from NumPy, without FFmpeg | `python examples/depth_numpy.py` |

The first two use `./ffmpeg/ffmpeg`, built by `./rebuild.sh`; set `FFMPEG=/path/to/ffmpeg` for another build. The third needs the
[Python package](../python/README.md). The first one takes about a second on the test clip.
