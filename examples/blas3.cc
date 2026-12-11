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

#include <unistd.h>
#include <algorithm>
#include <cassert>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#if defined(__x86_64__)
#include <immintrin.h>
#elif defined(__aarch64__)
#include <arm_neon.h>
#include <arm_sme.h>
#include <sys/auxv.h>
#include "libc/dce.h"
#endif

//
//
//                                ██████╗ ██╗   █████╗ ██████╗
//         ██████╗██╗██╗ ██╗██═██╗██╔══██╗██║  ██╔══██╗██╔═══╝
//         ╚═██╔═╝██║███▄██║██ ██║██████╔╝██║  ███████║██████╗
//           ██║  ██║██▀███║╚███╔╝██╔══██╗██║  ██╔══██║╔═══██║
//           ██║  ██║██║ ██║ ███║ ██████╔╝████╗██║  ██║██████║
//           ╚═╝  ╚═╝╚═╝ ╚═╝ ╚══╝ ╚═════╝ ╚═══╝╚═╝  ╚═╝╚═════╝
//
//                   BASIC LINEAR ALGEBRA SUBPROGRAMS
//
//
// This file implements multithreaded CPU matrix multiplication for the
// common contiguous use case C = Aᵀ * B. These kernels are designed to
// have excellent performance[1] for matrices that fit in the CPU cache
// without imposing any overhead such as cache filling or malloc calls.
//
// [1] J. Tunney, ‘LLaMA Now Goes Faster on CPUs’, Mar. 2024. [Online].
//     Available: https://jart.dev/matmul/. [Accessed: 29-Mar-2024].

#define ITERATIONS 100

#ifdef __aarch64__
// SME ABI support routines which cosmo doesn't provide yet. they use a
// special calling convention so they need to be written in assembly.
//
// - __arm_tpidr2_save is called by functions having their own ZA state if
//   the caller has lazily saved ZA state, but nothing here does that.
//
// - __arm_get_current_vg is called by locally streaming functions to save
//   the non-streaming vector length for unwinders. it needs to be zero on
//   systems without non-streaming SVE, e.g. Apple. please note arch can't
//   be armv9-a below, otherwise gcc uses CNTD, which'd SIGILL on Apple.
asm(".weak\t__arm_tpidr2_save\n\t"
    ".type\t__arm_tpidr2_save,%function\n"
    "__arm_tpidr2_save:\n\t"
    "brk\t#0\n\t"
    ".size\t__arm_tpidr2_save,.-__arm_tpidr2_save\n\t"
    ".weak\t__arm_get_current_vg\n\t"
    ".type\t__arm_get_current_vg,%function\n"
    "__arm_get_current_vg:\n\t"
    "mov\tx0,#0\n\t"
    "ret\n\t"
    ".size\t__arm_get_current_vg,.-__arm_get_current_vg");
#endif

