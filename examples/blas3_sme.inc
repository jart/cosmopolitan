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

// arm scalable matrix extension kernels for blas3.cc which includes this
// file using different namespaces, with BLAS3_SME_WIDE being 0 or 1
//
// - narrow uses FEAT_SME_B16B16 to accumulate in bf16, so each BFMOPA is
//   a 32x32 outer product (with 512-bit vectors) i.e. 2048 flops
//
// - wide uses FEAT_SME_B16F32 to accumulate in f32, so each BFMOPA is a
//   sum of two 16x16 outer products which is 1024 flops. it's half as
//   fast but has much better accuracy
//
// Apple has one SME unit per cluster that's shared by all of its cores,
// and it'll only go full speed if multiple ZA tiles are being used.

#define SME_WORKER \
  __arm_locally_streaming __arm_new("za") __attribute__((__noinline__))

struct Job {
  long m, n, k;
  const __bf16 *A;
  long lda;
  const __bf16 *B;
  long ldb;
  __bf16 *C;
  long ldc;
  __bf16 *P;  // packed panels of A followed by those of B
  long V;     // panel width
  long S;     // elements per packed panel
  long next_pack;
  long next_tile;
  long kb;  // k block size for narrow kernel
};

#if BLAS3_SME_WIDE
#define MR 2  // panels of A per tile
#define NR 2  // panels of B per tile
#else
#define MR 2
#define NR 1
#endif

inline long roundup(long x, long y) {
  return (x + y - 1) / y * y;
}

inline long claim(long *counter) {
  return __atomic_fetch_add(counter, 1, __ATOMIC_RELAXED);
}

// packs V rows into a panel by transposing them
//
//     narrow: P[l*V + i] = A[i*lda + l]
//     wide:   P[l*V + i*2 + l%2] = A[i*lda + l] where l is even
//
inline void pack(__bf16 *P, const __bf16 *A, long lda, long rows,
                 long k) __arm_streaming __arm_inout("za") {
  long H = svcnth();
  for (long l = 0; l < k; l += H) {
    svzero_za();
    svbool_t pg = svwhilelt_b16_s64(l, k);
#if BLAS3_SME_WIDE
    long W = svcntw();
    for (long i = 0; i < rows; ++i)
      svwrite_hor_za32_f32_m(0, i, svptrue_b32(),
                             svreinterpret_f32(svld1(pg, A + lda * i + l)));
    long cols = std::min(W, (k - l + 1) / 2);
    for (long c = 0; c < cols; c += 4) {
      svfloat32x4_t v = svread_ver_za32_f32_vg4(0, c);
      svst1(svwhilelt_c16_s64(c * H, cols * H, 4), P + l * W + c * H,
            svreinterpret_bf16(v));
    }
#else
    for (long i = 0; i < rows; ++i)
      svld1_hor_za16(0, i, pg, A + lda * i + l);
    long cols = std::min(H, k - l);
    for (long c = 0; c < cols; c += 4) {
      svbfloat16x4_t v = svread_ver_za16_bf16_vg4(0, c);
      svst1(svwhilelt_c16_s64(c * H, cols * H, 4), P + (l + c) * H, v);
    }
#endif
  }
}

SME_WORKER void pack_worker(Job *J) {
  long V = J->V;
  long pa = (J->m + V - 1) / V;
  long pb = (J->n + V - 1) / V;
  __bf16 *B = J->P + J->S * roundup(pa, MR);
  for (long p; (p = claim(&J->next_pack)) < pa + pb;) {
    if (p < pa)
      pack(J->P + p * J->S, J->A + p * V * J->lda, J->lda,
           std::min(V, J->m - p * V), J->k);
    else
      pack(B + (p - pa) * J->S, J->B + (p - pa) * V * J->ldb, J->ldb,
           std::min(V, J->n - (p - pa) * V), J->k);
  }
}

#if BLAS3_SME_WIDE

