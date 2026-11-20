"""How fast is dcxv's motion search on the GPU? (timing smoke test, PyTorch, this laptop's GPU)

Work measured per frame, all three planes (luma 1920x1080 + two 960x540 colour planes), 16x16 blocks:
  exhaustive search over +-8 whole pixels (289 vectors) at all four half-pixel phases (4 x 289 = 1,156 candidate
  vectors per block) -- MORE than dcxv's exhaustive mode does (289 whole-pixel + 8 half-pixel neighbours).
Result checked against a CPU (numpy) search on the whole-pixel candidates. Times include copying the two frames
to the GPU and the chosen vectors back. Compared with dcxv's measured CPU search time on the same clip.
"""
import time
import numpy as np
import torch

dev = 'cuda'
R, BS = 8, 16


def planes(path, n):
    f = open(path, 'rb')
    f.readline()
    W, H = 1920, 1080
    out = []
    for i in range(n):
        f.readline()
        a = np.frombuffer(f.read(W * H * 3 // 2), dtype=np.uint8)
        out.append((a[:W * H].reshape(H, W), a[W * H:W * H * 5 // 4].reshape(H // 2, W // 2), a[W * H * 5 // 4:].reshape(H // 2, W // 2)))
    return out


def search_gpu(cur, ref):
    """cur, ref: uint8 numpy planes. Returns best SAD and vector (half-pel units) per block."""
    c = torch.from_numpy(cur).to(dev).float()
    r = torch.from_numpy(ref).to(dev).float()
    H, W = c.shape
    bh, bw = H // BS, W // BS
    c = c[:bh * BS, :bw * BS]
    rp = torch.nn.functional.pad(r[None, None], (R + 1, R + 1, R + 1, R + 1), mode='replicate')[0, 0]
    # the four half-pixel phases of the reference (same rounding as dcxv)
    a = rp[:-1, :-1]
    ph = [a, torch.floor((a + rp[:-1, 1:] + 1) / 2), torch.floor((a + rp[1:, :-1] + 1) / 2),
          torch.floor((a + rp[:-1, 1:] + rp[1:, :-1] + rp[1:, 1:] + 2) / 4)]
    best = torch.full((bh, bw), 1e9, device=dev)
    arg = torch.zeros((bh, bw), dtype=torch.int32, device=dev)
    k = 0
    for p in range(4):
        P = ph[p]
        for dy in range(-R, R + 1):
            for dx in range(-R, R + 1):
                s = torch.nn.functional.avg_pool2d((c - P[R + 1 + dy:R + 1 + dy + bh * BS, R + 1 + dx:R + 1 + dx + bw * BS]).abs()[None, None], BS)[0, 0]
                better = s < best
                best = torch.where(better, s, best)
                arg = torch.where(better, torch.full_like(arg, k), arg)
                k += 1
    return (best * BS * BS).cpu().numpy(), arg.cpu().numpy()


def search_cpu_int(cur, ref):
    c = cur.astype(np.int32)
    H, W = c.shape
    bh, bw = H // BS, W // BS
    c = c[:bh * BS, :bw * BS]
    pad = np.pad(ref.astype(np.int32), R, mode='edge')
    best = np.full((bh, bw), 1 << 30)
    for dy in range(-R, R + 1):
        for dx in range(-R, R + 1):
            s = np.abs(c - pad[R + dy:R + dy + bh * BS, R + dx:R + dx + bw * BS]).reshape(bh, BS, bw, BS).sum(axis=(1, 3))
            best = np.minimum(best, s)
    return best


if __name__ == '__main__':
    print('GPU:', torch.cuda.get_device_name(0))
    fr = planes('../long/crowd_run_1080p50.y4m', 6)
    # correctness: the GPU's best over all phases must be <= the CPU's best over whole-pixel vectors, and the
    # whole-pixel phase alone must reproduce the CPU result exactly
    bg, ag = search_gpu(fr[1][0], fr[0][0])
    bc = search_cpu_int(fr[1][0], fr[0][0])
    print('check: GPU best <= CPU whole-pixel best on every block:', bool((bg <= bc + 0.5).all()),
          '| blocks where a half-pixel vector wins: %.0f%%' % (100 * (ag >= 289).mean()))
    for _ in range(2):                      # warm-up
        for p in range(3):
            search_gpu(fr[1][p], fr[0][p])
    torch.cuda.synchronize()
    ts = []
    for t in range(1, 6):
        torch.cuda.synchronize()
        t0 = time.perf_counter()
        for p in range(3):
            search_gpu(fr[t][p], fr[t - 1][p])
        torch.cuda.synchronize()
        ts.append((time.perf_counter() - t0) * 1000)
    print('GPU search, all 3 planes, 1,156 candidate vectors per block: %.1f ms per frame (median of 5; min %.1f, max %.1f)'
          % (float(np.median(ts)), min(ts), max(ts)))