namespace {
namespace tinyBLAS {

// compile kernels for each instruction set

namespace baseline {
#include "blas3.inc"
}  // namespace baseline

#ifdef __x86_64__

#pragma GCC push_options
#pragma GCC target("avx2,fma")
namespace avx2 {
#include "blas3.inc"
}  // namespace avx2
#pragma GCC pop_options

#pragma GCC push_options
#pragma GCC target("avx512f,avx512bf16,avx2,fma")
namespace avx512 {
#include "blas3.inc"
}  // namespace avx512
#pragma GCC pop_options

#endif  // __x86_64__

#ifdef __aarch64__

#pragma GCC push_options
#pragma GCC target("arch=armv8.2-a+bf16")
namespace bf16 {
#include "blas3.inc"
}  // namespace bf16
#pragma GCC pop_options

// returns memory for packing matrices, which is reused across calls so
// we needn't pay for page faults each time
__bf16 *scratch(size_t count) {
  static thread_local struct Scratch {
    ~Scratch() {
      free(p);
    }
    void *p = nullptr;
    size_t n = 0;
  } s;
  size_t need = count * sizeof(__bf16);
  if (need > s.n) {
    free(s.p);
    s.n = 0;
    if (posix_memalign(&s.p, 16384, need))
      abort();
    s.n = need;
  }
  return (__bf16 *)s.p;
}

int get_threads(void) {
  static int n = [] {
    const char *s = getenv("BLAS_THREADS");
    return s ? std::max(1, atoi(s)) : (int)sysconf(_SC_NPROCESSORS_ONLN);
  }();
  return n;
}

#pragma GCC push_options
#pragma GCC target("arch=armv8.2-a+sme2+bf16")
namespace sme_wide {
#define BLAS3_SME_WIDE 1
#include "blas3_sme.inc"
#undef BLAS3_SME_WIDE
}  // namespace sme_wide
#pragma GCC pop_options

#pragma GCC push_options
#pragma GCC target("arch=armv8.2-a+sme2+sme-b16b16+bf16")
namespace sme_narrow {
#define BLAS3_SME_WIDE 0
#include "blas3_sme.inc"
#undef BLAS3_SME_WIDE
}  // namespace sme_narrow
#pragma GCC pop_options

bool has_feature(const char *xnu, unsigned long linux2) {
  if (IsXnu()) {
    int x = 0;
    size_t n = sizeof(x);
    return !sysctlbyname(xnu, &x, &n, 0, 0) && x;
  }
  return !!(getauxval(AT_HWCAP2) & linux2);
}

#define HAS_BF16       has_feature("hw.optional.arm.FEAT_BF16", 1ul << 14)
#define HAS_SME2       has_feature("hw.optional.arm.FEAT_SME2", 1ul << 37)
#define HAS_SME_B16F32 has_feature("hw.optional.arm.SME_B16F32", 1ul << 28)
#define HAS_SME_B16B16 has_feature("hw.optional.arm.FEAT_SME_B16B16", 1ul << 41)

#endif  // __aarch64__

typedef void sgemm_f(long, long, long,      //
                     const __bf16 *, long,  //
                     const __bf16 *, long,  //
                     __bf16 *, long,        //
                     int, int);

template <sgemm_f *kernel>
void parallelize(long m, long n, long k,     //
                 const __bf16 *A, long lda,  //
                 const __bf16 *B, long ldb,  //
                 __bf16 *C, long ldc) {
  int nth = sysconf(_SC_NPROCESSORS_ONLN);
#pragma omp parallel for schedule(static)
  for (int ith = 0; ith < nth; ++ith)
    kernel(m, n, k, A, lda, B, ldb, C, ldc, ith, nth);
}

typedef void matmul_f(long, long, long,      //
                      const __bf16 *, long,  //
                      const __bf16 *, long,  //
                      __bf16 *, long);

struct Kernel {
  const char *name;
  matmul_f *sgemm;
  bool supported;
};

// lists kernels from fastest to slowest
const Kernel *get_kernels(void) {
  static const Kernel kernels[] = {
#ifdef __x86_64__
      {"avx512bf16", parallelize<avx512::sgemm>,
       __builtin_cpu_supports("avx512f") &&
           __builtin_cpu_supports("avx512bf16")},
      {"avx2", parallelize<avx2::sgemm>,
       __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")},
#elif defined(__aarch64__)
      {"sme b16b16", sme_narrow::sgemm, HAS_SME2 && HAS_SME_B16B16},
      {"sme b16f32", sme_wide::sgemm, HAS_SME2 && HAS_SME_B16F32},
      {"neon bf16", parallelize<bf16::sgemm>, HAS_BF16},
#endif
      {"baseline", parallelize<baseline::sgemm>, true},
      {},
  };
  return kernels;
}

// rows of A and B must be padded with zeros to a 64 byte multiple
//
// the fastest kernel is chosen, which on cpus with FEAT_SME_B16B16 will
// accumulate in bf16. use a specific kernel if you need more accuracy
void sgemm(long m, long n, long k,     //
           const __bf16 *A, long lda,  //
           const __bf16 *B, long ldb,  //
           __bf16 *C, long ldc) {
  static matmul_f *const f = [] {
    const Kernel *p = get_kernels();
    while (!p->supported)
      ++p;
    return p->sgemm;
  }();
  f(m, n, k, A, lda, B, ldb, C, ldc);
}

}  // namespace tinyBLAS

long micros(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return ts.tv_sec * 1000000 + (ts.tv_nsec + 999) / 1000;
}

unsigned rand32(void) {
  /* Knuth, D.E., "The Art of Computer Programming," Vol 2,
     Seminumerical Algorithms, Third Edition, Addison-Wesley, 1998,
     p. 106 (line 26) & p. 108 */
  static unsigned long long lcg = 1;
  lcg *= 6364136223846793005;
  lcg += 1442695040888963407;
  return lcg >> 32;
}

float float01(unsigned x) {  // (0,1)
  return 1.f / 8388608 * ((x >> 9) + .5f);
}

__bf16 numba(void) {  // (-1,1)
  return (__bf16)(float01(rand32()) * 2 - 1);
}

__bf16 posita(void) {  // (0,1)
  return (__bf16)float01(rand32());
}

void fill(__bf16 gen(void), int m, int n, __bf16 *A, int lda) {
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < m; ++i)
      A[lda * j + i] = gen();
}

__bf16 *new_matrix(int m, int n, int *lda) {
  void *ptr = 0;
  int b = 64 / sizeof(__bf16);
  *lda = (n + b - 1) & -b;
  if (posix_memalign(&ptr, 4096, sizeof(__bf16) * m * *lda))
    abort();
  memset(ptr, 0, sizeof(__bf16) * m * *lda);
  return (__bf16 *)ptr;
}

}  // namespace

