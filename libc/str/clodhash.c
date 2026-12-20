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
#include "libc/str/clodhash.h"
#include "ape/sections.internal.h"
#include "libc/nexgen32e/x86feature.h"
#include "libc/runtime/runtime.h"
#include "libc/sysv/consts/auxv.h"
#include "libc/sysv/consts/hwcap.h"
#include "third_party/aarch64/arm_neon.internal.h"
#include "third_party/intel/immintrin.internal.h"

// digits of pi, chosen so that
// - each has an odd number of bits, so strings <9 bytes can't collide
// - K1 and K2 are coprime polynomials, so folding loses at most one bit
#define K1 0xa308d313198a2e03
#define K2 0xcf34e90c6cc0ac29
#define K3 0xc97c50dd3f84d5b5
#define K4 0xb54709179216d5d9
#define K5 0x98dfb5ac2ffd72db

// 2**64 divided by golden ratio
#define PHI 0x9e3779b97f4a7c15

// loading from kMask + 16 - n yields a vector that keeps first n bytes
static const uint8_t kMask[32] = {
    255, 255, 255, 255, 255, 255, 255, 255,  //
    255, 255, 255, 255, 255, 255, 255, 255,  //
};

#ifdef __x86_64__

__attribute__((__target__("avx,pclmul")))  //
static uint64_t
clodhash_amd64_pclmul(const char *s) {
  unsigned m;
  char buf[16];
  __m128i v, t;
  __m128i h = _mm_set_epi64x(0, K5);
  const __m128i k12 = _mm_set_epi64x(K2, K1);
  const __m128i k34 = _mm_set_epi64x(K4, K3);
  for (;; s += 16) {
    if (((uintptr_t)s & 4095) <= 4096 - 16) {
      v = _mm_loadu_si128((const __m128i *)s);
    } else {
      // avoid reading past the nul into a page that might not exist
      _mm_storeu_si128((__m128i *)buf, _mm_setzero_si128());
      for (int i = 0; i < 16 && s[i]; ++i)
        buf[i] = s[i];
      v = _mm_loadu_si128((const __m128i *)buf);
    }
    if ((m = _mm_movemask_epi8(_mm_cmpeq_epi8(v, _mm_setzero_si128()))))
      break;
    h = _mm_xor_si128(h, v);
    h = _mm_xor_si128(_mm_clmulepi64_si128(h, k12, 0x00),
                      _mm_clmulepi64_si128(h, k12, 0x11));
  }
  t = _mm_loadu_si128((const __m128i *)(kMask + 16 - __builtin_ctz(m)));
  h = _mm_xor_si128(h, _mm_and_si128(v, t));
  h = _mm_xor_si128(_mm_clmulepi64_si128(h, k34, 0x00),
                    _mm_clmulepi64_si128(h, k34, 0x11));
  uint64_t x = _mm_cvtsi128_si64(_mm_xor_si128(h, _mm_unpackhi_epi64(h, h)));
  x ^= x >> 32;
  x *= PHI;
  x ^= x >> 32;
  return x;
}

__attribute__((__target__("avx,pclmul")))  //
static uint64_t
clodhash_bytes_amd64_pclmul(const void *data, size_t size) {
  char buf[16];
  __m128i v, t;
  size_t n = size;
  const char *p = data;
  __m128i h = _mm_set_epi64x(0, K5);
  const __m128i k12 = _mm_set_epi64x(K2, K1);
  const __m128i k34 = _mm_set_epi64x(K4, K3);
  for (; n >= 16; n -= 16, p += 16) {
    h = _mm_xor_si128(h, _mm_loadu_si128((const __m128i *)p));
    h = _mm_xor_si128(_mm_clmulepi64_si128(h, k12, 0x00),
                      _mm_clmulepi64_si128(h, k12, 0x11));
  }
  if (n) {
    if (((uintptr_t)p & 4095) <= 4096 - 16) {
      v = _mm_loadu_si128((const __m128i *)p);
    } else {
      // avoid reading past the end into a page that might not exist
      _mm_storeu_si128((__m128i *)buf, _mm_setzero_si128());
      for (size_t i = 0; i < n; ++i)
        buf[i] = p[i];
      v = _mm_loadu_si128((const __m128i *)buf);
    }
    t = _mm_loadu_si128((const __m128i *)(kMask + 16 - n));
    h = _mm_xor_si128(h, _mm_and_si128(v, t));
  }
  h = _mm_xor_si128(_mm_clmulepi64_si128(h, k34, 0x00),
                    _mm_clmulepi64_si128(h, k34, 0x11));
  uint64_t x = _mm_cvtsi128_si64(_mm_xor_si128(h, _mm_unpackhi_epi64(h, h)));
  x ^= size;
  x ^= x >> 32;
  x *= PHI;
  x ^= x >> 32;
  return x;
}

