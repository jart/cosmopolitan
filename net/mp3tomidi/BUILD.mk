#-*-mode:makefile-gmake;indent-tabs-mode:t;tab-width:8;coding:utf-8-*-┐
#── vi: set noet ft=make ts=8 sw=8 fenc=utf-8 :vi ────────────────────┘

PKGS += NET_MP3TOMIDI

NET_MP3TOMIDI_FILES := $(wildcard net/mp3tomidi/*)
NET_MP3TOMIDI_HDRS = $(filter %.h,$(NET_MP3TOMIDI_FILES))
NET_MP3TOMIDI_SRCS = $(filter %.c,$(NET_MP3TOMIDI_FILES))
NET_MP3TOMIDI_OBJS = $(NET_MP3TOMIDI_SRCS:%.c=o/$(MODE)/%.o)
NET_MP3TOMIDI_COMS = o/$(MODE)/net/mp3tomidi/mp3tomidi
NET_MP3TOMIDI_BINS = $(NET_MP3TOMIDI_COMS) $(NET_MP3TOMIDI_COMS:%=%.dbg)

NET_MP3TOMIDI_CHECKS =					\
	o/$(MODE)/net/mp3tomidi/mp3tomidi.pkg		\
	$(NET_MP3TOMIDI_HDRS:%=o/$(MODE)/%.ok)

NET_MP3TOMIDI_DIRECTDEPS =				\
	LIBC_CALLS					\
	LIBC_FMT					\
	LIBC_INTRIN					\
	LIBC_MEM					\
	LIBC_NEXGEN32E					\
	LIBC_RUNTIME					\
	LIBC_STDIO					\
	LIBC_STR					\
	LIBC_SYSV					\
	LIBC_THREAD					\
	LIBC_TINYMATH					\
	THIRD_PARTY_DLMALLOC				\
	THIRD_PARTY_MINIAUDIO				\
	THIRD_PARTY_MUSL				\
	THIRD_PARTY_NSYNC				\
	THIRD_PARTY_NSYNC_MEM

NET_MP3TOMIDI_DEPS :=					\
	$(call uniq,$(foreach x,$(NET_MP3TOMIDI_DIRECTDEPS),$($(x))))

o/$(MODE)/net/mp3tomidi/mp3tomidi.pkg:			\
		$(NET_MP3TOMIDI_OBJS)			\
		$(foreach x,$(NET_MP3TOMIDI_DIRECTDEPS),$($(x)_A).pkg)

o/$(MODE)/net/mp3tomidi/mp3tomidi.dbg:			\
		$(NET_MP3TOMIDI_DEPS)			\
		$(NET_MP3TOMIDI_OBJS)			\
		o/$(MODE)/net/mp3tomidi/mp3tomidi.pkg	\
		$(CRT)					\
		$(APE_NO_MODIFY_SELF)
	@$(APELINK)

$(NET_MP3TOMIDI_OBJS): private				\
	OVERRIDE_CFLAGS +=				\
		$(if $(filter opt optlinux x86_64-optlinux aarch64-optlinux,$(MODE)),-O2,)

$(NET_MP3TOMIDI_OBJS):					\
		$(BUILD_FILES)				\
		net/mp3tomidi/BUILD.mk

.PHONY: o/$(MODE)/net/mp3tomidi
o/$(MODE)/net/mp3tomidi: $(NET_MP3TOMIDI_BINS) $(NET_MP3TOMIDI_CHECKS)
