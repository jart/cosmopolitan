/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Justine Alexandra Roberts Tunney                              │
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
#include "dsp/core/illumination.h"
#include "libc/macros.h"
#include "libc/math.h"
#include "libc/mem/gc.h"
#include "libc/mem/mem.h"
#include "libc/str/str.h"
#include "libc/testlib/testlib.h"
#include "libc/x/x.h"
#include "tool/viz/lib/knobs.h"
#include "tool/viz/lib/ycbcr.h"

struct YCbCr *y;
unsigned char *Y, *Cb, *Cr, *RGB;
double cell = 1;

void Free(void) {
  free(Y), Y = NULL;
  free(Cb), Cb = NULL;
  free(Cr), Cr = NULL;
  free(RGB), RGB = NULL;
}

void *Copy(const void *p, size_t n) {
  return memcpy(xmalloc(n), p, n);
}

void SetUp(void) {
  YCbCrInit(&y, false, 219, 2.4, kBt601Primaries, kIlluminantD65);
}

void TearDown(void) {
  Free();
  YCbCrFree(&y);
  pf8_ = pf9_ = pf10_ = false;
  cell = 1;
}

void Allocate(long ys, long xs, long dyn, long dxn) {
  Free();
  Y = xmalloc(ys * xs);
  Cb = xmalloc(ys * xs / 4);
  Cr = xmalloc(ys * xs / 4);
  RGB = xmalloc(dyn * dxn * 3);
  memset(Y, 126, ys * xs);
  memset(Cb, 128, ys * xs / 4);
  memset(Cr, 128, ys * xs / 4);
}

void Scale(long dyn, long dxn, long syn, long sxn, long ys, long xs) {
  YCbCr2RgbScale(y, dyn, dxn, (void *)RGB, cell, syn, sxn, ys, xs, (void *)Y,
                 ys / 2, xs / 2, (void *)Cb, (void *)Cr);
}

// converts a single color
unsigned Convert(int luma, int cb, int cr) {
  unsigned char Y[4], B = cb, R = cr, O[3];
  memset(Y, luma, 4);
  YCbCr2RgbScale(y, 1, 1, (void *)O, cell, 2, 2, 2, 2, (void *)Y, 1, 1,
                 (void *)&B, (void *)&R);
  return O[0] << 16 | O[1] << 8 | O[2];
}

// returns output coordinate where blue changes
double FindEdge(const unsigned char *p, long n, long stride) {
  long i;
  double lo = p[0], hi = p[(n - 1) * stride], sum = 0;
  ASSERT_GT(hi, lo);
  for (i = 0; i < n; ++i)
    sum += (hi - p[i * stride]) / (hi - lo);
  return sum;
}

TEST(ycbcr2rgb3, testLevels_tv) {
  EXPECT_EQ(0x000000, Convert(16, 128, 128));
  EXPECT_EQ(0xffffff, Convert(235, 128, 128));
  EXPECT_EQ(0x000000, Convert(0, 128, 128));
  EXPECT_EQ(0xffffff, Convert(255, 128, 128));
}

TEST(ycbcr2rgb3, testLevels_blackAndWhite) {
  YCbCrInit(&y, true, 219, 2.4, kBt601Primaries, kIlluminantD65);
  EXPECT_EQ(0x000000, Convert(16, 0, 255));
  EXPECT_EQ(0xffffff, Convert(235, 0, 255));
}

TEST(ycbcr2rgb3, testLevels_jpeg) {
  YCbCrInit(&y, false, 255, 2.4, kBt601Primaries, kIlluminantD65);
  pf10_ = true;  // disable gamma
  for (int i = 0; i < 256; ++i)
    EXPECT_EQ(i * 0x010101, Convert(i, 128, 128));
}

TEST(ycbcr2rgb3, testPrimaryColors) {
  pf10_ = true;
  // these are the official bt.601 color bars at 100% saturation
  static const struct {
    int rgb, y, cb, cr;
  } kBars[] = {
      {0xff0000, 81, 90, 240},   //
      {0x00ff00, 145, 54, 34},   //
      {0x0000ff, 41, 240, 110},  //
      {0xffff00, 210, 16, 146},  //
      {0x00ffff, 170, 166, 16},  //
      {0xff00ff, 106, 202, 222},
  };
  for (int i = 0; i < ARRAYLEN(kBars); ++i) {
    unsigned got = Convert(kBars[i].y, kBars[i].cb, kBars[i].cr);
    for (int j = 0; j < 24; j += 8)
      EXPECT_EQ(true,
                ABS((int)(got >> j & 255) - (kBars[i].rgb >> j & 255)) <= 2,
                "want %06x got %06x", kBars[i].rgb, got);
  }
}

