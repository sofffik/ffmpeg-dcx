# dcxa: lossless audio in FFmpeg

dcxa stores PCM audio without loss: 16-bit, 24-bit and 32-bit integer samples, 1 to 64 channels, as an FFmpeg
encoder and decoder (codec name `dcxa`, tag `dcxa` in MP4 and MOV, sample-exact seeking). Copyright (c) 2026
Sofia Budman; licence as for the rest of this repository (`LICENSE.md`).

This page says what it is, how to use it, what was measured, and where it loses. Numbers carry the machine and
the file they come from.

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
ffmpeg -i out.mp4 -c:a pcm_s16le back.wav                   # decode 16-bit; for 24-bit pcm_s24le, or bits are lost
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

## Without FFmpeg

From libdcx 1.6.0 the Python package (`python/README.md`) and the C library (`lib/dcx.h`, `dcxa_encode` / `dcxa_decode`) code the same packets on
the same core headers. The library codes one packet on the calling thread; the Python package runs packets on separate threads and reads and
writes the MP4 itself.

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
   same bytes. On a server the AVX2 copy decodes 9 % faster (below).

Packet layout: 1 byte flags (bit 0 keyframe, always set; bit 1 mid/side), the header, 4 bytes samples per
channel, then per channel two length-prefixed streams (coder bytes, raw bits). Version-3 header, 28 bytes:
`D X A 3`, bits, shift, order, short taps, refresh (2 bytes), long taps (2), forgetting factor, two filter rates
(4 bytes each, value x 10^6), ridge (2), flags (bit 1 = repeat stage; other bits must be 0), one zero byte.

## Measured

