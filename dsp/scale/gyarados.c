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
#include "libc/cosmo.h"
#include "libc/log/check.h"
#include "libc/macros.h"
#include "libc/math.h"
#include "libc/mem/mem.h"
#include "libc/str/str.h"
#include "libc/x/x.h"

/**
 * @fileoverview Gyarados resizes graphics.
 *
 * This implements Magic Kernel Sharp 2013, which is defined as applying
 * two kernels in the following order, both when shrinking and enlarging:
 *
 * 1. The Magic Kernel resizes the image. It's a quadratic b-spline that
 *    is stretched to the output pixel spacing when shrinking, or to the
 *    input pixel spacing when enlarging.
 *
 * 2. The `{-1, 6, -1} / 4` kernel sharpens the resized image. Its taps
 *    are always spaced one output pixel apart.
 *
 * Sharpening is linear, so we fold it into the resizing weights. Output
 * pixel 𝑖 is then computed in one step using
 *
 *     𝑆ᵢ = (6𝑀ᵢ - 𝑀ᵢ₋₁ - 𝑀ᵢ₊₁) / 4
 *
 * where 𝑀ᵢ are the normalized Magic Kernel weights for output pixel 𝑖.
 * That's exact for all scaling factors, including at the borders, where
 * coordinates are clamped to the edge.
 *
 * @note H/T John Costella, Facebook, Photoshop, Carl Friedrich Gauss
 * @note Eric Brasseur has an interesting blog post on tip of iceberg
 * @see https://johncostella.com/magic/
 * @see Magikarp
 */

#define LANES  4
#define LINEAR 32767

typedef float v4sf __attribute__((__vector_size__(16), __aligned__(4)));

struct SamplingKernel {
  int taps;        // number of weights per output, which is multiple of LANES
  int *first;      // [dn] index of first input for each output
  float *weights;  // [dn][taps] weights for inputs first[i], first[i]+1, ...
};

struct SamplingSolution {
  int dn, sn;
  struct SamplingKernel smooth;  // magic kernel
  struct SamplingKernel sharp;   // magic kernel sharp
};

struct SampleTables {
  cosmo_once_t once;
  float decode[256];
  unsigned char encode[LINEAR + 1];
};

static struct SampleTables g_light;  // srgb to linear light and back
static struct SampleTables g_raw;    // changes precision only

static void InitLight(void) {
  int i;
  for (i = 0; i < ARRAYLEN(g_light.decode); ++i)
    g_light.decode[i] = rgb2linpc(i / 255., 2.4) * LINEAR;
  for (i = 0; i < ARRAYLEN(g_light.encode); ++i)
    g_light.encode[i] =
        MIN(255, MAX(0, round(rgb2stdpc(i / (double)LINEAR, 2.4) * 255.)));
}

static void InitRaw(void) {
  int i;
  for (i = 0; i < ARRAYLEN(g_raw.decode); ++i)
    g_raw.decode[i] = i * (LINEAR / 255.);
  for (i = 0; i < ARRAYLEN(g_raw.encode); ++i)
    g_raw.encode[i] = round(i * (255. / LINEAR));
}

// John Costella's Magic Kernel
static double MagicKernel(double x) {
  x = fabs(x);
  if (x <= .5)
    return .75 - x * x;
  if (x < 1.5)
    return .5 * (x - 1.5) * (x - 1.5);
  return 0;
}

// Adds normalized magic kernel centered at input coordinate x to weights.
// Weights for inputs that don't exist are moved to the nearest edge pixel
static void AddMagicKernel(float *weights, long first, long window, long sn,
                           double x, double width, double gain) {
  double sum;
  long i, j, min, max;
  min = floor(x - 1.5 * width) + 1;
  max = ceil(x + 1.5 * width) - 1;
  for (sum = 0, j = min; j <= max; ++j)
    sum += MagicKernel((j - x) / width);
  for (j = min; j <= max; ++j) {
    i = MIN(sn - 1, MAX(0, j)) - first;
    // rounding errors may put a weight that's basically zero outside window
    i = MIN(window - 1, MAX(0, i));
    weights[i] += gain / sum * MagicKernel((j - x) / width);
  }
}

