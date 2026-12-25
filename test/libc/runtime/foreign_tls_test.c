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
#include "libc/dce.h"
#include "libc/dlopen/dlfcn.h"
#include "libc/errno.h"
#include "libc/intrin/atomic.h"
#include "libc/macros.h"
#include "libc/mem/mem.h"
#include "libc/runtime/runtime.h"
#include "libc/stdio/stdio.h"
#include "libc/str/str.h"
#include "libc/testlib/testlib.h"
#include "libc/thread/thread.h"
#include "libc/thread/tls.h"

// tests cosmo code can be called by threads the system libc creates
// even when x28 is garbage, once cosmo_dlopen() has been called

void *libc;
int (*foreign_pthread_create)(void *, const void *, void *(*)(void *), void *);
int (*foreign_pthread_join)(unsigned long, void **);

atomic_int dtor_calls;
pthread_key_t exit_key;

void exit_key_dtor(void *arg) {
  ++dtor_calls;
}

#ifdef __aarch64__
// clobbers x28 then calls foreign_thread_main(), restoring x28 after,
// since x28 is callee saved and the system libc might depend on that
void *foreign_thread_shim(void *);
__asm__(".text\n"
        "foreign_thread_shim:\n\t"
        "stp\tx29,x30,[sp,-32]!\n\t"
        "mov\tx29,sp\n\t"
        "str\tx28,[sp,16]\n\t"
        "mov\tx28,#0x1230\n\t"
        "bl\tforeign_thread_main\n\t"
        "ldr\tx28,[sp,16]\n\t"
        "ldp\tx29,x30,[sp],32\n\t"
        "ret");
#else
#define foreign_thread_shim foreign_thread_main
#endif

// lots of threads share the heap here, and if malloc() gets corrupted
// then two of them might think that they own the same memory
const char *torture_malloc(void) {
  long *p[16] = {0};
  for (int i = 0; i < 1000; ++i) {
    long **q = &p[i % ARRAYLEN(p)];
    if (*q && **q != (long)q)
      return "malloc corruption";
    free(*q);
    if (!(*q = malloc(i % 2 ? 16 + i % 200 : 300 + i * 3)))
      return "torture malloc";
    **q = (long)q;
  }
  for (int i = 0; i < ARRAYLEN(p); ++i)
    free(p[i]);
  return 0;
}

void *foreign_thread_main(void *arg) {
  struct CosmoTib *tib = __get_tls();
  if (tib->tib_self != tib)
    return "tib_self";
  if (!(tib->tib_flags & TIB_FLAG_FOREIGN))
    return "tib_flags";
  if (gettid() <= 0)
    return "gettid";
  errno = 31337;
  if (errno != 31337)
    return "errno";
  if (&errno != &__get_tls()->tib_errno)
    return "&errno";
  char *p = malloc(123);
  if (!p)
    return "malloc";
  snprintf(p, 123, "hello %d", 42);
  if (strcmp(p, "hello 42"))
    return "snprintf";
  free(p);
  const char *err = torture_malloc();
  if (err)
    return (void *)err;
  // same thread again should get the same tib
  if (__get_tls() != tib)
    return "stable";
  // thread exit stuff should happen when foreign thread exits
  if (pthread_setspecific(exit_key, "hi"))
    return "pthread_setspecific";
  return 0;
}

void SetUpOnce(void) {
  if (IsXnuSilicon()) {
    libc = cosmo_dlopen("/usr/lib/libSystem.B.dylib", RTLD_LAZY);
  } else if (IsLinux()) {
    libc = cosmo_dlopen("libc.so.6", RTLD_LAZY);
  }
  if (!libc)
    return;
  ASSERT_EQ(0, pthread_key_create(&exit_key, exit_key_dtor));
  foreign_pthread_create = cosmo_dlsym(libc, "pthread_create");
  foreign_pthread_join = cosmo_dlsym(libc, "pthread_join");
}

TEST(foreign_tls, test) {
  if (IsXnuSilicon())
    ASSERT_NE(TLS_FOREIGN_NONE, __tls_foreign);
  if (!libc || !__tls_foreign)
    return;  // e.g. program linked by old fixupobj
  void *res = "unset";
  unsigned long th;
  int calls = dtor_calls;
  ASSERT_EQ(0, foreign_pthread_create(&th, 0, foreign_thread_shim, 0));
  ASSERT_EQ(0, foreign_pthread_join(th, &res));
  ASSERT_EQ(NULL, res);
  ASSERT_EQ(calls + 1, dtor_calls);
}

TEST(foreign_tls, manyThreads) {
  if (!libc || !__tls_foreign)
    return;
  enum { N = 200, M = 8 };
  int calls = dtor_calls;
  for (int i = 0; i < N; i += M) {
    unsigned long th[M];
    for (int j = 0; j < M; ++j)
      ASSERT_EQ(0, foreign_pthread_create(&th[j], 0, foreign_thread_shim, 0));
    for (int j = 0; j < M; ++j) {
      void *res = "unset";
      ASSERT_EQ(0, foreign_pthread_join(th[j], &res));
      ASSERT_EQ(NULL, res);
    }
  }
  ASSERT_EQ(calls + N, dtor_calls);
}

void *cosmo_thread_main(void *arg) {
  errno = 123;
  return (void *)(long)errno;
}

TEST(foreign_tls, cosmoThreadsStillWork) {
  if (!libc)
    return;
  void *res;
  pthread_t th;
  ASSERT_EQ(0, pthread_create(&th, 0, cosmo_thread_main, 0));
  ASSERT_EQ(0, pthread_join(th, &res));
  ASSERT_EQ(123, (long)res);
}

