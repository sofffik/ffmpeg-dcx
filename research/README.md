# research

How dcx and dcxv were developed and measured. Every test had its pass bar written down (PREREG.md, hashed) before scoring.

| folder | what |
| --- | --- |
| `dcx8lab/` | experimental 8-bit colour coder (`lab.c`), pre-registration, results: FFV1-style contexts, count-based rates, learned priors, previous-frame blocks, motion search, keyframe distance |
| `bbb/` | Big Buck Bunny runs (360p and full 1080p film) and their results |

Data (not in git): Big Buck Bunny lossless y4m from https://media.xiph.org/video/derf/ ((c) Blender Foundation, CC-BY 3.0).
Clips used by `lab.c`: 240 frames each from 120 s (tune), 60 s and 400 s (held-out), 250 s (training priors), 360p.

Build the lab: `cc -O2 -std=c11 -ffp-contract=off -o lab lab.c` (needs `../../dcx/dcx_core.h`; adjust the include path).