static void ComputeSamplingKernel(struct SamplingKernel *k, long dn, long sn,
                                  double dar, double off, double width,
                                  bool sharpen) {
  float *w;
  double x, reach;
  long i, first, window;
  reach = 1.5 * width + (sharpen ? dar : 0);
  window = MIN(sn, (long)ceil(2 * reach));  // kernel is zero at both ends
  k->taps = ROUNDUP(window, LANES);
  k->first = xcalloc(dn, sizeof(*k->first));
  k->weights = xcalloc(dn * k->taps, sizeof(*k->weights));
  for (i = 0; i < dn; ++i) {
    x = off + i * dar;
    first = floor(x - reach) + 1;
    first = MAX(0, MIN(sn - window, first));
    k->first[i] = first;
    w = k->weights + i * k->taps;
    if (sharpen) {
      AddMagicKernel(w, first, window, sn, x, width, 1.5);
      AddMagicKernel(w, first, window, sn, off + MAX(0, i - 1) * dar, width,
                     -.25);
      AddMagicKernel(w, first, window, sn, off + MIN(dn - 1, i + 1) * dar,
                     width, -.25);
    } else {
      AddMagicKernel(w, first, window, sn, x, width, 1);
    }
  }
}

void FreeSamplingSolution(struct SamplingSolution *ss) {
  if (ss) {
    free(ss->smooth.first);
    free(ss->smooth.weights);
    free(ss->sharp.first);
    free(ss->sharp.weights);
    free(ss);
  }
}

/**
 * Computes weights for resizing one axis of an image.
 *
 * @param dn is number of output pixels
 * @param sn is number of input pixels
 * @param dar is number of input pixels per output pixel, or 0 for `sn/dn`
 * @param off is input coordinate of first output pixel, or 0 to have the
 *     outer edges of the input and output be aligned
 * @param par divides width of the kernel when shrinking, where 1 is normal
 * @return object that should be passed to FreeSamplingSolution()
 */
struct SamplingSolution *ComputeSamplingSolution(long dn, long sn, double dar,
                                                 double off, double par) {
  double width;
  struct SamplingSolution *ss;
  CHECK_GT(dn, 0);
  CHECK_GT(sn, 0);
  if (!dar)
    dar = sn, dar /= dn;
  if (!off)
    off = (dar - 1) / 2;
  // the magic kernel only covers its input evenly if it's at least as
  // wide as the input pixel spacing, which is what enlarging must use
  width = MAX(1, dar / par);
  ss = xcalloc(1, sizeof(*ss));
  ss->dn = dn;
  ss->sn = sn;
  ComputeSamplingKernel(&ss->smooth, dn, sn, dar, off, width, false);
  ComputeSamplingKernel(&ss->sharp, dn, sn, dar, off, width, true);
  return ss;
}

// Computes one row of output by blending rows of input.
static void BlendRows(long n, float dst[n], long stride, const float *src,
                      long taps, const float weights[taps]) {
  long t, x;
  const float *a, *b, *c, *d;
  memset(dst, 0, n * sizeof(*dst));
  for (t = 0; t < taps; t += LANES) {
    a = src + (t + 0) * stride;
    b = src + (t + 1) * stride;
    c = src + (t + 2) * stride;
    d = src + (t + 3) * stride;
    v4sf w0 = {weights[t + 0], weights[t + 0], weights[t + 0], weights[t + 0]};
    v4sf w1 = {weights[t + 1], weights[t + 1], weights[t + 1], weights[t + 1]};
    v4sf w2 = {weights[t + 2], weights[t + 2], weights[t + 2], weights[t + 2]};
    v4sf w3 = {weights[t + 3], weights[t + 3], weights[t + 3], weights[t + 3]};
    for (x = 0; x < n; x += LANES) {
      *(v4sf *)(dst + x) +=
          *(const v4sf *)(a + x) * w0 + *(const v4sf *)(b + x) * w1 +
          *(const v4sf *)(c + x) * w2 + *(const v4sf *)(d + x) * w3;
    }
  }
}

// Computes one pixel of output by blending adjacent pixels of input.
static inline float BlendPixels(const float *src, long taps,
                                const float weights[taps]) {
  long t;
  v4sf sum = {0};
  for (t = 0; t < taps; t += LANES)
    sum += *(const v4sf *)(src + t) * *(const v4sf *)(weights + t);
  return (sum[0] + sum[1]) + (sum[2] + sum[3]);
}

