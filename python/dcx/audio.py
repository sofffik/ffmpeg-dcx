"""dcxa lossless audio for NumPy: packets, and .mp4 / .mov files that FFmpeg with dcxa reads and writes.

Copyright (c) 2026 Sofia Budman. Dual-licensed: GPL-2.0-or-later or a commercial license from the author (LICENSE.md).

Arrays are (samples,) for mono or (samples, channels), dtype int16 or int32. 24-bit audio is int32 with the value in
the upper 24 bits (low 8 bits zero), as ``soundfile``, ``scipy.io.wavfile`` and FFmpeg's s32 give it.
"""
import ctypes
import os
import struct
from collections import deque, namedtuple
from concurrent.futures import ThreadPoolExecutor

import numpy as np

from . import DcxError, _L, _check, _take, _u8p

__all__ = ['encode_audio', 'decode_audio', 'save_audio', 'load_audio', 'audio_info', 'AudioInfo']

AudioInfo = namedtuple('AudioInfo', 'sample_rate channels bits samples')

_MAX_SAMPLES = 1 << 20          # per channel in one packet
_PACKET_SAMPLES = 131072        # the FFmpeg encoder's default; 2^20 with repeat
_MAX_CHANNELS = 64


class _Params(ctypes.Structure):
    _fields_ = [(n, ctypes.c_int) for n in
                ('order', 'short_taps', 'long_taps', 'refresh', 'mid_side', 'version', 'ridge', 'repeat')]


_RANGES = {'order': (1, 64), 'short_taps': (0, 255), 'long_taps': (0, 4096), 'refresh': (1, 65535),
           'mid_side': (0, 1), 'version': (2, 3), 'ridge': (0, 65535), 'repeat': (0, 1)}

_L.dcxa_encode.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.POINTER(_Params),
                           ctypes.POINTER(_u8p), ctypes.POINTER(ctypes.c_size_t)]
_L.dcxa_packet_info.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_int),
                                ctypes.POINTER(ctypes.c_int)]
_L.dcxa_decode.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_void_p, ctypes.c_size_t]
_L.dcxa_set_simd.argtypes = [ctypes.c_int]
_L.dcxa_set_simd.restype = None


def _params(order=12, short_taps=32, long_taps=0, refresh=64, mid_side=True, version=3, ridge=100, repeat=False):
    """the FFmpeg encoder's options (-dcxa_version is `version`)"""
    values = dict(order=order, short_taps=short_taps, long_taps=long_taps, refresh=refresh, mid_side=mid_side,
                  version=version, ridge=ridge, repeat=repeat)
    for name, v in values.items():
        lo, hi = _RANGES[name]
        if not lo <= int(v) <= hi:
            raise ValueError('%s must be in %d..%d, got %r' % (name, lo, hi, v))
    if values['repeat'] and values['version'] < 3:
        raise ValueError('repeat needs version 3')
    return _Params(**{k: int(v) for k, v in values.items()})


def _prepare(pcm, bits):
    """-> (contiguous array of shape (samples, channels), bits per sample)"""
    a = np.asarray(pcm)
    if a.dtype.kind != 'i' or a.dtype.itemsize not in (2, 4):
        raise TypeError('audio must be an int16 or int32 array, got %s (dcxa stores integer samples only)' % a.dtype)
    a = np.ascontiguousarray(a, dtype=np.int16 if a.dtype.itemsize == 2 else np.int32)
    if a.ndim == 1:
        a = a[:, None]
    if a.ndim != 2 or not 1 <= a.shape[1] <= _MAX_CHANNELS:
        raise ValueError('audio must have shape (samples,) or (samples, channels) with 1..%d channels, got %s'
                         % (_MAX_CHANNELS, np.shape(pcm)))
    if not a.shape[0]:
        raise ValueError('no samples')
    if a.dtype == np.int16:
        if bits not in (None, 16):
            raise ValueError('an int16 array holds 16-bit audio, not %r-bit' % bits)
        return a, 16
    if bits not in (None, 24, 32):
        raise ValueError('an int32 array holds 24-bit or 32-bit audio, not %r-bit (for 16-bit pass int16)' % bits)
    if bits != 32:
        low = bool(np.bitwise_and(a, 255).any())
        if bits == 24 and low:
            raise ValueError('bits=24 takes int32 samples left-justified (low 8 bits zero); shift them left by 8')
        bits = 32 if low else 24
    return a, bits


def _encode(a, bits, params):
    out, size = _u8p(), ctypes.c_size_t()
    _check(_L.dcxa_encode(a.ctypes.data, a.shape[0], a.shape[1], bits, ctypes.byref(params),
                          ctypes.byref(out), ctypes.byref(size)))
    return _take(out, size)


