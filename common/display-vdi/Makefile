# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 PaeoniaOS Contributors
#
# Source-only build for the Kirin 9000C display adaptation.
# The default cross compiler targets aarch64 Linux. Override CC/AR for the
# toolchain used by your OpenHarmony or Linux build environment.

ifneq ($(filter default undefined,$(origin CC)),)
CC := aarch64-linux-gnu-gcc
endif
ifneq ($(filter default undefined,$(origin AR)),)
AR := aarch64-linux-gnu-ar
endif
RM ?= rm -f

CPPFLAGS += -D_GNU_SOURCE -Iinclude -Isrc
CFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?=
LDLIBS += -ldl -lpthread -lm

TOOLS := drm-query drm-composer drm-splash sw-desktop
SHARED := libdisplay_buffer_bridge.so
STATIC := libdrm_buffer_alloc.a

.PHONY: all clean
all: $(TOOLS) $(SHARED) $(STATIC)

drm-query: src/drm-query.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

drm-composer: src/drm-composer.c src/drm-present.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

drm-splash: src/drm-splash.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

sw-desktop: src/sw-desktop.c src/drm-present.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

libdisplay_buffer_bridge.so: src/display-buffer-bridge.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared $(LDFLAGS) \
		-Wl,-soname,$@ -o $@ $< $(LDLIBS)

drm-buffer-alloc.o: src/drm-buffer-alloc.c src/drm-buffer-alloc.h include/oh-buffer-handle.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

libdrm_buffer_alloc.a: drm-buffer-alloc.o
	$(AR) rcs $@ $<

clean:
	$(RM) $(TOOLS) $(SHARED) $(STATIC) *.o
