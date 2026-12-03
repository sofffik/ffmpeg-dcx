"""Lossless audio benchmark 4 on one machine (GitHub Windows runner): dcxa inside FFmpeg, bitstream versions 2 and 3,
as whole `ffmpeg` processes with file reading and writing, against the official FLAC, WavPack and Monkey's Audio
command-line tools (OptimFROG and TAK if their sites pass certificate checks), on 16 MUSDB18-HQ mixtures and their
64 stems fetched from the public archive by HTTP range requests. Every decode is compared with the source samples.
Also runs the lab cores in memory (shipped, version 3, "dxa4") on the mixes, to relate them to the FFmpeg numbers.
Prints one RES line per run and summaries. Only the standard library and numpy. Downloads are treated as untrusted
data (never imported, only executed as the tools they are, in their own folders)."""
import os, sys, re, json, time, hashlib, subprocess, urllib.request, urllib.parse, struct, zlib, wave, glob, platform

T0 = time.time()
BUDGET = float(os.environ.get("BENCH_BUDGET_S", 205 * 60))          # stop starting optional runs after this
HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.join(HERE, "work"); os.makedirs(WORK, exist_ok=True)
UA = {"User-Agent": "Mozilla/5.0 (benchmark script)"}
GHT = os.environ.pop("GH_TOKEN", None); os.environ.pop("KEY", None)      # not passed on to the downloaded tools

def log(*a):
    print(*a, flush=True)

def left():
    return BUDGET - (time.time() - T0)

# ---------------------------------------------------------------- the 16 songs
SONGS = {
 "amc": ("test/AM Contra - Heart Peripheral/mixture.wav", 9265664, "3beef15999222ea724f6c8abb8a5e772"),
 "atw": ("train/Angela Thomas Wade - Milk Cow Blues/mixture.wav", 9309038, "c39a2add9a6a7d4492f02bdab86b87a5"),
 "blues_vane": ("test/Cristina Vane - So Easy/mixture.wav", 11207306, "52706eae6d4f9732e21ea3b4c0dbb17c"),
 "elechiphop_pr": ("test/PR - Happy Daze/mixture.wav", 7175168, "9a74803bb9fbc235d535f81e412b916e"),
 "elecpop_mckenzie": ("test/Tom McKenzie - Directions/mixture.wav", 7755103, "552e613fc88c45136d9528998f3054e4"),
 "funk_raftmonk": ("test/Raft Monk - Tiring/mixture.wav", 9360028, "ec9bfb37f52a9255387cae88b8a40f9e"),
 "hiphop_lcf": ("test/Little Chicago's Finest - My Own/mixture.wav", 12419072, "3f17d141157df635fc17ef7f017c695e"),
 "indian_kaathaadi": ("test/Sambasevam Shanmugam - Kaathaadi/mixture.wav", 14018484, "e8a53ae635ab8ca74286b7133ab61633"),
 "indie_aljames": ("test/Al James - Schoolboy Facination/mixture.wav", 8843231, "44d770807d7c9ab1a375a5bd0cc32773"),
 "metal_timboz": ("test/Timboz - Pony/mixture.wav", 11159449, "dba4ece6e634942a6ad43ccad856bca6"),
 "moos": ("test/Moosmusic - Big Dummy Shake/mixture.wav", 8769600, "e82921afb3f644e03144b3af19b69839"),
 "pop_zeno": ("test/Zeno - Signs/mixture.wav", 10336331, "3c28b5e99930cda8ab418be5b95d8f99"),
 "pts": ("train/Patrick Talbot - Set Me Free/mixture.wav", 12788212, "35eb53802adff5ae98eb12f4c16699d7"),
 "reggae_delta": ("train/Music Delta - Reggae/mixture.wav", 770104, "b76749c2b6ed044c5363d07430f3bcee"),
 "rock_forkupines": ("test/Forkupines - Semantics/mixture.wav", 12065091, "3fc12aadcc4e8a7ed71331380aa15832"),
 "songwriter_signe": ("test/Signe Jakobsen - What Have You Done To Me/mixture.wav", 7823222, "0d1eda75b2d9b2f3ab50da299362f429"),
}
ZIP_URLS = ["https://zenodo.org/records/3338373/files/musdb18hq.zip",
            "https://zenodo.org/record/3338373/files/musdb18hq.zip?download=1",
            "https://zenodo.org/api/records/3338373/files/musdb18hq.zip/content"]

