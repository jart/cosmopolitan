/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2022 Justine Alexandra Roberts Tunney                              │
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
#include "ape/sections.internal.h"
#include "libc/calls/calls.h"
#include "libc/calls/struct/rseq.h"
#include "libc/calls/syscall-sysv.internal.h"
#include "libc/dce.h"
#include "libc/intrin/atomic.h"
#include "libc/intrin/dll.h"
#include "libc/macros.h"
#include "libc/mem/mem.h"
#include "libc/runtime/internal.h"
#include "libc/runtime/runtime.h"
#include "libc/runtime/syslib.internal.h"
#include "libc/stdio/sysparam.h"
#include "libc/str/locale.h"
#include "libc/str/locale.internal.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/map.h"
#include "libc/sysv/consts/prot.h"
#include "libc/thread/posixthread.internal.h"
#include "libc/thread/pt.internal.h"
#include "libc/thread/tls.h"
#include "third_party/dlmalloc/dlmalloc.h"

static_assert(sizeof(struct CosmoTib) == 1024);

#define I(x) ((uintptr_t)x)

// `old` is the tib whose settings are inherited, which is normally
// the calling thread's; it's passed in since foreign threads have none
static char *_mktls_finish(struct CosmoTib **out_tib, char *mem,
                           struct CosmoTib *tib, struct CosmoTib *old) {
  bzero(tib, sizeof(*tib));
  tib->tib_self = tib;
  tib->tib_self2 = tib;
  tib->tib_ftrace = old->tib_ftrace;
  tib->tib_strace = old->tib_strace;
  tib->tib_sigmask = old->tib_sigmask;
  ((struct rseq *)tib->tib_rseq)->cpu_id = RSEQ_CPU_ID_UNINITIALIZED;
  atomic_init(&tib->tib_ctid, -1);
  if (out_tib)
    *out_tib = tib;
  return mem;
}

static size_t _mktls_size_below(void) {
  return ROUNDUP(I(_tls_size) + sizeof(struct CosmoTib),
                 _Alignof(struct CosmoTib));
}

static char *_mktls_below(struct CosmoTib **out_tib,
                          void *alloc(size_t, size_t),
                          struct CosmoTib *old) {
  size_t siz;
  char *mem, *tls;
  struct CosmoTib *tib;

  // Here's the TLS memory layout on x86_64
  //
  //                           __get_tls()
  //                               │
  //                              %fs OpenBSD/NetBSD
  //            _Thread_local      │
  //     ┌───┬──────────┬──────────┼───┐
  //     │pad│  .tdata  │  .tbss   │tib│
  //     └───┴──────────┴──────────┼───┘
  //                               │
  //    Linux/FreeBSD/Windows/Mac %gs
  //

  siz = _mktls_size_below();
  mem = alloc(_Alignof(struct CosmoTib), siz);
  if (!mem) {
    return 0;
  }

  tib = (struct CosmoTib *)(mem + siz - sizeof(*tib));
  tls = mem + siz - sizeof(*tib) - I(_tls_size);

  // copy in initialized data section
  if (I(_tdata_size))
    memcpy(tls, _tdata_start, I(_tdata_size));

  // clear .tbss
  if (I(_tbss_size))
    bzero(tls + I(_tbss_offset), I(_tbss_size));

  // set up thread information block
  return _mktls_finish(out_tib, mem, tib, old);
}

static size_t _mktls_size_above(void) {
  return ROUNDUP(sizeof(struct CosmoTib), I(_tls_align)) +  //
         ROUNDUP(sizeof(uintptr_t) * 2, I(_tdata_align)) +  //
         ROUNDUP(I(_tdata_size), I(_tbss_align)) +          //
         I(_tbss_size);
}

static char *_mktls_above(struct CosmoTib **out_tib,
                          void *alloc(size_t, size_t),
                          struct CosmoTib *old) {

  // Here's the TLS memory layout on aarch64
  //
  //            x28
  //         %tpidr_el0
  //             │
  //             │    _Thread_local
  //         ┌───┼───┬──────────┬──────────┐
  //         │tib│dtv│  .tdata  │  .tbss   │
  //         ├───┴───┴──────────┴──────────┘
  //         │
  //     __get_tls()
  //

  char *mem = alloc(I(_tls_align), _mktls_size_above());
  if (!mem) {
    return 0;
  }

  struct CosmoTib *tib =
      (struct CosmoTib *)(mem +
                          ROUNDUP(sizeof(struct CosmoTib), I(_tls_align)) -
                          sizeof(struct CosmoTib));

  uintptr_t *dtv = (uintptr_t *)(tib + 1);
  size_t dtv_size = sizeof(uintptr_t) * 2;

  char *tdata = (char *)dtv + ROUNDUP(dtv_size, I(_tdata_align));
  if (I(_tdata_size))
    memmove(tdata, _tdata_start, I(_tdata_size));

  char *tbss = tdata + ROUNDUP(I(_tdata_size), I(_tbss_align));
  if (I(_tbss_size))
    bzero(tbss, I(_tbss_size));

  dtv[0] = 1;
  dtv[1] = (uintptr_t)tdata;

  return _mktls_finish(out_tib, mem, tib, old);
}

