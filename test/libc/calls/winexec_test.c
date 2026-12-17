/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Justin Alexander Roberts Tunney                               │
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
#include "libc/calls/calls.h"
#include "libc/calls/internal.h"
#include "libc/calls/syscall_support-nt.internal.h"
#include "libc/dce.h"
#include "libc/limits.h"
#include "libc/nt/createfile.h"
#include "libc/nt/enum/accessmask.h"
#include "libc/nt/enum/creationdisposition.h"
#include "libc/nt/enum/filemovemethod.h"
#include "libc/nt/enum/filesharemode.h"
#include "libc/nt/files.h"
#include "libc/nt/runtime.h"
#include "libc/testlib/testlib.h"
#include "libc/x/x.h"

void SetUpOnce(void) {
  testlib_enable_tmp_setup_teardown();
}

#ifdef __x86_64__
// the shell opens redirected files for synchronous i/o, where the file
// position belongs to the handle, and thus to every process sharing it
TEST(IsWindowsExecutable, synchronousHandle_keepsFilePosition) {
  if (!IsWindows())
    return;
  char16_t path[PATH_MAX];
  int64_t handle, pos = -1;
  ASSERT_SYS(0, 0, xbarf("hello", "one two three", -1));
  ASSERT_NE(-1, __mkntpath("hello", path));
  ASSERT_NE(-1, (handle = CreateFile(path, kNtGenericRead, kNtFileShareRead, 0,
                                     kNtOpenExisting, 0, 0)));
  ASSERT_TRUE(SetFilePointerEx(handle, 4, 0, kNtFileBegin));
  EXPECT_FALSE(IsWindowsExecutable(handle, path));
  ASSERT_TRUE(SetFilePointerEx(handle, 0, &pos, kNtFileCurrent));
  EXPECT_EQ(4, pos);
  ASSERT_TRUE(CloseHandle(handle));
}
#endif