def http(url, headers=None, tries=4, timeout=180):
    h = dict(UA); h.update(headers or {})
    err = None
    for k in range(tries):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=h), timeout=timeout) as f:
                return f.read(), f.headers, f.geturl()
        except Exception as ex:
            err = ex; time.sleep(3 + 5 * k)
    raise RuntimeError(f"GET {url}: {err}")

def rng(url, a, b):
    d, hd, _ = http(url, {"Range": f"bytes={a}-{b}"})
    if len(d) != b - a + 1:
        raise RuntimeError(f"range {a}-{b} returned {len(d)} bytes (no range support?)")
    return d

def zip_entries(url):
    _, hd, _ = http(url, {"Range": "bytes=0-0"})
    n = int(hd["Content-Range"].split("/")[1])
    tail = rng(url, max(0, n - 70000), n - 1)
    i = tail.rfind(b"PK\x05\x06"); assert i >= 0, "no end record"
    cd_size, cd_off = struct.unpack("<II", tail[i + 12:i + 20])
    j = tail.rfind(b"PK\x06\x07")
    if j >= 0:
        z64 = struct.unpack("<Q", tail[j + 8:j + 16])[0]
        rec = rng(url, z64, z64 + 55); assert rec[:4] == b"PK\x06\x06"
        cd_size, cd_off = struct.unpack("<QQ", rec[40:56])
    assert cd_size < 50_000_000
    cd = rng(url, cd_off, cd_off + cd_size - 1)
    out, p = {}, 0
    while p + 46 <= len(cd) and cd[p:p + 4] == b"PK\x01\x02":
        method, = struct.unpack("<H", cd[p + 10:p + 12])
        csize, usize = struct.unpack("<II", cd[p + 20:p + 28])
        nl, el, cl = struct.unpack("<HHH", cd[p + 28:p + 34])
        off, = struct.unpack("<I", cd[p + 42:p + 46])
        name = cd[p + 46:p + 46 + nl].decode("utf-8", "replace")
        ex = cd[p + 46 + nl:p + 46 + nl + el]; q = 0
        while q + 4 <= len(ex):
            hid, hl = struct.unpack("<HH", ex[q:q + 4])
            if hid == 1:
                d, k = ex[q + 4:q + 4 + hl], 0
                if usize == 0xFFFFFFFF: usize, = struct.unpack("<Q", d[k:k + 8]); k += 8
                if csize == 0xFFFFFFFF: csize, = struct.unpack("<Q", d[k:k + 8]); k += 8
                if off == 0xFFFFFFFF: off, = struct.unpack("<Q", d[k:k + 8]); k += 8
            q += 4 + hl
        out[name] = (method, csize, usize, off)
        p += 46 + nl + el + cl
    return out

def zip_get(url, ent, outp):
    method, cs, us, off = ent
    lh = rng(url, off, off + 29); assert lh[:4] == b"PK\x03\x04"
    nl, el = struct.unpack("<HH", lh[26:30])
    start = off + 30 + nl + el
    d = zlib.decompressobj(-15) if method == 8 else None
    assert method in (0, 8)
    pos, step = 0, 32 * 1024 * 1024
    with open(outp, "wb") as f:
        while pos < cs:
            chunk = rng(url, start + pos, start + min(pos + step, cs) - 1)
            pos += len(chunk)
            f.write(d.decompress(chunk) if d else chunk)
        if d: f.write(d.flush())

def pcm_md5(path):
    with wave.open(path) as w:
        return hashlib.md5(w.readframes(w.getnframes())).hexdigest(), w.getnframes(), w.getnchannels(), w.getsampwidth(), w.getframerate()

def fetch_songs():
    url, ents = None, None
    for u in ZIP_URLS:
        try:
            ents = zip_entries(u); url = u; break
        except Exception as ex:
            log("archive address failed:", u, repr(ex)[:200])
    if not ents:
        raise RuntimeError("no archive address worked")
    log("archive:", url, "entries:", len(ents))
    ok = {}
    for name, (member, frames, md5) in SONGS.items():
        key = member if member in ents else next((k for k in ents if k.endswith("/" + member) or k.endswith(member)), None)
        if key is None:
            log("SONG missing in archive:", name, member); continue
        p = os.path.join(WORK, name + ".wav")
        try:
            zip_get(url, ents[key], p)
            got = pcm_md5(p)
            same = got[0] == md5 and got[1] == frames
            log(f"SONG {name}: frames {got[1]} ch {got[2]} bytes/sample {got[3]} rate {got[4]} same-as-laptop {same}")
            ok[name] = (p, got[1], got[0], same)
        except Exception as ex:
            log("SONG failed:", name, repr(ex)[:300])
    return ok

