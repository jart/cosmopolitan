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
#include "libc/dce.h"
#include "libc/dlopen/dlfcn.h"
#include "libc/stdio/stdio.h"
#include "libc/str/str.h"
#include "libc/testlib/testlib.h"
#include "libc/thread/thread.h"

// cosmo_dlopen() runs the host C library inside this process, and it
// keeps its per-thread state (errno, malloc's caches, lock owners) behind
// the thread pointer. so every thread that calls host code must do so as
// a host thread of its own, which these tests check through host libc
// functions called with cosmo_dltramp()

#define FMT  "%d %d %d %d %d %d %d %d %d %d %d %d %g %g %g %g"
#define ARGS 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 1.5, 2.5, 3.5, 4.5

void *(*host_malloc)(size_t);
void (*host_free)(void *);
int *(*host_errno_location)(void);
unsigned long (*host_pthread_self)(void);
int (*host_snprintf)(char *, size_t, const char *, ...);

void *import(void *host, const char *name) {
  void *func;
  ASSERT_NE(NULL, (func = cosmo_dlsym(host, name)));
  return cosmo_dltramp(func);
}

void SetUpOnce(void) {
  void *host;
  if (IsWindows() || IsXnu())
    return;  // these load host libraries without a helper
  if (!(host = cosmo_dlopen(0, RTLD_LAZY))) {
    // e.g. no c compiler on the host to build the helper with
    fprintf(stderr, "skipping: %s\n", cosmo_dlerror());
    return;
  }
  host_malloc = import(host, "malloc");
  host_free = import(host, "free");
  host_errno_location = import(host, "__errno_location");
  host_pthread_self = import(host, "pthread_self");
  host_snprintf = import(host, "snprintf");
}

TEST(cosmo_dlopen, callsHostCode) {
  char buf[128];
  if (!host_snprintf)
    return;
  ASSERT_GT(host_snprintf(buf, sizeof(buf), FMT, ARGS), 0);
  EXPECT_STREQ("1 2 3 4 5 6 7 8 9 10 11 12 1.5 2.5 3.5 4.5", buf);
}

struct Ident {
  unsigned long self;
  int *errnop;
};

pthread_barrier_t alive;  // keeps all three threads alive at once

void *GetIdent(void *arg) {
  struct Ident *id = arg;
  id->self = host_pthread_self();
  id->errnop = host_errno_location();
  pthread_barrier_wait(&alive);
  return 0;
}

TEST(cosmo_dlopen, eachThreadIsHostThreadOfItsOwn) {
  pthread_t th[2];
  struct Ident id[3];
  if (!host_pthread_self)
    return;
  ASSERT_EQ(0, pthread_barrier_init(&alive, 0, 3));
  for (int i = 0; i < 2; ++i)
    ASSERT_EQ(0, pthread_create(&th[i], 0, GetIdent, &id[i + 1]));
  GetIdent(&id[0]);
  for (int i = 0; i < 2; ++i)
    ASSERT_EQ(0, pthread_join(th[i], 0));
  ASSERT_EQ(0, pthread_barrier_destroy(&alive));
  for (int i = 0; i < 3; ++i) {
    ASSERT_NE(0, id[i].self);
    for (int j = 0; j < i; ++j) {
      ASSERT_NE(id[j].self, id[i].self);
      ASSERT_NE(id[j].errnop, id[i].errnop);
    }
  }
}

void *MallocALot(void *arg) {
  void *slot[64] = {0};
  unsigned seed = (unsigned)(long)arg;
  for (int i = 0; i < 100000; ++i) {
    int k = (seed = seed * 1103515245 + 12345) >> 16 & 63;
    if (slot[k]) {
      host_free(slot[k]);
      slot[k] = 0;
    } else {
      slot[k] = host_malloc(16 + (seed >> 8 & 255));
      memset(slot[k], k, 16);
    }
  }
  for (int k = 0; k < 64; ++k)
    host_free(slot[k]);
  return 0;
}

TEST(cosmo_dlopen, threadsCanCallHostMallocAtOnce) {
  pthread_t th[8];
  if (!host_malloc)
    return;
  for (long i = 0; i < 8; ++i)
    ASSERT_EQ(0, pthread_create(&th[i], 0, MallocALot, (void *)(i + 1)));
  for (int i = 0; i < 8; ++i)
    ASSERT_EQ(0, pthread_join(th[i], 0));
}

// called right as the thread starts, so the stack arguments are near the
// top of its stack, past which foreign_tramp() mustn't copy them
void *FormatOnNewThread(void *arg) {
  return (void *)(long)host_snprintf(arg, 128, FMT, ARGS);
}

TEST(cosmo_dlopen, stackArgumentsFromTopOfThread) {
  pthread_t th;
  char buf[128] = {0};
  if (!host_snprintf)
    return;
  ASSERT_EQ(0, pthread_create(&th, 0, FormatOnNewThread, buf));
  ASSERT_EQ(0, pthread_join(th, 0));
  EXPECT_STREQ("1 2 3 4 5 6 7 8 9 10 11 12 1.5 2.5 3.5 4.5", buf);
}