// computes tile of 2x2 panels
inline void kernel(const __bf16 *a, const __bf16 *b, long S, long k, __bf16 *C,
                   long ldc, long mr,
                   long nr) __arm_streaming __arm_inout("za") {
  svbool_t pt = svptrue_b16();
  svcount_t pn = svptrue_c16();
  const __bf16 *a1 = a + S;
  const __bf16 *b1 = b + S;
  long H = svcnth();
  long W = svcntw();
  svzero_za();
#define STEP(a0v, a1v, b0v, b1v)           \
  svmopa_za32_bf16_m(0, pt, pt, b0v, a0v); \
  svmopa_za32_bf16_m(1, pt, pt, b0v, a1v); \
  svmopa_za32_bf16_m(2, pt, pt, b1v, a0v); \
  svmopa_za32_bf16_m(3, pt, pt, b1v, a1v)
  long pairs = (k + 1) / 2;
  long l = 0;
  for (; l + 4 <= pairs; l += 4) {
    svbfloat16x4_t x0 = svld1_x4(pn, a + l * H);
    svbfloat16x4_t x1 = svld1_x4(pn, a1 + l * H);
    svbfloat16x4_t y0 = svld1_x4(pn, b + l * H);
    svbfloat16x4_t y1 = svld1_x4(pn, b1 + l * H);
    STEP(svget4(x0, 0), svget4(x1, 0), svget4(y0, 0), svget4(y1, 0));
    STEP(svget4(x0, 1), svget4(x1, 1), svget4(y0, 1), svget4(y1, 1));
    STEP(svget4(x0, 2), svget4(x1, 2), svget4(y0, 2), svget4(y1, 2));
    STEP(svget4(x0, 3), svget4(x1, 3), svget4(y0, 3), svget4(y1, 3));
  }
  for (; l < pairs; ++l) {
    svbfloat16_t x0 = svld1(pt, a + l * H);
    svbfloat16_t x1 = svld1(pt, a1 + l * H);
    svbfloat16_t y0 = svld1(pt, b + l * H);
    svbfloat16_t y1 = svld1(pt, b1 + l * H);
    STEP(x0, x1, y0, y1);
  }
#undef STEP
  svbool_t pc = svwhilelt_b16_s64(0, mr);
  svbool_t ps = svptrue_b32();
  for (long j = 0; j < nr; ++j) {
    svfloat32_t lo, hi;
    if (j < W) {
      lo = svread_hor_za32_f32_m(svundef_f32(), ps, 0, j);
      hi = svread_hor_za32_f32_m(svundef_f32(), ps, 1, j);
    } else {
      lo = svread_hor_za32_f32_m(svundef_f32(), ps, 2, j - W);
      hi = svread_hor_za32_f32_m(svundef_f32(), ps, 3, j - W);
    }
    svst1(pc, C + ldc * j, svcvt_bf16_f32_x2(svcreate2(lo, hi)));
  }
}

#else

// accumulating in bf16 loses precision quickly, since once the sum gets
// big enough, the products become smaller than half an ulp and they get
// rounded away. so we divide k into blocks, sum each block in the bf16
// za tiles, and then add those partial sums into f32 accumulators which
// live in memory, because the two za16 tiles use the whole za array
long block_size(void) {
  static long kb = [] {
    const char *s = getenv("BLAS_KB");
    return s ? std::max(4l, atol(s) & -4l) : 256;
  }();
  return kb;
}

// adds rows of za16 tiles to f32 accumulators, or overwrites them if it's
// the first block. acc[(t*H + j)*H + i] holds column j row i of tile t
inline void flush(float *acc, long nr,
                  bool first) __arm_streaming __arm_inout("za") {
  long H = svcnth();
  long W = svcntw();
  svbool_t pt = svptrue_b16();
  svbool_t ps = svptrue_b32();
  svbfloat16_t z = svdup_bf16(0);
  for (long t = 0; t < 2; ++t)
    for (long j = 0; j < nr; ++j) {
      float *q = acc + (t * H + j) * H;
      svbfloat16_t r = t ? svread_hor_za16_bf16_m(z, pt, 1, j)
                         : svread_hor_za16_bf16_m(z, pt, 0, j);
      // bf16 is the top half of f32, so interleaving with zero widens
      svfloat32_t lo = svreinterpret_f32(svzip1(z, r));
      svfloat32_t hi = svreinterpret_f32(svzip2(z, r));
      if (!first) {
        lo = svadd_x(ps, lo, svld1(ps, q));
        hi = svadd_x(ps, hi, svld1(ps, q + W));
      }
      svst1(ps, q, lo);
      svst1(ps, q + W, hi);
    }
}