TEST(ycbcr2rgb3, testInputIsntModified) {
  Allocate(480, 640, 40, 60);
  for (int i = 0; i < 480 * 640; ++i)
    Y[i] = i * 7;
  for (int i = 0; i < 480 * 640 / 4; ++i)
    Cb[i] = i * 5, Cr[i] = i * 3;
  unsigned char *Y2 = gc(Copy(Y, 480 * 640));
  unsigned char *Cb2 = gc(Copy(Cb, 480 * 640 / 4));
  unsigned char *Cr2 = gc(Copy(Cr, 480 * 640 / 4));
  pf8_ = pf9_ = true;
  Scale(40, 60, 480, 640, 480, 640);
  EXPECT_EQ(0, memcmp(Y, Y2, 480 * 640));
  EXPECT_EQ(0, memcmp(Cb, Cb2, 480 * 640 / 4));
  EXPECT_EQ(0, memcmp(Cr, Cr2, 480 * 640 / 4));
}

TEST(ycbcr2rgb3, testChromaIsAligned) {
  static const short kSizes[][6] = {
      // dyn, dxn, syn, sxn, ys, xs
      {100, 320, 480, 640, 480, 640},     // simple
      {100, 160, 480, 640, 480, 640},     // magikarp
      {700, 1000, 480, 640, 480, 640},    // enlarging
      {30, 400, 1072, 850, 1072, 864},    // padded with many halvings
      {300, 40, 1080, 1920, 1088, 1920},  // padded with many halvings
      {90, 212, 358, 854, 368, 864},      // padded on both axes
  };
  for (int i = 0; i < ARRAYLEN(kSizes) * 2; ++i) {
    cell = 1 + i / ARRAYLEN(kSizes);
    // narrow kernels can't resolve the position of an edge as precisely
    double limit = cell == 1 ? .1 : .2;
    long dyn = kSizes[i % ARRAYLEN(kSizes)][0],
         dxn = kSizes[i % ARRAYLEN(kSizes)][1];
    long syn = kSizes[i % ARRAYLEN(kSizes)][2],
         sxn = kSizes[i % ARRAYLEN(kSizes)][3];
    long ys = kSizes[i % ARRAYLEN(kSizes)][4],
         xs = kSizes[i % ARRAYLEN(kSizes)][5];
    for (int axis = 0; axis < 2; ++axis) {
      Allocate(ys, xs, dyn, dxn);
      long edge = (axis ? syn : sxn) / 4;
      for (long r = 0; r < ys / 2; ++r)
        for (long c = 0; c < xs / 2; ++c)
          Cb[r * (xs / 2) + c] = (axis ? r : c) < edge ? 108 : 148;
      Scale(dyn, dxn, syn, sxn, ys, xs);
      double want = edge * 2. * (axis ? dyn : dxn) / (axis ? syn : sxn);
      double got = axis ? FindEdge(RGB + dyn * dxn * 2 + dxn / 2, dyn, dxn)
                        : FindEdge(RGB + dyn * dxn * 2 + dyn / 2 * dxn, dxn, 1);
      EXPECT_EQ(true, fabs(want - got) < limit,
                "i=%d axis=%d want*1000=%d got*1000=%d", i, axis,
                (int)(want * 1000), (int)(got * 1000));
    }
  }
}

TEST(ycbcr2rgb3, testOppositeColorsCancelOut) {
  Allocate(64, 64, 4, 4);
  for (int i = 0; i < 32 * 32; ++i)
    Cb[i] = i & 1 ? 16 : 240;
  Scale(4, 4, 64, 64, 64, 64);
  for (int i = 5; i < 7; ++i) {
    EXPECT_LE(ABS(RGB[i] - RGB[16 + i]), 2);
    EXPECT_LE(ABS(RGB[i] - RGB[32 + i]), 2);
  }
}

// returns average brightness of thin white lines on black after scaling
int GetLineContrast(int axis) {
  int sum = 0;
  for (int line = 540; line < 556; ++line) {
    int peak = 0;
    Allocate(1088, 1920, 100, 392);
    for (int r = 0; r < 1088; ++r)
      for (int c = 0; c < 1920; ++c)
        Y[r * 1920 + c] = (unsigned)((axis ? c : r) - line) < 4 ? 235 : 16;
    Scale(100, 392, 1080, 1920, 1088, 1920);
    for (int i = 0; i < 100 * 392; ++i)
      peak = MAX(peak, RGB[i]);
    sum += peak;
  }
  return sum / 16;
}

// terminals have tall pixels, so vertical blur is twice as noticeable
TEST(ycbcr2rgb3, testTallPixelsAreSharperVertically) {
  cell = 1;
  int square = GetLineContrast(0);
  int across = GetLineContrast(1);
  cell = 2;
  EXPECT_GT(GetLineContrast(0), square + 20);
  EXPECT_EQ(across, GetLineContrast(1));
}
