Measured again on 2026-12-23, because three comparisons were not fair or not public: FFV1 had run with `-g 1`, x265 only with the preset
medium, and dcx had only been measured on private frames. Predictions, written before the run (sizes against dcxv bitstream 3, 14 clips):
FFV1 `-g 250` +8 to +12 %; x265 veryslow +7 to +10 %; x264 veryslow +4 to +7 % (as before). dcx on the depth maps of MPI Sintel:
OpenEXR ZIP and PIZ 30-150 % bigger, TIFF float with zstd 5-20 % bigger, JPEG XL effort 9 within 5 %.
