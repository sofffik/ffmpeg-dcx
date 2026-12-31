"""dcx / dcxv / dcxa lossless codecs for NumPy (bindings to libdcx).

Copyright (c) 2026 Sofia Budman. Dual-licensed: GPL-2.0-or-later or a commercial license from the author (LICENSE.md).

Depth (32-bit float, every frame on its own)::

    blob = dcx.encode_depth(depth)                  # 2-D float32 array -> bytes
    depth2 = dcx.decode_depth(blob, width, height)  # bit-exact (NaN, -0.0 included)
    dcx.save_depth("clip.dcx", frames)              # same file format as the dcx command-line tool
    frames = list(dcx.load_depth("clip.dcx"))

Video (8-bit and 10-bit planar YUV / grey, motion-compensated)::

    enc = dcx.VideoEncoder(1920, 1080, "yuv420p10", gop=250, slices=8)
    packet, key = enc.encode(y, u, v)               # bytes identical to ffmpeg -c:v dcxv with the same -g / -slices
    dec = dcx.VideoDecoder(1920, 1080)
    y2, u2, v2 = dec.decode(packet)

Audio (16-, 24-, 32-bit integer PCM, 1..64 channels; see dcx/audio.py)::

    dcx.save_audio("take.mp4", pcm, 48000)          # int16 or int32, (samples,) or (samples, channels)
    pcm2, rate = dcx.load_audio("take.mp4")         # bit-exact; the same files as ffmpeg -c:a dcxa
"""
import ctypes
import os
import struct
import sys

import numpy as np

__all__ = ['encode_depth', 'decode_depth', 'save_depth', 'load_depth', 'VideoEncoder', 'VideoDecoder',
           'save_video', 'load_video', 'encode_audio', 'decode_audio', 'save_audio', 'load_audio', 'audio_info',
           'AudioInfo', 'FORMATS', 'version', 'DcxError']

FORMATS = {'yuv420p': 1, 'yuv422p': 2, 'yuv444p': 3, 'gray': 4,
           'yuv420p10': 5, 'yuv422p10': 6, 'yuv444p10': 7, 'gray10': 8}
_NAMES = {v: k for k, v in FORMATS.items()}
_ERRORS = {-1: 'invalid argument', -2: 'out of memory', -3: 'corrupt or unsupported data',
           -4: 'a non-key packet came before the first keyframe',
           -5: 'the library was compiled with fused multiply-add; rebuild it with -ffp-contract=off'}


class DcxError(RuntimeError):
    pass


def _load():
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '_lib')
    names = {'win32': ['dcx.dll'], 'darwin': ['libdcx.dylib']}.get(sys.platform, ['libdcx.so'])
    for n in names:
        p = os.path.join(here, n)
        if os.path.exists(p):
            return ctypes.CDLL(p)
    raise ImportError('libdcx not found in %s; build it with python build_lib.py' % here)


_L = _load()
_u8p = ctypes.POINTER(ctypes.c_uint8)
_L.dcx_version.restype = ctypes.c_char_p
_L.dcx_free.argtypes = [ctypes.c_void_p]
_L.dcx_depth_encode.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_ssize_t,
                                ctypes.POINTER(_u8p), ctypes.POINTER(ctypes.c_size_t)]
_L.dcx_depth_decode.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_ssize_t]
_L.dcxv_encoder_create.restype = ctypes.c_void_p
_L.dcxv_encoder_create.argtypes = [ctypes.c_int] * 6
_L.dcxv_encode.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(_u8p),
                           ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_int)]
_L.dcxv_encoder_free.argtypes = [ctypes.c_void_p]
_L.dcxv_encoder_set_version.argtypes = [ctypes.c_void_p, ctypes.c_int]
_L.dcxv_decoder_create.restype = ctypes.c_void_p
_L.dcxv_decoder_create.argtypes = [ctypes.c_int, ctypes.c_int]
_L.dcxv_decoder_set_threads.argtypes = [ctypes.c_void_p, ctypes.c_int]
_L.dcxv_decode.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_void_p,
                           ctypes.POINTER(ctypes.c_int)]
