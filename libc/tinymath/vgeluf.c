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
#include "libc/intrin/likely.h"
#include "libc/math.h"
#include "libc/nexgen32e/x86feature.h"
#include "libc/runtime/fenv.h"
#include "libc/stdio/stdio.h"
#include "third_party/aarch64/arm_neon.internal.h"
#include "third_party/intel/immintrin.internal.h"
__static_yoink("arm_optimized_routines_notice");

static const float GELU_COEF_A = .044715f;
static const float SQRT_2_OVER_PI = .79788456080286535587989211986876f;

#if defined(__aarch64__)

/* Approximation for single-precision vector tanh (2.58 ULP)
   There is no support for signed zero whose sign is removed
   There is no support for floating point exception handling
   This code is based on the ARM Limited Optimized Routines. */
static inline float32x4_t vtanhf_neon(float32x4_t x) {
  const uint32x4_t ix = vreinterpretq_u32_f32(x);
  const float32x4_t ax = vabsq_f32(x);
  const uint32x4_t iax = vreinterpretq_u32_f32(ax);
  const uint32x4_t sign = veorq_u32(ix, iax);
  const uint32x4_t is_boring = vcgtq_u32(iax, vdupq_n_u32(0x41102cb3));
  const float32x4_t boring =
      vreinterpretq_f32_u32(vorrq_u32(sign, vdupq_n_u32(0x3f800000)));
  const uint32x4_t special = vcgtq_u32(iax, vdupq_n_u32(0x7f800000));
  const float32x4_t ex = vmulq_n_f32(x, 2);
  const float32x4_t e = {0x1.715476p+0f, 0x1.62e4p-1f, 0x1.7f7d1cp-20f};
  const float32x4_t j =
      vsubq_f32(vfmaq_laneq_f32(vdupq_n_f32(0x1.8p23f), ex, e, 0),
                vdupq_n_f32(0x1.8p23f));
  const int32x4_t i = vcvtq_s32_f32(j);
  const float32x4_t f = vfmsq_laneq_f32(ex, j, e, 1);
  const float32x4_t f1 = vfmsq_laneq_f32(f, j, e, 2);
  const float32x4_t f2 = vmulq_f32(f1, f1);
  const float32x4_t f4 = vmulq_f32(f2, f2);
  const float32x4_t p01 =
      vfmaq_f32(vdupq_n_f32(0x1.fffffep-2), vdupq_n_f32(0x1.5554aep-3), f1);
  const float32x4_t p23 =
      vfmaq_f32(vdupq_n_f32(0x1.555736p-5), vdupq_n_f32(0x1.12287cp-7), f1);
  const float32x4_t p03 = vfmaq_f32(p01, p23, f2);
  const float32x4_t p = vfmaq_f32(p03, vdupq_n_f32(0x1.6b55a2p-10), f4);
  const float32x4_t p2 = vfmaq_f32(f1, f2, p);
  const int32x4_t u = vaddq_s32(vshlq_n_s32(i, 23), vdupq_n_s32(0x3f800000));
  const float32x4_t t = vreinterpretq_f32_s32(u);
  const float32x4_t q = vfmaq_f32(vsubq_f32(t, vdupq_n_f32(1)), p2, t);
  const float32x4_t y = vdivq_f32(q, vaddq_f32(q, vdupq_n_f32(2)));
  const float32x4_t result = vbslq_f32(is_boring, boring, y);
  if (!vpaddd_u64(vreinterpretq_u64_u32(special)))
    return result;
  return (float32x4_t){special[0] ? tanhf(x[0]) : result[0],
                       special[1] ? tanhf(x[1]) : result[1],
                       special[2] ? tanhf(x[2]) : result[2],
                       special[3] ? tanhf(x[3]) : result[3]};
}

static inline float32x4_t vgeluf_neon(float32x4_t x) {
  const float32x4_t one = vdupq_n_f32(1);
  const float32x4_t half = vdupq_n_f32(.5);
  const float32x4_t coef_a = vdupq_n_f32(GELU_COEF_A);
  const float32x4_t sqrt_2_over_pi = vdupq_n_f32(SQRT_2_OVER_PI);
  const float32x4_t x_squared = vmulq_f32(x, x);
  const float32x4_t ax2 = vmulq_f32(coef_a, x_squared);
  const float32x4_t one_plus_ax2 = vaddq_f32(one, ax2);
  const float32x4_t inner =
      vmulq_f32(vmulq_f32(sqrt_2_over_pi, x), one_plus_ax2);
  const float32x4_t tanh_inner = vtanhf_neon(inner);
  const float32x4_t one_plus_tanh = vaddq_f32(one, tanh_inner);
  return vmulq_f32(vmulq_f32(half, x), one_plus_tanh);
}

