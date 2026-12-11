#ifndef MP3TOMIDI_FFT_H
#define MP3TOMIDI_FFT_H

#include <stddef.h>

struct rfft;

struct rfft *rfft_create(int);
void rfft_destroy(struct rfft *);
void rfft_power(const struct rfft *, const float *, float *, float *, int);
void fft_window(const float *, size_t, long, const float *, int, float *);

#endif
