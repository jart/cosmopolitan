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

#if defined(__AVX512F__)

typedef __m512 Vector;

inline Vector load(const float *p) {
  return _mm512_loadu_ps(p);
}

inline Vector madd(Vector a, Vector b, Vector c) {
  return _mm512_fmadd_ps(a, b, c);
}

inline float hsum(Vector x) {
  return _mm512_reduce_add_ps(x);
}

#elif defined(__AVX2__) && defined(__FMA__)

typedef __m256 Vector;

inline Vector load(const float *p) {
  return _mm256_loadu_ps(p);
}

inline Vector madd(Vector a, Vector b, Vector c) {
  return _mm256_fmadd_ps(a, b, c);
}

inline float hsum(Vector y) {
  __m128 x;
  x = _mm_add_ps(_mm256_extractf128_ps(y, 1), _mm256_castps256_ps128(y));
  x = _mm_add_ps(x, _mm_movehl_ps(x, x));
  x = _mm_add_ss(x, _mm_movehdup_ps(x));
  return _mm_cvtss_f32(x);
}

#elif defined(__SSE__)

typedef __m128 Vector;

inline Vector load(const float *p) {
  return _mm_loadu_ps(p);
}

inline Vector madd(Vector a, Vector b, Vector c) {
  return _mm_add_ps(_mm_mul_ps(a, b), c);
}

inline float hsum(Vector x) {
  __m128 t;
  t = _mm_shuffle_ps(x, x, _MM_SHUFFLE(2, 3, 0, 1));
  x = _mm_add_ps(x, t);
  t = _mm_movehl_ps(t, x);
  x = _mm_add_ss(x, t);
  return _mm_cvtss_f32(x);
}

#elif defined(__ARM_NEON)

typedef float32x4_t Vector;

inline Vector load(const float *p) {
  return vld1q_f32(p);
}

inline Vector madd(Vector a, Vector b, Vector c) {
  return vfmaq_f32(c, a, b);
}

inline float hsum(Vector x) {
  return vaddvq_f32(x);
}

#else
#error "unsupported architecture"
#endif

static constexpr int KN = sizeof(Vector) / sizeof(float);

////////////////////////////////////////////////////////////////////////////////
// MATRIX MULTIPLICATION

class tinyBLAS {
 public:
  tinyBLAS(long k, const float *A, long lda, const float *B, long ldb, float *C,
           long ldc, int ith, int nth)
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
      Vector Cv[RN][RM] = {};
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
          C[ldc * (jj + j) + (ii + i)] = hsum(Cv[j][i]);
    }
  }

  const long k;
  const float *const A;
  const long lda;
  const float *const B;
  const long ldb;
  float *const C;
  const long ldc;
  const int ith;
  const int nth;
};

void sgemm(long m, long n, long k,    //
           const float *A, long lda,  //
           const float *B, long ldb,  //
           float *C, long ldc,        //
           int ith, int nth) {
  tinyBLAS tb{k, A, lda, B, ldb, C, ldc, ith, nth};
  tb.matmul(m, n);
}

#undef VECTOR_REGISTERS
