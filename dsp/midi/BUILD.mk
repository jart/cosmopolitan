#-*-mode:makefile-gmake;indent-tabs-mode:t;tab-width:8;coding:utf-8-*-┐
#── vi: set noet ft=make ts=8 sw=8 fenc=utf-8 :vi ────────────────────┘

PKGS += DSP_MIDI

DSP_MIDI_ARTIFACTS += DSP_MIDI_A
DSP_MIDI = $(DSP_MIDI_A_DEPS) $(DSP_MIDI_A)
DSP_MIDI_A = o/$(MODE)/dsp/midi/midi.a
DSP_MIDI_A_FILES := $(wildcard dsp/midi/*)
DSP_MIDI_A_HDRS = $(filter %.h,$(DSP_MIDI_A_FILES))
DSP_MIDI_A_SRCS = $(filter %.c,$(DSP_MIDI_A_FILES))
DSP_MIDI_A_OBJS = $(DSP_MIDI_A_SRCS:%.c=o/$(MODE)/%.o)

DSP_MIDI_A_CHECKS =				\
	$(DSP_MIDI_A).pkg			\
	$(DSP_MIDI_A_HDRS:%=o/$(MODE)/%.ok)

DSP_MIDI_A_DIRECTDEPS =				\
	LIBC_CALLS				\
	LIBC_INTRIN				\
	LIBC_MEM				\
	LIBC_NEXGEN32E				\
	LIBC_STDIO				\
	LIBC_STR				\
	LIBC_TINYMATH				\
	THIRD_PARTY_COMPILER_RT			\

DSP_MIDI_A_DEPS :=				\
	$(call uniq,$(foreach x,$(DSP_MIDI_A_DIRECTDEPS),$($(x))))

$(DSP_MIDI_A):	dsp/midi/			\
		$(DSP_MIDI_A).pkg		\
		$(DSP_MIDI_A_OBJS)

$(DSP_MIDI_A).pkg:				\
		$(DSP_MIDI_A_OBJS)		\
		$(foreach x,$(DSP_MIDI_A_DIRECTDEPS),$($(x)_A).pkg)

DSP_MIDI_LIBS = $(foreach x,$(DSP_MIDI_ARTIFACTS),$($(x)))
DSP_MIDI_SRCS = $(foreach x,$(DSP_MIDI_ARTIFACTS),$($(x)_SRCS))
DSP_MIDI_HDRS = $(foreach x,$(DSP_MIDI_ARTIFACTS),$($(x)_HDRS))
DSP_MIDI_CHECKS = $(foreach x,$(DSP_MIDI_ARTIFACTS),$($(x)_CHECKS))
DSP_MIDI_OBJS = $(foreach x,$(DSP_MIDI_ARTIFACTS),$($(x)_OBJS))
$(DSP_MIDI_OBJS): $(BUILD_FILES) dsp/midi/BUILD.mk

.PHONY: o/$(MODE)/dsp/midi
o/$(MODE)/dsp/midi: $(DSP_MIDI_CHECKS)