_L.dcxv_packet_format.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
_L.dcxv_decoder_free.argtypes = [ctypes.c_void_p]


def version():
    return _L.dcx_version().decode()


def _check(rc):
    if rc < 0:
        raise DcxError(_ERRORS.get(rc, 'error %d' % rc))
    return rc


def _take(ptr, size):
    try:
        return ctypes.string_at(ptr, size.value)
    finally:
        _L.dcx_free(ptr)


# ------------------------------------------------------------------ depth
def encode_depth(depth):
    """2-D float32 array -> bytes (one dcx sample, identical to an FFmpeg dcx packet)"""
    a = np.ascontiguousarray(depth, dtype=np.float32)
    if a.ndim != 2:
        raise ValueError('depth must be a 2-D array')
    out, size = _u8p(), ctypes.c_size_t()
    _check(_L.dcx_depth_encode(a.ctypes.data, a.shape[1], a.shape[0], a.shape[1], ctypes.byref(out), ctypes.byref(size)))
    return _take(out, size)


def decode_depth(blob, width, height):
    out = np.empty((height, width), dtype=np.float32)
    _check(_L.dcx_depth_decode(bytes(blob), len(blob), width, height, out.ctypes.data, width))
    return out


def save_depth(path, frames):
    """write frames to a .dcx file ("DCX1" | W | H | flags | per frame: size | sample), readable by `dcx decode`"""
    frames = iter(frames)
    first = np.asarray(next(frames), dtype=np.float32)
    h, w = first.shape
    with open(path, 'wb') as f:
        f.write(b'DCX1' + struct.pack('<III', w, h, 0))
        for fr in [first] + [np.asarray(x, dtype=np.float32) for x in frames]:
            if fr.shape != (h, w):
                raise ValueError('all frames must have the same size')
            b = encode_depth(fr)
            f.write(struct.pack('<I', len(b)) + b)


def load_depth(path, threads=0):
    """yield the frames of a .dcx file as float32 arrays, in order (stops at an incomplete last frame).
    threads: frames decoded in parallel (each frame is coded on its own), 0 = one per CPU (default), 1 = one at a
    time on the calling thread. Same frames for any value."""
    nt = int(threads) if threads else (os.cpu_count() or 1)
    with open(path, 'rb') as f:
        if f.read(4) != b'DCX1':
            raise DcxError('not a .dcx file')
        w, h, _flags = struct.unpack('<III', f.read(12))

        def blobs():
            while True:
                hdr = f.read(4)
                if len(hdr) < 4:
                    return
                n = struct.unpack('<I', hdr)[0]
                b = f.read(n)
                if len(b) < n:
                    return
                yield b

        if nt <= 1:
            for b in blobs():
                yield decode_depth(b, w, h)
            return
        from collections import deque
        from concurrent.futures import ThreadPoolExecutor
        with ThreadPoolExecutor(nt) as ex:              # the library releases the GIL while it decodes
            q = deque()
            for b in blobs():
                q.append(ex.submit(decode_depth, b, w, h))
                if len(q) >= 2 * nt:                    # at most 2 frames per thread in flight
                    yield q.popleft().result()
            while q:
                yield q.popleft().result()


# ------------------------------------------------------------------ video
def _plane_shapes(w, h, fmt):
    kind = (fmt - 1) % 4
    if kind == 3:
        return [(h, w)]
    cw = (w + 1) // 2 if kind in (0, 1) else w
    ch = (h + 1) // 2 if kind == 0 else h
    return [(h, w), (ch, cw), (ch, cw)]


