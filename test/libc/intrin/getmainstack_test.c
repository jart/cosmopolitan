/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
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
#include "libc/dce.h"
#include "libc/intrin/maps.h"
#include "libc/runtime/runtime.h"
#include "libc/testlib/testlib.h"

// the addresses of a stack estimate of 1 TiB (RLIMIT_STACK unlimited)
#define TOP   0x7ffffffff000ul
#define START 0x7fffffffe000ul
#define SIZE  (1024ul * 1024 * 1024 * 1024)
#define PAGE  4096ul

TEST(getmainstack, noVdso) {
  struct AddrSize s = __get_main_stack_from(START, TOP, SIZE, 0, 0);
  EXPECT_EQ(TOP - SIZE, (uintptr_t)s.addr);
  EXPECT_EQ(SIZE, s.size);
}

TEST(getmainstack, vdsoOutsideTheEstimate) {
  uintptr_t vdso = TOP + 16 * PAGE;
  struct AddrSize s = __get_main_stack_from(START, TOP, SIZE, vdso, 2 * PAGE);
  EXPECT_EQ(TOP - SIZE, (uintptr_t)s.addr);
  EXPECT_EQ(SIZE, s.size);
}

// rosetta can put the vdso below the stack, in the estimate. the stack
// then starts at the end of the vdso. before the fix, the bottom was
// the sum of the old bottom and the address of the vdso, and the size
// wrapped around.
TEST(getmainstack, vdsoBelowTheStackInTheEstimate) {
  uintptr_t vdso = TOP - 64 * 1024 * 1024;
  struct AddrSize s = __get_main_stack_from(START, TOP, SIZE, vdso, 2 * PAGE);
  EXPECT_EQ(vdso + 2 * PAGE, (uintptr_t)s.addr);
  EXPECT_EQ(TOP - (vdso + 2 * PAGE), s.size);
  EXPECT_LE((uintptr_t)s.addr, START);
  EXPECT_LE(s.size, SIZE);
}

// a vdso that is larger than two pages is not in the stack
TEST(getmainstack, largeVdsoBelowTheStack) {
  uintptr_t vdso = TOP - 64 * 1024 * 1024;
  struct AddrSize s = __get_main_stack_from(START, TOP, SIZE, vdso, 5 * PAGE);
  EXPECT_EQ(vdso + 5 * PAGE, (uintptr_t)s.addr);
}

// the stack of this process has the argument block, and no vdso
TEST(getmainstack, thisProcess) {
  if (IsWindows())
    return;
  struct AddrSize s = __get_main_stack();
  char *argv = (char *)__argv;
  EXPECT_LE(s.addr, argv);
  EXPECT_LT(argv, s.addr + s.size);
  EXPECT_LE(s.size, SIZE + 64 * 1024 * 1024);
}
