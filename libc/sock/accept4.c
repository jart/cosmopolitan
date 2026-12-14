/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2020 Justine Alexandra Roberts Tunney                              │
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
#include "libc/calls/cp.internal.h"
#include "libc/calls/internal.h"
#include "libc/dce.h"
#include "libc/intrin/strace.h"
#include "libc/sock/internal.h"
#include "libc/sock/sock.h"
#include "libc/sock/struct/sockaddr.h"
#include "libc/sock/struct/sockaddr.internal.h"
#include "libc/sock/syscall_fd.internal.h"
#include "libc/sysv/errfuns.h"
#include "libc/sysv/pib.h"

/**
 * Creates client socket file descriptor for incoming connection.
 *
 * When `fd` is in `O_NONBLOCK` mode, this function will raise `EAGAIN`
 * when no client is available to accept. To wait until a client exists
 * the poll() function may be called using `POLLIN`.
 *
 * On Linux, your `SO_RCVTIMEO` will timeout accept4(). Other OSes (i.e.
 * Windows, MacOS, and BSDs) do not support this and will block forever.
 *
 * On Windows, when this function blocks, there may be a 10 millisecond
 * delay on the handling of signals or thread cancelation.
 *
 * @param fd is the server socket file descriptor
 * @param opt_out_addr will receive the remote address
 * @param opt_inout_addrsize provides and receives out_addr's byte length
 * @param flags can have SOCK_{CLOEXEC,NONBLOCK}, which may apply to
 *     both the newly created socket and the server one
 * @return client fd which needs close(), or -1 w/ errno
 * @raise EAGAIN if `O_NONBLOCK` and no clients pending
 * @cancelationpoint
 * @asyncsignalsafe
 * @restartable (unless SO_RCVTIMEO)
 */
int accept4(int fd, struct sockaddr *opt_out_addr, uint32_t *opt_inout_addrsize,
            int flags) {
  int rc;
  struct sockaddr_storage ss;
  BEGIN_CANCELATION_POINT;

  memset(&ss, 0, sizeof(ss));
  if (__isfdkind(fd, kFdZip)) {
    rc = enotsock();
  } else if (!IsWindows()) {
    rc = sys_accept4(fd, &ss, flags);
  } else if (!__isfdopen(fd)) {
    rc = ebadf();
  } else if (__isfdkind(fd, kFdSocket)) {
    rc = sys_accept_nt(__get_pib()->fds.p + fd, &ss, flags);
  } else {
    rc = enotsock();
  }

  if (rc != -1) {
    if (IsBsd()) {
      __convert_bsd_to_sockaddr(&ss);
    }
    __write_sockaddr(&ss, opt_out_addr, opt_inout_addrsize);
  }

  END_CANCELATION_POINT;
  STRACE("accept4(%d, [%s]) -> %d% lm", fd,
         DescribeSockaddr(opt_out_addr,
                          opt_inout_addrsize ? *opt_inout_addrsize : 0),
         rc);
  return rc;
}