// computes tile of 2x1 panels
inline void kernel(const __bf16 *a, const __bf16 *b, long S, long k, __bf16 *C,
                   long ldc, long mr, long nr, long kb,
                   float *acc) __arm_streaming __arm_inout("za") {
  svbool_t pt = svptrue_b16();
  svcount_t pn = svptrue_c16();
  const __bf16 *a1 = a + S;
  long H = svcnth();
  long W = svcntw();
#define STEP(a0v, a1v, b0v)                \
  svmopa_za16_bf16_m(0, pt, pt, b0v, a0v); \
  svmopa_za16_bf16_m(1, pt, pt, b0v, a1v)
  for (long l0 = 0; l0 < k; l0 += kb) {
    long l1 = std::min(k, l0 + kb);
    long l = l0;
    svzero_za();
    for (; l + 4 <= l1; l += 4) {
      svbfloat16x4_t x0 = svld1_x4(pn, a + l * H);
      svbfloat16x4_t x1 = svld1_x4(pn, a1 + l * H);
      svbfloat16x4_t y0 = svld1_x4(pn, b + l * H);
      STEP(svget4(x0, 0), svget4(x1, 0), svget4(y0, 0));
      STEP(svget4(x0, 1), svget4(x1, 1), svget4(y0, 1));
      STEP(svget4(x0, 2), svget4(x1, 2), svget4(y0, 2));
      STEP(svget4(x0, 3), svget4(x1, 3), svget4(y0, 3));
    }
    for (; l < l1; ++l) {
      svbfloat16_t x0 = svld1(pt, a + l * H);
      svbfloat16_t x1 = svld1(pt, a1 + l * H);
      svbfloat16_t y0 = svld1(pt, b + l * H);
      STEP(x0, x1, y0);
    }
    flush(acc, nr, !l0);
  }
#undef STEP
  svbool_t ps = svptrue_b32();
  svbool_t p0 = svwhilelt_b16_s64(0, mr);
  svbool_t p1 = svwhilelt_b16_s64(0, mr - H);
  for (long j = 0; j < nr; ++j) {
    float *q0 = acc + j * H;
    float *q1 = acc + (H + j) * H;
    svst1(p0, C + ldc * j,
          svcvt_bf16_f32_x2(svcreate2(svld1(ps, q0), svld1(ps, q0 + W))));
    svst1(p1, C + ldc * j + H,
          svcvt_bf16_f32_x2(svcreate2(svld1(ps, q1), svld1(ps, q1 + W))));
  }
}

#endif

SME_WORKER void tile_worker(Job *J) {
  long V = J->V;
  long M = V * MR;
  long N = V * NR;
  long xt = (J->n + N - 1) / N;
  long yt = (J->m + M - 1) / M;
  const __bf16 *B = J->P + J->S * roundup((J->m + V - 1) / V, MR);
#if !BLAS3_SME_WIDE
  long H = svcnth();
  float acc[2 * H * H] __attribute__((__aligned__(64)));
#endif
  for (long t; (t = claim(&J->next_tile)) < xt * yt;) {
    long i = t / xt;
    long j = t % xt;
    kernel(J->P + i * MR * J->S, B + j * NR * J->S, J->S, J->k,  //
           J->C + J->ldc * j * N + i * M, J->ldc,                //
           std::min(M, J->m - i * M), std::min(N, J->n - j * N)
#if !BLAS3_SME_WIDE
                                          ,
           J->kb, acc
#endif
    );
  }
}

__arm_locally_streaming __attribute__((__noinline__)) long get_vector_length(
    void) {
  return svcnth();
}

void sgemm(long m, long n, long k,     //
           const __bf16 *A, long lda,  //
           const __bf16 *B, long ldb,  //
           __bf16 *C, long ldc) {
  if (m <= 0 || n <= 0)
    return;
  Job J = {m, n, k, A, lda, B, ldb, C, ldc};
  long H = get_vector_length();
#if BLAS3_SME_WIDE
  J.V = H / 2;
  J.S = (k + 1) / 2 * H;
#else
  J.V = H;
  J.S = k * H;
  J.kb = block_size();
#endif
  long panels =
      roundup((m + J.V - 1) / J.V, MR) + roundup((n + J.V - 1) / J.V, NR);
  J.P = scratch(panels * J.S);
  int nth = get_threads();
#pragma omp parallel num_threads(nth)
  {
    pack_worker(&J);
#pragma omp barrier
    tile_worker(&J);
  }
}

#undef MR
#undef NR
#undef SME_WORKER
