CC     ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -fno-math-errno
LDLIBS ?= -lm

PREFIX    ?= $(HOME)/.local
BINDIR    ?= $(PREFIX)/bin
LADSPADIR ?= $(PREFIX)/lib/ladspa
CONFDIR   ?= $(HOME)/.config/huruverb/presets

SRC  = src/huruverb_dsp.c src/huruverb_presets.c \
       glue/glue_spectrum.c glue/glue_shared.c glue/glue_ladspa.c
HDRS = src/huruverb_dsp.h glue/glue_spectrum.h glue/glue_shared.h glue/glue_ladspa.h

all: huruverb huruverb.so tools/verb_harness tools/shared_lifecycle_check tools/smooth_check tools/hv_fs_check

huruverb: src/huruverb_cli.c $(SRC) $(HDRS)
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ src/huruverb_cli.c $(SRC) $(LDLIBS)

huruverb.so: src/huruverb_ladspa.c $(SRC) src/huruverb_shared.c $(HDRS) \
             src/huruverb_shared.h src/ladspa_min.h

	$(CC) $(CFLAGS) -Isrc -Iglue -fPIC -shared -o $@ src/huruverb_ladspa.c $(SRC) \
	    src/huruverb_shared.c $(LDLIBS)

tools/verb_harness: tools/verb_harness.c $(SRC) $(HDRS)
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/verb_harness.c $(SRC) $(LDLIBS)

# Loads huruverb.so the way PipeWire does: descriptor, bit-identical to CLI,
# live shared-file parametrisation, bypass transparent, meters move.
tools/hv_host_check: tools/hv_host_check.c $(SRC) src/huruverb_shared.c \
                     $(HDRS) src/huruverb_shared.h src/ladspa_min.h

	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/hv_host_check.c $(SRC) \
	    src/huruverb_shared.c -ldl $(LDLIBS)

tools/shared_lifecycle_check: tools/shared_lifecycle_check.c $(SRC) \
        src/huruverb_shared.c $(HDRS) src/huruverb_shared.h

	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/shared_lifecycle_check.c $(SRC) \
	    src/huruverb_shared.c $(LDLIBS)

tools/smooth_check: tools/smooth_check.c $(SRC) $(HDRS)
	$(CC) $(CFLAGS) -Isrc -Iglue -o $@ tools/smooth_check.c $(SRC) $(LDLIBS)

# Includes the DSP source to reach the static ER tap table; do not link $(SRC)
# as well or the symbols would be duplicated.
tools/hv_fs_check: tools/hv_fs_check.c src/huruverb_presets.c $(HDRS)
	$(CC) $(CFLAGS) -Isrc -o $@ tools/hv_fs_check.c src/huruverb_presets.c $(LDLIBS)

install: all
	install -Dm755 huruverb $(BINDIR)/huruverb
	install -Dm755 huruverb.so $(LADSPADIR)/huruverb.so
	install -Dm755 bin/huruverb-ctl $(BINDIR)/huruverb-ctl
	mkdir -p $(CONFDIR)
	install -m 644 presets/*.verb $(CONFDIR)/

install-gui:
	bin/gui-build
	install -d $(BINDIR) $(DATADIR)/applications $(ICONDIR)
	install -m 755 build/huruverb-gui $(BINDIR)/huruverb-gui
	install -m 644 pkgbuild/huruverb-gui.desktop $(DATADIR)/applications/huruverb-gui.desktop
	install -m 644 pkgbuild/huruverb-gui.svg $(ICONDIR)/huruverb-gui.svg

check: all tools/hv_host_check
	./tools/verb_harness
	./tools/smooth_check
	./tools/shared_lifecycle_check
	./tools/hv_fs_check
	./tools/hv_host_check

clean:
	rm -f huruverb huruverb.so tools/verb_harness tools/hv_host_check \
	      tools/shared_lifecycle_check tools/smooth_check tools/hv_fs_check
	rm -rf build

DATADIR   ?= $(PREFIX)/share
ICONDIR   ?= $(DATADIR)/icons/hicolor/scalable/apps

.PHONY: all install install-gui clean