# ---------------------------------------------------------------- the tools
def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""): h.update(b)
    return h.hexdigest()

def download(url, dest):
    d, hd, final = http(url)
    with open(dest, "wb") as f: f.write(d)
    log(f"TOOL download {url} -> {final} : {len(d)} bytes, sha256 {sha(dest)}")
    return dest

def extract(archive, into):
    os.makedirs(into, exist_ok=True)
    r = subprocess.run(["7z", "x", "-y", "-o" + into, archive], capture_output=True, text=True)
    if r.returncode != 0:
        log("7z:", r.stdout[-300:], r.stderr[-300:])
    return into

def find_exe(root, names):
    best = None
    for dp, dn, fn in os.walk(root):
        for f in fn:
            if f.lower() in names:
                p = os.path.join(dp, f)
                score = ("64" in dp.lower() or "x64" in dp.lower()) * 2 - ("32" in dp.lower() or "x86" in dp.lower() or "arm" in dp.lower())
                if best is None or score > best[0]: best = (score, p)
    return best[1] if best else None

def links(url):
    d, _, final = http(url)
    t = d.decode("utf-8", "replace")
    return [urllib.parse.urljoin(final, h) for h in re.findall(r'href\s*=\s*["\']([^"\']+)["\']', t, flags=re.I)], t

def gh_asset(repo, pattern):
    h = {"Accept": "application/vnd.github+json"}
    if GHT: h["Authorization"] = "Bearer " + GHT
    d, _, _ = http(f"https://api.github.com/repos/{repo}/releases/latest", h)
    rel = json.loads(d)
    for a in rel.get("assets", []):
        if re.search(pattern, a["name"], flags=re.I):
            return a["browser_download_url"], rel.get("tag_name")
    raise RuntimeError(f"{repo}: no asset matching {pattern}: {[a['name'] for a in rel.get('assets', [])]}")

def get_tools():
    tools = {}
    def attempt(name, fn):
        try:
            tools[name] = fn(); log("TOOL ready:", name, tools[name])
        except Exception as ex:
            log("TOOL FAILED:", name, repr(ex)[:400])
    def wavpack():
        url, tag = gh_asset("dbry/WavPack", r"^wavpack-[\d.]+-x64\.zip$")
        d = extract(download(url, os.path.join(WORK, "wavpack.zip")), os.path.join(WORK, "t_wavpack"))
        return {"enc": find_exe(d, {"wavpack.exe"}), "dec": find_exe(d, {"wvunpack.exe"}), "ver": tag}
    def flac():
        url, tag = gh_asset("xiph/flac", r"win.*\.zip$")
        d = extract(download(url, os.path.join(WORK, "flac.zip")), os.path.join(WORK, "t_flac"))
        return {"enc": find_exe(d, {"flac.exe"}), "ver": tag}
    def mac():
        a = download("https://monkeysaudio.com/x64", os.path.join(WORK, "mac_x64_setup.exe"))     # official 64-bit installer
        d = extract(a, os.path.join(WORK, "t_mac"))
        exe = find_exe(d, {"mac.exe"})
        if not exe:                                    # installer could not be unpacked: silent install on this throwaway machine
            inst = os.path.join(WORK, "mac_inst")
            r = subprocess.run([a, "/S", "/D=" + inst], capture_output=True, timeout=600); log("mac silent install rc", r.returncode)
            roots = [inst] + [os.path.join(os.environ.get(v, ""), s) for v in ("ProgramFiles", "ProgramFiles(x86)") for s in ("Monkey's Audio x64", "Monkey's Audio")]
            for root in roots:
                if not exe and os.path.isdir(root): exe = find_exe(root, {"mac.exe"})
        if not exe: raise RuntimeError("MAC.exe not found; unpacked: " + str([f for _, _, fs in os.walk(d) for f in fs][:40]))
        return {"enc": exe, "ver": "installer from monkeysaudio.com/x64"}
    def ofr():
        ls, _ = links("https://www.losslessaudio.org/Downloads.php")
        c = [l for l in ls if re.search(r"win.*x64.*\.zip$", l, flags=re.I)] or [l for l in ls if re.search(r"x64.*win.*\.zip$", l, flags=re.I)]
        if not c: raise RuntimeError("no Win x64 zip: " + str([l for l in ls if l.lower().endswith(".zip")][:10]))
        a = download(c[0], os.path.join(WORK, "ofr.zip"))
        d = extract(a, os.path.join(WORK, "t_ofr"))
        return {"enc": find_exe(d, {"ofr.exe"}), "ver": os.path.basename(c[0])}
    def tak():
        seen, cand = set(), []
        todo = ["https://www.thbeck.de/Tak/Tak.html"]
        for depth in range(2):
            nxt = []
            for u in todo:
                if u in seen: continue
                seen.add(u)
                try: ls, _ = links(u)
                except Exception as ex: log("tak page failed", u, repr(ex)[:120]); continue
                cand += [l for l in ls if re.search(r"tak[^/]*\.zip$", l, flags=re.I)]
                nxt += [l for l in ls if "thbeck.de" in l and re.search(r"\.(html?|php)$|/$", l, flags=re.I)]
            if cand: break
            todo = nxt[:40]
        if not cand: raise RuntimeError("no TAK zip link found")
        cand.sort(key=lambda l: [int(x) for x in re.findall(r"\d+", os.path.basename(l))], reverse=True)
        a = download(cand[0], os.path.join(WORK, "tak.zip"))
        d = extract(a, os.path.join(WORK, "t_tak"))
        return {"enc": find_exe(d, {"takc.exe"}), "ver": os.path.basename(cand[0])}
    attempt("flac", flac); attempt("wavpack", wavpack); attempt("mac", mac); attempt("ofr", ofr); attempt("tak", tak)
    return tools

