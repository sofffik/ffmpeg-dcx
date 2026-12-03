"""Tests for the dcx Python package / libdcx.

Round trips (always), and -- when an FFmpeg build with dcx is found (env DCX_FFMPEG, ../out-win/ffmpeg.exe or
../ffmpeg/ffmpeg) -- packets compared byte for byte with the FFmpeg encoders.
Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial license (LICENSE.md).
"""
import hashlib
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
try:
    import dcx  # the installed package
except ImportError:
    sys.path.insert(0, os.path.join(HERE, '..'))
    import dcx  # noqa: E402
print('package', dcx.__file__)

ROOT = os.path.join(HERE, '..', '..')
T = os.path.join(ROOT, 'test')
fails = []


def check(name, ok):
    print(('PASS ' if ok else 'FAIL ') + name)
    if not ok:
        fails.append(name)


def find_ffmpeg():
    for c in (os.environ.get('DCX_FFMPEG'), os.path.join(ROOT, 'out-win', 'ffmpeg.exe'), os.path.join(ROOT, 'ffmpeg', 'ffmpeg')):
        if c and os.path.exists(c):
            return c
    return None


def ff_packet_md5(ff, path_or_args):
    r = subprocess.run([ff, '-hide_banner', '-loglevel', 'error'] + path_or_args + ['-c', 'copy', '-f', 'framemd5', '-'],
                       capture_output=True, text=True)
    return [l.split(',')[-1].strip() for l in r.stdout.splitlines() if l.strip() and not l.startswith('#')]


