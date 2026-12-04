/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Sơn Trần-Nguyễn                                               │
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
#include "libc/atomic.h"
#include "libc/calls/calls.h"
#include "libc/calls/struct/rusage.internal.h"
#include "libc/calls/struct/sigaction.h"
#include "libc/calls/struct/sigset.h"
#include "libc/calls/struct/timespec.h"
#include "libc/calls/syscall-sysv.internal.h"
#include "libc/errno.h"
#include "libc/intrin/atomic.h"
#include "libc/log/internal.h"
#include "libc/runtime/runtime.h"
#include "libc/sock/struct/pollfd.h"
#include "libc/sysv/consts/clock.h"
#include "libc/sysv/consts/poll.h"
#include "libc/sysv/consts/sig.h"
#include "libc/sysv/consts/w.h"

// The longest time that a thread waits for the report of another thread.
#define kReportWaitMs 10000

// The time between two tries to take the lock of the report.
#define kReportTryMs 10

static atomic_uint g_report_lock;

/**
 * Takes the lock of the crash report.
 *
 * Only one thread at a time makes a crash report. A thread that crashes
 * while another thread makes its report waits here. It sleeps between
 * its tries, so it uses almost no processor time. The wait has a limit,
 * because the thread that holds the lock can stop for good. For example,
 * it can write its report to a pipe that no process reads.
 *
 * @return true if the caller holds the lock, or false at the limit
 * @asyncsignalsafe
 */
relegated bool __oncrash_lock(void) {
  int e = errno;
  bool got = false;
  struct timespec pause = timespec_frommillis(kReportTryMs);
  struct timespec deadline =
      timespec_add(timespec_mono(), timespec_frommillis(kReportWaitMs));
  for (;;) {
    if (!atomic_exchange_explicit(&g_report_lock, 1, memory_order_acquire)) {
      got = true;
      break;
    }
    if (timespec_cmp(timespec_mono(), deadline) >= 0)
      break;
    clock_nanosleep(CLOCK_REALTIME, 0, &pause, 0);
  }
  errno = e;
  return got;
}

/**
 * Releases the lock of the crash report.
 *
 * @asyncsignalsafe
 */
relegated void __oncrash_unlock(void) {
  atomic_store_explicit(&g_report_lock, 0, memory_order_release);
}

/**
 * Ends the process with the default action of a signal.
 *
 * @asyncsignalsafe
 */
relegated wontreturn void __oncrash_die(int sig) {
  sigset_t ss;
  struct sigaction sa;
  sigemptyset(&sa.sa_mask);
  sa.sa_handler = SIG_DFL;
  sa.sa_flags = 0;
  sigaction(sig, &sa, 0);
  sigemptyset(&ss);
  sigaddset(&ss, sig);
  sigprocmask(SIG_UNBLOCK, &ss, 0);
  raise(sig);
  _Exit(128 + sig);
}

/**
 * Waits for the output of addr2line.
 *
 * A crash report must not wait for addr2line with no limit, because the
 * process does not end before its report ends.
 *
 * @param fd is the read end of the pipe of addr2line
 * @param deadline is a time of the monotonic clock
 * @return true if a read of fd does not block, or false at the deadline
 * @asyncsignalsafe
 */
relegated bool __addr2line_wait(int fd, struct timespec deadline) {
  int rc, e = errno;
  bool ready = false;
  struct pollfd pf;
  struct timespec now;
  for (;;) {
    now = timespec_mono();
    if (timespec_cmp(now, deadline) >= 0)
      break;
    pf.fd = fd;
    pf.events = POLLIN;
    pf.revents = 0;
    rc = poll(&pf, 1, timespec_tomillis(timespec_sub(deadline, now)));
    if (rc > 0) {
      ready = true;
      break;
    }
    if (rc == -1 && errno != EINTR)
      break;
  }
  errno = e;
  return ready;
}

/**
 * Waits for the end of addr2line, and stops it at the deadline.
 *
 * A wait4() that blocks is not safe in a crash report. When the program
 * ignores SIGCHLD, the system removes a child at its end. On XNU and on
 * the BSD systems, a wait4() that waits at that time continues only
 * when the process has no other child. Thus this function asks with
 * WNOHANG, with pauses of 1 ms.
 *
 * @param pid is the process of addr2line
 * @param deadline is a time of the monotonic clock
 * @param ws gets the status of addr2line
 * @return true if ws has the status, or false if the system removed
 *     the child or the child did not end
 * @asyncsignalsafe
 */
relegated bool __addr2line_reap(int pid, struct timespec deadline, int *ws) {
  int rc, e = errno;
  bool got = false, stopped = false;
  struct timespec pause = timespec_frommillis(1);
  for (;;) {
    rc = sys_wait4(pid, ws, WNOHANG, 0);
    if (rc == pid) {
      got = true;
      break;
    }
    if (rc == -1 && errno != EINTR)
      break;
    if (timespec_cmp(timespec_mono(), deadline) >= 0) {
      if (stopped)
        break;
      // addr2line did not end in its time. it gets 1 more second to
      // end after the signal
      sys_kill(pid, SIGKILL, 1);
      stopped = true;
      deadline = timespec_add(deadline, timespec_frommillis(1000));
    }
    clock_nanosleep(CLOCK_REALTIME, 0, &pause, 0);
  }
  errno = e;
  return got;
}
