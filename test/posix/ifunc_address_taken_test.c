// Copyright 2025 Justine Alexandra Roberts Tunney
//
// Permission to use, copy, modify, and/or distribute this software for
// any purpose with or without fee is hereby granted, provided that the
// above copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
// WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE
// AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
// DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR
// PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
// TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
// PERFORMANCE OF THIS SOFTWARE.

#include <math.h>
#include <stdio.h>

// sin() is defined with __target_clones(), which makes it an ifunc.
// when a static binary both calls an ifunc directly and also takes
// its address (like python's math module does), the linker gives it
// a canonical plt entry and a separate got slot. if the ifunc's init
// code only fills that second slot, then direct calls to sin() would
// fall through the plt into whichever ifunc comes next, e.g. __cos()

double (*g_sin)(double) = sin;

int main() {
  volatile double zero = 0, x = .99, pi = M_PI;
  if (sin(zero) != 0)
    return 1;
  if (sin(x) != g_sin(x))
    return 2;
  if (fabs(sin(x) - .83602597860052053) > 1e-15)
    return 3;
  if (fabs(sin(-pi)) > 1e-15)
    return 4;
  if (g_sin(zero) != 0)
    return 5;
}
