/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2020 Justine Alexandra Roberts Tunney                              │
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
#include "dsp/core/core.h"
#include "dsp/core/half.h"
#include "dsp/core/illumination.h"
#include "dsp/scale/scale.h"
#include "libc/calls/struct/timespec.h"
#include "libc/cosmo.h"
#include "libc/cosmotime.h"
#include "libc/log/check.h"
#include "libc/macros.h"
#include "libc/math.h"
#include "libc/mem/mem.h"
#include "libc/str/str.h"
#include "libc/thread/thread.h"
#include "libc/x/x.h"
#include "tool/viz/lib/graphic.h"
#include "tool/viz/lib/knobs.h"
#include "tool/viz/lib/ycbcr.h"

const double kBt601Primaries[] = {.299, .587, .114};
const double kBt709Primaries[] = {871024 / 4096299., 8788810 / 12288897.,
                                  887015 / 12288897.};

const double kSrgbToXyz[3][3] = {
    {506752 / 1228815., 87881 / 245763., 12673 / 70218.},
    {87098 / 409605., 175762 / 245763., 12673 / 175545.},
    {7918 / 409605., 87881 / 737289., 1001167 / 1053270.},
};

long magikarp_latency_;
long gyarados_latency_;
long ycbcr2rgb_latency_;

struct YCbCr {
  bool yonly;
  bool threads;
  float luma[256];                 // decodes Y′ to [0,255]
  float rv, gu, gv, bu;            // decodes Cb and Cr
  float lighting[3][3];            // chromatic adaptation
  unsigned char transfer[2][256];  // tv to pc gamma, or identity if pf10_
};

struct Plane {
  bool isluma;
  long dyn, dxn;
  unsigned char *dst;  // [dyn][dxn]
  double syn, sxn;     // visible size, which may be fractional for chroma
  double cell;         // height/width of output pixels
  long sxs;            // bytes per row in src
  const unsigned char *src;
};

static long MicrosSince(struct timespec start) {
  return timespec_tomicros(timespec_sub(timespec_mono(), start));
}

static inline unsigned char ToByte(float x) {
  return MIN(255, MAX(0, x)) + .5f;
}

/**
 * Configures Y′CbCr decoding.
 *
 * @param yonly is true for black and white
 * @param swing should be 219 for TV, or 255 for JPEG
 * @param gamma is for the PC display
 * @param primaries has luma weights of red, green, and blue
 * @param illuminant is color of the lighting
 */
void YCbCrInit(struct YCbCr **ycbcr, bool yonly, int swing, double gamma,
               const double primaries[3], const double illuminant[3]) {
  int i, j;
  struct YCbCr *me;
  double lumamin, chromascale, lighting[3][3];
  CHECK(swing == 219 || swing == 255);
  if (!(me = *ycbcr))
    me = *ycbcr = xcalloc(1, sizeof(struct YCbCr));
  me->yonly = yonly;
  me->threads = cosmo_cpu_count() >= 3;
  lumamin = swing == 219 ? 16 : 0;
  chromascale = 255. / (swing == 219 ? 224 : 255);
  me->rv = 2 * (1 - primaries[0]) * chromascale;
  me->bu = 2 * (1 - primaries[2]) * chromascale;
  me->gv = -me->rv * primaries[0] / primaries[1];
  me->gu = -me->bu * primaries[2] / primaries[1];
  for (i = 0; i < 256; ++i) {
    me->luma[i] = (i - lumamin) * 255 / swing;
    me->transfer[0][i] = ToByte(tv2pcgamma(i / 255., gamma) * 255);
    me->transfer[1][i] = i;
  }
  GetChromaticAdaptationMatrix(lighting, kIlluminantD65, illuminant);
  for (i = 0; i < 3; ++i)
    for (j = 0; j < 3; ++j)
      me->lighting[i][j] = lighting[i][j];
}

void YCbCrFree(struct YCbCr **ycbcr) {
  free(*ycbcr);
  *ycbcr = NULL;
}

