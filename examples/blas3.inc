// Copyright 2026 Justin Alexander Roberts Tunney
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

// matrix multiplication kernels for tinyblas.cc which includes this file
// multiple times using different namespaces and #pragma gcc target flags

#if defined(__ARM_NEON) || defined(__AVX512F__)
#define VECTOR_REGISTERS 32
#else
#define VECTOR_REGISTERS 16
#endif

////////////////////////////////////////////////////////////////////////////////
// VECTORIZED OPERATIONS

#if defined(__AVX512F__) && defined(__AVX512BF16__)

typedef __m512bh Vector;
typedef __m512 Accumulator;

inline Vector load(const __bf16 *p) {
  return (Vector)_mm512_loadu_si512(p);
}

inline Accumulator madd(Vector a, Vector b, Accumulator c) {
  return _mm512_dpbf16_ps(c, a, b);
}

inline float hsum(Accumulator x) {
  return _mm512_reduce_add_ps(x);
}

#elif defined(__AVX2__) && defined(__FMA__)

typedef __m256i Vector;
typedef __m256 Accumulator;

inline Vector load(const __bf16 *p) {
  return _mm256_loadu_si256((const __m256i *)p);
}

// bf16 is the top half of a float
inline __m256 odds(Vector x) {
  return _mm256_castsi256_ps(
      _mm256_and_si256(x, _mm256_set1_epi32(0xffff0000)));
}

inline __m256 evens(Vector x) {
  return _mm256_castsi256_ps(_mm256_slli_epi32(x, 16));
}

inline Accumulator madd(Vector a, Vector b, Accumulator c) {
  c = _mm256_fmadd_ps(evens(a), evens(b), c);
  return _mm256_fmadd_ps(odds(a), odds(b), c);
}

inline float hsum(Accumulator y) {
  __m128 x;
  x = _mm_add_ps(_mm256_extractf128_ps(y, 1), _mm256_castps256_ps128(y));
  x = _mm_add_ps(x, _mm_movehl_ps(x, x));
  x = _mm_add_ss(x, _mm_movehdup_ps(x));
  return _mm_cvtss_f32(x);
}

#elif defined(__SSE2__)

typedef __m128i Vector;
typedef __m128 Accumulator;

inline Vector load(const __bf16 *p) {
  return _mm_loadu_si128((const __m128i *)p);
}

// bf16 is the top half of a float
inline __m128 odds(Vector x) {
  return _mm_castsi128_ps(_mm_and_si128(x, _mm_set1_epi32(0xffff0000)));
}

inline __m128 evens(Vector x) {
  return _mm_castsi128_ps(_mm_slli_epi32(x, 16));
}

inline Accumulator madd(Vector a, Vector b, Accumulator c) {
  c = _mm_add_ps(_mm_mul_ps(evens(a), evens(b)), c);
  return _mm_add_ps(_mm_mul_ps(odds(a), odds(b)), c);
}

inline float hsum(Accumulator x) {
  __m128 t;
  t = _mm_shuffle_ps(x, x, _MM_SHUFFLE(2, 3, 0, 1));
  x = _mm_add_ps(x, t);
  t = _mm_movehl_ps(t, x);
  x = _mm_add_ss(x, t);
  return _mm_cvtss_f32(x);
}

#elif defined(__ARM_FEATURE_BF16_VECTOR_ARITHMETIC)

typedef bfloat16x8_t Vector;
typedef float32x4_t Accumulator;

inline Vector load(const __bf16 *p) {
  return vld1q_bf16(p);
}

// BFMLAL goes 2x faster than BFDOT and BFMMLA on Apple M5
inline Accumulator madd(Vector a, Vector b, Accumulator c) {
  return vbfmlaltq_f32(vbfmlalbq_f32(c, a, b), a, b);
}

inline float hsum(Accumulator x) {
  return vaddvq_f32(x);
}

#elif defined(__ARM_NEON)

typedef uint32x4_t Vector;
typedef float32x4_t Accumulator;

inline Vector load(const __bf16 *p) {
  return vreinterpretq_u32_u8(vld1q_u8((const uint8_t *)p));
}

// bf16 is the top half of a float
inline float32x4_t odds(Vector x) {
  return vreinterpretq_f32_u32(vandq_u32(x, vdupq_n_u32(0xffff0000)));
}

inline float32x4_t evens(Vector x) {
  return vreinterpretq_f32_u32(vshlq_n_u32(x, 16));
}

inline Accumulator madd(Vector a, Vector b, Accumulator c) {
  c = vfmaq_f32(c, evens(a), evens(b));
  return vfmaq_f32(c, odds(a), odds(b));
}

inline float hsum(Accumulator x) {
  return vaddvq_f32(x);
}

#else
#error "unsupported architecture"
#endif

static constexpr int KN = sizeof(Vector) / sizeof(__bf16);

