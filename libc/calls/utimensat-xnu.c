/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Justine Alexandra Roberts Tunney                              │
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
#include "libc/calls/struct/stat.h"
#include "libc/calls/struct/stat.internal.h"
#include "libc/calls/struct/timespec.h"
#include "libc/calls/struct/timespec.internal.h"
#include "libc/cosmotime.h"
#include "libc/sysv/consts/at.h"
#include "libc/sysv/consts/utime.h"
#include "libc/sysv/errfuns.h"

#define FSOPT_NOFOLLOW     1
#define ATTR_BIT_MAP_COUNT 5
#define ATTR_CMN_MODTIME   0x0400
#define ATTR_CMN_ACCTIME   0x1000

struct attrlist {
  uint16_t bitmapcount;
  uint16_t reserved;
  uint32_t commonattr;
  uint32_t volattr;
  uint32_t dirattr;
  uint32_t fileattr;
  uint32_t forkattr;
};

int sys_setattrlist(const char *, const struct attrlist *, const void *, size_t,
                    uint64_t);
int sys_fsetattrlist(int, const struct attrlist *, const void *, size_t,
                     uint64_t);
int sys_setattrlistat(int, const char *, const struct attrlist *, const void *,
                      size_t, uint64_t);

/**
 * Polyfills utimensat() and futimens() on XNU.
 *
 * Darwin doesn't have system calls for these. Apple's libc implements
 * them using setattrlist(), which unlike utimes() is able to support
 * nanoseconds, symlinks, and omission of individual timestamps.
 */
int sys_utimensat_xnu(int dirfd, const char *path, const struct timespec ts[2],
                      int flags) {
  // attributes must be packed in order of ascending bit
  static const struct {
    int idx;
    uint32_t attr;
  } kOrder[2] = {
      {1, ATTR_CMN_MODTIME},
      {0, ATTR_CMN_ACCTIME},
  };
  int n = 0;
  struct timespec buf[2];
  struct timespec now = {0};
  struct attrlist al = {ATTR_BIT_MAP_COUNT};
  if (!ts || ts[0].tv_nsec == UTIME_NOW || ts[1].tv_nsec == UTIME_NOW)
    now = timespec_real();
  // changing timestamps should update ctime too, but the kernel doesn't
  // do that if only atime is being set, so explicitly preserve mtime
  struct timespec ts2[2];
  if (ts && ts[0].tv_nsec != UTIME_OMIT && ts[1].tv_nsec == UTIME_OMIT) {
    struct stat st;
    if (path) {
      if (sys_fstatat(dirfd, path, &st, flags) == -1)
        return -1;
    } else {
      if (sys_fstat(dirfd, &st) == -1)
        return -1;
    }
    ts2[0] = ts[0];
    ts2[1] = st.st_mtim;
    ts = ts2;
  }
  for (int i = 0; i < 2; ++i) {
    struct timespec t = ts ? ts[kOrder[i].idx] : now;
    if (ts) {
      if (t.tv_nsec == UTIME_OMIT)
        continue;
      if (t.tv_nsec == UTIME_NOW)
        t = now;
      // the kernel doesn't check this
      if (!(0 <= t.tv_nsec && t.tv_nsec < 1000000000))
        return einval();
    }
    al.commonattr |= kOrder[i].attr;
    buf[n++] = t;
  }
  size_t size = n * sizeof(*buf);
  if (!path)
    return sys_fsetattrlist(dirfd, &al, buf, size, 0);
  uint64_t opts = (flags & AT_SYMLINK_NOFOLLOW) ? FSOPT_NOFOLLOW : 0;
  // setattrlistat() wasn't introduced until macos 10.13
  if (dirfd == AT_FDCWD)
    return sys_setattrlist(path, &al, buf, size, opts);
  return sys_setattrlistat(dirfd, path, &al, buf, size, opts);
}
