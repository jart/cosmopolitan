#ifndef MP3TOMIDI_RETUNE_H
#define MP3TOMIDI_RETUNE_H
#include <stddef.h>

struct retune_info {
  double delta_cents; /* estimated offset from A440 in [-50, 50) */
  double strength;    /* circular mean resultant length in [0, 1] */
  double shift_cents; /* applied shift (-delta_cents if triggered, else 0) */
  double ratio;       /* 2^(shift_cents / 1200), 1.0 when unshifted */
};

void retune_estimate(const float *, size_t, struct retune_info *);
int retune_apply(const float *, size_t, const struct retune_info *, float **,
                 size_t *);

#endif