#elif defined(__x86_64__)

/* Approximation for single-precision vector tanh(x) using a
   branchless algorithm that offers a maximum error of 4 ULP

       108638843x off by one errors
        18273656x 2 to 3 ulp errors
             124x 4 ulp erors (e.g. 0.203652 [3e508a10])
               1x sign flip

   There is no support for signed zero whose sign is removed
   There is no support for floating point exception handling
   This code is based on the ARM Limited Optimized Routines. */
__attribute__((__target__("avx512f,avx512dq"))) static inline __m512
vtanhf_avx512fdq(__m512 x) {
  const __m512 sign_mask = _mm512_castsi512_ps(_mm512_set1_epi32(0x80000000));
  const __m512 one = _mm512_set1_ps(1);
  const __m512 two = _mm512_set1_ps(2);
  const __m512 ax = _mm512_abs_ps(x);
  const __m512 sign = _mm512_and_ps(x, sign_mask);
  const __mmask16 is_boring =
      _mm512_cmp_ps_mask(ax, _mm512_set1_ps(0x1.205966p+3), _CMP_GT_OQ);
  const __m512 boring = _mm512_or_ps(sign, one);
  const __m512 ex = _mm512_mul_ps(x, two);
  const __m512 j = _mm512_fmadd_ps(ex, _mm512_set1_ps(0x1.715476p+0f),
                                   _mm512_set1_ps(0x1.8p23f));
  const __m512 jj = _mm512_sub_ps(j, _mm512_set1_ps(0x1.8p23f));
  const __m512i i = _mm512_cvttps_epi32(jj);
  const __m512 f = _mm512_fnmadd_ps(_mm512_set1_ps(0x1.62e4p-1f), jj, ex);
  const __m512 f1 = _mm512_fnmadd_ps(_mm512_set1_ps(0x1.7f7d1cp-20f), jj, f);
  const __m512 f2 = _mm512_mul_ps(f1, f1);
  const __m512 f4 = _mm512_mul_ps(f2, f2);
  const __m512 p01 = _mm512_fmadd_ps(f1, _mm512_set1_ps(0x1.5554aep-3),
                                     _mm512_set1_ps(0x1.fffffep-2));
  const __m512 p23 = _mm512_fmadd_ps(f1, _mm512_set1_ps(0x1.12287cp-7),
                                     _mm512_set1_ps(0x1.555736p-5));
  const __m512 p03 = _mm512_fmadd_ps(f2, p23, p01);
  const __m512 p = _mm512_fmadd_ps(f4, _mm512_set1_ps(0x1.6b55a2p-10), p03);
  const __m512 p2 = _mm512_fmadd_ps(f2, p, f1);
  const __m512i u =
      _mm512_add_epi32(_mm512_slli_epi32(i, 23), _mm512_set1_epi32(0x3f800000));
  const __m512 t = _mm512_castsi512_ps(u);
  const __m512 q = _mm512_fmadd_ps(p2, t, _mm512_sub_ps(t, one));
  const __m512 y = _mm512_div_ps(q, _mm512_add_ps(q, two));
  return _mm512_mask_blend_ps(is_boring, y, boring);
}

__attribute__((__target__("avx512f,avx512dq"))) static inline __m512
vgeluf_avx512fdq(__m512 x) {
  const __m512 one = _mm512_set1_ps(1);
  const __m512 half = _mm512_set1_ps(.5);
  const __m512 coef_a = _mm512_set1_ps(GELU_COEF_A);
  const __m512 sqrt_2_over_pi = _mm512_set1_ps(SQRT_2_OVER_PI);
  const __m512 x_squared = _mm512_mul_ps(x, x);
  const __m512 ax2 = _mm512_mul_ps(coef_a, x_squared);
  const __m512 one_plus_ax2 = _mm512_add_ps(one, ax2);
  const __m512 inner =
      _mm512_mul_ps(_mm512_mul_ps(sqrt_2_over_pi, x), one_plus_ax2);
  const __m512 tanh_inner = vtanhf_avx512fdq(inner);
  const __m512 one_plus_tanh = _mm512_add_ps(one, tanh_inner);
  return _mm512_mul_ps(_mm512_mul_ps(half, x), one_plus_tanh);
}