class VideoEncoder:
    """dcxv encoder. format: one of FORMATS. Planes: uint8 for 8-bit formats, uint16 (0..1023) for 10-bit ones.
    version: bitstream version, 3 (default since 1.4; decodes 5-14x faster than 2 on x86-64 with AVX2, about +0.5 %
    size; needs libdcx 1.3 or later to decode) or 2."""

    def __init__(self, width, height, format='yuv420p', gop=12, slices=12, exhaustive=False, version=3):
        self.fmt = FORMATS[format] if isinstance(format, str) else int(format)
        self.width, self.height = width, height
        self.dtype = np.uint16 if self.fmt >= 5 else np.uint8
        self.shapes = _plane_shapes(width, height, self.fmt)
        self._h = _L.dcxv_encoder_create(width, height, self.fmt, gop, slices, 1 if exhaustive else 0)
        if not self._h:
            raise DcxError('cannot create the encoder (size or format)')
        _check(_L.dcxv_encoder_set_version(self._h, int(version)))

    def encode(self, *planes):
        """encode the next frame; returns (packet bytes, is_keyframe)"""
        if len(planes) != len(self.shapes):
            raise ValueError('expected %d planes' % len(self.shapes))
        arrs = []
        for p, s in zip(planes, self.shapes):
            a = np.ascontiguousarray(p, dtype=self.dtype)
            if a.shape != s:
                raise ValueError('plane shape %s, expected %s' % (a.shape, s))
            arrs.append(a)
        ptrs = (ctypes.c_void_p * 3)(*([a.ctypes.data for a in arrs] + [None] * (3 - len(arrs))))
        strides = (ctypes.c_ssize_t * 3)(*([a.strides[0] for a in arrs] + [0] * (3 - len(arrs))))
        out, size, key = _u8p(), ctypes.c_size_t(), ctypes.c_int()
        _check(_L.dcxv_encode(self._h, ptrs, strides, ctypes.byref(out), ctypes.byref(size), ctypes.byref(key)))
        return _take(out, size), bool(key.value)

    def close(self):
        if self._h:
            _L.dcxv_encoder_free(self._h)
            self._h = None

    __del__ = close


class VideoDecoder:
    def __init__(self, width, height, threads=0):
        """threads: decoding threads, 0 = one per CPU (default), 1 = the calling thread only. Same frames for any
        value; a stream decodes on at most as many threads as it has slices."""
        self.width, self.height = width, height
        self._h = _L.dcxv_decoder_create(width, height)
        if not self._h:
            raise DcxError('cannot create the decoder')
        _check(_L.dcxv_decoder_set_threads(self._h, int(threads)))

    def decode(self, packet):
        """decode one packet; returns a tuple of planes (uint8 or uint16 arrays)"""
        packet = bytes(packet)
        fmt = _check(_L.dcxv_packet_format(packet, len(packet)))
        dt = np.uint16 if fmt >= 5 else np.uint8
        arrs = [np.empty(s, dtype=dt) for s in _plane_shapes(self.width, self.height, fmt)]
        ptrs = (ctypes.c_void_p * 3)(*([a.ctypes.data for a in arrs] + [None] * (3 - len(arrs))))
        strides = (ctypes.c_ssize_t * 3)(*([a.strides[0] for a in arrs] + [0] * (3 - len(arrs))))
        _check(_L.dcxv_decode(self._h, packet, len(packet), ptrs, strides, None))
        return tuple(arrs)

    def close(self):
        if self._h:
            _L.dcxv_decoder_free(self._h)
            self._h = None

    __del__ = close


def save_video(path, width, height, format, packets):
    """write packets to a .dcxv stream file ("DCXV" | W | H | format | per packet: size | bytes).
    For .mp4 / .mkv use FFmpeg with the dcx patch instead."""
    fmt = FORMATS[format] if isinstance(format, str) else int(format)
    with open(path, 'wb') as f:
        f.write(b'DCXV' + struct.pack('<III', width, height, fmt))
        for p in packets:
            f.write(struct.pack('<I', len(p)) + p)


def load_video(path, threads=0):
    """yield decoded frames (tuples of planes) from a .dcxv stream file (threads: as for VideoDecoder)"""
    with open(path, 'rb') as f:
        if f.read(4) != b'DCXV':
            raise DcxError('not a .dcxv file')
        w, h, _fmt = struct.unpack('<III', f.read(12))
        dec = VideoDecoder(w, h, threads)
        while True:
            hdr = f.read(4)
            if len(hdr) < 4:
                return
            n = struct.unpack('<I', hdr)[0]
            b = f.read(n)
            if len(b) < n:
                return
            yield dec.decode(b)


from .audio import AudioInfo, audio_info, decode_audio, encode_audio, load_audio, save_audio  # noqa: E402
