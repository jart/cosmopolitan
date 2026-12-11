/* Cross-platform SIMD + pthread tensor math primitives for mp3tomidi.
 * Channels-last layout: (N, C) or (T, P, C) with C contiguous. */
#ifndef MP3TOMIDI_NN_H
#define MP3TOMIDI_NN_H

#include <stddef.h>

typedef void (*nn_work_fn)(int start, int end, void *ctx);

void nn_init(int);
void nn_shutdown(void);
int nn_num_threads(void);
int nn_has_avx2_fma(void);

void nn_parallel_for(int, int, nn_work_fn, void *);
void nn_sgemm_nt(int, int, int, const float *, int, const float *, int, float *,
                 int, const float *, int);
void nn_gelu_inplace(float *, size_t);
void nn_layernorm(const float *, float *, int, int, const float *,
                  const float *, float);
void nn_bn_params(const float *, const float *, const float *, const float *,
                  float, int, float *, float *);
void nn_affine_channel(const float *, float *, int, int, const float *,
                       const float *);

int nn_conv2d_nhwc(const float *in, int H, int W, int Cin, const float *w,
                   const float *b, int Cout, int kh, int kw, int sh, int sw,
                   int ph, int pw, float *out);

#endif
