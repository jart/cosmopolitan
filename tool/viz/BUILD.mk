#-*-mode:makefile-gmake;indent-tabs-mode:t;tab-width:8;coding:utf-8-*-┐
#── vi: set noet ft=make ts=8 sw=8 fenc=utf-8 :vi ────────────────────┘

PKGS += TOOL_VIZ

TOOL_VIZ_SRCS := $(wildcard tool/viz/*.c)

TOOL_VIZ_OBJS =						\
	$(TOOL_VIZ_SRCS:%.c=o/$(MODE)/%.o)

TOOL_VIZ_COMS =						\
	$(TOOL_VIZ_SRCS:%.c=o/$(MODE)/%)

TOOL_VIZ_BINS =						\
	$(TOOL_VIZ_COMS)				\
	$(TOOL_VIZ_COMS:%=%.dbg)

TOOL_VIZ_DIRECTDEPS =					\
	DSP_AUDIO					\
	DSP_CORE					\
	DSP_MPEG					\
	DSP_SCALE					\
	DSP_TTY						\
	LIBC_CALLS					\
	LIBC_FMT					\
	LIBC_INTRIN					\
	LIBC_LOG					\
	LIBC_MEM					\
	LIBC_NEXGEN32E					\
	LIBC_NT_COMDLG32				\
	LIBC_NT_GDI32					\
	LIBC_NT_KERNEL32				\
	LIBC_NT_USER32					\
	LIBC_PROC					\
	LIBC_RUNTIME					\
	LIBC_SOCK					\
	LIBC_STDIO					\
	LIBC_STR					\
	LIBC_SYSV					\
	LIBC_SYSV_CALLS					\
	LIBC_THREAD					\
	LIBC_TINYMATH					\
	LIBC_VGA					\
	LIBC_X						\
	NET_HTTP					\
	THIRD_PARTY_COMPILER_RT				\
	THIRD_PARTY_DLMALLOC				\
	THIRD_PARTY_GDTOA				\
	THIRD_PARTY_GETOPT				\
	THIRD_PARTY_MAXMIND				\
	THIRD_PARTY_MUSL				\
	THIRD_PARTY_STB					\
	THIRD_PARTY_TZ					\
	THIRD_PARTY_XED					\
	THIRD_PARTY_ZLIB				\
	TOOL_DECODE_LIB					\
	TOOL_VIZ_LIB

TOOL_VIZ_DEPS :=					\
	$(call uniq,$(foreach x,$(TOOL_VIZ_DIRECTDEPS),$($(x))))

o/$(MODE)/tool/viz/viz.pkg:				\
		$(TOOL_VIZ_OBJS)			\
		$(foreach x,$(TOOL_VIZ_DIRECTDEPS),$($(x)_A).pkg)

o/$(MODE)/tool/viz/%.dbg:				\
		$(TOOL_VIZ_DEPS)			\
		o/$(MODE)/tool/viz/%.o			\
		o/$(MODE)/tool/viz/viz.pkg		\
		$(CRT)					\
		$(APE_NO_MODIFY_SELF)
	@$(APELINK)

o/$(MODE)/tool/viz/printimage.dbg:			\
		$(TOOL_VIZ_DEPS)			\
		o/$(MODE)/tool/viz/printimage.o		\
		o/$(MODE)/tool/viz/viz.pkg		\
		o/$(MODE)/LICENSE.zip.o			\
		$(CRT)					\
		$(APE_NO_MODIFY_SELF)
	@$(APELINK)

o/$(MODE)/tool/viz/derasterize.o: private		\
		CFLAGS +=				\
			-DSTACK_FRAME_UNLIMITED		\
			$(MATHEMATICAL)

o/$(MODE)/tool/viz/magikarp.o: private			\
		CFLAGS +=				\
			$(MATHEMATICAL)

# we don't need ieee math and this helps us get rid of libm calls
# that way, we get a nice simple x87 program for blinkenlights -r
o/$(MODE)/tool/viz/deathstar.o: private			\
		CFLAGS +=				\
			-ffast-math

$(TOOL_VIZ_OBJS):					\
		$(BUILD_FILES)				\
		tool/viz/BUILD.mk

.PHONY: o/$(MODE)/tool/viz
o/$(MODE)/tool/viz:					\
		o/$(MODE)/tool/viz/lib			\
		$(TOOL_VIZ_BINS)			\
		$(TOOL_VIZ_CHECKS)
