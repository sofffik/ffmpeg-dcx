"""Tests for the audio codec dcxa in the dcx Python package / libdcx.

Always: round trips, the reference packet hashes and the stored version-2 file from ../../test (what the FFmpeg audio
tests use), damaged data. With an FFmpeg that has dcxa (env DCX_FFMPEG, ../../out-win/ffmpeg.exe or
../../ffmpeg/ffmpeg): packets compared byte for byte, and files passed in both directions.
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


def refuses(fn, errors):
    try:
        fn()
    except errors:
        return True
    except Exception as e:                      # noqa: BLE001 - any other kind is a failure of the test
        print('   unexpected', type(e).__name__, e)
    return False


def same(a, b):
    return a.dtype == b.dtype and a.shape == b.shape and np.array_equal(a, b)


def signal(samples, channels, bits, seed=0):
    """correlated tones plus noise, with the extremes of the sample format"""
    rng = np.random.default_rng(seed)
    t = np.arange(samples)[:, None]
    x = 0.4 * np.sin(t * (0.01 + 0.003 * np.arange(channels))) + 0.01 * rng.standard_normal((samples, channels))
    v = np.clip(np.round(x * 2 ** (bits - 1)), -2 ** (bits - 1), 2 ** (bits - 1) - 1).astype(np.int64)
    v[:2] = -2 ** (bits - 1)
    v[2:4] = 2 ** (bits - 1) - 1
    if bits == 16:
        return v.astype(np.int16)
    return (v * 2 ** (32 - bits)).astype(np.int32)


tmp = tempfile.TemporaryDirectory()
TD = tmp.name

# ---- round trips: packets
ok = True
for bits in (16, 24, 32):
    for ch in (1, 2, 3, 6):
        for version in (2, 3):
            a = signal(3000, ch, bits, seed=bits + ch)
            a = a[:, 0] if ch == 1 else a
            p = dcx.encode_audio(a, bits=bits, version=version)
            ok &= same(dcx.decode_audio(p, ch), a)
check('packets: 16/24/32 bits, 1/2/3/6 channels, versions 2 and 3 bit-exact', ok)
ok = True
for n in (1, 2, 63, 64, 65, 1023, 1024, 1025, 5000):
    a = signal(n, 2, 24, seed=n)
    ok &= same(dcx.decode_audio(dcx.encode_audio(a), 2), a)
check('packets of 1 .. 5000 samples bit-exact', ok)
a = np.random.default_rng(3).integers(-2 ** 31, 2 ** 31, (6000, 2)).astype(np.int32)
ok = True
for kw in ({}, {'repeat': True}, {'version': 2}, {'order': 1, 'short_taps': 0}, {'order': 64, 'long_taps': 300},
           {'refresh': 1, 'order': 4}, {'refresh': 65535, 'ridge': 0}, {'mid_side': False, 'ridge': 65535}):
    ok &= same(dcx.decode_audio(dcx.encode_audio(a, **kw), 2), a)
check('full-scale 32-bit noise, extreme options: bit-exact', ok)
a = signal(500, 64, 24)
check('64 channels bit-exact', same(dcx.decode_audio(dcx.encode_audio(a), 64), a))
a = signal(4000, 2, 16)
check('big-endian and non-contiguous input arrays give the same packet',
      dcx.encode_audio(a.astype('>i2')) == dcx.encode_audio(np.asfortranarray(a)) == dcx.encode_audio(a))

# ---- bits chosen from int32 data
a24, a32 = signal(2000, 2, 24), signal(2000, 2, 32)
p = os.path.join(TD, 'b.mp4')
dcx.save_audio(p, a24, 48000)
got24 = dcx.audio_info(p)
dcx.save_audio(p, a32, 48000)
check('int32: 24 bits when the low bytes are zero, else 32',
      got24 == (48000, 2, 24, 2000) and dcx.audio_info(p) == (48000, 2, 32, 2000))

# ---- round trips: files
ok = True
for bits, ch, rate in ((16, 1, 8000), (16, 2, 44100), (24, 6, 96000), (32, 3, 192000), (24, 64, 48000)):
    a = signal(10000 if ch < 64 else 700, ch, bits)
    a = a[:, 0] if ch == 1 else a
    dcx.save_audio(p, a, rate, bits=bits, frame_size=3000)
    b, r = dcx.load_audio(p)
    ok &= same(b, a) and r == rate and dcx.audio_info(p) == (rate, ch, bits, len(a))
check('.mp4 files with several packets: bit-exact, rate, channels and bits kept', ok)
a = signal(50000, 2, 16)
q = os.path.join(TD, 'q.mp4')
dcx.save_audio(p, a, 44100, frame_size=4096, threads=1)
dcx.save_audio(q, a, 44100, frame_size=4096, threads=5)
check('the same file and the same samples with 1 and 5 threads',
      open(p, 'rb').read() == open(q, 'rb').read() and same(dcx.load_audio(p, threads=1)[0], a)
      and same(dcx.load_audio(p, threads=5)[0], a))

# ---- the reference data of the FFmpeg audio tests (test/ci_test_audio.sh): the same signals, the same hashes
with open(os.path.join(T, 'bbb12.y4m'), 'rb') as f:
    raw = f.read()
a16 = np.frombuffer(raw[:1411200], dtype='<i2').reshape(-1, 2)
one = raw[:1058400][-176400:]
repsig = np.frombuffer(one * 8, dtype='<i2').reshape(-1, 2)


def ref(name):
    with open(os.path.join(T, name)) as f:
        return f.read().strip()


def packets_of(path):
    """the packets of the dcxa track, read with the package's own MP4 reader"""
    from dcx.audio import _track
    with open(path, 'rb') as f:
        out = []
        for offset, size in _track(f)[2]:
            f.seek(offset)
            out.append(f.read(size))
    return out