#elif defined(__aarch64__)

__attribute__((__target__("+crypto")))  //
static uint64_t
clodhash_arm64_pmull(const char *s) {
  uint64_t m;
  uint8_t buf[16];
  uint8x16_t v, t;
  uint8x16_t h = vreinterpretq_u8_u64((uint64x2_t){K5, 0});
  const poly64x2_t k12 = vreinterpretq_p64_u64((uint64x2_t){K1, K2});
  const poly64x2_t k34 = vreinterpretq_p64_u64((uint64x2_t){K3, K4});
  for (;; s += 16) {
    if (((uintptr_t)s & 4095) <= 4096 - 16) {
      v = vld1q_u8((const uint8_t *)s);
    } else {
      // avoid reading past the nul into a page that might not exist
      vst1q_u8(buf, vdupq_n_u8(0));
      for (int i = 0; i < 16 && s[i]; ++i)
        buf[i] = s[i];
      v = vld1q_u8(buf);
    }
    // turn each byte into four bits that are set if it's nul
    m = vget_lane_u64(
        vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(vceqzq_u8(v)), 4)),
        0);
    if (m)
      break;
    poly64x2_t p = vreinterpretq_p64_u8(veorq_u8(h, v));
    h = veorq_u8(vreinterpretq_u8_p128(
                     vmull_p64(vgetq_lane_p64(p, 0), vgetq_lane_p64(k12, 0))),
                 vreinterpretq_u8_p128(vmull_high_p64(p, k12)));
  }
  t = vld1q_u8(kMask + 16 - (__builtin_ctzll(m) >> 2));
  poly64x2_t p = vreinterpretq_p64_u8(veorq_u8(h, vandq_u8(v, t)));
  h = veorq_u8(vreinterpretq_u8_p128(
                   vmull_p64(vgetq_lane_p64(p, 0), vgetq_lane_p64(k34, 0))),
               vreinterpretq_u8_p128(vmull_high_p64(p, k34)));
  uint64_t x =
      vgetq_lane_u64(vreinterpretq_u64_u8(veorq_u8(h, vextq_u8(h, h, 8))), 0);
  x ^= x >> 32;
  x *= PHI;
  x ^= x >> 32;
  return x;
}

__attribute__((__target__("+crypto")))  //
static uint64_t
clodhash_bytes_arm64_pmull(const void *data, size_t size) {
  poly64x2_t p;
  uint8_t buf[16];
  uint8x16_t v, t;
  size_t n = size;
  const uint8_t *s = data;
  uint8x16_t h = vreinterpretq_u8_u64((uint64x2_t){K5, 0});
  const poly64x2_t k12 = vreinterpretq_p64_u64((uint64x2_t){K1, K2});
  const poly64x2_t k34 = vreinterpretq_p64_u64((uint64x2_t){K3, K4});
  for (; n >= 16; n -= 16, s += 16) {
    p = vreinterpretq_p64_u8(veorq_u8(h, vld1q_u8(s)));
    h = veorq_u8(vreinterpretq_u8_p128(
                     vmull_p64(vgetq_lane_p64(p, 0), vgetq_lane_p64(k12, 0))),
                 vreinterpretq_u8_p128(vmull_high_p64(p, k12)));
  }
  if (n) {
    if (((uintptr_t)s & 4095) <= 4096 - 16) {
      v = vld1q_u8(s);
    } else {
      // avoid reading past the end into a page that might not exist
      vst1q_u8(buf, vdupq_n_u8(0));
      for (size_t i = 0; i < n; ++i)
        buf[i] = s[i];
      v = vld1q_u8(buf);
    }
    t = vld1q_u8(kMask + 16 - n);
    h = veorq_u8(h, vandq_u8(v, t));
  }
  p = vreinterpretq_p64_u8(h);
  h = veorq_u8(vreinterpretq_u8_p128(
                   vmull_p64(vgetq_lane_p64(p, 0), vgetq_lane_p64(k34, 0))),
               vreinterpretq_u8_p128(vmull_high_p64(p, k34)));
  uint64_t x =
      vgetq_lane_u64(vreinterpretq_u64_u8(veorq_u8(h, vextq_u8(h, h, 8))), 0);
  x ^= size;
  x ^= x >> 32;
  x *= PHI;
  x ^= x >> 32;
  return x;
}

#endif

// carryless products of k and each four bit number
#define P(k, i)                                                           \
  (((i) & 1 ? (uint128_t)(k) : 0) ^ ((i) & 2 ? (uint128_t)(k) << 1 : 0) ^ \
   ((i) & 4 ? (uint128_t)(k) << 2 : 0) ^ ((i) & 8 ? (uint128_t)(k) << 3 : 0))