# ---------------------------------------------------------------- running
def run(cmd, timeout=3600):
    t = time.perf_counter()
    try:
        r = subprocess.run(cmd, capture_output=True, timeout=timeout)
        return time.perf_counter() - t, r.returncode, (r.stdout[-400:] + r.stderr[-400:]).decode("utf-8", "replace")
    except subprocess.TimeoutExpired:
        return time.perf_counter() - t, -999, "timeout"

RES = []
def bench(song, wav, frames, md5, label, enc_cmd, dec_cmd, out_ext, dec_reps=2):
    comp = os.path.join(WORK, f"c.{out_ext}"); dec = os.path.join(WORK, "d.wav")
    for p in (comp, dec):
        if os.path.exists(p): os.remove(p)
    te, rc, msg = run([a.replace("{in}", wav).replace("{out}", comp) for a in enc_cmd])
    if rc != 0 or not os.path.exists(comp):
        log(f"RUNFAIL {song} {label} encode rc={rc} {msg[-300:]!r}"); return
    size = os.path.getsize(comp); td = 1e9; ok = False
    for _ in range(dec_reps):
        if os.path.exists(dec): os.remove(dec)
        t, rc, msg = run([a.replace("{in}", comp).replace("{out}", dec) for a in dec_cmd])
        if rc != 0 or not os.path.exists(dec):
            log(f"RUNFAIL {song} {label} decode rc={rc} {msg[-300:]!r}"); td = float("nan"); break
        td = min(td, t)
    try:
        ok = pcm_md5(dec)[0] == md5
    except Exception as ex:
        log("decode check failed", repr(ex)[:200])
    sec = frames / 44100.0
    RES.append((song, label, size, te, td, ok, sec))
    log(f"RES\t{song}\t{label}\t{size}\t{te:.3f}\t{td:.3f}\t{'lossless' if ok else 'MISMATCH'}\t{sec:.1f}")


# ================================================================ second run: heavier dcxa settings, longer packets, stems
STEMS = ("bass", "drums", "other", "vocals")
EXES = {"F": "dxa3_F_avx2.exe", "G": "dxa3_G_avx2_pk1.exe", "G-12s": "dxa3_G_avx2_pk4.exe"}
RES2 = []

def add(group, song, label, size, te, td, ok, sec):
    RES2.append((group, song, label, size, te, td, ok, sec))
    log(f"RES\t{group}\t{song}\t{label}\t{size}\t{te:.3f}\t{td:.3f}\t{'lossless' if ok else 'MISMATCH'}\t{sec:.1f}")

