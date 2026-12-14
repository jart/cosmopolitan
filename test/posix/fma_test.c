// checks that fma() rounds once, including for subnormal results
//
// newlib just computes (x * y) + z, and other implementations can still
// round twice, e.g. by computing in x87 long double and then rounding to
// double, or by only being fused when the result is normal. every value
// expected here was computed exactly using rational arithmetic and then
// rounded once to double.
//
// this also works as a standalone test, e.g. on a system where blink's
// fma tests fail: cc tool/config/fma.c -lm && ./a.out
#include <math.h>
#include <stdio.h>
#include <string.h>

struct FmaCase {
  double x, y, z, want;
};

// volatile stops the compiler from folding fma() into a constant, so we
// test the c library rather than the compiler
static volatile struct FmaCase kCases[] = {
    // exact product is 1-2⁻⁵⁴, which rounds to 1 if it isn't fused
    {0x1.0000002p+0, 0x1.ffffffcp-1, -1, -0x1p-54},
    // exact product is 2¹⁰²⁴, which overflows if it isn't fused
    {0x1p1023, 2, -0x1p1023, 0x1p1023},
    // exact result is just above halfway between 1 and the next double.
    // rounding it to the 64-bit significand of an x87 long double first,
    // e.g. computing (double)fmal(x, y, z), lands exactly on the halfway
    // point, which then rounds to even, giving 1 instead
    {0x1.0000002783bd5p+0, 0x1.00000033d854bp+0, -0x1.6d70480000000p-26,
     0x1.0000000000001p+0},
    // exact result is 2⁻¹⁰⁷⁴ × 1.0000001, which rounds to the smallest
    // subnormal, but rounding the product first leaves a tie that goes
    // to zero
    {0x1.0000002p-1021, 0x1.0000004p+0, -0x1.0000006p-1021, 0x1p-1074},
    {-0x1.0000002p-1021, 0x1.0000004p+0, 0x1.0000006p-1021, -0x1p-1074},
    // exact result is 2⁻¹⁰⁷⁴ × 3.0000002, which rounds to 3 subnormal
    // ulps, but rounding the product first leaves a tie that goes to 4
    {0x1.0000002p-1021, 0x1.000000cp+0, -0x1.000000ep-1021, 0x3p-1074},
    // exact result is 2⁻¹⁰⁷⁴ × 0.75, which rounds up to the smallest
    // subnormal, so results must not be flushed to zero
    {0x1.0000002p-1022, 0x1.0000006p+0, -0x1.0000008p-1022, 0x1p-1074},
    // exact result is 2⁻¹⁰⁷⁴ × 16384.75, in the middle of the subnormals
    {0x1.0000002p-1022, 0x1.0000006p+0, -0x1.0000007ffcp-1022, 0x4001p-1074},
    // exact result is 2⁻¹⁰⁷⁴ × 1.5, a tie that goes to the even 2 ulps
    {0x1.0000004p-1022, 0x1.0000006p+0, -0x1.000000ap-1022, 0x2p-1074},
};

static unsigned long long Bits(double x) {
  unsigned long long u;
  memcpy(&u, &x, sizeof(u));
  return u;
}

int main(void) {
  int i, rc = 0;
  double got, want;
  for (i = 0; i < (int)(sizeof(kCases) / sizeof(kCases[0])); ++i) {
    got = fma(kCases[i].x, kCases[i].y, kCases[i].z);
    want = kCases[i].want;
    // compare bits, so a zero with the wrong sign counts as a failure
    if (Bits(got) != Bits(want)) {
      fprintf(stderr, "fma(%a, %a, %a) = %a but should be %a\n", kCases[i].x,
              kCases[i].y, kCases[i].z, got, want);
      rc = 1;
    }
  }
  return rc;
}
