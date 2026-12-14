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
#include "libc/math.h"

static const float GELU_COEF_A = .044715f;
static const float SQRT_2_OVER_PI = .79788456080286535587989211986876f;

/**
 * There's always room for GeLU.
 *
 * Computes `.5·x·(1 + tanh(√(2/π)·(x + 0.044715·x³)))`
 *
 * @note GeLU is actually `.5 * x * (1 + erf(x / sqrt(2)))` but with our
 *     fast tanhf() based approximation, we can vectorize it in vgeluf()
 *     very fast, where difference doesn't exceed 1e-3 and everything is
 *     trained on this approximation anyway, so it's important to use it
 */
float geluf(float x) {
  return .5f * x *
         (1.f + tanhf(SQRT_2_OVER_PI * x * (1.f + GELU_COEF_A * x * x)));
}
