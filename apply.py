"""Add the dcx codecs to an official FFmpeg source tree (tested on n7.1).
Copyright (c) 2026 Sofia Budman, GPL-2.0-or-later or commercial license (see LICENSE.md).
  dcx  : lossless 32-bit float depth (every frame independent) and 8-bit planar colour (intra)
  dcxv : lossless planar colour video, 8-bit and 10-bit, with previous-frame prediction (keyframe every -g frames)
  dcxa : lossless 16/24-bit multichannel audio (adaptive least squares + innovation sharing; every packet a self-contained ~3 s segment)
usage: python3 apply.py <path to ffmpeg source>
Each edit is anchored on one exact line; the script stops if an anchor is missing or appears more than once."""
import shutil, sys, pathlib

src = pathlib.Path(sys.argv[1]); here = pathlib.Path(__file__).parent / "dcx"

def edit(rel, anchor, new, where):
    p = src / rel; raw = p.read_bytes().decode("utf-8")
    nl = "\r\n" if "\r\n" in raw else "\n"; t = raw.replace("\r\n", "\n")   # keep the file's own line endings
    if new in t:                                   # each edit is idempotent on its own
        print(f"{rel}: already patched"); return
    n = t.count(anchor)
    if n != 1: sys.exit(f"{rel}: anchor found {n} times, expected 1: {anchor!r}")
    t = t.replace(anchor, new + anchor if where == "before" else anchor + new)
    p.write_bytes(t.replace("\n", nl).encode("utf-8")); print(f"{rel}: patched")

for f in ("dcx_core.h", "dcx_formats.h", "dcxdec.c", "dcxenc.c", "dcxv_core.h", "dcxv_template.h", "dcxvdec.c", "dcxvenc.c",
          "dcxv3.h", "dcxv3_template.h", "dcxv3_avx2.h", "dcxv3_neon.h", "dcxv3_drv.h",
          "dcxaudio_core.h", "dcxaudio3_core.h", "dcxaudio3_pred.h", "dcxaudio3_repeat.h", "dcxaudio_tables.h", "dcxaudio_mt.h", "dcxadec.c", "dcxaenc.c"):
    shutil.copy(here / f, src / "libavcodec" / f)

edit("libavcodec/codec_id.h", '    /* various PCM "codecs" */\n    AV_CODEC_ID_FIRST_AUDIO = 0x10000,',
     "    AV_CODEC_ID_DCX,\n    AV_CODEC_ID_DCXV,\n\n", "before")
edit("libavcodec/codec_desc.c", '    /* various PCM "codecs" */',
     "    {\n"
     "        .id        = AV_CODEC_ID_DCX,\n"
     "        .type      = AVMEDIA_TYPE_VIDEO,\n"
     '        .name      = "dcx",\n'
     '        .long_name = NULL_IF_CONFIG_SMALL("dcx lossless (float32 depth, 8-bit planar colour)"),\n'
     "        .props     = AV_CODEC_PROP_INTRA_ONLY | AV_CODEC_PROP_LOSSLESS,\n"
     "    },\n"
     "    {\n"
     "        .id        = AV_CODEC_ID_DCXV,\n"
     "        .type      = AVMEDIA_TYPE_VIDEO,\n"
     '        .name      = "dcxv",\n'
     '        .long_name = NULL_IF_CONFIG_SMALL("dcxv lossless video, 8-bit and 10-bit (dcx with motion-compensated prediction)"),\n'
     "        .props     = AV_CODEC_PROP_LOSSLESS,\n"
     "    },\n\n", "before")
edit("libavcodec/codec_id.h", "    /* subtitle codecs */\n    AV_CODEC_ID_FIRST_SUBTITLE",
     "    AV_CODEC_ID_DCXA,\n\n", "before")
edit("libavcodec/codec_desc.c", "    /* subtitle codecs */",
     "    {\n"
     "        .id        = AV_CODEC_ID_DCXA,\n"
     "        .type      = AVMEDIA_TYPE_AUDIO,\n"
     '        .name      = "dcxa",\n'
     '        .long_name = NULL_IF_CONFIG_SMALL("dcxa lossless audio"),\n'
     "        .props     = AV_CODEC_PROP_INTRA_ONLY | AV_CODEC_PROP_LOSSLESS,\n"
     "    },\n\n", "before")