#define TAB(k)                                                   \
  {                                                              \
      P(k, 0),  P(k, 1),  P(k, 2),  P(k, 3), P(k, 4),  P(k, 5),  \
      P(k, 6),  P(k, 7),  P(k, 8),  P(k, 9), P(k, 10), P(k, 11), \
      P(k, 12), P(k, 13), P(k, 14), P(k, 15)}

static const uint128_t kTab[4][16] = {TAB(K1), TAB(K2), TAB(K3), TAB(K4)};

static uint128_t clodhash_fold(uint128_t h, const uint128_t lo[16],
                               const uint128_t hi[16]) {
  uint64_t a = h;
  uint64_t b = h >> 64;
  uint128_t r = 0;
  for (int i = 60; i >= 0; i -= 4)
    r = r << 4 ^ lo[a >> i & 15] ^ hi[b >> i & 15];
  return r;
}

/**
 * Hashes string without using special cpu instructions.
 *
 * This always returns the same result as clodhash().
 */
uint64_t clodhash_pure(const char *s) {
  uint128_t h = K5;
  for (;; s += 16) {
    int i;
    uint128_t v = 0;
    for (i = 0; i < 16 && s[i]; ++i)
      v |= (uint128_t)(s[i] & 255) << (i * 8);
    h ^= v;
    if (i < 16)
      break;
    h = clodhash_fold(h, kTab[0], kTab[1]);
  }
  h = clodhash_fold(h, kTab[2], kTab[3]);
  uint64_t x = h ^ h >> 64;
  x ^= x >> 32;
  x *= PHI;
  x ^= x >> 32;
  return x;
}

/**
 * Hashes memory without using special cpu instructions.
 *
 * This always returns the same result as clodhash_bytes().
 */
uint64_t clodhash_bytes_pure(const void *data, size_t size) {
  size_t n = size;
  uint128_t h = K5;
  const char *p = data;
  for (;; n -= 16, p += 16) {
    uint128_t v = 0;
    for (size_t i = 0; i < 16 && i < n; ++i)
      v |= (uint128_t)(p[i] & 255) << (i * 8);
    h ^= v;
    if (n < 16)
      break;
    h = clodhash_fold(h, kTab[0], kTab[1]);
  }
  h = clodhash_fold(h, kTab[2], kTab[3]);
  uint64_t x = h ^ h >> 64;
  x ^= size;
  x ^= x >> 32;
  x *= PHI;
  x ^= x >> 32;
  return x;
}

static uint64_t clodhash_init(const char *s) {
  clodhash = clodhash_pure;
#ifdef __x86_64__
  if (X86_HAVE(AVX) && X86_HAVE(PCLMUL))
    clodhash = clodhash_amd64_pclmul;
#elif defined(__aarch64__)
  static int have;
  if (!have)
    have = getauxval(AT_HWCAP) & HWCAP_PMULL ? 1 : -1;
  if (have > 0)
    clodhash = clodhash_arm64_pmull;
#endif
  return clodhash(s);
}

/**
 * Hashes nul-terminated string.
 *
 * This is intended for hash tables. It goes about as fast as strlen()
 * on short strings if the cpu has carryless multiplication. The low
 * bits of the result are well mixed. The result is the same on all
 * platforms. It isn't cryptographic and offers no protection against
 * hash flooding.
 *
 * @param s is nul-terminated string
 * @return 64-bit hash
 */
__data_rarechange uint64_t (*clodhash)(const char *) = clodhash_init;

static uint64_t clodhash_bytes_init(const void *data, size_t size) {
  clodhash_bytes = clodhash_bytes_pure;
#ifdef __x86_64__
  if (X86_HAVE(AVX) && X86_HAVE(PCLMUL))
    clodhash_bytes = clodhash_bytes_amd64_pclmul;
#elif defined(__aarch64__)
  if (getauxval(AT_HWCAP) & HWCAP_PMULL)
    clodhash_bytes = clodhash_bytes_arm64_pmull;
#endif
  return clodhash_bytes(data, size);
}

/**
 * Hashes memory.
 *
 * This is like clodhash() except the data may contain nuls. The length
 * is mixed into the hash, so trailing nuls matter. That means it won't
 * return the same result as clodhash() for the same string.
 *
 * @param data is memory to hash, which may be null if size is zero
 * @param size is byte length of data
 * @return 64-bit hash
 */
__data_rarechange uint64_t (*clodhash_bytes)(const void *,
                                             size_t) = clodhash_bytes_init;