Machine: GitHub Windows runner, Intel Xeon Platinum 8573C, 4 logical CPUs, Windows Server 2025, 2026-12-03 ("audio
bench 4"; raw output `research/dcxa/results/bench4.txt`, per-file comparisons `bench4_summary.txt`). Data: the 16
MUSDB18-HQ songs used before (3,471 s of 16-bit stereo at 44.1 kHz, fetched from the public archive, identical to the
earlier copies) and their 64 separated stems (bass, drums, other, vocals). Every encoder and decoder runs as a whole
command-line process that reads and writes files: `ffmpeg` for dcxa, the official tools for the others (FLAC 1.5.0,
WavPack 5.9.0, Monkey's Audio installer from monkeysaudio.com). Every decode was compared with the source samples:
0 mismatches in 1,536 runs. Speed is seconds of audio per second, summed over the files; dcxa on one thread unless
stated. One run on one shared cloud machine: speeds can move by about 10 % between runs; sizes are exact.

### 16 mixes

| coder | size vs dcxa v3 | smaller than dcxa v3 on | encode | decode |
|---|---|---|---|---|
| **dcxa v3** (default) | 340.45 MB | - | 134x | 167x |
| dcxa v3, all 4 threads | same | - | 297x | 334x |
| dcxa v3 `-repeat 1` | -0.58 % | - | 10x | 161x |
| dcxa v3 `-order 32 -long_taps 256` | -0.50 % | - | 39x | 40x |
| dcxa v2 (old format) | +0.01 % | 0 / 16 | 117x | 124x |
| FLAC -5 | +3.82 % | 0 / 16 | 623x | 801x |
| FLAC -8 | +2.97 % | 0 / 16 | 246x | 760x |
| WavPack default | +3.05 % | 0 / 16 | 396x | 848x |
| WavPack -hh | +1.52 % | 0 / 16 | 204x | 477x |
| WavPack -hhx4 | +1.20 % | 0 / 16 | 17x | 490x |
| Monkey's Audio normal | +0.58 % | 0 / 16 | 217x | 211x |
| Monkey's Audio high | +0.08 % | 6 / 16 | 230x | 223x |
| **Monkey's Audio extra high** | **-0.77 %** | **14 / 16** | 165x | 161x |
| **Monkey's Audio insane** | **-0.98 %** | **15 / 16** | 80x | 81x |

### 64 stems

| coder | all stems vs dcxa v3 | bass | drums | other | vocals | smaller than dcxa v3 on | encode | decode |
|---|---|---|---|---|---|---|---|---|
| **dcxa v3** (default) | 767.54 MB | 77.56 MB | 272.03 MB | 228.74 MB | 189.21 MB | - | 143x | 169x |
| **dcxa v3 `-repeat 1`** | **-3.20 %** | -1.57 % | **-5.43 %** | -3.41 % | -0.42 % | - | 10x | 139x |
| FLAC -8 | +6.00 % | +23.94 % | +3.74 % | +3.90 % | +4.44 % | 0 / 64 | 276x | 866x |
| WavPack -hh | +7.07 % | +38.37 % | +2.48 % | +4.04 % | +4.52 % | 0 / 64 | 228x | 519x |
| Monkey's Audio high | +3.36 % | +18.52 % | +1.75 % | +1.12 % | +2.18 % | 3 / 64 | 265x | 252x |
| Monkey's Audio extra high | +2.88 % | +21.14 % | +1.08 % | -0.73 % | +2.36 % | 15 / 64 | 186x | 179x |
| Monkey's Audio insane | +4.21 % | +25.40 % | +1.82 % | -1.65 % | +6.04 % | 14 / 64 | 85x | 87x |

With `-repeat 1` dcxa is smaller than FLAC -8 by 8.68 % and than WavPack -hh by 9.60 % over all 64 stems, and
smaller than both on every stem. Against Monkey's Audio extra high it is 5.91 % smaller and loses on 8 of 64 stems.

### Version 3 against version 2 (same machine)

| | mixes | stems |
|---|---|---|
| size | -0.01 % | -0.09 % (bass -0.32 %: the ridge floor) |
| decode, one thread | 124x -> 167x (1.35x) | 117x -> 169x (1.44x) |
| encode, one thread | 117x -> 134x | 113x -> 143x |
| decode, all 4 threads | 260x -> 334x | 254x -> 333x |

### Decisions made with these numbers

- **The faster design was not built.** The bar was 1.3x the decode speed of version 3 inside FFmpeg for at most
  +0.5 % size. The lab version of that design ("dxa4": solve every 256 samples, contexts frozen per block of 8)
  decoded 324x against 256x for the lab version-3 core on this machine, both in memory: 1.27x for +0.48 %, under
  the bar before FFmpeg's own costs are added. Its largest part alone inside FFmpeg (`-refresh 256`) gave 1.11x
  for +0.31 % (mixes).
- **AVX2.** A build compiled entirely with `-mavx2` decoded version 3 at 186x against 167x (+11 %). The
  usual build with the AVX2 copy of the predictor chosen at run time (what FFmpeg now ships) was then measured
  against the plain SSE2 build on 6 songs, 3 alternating rounds, on another runner (AMD EPYC 7763, "audio bench 5",
  `research/dcxa/results/bench5.txt`): decode +9.0 % (148x -> 161x; faster in 17 of 18 song-rounds), encode +13 %;
  the whole `-mavx2` build +12.9 %. Prediction before that run: +7 to +11 %; bar: 5 %. Kept.
- **Ridge floor 100.** On the three stems where version 2 blew up after silence it saves 0.26-0.38 % at the default
  setting and 2.0-8.2 % at the heaviest; on an air-quality sensor series (13 channels with sentinel values) the
  heaviest setting goes from 28.2 to 9.7 bits per value (laptop, `research/dcxa/dxa3_check.c`; sizes are exact).

## Where dcxa loses, or is unproven

- **Finished mixes: Monkey's Audio extra high is 0.77 % smaller** and insane 0.98 % smaller, on 14 and 15 of 16
  songs. Extra high also decodes about as fast as dcxa (161x against 167x). No dcxa setting measured closes this:
  `-repeat 1` leaves dcxa 0.18 % behind extra high, and order 32 with a 256-tap filter 0.26 % behind at a quarter of
  the speed.
- **Decode is 4.5-5x slower than FLAC and WavPack** on one thread (167x against 760-850x). On all four cores dcxa
  reaches 334x. The design re-learns the predictor in the decoder; the faster lab design did not reach its bar.
- **Encode with `-repeat 1` is slow**: 10x real time on one thread, 24x on four.
- **"Other" stems without `-repeat 1`**: Monkey's Audio extra high and insane are 0.73 % and 1.65 % smaller in total.
- **The repeat stage saves less than the lab figure on most songs.** On the four stems of the one song the lab used,
  the C stage reproduces the lab's size within 0.2 % (drums 7.894 against 7.884 bits per sample, laptop, exact).
  Over 16 songs it saves 5.4 % on drums, not 8-9 %: the lab number came from one song with strong loops.
- **On a perfectly periodic, very quiet synthetic signal** the ridge floor makes the heaviest setting up to 19 %
  larger than version 2 (a few kilobytes on test files; not seen on real audio).
- **Not measured**: OptimFROG (its site timed out from the runner and fails certificate checks from the laptop) and
  TAK (its https site fails the TLS handshake; the checks were not bypassed). MPEG-4 ALS. Size on 24-bit or
  high-sample-rate music (24-bit is tested for exactness only). Speed on any machine other than this runner.

## Files

| what | where |
|---|---|
| version 2 core | `dcx/dcxaudio_core.h` |
| library without FFmpeg; Python module and its test | `lib/dcxa.c`; `python/dcx/audio.py`, `python/tests/test_dcxa.py` |
| version 3 core, predictor template, repeat-stage search | `dcx/dcxaudio3_core.h`, `dcx/dcxaudio3_pred.h`, `dcx/dcxaudio3_repeat.h` |
| FFmpeg encoder, decoder, channel pipeline | `dcx/dcxaenc.c`, `dcx/dcxadec.c`, `dcx/dcxaudio_mt.h` |
| tests | `test/ci_test_audio.sh`; build with the audio parts: `local_build_audio.sh` |
| core check without FFmpeg | `research/dcxa/dxa3_check.c` |
| benchmark script and launcher, raw results | `research/dcxa/server/`, `research/dcxa/results/` |
