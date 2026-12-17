# libdcx: standalone dcx / dcxv library. Copyright (c) 2026 Sofia Budman. GPL-2.0-or-later or commercial (LICENSE.md).
# make            -> libdcx.a and libdcx.so (macOS: make SO=libdcx.dylib); programs using libdcx.a link with -pthread
# -ffp-contract=off is required: encoder and decoder must do the same floating-point arithmetic.
CC ?= cc
CFLAGS ?= -O2
CFLAGS += -ffp-contract=off -fvisibility=hidden -fPIC -pthread -Wall -Wextra
LDLIBS += -pthread
SO ?= libdcx.so
all: libdcx.a $(SO)
dcx.o: dcx.c dcx.h ../dcx/dcx_core.h ../dcx/dcxv_core.h ../dcx/dcxv_template.h ../dcx/dcxv3.h ../dcx/dcxv3_template.h ../dcx/dcxv3_avx2.h ../dcx/dcxv3_neon.h ../dcx/dcxv3_drv.h
	$(CC) $(CFLAGS) -c dcx.c -o dcx.o
libdcx.a: dcx.o
	$(AR) rcs $@ dcx.o
$(SO): dcx.o
	$(CC) -shared -o $@ dcx.o $(LDLIBS)
clean:
	rm -f dcx.o libdcx.a libdcx.so libdcx.dylib
.PHONY: all clean
