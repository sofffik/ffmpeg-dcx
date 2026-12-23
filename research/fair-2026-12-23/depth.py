"""dcx against other lossless coders of 32-bit float images, on the depth maps of MPI Sintel (training set, 23 scenes, 1024x436, float32).
10 frames of every scene, evenly spaced. One thread; every file is decoded and compared bit for bit. Prints CSV and totals.
usage: python depth.py SINTEL.zip libdcx.so"""
import collections, ctypes as C, io, os, struct, sys, tempfile, time, zipfile
import numpy as np, imagecodecs as ic, tifffile, OpenEXR, zstandard, fpzip
from pcodec import standalone, ChunkConfig
z = zipfile.ZipFile(sys.argv[1]); L = C.CDLL(os.path.abspath(sys.argv[2])); tmp = tempfile.mkdtemp()
L.dcx_depth_encode.argtypes = [C.c_void_p, C.c_int, C.c_int, C.c_ssize_t, C.POINTER(C.c_void_p), C.POINTER(C.c_size_t)]
L.dcx_depth_decode.argtypes = [C.c_char_p, C.c_size_t, C.c_int, C.c_int, C.c_void_p, C.c_ssize_t]; L.dcx_free.argtypes = [C.c_void_p]
def dcx_e(a):
    p, n = C.c_void_p(), C.c_size_t(); r = L.dcx_depth_encode(a.ctypes.data, a.shape[1], a.shape[0], a.shape[1], C.byref(p), C.byref(n)); assert r == 0, r
    b = C.string_at(p, n.value); L.dcx_free(p); return b
def dcx_d(b, a): o = np.empty_like(a); assert L.dcx_depth_decode(b, len(b), a.shape[1], a.shape[0], o.ctypes.data, a.shape[1]) == 0; return o
def exr(comp):
    def e(a):
        p = os.path.join(tmp, 'x.exr'); OpenEXR.File({'compression': comp, 'type': OpenEXR.scanlineimage}, {'Z': a}).write(p); return open(p, 'rb').read()
    def d(b, a): p = os.path.join(tmp, 'y.exr'); open(p, 'wb').write(b); return OpenEXR.File(p).channels()['Z'].pixels
    return e, d
def tif(comp, lv):
    def e(a): f = io.BytesIO(); tifffile.imwrite(f, a, compression=comp, compressionargs={'level': lv}, predictor=3, rowsperstrip=a.shape[0]); return f.getvalue()
    return e, lambda b, a: tifffile.imread(io.BytesIO(b))
K = collections.OrderedDict(dcx=(dcx_e, dcx_d), openexr_zip=exr(OpenEXR.ZIP_COMPRESSION), openexr_piz=exr(OpenEXR.PIZ_COMPRESSION), openexr_zips=exr(OpenEXR.ZIPS_COMPRESSION),
    tiff_float_zstd19=tif('zstd', 19), tiff_float_deflate9=tif('deflate', 9),
    jpegxl_e7=(lambda a: ic.jpegxl_encode(a, lossless=True, effort=7, numthreads=1), lambda b, a: ic.jpegxl_decode(b)),
    jpegxl_e9=(lambda a: ic.jpegxl_encode(a, lossless=True, effort=9, numthreads=1), lambda b, a: ic.jpegxl_decode(b)),
    fpzip=(lambda a: fpzip.compress(a, precision=0, order='C'), lambda b, a: fpzip.decompress(b, order='C')),
    pcodec_l12=(lambda a: standalone.simple_compress(a.ravel(), ChunkConfig(compression_level=12)), lambda b, a: standalone.simple_decompress(b)),
    zstd19=(lambda a: zstandard.compress(a.tobytes(), 19), lambda b, a: np.frombuffer(zstandard.decompress(b), a.dtype)))
S = collections.defaultdict(list)
for n in sorted(z.namelist()):
    if n.endswith('.dpt') and '/depth/' in n: S[n.split('/')[-2]].append(n)
print('scenes', len(S), 'files', sum(map(len, S.values()))); T = collections.defaultdict(lambda: [0, 0., 0., 0]); per = collections.defaultdict(lambda: collections.defaultdict(int)); raw = 0; nf = 0
print('scene,frame,codec,bytes,exact')
for s, F in S.items():
    for n in [F[int(i)] for i in np.linspace(0, len(F) - 1, min(10, len(F))).round()]:
        b = z.read(n); m, w, h = struct.unpack('<fii', b[:12]); assert abs(m - 202021.25) < 1e-3; a = np.frombuffer(b, '<f4', w * h, 12).reshape(h, w).copy(); raw += a.nbytes; nf += 1; per[s]['raw'] += a.nbytes
        for k, (e, d) in K.items():
            try: t0 = time.perf_counter(); c = e(a); t1 = time.perf_counter(); o = np.asarray(d(c, a)); t2 = time.perf_counter(); ok = o.astype('<f4').tobytes() == a.tobytes() and o.dtype == a.dtype
            except Exception as x: print('ERROR', k, repr(x)[:200]); T[k][3] += 1; continue
            print('%s,%s,%s,%d,%s' % (s, n.split('/')[-1], k, len(c), ok)); T[k][0] += len(c); T[k][1] += t1 - t0; T[k][2] += t2 - t1; T[k][3] += not ok; per[s][k] += len(c)
print('\nTOTAL %d frames, %.1f MB raw' % (nf, raw / 1e6)); D = T['dcx'][0]
for k, (by, e, d, bad) in T.items(): print('%-20s %9.3f MB  %6.2f %% of raw  against dcx %+7.2f %%  smaller than dcx in %2d of %d scenes  encode %6.1f ms  decode %6.1f ms a frame  not exact %d' % (k, by / 1e6, 100 * by / raw, 100 * (by / D - 1), sum(per[s][k] < per[s]['dcx'] for s in per), len(per), 1e3 * e / nf, 1e3 * d / nf, bad))
print('\nper scene, % of raw:', ' '.join(K))
for s in per: print('%-14s' % s, ' '.join('%6.2f' % (100 * per[s][k] / per[s]['raw']) for k in K))
import importlib.metadata as im
print({p: im.version(p) for p in ('OpenEXR', 'imagecodecs', 'tifffile', 'zstandard', 'fpzip', 'pcodec', 'numpy')}, ic.jpegxl_version())
