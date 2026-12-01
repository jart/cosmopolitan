#-*-mode:makefile-gmake;indent-tabs-mode:t;tab-width:8;coding:utf-8-*-┐
#── vi: set noet ft=make ts=8 sw=8 fenc=utf-8 :vi ────────────────────┘

PKGS += TEST_LIBC_DLOPEN

TEST_LIBC_DLOPEN_SRCS := $(wildcard test/libc/dlopen/*.c)
TEST_LIBC_DLOPEN_SRCS_TEST = $(filter %_test.c,$(TEST_LIBC_DLOPEN_SRCS))

TEST_LIBC_DLOPEN_OBJS =					\
	$(TEST_LIBC_DLOPEN_SRCS:%.c=o/$(MODE)/%.o)

TEST_LIBC_DLOPEN_COMS =					\
	$(TEST_LIBC_DLOPEN_SRCS:%.c=o/$(MODE)/%)

TEST_LIBC_DLOPEN_BINS =					\
	$(TEST_LIBC_DLOPEN_COMS)			\
	$(TEST_LIBC_DLOPEN_COMS:%=%.dbg)

TEST_LIBC_DLOPEN_TESTS =				\
	$(TEST_LIBC_DLOPEN_SRCS_TEST:%.c=o/$(MODE)/%.ok)

TEST_LIBC_DLOPEN_CHECKS =				\
	$(TEST_LIBC_DLOPEN_SRCS_TEST:%.c=o/$(MODE)/%.runs)

TEST_LIBC_DLOPEN_DIRECTDEPS =				\
	LIBC_DLOPEN					\
	LIBC_INTRIN					\
	LIBC_MEM					\
	LIBC_RUNTIME					\
	LIBC_STDIO					\
	LIBC_STR					\
	LIBC_SYSV					\
	LIBC_TESTLIB					\
	LIBC_THREAD

TEST_LIBC_DLOPEN_DEPS :=				\
	$(call uniq,$(foreach x,$(TEST_LIBC_DLOPEN_DIRECTDEPS),$($(x))))

o/$(MODE)/test/libc/dlopen/dlopen.pkg:			\
		$(TEST_LIBC_DLOPEN_OBJS)		\
		$(foreach x,$(TEST_LIBC_DLOPEN_DIRECTDEPS),$($(x)_A).pkg)

o/$(MODE)/test/libc/dlopen/%.dbg:			\
		$(TEST_LIBC_DLOPEN_DEPS)		\
		o/$(MODE)/test/libc/dlopen/%.o		\
		o/$(MODE)/test/libc/dlopen/dlopen.pkg	\
		$(LIBC_TESTMAIN)			\
		$(CRT)					\
		$(APE_NO_MODIFY_SELF)
	@$(APELINK)

.PHONY: o/$(MODE)/test/libc/dlopen
o/$(MODE)/test/libc/dlopen:				\
		$(TEST_LIBC_DLOPEN_BINS)		\
		$(TEST_LIBC_DLOPEN_CHECKS)

# cosmo_dlopen() builds its helper with the host's c compiler, and loads
# the host's c library from wherever it lives
$(TEST_LIBC_DLOPEN_CHECKS):				\
		private .SANDBOXED = 0