def tool(group, song, wav, frames, md5, label, enc_cmd, dec_cmd, ext, dec_reps=2):
    comp = os.path.join(WORK, f"c.{ext}"); dec = os.path.join(WORK, "d.wav")
    for p in (comp, dec):
        if os.path.exists(p): os.remove(p)
    te, rc, msg = run([a.replace("{in}", wav).replace("{out}", comp) for a in enc_cmd])
    if rc != 0 or not os.path.exists(comp):
        log(f"RUNFAIL {group} {song} {label} encode rc={rc} {msg[-300:]!r}"); return
    size = os.path.getsize(comp); td = 1e9; ok = False
    for _ in range(dec_reps):
        if os.path.exists(dec): os.remove(dec)
        t, rc, msg = run([a.replace("{in}", comp).replace("{out}", dec) for a in dec_cmd])
        if rc != 0 or not os.path.exists(dec):
            log(f"RUNFAIL {group} {song} {label} decode rc={rc} {msg[-300:]!r}"); td = float("nan"); break
        td = min(td, t)
    try:
        ok = pcm_md5(dec)[0] == md5
    except Exception as ex:
        log("decode check failed", repr(ex)[:200])
    add(group, song, label, size, te, td, ok, frames / 44100.0)

CUR = {"file": None}
def ms_file(wav, frames):
    import numpy as np
    p = os.path.join(WORK, "in.i32")
    if CUR["file"] != wav:
        with wave.open(wav) as w: a = np.frombuffer(w.readframes(frames), dtype="<i2").reshape(-1, 2).astype(np.int32)
        ms = np.empty_like(a); ms[:, 0] = (a[:, 0] + a[:, 1]) >> 1; ms[:, 1] = a[:, 0] - a[:, 1]
        ms.astype("<i4").tofile(p); CUR["file"] = wav
    return p

def dcxa(group, song, wav, frames, tag, K, L3, L2, reps, shipped=False):
    try:
        p = ms_file(wav, frames)
        r = subprocess.run([os.path.join(HERE, EXES[tag]), p, str(frames), "2", str(K), "64", str(L3), str(L2), str(reps), "0", "1"],
                           capture_output=True, text=True, timeout=5400).stdout
        m = re.search(r"bits/sample shipped ([\d.]+) v3 ([\d.]+).*enc s: shipped ([\d.]+) v3 ([\d.]+).*dec s: shipped ([\d.]+) v3 ([\d.]+).*\| (ALL BIT-EXACT|MISMATCH)", r)
        if not m:
            log("DCXA unparsed", group, song, tag, K, L3, L2, repr(r[:300])); return
        sec = frames / 44100.0; nb = frames * 2; okb = m.group(7) == "ALL BIT-EXACT"; cfg = f"K{K} short{L3} long{L2}"
        if shipped:
            add(group, song, f"dcxa shipped {cfg}" + (" 12s-packets" if tag == "G-12s" else ""), int(float(m.group(1)) * nb / 8), float(m.group(3)), float(m.group(5)), okb, sec)
        add(group, song, f"dcxa v3 step{tag} {cfg}", int(float(m.group(2)) * nb / 8), float(m.group(4)), float(m.group(6)), okb, sec)
    except Exception as ex:
        log("DCXA failed", group, song, tag, K, L3, L2, repr(ex)[:200])

def open_archive():
    for u in ZIP_URLS:
        try:
            ents = zip_entries(u); log("archive:", u, "entries:", len(ents)); return u, ents
        except Exception as ex:
            log("archive address failed:", u, repr(ex)[:200])
    raise RuntimeError("no archive address worked")

def fetch_one(url, ents, key_name, member, expect=None):
    key = member if member in ents else next((k for k in ents if k.endswith(member)), None)
    if key is None:
        log("missing in archive:", member); return None
    p = os.path.join(WORK, key_name + ".wav")
    try:
        zip_get(url, ents[key], p); got = pcm_md5(p)
        if got[2] != 2 or got[3] != 2:
            log("SKIP not 16-bit stereo:", key_name, got); return None
        log(f"FILE {key_name}: frames {got[1]} rate {got[4]}" + (f" same-as-laptop {got[0] == expect}" if expect else ""))
        return (p, got[1], got[0])
    except Exception as ex:
        log("fetch failed:", key_name, repr(ex)[:300]); return None

