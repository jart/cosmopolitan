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
#include "libc/str/clodhash.h"
#include "libc/calls/calls.h"
#include "libc/macros.h"
#include "libc/runtime/runtime.h"
#include "libc/runtime/sysconf.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/map.h"
#include "libc/sysv/consts/prot.h"
#include "libc/testlib/benchmark.h"
#include "libc/testlib/testlib.h"

// these values must be the same on every os, architecture, and cpu
static const struct {
  const char *s;
  uint64_t h;
} kGolden[] = {
    {"", 0xfdeb9f3bdc94a1bb},
    {"a", 0x896712bd2131201a},
    {"b", 0xcbb96d09c8e5a353},
    {"hello", 0x88283f43f5abe3eb},
    {"hellohe", 0x84ea3be35ef48ffa},
    {"hellohel", 0xa9e408a72c2b4b4b},
    {"hellohell", 0x82a769127600498a},
    {"hellohellohello", 0xc46b4760ef31bea9},
    {"hellohellohelloh", 0xb8560d693fe11acd},
    {"hellohellohellohe", 0x8a2e6dfb01efec57},
    {"hellohellohellohellohellohellohel", 0xd852f2a7fb562555},
    {"hellohellohellohellohellohellohellohello", 0xcfe5497a57e6875f},
    {"o/aarch64/libc/str/clodhash.o", 0x7835b1437a0f511b},
    {"o/x86_64/third_party/make/make.dbg", 0x5822e12c455f266e},
};

static void fill(char *p, int n) {
  for (int i = 0; i < n; ++i)
    p[i] = (i * 7 + n) % 255 + 1;
  p[n] = 0;
}

TEST(clodhash, golden) {
  for (int i = 0; i < ARRAYLEN(kGolden); ++i) {
    EXPECT_EQ(kGolden[i].h, clodhash(kGolden[i].s));
    EXPECT_EQ(kGolden[i].h, clodhash_pure(kGolden[i].s));
  }
}

TEST(clodhash, highBytes) {
  char s[36];
  for (int i = 0; i < 35; ++i)
    s[i] = "\x80\xff\xfe\x01\x7f"[i % 5];
  s[35] = 0;
  EXPECT_EQ(0xbbb4d123aae2f4d7, clodhash(s));
  EXPECT_EQ(0xbbb4d123aae2f4d7, clodhash_pure(s));
}

TEST(clodhash, allLengths) {
  char s[256];
  uint64_t a = 0, b = 0;
  for (int n = 0; n < 256; ++n) {
    fill(s, n);
    a = a * 31 + clodhash(s);
    b = b * 31 + clodhash_pure(s);
  }
  EXPECT_EQ(0xb901b42d7b7cc102, a);
  EXPECT_EQ(0xb901b42d7b7cc102, b);
}