edit("libavcodec/allcodecs.c", "extern const FFCodec ff_zmbv_decoder;\n",
     "extern const FFCodec ff_dcx_encoder;\nextern const FFCodec ff_dcx_decoder;\n"
     "extern const FFCodec ff_dcxv_encoder;\nextern const FFCodec ff_dcxv_decoder;\n"
     "extern const FFCodec ff_dcxa_encoder;\nextern const FFCodec ff_dcxa_decoder;\n", "after")
edit("libavcodec/Makefile", "OBJS-$(CONFIG_ZMBV_ENCODER)            += zmbvenc.o\n",
     "OBJS-$(CONFIG_DCX_DECODER)             += dcxdec.o\nOBJS-$(CONFIG_DCX_ENCODER)             += dcxenc.o\n"
     "OBJS-$(CONFIG_DCXV_DECODER)            += dcxvdec.o\nOBJS-$(CONFIG_DCXV_ENCODER)            += dcxvenc.o\n"
     "OBJS-$(CONFIG_DCXA_DECODER)            += dcxadec.o\nOBJS-$(CONFIG_DCXA_ENCODER)            += dcxaenc.o\n"
     "# dcx inner loops are written for the compiler to vectorize; FFmpeg's configure turns that off for gcc\n"
     "$(SUBDIR)dcxdec.o $(SUBDIR)dcxenc.o $(SUBDIR)dcxvdec.o $(SUBDIR)dcxvenc.o $(SUBDIR)dcxadec.o $(SUBDIR)dcxaenc.o: CFLAGS += -ftree-vectorize\n", "after")
edit("libavformat/isom_tags.c", "    { AV_CODEC_ID_RAWVIDEO, MKTAG('r', 'a', 'w', ' ') }, /* uncompressed RGB */\n",
     "    { AV_CODEC_ID_DCX,      MKTAG('d', 'c', 'x', '1') }, /* dcx lossless */\n"
     "    { AV_CODEC_ID_DCXV,     MKTAG('d', 'c', 'x', 'v') }, /* dcxv lossless video */\n", "after")
edit("libavformat/isom_tags.c", "    { AV_CODEC_ID_ALAC,            MKTAG('a', 'l', 'a', 'c') },\n",
     "    { AV_CODEC_ID_DCXA,            MKTAG('d', 'c', 'x', 'a') }, /* dcxa lossless audio */\n", "after")
edit("libavformat/movenc.c", "static const AVCodecTag codec_mp4_tags[] = {\n",
     "    { AV_CODEC_ID_DCX,             MKTAG('d', 'c', 'x', '1') },\n"
     "    { AV_CODEC_ID_DCXV,            MKTAG('d', 'c', 'x', 'v') },\n"
     "    { AV_CODEC_ID_DCXA,            MKTAG('d', 'c', 'x', 'a') },\n", "after")
# dcxa packets between keyframes depend on earlier packets: write the sync-sample table (stss) for it, as FFmpeg
# already does for TrueHD and MPEG-H audio, so that seeking lands on a real keyframe and is then trimmed exactly
edit("libavformat/movenc.c", "         track->par->codec_tag == MKTAG('r','t','p',' ')) &&\n"
     "        track->has_keyframes && track->has_keyframes < track->entry)\n"
     "        mov_write_stss_tag(pb, track, MOV_SYNC_SAMPLE);\n",
     "         track->par->codec_id == AV_CODEC_ID_DCXA ||\n", "before")
# store the real sample size (16/24) in the MP4 sample entry, as for FLAC and ALAC, so players know the format before decoding
edit("libavformat/movenc.c", "                track->par->codec_id == AV_CODEC_ID_ALAC) {\n"
     "                avio_wb16(pb, track->par->bits_per_raw_sample);\n",
     "                track->par->codec_id == AV_CODEC_ID_DCXA ||\n", "before")
print("done")