__attribute__((__target__("avx512f,avx512dq"))) static void
vgeluf_avx512fdq_array(float *d, const float *s, const size_t n) {
  size_t i = 0;
  for (; i + 15 < n; i += 16)
    _mm512_storeu_ps(d + i, vgeluf_avx512fdq(_mm512_loadu_ps(s + i)));
  if (i < n) {
    __mmask16 mask = _cvtu32_mask16((1U << (n - i)) - 1);
    __m512 s_vec = _mm512_maskz_loadu_ps(mask, s + i);
    __m512 d_vec = vgeluf_avx512fdq(s_vec);
    _mm512_mask_storeu_ps(d + i, mask, d_vec);
  }
}

/* Approximation for single-precision vector tanh(x) using a
   branchless algorithm that offers a maximum error of 4 ULP

   With fused multiply add:

       108638843x off by one errors
        18273656x 2 to 3 ulp errors
             124x 4 ulp erors (e.g. 0.203652 [3e508a10])
               1x sign flip

   Without fused multiply add:

       108479590x off by one errors
        18209645x 2 to 3 ulp errors
              70x 4 ulp errors (e.g. 0.205979 [3e52ec19])
               1x sign flip

   There is no support for signed zero whose sign is removed
   There is no support for floating point exception handling
   This code is based on the ARM Limited Optimized Routines. */
__attribute__((__target__("avx2,fma"))) static inline __m256
vtanhf_avx2fma(__m256 x) {
  const __m256 abs_mask = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF));
  const __m256 one = _mm256_set1_ps(1);
  const __m256 two = _mm256_set1_ps(2);
  const __m256 ax = _mm256_and_ps(x, abs_mask);
  const __m256 sign = _mm256_and_ps(x, _mm256_set1_ps(-0.f));
  const __m256 is_boring =
      _mm256_cmp_ps(ax, _mm256_set1_ps(0x1.205966p+3), _CMP_GT_OQ);
  const __m256 boring = _mm256_or_ps(sign, one);
  const __m256 ex = _mm256_mul_ps(x, two);
  const __m256 j = _mm256_fmadd_ps(ex, _mm256_set1_ps(0x1.715476p+0f),
                                   _mm256_set1_ps(0x1.8p23f));
  const __m256 jj = _mm256_sub_ps(j, _mm256_set1_ps(0x1.8p23f));
  const __m256i i = _mm256_cvttps_epi32(jj);
  const __m256 f = _mm256_fnmadd_ps(_mm256_set1_ps(0x1.62e4p-1f), jj, ex);
  const __m256 f1 = _mm256_fnmadd_ps(_mm256_set1_ps(0x1.7f7d1cp-20f), jj, f);
  const __m256 f2 = _mm256_mul_ps(f1, f1);
  const __m256 f4 = _mm256_mul_ps(f2, f2);
  const __m256 p01 = _mm256_fmadd_ps(f1, _mm256_set1_ps(0x1.5554aep-3),
                                     _mm256_set1_ps(0x1.fffffep-2));
  const __m256 p23 = _mm256_fmadd_ps(f1, _mm256_set1_ps(0x1.12287cp-7),
                                     _mm256_set1_ps(0x1.555736p-5));
  const __m256 p03 = _mm256_fmadd_ps(f2, p23, p01);
  const __m256 p = _mm256_fmadd_ps(f4, _mm256_set1_ps(0x1.6b55a2p-10), p03);
  const __m256 p2 = _mm256_fmadd_ps(f2, p, f1);
  const __m256i u =
      _mm256_add_epi32(_mm256_slli_epi32(i, 23), _mm256_set1_epi32(0x3f800000));
  const __m256 t = _mm256_castsi256_ps(u);
  const __m256 q = _mm256_fmadd_ps(p2, t, _mm256_sub_ps(t, one));
  const __m256 y = _mm256_div_ps(q, _mm256_add_ps(q, two));
  return _mm256_or_ps(_mm256_and_ps(is_boring, boring),
                      _mm256_andnot_ps(is_boring, y));
}