def summary2(title, pred):
    rows = [r for r in RES2 if pred(r[0])]
    base = {(r[0], r[1]): r[3] for r in rows if r[2] == BASE}
    labs = []
    for r in rows:
        if r[2] not in labs: labs.append(r[2])
    log(f"\n==== {title} (size vs dcxa version 2 in ffmpeg on the same files; speed = seconds of audio per second) ====")
    log(f"{'codec':46s} {'files':>5s} {'MB':>9s} {'vs dcxa':>8s} {'enc x':>8s} {'dec x':>8s} {'lossless':>8s} {'smaller than dcxa on':>20s}")
    for lab in labs:
        rs = [r for r in rows if r[2] == lab and (r[0], r[1]) in base]
        if not rs: continue
        tot = sum(r[3] for r in rs); b = sum(base[(r[0], r[1])] for r in rs); sec = sum(r[7] for r in rs)
        te = sum(r[4] for r in rs); td = sum(r[5] for r in rs)
        wins = sum(r[3] < base[(r[0], r[1])] for r in rs)
        log(f"{lab:46s} {len(rs):5d} {tot / 1e6:9.2f} {100 * (tot / b - 1):+7.2f}% {sec / te if te > 0 else 0:8.1f} {sec / td if td == td and td > 0 else float('nan'):8.1f} {sum(r[6] for r in rs):5d}/{len(rs):<3d} {wins:>9d}/{len(rs)}")



# ================================================================ fourth run: dcxa inside FFmpeg, versions 2 and 3
NEWLAB = "dcxa lab dxa4 (in memory, 1 thread)"
FF = os.path.join(HERE, "ffmpeg.exe"); FFA = os.path.join(HERE, "ffmpeg_avx2.exe")
BASE = "dcxa v2 ffmpeg 1 thread"

def dxa4(song, wav, frames, reps=5):
    try:
        p = ms_file(wav, frames)
        r = subprocess.run([os.path.join(HERE, "e2e.exe"), p, str(frames), str(reps)], capture_output=True, text=True, timeout=3600).stdout
        m = re.search(r"E2E (\d+) ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+) (exact|MISMATCH)", r)
        if not m:
            log("DXA4 unparsed", song, repr(r[:300])); return
        add("mix", song, NEWLAB, int(m.group(1)), float(m.group(6)), float(m.group(3)), m.group(7) == "exact", frames / 44100.0)
    except Exception as ex:
        log("DXA4 failed", song, repr(ex)[:200])

def ffcfg(label, eopts, threads, exe=None):
    exe = exe or FF
    th = ["-threads", str(threads)] if threads else []
    enc = [exe, "-hide_banner", "-loglevel", "error", "-y", "-i", "{in}", "-c:a", "dcxa"] + eopts + th + ["{out}"]
    dec = [exe, "-hide_banner", "-loglevel", "error", "-y"] + th + ["-i", "{in}", "-c:a", "pcm_s16le", "{out}"]
    return (label, enc, dec, "mp4")

V3 = ["-dcxa_version", "3"]
def dcxa_cfgs(stems):
    V2 = ["-dcxa_version", "2"]
    c = [ffcfg(BASE, V2, 1),
         ffcfg("dcxa v3 ffmpeg 1 thread", V3, 1),
         ffcfg("dcxa v3 refresh 256 ffmpeg 1 thread", V3 + ["-refresh", "256"], 1),
         ffcfg("dcxa v2 ffmpeg all threads", V2, 0),
         ffcfg("dcxa v3 ffmpeg all threads", V3, 0),
         ffcfg("dcxa v3 repeat ffmpeg 1 thread", V3 + ["-repeat", "1"], 1),
         ffcfg("dcxa v3 repeat ffmpeg all threads", V3 + ["-repeat", "1"], 0),
         ffcfg("dcxa v3 2^20 packets ffmpeg 1 thread", V3 + ["-frame_size", "1048576"], 1)]
    if os.path.exists(FFA):
        c.append(ffcfg("dcxa v3 ffmpeg AVX2 build 1 thread", V3, 1, FFA))
        c.append(ffcfg("dcxa v2 ffmpeg AVX2 build 1 thread", V2, 1, FFA))
    if not stems:
        c.append(ffcfg("dcxa v3 order 32 long 256 ffmpeg 1 thread", V3 + ["-order", "32", "-long_taps", "256"], 1))
    return c

