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

#define CHURN_THREADS 8
#define CHURN_ROUNDS  2000
#define CHURN_SLOTS   64

_Atomic(char *) churn_slots[CHURN_SLOTS];

// checks memory is exclusively ours, then frees it
static bool churn_free(char *p) {
  if (!p)
    return true;
  for (int i = 1; i < 100; ++i)
    if (p[i] != p[0])
      return false;
  free(p);
  return true;
}

void *churn_thread_main(void *arg) {
  for (int i = 0; i < CHURN_ROUNDS; ++i) {
    char *p;
    if (!(p = malloc(100)))
      return "malloc";
    memset(p, i, 100);
    // threads usually end up freeing memory another thread allocated
    if (!churn_free(atomic_exchange(&churn_slots[i % CHURN_SLOTS], p)))
      return "corruption";
  }
  return 0;
}

// foreign threads don't have rseq so malloc() can't use percpu freelists
TEST(foreign_tls, mallocChurn) {
  if (!libc || !__tls_foreign)
    return;
  void *res;
  unsigned long th[CHURN_THREADS];
  for (int i = 0; i < CHURN_THREADS; ++i)
    ASSERT_EQ(0, foreign_pthread_create(&th[i], 0, churn_thread_main, 0));
  ASSERT_EQ(NULL, churn_thread_main(0));  // this thread does have rseq
  for (int i = 0; i < CHURN_THREADS; ++i) {
    ASSERT_EQ(0, foreign_pthread_join(th[i], &res));
    ASSERT_EQ(NULL, res);
  }
  for (int i = 0; i < CHURN_SLOTS; ++i)
    ASSERT_TRUE(churn_free(atomic_exchange(&churn_slots[i], 0)));
}

pthread_key_t stubborn_key;

// keeps setting its key until pthread gives up on calling us
void stubborn_key_dtor(void *arg) {
  pthread_setspecific(stubborn_key, arg);
}

void *stubborn_thread_main(void *arg) {
  if (pthread_setspecific(stubborn_key, "hi"))
    return "pthread_setspecific";
  return 0;
}

// leak detector checks that tib_keys_dynamic is always freed
TEST(foreign_tls, stubbornKeyDestructor) {
  if (!libc || !__tls_foreign)
    return;
  void *res;
  unsigned long th;
  pthread_key_t keys[PTHREAD_KEYS_FAST + 1];
  // use up the keys which don't need dynamic memory
  for (int i = 0; i < PTHREAD_KEYS_FAST + 1; ++i)
    ASSERT_EQ(0, pthread_key_create(&keys[i], stubborn_key_dtor));
  stubborn_key = keys[PTHREAD_KEYS_FAST];
  ASSERT_EQ(0, foreign_pthread_create(&th, 0, stubborn_thread_main, 0));
  ASSERT_EQ(0, foreign_pthread_join(th, &res));
  ASSERT_EQ(NULL, res);
  for (int i = 0; i < PTHREAD_KEYS_FAST + 1; ++i)
    ASSERT_EQ(0, pthread_key_delete(keys[i]));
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