void barrier(void) {
}
void (*pBarrier)(void) = barrier;

#define BENCH(name, x)                                                \
  do {                                                                \
    x;                                                                \
    long best = LONG_MAX;                                             \
    long t1 = micros();                                               \
    for (long i = 0; i < ITERATIONS; ++i) {                           \
      long t = micros();                                              \
      pBarrier();                                                     \
      x;                                                              \
      best = std::min(best, micros() - t);                            \
    }                                                                 \
    long mean = (micros() - t1) / ITERATIONS;                         \
    double flops = 2. * m * n * k;                                    \
    printf("%-11s %7ld us mean %7ld us best %7.0f gigaflops mean "    \
           "%7.0f best",                                              \
           name, mean, best, flops / mean / 1e3, flops / best / 1e3); \
  } while (0)

// computes exact answer (doubles can't round when k is reasonable)
double *reference(int m, int n, int k,       //
                  const __bf16 *A, int lda,  //
                  const __bf16 *B, int ldb) {
  double *R = (double *)malloc(sizeof(double) * m * n);
  if (!R)
    abort();
#pragma omp parallel for
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < m; ++i) {
      double d = 0;
      for (int l = 0; l < k; ++l)
        d += (double)(float)A[(long)lda * i + l] * (float)B[(long)ldb * j + l];
      R[(long)m * j + i] = d;
    }
  return R;
}

// rms error relative to rms magnitude, and worst absolute error
struct Badness {
  double rel, worst;
};

template <typename F>
Badness measure(int m, int n, const double *R, F get) {
  double e2 = 0, r2 = 0, worst = 0;
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < m; ++i) {
      double r = R[(long)m * j + i];
      double e = get(i, j) - r;
      e2 += e * e;
      r2 += r * r;
      worst = std::max(worst, fabs(e));
    }
  return {sqrt(e2 / r2), worst};
}

int main(int argc, char *argv[]) {
  int m = argc > 1 ? atoi(argv[1]) : 1024;
  int n = argc > 2 ? atoi(argv[2]) : m;
  int k = argc > 3 ? atoi(argv[3]) : m;
  int lda, ldb, ldc;
  __bf16 *A = new_matrix(m, k, &lda);
  __bf16 *B = new_matrix(n, k, &ldb);
  __bf16 *C = new_matrix(n, m, &ldc);
  for (int dataset = 0; dataset < 2; ++dataset) {
    // same-sign inputs are the worst case for accumulating in bf16, since
    // sums stop growing once the addends are smaller than half an ulp
    auto gen = dataset ? posita : numba;
    const char *range = dataset ? "(0,1)" : "(-1,1)";
    fill(gen, k, m, A, lda);
    fill(gen, k, n, B, ldb);
    double *R = reference(m, n, k, A, lda, B, ldb);
    printf("C = A^T * B where m=%d n=%d k=%d and elements are %s\n", m, n, k,
           range);
    for (const tinyBLAS::Kernel *p = tinyBLAS::get_kernels(); p->name; ++p) {
      if (!p->supported)
        continue;
      std::fill(C, C + (long)ldc * n, (__bf16)NAN);
      BENCH(p->name, p->sgemm(m, n, k, A, lda, B, ldb, C, ldc));
      Badness b = measure(m, n, R, [&](int i, int j) {
        return (double)(float)C[(long)ldc * j + i];
      });
      printf(" | error %.4f%% rms %g worst\n", b.rel * 100, b.worst);
    }
    Badness b = measure(m, n, R, [&](int i, int j) {
      return (double)(float)(__bf16)(float)R[(long)m * j + i];
    });
    printf("%-11s error %.4f%% rms %g worst (rounding exact answer to bf16)\n",
           "ideal", b.rel * 100, b.worst);
    free(R);
  }
  free(C);
  free(B);
  free(A);
}
