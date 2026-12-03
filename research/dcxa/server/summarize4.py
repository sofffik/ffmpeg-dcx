"""Per-file comparisons from the RES lines of results/bench4.txt (audio bench 4).
usage: python -I summarize4.py results/bench4.txt > results/bench4_summary.txt
For each group (mixes, each stem type, all stems) and each dcxa row: total size against each competitor, and on how
many files dcxa is smaller. Speeds: seconds of audio per second of whole-process time, summed over the files."""
import sys
from collections import defaultdict

rows = defaultdict(dict)          # (group, label) -> song -> (size, enc_s, dec_s, ok, sec)
for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
    p = line.rstrip("\n").split("\t")
    if p[0] != "RES" or len(p) < 9:
        continue
    if len(p) == 9:
        _, g, song, label, size, te, td, ok, sec = p
    else:
        continue
    rows[(g, label)][song] = (int(size), float(te), float(td), ok == "lossless", float(sec))

DCXA = ["dcxa v2 ffmpeg 1 thread", "dcxa v3 ffmpeg 1 thread", "dcxa v3 repeat ffmpeg 1 thread", "dcxa v3 order 32 long 256 ffmpeg 1 thread"]
COMP = ["FLAC -5", "FLAC -8", "WavPack default", "WavPack -h", "WavPack -hh", "WavPack -hhx4", "Monkey's Audio normal (-c2000)",
        "Monkey's Audio high (-c3000)", "Monkey's Audio extra high (-c4000)", "Monkey's Audio insane (-c5000)"]
groups = sorted({g for g, _ in rows}, key=lambda g: (g != "mix", g))
bad = sum(1 for d in rows.values() for v in d.values() if not v[3])
print(f"files with a decode that did not match the source: {bad}")
for g in groups + ["stems"]:
    sel = (lambda gg: gg.startswith("stem.")) if g == "stems" else (lambda gg, g=g: gg == g)
    def coll(label):
        out = {}
        for (gg, lab), d in rows.items():
            if lab == label and sel(gg):
                for s, v in d.items():
                    out[(gg, s)] = v
        return out
    print(f"\n== {g}")
    for dl in DCXA:
        D = coll(dl)
        if not D:
            continue
        sec = sum(v[4] for v in D.values())
        print(f"{dl}: {len(D)} files, {sum(v[0] for v in D.values()) / 1e6:.2f} MB, encode {sec / sum(v[1] for v in D.values()):.0f}x, decode {sec / sum(v[2] for v in D.values()):.0f}x")
        for cl in COMP:
            Cc = coll(cl)
            keys = [k for k in D if k in Cc]
            if not keys:
                continue
            a = sum(D[k][0] for k in keys); b = sum(Cc[k][0] for k in keys)
            wins = sum(D[k][0] < Cc[k][0] for k in keys)
            csec = sum(Cc[k][4] for k in keys)
            print(f"   vs {cl:36s} dcxa {100 * (a / b - 1):+6.2f} % in total, smaller on {wins:2d}/{len(keys)}"
                  f" | {cl} encode {csec / sum(Cc[k][1] for k in keys):5.0f}x decode {csec / sum(Cc[k][2] for k in keys):5.0f}x")
