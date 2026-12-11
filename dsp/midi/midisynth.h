#ifndef COSMOPOLITAN_DSP_MIDI_MIDISYNTH_H_
#define COSMOPOLITAN_DSP_MIDI_MIDISYNTH_H_
COSMOPOLITAN_C_START_

struct midi_synth;

struct midi_synth *midi_synth_create(int);
void midi_synth_destroy(struct midi_synth *);
void midi_synth_message(struct midi_synth *, unsigned, unsigned);
void midi_synth_render(struct midi_synth *, float *, int, int);
int midi_synth_active(const struct midi_synth *);

COSMOPOLITAN_C_END_
#endif /* COSMOPOLITAN_DSP_MIDI_MIDISYNTH_H_ */
