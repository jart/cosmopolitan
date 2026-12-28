/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Hugues Morisset                                               │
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
#include "libc/calls/struct/rlimit.h"
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/intrin/newbie.h"
#include "libc/mem/mem.h"
#include "libc/runtime/runtime.h"
#include "libc/sock/ifaddrs.h"
#include "libc/sock/struct/sockaddr.h"
#include "libc/sock/struct/sockaddr6.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/af.h"
#include "libc/testlib/subprocess.h"
#include "libc/testlib/testlib.h"

TEST(getifaddrs, test) {
  uint16_t *junk;
  bool foundloopback = false;
  struct ifaddrs *ifas, *ifa;
  // leave AF_INET bytes in the heap so reading uninitialized memory shows up
  ASSERT_NE(NULL, (junk = malloc(16384)));
  for (int i = 0; i < 16384 / 2; ++i)
    junk[i] = AF_INET;
  free(junk);
  ASSERT_EQ(0, getifaddrs(&ifas));
  for (ifa = ifas; ifa; ifa = ifa->ifa_next) {
    EXPECT_GE(ifa->ifa_name[0] & 255, ' ');
    if (ifa->ifa_addr->sa_family == AF_INET) {
      struct sockaddr_in *addr = (struct sockaddr_in *)ifa->ifa_addr;
      struct sockaddr_in *mask = (struct sockaddr_in *)ifa->ifa_netmask;
      if (addr->sin_addr.s_addr == htobe32(0x7f000001)) {
        foundloopback = true;
        EXPECT_EQ(0xff000000, be32toh(mask->sin_addr.s_addr));
      }
    } else if (ifa->ifa_addr->sa_family == AF_INET6) {
      // netmask must be ones followed by zeros
      uint128_t mask;
      memcpy(&mask, &((struct sockaddr_in6 *)ifa->ifa_netmask)->sin6_addr, 16);
      mask = ~be128toh(mask);
      EXPECT_TRUE(!(mask & (mask + 1)));
    }
  }
  EXPECT_TRUE(foundloopback);
  freeifaddrs(ifas);
}

TEST(getifaddrs, socketFails_returnsError) {
  if (IsWindows())
    return;  // no RLIMIT_NOFILE
  SPAWN(fork);
  struct ifaddrs *ifas;
  ASSERT_EQ(0, setrlimit(RLIMIT_NOFILE, &(struct rlimit){0, 0}));
  ASSERT_SYS(EMFILE, -1, getifaddrs(&ifas));
  EXITS(0);
}
