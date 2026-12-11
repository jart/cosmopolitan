#ifndef MP3TOMIDI_RESAMPLE_H
#define MP3TOMIDI_RESAMPLE_H
#include <stddef.h>

int resample_mono(const float *, size_t, double, double, float **, size_t *);

#endif