/**
 * Scales one plane to its final size.
 *
 * Big reductions are first cut in half by Magikarp, until what's left is
 * within 4x of the goal, and then Gyarados does the rest. Outer edges of
 * the input and output are always aligned, regardless of the resolution,
 * so that the luma and chroma planes line up.
 */
static void *ScalePlane(void *arg) {
  double syn, sxn;
  unsigned char *tmp;
  struct timespec start;
  long y, yn, xn, ys, xs;
  const struct Plane *p = arg;
  struct SamplingSolution *cy, *cx;
  start = timespec_mono();
  syn = p->syn;
  sxn = p->sxn;
  ys = yn = ceil(syn);
  xs = xn = ceil(sxn);
  // the decoder needs its copy to stay intact for predicting other frames
  tmp = xmalloc(ys * xs);
  for (y = 0; y < yn; ++y)
    memcpy(tmp + y * xs, p->src + y * p->sxs, xn);
  while (xn > p->dxn * 4) {
    (p->isluma ? Magikarp2xX : Magkern2xX)(ys, xs, tmp, yn, xn);
    xn = HALF(xn);
    sxn /= 2;
  }
  while (yn > p->dyn * 4) {
    (p->isluma ? Magikarp2xY : Magkern2xY)(ys, xs, tmp, yn, xn);
    yn = HALF(yn);
    syn /= 2;
  }
  if (p->isluma) {
    if (pf8_)
      sharpen(1, ys, xs, (void *)tmp, yn, xn);
    if (pf9_)
      unsharp(1, ys, xs, (void *)tmp, yn, xn);
    magikarp_latency_ = MicrosSince(start);
    start = timespec_mono();
  }
  // when output pixels are tall, blurring looks worse vertically, so we
  // narrow the kernel to have the same physical size along both axes
  cy = ComputeSamplingSolution(p->dyn, yn, syn / p->dyn, 0, MAX(1, p->cell));
  cx = ComputeSamplingSolution(p->dxn, xn, sxn / p->dxn, 0, 1);
  if (p->isluma) {
    GyaradosUint8(p->dyn, p->dxn, p->dst, ys, xs, tmp, p->dyn, p->dxn, yn, xn,
                  0, 255, cy, cx, true);
    gyarados_latency_ = MicrosSince(start);
  } else {
    GyaradosRaw(p->dyn, p->dxn, p->dst, ys, xs, tmp, p->dyn, p->dxn, yn, xn, cy,
                cx, false);
  }
  FreeSamplingSolution(cx);
  FreeSamplingSolution(cy);
  free(tmp);
  return NULL;
}

static void ScalePlanes(struct Plane planes[3], int n, bool threads) {
  int i;
  pthread_t th[3];
  bool spawned[3] = {0};
  for (i = 1; i < n; ++i)
    spawned[i] = threads && !pthread_create(&th[i], 0, ScalePlane, &planes[i]);
  for (i = 0; i < n; ++i)
    if (!spawned[i])
      ScalePlane(&planes[i]);
  for (i = 1; i < n; ++i)
    if (spawned[i])
      pthread_join(th[i], 0);
}

// Turns Y′ in first plane into gray.
static void ConvertGray(const struct YCbCr *me, long n,
                        unsigned char RGB[3][n]) {
  long i;
  unsigned char T[256];
  for (i = 0; i < 256; ++i)
    T[i] = me->transfer[pf10_][ToByte(me->luma[i])];
  for (i = 0; i < n; ++i)
    RGB[0][i] = T[RGB[0][i]];
  memcpy(RGB[1], RGB[0], n);
  memcpy(RGB[2], RGB[0], n);
}