def pkts_hash(path):                            # the same text ci_test_audio.sh hashes: the md5 column of framemd5
    text = ''.join(' %s\n' % hashlib.md5(x).hexdigest() for x in packets_of(path))
    return hashlib.sha256(text.encode()).hexdigest()


for name, a, kw, refname in (('version 2', a16, {'version': 2}, 'dcxa_v2.pkt.sha256'),
                             ('version 3', a16, {}, 'dcxa_v3.pkt.sha256'),
                             ('repeat stage', repsig, {'repeat': True}, 'dcxa_v3_repeat.pkt.sha256')):
    dcx.save_audio(p, a, 44100, **kw)
    check('%s: packets identical to the stored FFmpeg reference' % name, pkts_hash(p) == ref(refname))
    check('%s: the reference signal decodes bit-exact' % name, same(dcx.load_audio(p)[0], a))
dcx._L.dcxa_set_simd(0)
dcx.save_audio(p, a16, 44100)
check('baseline copy of the predictor (no AVX2): same packets, bit-exact',
      pkts_hash(p) == ref('dcxa_v3.pkt.sha256') and same(dcx.load_audio(p)[0], a16))
dcx._L.dcxa_set_simd(-1)
back, rate = dcx.load_audio(os.path.join(T, 'dcxa_v2.mp4'))
check('stored version-2 file written by FFmpeg decodes bit-exact',
      hashlib.sha256(np.ascontiguousarray(back, dtype='<i2').tobytes()).hexdigest() == ref('dcxa_v2.pcm.sha256'))

# ---- refusals
a = signal(100, 2, 16)
check('wrong input is refused',
      all(refuses(f, (ValueError, TypeError)) for f in (
          lambda: dcx.encode_audio(a.astype(np.float32)), lambda: dcx.encode_audio(a.astype(np.int64)),
          lambda: dcx.encode_audio(a, bits=24), lambda: dcx.encode_audio(signal(100, 2, 32), bits=24),
          lambda: dcx.encode_audio(a.astype(np.int32), bits=16), lambda: dcx.encode_audio(a[:0]),
          lambda: dcx.encode_audio(np.zeros((10, 65), np.int16)), lambda: dcx.encode_audio(a, order=65),
          lambda: dcx.encode_audio(a, version=2, repeat=True), lambda: dcx.save_audio(p, a, 0),
          lambda: dcx.save_audio(p, a, 44100.5), lambda: dcx.save_audio(p, a, 44100, frame_size=(1 << 20) + 1),
          lambda: dcx.decode_audio(b'x' * 40, 0))))