__attribute__((__target__("avx2,fma"))) static inline __m256
vgeluf_avx2fma(__m256 x) {
  const __m256 one = _mm256_set1_ps(1);
  const __m256 half = _mm256_set1_ps(.5);
  const __m256 coef_a = _mm256_set1_ps(GELU_COEF_A);
  const __m256 sqrt_2_over_pi = _mm256_set1_ps(SQRT_2_OVER_PI);
  const __m256 x_squared = _mm256_mul_ps(x, x);
  const __m256 ax2 = _mm256_mul_ps(coef_a, x_squared);
  const __m256 one_plus_ax2 = _mm256_add_ps(one, ax2);
  const __m256 inner =
      _mm256_mul_ps(_mm256_mul_ps(sqrt_2_over_pi, x), one_plus_ax2);
  const __m256 tanh_inner = vtanhf_avx2fma(inner);
  const __m256 one_plus_tanh = _mm256_add_ps(one, tanh_inner);
  return _mm256_mul_ps(_mm256_mul_ps(half, x), one_plus_tanh);
}

__attribute__((__target__("avx2,fma"))) static void
vgeluf_avx2fma_array(float *d, const float *s, const size_t n) {
  size_t i = 0;
  for (; i + 7 < n; i += 8)
    _mm256_storeu_ps(d + i, vgeluf_avx2fma(_mm256_loadu_ps(s + i)));
  if (i < n) {
    __m256i mask = _mm256_set_epi32(7, 6, 5, 4, 3, 2, 1, 0);
    mask = _mm256_cmpgt_epi32(_mm256_set1_epi32(n - i), mask);
    __m256 s_vec = _mm256_maskload_ps(s + i, mask);
    __m256 d_vec = vgeluf_avx2fma(s_vec);
    _mm256_maskstore_ps(d + i, mask, d_vec);
  }
}

/* Approximation for single-precision vector tanh(x) using a
   branchless algorithm that offers a maximum error of 4 ULP

   Without fused multiply add:

       108479590x off by one errors
        18209645x 2 to 3 ulp errors
              70x 4 ulp errors (e.g. 0.205979 [3e52ec19])
               1x sign flip

   With fused multiply add:

       108638843x off by one errors
        18273656x 2 to 3 ulp errors
             124x 4 ulp erors (e.g. 0.203652 [3e508a10])
               1x sign flip

   There is no support for signed zero whose sign is removed
   There is no support for floating point exception handling
   This code is based on the ARM Limited Optimized Routines. */
__attribute__((__target__("avx,fma"))) static inline __m128
vtanhf_avxfma(__m128 x) {
  const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
  const __m128 one = _mm_set1_ps(1);
  const __m128 two = _mm_set1_ps(2);
  const __m128 ax = _mm_and_ps(x, abs_mask);
  const __m128 sign = _mm_and_ps(x, _mm_set1_ps(-0.f));
  const __m128 is_boring = _mm_cmpgt_ps(ax, _mm_set1_ps(0x1.205966p+3));
  const __m128 boring = _mm_or_ps(sign, one);
  const __m128 ex = _mm_mul_ps(x, two);
  const __m128 j =
      _mm_fmadd_ps(ex, _mm_set1_ps(0x1.715476p+0f), _mm_set1_ps(0x1.8p23f));
  const __m128 jj = _mm_sub_ps(j, _mm_set1_ps(0x1.8p23f));
  const __m128i i = _mm_cvttps_epi32(jj);
  const __m128 f = _mm_fnmadd_ps(_mm_set1_ps(0x1.62e4p-1f), jj, ex);
  const __m128 f1 = _mm_fnmadd_ps(_mm_set1_ps(0x1.7f7d1cp-20f), jj, f);
  const __m128 f2 = _mm_mul_ps(f1, f1);
  const __m128 f4 = _mm_mul_ps(f2, f2);
  const __m128 p01 =
      _mm_fmadd_ps(f1, _mm_set1_ps(0x1.5554aep-3), _mm_set1_ps(0x1.fffffep-2));
  const __m128 p23 =
      _mm_fmadd_ps(f1, _mm_set1_ps(0x1.12287cp-7), _mm_set1_ps(0x1.555736p-5));
  const __m128 p03 = _mm_fmadd_ps(f2, p23, p01);
  const __m128 p = _mm_fmadd_ps(f4, _mm_set1_ps(0x1.6b55a2p-10), p03);
  const __m128 p2 = _mm_fmadd_ps(f2, p, f1);
  const __m128i u =
      _mm_add_epi32(_mm_slli_epi32(i, 23), _mm_set1_epi32(0x3f800000));
  const __m128 t = _mm_castsi128_ps(u);
  const __m128 q = _mm_fmadd_ps(p2, t, _mm_sub_ps(t, one));
  const __m128 y = _mm_div_ps(q, _mm_add_ps(q, two));
  return _mm_or_ps(_mm_and_ps(is_boring, boring), _mm_andnot_ps(is_boring, y));
}

