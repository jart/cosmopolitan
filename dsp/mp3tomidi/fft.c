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
#include "fft.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/**
 * @fileoverview Single precision power of two real FFT.
 *
 * An n point real transform is computed as an n/2 point complex one using
 * the radix-4 Stockham algorithm. It needs no bit reversal pass, and the
 * split real / imaginary arrays let compilers vectorize every butterfly.
 */

struct rfft {
  int m;       /* complex transform size */
  float *tw;   /* radix-4 twiddles for each stage */
  float *wr;   /* [m] cos(pi k / m) */
  float *wi;   /* [m] -sin(pi k / m) */
  float mem[]; /* backing storage */
};

/**
 * Creates plan for n point real FFT, where n is a two power >= 8.
 *
 * Plans are immutable and may be shared between threads.
 *
 * @return plan that should be passed to rfft_destroy(), or NULL on oom
 */
struct rfft *rfft_create(int n) {
  int m = n / 2;
  struct rfft *p =
      (struct rfft *)malloc(sizeof(*p) + (size_t)m * 4 * sizeof(float));
  if (!p)
    return NULL;
  p->m = m;
  p->wr = p->mem;
  p->wi = p->wr + m;
  p->tw = p->wi + m;
  for (int k = 0; k < m; ++k) {
    p->wr[k] = (float)cos(M_PI * k / m);
    p->wi[k] = (float)-sin(M_PI * k / m);
  }
  float *tw = p->tw;
  for (int len = m; len >= 4; len /= 4) {
    int q = len / 4;
    for (int j = 1; j <= 3; ++j)
      for (int k = 0; k < q; ++k) {
        double a = -2.0 * M_PI * j * k / len;
        tw[(2 * j - 2) * q + k] = (float)cos(a);
        tw[(2 * j - 1) * q + k] = (float)sin(a);
      }
    tw += 6 * q;
  }
  return p;
}

void rfft_destroy(struct rfft *p) {
  free(p);
}

/* First pass has stride one, so vectorize across twiddles. */
static inline __attribute__((__always_inline__)) void radix4_first(
    int q, const float *restrict xr, const float *restrict xi,
    float *restrict yr, float *restrict yi, const float *restrict tw) {
  for (int k = 0; k < q; ++k) {
    float ar = xr[k], ai = xi[k];
    float br = xr[k + q], bi = xi[k + q];
    float cr = xr[k + q * 2], ci = xi[k + q * 2];
    float dr = xr[k + q * 3], di = xi[k + q * 3];
    float sr = ar + cr, si = ai + ci;
    float tr = ar - cr, ti = ai - ci;
    float ur = br + dr, ui = bi + di;
    float vr = di - bi, vi = br - dr; /* i * (b - d) */
    float er = tr - vr, ei = ti - vi;
    float fr = sr - ur, fi = si - ui;
    float gr = tr + vr, gi = ti + vi;
    float w1r = tw[k], w1i = tw[k + q];
    float w2r = tw[k + q * 2], w2i = tw[k + q * 3];
    float w3r = tw[k + q * 4], w3i = tw[k + q * 5];
    yr[k * 4 + 0] = sr + ur;
    yr[k * 4 + 1] = er * w1r - ei * w1i;
    yr[k * 4 + 2] = fr * w2r - fi * w2i;
    yr[k * 4 + 3] = gr * w3r - gi * w3i;
    yi[k * 4 + 0] = si + ui;
    yi[k * 4 + 1] = er * w1i + ei * w1r;
    yi[k * 4 + 2] = fr * w2i + fi * w2r;
    yi[k * 4 + 3] = gr * w3i + gi * w3r;
  }
}