pk = dcx.encode_audio(a)
check('a wrong channel count is refused',
      refuses(lambda: dcx.decode_audio(pk, 1), dcx.DcxError) and refuses(lambda: dcx.decode_audio(pk, 4), dcx.DcxError))
check('files that are not dcxa are refused',
      all(refuses(lambda f=f: dcx.load_audio(f), dcx.DcxError)
          for f in (os.path.join(T, 'bbb12.y4m'), os.path.join(T, 'synth20.mp4'))))

# ---- damaged data: an error or some samples, never a crash
rng = np.random.default_rng(7)
for version, kw in ((2, {}), (3, {}), (3, {'repeat': True})):
    base = dcx.encode_audio(repsig[:20000], version=version, **kw)
    for i in range(400):
        d = bytearray(base)
        if i % 4 == 0:
            d = d[:int(rng.integers(0, len(d)))]
        else:                                   # damage the header in half of the runs, any byte in the others
            for _ in range(int(rng.integers(1, 8))):
                d[int(rng.integers(0, 40 if i % 2 else len(d)))] = int(rng.integers(0, 256))
        try:
            dcx.decode_audio(bytes(d), 2)
        except (dcx.DcxError, MemoryError):
            pass
check('1200 damaged packets: errors or samples, no crash', True)
dcx.save_audio(p, repsig[:20000], 44100, frame_size=5000)
whole = open(p, 'rb').read()
for i in range(600):
    d = bytearray(whole)
    if i % 3 == 0:
        d = d[:int(rng.integers(0, len(d)))]
    else:
        for _ in range(int(rng.integers(1, 6))):
            d[int(rng.integers(len(d) - 600, len(d)))] = int(rng.integers(0, 256))     # the index of the file
    with open(q, 'wb') as f:
        f.write(d)
    try:
        dcx.load_audio(q)
    except (dcx.DcxError, MemoryError):
        pass
check('600 damaged or cut files: errors or samples, no crash', True)


# ---- FFmpeg, both directions
def find_ffmpeg():
    for c in (os.environ.get('DCX_FFMPEG'), os.path.join(ROOT, 'out-win', 'ffmpeg.exe'), os.path.join(ROOT, 'ffmpeg', 'ffmpeg')):
        if c and os.path.exists(c):
            r = subprocess.run([c, '-hide_banner', '-encoders'], capture_output=True, text=True)
            if ' dcxa ' in r.stdout:
                return c
    return None