def tool_cfgs(tools, stems):
    c = []
    if "flac" in tools and tools["flac"]["enc"]:
        f = tools["flac"]["enc"]
        for lv in ("-5", "-8"):
            c.append((f"FLAC {lv}", [f, lv, "-f", "-s", "-o", "{out}", "{in}"], [f, "-d", "-f", "-s", "-o", "{out}", "{in}"], "flac"))
    if "wavpack" in tools and tools["wavpack"]["enc"] and tools["wavpack"]["dec"]:
        e, d = tools["wavpack"]["enc"], tools["wavpack"]["dec"]
        for lab, opt in (("WavPack default", []), ("WavPack -h", ["-h"]), ("WavPack -hh", ["-hh"])) + ((("WavPack -hhx4", ["-hhx4"]),) if not stems else ()):
            c.append((lab, [e] + opt + ["-y", "-q", "{in}", "-o", "{out}"], [d, "-y", "-q", "{in}", "-o", "{out}"], "wv"))
    if "mac" in tools and tools["mac"]["enc"]:
        m = tools["mac"]["enc"]
        for lab, lv in (("Monkey's Audio normal (-c2000)", "-c2000"), ("Monkey's Audio high (-c3000)", "-c3000"),
                        ("Monkey's Audio extra high (-c4000)", "-c4000"), ("Monkey's Audio insane (-c5000)", "-c5000")):
            if stems and "normal" in lab: continue
            c.append((lab, [m, "{in}", "{out}", lv], [m, "{in}", "{out}", "-d"], "ape"))
    if "ofr" in tools and tools["ofr"]["enc"]:
        o = tools["ofr"]["enc"]
        c.append(("OptimFROG preset 2", [o, "--encode", "--preset", "2", "--overwrite", "{in}", "--output", "{out}"], [o, "--decode", "--overwrite", "{in}", "--output", "{out}"], "ofr"))
    if "tak" in tools and tools["tak"]["enc"]:
        t = tools["tak"]["enc"]
        c.append(("TAK -p2", [t, "-e", "-p2", "-overwrite", "{in}", "{out}"], [t, "-d", "-overwrite", "{in}", "{out}"], "tak"))
    return c

def main4():
    log("machine:", platform.platform(), platform.processor(), "logical cpus", os.cpu_count())
    try:
        log("cpu:", subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor).Name"], capture_output=True, text=True, timeout=60).stdout.strip())
    except Exception as ex:
        log("cpu name failed", repr(ex)[:100])
    r = subprocess.run([FF, "-hide_banner", "-h", "encoder=dcxa"], capture_output=True, text=True)
    log("ffmpeg dcxa options:", " ".join(re.findall(r"-(dcxa_version|ridge|repeat)\b", r.stdout)))
    local = os.environ.get("BENCH_LOCAL")          # plumbing test: "name=path.wav[;stem.<type>=path.wav]", no downloads, no tools
    names = list(SONGS)
    mixes = {}; local_stems = {}
    if local:
        for item in local.split(";"):
            k, p = item.split("=", 1); got = pcm_md5(p)
            if k.startswith("stem."): local_stems[k[5:]] = (p, got[1], got[0])
            else: mixes[k] = (p, got[1], got[0])
        tools = {}; url = ents = None
    else:
        url, ents = open_archive()
        for name in names:
            member, frames, md5 = SONGS[name]
            f = fetch_one(url, ents, "mix." + name, member, md5)
            if f: mixes[name] = f
        log(f"mixes ready: {len(mixes)}/{len(names)}, t={time.time() - T0:.0f}s")
        tools = get_tools()
    order = sorted(mixes, key=lambda n: mixes[n][1])
    # ---- part A: the mixes
    for name in order:
        wav, frames, md5 = mixes[name]
        dcxa("mix", name, wav, frames, "F", 12, 32, 0, 3, True)          # lab cores in memory: shipped and version 3
        dxa4(name, wav, frames, 5)
        for (lab, enc, dec, ext) in dcxa_cfgs(False):
            tool("mix", name, wav, frames, md5, lab, enc, dec, ext, dec_reps=3)
    for (lab, enc, dec, ext) in tool_cfgs(tools, False):
        for name in order:
            wav, frames, md5 = mixes[name]
            tool("mix", name, wav, frames, md5, lab, enc, dec, ext, dec_reps=3)
    summary2("MIXES (dcxa ffmpeg rows and the other tools: whole command-line runs with file reading and writing; lab rows: codec core in memory)", lambda g: g == "mix")
    # ---- part B: the four stems of each song
    done = 0
    for name in order:
        if left() < 0:
            log("SKIP stems (time budget):", name); continue
        member = SONGS[name][0] if name in SONGS else ""
        for st in STEMS:
            if local: f = local_stems.get(st)
            else: f = fetch_one(url, ents, f"stem.{st}.{name}", member.replace("mixture.wav", st + ".wav"))
            if not f: continue
            wav, frames, md5 = f; g = "stem." + st
            for (lab, enc, dec, ext) in dcxa_cfgs(True) + tool_cfgs(tools, True):
                tool(g, name, wav, frames, md5, lab, enc, dec, ext, dec_reps=2)
            if not local:
                try: os.remove(wav)
                except OSError: pass
        done += 1
        log(f"stems done for {done} songs, t={time.time() - T0:.0f}s")
    for st in STEMS:
        summary2(f"STEM {st}", lambda g, st=st: g == "stem." + st)
    summary2("ALL STEMS", lambda g: g.startswith("stem."))
    summary2("MIXES (repeat)", lambda g: g == "mix")

