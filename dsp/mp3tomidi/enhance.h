#ifndef MP3TOMIDI_ENHANCE_H
#define MP3TOMIDI_ENHANCE_H

#include <stddef.h>
#include "midi.h"

struct enhance_opts {

  /* 1 = drop cross-track dups, low-SNR ghosts, peripheral drum bleed */
  int prune_ghosts;

  /* 1 = register/sustain/harmonicity GM program refinement */
  int refine_gm;

  /* 1 = audio-driven velocities + CC7 balance + CC11 expression */
  int audio_dynamics;

  /* 1 = emit CC74 Brightness from smoothed spectral centroid */
  int emit_cc74;
};

struct enhance_track {
  char *name;
  int program;
  int is_drum;
  struct midi_note *notes;
  size_t count;
  struct midi_cc *ccs;
  size_t n_ccs;
};

struct enhance_stats {
  size_t pitched_in;
  size_t pitched_out;
  size_t dups_dropped;
  size_t ghosts_dropped;
  size_t tracks_dropped;
  size_t drums_in;
  size_t drums_out;
  size_t drum_bleed_dropped;
  size_t cc_events_total;
  int programs_refined;
};

void enhance_opts_default(struct enhance_opts *);
void enhance_tracks_free(struct enhance_track *, size_t);

int enhance_tracks(const struct midi_track *, size_t, const float *, size_t,
                   unsigned, const float *, size_t, const struct enhance_opts *,
                   struct enhance_track **, size_t *, struct enhance_stats *);

#endif /* MP3TOMIDI_ENHANCE_H */
