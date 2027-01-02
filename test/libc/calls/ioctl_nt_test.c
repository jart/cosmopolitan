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
// The Windows adapter code is static and depends on which adapters the
// machine has, so include it here and give it made up adapters instead.
#define ioctl ioctl_
#include "libc/calls/ioctl.c"
#undef ioctl
#include "libc/sock/sock.h"
#include "libc/testlib/testlib.h"

// links calloc(), which ioctl.c only references weakly
__static_yoink("__xcalloc");

static int adapters, unicasts, prefixes, addrs;
static struct NtIpAdapterAddresses adapter[2];
static struct NtIpAdapterUnicastAddress unicast[4];
static struct NtIpAdapterPrefix prefix[8];
static struct sockaddr_in6 addr[12];

void SetUp(void) {
  adapters = unicasts = prefixes = addrs = 0;
  bzero(adapter, sizeof(adapter));
  bzero(unicast, sizeof(unicast));
  bzero(prefix, sizeof(prefix));
  bzero(addr, sizeof(addr));
}

void TearDown(void) {
  freeHostInfo();
}

static struct sockaddr *MakeAddr(const char *ip) {
  struct sockaddr_in6 *in6 = &addr[addrs++];
  struct sockaddr_in *in4 = (struct sockaddr_in *)in6;
  if (inet_pton(AF_INET, ip, &in4->sin_addr) == 1) {
    in4->sin_family = AF_INET;
  } else {
    ASSERT_EQ(1, inet_pton(AF_INET6, ip, &in6->sin6_addr));
    in6->sin6_family = AF_INET6;
  }
  return (struct sockaddr *)in6;
}

static void AddAdapter(char16_t *name) {
  adapter[adapters].FriendlyName = name;
  adapter[adapters].OperStatus = kNtIfOperStatusUp;
  if (adapters)
    adapter[adapters - 1].Next = &adapter[adapters];
  ++adapters;
}

// adds address to last adapter
static void AddUnicast(const char *ip, int prefixlen) {
  struct NtIpAdapterUnicastAddress **p;
  p = &adapter[adapters - 1].FirstUnicastAddress;
  while (*p)
    p = &(*p)->Next;
  *p = &unicast[unicasts++];
  (*p)->Address.lpSockaddr = MakeAddr(ip);
  (*p)->OnLinkPrefixLength = prefixlen;
}

// adds prefix to last adapter
static void AddPrefix(const char *ip) {
  struct NtIpAdapterPrefix **p;
  p = &adapter[adapters - 1].FirstPrefix;
  while (*p)
    p = &(*p)->Next;
  *p = &prefix[prefixes++];
  (*p)->Address.lpSockaddr = MakeAddr(ip);
}

static const char *Query(int siocgif(int, struct ifreq *), const char *name) {
  struct ifreq ifr = {0};
  strlcpy(ifr.ifr_name, name, IFNAMSIZ);
  if (siocgif(-1, &ifr))
    return "error";
  return inet_ntoa(((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr);
}

TEST(createHostInfo, namesEqualOnceTruncated_areMadeUnique) {
  AddAdapter(u"vEthernet (Default Switch)");
  AddUnicast("172.20.0.1", 20);
  AddAdapter(u"vEthernet (Default two)");
  AddUnicast("fe80::1", 64);
  AddUnicast("10.0.0.1", 8);
  ASSERT_EQ(0, createHostInfo(adapter));
  EXPECT_STREQ("vEthernet_(Def", __hostInfo->name);
  // ipv4 and ipv6 addresses of an adapter share its name
  EXPECT_STREQ("vEthernet_(Defa", __hostInfo->next->name);
  EXPECT_STREQ("vEthernet_(Defa", __hostInfo->next->next->name);
  EXPECT_STREQ("255.255.240.0",
               Query(ioctl_siocgifnetmask_nt, "vEthernet_(Def"));
  EXPECT_STREQ("255.0.0.0", Query(ioctl_siocgifnetmask_nt, "vEthernet_(Defa"));
}

TEST(createHostInfo, ipv6OnlyAdapter_hasFlags) {
  struct ifreq ifr = {.ifr_name = "VPN"};
  AddAdapter(u"VPN");
  AddUnicast("fd00::1", 64);
  ASSERT_EQ(0, createHostInfo(adapter));
  EXPECT_SYS(0, 0, ioctl_siocgifflags_nt(-1, &ifr));
  EXPECT_TRUE(!!(ifr.ifr_flags & IFF_UP));
}

TEST(createHostInfo, ipv6BeforeIpv4_broadcastIsCorrect) {
  AddAdapter(u"Ethernet");
  AddUnicast("fe80::1", 64);
  AddUnicast("192.168.1.84", 24);
  AddPrefix("192.168.1.0");
  AddPrefix("192.168.1.84");
  AddPrefix("192.168.1.255");
  AddPrefix("224.0.0.0");
  AddPrefix("255.255.255.255");
  ASSERT_EQ(0, createHostInfo(adapter));
  EXPECT_STREQ("192.168.1.255", Query(ioctl_siocgifbrdaddr_nt, "Ethernet"));
}