__attribute__((__target__("avx,fma"))) static inline __m128
vgeluf_avxfma(__m128 x) {
  const __m128 one = _mm_set1_ps(1);
  const __m128 half = _mm_set1_ps(.5);
  const __m128 coef_a = _mm_set1_ps(GELU_COEF_A);
  const __m128 sqrt_2_over_pi = _mm_set1_ps(SQRT_2_OVER_PI);
  const __m128 x_squared = _mm_mul_ps(x, x);
  const __m128 ax2 = _mm_mul_ps(coef_a, x_squared);
  const __m128 one_plus_ax2 = _mm_add_ps(one, ax2);
  const __m128 inner = _mm_mul_ps(_mm_mul_ps(sqrt_2_over_pi, x), one_plus_ax2);
  const __m128 tanh_inner = vtanhf_avxfma(inner);
  const __m128 one_plus_tanh = _mm_add_ps(one, tanh_inner);
  return _mm_mul_ps(_mm_mul_ps(half, x), one_plus_tanh);
}

__attribute__((__target__("avx,fma"))) relegated static void
vgeluf_avxfma_array(float *d, const float *s, const size_t n) {
  size_t i = 0;
  for (; i + 3 < n; i += 4)
    _mm_storeu_ps(d + i, vgeluf_avxfma(_mm_loadu_ps(s + i)));
  if (i < n) {
    float temp_s[4] = {0};
    float temp_d[4] = {0};
    size_t rem = n - i;
    for (size_t j = 0; j < rem; j++)
      temp_s[j] = s[i + j];
    __m128 s_vec = _mm_loadu_ps(temp_s);
    __m128 d_vec = vgeluf_avxfma(s_vec);
    _mm_storeu_ps(temp_d, d_vec);
    for (size_t j = 0; j < rem; j++)
      d[i + j] = temp_d[j];
  }
}

#define MADD128(x, y, z) _mm_add_ps(_mm_mul_ps(x, y), z)
#define NMADD128(x, y, z) _mm_sub_ps(z, _mm_mul_ps(x, y))

static inline __m128 vtanhf_sse2(__m128 x) {
  const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
  const __m128 one = _mm_set1_ps(1);
  const __m128 two = _mm_set1_ps(2);
  const __m128 ax = _mm_and_ps(x, abs_mask);
  const __m128 sign = _mm_and_ps(x, _mm_set1_ps(-0.f));
  const __m128 is_boring = _mm_cmpgt_ps(ax, _mm_set1_ps(0x1.205966p+3));
  const __m128 boring = _mm_or_ps(sign, one);
  const __m128 ex = _mm_mul_ps(x, two);
  const __m128 j =
      MADD128(ex, _mm_set1_ps(0x1.715476p+0f), _mm_set1_ps(0x1.8p23f));
  const __m128 jj = _mm_sub_ps(j, _mm_set1_ps(0x1.8p23f));
  const __m128i i = _mm_cvttps_epi32(jj);
  const __m128 f = NMADD128(_mm_set1_ps(0x1.62e4p-1f), jj, ex);
  const __m128 f1 = NMADD128(_mm_set1_ps(0x1.7f7d1cp-20f), jj, f);
  const __m128 f2 = _mm_mul_ps(f1, f1);
  const __m128 f4 = _mm_mul_ps(f2, f2);
  const __m128 p01 =
      MADD128(f1, _mm_set1_ps(0x1.5554aep-3), _mm_set1_ps(0x1.fffffep-2));
  const __m128 p23 =
      MADD128(f1, _mm_set1_ps(0x1.12287cp-7), _mm_set1_ps(0x1.555736p-5));
  const __m128 p03 = MADD128(f2, p23, p01);
  const __m128 p = MADD128(f4, _mm_set1_ps(0x1.6b55a2p-10), p03);
  const __m128 p2 = MADD128(f2, p, f1);
  const __m128i u =
      _mm_add_epi32(_mm_slli_epi32(i, 23), _mm_set1_epi32(0x3f800000));
  const __m128 t = _mm_castsi128_ps(u);
  const __m128 q = MADD128(p2, t, _mm_sub_ps(t, one));
  const __m128 y = _mm_div_ps(q, _mm_add_ps(q, two));
  return _mm_or_ps(_mm_and_ps(is_boring, boring), _mm_andnot_ps(is_boring, y));
}

