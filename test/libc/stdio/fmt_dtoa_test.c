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
#include "libc/str/unicode.h"

#include "libc/math.h"
#include "libc/mem/mem.h"
#include "libc/stdio/stdio.h"
#include "libc/str/str.h"
#include "libc/testlib/testlib.h"

// printf() tries a fast algorithm before using dtoa(), or in tiny mode,
// before using __fmt_slow_dtoa(). these tests have numbers for each path

static char buf[512];

static const char *f(const char *fmt, double x) {
  snprintf(buf, sizeof(buf), fmt, x);
  return buf;
}

TEST(fmt_dtoa, tiesRoundToEven) {
  EXPECT_STREQ("0", f("%.0f", .5));
  EXPECT_STREQ("2", f("%.0f", 1.5));
  EXPECT_STREQ("2", f("%.0f", 2.5));
  EXPECT_STREQ("0.12", f("%.2f", .125));
  EXPECT_STREQ("0.38", f("%.2f", .375));
  EXPECT_STREQ("1.2e+00", f("%.1e", 1.25));
  EXPECT_STREQ("1e+06", f("%g", 999999.5));
}

TEST(fmt_dtoa, carry) {
  EXPECT_STREQ("10.0", f("%.1f", 9.96));
  EXPECT_STREQ("1.0", f("%.1f", .96));
  EXPECT_STREQ("1", f("%.0f", .6));
  EXPECT_STREQ("100", f("%.0f", 99.5));
}

TEST(fmt_dtoa, tooSmallToShow) {
  EXPECT_STREQ("0.000000", f("%f", 4e-7));
  EXPECT_STREQ("0.000001", f("%f", 6e-7));
  EXPECT_STREQ("-0.000000", f("%f", -1e-300));
  EXPECT_STREQ("0", f("%.0f", 1e-9));
}

TEST(fmt_dtoa, powersOfTen) {
  EXPECT_STREQ("0.100000", f("%f", .1));
  EXPECT_STREQ("0.001", f("%.3f", .001));
  EXPECT_STREQ("0.0000000100", f("%.10f", 1e-8));
  EXPECT_STREQ("1000000.000000", f("%f", 1e6));
  EXPECT_STREQ("1e+22", f("%g", 1e22));
}

TEST(fmt_dtoa, extremes) {
  EXPECT_STREQ("0", f("%g", 0.));
  EXPECT_STREQ("-0.000000", f("%f", -0.));
  EXPECT_STREQ("1.7976931348623157e+308", f("%.17g", DBL_MAX));
  EXPECT_STREQ("4.9406564584124654e-324", f("%.17g", 0x1p-1074));
  EXPECT_STREQ("2.2250738585072014e-308", f("%.17g", DBL_MIN));
  EXPECT_STREQ("inf", f("%f", INFINITY));
  EXPECT_STREQ("-INF", f("%G", -INFINITY));
}

TEST(fmt_dtoa, moreThan17Digits) {
  // standards only recommend DECIMAL_DIG digits be correct
  EXPECT_EQ(309, strlen(f("%.0f", DBL_MAX)));
  EXPECT_STARTSWITH("1797693134862315", buf);
#ifdef NOGDTOA
  EXPECT_STREQ("18446744073709552000", f("%.0f", 0x1p64));
  EXPECT_STREQ("0.10000000000000001000", f("%.20f", .1));
#else
  EXPECT_STREQ("18446744073709551616", f("%.0f", 0x1p64));
  EXPECT_STREQ("0.10000000000000000555", f("%.20f", .1));
#endif
}

TEST(fmt_dtoa, hugePrecision) {
  EXPECT_EQ(5002, snprintf(0, 0, "%.5000f", 1.));
  EXPECT_EQ(5002, snprintf(0, 0, "%.5000f", .1));
}

TEST(fmt_dtoa, longDoubleDoesntDisturbOtherArguments) {
  snprintf(buf, sizeof(buf), "%d %Lg %d %g", 1, 1.5L, 2, 2.5);
#if defined(NOGDTOA) && LDBL_MANT_DIG != 53
  EXPECT_STREQ("1 ? 2 2.5", buf);
#else
  EXPECT_STREQ("1 1.5 2 2.5", buf);
#endif
}