ff = find_ffmpeg()
print('ffmpeg for the two-way comparison:', ff or 'not found (skipped)')
if ff:
    def run(*args):
        subprocess.run([ff, '-hide_banner', '-loglevel', 'error', '-y'] + [str(x) for x in args], check=True)

    cases = [  # name, bits, channels, rate, samples, FFmpeg options, the same options here, extension
        ('16-bit stereo', 16, 2, 44100, 300000, [], {}, 'mp4'),
        ('16-bit mono .mov', 16, 1, 8000, 40000, [], {}, 'mov'),
        ('24-bit stereo', 24, 2, 48000, 200000, [], {}, 'mp4'),
        ('24-bit 6 channels 96 kHz', 24, 6, 96000, 150000, [], {}, 'mp4'),
        ('24-bit 6 channels 96 kHz .mov', 24, 6, 96000, 150000, [], {}, 'mov'),
        ('32-bit stereo 192 kHz', 32, 2, 192000, 140000, [], {}, 'mp4'),
        ('32-bit 64 channels .mov', 32, 64, 48000, 3000, [], {}, 'mov'),
        ('options, short packets', 24, 3, 48000, 30000,
         ['-order', 24, '-long_taps', 64, '-short_taps', 16, '-refresh', 128, '-ridge', 7, '-frame_size', 4096],
         {'order': 24, 'long_taps': 64, 'short_taps': 16, 'refresh': 128, 'ridge': 7, 'frame_size': 4096}, 'mp4'),
        ('version 2, no mid/side', 16, 2, 44100, 30000, ['-dcxa_version', 2, '-mid_side', 0],
         {'version': 2, 'mid_side': False}, 'mp4'),
        ('repeat stage', 16, 2, 44100, 200000, ['-repeat', 1], {'repeat': True}, 'mp4'),
    ]
    for name, bits, ch, rate, n, ffopts, kw, ext in cases:
        a = signal(n, ch, bits, seed=n)
        if 'repeat' in kw:
            a = repsig
        a = a[:, 0] if ch == 1 else a
        fmt = 's%dle' % bits
        pcm = os.path.join(TD, 'in.raw')
        if bits == 24:                          # packed little-endian: the upper three bytes of each int32
            a.astype('<i4').view(np.uint8).reshape(-1, 4)[:, 1:].tofile(pcm)
        else:
            a.astype('<i%d' % (bits // 8)).tofile(pcm)
        theirs, ours, back = (os.path.join(TD, x) for x in ('theirs.' + ext, 'ours.' + ext, 'back.raw'))
        run('-f', fmt, '-ar', rate, '-ac', ch, '-i', pcm, '-c:a', 'dcxa', *ffopts, theirs)
        dcx.save_audio(ours, a, rate, bits=bits, **kw)
        check('%s: packets byte-identical to ffmpeg -c:a dcxa' % name, packets_of(ours) == packets_of(theirs))
        got, r = dcx.load_audio(theirs)
        check('%s: FFmpeg file read here bit-exact' % name,
              same(got, a) and r == rate and dcx.audio_info(theirs) == (rate, ch, bits, len(a)))
        run('-i', ours, '-f', fmt, '-c:a', 'pcm_' + fmt, back)
        check('%s: file written here decoded by FFmpeg bit-exact' % name,
              open(back, 'rb').read() == open(pcm, 'rb').read())

    # FFmpeg's other layouts of the same track: index first, cut by stream copy (edit list), fragments
    a = signal(400000, 2, 16)
    dcx.save_audio(p, a, 44100)
    for name, before, after in (('cut with -ss before -i', ['-ss', 1], ['-t', 2.5]), ('cut with -ss after -i', [], ['-ss', 3.1]),
                                ('index at the start (+faststart)', [], ['-movflags', '+faststart'])):
        run(*before, '-i', p, *after, '-c', 'copy', q)
        back = os.path.join(TD, 'back.raw')
        run('-i', q, '-f', 's16le', back)
        want = np.fromfile(back, dtype='<i2').reshape(-1, 2)
        got = dcx.load_audio(q)[0]
        check('%s: same %d samples as FFmpeg decodes' % (name, len(want)), same(got, want.astype(np.int16)))
    # next to a video track: FFmpeg interleaves the two, so a chunk of the file holds several audio packets
    pcm = os.path.join(TD, 'in.raw')
    a.tofile(pcm)
    run('-i', os.path.join(T, 'bbb12.y4m'), '-f', 's16le', '-ar', 44100, '-ac', 2, '-i', pcm, '-c:v', 'dcxv', '-c:a', 'dcxa',
        '-frame_size', 1024, q)
    check('audio track next to a video track (several packets in a chunk) read bit-exact', same(dcx.load_audio(q)[0], a))
    run('-i', p, '-c', 'copy', '-movflags', '+frag_keyframe+empty_moov', q)
    check('a fragmented MP4 is refused with a message', refuses(lambda: dcx.load_audio(q), dcx.DcxError))

tmp.cleanup()
print('ALL AUDIO TESTS PASS' if not fails else '%d TEST(S) FAILED' % len(fails))
sys.exit(1 if fails else 0)
