#ifndef COSMOPOLITAN_DSP_MIDI_SMF_H_
#define COSMOPOLITAN_DSP_MIDI_SMF_H_
COSMOPOLITAN_C_START_

struct midi_message {
  uint64_t tick;
  size_t order;
  double seconds;
  unsigned status; /* channel status byte, or 0x51 tempo, 0x2f track end */
  unsigned value;  /* data bytes packed low then high */
};

int midi_read_messages(const char *, struct midi_message **, size_t *);

COSMOPOLITAN_C_END_
#endif /* COSMOPOLITAN_DSP_MIDI_SMF_H_ */
