#ifndef MP3TOMIDI_MIDI_H
#define MP3TOMIDI_MIDI_H
#include <stddef.h>
#include <stdint.h>

struct midi_note {
  double onset;
  double offset;
  int pitch;    /* 0..127 */
  int velocity; /* 1..127 */
};

struct midi_cc {
  double time;
  uint8_t cc;    /* 0..127 (e.g. 7=Volume, 11=Expression, 74=Brightness) */
  uint8_t value; /* 0..127 */
};

struct midi_track {
  const char *name;
  int program; /* 0..127 (ignored for drums) */
  int is_drum;
  const struct midi_note *notes;
  size_t count;
  const struct midi_cc *ccs; /* optional; NULL when n_ccs == 0 */
  size_t n_ccs;
};

/* Loaded editable track returned by midi_read_file (owned strings & arrays). */
struct midi_loaded_track {
  char *name;
  int program;
  int is_drum;
  struct midi_note *notes;
  size_t count;
};

int midi_write_file(const char *, const struct midi_track *, size_t);
int midi_write_file_bpm(const char *, const struct midi_track *, size_t,
                        double);
int midi_read_file(const char *, struct midi_loaded_track **, size_t *);
void midi_loaded_tracks_free(struct midi_loaded_track *, size_t);

#endif /* MP3TOMIDI_MIDI_H */