////////////////////////////////////////////////////////////////////////////////
// MATRIX MULTIPLICATION

class tinyBLAS {
 public:
  tinyBLAS(long k, const __bf16 *A, long lda, const __bf16 *B, long ldb,
           __bf16 *C, long ldc, int ith, int nth)
      : k(k),
        A(A),
        lda(lda),
        B(B),
        ldb(ldb),
        C(C),
        ldc(ldc),
        ith(ith),
        nth(nth) {
  }

  void matmul(long m, long n) {
    mnpack(0, m, 0, n);
  }

 private:
  void mnpack(long m0, long m, long n0, long n) {
    long mc, nc, mp, np;

#if VECTOR_REGISTERS == 32
    switch ((std::min(m - m0, 5L) << 4) | std::min(n - n0, 5L)) {
      case 0x55:
        mc = 5;
        nc = 5;
        gemm<5, 5>(m0, m, n0, n);
        break;
      case 0x54:
      case 0x53:
      case 0x52:
      case 0x45:
      case 0x44:
      case 0x43:
      case 0x42:
      case 0x35:
      case 0x34:
      case 0x33:
      case 0x32:
      case 0x25:
      case 0x24:
      case 0x23:
      case 0x22:
        mc = 2;
        nc = 2;
        gemm<2, 2>(m0, m, n0, n);
        break;
      case 0x51:
      case 0x41:
      case 0x31:
      case 0x21:
        mc = 2;
        nc = 1;
        gemm<2, 1>(m0, m, n0, n);
        break;
      case 0x15:
      case 0x14:
      case 0x13:
      case 0x12:
        mc = 1;
        nc = 2;
        gemm<1, 2>(m0, m, n0, n);
        break;
      case 0x11:
        mc = 1;
        nc = 1;
        gemm<1, 1>(m0, m, n0, n);
        break;
      default:
        return;
    }
#endif

#if VECTOR_REGISTERS == 16
    switch ((std::min(m - m0, 4L) << 4) | std::min(n - n0, 3L)) {
      case 0x43:
        mc = 4;
        nc = 3;
        gemm<4, 3>(m0, m, n0, n);
        break;
      case 0x42:
      case 0x33:
      case 0x32:
      case 0x23:
      case 0x22:
        mc = 2;
        nc = 2;
        gemm<2, 2>(m0, m, n0, n);
        break;
      case 0x41:
      case 0x31:
      case 0x21:
        mc = 2;
        nc = 1;
        gemm<2, 1>(m0, m, n0, n);
        break;
      case 0x13:
      case 0x12:
        mc = 1;
        nc = 2;
        gemm<1, 2>(m0, m, n0, n);
        break;
      case 0x11:
        mc = 1;
        nc = 1;
        gemm<1, 1>(m0, m, n0, n);
        break;
      default:
        return;
    }
#endif

    mp = m0 + (m - m0) / mc * mc;
    np = n0 + (n - n0) / nc * nc;
    mnpack(mp, m, n0, np);
    mnpack(m0, m, np, n);
  }

  template <int RM, int RN>
  __attribute__((__noinline__)) void gemm(long m0, long m, long n0, long n) {
    long ytiles = (m - m0) / RM;
    long xtiles = (n - n0) / RN;
    long tiles = xtiles * ytiles;
    long duty = (tiles + nth - 1) / nth;
    long start = duty * ith;
    long end = start + duty;
    if (end > tiles)
      end = tiles;
    for (long job = start; job < end; ++job) {
      long ii = m0 + job / xtiles * RM;
      long jj = n0 + job % xtiles * RN;
      Accumulator Cv[RN][RM] = {};
      for (long l = 0; l < k; l += KN)
#pragma GCC unroll 100
        for (int j = 0; j < RN; ++j)
#pragma GCC unroll 100
          for (int i = 0; i < RM; ++i)
            Cv[j][i] = madd(load(A + lda * (ii + i) + l),  //
                            load(B + ldb * (jj + j) + l),  //
                            Cv[j][i]);
#pragma GCC unroll 100
      for (int j = 0; j < RN; ++j)
#pragma GCC unroll 100
        for (int i = 0; i < RM; ++i)
          C[ldc * (jj + j) + (ii + i)] = (__bf16)hsum(Cv[j][i]);
    }
  }

  const long k;
  const __bf16 *const A;
  const long lda;
  const __bf16 *const B;
  const long ldb;
  __bf16 *const C;
  const long ldc;
  const int ith;
  const int nth;
};

void sgemm(long m, long n, long k,     //
           const __bf16 *A, long lda,  //
           const __bf16 *B, long ldb,  //
           __bf16 *C, long ldc,        //
           int ith, int nth) {
  tinyBLAS tb{k, A, lda, B, ldb, C, ldc, ith, nth};
  tb.matmul(m, n);
}

#undef VECTOR_REGISTERS
