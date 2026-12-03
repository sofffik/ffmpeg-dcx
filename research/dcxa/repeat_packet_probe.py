"""Repeat stage: how much of the lab gain survives when the lag must stay inside one self-contained packet, and
when the coarse search runs on a more strongly decimated signal.
The lab search (labs/audiolab/src/longparams.py, mode long) looked back 0.2-30 s in one endless stream. FFmpeg
packets are self-contained, so a block may only use lags that stay inside its packet.
usage: python -I repeat_packet_probe.py e3.i32 x.i32 T C
  e3.i32: residuals before the repeat stage, x.i32: the samples (both T x C int32)
Prints, per variant, the estimated saving in bits: sum over blocks of
  [sum log2(1+2|e|) - sum log2(1+2|e - prediction|) - 45 bits of side information], blocks with a loss switched off,
as a share of sum log2(1+2|e|) over the file. This is the lab's coded-cost proxy, not a coded size.
Copyright (c) 2026 Sofia Budman."""
import sys, time
import numpy as np

e3f, xf, T, C = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
E = np.fromfile(e3f, '<i4').reshape(T, C).astype(np.float64)
X = np.fromfile(xf, '<i4').reshape(T, C).astype(np.float64)
B, SR, WIN, COST = 4096, 44100, 30, 45
PACKETS = [0, 1 << 20, 1 << 19, 1 << 17]            # 0 = one endless stream (the lab case)
VARIANTS = [(4, 8, 6), (16, 8, 12), (16, 4, 12)]    # (decimation, candidates kept, refine radius)


def cost(v):
    return float(np.log2(1 + 2 * np.abs(v)).sum())


def fit(e, s, n, L):
    m = s - L
    F = np.stack([e[m - 1:m - 1 + n], e[m:m + n], e[m + 1:m + 1 + n]], 1)
    eb = e[s:s + n]
    g = np.linalg.lstsq(F, eb, rcond=None)[0]
    gq = np.clip(np.round(g * 64), -127, 127).astype(np.int64)
    pred = np.floor((F.astype(np.int64) @ gq + 32) / 64)
    return cost(eb - pred)


nb = (T + B - 1) // B
base = 0.0
save = {(v, p): 0.0 for v in range(len(VARIANTS)) for p in PACKETS}
used = {k: 0 for k in save}
t0 = time.time()
for c in range(C):
    e = E[:, c]; x = X[:, c]
    base += cost(e)
    for vi, (DEC, NC, RAD) in enumerate(VARIANTS):
        xd = x[:len(x) // DEC * DEC].reshape(-1, DEC).mean(1)
        for bi in range(nb):
            s = bi * B; t1 = min(T, s + B); n = t1 - s
            if n < 256 or s < int(0.2 * SR) + B:
                continue
            bs, bl = s // DEC, n // DEC
            lo = max(0, bs - WIN * SR // DEC); past = xd[lo:bs]; q = xd[bs:bs + bl]
            if len(past) < 2 * bl or len(q) != bl:
                continue
            nf = 1 << int(np.ceil(np.log2(len(past) + bl)))
            cc = np.fft.irfft(np.fft.rfft(past, nf) * np.conj(np.fft.rfft(q, nf)), nf)[:len(past) - bl + 1]
            cs = np.concatenate([[0], np.cumsum(past ** 2)]); en = cs[bl:] - cs[:-bl] + 1e-9
            score = cc / np.sqrt(en * (q @ q + 1e-9))
            eb_cost = cost(e[s:t1])
            order = np.argsort(-score)
            cache = {}
            for P in PACKETS:
                pstart = (s // P) * P if P else 0
                # candidates must start inside the packet: decimated start index >= (pstart + RAD + 2) / DEC
                okm = (lo + order) * DEC - RAD - 1 >= pstart
                cands = order[okm][:NC]
                best = None
                for cnd in cands:
                    st0 = (lo + int(cnd)) * DEC
                    for d in range(-RAD, RAD + 1):
                        m = st0 + d; L = s - m
                        if m - 1 >= pstart and m + n + 1 <= s and L < (1 << 20):
                            if L not in cache:
                                cache[L] = fit(e, s, n, L)
                            if best is None or cache[L] < best:
                                best = cache[L]
                if best is not None and eb_cost - best - COST > 0:
                    save[(vi, P)] += eb_cost - best - COST; used[(vi, P)] += 1
        print(f"# channel {c} variant {VARIANTS[vi]} done, {time.time() - t0:.0f} s", flush=True)
for vi, v in enumerate(VARIANTS):
    for P in PACKETS:
        k = (vi, P)
        print(f"decimation {v[0]:2d} keep {v[1]} refine +-{v[2]:2d} | packet {P if P else 'endless':>8} | "
              f"blocks used {used[k]}/{nb * C} | saving {100 * save[k] / base:.2f} % of the estimated bits")