def y4m_frames(path):
    f = open(path, 'rb')
    hdr = f.readline().decode().split()
    w = int([h for h in hdr if h[0] == 'W'][0][1:])
    h = int([h for h in hdr if h[0] == 'H'][0][1:])
    out = []
    while f.readline().startswith(b'FRAME'):
        a = np.frombuffer(f.read(w * h * 3 // 2), dtype=np.uint8)
        out.append((a[:w * h].reshape(h, w), a[w * h:w * h * 5 // 4].reshape(h // 2, w // 2), a[w * h * 5 // 4:].reshape(h // 2, w // 2)))
    return w, h, out


def raw_frames(path, fmt, w, h):
    a = np.fromfile(path, dtype='<u2')
    shapes = dcx._plane_shapes(w, h, dcx.FORMATS[fmt])
    n = sum(s[0] * s[1] for s in shapes)
    out = []
    for k in range(len(a) // n):
        f, o = [], k * n
        for s in shapes:
            f.append(a[o:o + s[0] * s[1]].reshape(s))
            o += s[0] * s[1]
        out.append(tuple(f))
    return out


print('libdcx', dcx.version())
ff = find_ffmpeg()
print('ffmpeg for packet comparison:', ff or 'not found (round trips only)')

# ---- depth: special values
rng = np.random.default_rng(1)
d = rng.standard_normal((37, 53)).astype(np.float32) * 1000
d[0, 0], d[1, 1], d[2, 2], d[3, 3] = np.nan, -0.0, np.inf, -np.inf
back = dcx.decode_depth(dcx.encode_depth(d), 53, 37)
check('depth round trip bit-exact incl. NaN, -0.0, +-inf', np.array_equal(back.view(np.uint32), d.view(np.uint32)))

# ---- depth: 20 synthetic frames (test/make_synth20.py), packets identical to the FFmpeg dcx coder
if ff:
    with tempfile.TemporaryDirectory() as td:
        raw = os.path.join(td, 'd.raw')
        subprocess.run([ff, '-v', 'error', '-y', '-i', os.path.join(T, 'synth20.mp4'), '-f', 'rawvideo', '-pix_fmt', 'grayf32le', raw], check=True)
        fr = np.fromfile(raw, dtype=np.float32).reshape(-1, 540, 960)
        ours = [dcx.encode_depth(f) for f in fr]
        check('depth packets identical to the dcx coder (%d frames)' % len(fr),
              [hashlib.md5(b).hexdigest() for b in ours] == ff_packet_md5(ff, ['-i', os.path.join(T, 'synth20.mp4')]))
        check('depth decode of the synthetic frames bit-exact',
              all(np.array_equal(dcx.decode_depth(b, 960, 540).view(np.uint32), f.view(np.uint32)) for b, f in zip(ours, fr)))
        p = os.path.join(td, 'x.dcx')
        dcx.save_depth(p, fr[:5])
        check('depth .dcx file round trip', all(np.array_equal(a.view(np.uint32), b.view(np.uint32)) for a, b in zip(dcx.load_depth(p), fr[:5])))
        check('depth .dcx file round trip with threads=1 and threads=3', all(all(np.array_equal(a.view(np.uint32), b.view(np.uint32)) for a, b in zip(dcx.load_depth(p, threads=t), fr[:5])) and len(list(dcx.load_depth(p, threads=t))) == 5 for t in (1, 3)))

# ---- video
def video_case(name, fmt, w, h, frames, gop, slices, ff_input, version=2):
    # version None: the defaults of both encoders (no version passed to either)
    kw = {} if version is None else {'version': version}
    enc = dcx.VideoEncoder(w, h, fmt, gop=gop, slices=slices, **kw)
    pk = [enc.encode(*f) for f in frames]
    dec = dcx.VideoDecoder(w, h)
    ok = all(all(np.array_equal(a, b) for a, b in zip(dec.decode(p), f)) for (p, k), f in zip(pk, frames))
    check('%s: decode bit-exact (%d frames)' % (name, len(frames)), ok)
    for nt in (1, 2, 3):
        dn = dcx.VideoDecoder(w, h, threads=nt)
        check('%s: decode bit-exact with threads=%d' % (name, nt),
              all(all(np.array_equal(a, b) for a, b in zip(dn.decode(p), f)) for (p, k), f in zip(pk, frames)))
    check('%s: keyframes every %d' % (name, gop), [k for p, k in pk] == [i % gop == 0 for i in range(len(frames))])
    if ff:
        with tempfile.TemporaryDirectory() as td:
            out = os.path.join(td, 'v.mp4')
            subprocess.run([ff, '-v', 'error', '-y'] + ff_input + ['-frames:v', str(len(frames)), '-c:v', 'dcxv', '-g', str(gop),
                            '-slices', str(slices)] + ([] if version is None else ['-dcxv_version', str(version)]) + [out], check=True)
            check('%s: packets byte-identical to ffmpeg -c:v dcxv' % name,
                  [hashlib.md5(p).hexdigest() for p, k in pk] == ff_packet_md5(ff, ['-i', out]))
    return pk


w, h, fr8 = y4m_frames(os.path.join(T, 'bbb12.y4m'))
video_case('8-bit 4:2:0, g5 s3', 'yuv420p', w, h, fr8, 5, 3, ['-i', os.path.join(T, 'bbb12.y4m')])
pk = video_case('8-bit 4:2:0, defaults g12 s4', 'yuv420p', w, h, fr8, 12, 4, ['-i', os.path.join(T, 'bbb12.y4m')])
yuv = os.path.join(T, 'bbb6_10bit.yuv')
for fmt, ffpf, size, gop, sl in (('yuv420p10', 'yuv420p10le', (320, 180), 4, 3), ('yuv422p10', 'yuv422p10le', (320, 90), 4, 2),
                                 ('yuv444p10', 'yuv444p10le', (320, 180), 4, 2), ('gray10', 'gray10le', (320, 180), 4, 2)):
    frames = raw_frames(yuv, fmt, *size)
    for ver in (2, 3):
        video_case('10-bit %s, g%d s%d, version %d' % (fmt, gop, sl, ver), fmt, size[0], size[1], frames, gop, sl,
                   ['-f', 'rawvideo', '-pix_fmt', ffpf, '-s', '%dx%d' % size, '-r', '24', '-i', yuv], version=ver)
pkd = video_case('8-bit 4:2:0, g5 s3, default version', 'yuv420p', w, h, fr8, 5, 3, ['-i', os.path.join(T, 'bbb12.y4m')], version=None)
check('the default encoder writes bitstream version 3', all(p[1] == 3 for p, k in pkd))
for gop, sl in ((5, 3), (1, 4), (250, 2)):
    video_case('8-bit 4:2:0, g%d s%d, version 3' % (gop, sl), 'yuv420p', w, h, fr8, gop, sl, ['-i', os.path.join(T, 'bbb12.y4m')], version=3)

with tempfile.TemporaryDirectory() as td:
    p = os.path.join(td, 'v.dcxv')
    dcx.save_video(p, w, h, 'yuv420p', [x for x, k in pk])
    check('.dcxv stream file round trip', all(all(np.array_equal(a, b) for a, b in zip(g, f)) for g, f in zip(dcx.load_video(p), fr8)))

dec = dcx.VideoDecoder(w, h)
try:
    dec.decode(pk[1][0])
    check('non-key packet before a keyframe is refused', False)
except dcx.DcxError:
    check('non-key packet before a keyframe is refused', True)

print('ALL TESTS PASS' if not fails else '%d TEST(S) FAILED' % len(fails))
sys.exit(1 if fails else 0)