static void Resample(long dyw, long dxw, unsigned char dst[dyw][dxw], long syw,
                     long sxw, const unsigned char src[syw][sxw], long dyn,
                     long dxn, long syn, long sxn,
                     const struct SamplingSolution *cy,
                     const struct SamplingSolution *cx, bool sharpen,
                     const float decode[256],
                     const unsigned char encode[LINEAR + 1]) {
  float *in, *row, f;
  long y, x, stride;
  const struct SamplingKernel *ky, *kx;
  if (dyn <= 0 || dxn <= 0)
    return;
  if (syn <= 0 || sxn <= 0) {
    for (y = 0; y < dyn; ++y)
      memset(dst[y], 0, dxn);
    return;
  }
  CHECK_LE(syn, syw);
  CHECK_LE(sxn, sxw);
  CHECK_LE(dyn, dyw);
  CHECK_LE(dxn, dxw);
  CHECK_LE(dyn, cy->dn);
  CHECK_LE(dxn, cx->dn);
  CHECK_LE(cy->sn, syn);
  CHECK_LE(cx->sn, sxn);
  ky = sharpen ? &cy->sharp : &cy->smooth;
  kx = sharpen ? &cx->sharp : &cx->smooth;
  // taps are rounded up, so there needs to be zeroes after the edges
  stride = ROUNDUP(sxn, LANES) + LANES;
  in = xmemalign(64, (syn + LANES) * stride * sizeof(*in));
  row = xmemalign(64, stride * sizeof(*row));
  for (y = 0; y < syn; ++y) {
    for (x = 0; x < sxn; ++x)
      in[y * stride + x] = decode[src[y][x]];
    for (; x < stride; ++x)
      in[y * stride + x] = 0;
  }
  memset(in + syn * stride, 0, LANES * stride * sizeof(*in));
  for (y = 0; y < dyn; ++y) {
    BlendRows(stride, row, stride, in + ky->first[y] * stride, ky->taps,
              ky->weights + y * ky->taps);
    for (x = 0; x < dxn; ++x) {
      f = BlendPixels(row + kx->first[x], kx->taps, kx->weights + x * kx->taps);
      dst[y][x] = encode[(int)(MIN(LINEAR, MAX(0, f)) + .5f)];
    }
  }
  free(row);
  free(in);
}

/**
 * Scales one channel of image.
 *
 * Resampling is performed in linear light. It's fine for `src` and `dst`
 * to overlap.
 *
 * @param cy is vertical solution, computed for `dyn` and `syn`
 * @param cx is horizontal solution, computed for `dxn` and `sxn`
 * @note gyarados is magikarp in its infinite form
 * @see Magikarp2xY(), Magikarp2xX()
 */
void *GyaradosUint8(long dyw, long dxw, unsigned char dst[dyw][dxw], long syw,
                    long sxw, const unsigned char src[syw][sxw], long dyn,
                    long dxn, long syn, long sxn, long lo, long hi,
                    struct SamplingSolution *cy, struct SamplingSolution *cx,
                    bool sharpen) {
  cosmo_once(&g_light.once, InitLight);
  Resample(dyw, dxw, dst, syw, sxw, src, dyn, dxn, syn, sxn, cy, cx, sharpen,
           g_light.decode, g_light.encode);
  return dst;
}

/**
 * Scales one channel of image, without decoding gamma.
 *
 * This is the same as GyaradosUint8() except samples are blended as-is.
 * It should be used for things that aren't light, e.g. Cb and Cr.
 */
void *GyaradosRaw(long dyw, long dxw, unsigned char dst[dyw][dxw], long syw,
                  long sxw, const unsigned char src[syw][sxw], long dyn,
                  long dxn, long syn, long sxn, struct SamplingSolution *cy,
                  struct SamplingSolution *cx, bool sharpen) {
  cosmo_once(&g_raw.once, InitRaw);
  Resample(dyw, dxw, dst, syw, sxw, src, dyn, dxn, syn, sxn, cy, cx, sharpen,
           g_raw.decode, g_raw.encode);
  return dst;
}

/**
 * Scales planar image.
 *
 * @param ry is input rows per output row, or 0 for `syn/dyn`
 * @param rx is input columns per output column, or 0 for `sxn/dxn`
 * @param oy is input row of first output row, or 0 to align edges
 * @param ox is input column of first output column, or 0 to align edges
 */
void *EzGyarados(long dcw, long dyw, long dxw, unsigned char dst[dcw][dyw][dxw],
                 long scw, long syw, long sxw,
                 const unsigned char src[scw][syw][sxw], long c0, long cn,
                 long dyn, long dxn, long syn, long sxn, double ry, double rx,
                 double oy, double ox) {
  long c;
  struct SamplingSolution *cy, *cx;
  cy = ComputeSamplingSolution(dyn, syn, ry, oy, 1);
  cx = ComputeSamplingSolution(dxn, sxn, rx, ox, 1);
  for (c = c0; c < cn; ++c) {
    GyaradosUint8(dyw, dxw, dst[c], syw, sxw, src[c], dyn, dxn, syn, sxn, 0,
                  255, cy, cx, true);
  }
  FreeSamplingSolution(cx);
  FreeSamplingSolution(cy);
  return dst;
}
