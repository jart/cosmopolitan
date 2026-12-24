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
#include "libc/runtime/fenv.h"
#include "libc/math.h"
#include "libc/str/str.h"
#include "libc/testlib/testlib.h"

TEST(fegetenv, onlyWritesToEnv) {
  struct {
    fenv_t env;
    unsigned char after[32];
  } x;
  memset(&x, 0xA5, sizeof(x));
  ASSERT_EQ(0, fegetenv(&x.env));
  for (int i = 0; i < 32; ++i)
    ASSERT_EQ(0xA5, x.after[i]);
}

TEST(fesetenv, restoresRoundingModeAndExceptions) {
  fenv_t env;
  ASSERT_EQ(0, feclearexcept(FE_ALL_EXCEPT));
  ASSERT_EQ(FE_TONEAREST, fegetround());
  ASSERT_EQ(0, fegetenv(&env));
  ASSERT_EQ(0, fesetround(FE_UPWARD));
  ASSERT_EQ(0, feraiseexcept(FE_DIVBYZERO));
  ASSERT_EQ(FE_UPWARD, fegetround());
  ASSERT_EQ(FE_DIVBYZERO, fetestexcept(FE_ALL_EXCEPT));
  ASSERT_EQ(0, fesetenv(&env));
  ASSERT_EQ(FE_TONEAREST, fegetround());
  ASSERT_EQ(0, fetestexcept(FE_ALL_EXCEPT));
}
