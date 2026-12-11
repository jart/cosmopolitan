#ifndef MP3TOMIDI_TEMPO_H
#define MP3TOMIDI_TEMPO_H
#include <stddef.h>
#include "midi.h"

struct tempo_info {
  double bpm;         /* Estimated BPM (120.0 fallback if unclear) */
  double initial_bpm; /* Tempogram autocorrelation estimate before fold fit */
  double row0_s;      /* 16th-note grid phase offset in seconds */
  double clarity;     /* 16th-fold peak / mean (> 1.18 indicates clear pulse) */
  double worst_drift_ms; /* Max residual stretch drift off steady grid */
  int is_steady;         /* 1 if clarity >= 1.18 and worst_drift_ms <= 10 ms */
};

int tempo_estimate(const float *, size_t, const struct midi_note *, size_t,
                   struct tempo_info *);

#endif
