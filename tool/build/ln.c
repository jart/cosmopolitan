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
#include "libc/calls/struct/stat.h"
#include "libc/errno.h"
#include "libc/mem/mem.h"
#include "libc/runtime/runtime.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/at.h"
#include "libc/sysv/consts/s.h"
#include "third_party/getopt/getopt.internal.h"

/**
 * @fileoverview posix ln command
 * @see https://pubs.opengroup.org/onlinepubs/9799919799/utilities/ln.html
 */

#define USAGE \
  "\n\
SYNOPSIS\n\
\n\
  Links Files\n\
\n\
FLAGS\n\
\n\
  -f        remove existing destination files\n\
  -s        create symbolic links instead of hard links\n\
  -L        hard link to the file a symlink source points to\n\
  -P        hard link to a symlink source itself (default)\n\
\n"

static bool force;
static bool symbolic;
static int linkflags;
static int exitcode;
static const char *prog;

[[noreturn]] static void PrintUsage(int rc, int fd) {
  tinyprint(fd, "USAGE\n\n  ", prog, " [-fs] [-L|-P] SOURCE TARGET\n  ", prog,
            " [-fs] [-L|-P] SOURCE... DIRECTORY\n", USAGE, NULL);
  exit(rc);
}

static void Complain(const char *path, const char *msg) {
  tinyprint(2, prog, ": ", path, ": ", msg, "\n", NULL);
  exitcode = 1;
}

static void GetOpts(int argc, char *argv[]) {
  int opt;
  while ((opt = getopt(argc, argv, "fsLP")) != -1) {
    switch (opt) {
      case 'f':
        force = true;
        break;
      case 's':
        symbolic = true;
        break;
      case 'L':
        linkflags = AT_SYMLINK_FOLLOW;
        break;
      case 'P':
        linkflags = 0;
        break;
      default:
        PrintUsage(1, 2);
    }
  }
}

static int CreateLink(const char *src, const char *dst) {
  if (symbolic) {
    return symlinkat(src, AT_FDCWD, dst);
  } else {
    return linkat(AT_FDCWD, src, AT_FDCWD, dst, linkflags);
  }
}

static void Link(const char *src, const char *dst) {
  struct stat st1, st2;
  if (!CreateLink(src, dst))
    return;
  if (errno != EEXIST || !force) {
    Complain(dst, strerror(errno));
    return;
  }
  // don't let -f destroy source when it's the same directory entry
  if (!fstatat(AT_FDCWD, src, &st1,
               !symbolic && (linkflags & AT_SYMLINK_FOLLOW)
                   ? 0
                   : AT_SYMLINK_NOFOLLOW) &&
      !lstat(dst, &st2) && st1.st_dev == st2.st_dev &&
      st1.st_ino == st2.st_ino) {
    Complain(dst, "source and destination are the same file");
    return;
  }
  if (unlink(dst)) {
    Complain(dst, strerror(errno));
    return;
  }
  if (CreateLink(src, dst))
    Complain(dst, strerror(errno));
}

// returns last pathname component, ignoring trailing slashes
static char *LastComponent(const char *path) {
  size_t n = strlen(path);
  while (n > 1 && path[n - 1] == '/')
    --n;
  size_t i = n;
  while (i && path[i - 1] != '/')
    --i;
  return strndup(path + i, n - i);
}

static char *JoinPath(const char *dir, const char *name) {
  size_t n = strlen(dir);
  bool slash = n && dir[n - 1] == '/';
  char *res = malloc(n + !slash + strlen(name) + 1);
  if (!res) {
    tinyprint(2, prog, ": out of memory\n", NULL);
    exit(1);
  }
  stpcpy(stpcpy(stpcpy(res, dir), slash ? "" : "/"), name);
  return res;
}

int main(int argc, char *argv[]) {
  struct stat st;
  prog = argv[0];
  if (!prog)
    prog = "ln";
  GetOpts(argc, argv);
  int n = argc - optind;
  char **ops = argv + optind;
  if (n < 2) {
    tinyprint(2, prog, ": missing operand\n", NULL);
    PrintUsage(1, 2);
  }
  const char *last = ops[n - 1];
  if (!stat(last, &st) && S_ISDIR(st.st_mode)) {
    for (int i = 0; i < n - 1; ++i) {
      char *name = LastComponent(ops[i]);
      char *dst = JoinPath(last, name);
      Link(ops[i], dst);
      free(dst);
      free(name);
    }
  } else if (n == 2) {
    Link(ops[0], ops[1]);
  } else {
    Complain(last, "not a directory");
  }
  return exitcode;
}