def _info(packet):
    samples, bits = ctypes.c_int(), ctypes.c_int()
    _check(_L.dcxa_packet_info(packet, len(packet), ctypes.byref(samples), ctypes.byref(bits)))
    return samples.value, bits.value


def _decode(packet, channels, out):
    """decode into out, an array of shape (samples of this packet, channels) with the packet's dtype"""
    _check(_L.dcxa_decode(packet, len(packet), channels, out.ctypes.data, out.shape[0]))


def encode_audio(pcm, bits=None, **options):
    """one dcxa packet (identical to an FFmpeg dcxa packet) from up to 2^20 samples per channel.

    bits: 16 for int16; 24 or 32 for int32 (default: 24 if the low 8 bits of every sample are zero, else 32).
    options: order, short_taps, long_taps, refresh, mid_side, version, ridge, repeat, as in FFmpeg. The channel count
    is not stored in a packet: keep it for decode_audio."""
    a, bits = _prepare(pcm, bits)
    if a.shape[0] > _MAX_SAMPLES:
        raise ValueError('a packet holds at most %d samples per channel; use save_audio' % _MAX_SAMPLES)
    return _encode(a, bits, _params(**options))


def decode_audio(packet, channels=1):
    """one packet -> int16 or int32 array, (samples,) for one channel or (samples, channels)"""
    packet = bytes(packet)
    if not 1 <= channels <= _MAX_CHANNELS:
        raise ValueError('channels must be 1..%d' % _MAX_CHANNELS)
    samples, bits = _info(packet)
    out = np.empty((samples, channels), dtype=np.int16 if bits == 16 else np.int32)
    _decode(packet, channels, out)
    return out[:, 0] if channels == 1 else out


def _in_order(fn, jobs, threads):
    """fn(job) for every job on `threads` threads, results in the order of the jobs, few jobs in flight"""
    nt = int(threads) if threads else (os.cpu_count() or 1)
    if nt <= 1:
        for j in jobs:
            yield fn(j)
        return
    with ThreadPoolExecutor(nt) as ex:          # the library releases the GIL while it codes
        q = deque()
        for j in jobs:
            q.append(ex.submit(fn, j))
            if len(q) >= 2 * nt:
                yield q.popleft().result()
        while q:
            yield q.popleft().result()


# ------------------------------------------------------------------ MP4: the boxes that one audio track needs
def _box(kind, *parts):
    data = b''.join(parts)
    return struct.pack('>I', 8 + len(data)) + kind + data


def _full(kind, version, flags, *parts):
    return _box(kind, struct.pack('>I', (version << 24) | flags), *parts)


_MATRIX = struct.pack('>9I', 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000)


def _moov(rate, channels, bits, sizes, offsets, durations):
    total = sum(durations)
    ms = (total * 1000 + rate - 1) // rate
    if total > 0xFFFFFFFF or ms > 0xFFFFFFFF:
        raise ValueError('audio too long for one file')
    runs = []
    for d in durations:
        if runs and runs[-1][1] == d:
            runs[-1][0] += 1
        else:
            runs.append([1, d])
    entry = _box(b'dcxa', bytes(6), struct.pack('>H', 1),                       # data reference
                 struct.pack('>HHIHHHHI', 0, 0, 0, channels, bits, 0, 0, rate << 16 if rate <= 0xFFFF else 0))
    big = offsets[-1] > 0xFFFFFFFF
    stbl = _box(b'stbl',
                _full(b'stsd', 0, 0, struct.pack('>I', 1), entry),
                _full(b'stts', 0, 0, struct.pack('>I', len(runs)), b''.join(struct.pack('>II', *r) for r in runs)),
                _full(b'stsc', 0, 0, struct.pack('>IIII', 1, 1, 1, 1)),           # one packet per chunk
                _full(b'stsz', 0, 0, struct.pack('>II', 0, len(sizes)), struct.pack('>%dI' % len(sizes), *sizes)),
                _full(b'co64' if big else b'stco', 0, 0, struct.pack('>I', len(offsets)),
                      struct.pack('>%d%s' % (len(offsets), 'Q' if big else 'I'), *offsets)))
    minf = _box(b'minf', _full(b'smhd', 0, 0, bytes(4)),
                _box(b'dinf', _full(b'dref', 0, 0, struct.pack('>I', 1), _full(b'url ', 0, 1))), stbl)
    mdia = _box(b'mdia',
                _full(b'mdhd', 0, 0, struct.pack('>IIIIHH', 0, 0, rate, total, 0x55C4, 0)),
                _full(b'hdlr', 0, 0, bytes(4), b'soun', bytes(12), b'SoundHandler\0'),
                minf)
    tkhd = _full(b'tkhd', 0, 3, struct.pack('>IIIII', 0, 0, 1, 0, ms), bytes(8),
                 struct.pack('>HHHH', 0, 1, 0x0100, 0), _MATRIX, bytes(8))
    mvhd = _full(b'mvhd', 0, 0, struct.pack('>IIIIIH', 0, 0, 1000, ms, 0x10000, 0x0100), bytes(10), _MATRIX,
                 bytes(24), struct.pack('>I', 2))
    return _box(b'moov', mvhd, _box(b'trak', tkhd, mdia))