// Turns Y′, Cb, and Cr planes into R, G, and B.
static void ConvertColor(const struct YCbCr *me, long n,
                         unsigned char RGB[3][n]) {
  long i;
  float y, u, v, r, g, b;
  const float(*L)[3] = me->lighting;
  const unsigned char *T = me->transfer[pf10_];
  for (i = 0; i < n; ++i) {
    y = me->luma[RGB[0][i]];
    u = RGB[1][i] - 128;
    v = RGB[2][i] - 128;
    r = T[ToByte(y + me->rv * v)];
    g = T[ToByte(y + me->gu * u + me->gv * v)];
    b = T[ToByte(y + me->bu * u)];
    RGB[0][i] = ToByte(r * L[0][0] + g * L[0][1] + b * L[0][2]);
    RGB[1][i] = ToByte(r * L[1][0] + g * L[1][1] + b * L[1][2]);
    RGB[2][i] = ToByte(r * L[2][0] + g * L[2][1] + b * L[2][2]);
  }
}

/**
 * Converts Y′CbCr frame for PC display.
 *
 *    "[The] experiments of Professor J. D. Forbes, which I
 *     witnessed… [established] that blue and yellow do not
 *     make green but a pinkish tint, when neither prevails
 *     in the combination [and the] result of mixing yellow
 *     and blue was, I believe, not previously known.
 *                                 — James Clerk Maxwell
 *
 * This function converts TV to PC graphics. We do that by
 *
 *   1. scaling each plane to the requested size
 *   2. expanding dynamic range and converting color format
 *   3. transferring gamma from TV to PC convention
 *   4. adapting colors to the lighting
 *
 * The picture is stretched to fill the output. The caller is responsible
 * for choosing an output size that has the right shape, which depends on
 * the pixel aspect ratios of both the video and the display.
 *
 * @param dyn/dxn is display height/width after scaling/conversion
 * @param RGB points to memory for planar RGB output
 * @param cell is height/width of output pixels, e.g. 2 for terminals, or
 *     1 if they're square, which only controls sharpness, not geometry
 * @param syn/sxn is visible size of luma, since codecs add padding
 * @param yys/yxs dimensions luma sample array
 * @param Y′ ∈ [16,235] is the luminance plane a gamma-corrected RGB
 *     weighted sum; a.k.a. black/white legacy component part of the
 *     TV signal; which may be used independently of the chrominance
 *     planes; and decodes to the range [0,1]
 * @param cys/cxs dimensions chroma sample arrays, which must cover the
 *     same area as the luma sample array
 * @param Cb/Cr ∈ [16,240] is blue/red chrominance difference planes
 *     which (if sampled at a different rate) will get stretched out
 *     over the luma plane appropriately
 * @return RGB
 */
void *YCbCr2RgbScale(struct YCbCr *me, long dyn, long dxn,
                     unsigned char RGB[restrict 3][dyn][dxn], double cell,
                     long syn, long sxn, long yys, long yxs,
                     const unsigned char Y[restrict yys][yxs], long cys,
                     long cxs, const unsigned char Cb[restrict cys][cxs],
                     const unsigned char Cr[restrict cys][cxs]) {
  double cyn, cxn;
  struct timespec start;
  CHECK_GT(dyn, 0);
  CHECK_GT(dxn, 0);
  CHECK_GT(syn, 0);
  CHECK_GT(sxn, 0);
  CHECK_LE(syn, yys);
  CHECK_LE(sxn, yxs);
  cyn = (double)syn * cys / yys;
  cxn = (double)sxn * cxs / yxs;
  struct Plane planes[3] = {
      {true, dyn, dxn, RGB[0][0], syn, sxn, cell, yxs, Y[0]},
      {false, dyn, dxn, RGB[1][0], cyn, cxn, cell, cxs, Cb[0]},
      {false, dyn, dxn, RGB[2][0], cyn, cxn, cell, cxs, Cr[0]},
  };
  ScalePlanes(planes, me->yonly ? 1 : 3, me->threads);
  start = timespec_mono();
  if (me->yonly) {
    ConvertGray(me, dyn * dxn, (void *)RGB);
  } else {
    ConvertColor(me, dyn * dxn, (void *)RGB);
  }
  ycbcr2rgb_latency_ = MicrosSince(start);
  return RGB;
}