static char *_mktls_impl(struct CosmoTib **out_tib,
                         void *alloc(size_t, size_t),
                         struct CosmoTib *old) {
#ifdef __x86_64__
  return _mktls_below(out_tib, alloc, old);
#else
  return _mktls_above(out_tib, alloc, old);
#endif
}

static size_t _mktls_size(void) {
#ifdef __x86_64__
  return _mktls_size_below();
#else
  return _mktls_size_above();
#endif
}

/**
 * Allocates thread-local storage memory for new thread.
 * @return buffer that must be released with free()
 */
char *_mktls(struct CosmoTib **out_tib) {
  return _mktls_impl(out_tib, memalign, __get_tls());
}

static size_t _mktls_foreign_size(void) {
  return ROUNDUP(_mktls_size(), alignof(struct PosixThread)) +
         sizeof(struct PosixThread);
}

// obtains memory from the kernel without touching tls, which means
// we can't use __sys_mmap() since it sets errno when it fails, and the
// calling thread doesn't have a tib yet. returns null on failure
static void *_mktls_mmap(size_t align, size_t size) {
  long res;
  bool failed;
  size = _mktls_foreign_size();
  long prot = PROT_READ | PROT_WRITE;
  long flags = MAP_PRIVATE | MAP_ANONYMOUS;
  if (IsXnuSilicon()) {
    res = __syslib->__mmap(0, size, prot, flags, -1, 0);
    failed = res == -1;
  } else if (IsLinux() || IsFreebsd()) {
#ifdef __x86_64__
    register long r10 asm("r10") = flags;
    register long r8 asm("r8") = -1;
    register long r9 asm("r9") = 0;
    asm volatile("clc\n\t"
                 "syscall"
                 : "=a"(res), "=@ccc"(failed), "+r"(r10), "+r"(r8), "+r"(r9)
                 : "0"(IsLinux() ? 9 : 477), "D"(0), "S"(size), "d"(prot)
                 : "rcx", "r11", "memory");
#elif defined(__aarch64__)
    register long x0 asm("x0") = 0;
    register long x1 asm("x1") = size;
    register long x2 asm("x2") = prot;
    register long x3 asm("x3") = flags;
    register long x4 asm("x4") = -1;
    register long x5 asm("x5") = 0;
    register long x8 asm("x8") = IsLinux() ? 222 : 477;
    asm volatile("cmn\txzr,xzr\n\t"  // clear carry flag
                 "svc\t0"
                 : "+r"(x0), "=@cccs"(failed), "+r"(x1), "+r"(x2), "+r"(x3),
                   "+r"(x4), "+r"(x5)
                 : "r"(x8)
                 : "memory");
    res = x0;
#else
#error "unsupported architecture"
#endif
    if (IsLinux())
      failed = (unsigned long)res > -4096ul;  // linux returns -errno
  } else {
    void *p = __sys_mmap(0, size, prot, flags, -1, 0, 0);
    return p == MAP_FAILED ? 0 : p;
  }
  return failed ? 0 : (void *)res;
}

/**
 * Allocates thread-local storage for a thread created by foreign code.
 *
 * This is used by cosmo_dlopen(). Memory is obtained using mmap() so
 * that it's safe to call from signal handlers. A PosixThread object is
 * created too, since a lot of code assumes `tib_pthread` isn't null.
 *
 * This function doesn't use tls, since the calling thread is assumed
 * to not have any yet. It also doesn't need any foreign memory, except
 * for a little bit of stack, so the result can be published right away
 *
 * @param tmpl is tib whose malloc heap and trace settings are inherited
 * @return tib, or null w/o errno
 */
struct CosmoTib *_mktls_foreign(struct CosmoTib *tmpl) {
  char *mem;
  struct CosmoTib *tib;
  if (!(mem = _mktls_impl(&tib, _mktls_mmap, tmpl)))
    return 0;
  struct PosixThread *pt =
      (struct PosixThread *)(mem + ROUNDUP(_mktls_size(),
                                           alignof(struct PosixThread)));
  pt->pt_flags = PT_STATIC;
  pt->pt_status = kPosixThreadDetached;
  pt->pt_locale = &__global_locale;
  pt->pt_tls = mem;
  pt->tib = tib;
  dll_init(&pt->list);
  tib->tib_pthread = (pthread_t)pt;
  tib->tib_malloc = tmpl->tib_malloc;
  tib->tib_sigmask = 0;  // we don't know what the foreign thread blocked
  tib->tib_flags |= TIB_FLAG_FOREIGN;
  return tib;
}

/**
 * Frees memory returned by _mktls_foreign().
 *
 * This doesn't use tls, so it's safe to call it from a thread exit hook.
 */
void _freetls_foreign(struct CosmoTib *tib) {
  struct PosixThread *pt = (struct PosixThread *)tib->tib_pthread;
  if (IsXnuSilicon()) {
    __syslib->__munmap(pt->pt_tls, _mktls_foreign_size());
  } else {
    __sys_munmap(pt->pt_tls, _mktls_foreign_size());
  }
}
