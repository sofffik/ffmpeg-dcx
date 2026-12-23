"""Download the first N frames of a y4m by HTTP range request, streamed to disk, then cut to whole frames.
Never holds more than one 4 MB chunk in memory, and stops reading at the byte cap even if the server ignores the range.
usage: python get_clip.py <url> <out.y4m> <frames>"""
import os, sys, time, urllib.request

url, out, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
want = 400 + n * (6 + 1920 * 1080 * 3)          # enough for n frames of 1080p 10-bit 4:2:0
for attempt in range(6):
    try:
        req = urllib.request.Request(url, headers={"Range": "bytes=0-%d" % want, "User-Agent": "bench"})
        got = 0
        with urllib.request.urlopen(req, timeout=120) as r, open(out, "wb") as f:
            while got < want:
                b = r.read(min(1 << 22, want - got))
                if not b: break
                f.write(b); got += len(b)
        break
    except Exception as e:
        print("retry", attempt, e, flush=True); time.sleep(10)
else:
    sys.exit("download failed: " + url)
with open(out, "r+b") as f:
    hdr = f.readline().decode()
    tok = hdr.split()
    W = int([t for t in tok if t.startswith("W")][0][1:]); H = int([t for t in tok if t.startswith("H")][0][1:])
    cs = ([t for t in tok if t.startswith("C")] or ["C420jpeg"])[0]
    bps = 2 if ("p10" in cs or "p12" in cs or "p16" in cs) else 1
    sub = 1.5 if cs.startswith("C420") else 2 if cs.startswith("C422") else 3 if cs.startswith("C444") else 1.5
    fs = int(W * H * sub) * bps
    size = os.path.getsize(out); k = 0; end = f.tell()
    while k < n:
        f.seek(end); line = f.readline()
        if not line.startswith(b"FRAME") or f.tell() + fs > size: break
        end = f.tell() + fs; k += 1
    f.truncate(end)
print(out, hdr.strip(), "frames", k, flush=True)
