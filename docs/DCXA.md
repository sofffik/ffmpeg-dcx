# dcxa: lossless audio in FFmpeg

dcxa stores PCM audio without loss: 16-bit, 24-bit and 32-bit integer samples, 1 to 64 channels, as an FFmpeg
encoder and decoder (codec name `dcxa`, tag `dcxa` in MP4 and MOV, sample-exact seeking). Copyright (c) 2026
Sofia Budman; licence as for the rest of this repository (`LICENSE.md`).

This page says what it is, how to use it, what was measured, and where it loses. Numbers carry the machine and
the file they come from. NUMBERS-PENDING marks the tables that wait for the server run "audio bench 4".

## In one paragraph

A linear predictor guesses each sample from the samples before it. dcxa learns that predictor backwards, from
audio the decoder has already rebuilt, and re-learns it every 64 samples, so no predictor coefficients are stored
in the file. A short adaptive filter refines the guess, stereo is coded as mid and side with a link from the first
channel to the second, and the remaining error goes through an adaptive entropy coder. The price of this design
is decode speed: the decoder repeats all the learning the encoder did. It pays on material with structure, most
of all on separated stems.

## Use

```
ffmpeg -i in.wav -c:a dcxa out.mp4                          # bitstream version 3 (the default since 2026-12-03)
ffmpeg -i in.wav -c:a dcxa -dcxa_version 2 out.mp4          # version 2: also read by dcxa decoders built before version 3
ffmpeg -i stem.wav -c:a dcxa -repeat 1 out.mp4              # stems and loops: the repeat stage
ffmpeg -i out.mp4 back.wav                                  # decode; add -c:a pcm_s24le for 24-bit
```

| option | default | meaning |
|---|---|---|
| `-dcxa_version` | 3 | bitstream version: 3, or 2 for decoders built before version 3 |
| `-order` | 12 | predictor order (24 or 32: smaller files, slower) |
| `-short_taps` | 32 | taps of the short adaptive filter |
| `-long_taps` | 0 | taps of the long adaptive filter (256: smallest files, much slower) |
| `-refresh` | 64 | samples between predictor solves |
| `-mid_side` | 1 | stereo as mid/side (16-bit and 24-bit stereo) |
| `-ridge` | 100 | version 3: absolute floor on the diagonal of the predictor solve |
| `-repeat` | 0 | version 3: repeat stage (see below) |
| `-frame_size` | 131072 | samples per packet; 1048576 with `-repeat 1`; at most 1048576 |

Every packet is self-contained, so packets decode on separate cores (FFmpeg frame threads) and every packet is a
seek point.

## Guarantees

- Bit-exact. Every benchmark run compares the decoded samples with the source; the tests `test/ci_test_audio.sh`
  (A1 to A17) check round trips for 16, 24 and 32 bits, 1, 2 and 6 channels, 1 and 8 threads.
- The same bytes on every machine. The codec uses floating point, so the source switches fused multiply-add off
  and refuses to run in a build that fused anyway. Version-3 packets have one hash on x86-64 Linux (gcc), Windows
  (mingw) and ARM64 (emulated), with SSE2, AVX2 and plain scalar code; the repeat-stage search uses no library
  sine or logarithm for the same reason.
- Old files keep decoding. `test/dcxa_v2.mp4` was written before version 3 existed; test A4 decodes it, and test
  A3 checks that the version-2 encoder still writes the same bytes as before.
- Damaged files are refused or decoded without a crash (test A15, eight damaged places; this is a small test,
  not a fuzzing campaign).

## Bitstream version 3

Version 3 is the default since 2026-12-03 (decided by the author). A decoder built before it rejects version-3
files; `-dcxa_version 2` writes the old format, and every version-2 file still decodes. What changed:

1. **Coder.** 64-bit rANS instead of a range coder: the decoder has no division. Scale and context are integers.
   Same model, so the size is the same within 0.01 %.
2. **Predictor arithmetic** re-ordered so that less work sits between one sample and the next; loops written two
   or four doubles at a time. Same model as version 2.
3. **Ridge floor.** The predictor is solved with `1e-9 x mean diagonal + ridge` added to the diagonal. Version 2
   had only the relative term. That term vanishes when a packet starts with exact digital silence and the signal
   then enters quietly a few samples before a solve: the weights explode, and the file grows (version 2 stays
   lossless there, it only spends bits). The same happens on sensor series with spikes or sentinel values.
4. **Decoder check.** A packet is rejected only when a rebuilt sample leaves the 32-bit range.
5. **Repeat stage** (`-repeat 1`). For each block of 4096 samples the encoder looks for an earlier place in the
   same packet that resembles it (a beat or a bar back) and predicts the block's residual from the residual there
   with three gains. A block uses the stage only when the coded-size estimate, with the side information, comes
   out smaller. The encoder becomes several times slower; the decoder barely changes.
6. On x86-64 the build holds two copies of the predictor (SSE2 and AVX2) and picks one at run time; both give the
   same bytes. (NUMBERS-PENDING: kept only if the server run shows 5 % or more.)

Packet layout: 1 byte flags (bit 0 keyframe, always set; bit 1 mid/side), the header, 4 bytes samples per
channel, then per channel two length-prefixed streams (coder bytes, raw bits). Version-3 header, 28 bytes:
`D X A 3`, bits, shift, order, short taps, refresh (2 bytes), long taps (2), forgetting factor, two filter rates
(4 bytes each, value x 10^6), ridge (2), flags (bit 1 = repeat stage; other bits must be 0), one zero byte.

## Measured

NUMBERS-PENDING

## Where dcxa loses, or is unproven

NUMBERS-PENDING

## Files

| what | where |
|---|---|
| version 2 core | `dcx/dcxaudio_core.h` |
| version 3 core, predictor template, repeat-stage search | `dcx/dcxaudio3_core.h`, `dcx/dcxaudio3_pred.h`, `dcx/dcxaudio3_repeat.h` |
| FFmpeg encoder, decoder, channel pipeline | `dcx/dcxaenc.c`, `dcx/dcxadec.c`, `dcx/dcxaudio_mt.h` |
| tests | `test/ci_test_audio.sh`; build with the audio parts: `local_build_audio.sh` |
| core check without FFmpeg | `research/dcxa/dxa3_check.c` |
| benchmark script and launcher, raw results | `research/dcxa/server/`, `research/dcxa/results/` |
