#ifndef COSMOPOLITAN_LIBC_LOG_INTERNAL_H_
#define COSMOPOLITAN_LIBC_LOG_INTERNAL_H_
#include "libc/calls/struct/siginfo.h"
#include "libc/calls/struct/timespec.h"
COSMOPOLITAN_C_START_

/* The longest time that one crash report waits for addr2line. */
#define kAddr2lineMs 5000

extern bool __nocolor;
extern bool32 g_isrunningundermake;

void __start_fatal(const char *, int);
void __restore_tty(void);
void __oncrash(int, siginfo_t *, void *);
bool __oncrash_lock(void);
void __oncrash_unlock(void);
void __oncrash_die(int) wontreturn;
bool __addr2line_wait(int, struct timespec);
bool __addr2line_reap(int, struct timespec, int *);

COSMOPOLITAN_C_END_
#endif /* COSMOPOLITAN_LIBC_LOG_INTERNAL_H_ */