static inline __m128 vgeluf_sse2(__m128 x) {
  const __m128 one = _mm_set1_ps(1);
  const __m128 half = _mm_set1_ps(.5);
  const __m128 coef_a = _mm_set1_ps(GELU_COEF_A);
  const __m128 sqrt_2_over_pi = _mm_set1_ps(SQRT_2_OVER_PI);
  const __m128 x_squared = _mm_mul_ps(x, x);
  const __m128 ax2 = _mm_mul_ps(coef_a, x_squared);
  const __m128 one_plus_ax2 = _mm_add_ps(one, ax2);
  const __m128 inner = _mm_mul_ps(_mm_mul_ps(sqrt_2_over_pi, x), one_plus_ax2);
  const __m128 tanh_inner = vtanhf_sse2(inner);
  const __m128 one_plus_tanh = _mm_add_ps(one, tanh_inner);
  return _mm_mul_ps(_mm_mul_ps(half, x), one_plus_tanh);
}

relegated static void vgeluf_sse2_array(float *d, const float *s,
                                        const size_t n) {
  size_t i = 0;
  for (; i + 3 < n; i += 4)
    _mm_storeu_ps(d + i, vgeluf_sse2(_mm_loadu_ps(s + i)));
  if (i < n) {
    float temp_s[4] = {0};
    float temp_d[4] = {0};
    size_t rem = n - i;
    for (size_t j = 0; j < rem; j++)
      temp_s[j] = s[i + j];
    __m128 s_vec = _mm_loadu_ps(temp_s);
    __m128 d_vec = vgeluf_sse2(s_vec);
    _mm_storeu_ps(temp_d, d_vec);
    for (size_t j = 0; j < rem; j++)
      d[i + j] = temp_d[j];
  }
}

#endif

/**
 * Computes GeLU approximation over array.
 *
 * This function computes geluf() for each element.
 *
 * @param d is where values are written
 * @param s is where values are read (may alias d)
 * @param n is element count
 */
void vgeluf(float *d, const float *s, const size_t n) {
  size_t i = 0;
#if defined(__aarch64__)
  for (; i + 3 < n; i += 4)
    vst1q_f32(d + i, vgeluf_neon(vld1q_f32(s + i)));
  if (i < n) {
    float temp_s[4] = {0};
    float temp_d[4] = {0};
    size_t rem = n - i;
    for (size_t j = 0; j < rem; j++)
      temp_s[j] = s[i + j];
    float32x4_t s_vec = vld1q_f32(temp_s);
    float32x4_t d_vec = vgeluf_neon(s_vec);
    vst1q_f32(temp_d, d_vec);
    for (size_t j = 0; j < rem; j++)
      d[i + j] = temp_d[j];
  }
#elif defined(__x86_64__)
  if (VERY_UNLIKELY(fegetexcept())) {
    for (; i < n; ++i)
      d[i] = geluf(s[i]);
  } else if (X86_HAVE(AVX512F) && X86_HAVE(AVX512DQ)) {
    vgeluf_avx512fdq_array(d, s, n);
  } else if (X86_HAVE(AVX2) && X86_HAVE(FMA)) {
    vgeluf_avx2fma_array(d, s, n);
  } else if (X86_HAVE(AVX) && X86_HAVE(FMA)) {
    vgeluf_avxfma_array(d, s, n);
  } else {
    vgeluf_sse2_array(d, s, n);
  }
#else
  for (; i < n; ++i)
    d[i] = geluf(s[i]);
#endif
}