def save_audio(path, pcm, sample_rate, bits=None, frame_size=None, threads=0, **options):
    """write an MP4 file with one dcxa track (use the name .mp4 or .mov); FFmpeg with dcxa reads it.

    sample_rate: in Hz. bits and options: as for encode_audio. frame_size: samples per packet (default 131072, or
    2^20 with repeat=True). threads: packets coded in parallel, 0 = one per CPU; the file is the same for any value."""
    a, bits = _prepare(pcm, bits)
    params = _params(**options)
    rate = int(sample_rate)
    if rate != sample_rate or not 1 <= rate <= 0x7FFFFFFF:
        raise ValueError('sample_rate must be a positive whole number of Hz, got %r' % sample_rate)
    step = int(frame_size) if frame_size else (1 << 20 if params.repeat else _PACKET_SAMPLES)
    if not 1 <= step <= _MAX_SAMPLES:
        raise ValueError('frame_size must be 1..%d' % _MAX_SAMPLES)
    starts = range(0, a.shape[0], step)
    sizes, offsets, durations = [], [], [min(step, a.shape[0] - s) for s in starts]
    with open(path, 'wb') as f:
        f.write(_box(b'ftyp', b'isom', struct.pack('>I', 0x200), b'isomiso2mp41'))
        mdat = f.tell()
        f.write(_box(b'free') + struct.pack('>I', 0) + b'mdat')        # room for a 64-bit size
        for packet in _in_order(lambda s: _encode(a[s:s + step], bits, params), starts, threads):
            offsets.append(f.tell())
            sizes.append(len(packet))
            f.write(packet)
        end = f.tell()
        f.write(_moov(rate, a.shape[1], bits, sizes, offsets, durations))
        if end - (mdat + 8) <= 0xFFFFFFFF:
            f.seek(mdat + 8)
            f.write(struct.pack('>I', end - (mdat + 8)))
        else:
            f.seek(mdat)
            f.write(struct.pack('>I4sQ', 1, b'mdat', end - mdat))


def _children(data, start=0, end=None):
    """(type, body) of every box in data[start:end]"""
    end = len(data) if end is None else end
    while start + 8 <= end:
        size, kind = struct.unpack_from('>I4s', data, start)
        head = 8
        if size == 1 and start + 16 <= end:
            size, head = struct.unpack_from('>Q', data, start + 8)[0], 16
        elif size == 0:
            size = end - start
        if size < head or start + size > end:
            raise DcxError('damaged MP4 file: a box does not fit in its parent')
        yield kind, data[start + head:start + size]
        start += size


def _child(data, *path):
    for kind in path:
        data = next((body for k, body in _children(data) if k == kind), None)
        if data is None:
            return None
    return data


def _read_moov(f):
    length = f.seek(0, os.SEEK_END)
    pos = 0
    while pos + 8 <= length:
        f.seek(pos)
        size, kind = struct.unpack('>I4s', f.read(8))
        head = 8
        if size == 1:
            size, head = struct.unpack('>Q', f.read(8))[0], 16
        elif size == 0:
            size = length - pos
        if pos == 0 and kind not in (b'ftyp', b'moov', b'mdat', b'wide', b'free', b'skip'):
            raise DcxError('not an MP4 or MOV file')
        if kind == b'moov':
            if size < head or pos + size > length:
                raise DcxError('damaged or cut-off MP4 file')
            return f.read(size - head), length
        if size < head:
            break
        pos += size
    raise DcxError('no index (moov) in the file: not an MP4 or MOV file, or its writing did not finish')


