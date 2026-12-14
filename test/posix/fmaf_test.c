// checks that fmaf() rounds once, including for subnormal results
//
// newlib just computes (x * y) + z, and a common way to write fmaf() is
// computing in double and then rounding to float. that's only correct if
// care is taken, since the exact result can need more than 53 bits, and
// then it gets rounded twice. every value expected here was computed
// exactly using rational arithmetic and then rounded once to float.
//
// this also works as a standalone test, e.g. on a system where blink's
// fma tests fail: cc tool/config/fmaf.c -lm && ./a.out
#include <math.h>
#include <stdio.h>
#include <string.h>

struct FmafCase {
  float x, y, z, want;
};

// volatile stops the compiler from folding fmaf() into a constant, so we
// test the c library rather than the compiler
static volatile struct FmafCase kCases[] = {
    // exact result is 1+2⁻²⁴+2⁻⁷⁰, just over halfway between two floats.
    // rounding to float directly gives 1+2⁻²³, but computing it in float,
    // or computing it in double and then rounding to float, both give 1
    {0x1.000002p-12f, -0x1.fffffcp-13f, 0x1.000002p+0f, 0x1.000002p+0f},
    // exact product is 1-2⁻⁴⁶, which rounds to 1 if it isn't fused
    {0x1.000002p+0f, 0x1.fffffcp-1f, -1, -0x1p-46f},
    // exact result is 2⁻¹⁴⁹ × (2²²+1.5-2⁻⁴⁶), a subnormal just below the
    // halfway point, so it rounds down. rounding to double first lands
    // exactly on the halfway point, which then rounds to even, i.e. up
    {0x1.000002p-75f, 0x1.fffffcp-76f, 0x1.000004p-127f, 0x1.000004p-127f},
    {-0x1.000002p-75f, 0x1.fffffcp-76f, -0x1.000004p-127f, -0x1.000004p-127f},
    // exact result is subnormal, but rounding the product first is off by
    // one ulp
    {0x1.001e56p-124f, 0x1.0004d4p+0f, -0x1.002294p-124f, 0x1.2dp-141f},
    // exact result is 2⁻¹⁴⁹ × 0.78, which rounds up to the smallest
    // subnormal, so results must not be flushed to zero, but rounding the
    // product first gives zero
    {0x1.0001e6p-123f, 0x1.001a76p+0f, -0x1.001c5cp-123f, 0x1p-149f},
    // exact result is -2⁻¹⁵⁰, a tie which rounds to even, i.e. negative zero
    {-0x1p-149f, 0x1p-1f, -0.0f, -0.0f},
};

static unsigned Bits(float x) {
  unsigned u;
  memcpy(&u, &x, sizeof(u));
  return u;
}

int main(void) {
  int i, rc = 0;
  float got, want;
  for (i = 0; i < (int)(sizeof(kCases) / sizeof(kCases[0])); ++i) {
    got = fmaf(kCases[i].x, kCases[i].y, kCases[i].z);
    want = kCases[i].want;
    // compare bits, so a zero with the wrong sign counts as a failure
    if (Bits(got) != Bits(want)) {
      fprintf(stderr, "fmaf(%a, %a, %a) = %a but should be %a\n", kCases[i].x,
              kCases[i].y, kCases[i].z, got, want);
      rc = 1;
    }
  }
  return rc;
}
