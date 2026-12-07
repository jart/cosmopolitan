/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2024 Justine Alexandra Roberts Tunney                              │
│ Copyright 2026 Sơn Trần-Nguyễn                                               │
│                                                                              │
│ Permission to use, copy, modify, and/or distribute this software for         │
│ any purpose with or without fee is hereby granted, provided that the         │
│ above copyright notice and this permission notice appear in all copies.      │
│                                                                              │
│ THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL                │
│ WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED                │
│ WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE             │
│ AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL         │
│ DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR        │
│ PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER               │
│ TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR             │
│ PERFORMANCE OF THIS SOFTWARE.                                                │
╚─────────────────────────────────────────────────────────────────────────────*/
#include "libc/assert.h"
#include "libc/calls/calls.h"
#include "libc/calls/struct/rlimit.h"
#include "libc/calls/syscall-sysv.internal.h"
#include "libc/cosmo.h"
#include "libc/dce.h"
#include "libc/dlopen/dlfcn.h"
#include "libc/errno.h"
#include "libc/intrin/maps.h"
#include "libc/intrin/weaken.h"
#include "libc/runtime/runtime.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/map.h"
#include "libc/sysv/consts/prot.h"
#include "libc/sysv/consts/rlimit.h"
#include "libc/testlib/testlib.h"

// returns true if byte at memory address is readable
bool readable(void *addr) {
  return testlib_pokememory(addr);
}

// returns true if page is reserved by linux memory manager
// it can be true for addresses that aren't listed in /proc/PID/maps
bool occupied(void *addr) {
  int olde = errno;
  char *want = (char *)((uintptr_t)addr & -__pagesize);
  char *got =
      __sys_mmap(want, __pagesize, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0, 0);
  if (got == MAP_FAILED) {
    unassert(errno == IsFreebsd() ? EINVAL : EEXIST);
    errno = olde;
    return true;
  }
  sys_munmap(got, __pagesize);
  return got != want;
}

TEST(stack, test) {
  if (IsWindows())
    return;

  void *vstackaddr;
  size_t stacksize = 65536;
  size_t guardsize = 4096;
  unassert(!cosmo_stack_alloc(&stacksize, &guardsize, &vstackaddr));
  char *stackaddr = vstackaddr;

  /* check memory reservation */
  unassert(occupied(stackaddr + stacksize - 1));  // top stack
  unassert(occupied(stackaddr));                  // bot stack
  unassert(occupied(stackaddr - 1));              // top guard
  unassert(occupied(stackaddr - guardsize));      // bot guard

  /* check memory accessibility */
  unassert(readable(stackaddr + stacksize - 1));  // top stack
  unassert(readable(stackaddr));                  // bot stack
  unassert(!readable(stackaddr - 1));             // top guard
  unassert(!readable(stackaddr - guardsize));     // bot guard

  unassert(!cosmo_stack_free(stackaddr, stacksize, guardsize));
}

#define MAP_FIXED_NOREPLACE_LINUX 0x100000

// returns true if cosmo_stack_alloc() uses slackmap() for this size
static bool uses_slackmap(size_t stacksize) {
  if (!IsLinux() || IsQemuUser())
    return false;
  if (_weaken(cosmo_dlopen))
    return false;
  struct rlimit rl;
  if (getrlimit(RLIMIT_STACK, &rl))
    return false;
  return stacksize <= (rl.rlim_cur & -__pagesize);
}

// returns true if the intervals [a,a+n) and [b,b+m) overlap
static bool overlaps(char *a, size_t n, char *b, size_t m) {
  return a < b + m && b < a + n;
}

// the tracker of the main stack is an estimate: RLIMIT_STACK, but not
// more than 1 TiB. other maps can be in that estimate, e.g. a map from
// mmap() with a hint, or the maps that Rosetta puts below the stack.
// such a map overlaps the estimate in the rbtree. slackmap() must not
// then select the region below that map, because the region can cover
// the maps below the estimate, e.g. the program image. at the free of
// the stack, munmap() of that region removes them.
//
// here the stack is larger than the distance from the bottom of the
// guard region of the main stack to the map in the estimate. thus the
// region below the map in the estimate also covers the map below.
TEST(stack, slackmapDoesNotCoverMapsBelowAnOverlap) {
  size_t stacksize = 2 * 1024 * 1024;
  size_t guardsize = __pagesize;
  if (!uses_slackmap(stacksize))
    return;
  cosmo_stack_clear();

  // put a map in the estimate of the main stack, near its bottom
  size_t size = 65536;
  char *want_inside = __maps.stack.addr + size;
  char *inside = mmap(want_inside, size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  ASSERT_NE(MAP_FAILED, inside);
  if (inside != want_inside) {
    munmap(inside, size);
    return;
  }

  // put a map below the guard region of the main stack
  char *want_below = __maps.guard.addr - 2 * size;
  char *below = mmap(want_below, size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  ASSERT_NE(MAP_FAILED, below);
  if (below != want_below) {
    munmap(below, size);
    munmap(inside, size);
    return;
  }
  memset(below, 7, size);

  void *vstackaddr;
  ASSERT_EQ(0, cosmo_stack_alloc(&stacksize, &guardsize, &vstackaddr));
  char *stackaddr = vstackaddr;

  // the region of the stack must not cover the map below. if it does,
  // do not free the stack: munmap() would unmap the map below too.
  bool bad =
      overlaps(stackaddr - guardsize, guardsize + stacksize, below, size) ||
      overlaps(stackaddr - guardsize, guardsize + stacksize, inside, size);
  EXPECT_FALSE(bad);
  if (bad)
    return;

  ASSERT_EQ(0, cosmo_stack_free(stackaddr, stacksize, guardsize));
  cosmo_stack_clear();
  ASSERT_TRUE(readable(below));
  ASSERT_EQ(7, below[0]);
  ASSERT_EQ(0, munmap(below, size));
  ASSERT_EQ(0, munmap(inside, size));
}

// slackmap() puts the first stack directly below the guard region of
// the main stack. here, a map that cosmo does not track uses that
// region. the kernel must refuse the guard page of the stack there, and
// flixmap() must not unmap the memory of that map.
TEST(stack, flixmapKeepsOtherMaps) {
  size_t stacksize = 65536;
  size_t guardsize = __pagesize;
  if (!uses_slackmap(stacksize))
    return;
  cosmo_stack_clear();

  // put a map that cosmo does not track where slackmap() looks first
  size_t need = guardsize + stacksize;
  char *want = __maps.guard.addr - need;
  char *other = __sys_mmap(
      want, need, PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE_LINUX, -1, 0, 0);
  if (other != want) {
    if (other != MAP_FAILED)
      sys_munmap(other, need);
    return;
  }
  memset(other, 7, need);

  void *vstackaddr;
  ASSERT_EQ(0, cosmo_stack_alloc(&stacksize, &guardsize, &vstackaddr));
  char *stackaddr = vstackaddr;

  // the other map keeps each page and its data
  size_t lost = 0;
  for (size_t i = 0; i < need; i += __pagesize)
    if (!readable(other + i) || other[i] != 7)
      ++lost;
  EXPECT_EQ(0, lost);
  EXPECT_FALSE(
      overlaps(stackaddr - guardsize, guardsize + stacksize, other, need));

  ASSERT_EQ(0, cosmo_stack_free(stackaddr, stacksize, guardsize));
  cosmo_stack_clear();
  sys_munmap(other, need);
  __maps_untrack(other, need);
}
