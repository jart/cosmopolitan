#-*-mode:makefile-gmake;indent-tabs-mode:t;tab-width:8;coding:utf-8-*-┐
#── vi: set noet ft=make ts=8 sw=8 fenc=utf-8 :vi ────────────────────┘

PKGS += DSP_MP3TOMIDI

DSP_MP3TOMIDI_FILES := $(wildcard dsp/mp3tomidi/*)
DSP_MP3TOMIDI_HDRS = $(filter %.h,$(DSP_MP3TOMIDI_FILES))
DSP_MP3TOMIDI_SRCS = $(filter %.c,$(DSP_MP3TOMIDI_FILES))
DSP_MP3TOMIDI_OBJS = $(DSP_MP3TOMIDI_SRCS:%.c=o/$(MODE)/%.o)
DSP_MP3TOMIDI_COMS = o/$(MODE)/dsp/mp3tomidi/mp3tomidi
DSP_MP3TOMIDI_BINS = $(DSP_MP3TOMIDI_COMS) $(DSP_MP3TOMIDI_COMS:%=%.dbg)

DSP_MP3TOMIDI_CHECKS =					\
	o/$(MODE)/dsp/mp3tomidi/mp3tomidi.pkg		\
	$(DSP_MP3TOMIDI_HDRS:%=o/$(MODE)/%.ok)

DSP_MP3TOMIDI_DIRECTDEPS =				\
	LIBC_CALLS					\
	LIBC_FMT					\
	LIBC_INTRIN					\
	LIBC_MEM					\
	LIBC_NEXGEN32E					\
	LIBC_LOG					\
	LIBC_RUNTIME					\
	LIBC_STDIO					\
	LIBC_STR					\
	LIBC_SYSV					\
	LIBC_TINYMATH					\
	THIRD_PARTY_MINIAUDIO				\
	THIRD_PARTY_OPENMP				\

DSP_MP3TOMIDI_DEPS :=					\
	$(call uniq,$(foreach x,$(DSP_MP3TOMIDI_DIRECTDEPS),$($(x))))

o/$(MODE)/dsp/mp3tomidi/mp3tomidi.pkg:			\
		$(DSP_MP3TOMIDI_OBJS)			\
		$(foreach x,$(DSP_MP3TOMIDI_DIRECTDEPS),$($(x)_A).pkg)

o/$(MODE)/dsp/mp3tomidi/mp3tomidi.dbg:			\
		$(DSP_MP3TOMIDI_DEPS)			\
		$(DSP_MP3TOMIDI_OBJS)			\
		o/$(MODE)/dsp/mp3tomidi/mp3tomidi.pkg	\
		$(CRT)					\
		$(APE_NO_MODIFY_SELF)
	@$(APELINK)

$(DSP_MP3TOMIDI_OBJS): private				\
	OVERRIDE_CFLAGS += -O3 -fopenmp

$(DSP_MP3TOMIDI_OBJS):					\
		$(BUILD_FILES)				\
		dsp/mp3tomidi/BUILD.mk

.PHONY: o/$(MODE)/dsp/mp3tomidi
o/$(MODE)/dsp/mp3tomidi:				\
		$(DSP_MP3TOMIDI_BINS)			\
		$(DSP_MP3TOMIDI_CHECKS)
