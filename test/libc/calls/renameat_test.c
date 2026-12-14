/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2021 Justine Alexandra Roberts Tunney                              │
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
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/mem/gc.h"
#include "libc/runtime/runtime.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/at.h"
#include "libc/sysv/consts/o.h"
#include "libc/testlib/testlib.h"
#include "libc/x/x.h"

void SetUpOnce(void) {
  testlib_enable_tmp_setup_teardown();
  ASSERT_SYS(0, 0, pledge("stdio rpath wpath cpath fattr", 0));
}

TEST(rename, enoent) {
  EXPECT_SYS(ENOENT, -1, rename("foo", ""));
  EXPECT_SYS(ENOENT, -1, rename("", "foo"));
  EXPECT_SYS(ENOENT, -1, rename("foo", "o/bar"));
  EXPECT_SYS(ENOENT, -1, rename("o/bar", "foo"));
}

TEST(renameat, enotdir) {
  EXPECT_SYS(0, 0, close(creat("yo", 0644)));
  EXPECT_SYS(ENOTDIR, -1, rename("yo/there", "hrcue"));
  // this test makes platforms crazy
  // EXPECT_SYS(ENOTDIR, -1, rename("zoo", "yo/there"));
}

TEST(rename, eisdir) {
  // new is a directory but old is not a directory
  ASSERT_SYS(0, 0, mkdir("foo", 0755));
  ASSERT_SYS(0, 0, touch("foo/bar", 0644));
  ASSERT_SYS(0, 0, touch("lol", 0644));
  ASSERT_SYS(EISDIR, -1, rename("lol", "foo"));
}

TEST(rename, enotdir) {
  // old is a directory but new is not a directory
  ASSERT_SYS(0, 0, mkdir("lol", 0755));
  ASSERT_SYS(0, 0, touch("foo", 0644));
  ASSERT_SYS(ENOTDIR, -1, rename("lol", "foo"));
}

TEST(rename, eisdir_again) {
  // trailing slash necessitates directory
  ASSERT_SYS(0, 0, touch("foo", 0644));
  ASSERT_SYS(0, 0, touch("bar", 0644));
  ASSERT_SYS(ENOTDIR, -1, rename("foo/", "bar"));
  ASSERT_SYS(ENOTDIR, -1, rename("foo", "bar/"));
}

TEST(rename, moveDirectoryOverDirectory_replacesOldDirectory) {
  ASSERT_SYS(0, 0, mkdir("foo//", 0755));
  ASSERT_SYS(0, 0, mkdir("lol", 0755));
  ASSERT_SYS(0, 0, rename("lol", "foo"));
  ASSERT_TRUE(fileexists("foo"));
  ASSERT_FALSE(fileexists("lol"));
}

TEST(rename, replaceDirectory) {
  ASSERT_SYS(0, 0, mkdir("foo", 0755));
  ASSERT_SYS(0, 0, mkdir("bar", 0755));
  ASSERT_SYS(0, 0, rename("bar", "foo"));
}

TEST(rename, replaceNonEmptyDirectory) {
  ASSERT_SYS(0, 0, mkdir("foo", 0755));
  ASSERT_SYS(0, 0, mkdir("foo/lol", 0755));
  ASSERT_SYS(0, 0, mkdir("bar", 0755));
  ASSERT_SYS(ENOTEMPTY, -1, rename("bar", "foo"));
}

TEST(rename, moveDirectoryOverDirectorySymlink_wontReplace) {
  ASSERT_SYS(0, 0, mkdir("foo//", 0755));
  ASSERT_SYS(0, 0, mkdir("lol", 0755));
  ASSERT_SYS(0, 0, symlink("lol", "sym"));
  ASSERT_SYS(ENOTDIR, -1, rename("lol", "sym"));
}

TEST(rename, enotempty) {
  // POSIX specifies EEXIST or ENOTEMPTY when new path is non-empty dir.
  // Old version of Linux (e.g. RHEL7) return EEXIST.
  // Everything else returns ENOTEMPTY.
  int rc;
  ASSERT_SYS(0, 0, mkdir("foo", 0755));
  ASSERT_SYS(0, 0, touch("foo/bar", 0644));
  ASSERT_SYS(0, 0, mkdir("lol", 0755));
  ASSERT_EQ(-1, (rc = rename("lol", "foo")));
  ASSERT_TRUE(errno == ENOTEMPTY || errno == EEXIST);
  errno = 0;
}