/* Remaining passes have stride s >= 4, so vectorize across the stride. */
static inline __attribute__((__always_inline__)) void radix4(
    int q, int s, const float *restrict xr, const float *restrict xi,
    float *restrict yr, float *restrict yi, const float *restrict tw) {
  for (int k = 0; k < q; ++k) {
    float w1r = tw[k], w1i = tw[k + q];
    float w2r = tw[k + q * 2], w2i = tw[k + q * 3];
    float w3r = tw[k + q * 4], w3i = tw[k + q * 5];
    const float *pr = xr + s * k, *pi = xi + s * k;
    float *zr = yr + s * k * 4, *zi = yi + s * k * 4;
    int h = s * q;
#pragma omp simd
    for (int i = 0; i < s; ++i) {
      float ar = pr[i], ai = pi[i];
      float br = pr[i + h], bi = pi[i + h];
      float cr = pr[i + h * 2], ci = pi[i + h * 2];
      float dr = pr[i + h * 3], di = pi[i + h * 3];
      float sr = ar + cr, si = ai + ci;
      float tr = ar - cr, ti = ai - ci;
      float ur = br + dr, ui = bi + di;
      float vr = di - bi, vi = br - dr; /* i * (b - d) */
      float er = tr - vr, ei = ti - vi;
      float fr = sr - ur, fi = si - ui;
      float gr = tr + vr, gi = ti + vi;
      zr[i] = sr + ur;
      zi[i] = si + ui;
      zr[i + s] = er * w1r - ei * w1i;
      zi[i + s] = er * w1i + ei * w1r;
      zr[i + s * 2] = fr * w2r - fi * w2i;
      zi[i + s * 2] = fr * w2i + fi * w2r;
      zr[i + s * 3] = gr * w3r - gi * w3i;
      zi[i + s * 3] = gr * w3i + gi * w3r;
    }
  }
}

static inline __attribute__((__always_inline__)) void radix2_last(
    int s, const float *restrict xr, const float *restrict xi,
    float *restrict yr, float *restrict yi) {
#pragma omp simd
  for (int i = 0; i < s; ++i) {
    float ar = xr[i], ai = xi[i];
    float br = xr[i + s], bi = xi[i + s];
    yr[i] = ar + br;
    yi[i] = ai + bi;
    yr[i + s] = ar - br;
    yi[i + s] = ai - bi;
  }
}

/**
 * Computes power spectrum |X[k]|^2 of real signal.
 *
 * @param x is n samples of input
 * @param work is scratch space for 2 * n floats
 * @param power receives first nb bins of spectrum
 * @param nb is number of bins wanted, which can't exceed n / 2 + 1
 */
__target_clones("fma") void rfft_power(const struct rfft *p,
                                       const float *restrict x,
                                       float *restrict work,
                                       float *restrict power, int nb) {
  int m = p->m;
  float *ar = work, *ai = work + m;
  float *br = work + m * 2, *bi = work + m * 3;
  for (int i = 0; i < m; ++i) {
    ar[i] = x[i * 2 + 0];
    ai[i] = x[i * 2 + 1];
  }

  int s = 1;
  const float *tw = p->tw;
  for (int len = m; len > 1;) {
    if (len >= 4) {
      int q = len / 4;
      if (s == 1)
        radix4_first(q, ar, ai, br, bi, tw);
      else
        radix4(q, s, ar, ai, br, bi, tw);
      tw += q * 6;
      len /= 4;
      s *= 4;
    } else {
      radix2_last(s, ar, ai, br, bi);
      len /= 2;
      s *= 2;
    }
    float *t;
    t = ar, ar = br, br = t;
    t = ai, ai = bi, bi = t;
  }

  /* untangle even and odd samples */
  if (nb > 0)
    power[0] = (ar[0] + ai[0]) * (ar[0] + ai[0]);
  if (nb > m)
    power[m] = (ar[0] - ai[0]) * (ar[0] - ai[0]);
  int end = nb < m ? nb : m;
  const float *restrict wr = p->wr, *restrict wi = p->wi;
#pragma omp simd
  for (int k = 1; k < end; ++k) {
    float er = 0.5f * (ar[k] + ar[m - k]);
    float ei = 0.5f * (ai[k] - ai[m - k]);
    float or = 0.5f * (ai[k] + ai[m - k]);
    float oi = 0.5f * (ar[m - k] - ar[k]);
    float re = er + (or *wr[k] - oi * wi[k]);
    float im = ei + (or *wi[k] + oi * wr[k]);
    power[k] = re * re + im * im;
  }
}

/**
 * Computes out[i] = x[start + i] * win[i] for i < n, where x is zero
 * outside of [0, n_x).
 */
void fft_window(const float *x, size_t n_x, long start, const float *win, int n,
                float *out) {
  long a = start < 0 ? -start : 0;
  long b = (long)n_x - start;
  if (a > n)
    a = n;
  if (b > n)
    b = n;
  if (b < a)
    b = a;
  memset(out, 0, (size_t)a * sizeof(float));
  for (long i = a; i < b; ++i)
    out[i] = x[start + i] * win[i];
  memset(out + b, 0, (size_t)(n - b) * sizeof(float));
}
