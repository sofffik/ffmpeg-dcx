# Fair comparison, 2026-12-23

Run 51424507180 of `sofffik/video-bench-runner`, GitHub-hosted Linux machines, ffmpeg-dcx at acf45b0, FFmpeg 7.1 with libx264 and libx265 of Ubuntu 24.04.

- `workflow.yml`, `run.sh`, `summarize.py`, `decbench.c`, `get_clip.py`: the video part. `depth.py`: the depth part.
- `PREDICTIONS.md`: written before the run. `raw/`: the complete outputs. `python docs/make_charts.py` prints the tables from them.

## Predictions against results (sizes above dcxv bitstream 3)

| | predicted | measured | |
|---|---|---|---|
| FFV1, `-g 250` | +8 to +12 % | +5.1 to +5.2 % | wrong: FFV1 gained more from a long GOP than expected |
| x265 veryslow | +7 to +10 % | +7.2 % | right |
| x264 veryslow | +4 to +7 % | +5.9 % | right |
| OpenEXR ZIP and PIZ | +30 to +150 % | +178 %, +151 % | wrong, dcx did better |
| TIFF float with zstd | +5 to +20 % | +34.7 % | wrong, dcx did better |
| JPEG XL effort 9 | within 5 % | +9.8 % | wrong, dcx did better |