def main5():
    """AVX2 decision: version-3 decode and encode speed of three builds of the same code, one thread, rounds alternating."""
    log("machine:", platform.platform(), platform.processor(), "logical cpus", os.cpu_count())
    try:
        log("cpu:", subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor).Name"], capture_output=True, text=True, timeout=60).stdout.strip())
    except Exception as ex:
        log("cpu name failed", repr(ex)[:100])
    exes = [("SSE2 build", FF), ("SSE2 build + AVX2 copy chosen at run time", os.path.join(HERE, "ffmpeg_disp.exe")), ("whole build -mavx2", FFA)]
    local = os.environ.get("BENCH_LOCAL")
    if local:
        mixes = {}
        for item in local.split(";"):
            k, p = item.split("=", 1); got = pcm_md5(p); mixes[k] = (p, got[1], got[0])
    else:
        url, ents = open_archive(); mixes = {}
        for name in ("moos", "amc", "pts", "metal_timboz", "pop_zeno", "indie_aljames"):
            member, frames, md5 = SONGS[name]
            f = fetch_one(url, ents, "mix." + name, member, md5)
            if f: mixes[name] = f
    best = {}
    for rnd in range(int(os.environ.get("ROUNDS", "3"))):
        for name, (wav, frames, md5) in mixes.items():
            for lab, exe in exes:
                comp = os.path.join(WORK, "t.mp4"); dec = os.path.join(WORK, "t.wav")
                te, rc, msg = run([exe, "-hide_banner", "-loglevel", "error", "-y", "-i", wav, "-c:a", "dcxa", "-dcxa_version", "3", "-threads", "1", comp])
                if rc: log("RUNFAIL", lab, name, msg[-200:]); continue
                td, rc, msg = run([exe, "-hide_banner", "-loglevel", "error", "-y", "-threads", "1", "-i", comp, "-c:a", "pcm_s16le", dec])
                ok = rc == 0 and pcm_md5(dec)[0] == md5
                log(f"RES5	{rnd}	{name}	{lab}	{os.path.getsize(comp)}	{te:.3f}	{td:.3f}	{'lossless' if ok else 'MISMATCH'}")
                k = (name, lab); e, d = best.get(k, (1e9, 1e9)); best[k] = (min(e, te), min(d, td))
    sec = sum(m[1] for m in mixes.values()) / 44100.0
    log("\n==== AVX2 decision: best of rounds per file, summed (x real time, one thread, version 3)")
    base = sum(best[(n, exes[0][0])][1] for n in mixes)
    for lab, _ in exes:
        te = sum(best[(n, lab)][0] for n in mixes); td = sum(best[(n, lab)][1] for n in mixes)
        log(f"{lab:45s} encode {sec / te:6.1f}x  decode {sec / td:6.1f}x  decode speed vs SSE2 build {base / td:5.3f}")

if os.environ.get("BENCH_MODE") == "avx2":
    main5()
else:
    main4()
log(f"done in {time.time() - T0:.0f} s")
