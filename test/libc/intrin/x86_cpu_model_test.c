/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2021 Justine Alexandra Roberts Tunney                              │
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
#include "libc/intrin/kprintf.h"
#include "libc/intrin/x86.h"
#include "libc/nexgen32e/x86feature.h"
#include "libc/testlib/testlib.h"
#ifdef __x86_64__

// __builtin_cpu_supports() is compiled by gcc using the feature numbers
// from libgcc's i386-cpuinfo.h, but __cpu_model and __cpu_features2 are
// populated by libc/intrin/x86.c using compiler-rt's numbering. so this
// test checks the two agree, by asking about features that live in each
// of the four 32-bit words.

TEST(__cpu_model, isInitializedByConstructor) {
  EXPECT_NE(0, __cpu_model.__cpu_vendor);
  EXPECT_LT(__cpu_model.__cpu_vendor, VENDOR_MAX);
  EXPECT_LT(__cpu_model.__cpu_type, CPU_TYPE_MAX);
  EXPECT_LT(__cpu_model.__cpu_subtype, CPU_SUBTYPE_MAX);
}

TEST(__builtin_cpu_supports, agreesWithCpuid) {
  EXPECT_EQ(X86_HAVE(POPCNT), !!__builtin_cpu_supports("popcnt"));
  EXPECT_EQ(X86_HAVE(SSE4_2), !!__builtin_cpu_supports("sse4.2"));
  EXPECT_EQ(X86_HAVE(BMI2), !!__builtin_cpu_supports("bmi2"));
  EXPECT_EQ(X86_HAVE(GFNI), !!__builtin_cpu_supports("gfni"));
  EXPECT_EQ(X86_HAVE(ADX), !!__builtin_cpu_supports("adx"));
  EXPECT_EQ(X86_HAVE(RDRND), !!__builtin_cpu_supports("rdrnd"));
  EXPECT_EQ(X86_HAVE(SHA), !!__builtin_cpu_supports("sha"));
}

TEST(__builtin_cpu_is, agreesWithVendor) {
  EXPECT_EQ(__cpu_model.__cpu_vendor == VENDOR_INTEL,
            !!__builtin_cpu_is("intel"));
  EXPECT_EQ(__cpu_model.__cpu_vendor == VENDOR_AMD, !!__builtin_cpu_is("amd"));
}

TEST(__cpu_march, test) {
  const char *march = __cpu_march(__cpu_model.__cpu_subtype);
  kprintf("vendor=%u type=%u subtype=%u march=%s\n",
          __cpu_model.__cpu_vendor, __cpu_model.__cpu_type,
          __cpu_model.__cpu_subtype, march ? march : "(null)");
}

#endif /* __x86_64__ */
