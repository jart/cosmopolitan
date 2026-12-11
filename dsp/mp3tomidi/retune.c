/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Charles Devan                                                 │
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
#include "retune.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "fft.h"
#include "resample.h"

/*
 * Native port of Dettato's grouper/retune.py (A440 tuning estimation +
 * retuning) revision 51ade0f09f2272f4674166026582185d26baaeaf.
 */

enum { RT_SR = 16000, RT_NFFT = 8192, RT_HOP = 1024, RT_HARM = 6 };

static const double RT_TAU = 6.2831853071795864769;
static const double RT_FMIN = 65.0;
static const double RT_FMAX = 1000.0;
static const double RT_STEP_C = 5.0;
static const double RT_REL = 0.5;
static const double RT_MIN_CENTS = 10.0;
static const double RT_MIN_STRENGTH = 0.12;

/**
 * Estimate tuning offset on 16 kHz mono audio y[0..n-1].
 */
void retune_estimate(const float *y, size_t n, struct retune_info *out) {
  out->delta_cents = 0.0;
  out->strength = 0.0;
  out->shift_cents = 0.0;
  out->ratio = 1.0;
  if (!y || n < RT_NFFT)
    return;

  int nfr = 1 + (int)((n - RT_NFFT) / RT_HOP);
  double c_lo = 1200.0 * log2(RT_FMIN / 440.0);
  double c_hi = 1200.0 * log2(RT_FMAX / 440.0);
  int n_cents = (int)ceil((c_hi - c_lo) / RT_STEP_C);
  if (n_cents < 3)
    return;

  float *win = (float *)malloc(RT_NFFT * sizeof(float));
  double *cents = (double *)malloc((size_t)n_cents * sizeof(double));
  double *f0 = (double *)malloc((size_t)n_cents * sizeof(double));
  double *sums = (double *)calloc((size_t)nfr * 3, sizeof(double));
  struct rfft *fft = rfft_create(RT_NFFT);
  if (!win || !cents || !f0 || !sums || !fft)
    goto cleanup;

  /* np.hanning(n_fft) is symmetric: denom = n_fft - 1 */
  for (int i = 0; i < RT_NFFT; ++i)
    win[i] =
        (float)(0.5 - 0.5 * cos(RT_TAU * (double)i / (double)(RT_NFFT - 1)));
  for (int i = 0; i < n_cents; ++i) {
    cents[i] = c_lo + (double)i * RT_STEP_C;
    f0[i] = 440.0 * exp2(cents[i] / 1200.0);
  }

  int nb = RT_NFFT / 2 + 1;
  double harm_w[RT_HARM];
  for (int h = 0; h < RT_HARM; ++h)
    harm_w[h] = pow(0.85, (double)h);

  double zr = 0.0, zi = 0.0, wsum = 0.0;
#pragma omp parallel for schedule(static)
  for (int f = 0; f < nfr; ++f) {
    float buf[RT_NFFT], work[RT_NFFT * 2], mag[RT_NFFT / 2 + 1], sal[n_cents];
    double *acc = sums + (size_t)f * 3;
    fft_window(y, n, (long)f * RT_HOP, win, RT_NFFT, buf);
    rfft_power(fft, buf, work, mag, nb);
    for (int i = 0; i < nb; ++i)
      mag[i] = sqrtf(sqrtf(mag[i]));
    float mx = 0.0f;
    for (int i = 0; i < n_cents; ++i) {
      float s = 0.0f;
      for (int h = 1; h <= RT_HARM; ++h) {
        double fb = (double)h * f0[i] * (double)RT_NFFT / (double)RT_SR;
        if (fb < (double)(nb - 2)) {
          int i0 = (int)floor(fb);
          float frac = (float)(fb - (double)i0);
          s += (float)harm_w[h - 1] *
               ((1.0f - frac) * mag[i0] + frac * mag[i0 + 1]);
        }
      }
      sal[i] = s;
      if (s > mx)
        mx = s;
    }
    if (mx <= 0.0f)
      continue;
    float thresh = (float)RT_REL * mx;
    for (int j = 0; j < n_cents - 2; ++j) {
      float a = sal[j], b = sal[j + 1], c = sal[j + 2];
      if (b > a && b >= c && b > thresh) {
        double d = 0.5 * ((double)a - (double)c) /
                   ((double)a - 2.0 * (double)b + (double)c - 1e-12);
        if (d < -1.0)
          d = -1.0;
        if (d > 1.0)
          d = 1.0;
        double cv = cents[j + 1] + d * RT_STEP_C + 50.0;
        cv = cv - 100.0 * floor(cv / 100.0) - 50.0;
        double ang = RT_TAU * cv / 100.0;
        acc[0] += (double)b * cos(ang);
        acc[1] += (double)b * sin(ang);
        acc[2] += (double)b;
      }
    }
  }

  /* sum in frame order so result does not depend on number of threads */
  for (int f = 0; f < nfr; ++f) {
    zr += sums[f * 3 + 0];
    zi += sums[f * 3 + 1];
    wsum += sums[f * 3 + 2];
  }

  if (wsum > 0.0) {
    zr /= wsum;
    zi /= wsum;
    double delta = atan2(zi, zr) * 100.0 / RT_TAU;
    double strength = hypot(zr, zi);
    out->delta_cents = delta;
    out->strength = strength;
    if (fabs(delta) >= RT_MIN_CENTS && strength >= RT_MIN_STRENGTH) {
      out->shift_cents = -delta;
      out->ratio = exp2(out->shift_cents / 1200.0);
    }
  }

cleanup:
  free(win);
  free(cents);
  free(f0);
  free(sums);
  rfft_destroy(fft);
}

/**
 * Apply retuning if info->ratio != 1.0 (allocates *out_y; caller must
 * free). If unshifted, still allocates a copy of y so caller owns
 * *out_y uniformly. Returns 1 on success, 0 on OOM.
 */
int retune_apply(const float *y, size_t n, const struct retune_info *info,
                 float **out_y, size_t *out_n) {
  if (!info || info->ratio == 1.0) {
    float *copy = (float *)malloc(n * sizeof(float));
    if (!copy && n > 0)
      return 0;
    if (n > 0)
      memcpy(copy, y, n * sizeof(float));
    *out_y = copy;
    *out_n = n;
    return 1;
  }
  return resample_mono(y, n, (double)RT_SR, (double)RT_SR / info->ratio, out_y,
                       out_n);
}