// result can't depend on alignment or the bytes after the nul, and we
// can't read into the next page unless the string actually goes there
TEST(clodhash, pageBoundary) {
  int gran = MAX(8192, sysconf(_SC_GRANSIZE));
  char *map = mmap(0, gran * 2, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  ASSERT_NE(MAP_FAILED, map);
  ASSERT_SYS(0, 0, mprotect(map + gran, gran, PROT_NONE));
  char *end = map + gran;
  for (int n = 0; n < 100; ++n) {
    char want[100];
    fill(want, n);
    uint64_t h = clodhash_pure(want);
    for (int tail = 0; tail < 40; ++tail) {
      memset(end - 200, 0xA5, 200);
      char *s = end - tail - n - 1;
      memcpy(s, want, n + 1);
      ASSERT_EQ(h, clodhash(s));
      ASSERT_EQ(h, clodhash_pure(s));
      // straddle a 4096 byte boundary that's fully mapped
      s = end - 4096 - tail;
      memset(s - 16, 0xA5, 200);
      memcpy(s, want, n + 1);
      ASSERT_EQ(h, clodhash(s));
    }
  }
  ASSERT_SYS(0, 0, munmap(map, gran * 2));
}

// these values must be the same on every os, architecture, and cpu
static const struct {
  const char *p;
  size_t n;
  uint64_t h;
} kGoldenBytes[] = {
    {"", 0, 0xfdeb9f3bdc94a1bb},
    {"a", 1, 0xeb2f9904c2242f96},
    {"a\000", 2, 0x4cf81f4ae5392537},
    {"hello", 5, 0x9f3d9fe266c5d6f3},
    {"hellohellohelloh", 16, 0xd4de71d147d12785},
    {"hellohellohellohellohellohellohellohello", 40, 0x88904e76f3377f1b},
    {"\000hello\000world\377\200", 14, 0x8cfa6a536e6913c3},
};

TEST(clodhash_bytes, golden) {
  for (int i = 0; i < ARRAYLEN(kGoldenBytes); ++i) {
    EXPECT_EQ(kGoldenBytes[i].h,
              clodhash_bytes(kGoldenBytes[i].p, kGoldenBytes[i].n));
    EXPECT_EQ(kGoldenBytes[i].h,
              clodhash_bytes_pure(kGoldenBytes[i].p, kGoldenBytes[i].n));
  }
  EXPECT_EQ(kGoldenBytes[0].h, clodhash_bytes(0, 0));
}

TEST(clodhash_bytes, allLengths) {
  char s[256];
  uint64_t a = 0, b = 0;
  for (int n = 0; n < 256; ++n) {
    fill(s, n);
    a = a * 31 + clodhash_bytes(s, n);
    b = b * 31 + clodhash_bytes_pure(s, n);
  }
  EXPECT_EQ(0x5acd338ed622c76b, a);
  EXPECT_EQ(0x5acd338ed622c76b, b);
}

TEST(clodhash_bytes, allNuls) {
  char s[256] = {0};
  uint64_t a = 0, b = 0;
  for (int n = 0; n < 256; ++n) {
    a = a * 31 + clodhash_bytes(s, n);
    b = b * 31 + clodhash_bytes_pure(s, n);
  }
  EXPECT_EQ(0x606285043c791e12, a);
  EXPECT_EQ(0x606285043c791e12, b);
}

TEST(clodhash_bytes, pageBoundary) {
  int gran = MAX(8192, sysconf(_SC_GRANSIZE));
  char *map = mmap(0, gran * 2, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  ASSERT_NE(MAP_FAILED, map);
  ASSERT_SYS(0, 0, mprotect(map + gran, gran, PROT_NONE));
  char *end = map + gran;
  for (int n = 0; n < 100; ++n) {
    char want[100];
    fill(want, n);
    uint64_t h = clodhash_bytes_pure(want, n);
    for (int tail = 0; tail < 40; ++tail) {
      memset(end - 200, 0xA5, 200);
      char *s = end - tail - n;
      memcpy(s, want, n);
      ASSERT_EQ(h, clodhash_bytes(s, n));
      ASSERT_EQ(h, clodhash_bytes_pure(s, n));
      // straddle a 4096 byte boundary that's fully mapped
      s = end - 4096 - tail;
      memset(s - 16, 0xA5, 200);
      memcpy(s, want, n);
      ASSERT_EQ(h, clodhash_bytes(s, n));
    }
  }
  ASSERT_SYS(0, 0, munmap(map, gran * 2));
}

BENCH(clodhash, bench) {
#define SHORT __veil("r", "hello")
#define LONG  __veil("r", "hellohellohellohellohellohellohellohello")
  BENCHMARK(1000, 1, __expropriate(clodhash(SHORT)));
  BENCHMARK(1000, 1, __expropriate(clodhash_pure(SHORT)));
  BENCHMARK(1000, 1, __expropriate(clodhash(LONG)));
  BENCHMARK(1000, 1, __expropriate(clodhash_pure(LONG)));
  BENCHMARK(1000, 1, __expropriate(clodhash_bytes(SHORT, 5)));
  BENCHMARK(1000, 1, __expropriate(clodhash_bytes_pure(SHORT, 5)));
  BENCHMARK(1000, 1, __expropriate(clodhash_bytes(LONG, 40)));
  BENCHMARK(1000, 1, __expropriate(clodhash_bytes_pure(LONG, 40)));
}
