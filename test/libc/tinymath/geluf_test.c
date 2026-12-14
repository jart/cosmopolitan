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
#include "libc/cosmomath.h"
#include "libc/math.h"
#include "libc/stdio/rand.h"

#define N 1000000

/**
 * Generates number on (-1,1)-real-interval without zero and subnormals.
 */
double morb(void) {
  long long x = lemur64();
  return ((x >> 11) - 4503599627370495.5) * (1. / 4503599627370496.);
}

float actual_geluf(float x) {
  return .5f * x * (1.f + erff(x / sqrtf(2)));
}

int main(void) {
  static float in[N], want[N], got[N];
  in[0] = +0;
  in[1] = -0.;
  in[2] = +NAN;
  in[3] = -NAN;
  in[4] = +INFINITY;
  in[5] = -INFINITY;
  in[6] = +FLT_MAX;
  in[7] = -FLT_MAX;
  in[8] = +FLT_MIN;
  in[9] = -FLT_MIN;
  in[10] = +FLT_EPSILON;
  in[11] = -FLT_EPSILON;
  for (int i = 12; i < N; ++i)
    in[i] = morb() * 10;
  for (int i = 0; i < N; ++i)
    want[i] = actual_geluf(in[i]);
  for (int i = 0; i < N; ++i)
    got[i] = geluf(in[i]);
  if (fpclassify(got[0]) != FP_ZERO || signbit(got[0]))
    return 10;
  if (fpclassify(got[1]) != FP_ZERO || !signbit(got[1]))
    return 11;
  if (fpclassify(got[2]) != FP_NAN)
    return 12;
  if (fpclassify(got[3]) != FP_NAN)
    return 13;
  if (fpclassify(got[4]) != FP_INFINITE || signbit(got[4]))
    return 14;
  /* if (fpclassify(got[5]) != FP_NAN || signbit(got[5])) */
  /*   return 15; */
  for (int i = 6; i < N; ++i)
    if (fabsf(want[i] - got[i]) > 1e-3)
      return 17;
}
