#ifndef COSMOPOLITAN_LIBC_THREAD_TLS_H_
#define COSMOPOLITAN_LIBC_THREAD_TLS_H_
#include "libc/dce.h"

#define TLS_ALIGNMENT 64

#define TIB_FLAG_VFORKED 1
#define TIB_FLAG_SPAWNED 2
#define TIB_FLAG_FOREIGN 4 /* tib was lazily made for foreign thread */

#ifdef MODE_DBG
#define PTHREAD_KEYS_FAST 0
#else
#define PTHREAD_KEYS_FAST 37
#endif

#if !(__ASSEMBLER__ + __LINKER__ + 0)
#include "libc/intrin/likely.h"
#include "libc/macros.h"
#include "libc/nt/struct/teb.h"
#include "libc/nt/thread.h"

COSMOPOLITAN_C_START_

struct CosmoFtrace {   /* 16 */
  char ft_once;        /*  0 */
  int ft_skew;         /*  4 */
  int64_t ft_lastaddr; /*  8 */
};

/* cosmopolitan thread information block (1024 bytes) */
/* NOTE: update aarch64 libc/errno.h if sizeof changes */
/* NOTE: update aarch64 libc/proc/vfork.S if sizeof changes */
/* NOTE: update aarch64 libc/nexgen32e/gc.S if sizeof changes */
/* NOTE: update aarch64 libc/thread/mktls.c if sizeof changes */
struct CosmoTib {
  struct CosmoTib *tib_self;      /* 0x00 */
  struct CosmoFtrace tib_ftracer; /* 0x08 */
  void *(*tib_malloc)(void);      /* 0x18 */
  _Atomic(int32_t) tib_ptid;      /* 0x20 transitions 0 → tid */
  intptr_t tib_pthread;           /* 0x28 */
  struct CosmoTib *tib_self2;     /* 0x30 */
  _Atomic(int32_t) tib_ctid;      /* 0x38 transitions -1 → tid → 0 */
  int32_t tib_errno;              /* 0x3c */
  uint64_t tib_flags;             /* 0x40 */
  void *tib_garbages;             /* 0x48 */
  int tib_ftrace;                 /* inherited */
  int tib_strace;                 /* inherited */
  _Atomic(uint64_t) tib_sigmask;  /* inherited */
  _Atomic(uint64_t) tib_sigpending;
  _Atomic(uint64_t) tib_syshand; /* win32=kThread, xnusilicon=pthread_t */
  char *tib_sigstack_addr;
  uint32_t tib_sigstack_size;
  uint32_t tib_sigstack_flags;
  void *tib_nsync;
  void *tib_atexit;
  intptr_t tib_events[2];
  void *tib_sigjmpbuf;
  void *tib_vfork;
  void *tib_keys_static[37];
  void **tib_keys_dynamic;
  void *tib_locks[64];
  char tib_rseq[32];
} __attribute__((__aligned__(64)));

extern unsigned __tls_index;
extern char __tls_foreign;

/* values of __tls_foreign on aarch64 (see libc/sysv/tlsasm.S) */
#define TLS_FOREIGN_NONE    0 /* x28 is the tls register */
#define TLS_FOREIGN_SLOT    1 /* [tpidr_el0+__tls_index] if not x28 */
#define TLS_FOREIGN_TSD     2 /* [tpidrro_el0+__tls_index] apple tsd */
#define TLS_FOREIGN_TSDCALL 3 /* __syslib->__pthread_getspecific() */

extern unsigned long __tls_xnu_key; /* pthread key plus one, or zero */
char *__tls_foreign_slow(void) libcesque;
void __tls_foreign_publish(void *) libcesque;

char *_mktls(struct CosmoTib **) libcesque;
struct CosmoTib *_mktls_foreign(struct CosmoTib *) libcesque;
void _freetls_foreign(struct CosmoTib *) libcesque;
void __bootstrap_tls(struct CosmoTib *, char *) libcesque;

#ifdef __x86_64__
extern char __tls_enabled;
#define __tls_enabled_set(x) __tls_enabled = x
#elif defined(__aarch64__)
#define __tls_enabled        true
#define __tls_enabled_set(x) (void)0
#else
#error "unsupported architecture"
#endif

void __set_tls(struct CosmoTib *) libcesque;
struct CosmoTib *__get_tls_rax(void) dontthrow pureconst;

#if defined(__x86_64__) && (SupportsWindows() || SupportsXnu())
#define __get_tls_privileged() __get_tls_rax()
#else
#define __get_tls_privileged() __get_tls()
#endif

/**
 * Returns location of thread information block.
 *
 * This can't be used in privileged functions.
 */
forceinline pureconst struct CosmoTib *__get_tls(void) {
#if __x86_64__
  return __get_tls_rax();
#elif defined(__aarch64__)
  // calls __get_tls_xN where xN is whatever register gcc picks. the
  // getter only clobbers xN (see libc/sysv/tlsasm.S) so we can avoid
  // trusting x28, which is garbage when foreign code calls into us. a
  // linker veneer may clobber x16 and x17 if the getter is far away
  struct CosmoTib *__tls;
  __asm__("bl\t__get_tls_%0"
          : "=r"(__tls)
          : /* no inputs */
          : "x16", "x17", "x30");
  return __tls - 1;
#endif
}

forceinline pureconst struct CosmoTib *__get_tls_win32(void) {
#ifdef __x86_64__
  struct CosmoTib *tib;
  // bare metal shares windows signal code but keeps its tib in %fs
  if (IsMetal())
    return __get_tls();
  __asm__("mov\t%%gs:0x1480(,%1,8),%0"
          : "=r"(tib)
          : "r"((long)__tls_index)
          : "memory");
  return tib;
#else
  return (struct CosmoTib *)NtCurrentTeb()->TlsSlots[__tls_index];
#endif
}

forceinline void __set_tls_win32(void *tls) {
#ifdef __x86_64__
  __asm__ volatile("mov\t%1,%%gs:0x1480(,%0,8)"
                   : /* no outputs */
                   : "r"((long)__tls_index), "r"(tls)
                   : "memory");
#else
  NtCurrentTeb()->TlsSlots[__tls_index] = tls;
#endif
}

#ifdef __x86_64__
#define __adj_tls(tib) (tib)
#elif defined(__aarch64__)
#define __adj_tls(tib) ((struct CosmoTib *)(tib) + 1)
#endif

COSMOPOLITAN_C_END_
#endif /* !(__ASSEMBLER__ + __LINKER__ + 0) */
#endif /* COSMOPOLITAN_LIBC_THREAD_TLS_H_ */