TEST(rename, moveIntoNonWritableDirectory_raisesEacces) {
  if (getuid() == 0)
    return;
  ASSERT_SYS(0, 0, mkdir("foo", 0111));
  ASSERT_SYS(0, 0, touch("lol", 0644));
  ASSERT_SYS(EACCES, -1, rename("lol", "foo/bar"));
}

TEST(renameat, testNull_returnsEfault) {
  ASSERT_SYS(0, 0, close(creat("hello", 0644)));
  ASSERT_SYS(EFAULT, -1, renameat(AT_FDCWD, 0, AT_FDCWD, 0));
  ASSERT_SYS(EFAULT, -1, renameat(AT_FDCWD, 0, AT_FDCWD, "hello"));
  ASSERT_SYS(EFAULT, -1, renameat(AT_FDCWD, "hello", AT_FDCWD, 0));
}

TEST(renameat, test) {
  ASSERT_SYS(0, 0, close(creat("first", 0644)));
  ASSERT_TRUE(fileexists("first"));
  ASSERT_TRUE(!fileexists("second"));
  ASSERT_SYS(0, 0, renameat(AT_FDCWD, "first", AT_FDCWD, "second"));
  ASSERT_TRUE(!fileexists("first"));
  ASSERT_TRUE(fileexists("second"));
}

static void put(const char *path, const char *s) {
  int fd;
  ASSERT_NE(-1, (fd = creat(path, 0644)));
  ASSERT_EQ(strlen(s), write(fd, s, strlen(s)));
  ASSERT_SYS(0, 0, close(fd));
}

// must be a macro, since gc() frees memory when the calling function
// returns, which would make a helper function return freed memory
#define get(path) gc(xslurp(path, 0))

TEST(rename, replaceFileThatsOpen_openHandleKeepsOldContents) {
  char buf[8] = {0};
  put("dst", "old");
  put("src", "new");
  ASSERT_SYS(0, 3, open("dst", O_RDONLY));
  ASSERT_SYS(0, 0, rename("src", "dst"));
  EXPECT_STREQ("new", get("dst"));
  EXPECT_FALSE(fileexists("src"));
  ASSERT_SYS(0, 3, pread(3, buf, sizeof(buf) - 1, 0));
  EXPECT_STREQ("old", buf);
  ASSERT_SYS(0, 0, close(3));
}

TEST(rename, fileThatsOpen_canBeRenamed) {
  put("src", "hi");
  ASSERT_SYS(0, 3, open("src", O_RDWR | O_APPEND));
  ASSERT_SYS(0, 0, rename("src", "dst"));
  ASSERT_SYS(0, 2, write(3, "yo", 2));
  ASSERT_SYS(0, 0, close(3));
  EXPECT_STREQ("hiyo", get("dst"));
}

TEST(rename, replaceReadonlyFile) {
  put("dst", "old");
  ASSERT_SYS(0, 0, chmod("dst", 0444));
  put("src", "new");
  ASSERT_SYS(0, 0, rename("src", "dst"));
  EXPECT_STREQ("new", get("dst"));
}

TEST(rename, intoSubdirectory) {
  ASSERT_SYS(0, 0, mkdir("sub", 0755));
  put("src", "x");
  ASSERT_SYS(0, 0, rename("src", "sub/dst"));
  EXPECT_STREQ("x", get("sub/dst"));
  ASSERT_SYS(0, 0, rename("sub/dst", "sub/../back"));
  EXPECT_STREQ("x", get("back"));
}

TEST(renameat, relativeToDirectoryFds) {
  ASSERT_SYS(0, 0, mkdir("a", 0755));
  ASSERT_SYS(0, 0, mkdir("b", 0755));
  put("a/src", "z");
  ASSERT_SYS(0, 3, open("a", O_RDONLY | O_DIRECTORY));
  ASSERT_SYS(0, 4, open("b", O_RDONLY | O_DIRECTORY));
  ASSERT_SYS(0, 0, renameat(3, "src", 4, "dst"));
  EXPECT_STREQ("z", get("b/dst"));
  ASSERT_SYS(0, 0, close(4));
  ASSERT_SYS(0, 0, close(3));
}