def _track(f):
    """the first dcxa track: (sample rate, channels, [(offset, size)], samples to drop at the start)"""
    try:
        moov, length = _read_moov(f)
        for kind, trak in _children(moov):
            if kind != b'trak':
                continue
            stbl = _child(trak, b'mdia', b'minf', b'stbl')
            stsd = stbl and _child(stbl, b'stsd')
            if not stsd or len(stsd) < 44 or stsd[12:16] != b'dcxa':
                continue
            entry = next(_children(stsd, 8))[1]
            version = struct.unpack_from('>H', entry, 8)[0]
            if version == 2:                    # QuickTime's long form: rate as a double, channels as 32 bits
                rate = int(struct.unpack_from('>d', entry, 32)[0])
                channels = struct.unpack_from('>I', entry, 40)[0]
            else:
                channels = struct.unpack_from('>H', entry, 16)[0]
                rate = struct.unpack_from('>I', entry, 24)[0] >> 16
            mdhd = _child(trak, b'mdia', b'mdhd')
            timescale = struct.unpack_from('>I', mdhd, 20 if mdhd[0] == 1 else 12)[0]
            rate = rate or timescale
            if not 1 <= channels <= _MAX_CHANNELS or not rate or not timescale:
                raise DcxError('damaged MP4 file: %d channels, %d Hz' % (channels, rate))

            stsz = _child(stbl, b'stsz')
            fixed, count = struct.unpack_from('>II', stsz, 4)
            if count > length or (not fixed and len(stsz) < 12 + 4 * count):
                raise DcxError('damaged MP4 file: packet sizes')
            sizes = [fixed] * count if fixed else struct.unpack_from('>%dI' % count, stsz, 12)
            stco, wide = _child(stbl, b'stco'), False
            if stco is None:
                stco, wide = _child(stbl, b'co64'), True
            chunks = struct.unpack_from('>I', stco, 4)[0]
            offsets = struct.unpack_from('>%d%s' % (chunks, 'Q' if wide else 'I'), stco, 8)
            stsc = _child(stbl, b'stsc')
            runs = [struct.unpack_from('>III', stsc, 8 + 12 * i)
                    for i in range(struct.unpack_from('>I', stsc, 4)[0])]
            packets, i = [], 0
            for n, (first, per_chunk, _desc) in enumerate(runs):
                last = runs[n + 1][0] - 1 if n + 1 < len(runs) else chunks
                for chunk in range(first - 1, last):
                    at = offsets[chunk]
                    for _ in range(min(per_chunk, count - i)):
                        if at + sizes[i] > length:
                            raise DcxError('damaged or cut-off MP4 file: a packet ends after the file')
                        packets.append((at, sizes[i]))
                        at += sizes[i]
                        i += 1
            if _child(moov, b'mvex') is not None:
                raise DcxError('fragmented MP4 is not read; rewrite it with ffmpeg -i in.mp4 -c copy out.mp4')
            if i != count:
                raise DcxError('damaged MP4 file: packets without a place in the file')

            skip = 0                            # an edit list (ffmpeg -ss ... -c copy) may start inside a packet
            elst = _child(trak, b'edts', b'elst')
            if elst:
                long_form = elst[0] == 1
                for k in range(struct.unpack_from('>I', elst, 4)[0]):
                    media = (struct.unpack_from('>q', elst, 8 + 20 * k + 8) if long_form
                             else struct.unpack_from('>i', elst, 8 + 12 * k + 4))[0]
                    if media >= 0:              # -1: an empty edit (a delay), which holds no samples
                        skip = media * rate // timescale
                        break
            return rate, channels, packets, skip
    except (struct.error, IndexError, TypeError, StopIteration):
        raise DcxError('damaged MP4 file')
    raise DcxError('no dcxa audio track in the file')


def _read(f, offset, size):
    f.seek(offset)
    data = f.read(size)
    if len(data) < size:
        raise DcxError('cut-off file')
    return data


def _headers(f, packets):
    """(samples, bits) of every packet, from its header alone"""
    return [_info(_read(f, offset, min(size, 64))) for offset, size in packets]


def audio_info(path):
    """AudioInfo(sample_rate, channels, bits, samples) of the dcxa track of an .mp4 / .mov file, without decoding"""
    with open(path, 'rb') as f:
        rate, channels, packets, skip = _track(f)
        heads = _headers(f, packets)
    total = sum(n for n, _ in heads)
    return AudioInfo(rate, channels, max((b for _, b in heads), default=0), max(total - skip, 0))


def load_audio(path, threads=0):
    """(array, sample_rate) of the dcxa track of an .mp4 / .mov file, as ``ffmpeg -i path`` decodes it.

    int16 for 16-bit audio, int32 for 24-bit (upper 24 bits) and 32-bit; (samples,) for one channel, else
    (samples, channels). threads: packets decoded in parallel, 0 = one per CPU."""
    with open(path, 'rb') as f:
        rate, channels, packets, skip = _track(f)
        if not packets:
            raise DcxError('the dcxa track holds no packets')
        heads = _headers(f, packets)
        if len({b == 16 for _, b in heads}) > 1:
            raise DcxError('packets of 16-bit and of wider audio in one track')
        starts = np.cumsum([0] + [n for n, _ in heads])
        out = np.empty((int(starts[-1]), channels), dtype=np.int16 if heads[0][1] == 16 else np.int32)

        def jobs():
            for k, (offset, size) in enumerate(packets):
                yield k, _read(f, offset, size)         # read on the calling thread, decode on the others

        for _ in _in_order(lambda j: _decode(j[1], channels, out[starts[j[0]]:starts[j[0] + 1]]), jobs(), threads):
            pass
    out = out[skip:]
    return (out[:, 0] if channels == 1 else out), rate
