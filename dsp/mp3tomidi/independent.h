#ifndef MP3TOMIDI_INDEPENDENT_H
#define MP3TOMIDI_INDEPENDENT_H
#include <stddef.h>
#include "midi.h"

struct independent_track {
  char *name;
  int program;
  int is_drum;
  struct midi_note *notes;
  size_t count;
};

struct independent_stats {
  size_t pitched_notes;
  size_t drum_hits;
  size_t kick_hits;
  size_t snare_hits;
  size_t hat_hits;
  size_t crash_hits;
  int split_bass_mid;
  int split_mid_high;
  double harmonic_ratio;
};

struct hybrid_stats {
  size_t dsp_candidates;
  size_t dettato_wrong_dropped;
  size_t bass_rescued;
  size_t mid_high_rescued;
  int rescue_tracks_added;
};

void independent_tracks_free(struct independent_track *, size_t);
int independent_transcribe(const float *, size_t, unsigned, const float *,
                           size_t, double, struct independent_track **,
                           size_t *, struct independent_stats *);
int independent_hybrid_fuse(const struct midi_track *, size_t, const float *,
                            size_t, double, struct independent_track **,
                            size_t *, struct hybrid_stats *);

#endif /* MP3TOMIDI_INDEPENDENT_H */
