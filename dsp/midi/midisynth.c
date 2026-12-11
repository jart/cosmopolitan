/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Charles Devan                                                 │
│                                                                              │
│ Permission to use, copy, modify, and/or distribute this software for         │
│ any purpose with or without fee is hereby granted, provided that the         │
│ above copyright notice and this permission notice appear in all copies.      │
│                                                                              │
│ THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL                │
│ WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED                │
│ WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE             │
│ AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL         │
│ DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR        │
│ PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER               │
│ TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR             │
│ PERFORMANCE OF THIS SOFTWARE.                                                │
╚─────────────────────────────────────────────────────────────────────────────*/
#include "dsp/midi/midisynth.h"
#include "libc/limits.h"
#include "libc/math.h"
#include "libc/mem/mem.h"
#include "libc/str/str.h"

/**
 * @fileoverview Polyphonic General MIDI synthesizer (zero dependencies).
 *
 * Synthesizes 16-channel General MIDI (melodic programs 0..127 and
 * channel 10 percussion) directly at the target sample rate using
 * PolyBLEP oscillators, 2-op FM, per-voice 2-pole SVF lowpass filters,
 * ADSR envelopes, and synthesized noise/body drums. Supports velocity,
 * pitch bend with RPN 0 bend range, CC1 (vibrato), CC7 (volume), CC10
 * (pan), CC11 (expression), CC64 (sustain pedal), CC74 (brightness),
 * CC120 (All Sound Off), CC121 (Reset All Controllers, per RP-015) and
 * CC123-127 (All Notes Off). Bank select, NRPN values, aftertouch and
 * SysEx are ignored.
 */

enum {
  MS_MAX_VOICES = 64,
  MS_CHANNELS = 16,
  MS_DRUM_CH = 9,
};

enum ms_wave {
  WAVE_SINE = 0,
  WAVE_TRI,
  WAVE_SQUARE,
  WAVE_SAW,
  WAVE_FM,
  WAVE_ORGAN,
  WAVE_DRUM,
};

enum ms_env_stage {
  ENV_OFF = 0,
  ENV_ATTACK,
  ENV_DECAY,
  ENV_SUSTAIN,
  ENV_RELEASE,
};

enum ms_drum_kind {
  DRUM_KICK = 0,
  DRUM_SNARE,
  DRUM_CLAP,
  DRUM_RIM,
  DRUM_TOM,
  DRUM_HAT_CLOSED,
  DRUM_HAT_OPEN,
  DRUM_CRASH,
  DRUM_RIDE,
  DRUM_COWBELL,
  DRUM_SHAKER,
};

struct ms_patch {
  unsigned char wave;
  unsigned char detune; /* twin oscillator detune in cents (0 = off) */
  float attack_s;
  float decay_s;
  float sustain; /* 0..1 */
  float release_s;
  float cutoff_mult; /* filter cutoff multiple of fundamental */
  float filter_env;  /* extra cutoff multiple during attack/decay */
  float filter_decay_s;
  float resonance; /* SVF damping (0.5..1.4; lower = more resonant) */
  float fm_ratio;  /* modulator harmonic ratio (for WAVE_FM) */
  float fm_index;  /* peak modulation index in radians */
  float drive;     /* soft overdrive gain (>1 for distorted guitar) */
  float gain;      /* patch loudness trim */
};

struct ms_channel {
  unsigned char program;
  unsigned char volume;     /* CC7 (0..127) */
  unsigned char expression; /* CC11 (0..127) */
  unsigned char pan;        /* CC10 (0..127, 64 = center) */
  unsigned char mod;        /* CC1 vibrato depth (0..127) */
  unsigned char brightness; /* CC74 filter cutoff offset (0..127, 64=neutral) */
  unsigned char pedal;      /* CC64 sustain pedal (0/1) */
  unsigned char rpn_msb;    /* CC101 / CC100 selected RPN (127 = none) */
  unsigned char rpn_lsb;
  int bend;          /* pitch wheel, -8192..8191 */
  float bend_range;  /* RPN 0: semitones at full wheel (default 2) */
  float gain_smooth; /* smoothed combined CC7*CC11 gain */
  float pan_l;       /* smoothed CC10 gains */
  float pan_r;
};

struct ms_voice {
  unsigned char active;
  unsigned char channel;
  unsigned char note;
  unsigned char held_by_pedal;
  unsigned char stage;
  unsigned char drum_kind;
  unsigned char choke_group; /* non-zero for hi-hat choke */
  uint32_t age;
  struct ms_patch patch;
  float velocity;   /* 0..1 */
  float base_freq;  /* unbent note frequency (Hz) */
  float phase;      /* primary oscillator phase [0, 1) */
  float phase2;     /* twin/modulator/secondary phase [0, 1) */
  float phase3;     /* hat partial, or the melodic detune twin's phase */
  float env;        /* amplitude envelope [0, 1] */
  float fenv;       /* filter/mod/pitch-sweep envelope [0, 1] */
  float attack_inc; /* precomputed per-sample envelope step */
  float decay_mul;
  float rel_mul;
  float fdecay_mul;
  float detune_mul;
  float svf_ic1;   /* 2-pole TPT SVF integrator state 1 */
  float svf_ic2;   /* 2-pole TPT SVF integrator state 2 */
  float hp_prev_x; /* 1-pole highpass state for hats/snare noise */
  float hp_prev_y;
  float drum_f0; /* drum start frequency */
  float drum_f1; /* drum end frequency */
  float drum_t;  /* elapsed seconds for clap multi-burst */
  float out_l;   /* last rendered output, handed to declick tail on hard cut */
  float out_r;
};

struct midi_synth {
  int sample_rate;
  float inv_sr;
  float hp_a;       /* drum noise highpass coefficient for this sample rate */
  float noise_gain; /* keeps drum noise density per Hz equal at every rate */
  float dc_l;       /* declick tail: last output of voices cut off abruptly */
  float dc_r;
  uint32_t rng;
  uint32_t tick;
  float lfo_phase;
  struct ms_channel ch[MS_CHANNELS];
  struct ms_voice voices[MS_MAX_VOICES];
};

static const float MS_TAU = 2 * M_PIf;

/* Per-voice level: four full-velocity, centred voices at CC7=127 peak at the
 * soft clipper's 0.75 knee (measured on the flute: 4 x 0.1875). */
static const float MS_VOICE_GAIN = 0.30f;

static inline float ms_clampf(float x, float lo, float hi) {
  return x < lo ? lo : (x > hi ? hi : x);
}

static inline float ms_rand_f32(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

static inline float ms_polyblep(float t, float dt) {
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1.0f;
  }
  if (t > 1.0f - dt) {
    t = (t - 1.0f) / dt;
    return t * t + t + t + 1.0f;
  }
  return 0.0f;
}

static inline float ms_saw(float phase, float dt) {
  return (2.0f * phase - 1.0f) - ms_polyblep(phase, dt);
}

static inline float ms_square(float phase, float dt) {
  float v = phase < 0.5f ? 1.0f : -1.0f;
  v += ms_polyblep(phase, dt);
  float p2 = phase + 0.5f;
  if (p2 >= 1.0f)
    p2 -= 1.0f;
  v -= ms_polyblep(p2, dt);
  return v;
}

static inline float ms_tri(float phase) {
  float v = 4.0f * phase;
  if (v < 1.0f)
    return v;
  if (v < 3.0f)
    return 2.0f - v;
  return v - 4.0f;
}

static inline float ms_softclip(float x) {
  /* Unity gain below 0.75, smooth asymptotic saturation toward +-1.0. */
  float ax = fabsf(x);
  if (ax <= 0.75f)
    return x;
  float excess = ax - 0.75f;
  float limited = 0.75f + 0.25f * (excess / (0.25f + excess));
  return x < 0.0f ? -limited : limited;
}

static float ms_channel_target_gain(const struct ms_channel *c) {
  float v =
      ((float)c->volume * (float)c->expression) * (1.0f / (127.0f * 127.0f));
  return v * v; /* concave GM volume/expression curve */
}

static void ms_channel_pan(const struct ms_channel *c, float *l, float *r) {
  /* 0 = hard left, 64 = exact centre, 127 = hard right (constant power). */
  float pos = c->pan <= 64 ? (float)c->pan * (1.0f / 128.0f)
                           : 0.5f + (float)(c->pan - 64) * (1.0f / 126.0f);
  float ang = pos * 1.57079632679f;
  sincosf(ang, r, l);
}

/* One-pole step toward target that lands on it exactly, so the state never
 * decays into denormals. */
static inline float ms_smooth(float x, float target, float a) {
  x += (target - x) * a;
  return fabsf(target - x) < 1e-6f ? target : x;
}

static struct ms_patch ms_gm_patch(int prog) {
  /* Default warm polyphonic patch. */
  struct ms_patch p = {
      WAVE_SAW, 0,     0.008f, 0.35f, 0.55f, 0.14f, 6.0f,
      4.0f,     0.22f, 1.15f,  2.0f,  0.0f,  1.0f,  0.85f,
  };
  int fam = (prog >> 3) & 15;
  switch (fam) {
    case 0: /* 0..7 Piano */
      p.wave = WAVE_FM;
      p.attack_s = 0.004f;
      p.decay_s = (prog == 4 || prog == 5) ? 0.95f : 0.70f;
      p.sustain = (prog == 4 || prog == 5) ? 0.25f : 0.12f;
      p.release_s = 0.18f;
      p.cutoff_mult = (prog == 4 || prog == 5) ? 5.0f : 7.0f;
      p.filter_env = 4.0f;
      p.filter_decay_s = 0.25f;
      p.fm_ratio = (prog == 4 || prog == 5) ? 1.0f : 2.0f;
      p.fm_index = (prog == 4 || prog == 5) ? 1.4f : 2.1f;
      p.gain = 0.95f;
      break;
    case 1: /* 8..15 Chromatic Percussion (Celesta, Vibes, Marimba, Bells) */
      p.wave = WAVE_FM;
      p.attack_s = 0.002f;
      p.decay_s = (prog == 12 || prog == 13) ? 0.22f : 0.65f;
      p.sustain = 0.02f;
      p.release_s = 0.25f;
      p.cutoff_mult = 10.0f;
      p.filter_env = 4.0f;
      p.filter_decay_s = 0.18f;
      p.fm_ratio = (prog == 12 || prog == 13) ? 4.0f : 3.0f;
      p.fm_index = (prog == 8 || prog == 11) ? 1.3f : 2.2f;
      p.gain = 0.85f;
      break;
    case 2: /* 16..23 Organ */
      p.wave = WAVE_ORGAN;
      p.attack_s = 0.008f;
      p.decay_s = 0.10f;
      p.sustain = 0.92f;
      p.release_s = 0.07f;
      p.cutoff_mult = 7.0f;
      p.filter_env = 1.0f;
      p.filter_decay_s = 0.10f;
      p.gain = 0.80f;
      break;
    case 3: /* 24..31 Guitar */
      p.wave = WAVE_SAW;
      p.attack_s = 0.003f;
      p.decay_s = (prog >= 29 && prog <= 30) ? 0.85f : 0.55f;
      p.sustain = (prog >= 29 && prog <= 30) ? 0.45f : 0.15f;
      p.release_s = 0.14f;
      p.cutoff_mult = (prog >= 29 && prog <= 30) ? 5.5f : 4.5f;
      p.filter_env = 6.0f;
      p.filter_decay_s = 0.16f;
      p.resonance = 1.0f;
      p.drive = (prog == 29) ? 2.4f : (prog == 30 ? 3.4f : 1.0f);
      p.gain = (prog >= 29 && prog <= 30) ? 0.72f : 0.85f;
      break;
    case 4: /* 32..39 Bass */
      p.wave = (prog >= 38) ? WAVE_SAW : WAVE_TRI;
      p.detune = (prog == 39) ? 5 : 0;
      p.attack_s = 0.004f;
      p.decay_s = (prog >= 38) ? 0.35f : 0.48f;
      p.sustain = (prog >= 38) ? 0.65f : 0.40f;
      p.release_s = 0.09f;
      p.cutoff_mult = (prog >= 38) ? 4.0f : 3.5f;
      p.filter_env = (prog >= 38) ? 6.5f : 3.0f;
      p.filter_decay_s = 0.14f;
      p.resonance = (prog >= 38) ? 0.85f : 1.2f;
      p.gain = 1.05f;
      break;
    case 5:             /* 40..47 Solo Strings */
      if (prog == 45) { /* Pizzicato */
        p.wave = WAVE_TRI;
        p.attack_s = 0.003f;
        p.decay_s = 0.24f;
        p.sustain = 0.02f;
        p.release_s = 0.12f;
        p.cutoff_mult = 5.0f;
        p.filter_env = 4.0f;
        p.filter_decay_s = 0.10f;
        p.gain = 0.90f;
      } else {
        p.wave = WAVE_SAW;
        p.detune = 6;
        p.attack_s = 0.055f;
        p.decay_s = 0.25f;
        p.sustain = 0.82f;
        p.release_s = 0.18f;
        p.cutoff_mult = 4.2f;
        p.filter_env = 1.8f;
        p.filter_decay_s = 0.30f;
        p.resonance = 1.25f;
        p.gain = 0.72f;
      }
      break;
    case 6: /* 48..55 Ensemble (Strings, Choir) */
      p.wave = WAVE_SAW;
      p.detune = 10;
      p.attack_s = 0.085f;
      p.decay_s = 0.30f;
      p.sustain = 0.84f;
      p.release_s = 0.24f;
      p.cutoff_mult = (prog >= 52 && prog <= 54) ? 3.2f : 4.0f;
      p.filter_env = 1.4f;
      p.filter_decay_s = 0.35f;
      p.resonance = 1.30f;
      p.gain = 0.68f;
      break;
    case 7: /* 56..63 Brass */
      p.wave = WAVE_SAW;
      p.detune = 4;
      p.attack_s = 0.028f;
      p.decay_s = 0.20f;
      p.sustain = 0.80f;
      p.release_s = 0.10f;
      p.cutoff_mult = 5.5f;
      p.filter_env = 3.5f;
      p.filter_decay_s = 0.22f;
      p.resonance = 1.0f;
      p.gain = 0.78f;
      break;
    case 8: /* 64..71 Reed */
      p.wave = WAVE_SQUARE;
      p.attack_s = 0.022f;
      p.decay_s = 0.18f;
      p.sustain = 0.80f;
      p.release_s = 0.10f;
      p.cutoff_mult = 4.5f;
      p.filter_env = 2.0f;
      p.filter_decay_s = 0.20f;
      p.resonance = 1.1f;
      p.gain = 0.76f;
      break;
    case 9: /* 72..79 Pipe (Flute, Recorder) */
      p.wave = WAVE_SINE;
      p.attack_s = 0.032f;
      p.decay_s = 0.15f;
      p.sustain = 0.86f;
      p.release_s = 0.12f;
      p.cutoff_mult = 6.0f;
      p.filter_env = 0.5f;
      p.filter_decay_s = 0.15f;
      p.gain = 0.88f;
      break;
    case 10: /* 80..87 Synth Lead */
      p.wave = (prog == 80) ? WAVE_SQUARE : WAVE_SAW;
      p.detune = (prog == 80) ? 0 : 7;
      p.attack_s = 0.005f;
      p.decay_s = 0.22f;
      p.sustain = 0.82f;
      p.release_s = 0.10f;
      p.cutoff_mult = (prog == 80) ? 9.0f : 6.5f;
      p.filter_env = 3.0f;
      p.filter_decay_s = 0.18f;
      p.resonance = 1.0f;
      p.gain = 0.82f;
      break;
    case 11: /* 88..95 Synth Pad */
      p.wave = WAVE_SAW;
      p.detune = 12;
      p.attack_s = 0.12f;
      p.decay_s = 0.40f;
      p.sustain = 0.80f;
      p.release_s = 0.30f;
      p.cutoff_mult = 3.6f;
      p.filter_env = 1.5f;
      p.filter_decay_s = 0.45f;
      p.resonance = 1.25f;
      p.gain = 0.68f;
      break;
    case 12: /* 96..103 Synth Effects (98 Crystal) */
      p.wave = WAVE_FM;
      p.attack_s = 0.006f;
      p.decay_s = 0.55f;
      p.sustain = 0.30f;
      p.release_s = 0.28f;
      p.cutoff_mult = 9.0f;
      p.filter_env = 3.0f;
      p.filter_decay_s = 0.30f;
      p.fm_ratio = 3.0f;
      p.fm_index = 1.8f;
      p.gain = 0.78f;
      break;
    default: /* 104..127 Ethnic / Percussive / SFX */
      p.wave = WAVE_FM;
      p.attack_s = 0.004f;
      p.decay_s = 0.40f;
      p.sustain = 0.15f;
      p.release_s = 0.15f;
      p.cutoff_mult = 6.0f;
      p.filter_env = 3.0f;
      p.filter_decay_s = 0.15f;
      p.fm_ratio = 2.0f;
      p.fm_index = 1.6f;
      p.gain = 0.80f;
      break;
  }
  return p;
}

static void ms_init_drum(struct ms_voice *v, int note) {
  v->patch.wave = WAVE_DRUM;
  v->patch.attack_s = 0.001f;
  v->patch.sustain = 0.0f;
  v->patch.release_s = 0.05f;
  v->patch.gain = 1.0f;
  v->choke_group = 0;
  v->drum_t = 0.0f;
  if (note == 35 || note == 36) {
    v->drum_kind = DRUM_KICK;
    v->drum_f0 = note == 35 ? 135.0f : 165.0f;
    v->drum_f1 = note == 35 ? 44.0f : 50.0f;
    v->patch.decay_s = 0.20f;
    v->patch.filter_decay_s = 0.038f;
    v->patch.gain = 1.35f;
  } else if (note == 38 || note == 40) {
    v->drum_kind = DRUM_SNARE;
    v->drum_f0 = note == 38 ? 220.0f : 250.0f;
    v->drum_f1 = note == 38 ? 165.0f : 185.0f;
    v->patch.decay_s = 0.17f;
    v->patch.filter_decay_s = 0.035f;
    v->patch.gain = 1.05f;
  } else if (note == 39) {
    v->drum_kind = DRUM_CLAP;
    v->patch.decay_s = 0.18f;
    v->patch.gain = 0.95f;
  } else if (note == 37) {
    v->drum_kind = DRUM_RIM;
    v->drum_f0 = 420.0f;
    v->drum_f1 = 360.0f;
    v->patch.decay_s = 0.045f;
    v->patch.gain = 0.90f;
  } else if (note == 42 || note == 44) {
    v->drum_kind = DRUM_HAT_CLOSED;
    v->choke_group = 1;
    v->patch.decay_s = note == 42 ? 0.055f : 0.085f;
    v->patch.gain = 0.62f;
  } else if (note == 46) {
    v->drum_kind = DRUM_HAT_OPEN;
    v->choke_group = 1;
    v->patch.decay_s = 0.30f;
    v->patch.gain = 0.65f;
  } else if (note == 49 || note == 52 || note == 55 || note == 57) {
    v->drum_kind = DRUM_CRASH;
    v->patch.decay_s = note == 55 ? 0.45f : 0.95f;
    v->patch.gain = 0.68f;
  } else if (note == 51 || note == 53 || note == 59) {
    v->drum_kind = DRUM_RIDE;
    v->patch.decay_s = 0.60f;
    v->patch.gain = 0.58f;
  } else if (note == 41 || note == 43 || note == 45 || note == 47 ||
             note == 48 || note == 50) {
    static const float tom_hz[6] = {78.0f,  92.0f,  110.0f,
                                    132.0f, 156.0f, 188.0f};
    int idx = note == 41   ? 0
              : note == 43 ? 1
              : note == 45 ? 2
              : note == 47 ? 3
              : note == 48 ? 4
                           : 5;
    v->drum_kind = DRUM_TOM;
    v->drum_f0 = tom_hz[idx] * 1.55f;
    v->drum_f1 = tom_hz[idx];
    v->patch.decay_s = 0.24f;
    v->patch.filter_decay_s = 0.055f;
    v->patch.gain = 1.05f;
  } else if (note == 56) {
    v->drum_kind = DRUM_COWBELL;
    v->patch.decay_s = 0.14f;
    v->patch.gain = 0.72f;
  } else {
    v->drum_kind = DRUM_SHAKER;
    v->patch.decay_s = 0.09f;
    v->patch.gain = 0.52f;
  }
}

/* Moves a voice into a short release; never lengthens a release already faster.
 */
static void ms_fast_release(struct midi_synth *s, struct ms_voice *v,
                            float tau_s) {
  float mul = expf(-s->inv_sr / tau_s);
  v->held_by_pedal = 0;
  v->stage = ENV_RELEASE;
  if (mul < v->rel_mul)
    v->rel_mul = mul;
}

/* Silences a voice at once; its last output decays in the declick tail instead
 * of stepping to zero. */
static void ms_kill_voice(struct midi_synth *s, struct ms_voice *v) {
  if (!v->active)
    return;
  s->dc_l += v->out_l;
  s->dc_r += v->out_r;
  v->active = 0;
}

static void ms_pedal_up(struct midi_synth *s, int ch) {
  s->ch[ch].pedal = 0;
  for (int i = 0; i < MS_MAX_VOICES; ++i) {
    if (s->voices[i].active && s->voices[i].channel == ch &&
        s->voices[i].held_by_pedal) {
      s->voices[i].held_by_pedal = 0;
      s->voices[i].stage = ENV_RELEASE;
    }
  }
}

static struct ms_voice *ms_alloc_voice(struct midi_synth *s) {
  /* Prefer a free slot. */
  for (int i = 0; i < MS_MAX_VOICES; ++i) {
    if (!s->voices[i].active)
      return &s->voices[i];
  }
  /* Otherwise steal the quietest voice as it is heard now (envelope, velocity
   * curve, patch and channel gain); among equals, the oldest. A voice still in
   * its attack counts at its peak: it has only just started, and the notes of
   * a chord would otherwise steal each other. */
  int best = 0;
  float best_level = 1e30f;
  for (int i = 0; i < MS_MAX_VOICES; ++i) {
    const struct ms_voice *v = &s->voices[i];
    float env = v->stage == ENV_ATTACK ? 1.0f : v->env;
    float level = env * v->velocity * v->velocity * v->patch.gain *
                  s->ch[v->channel].gain_smooth;
    if (level < best_level ||
        (level == best_level && v->age < s->voices[best].age)) {
      best_level = level;
      best = i;
    }
  }
  return &s->voices[best];
}

struct midi_synth *midi_synth_create(int sample_rate) {
  /* Below 8 kHz the filter cutoff floor (80 Hz) and the drum partials no
   * longer fit under Nyquist and the SVF prewarp loses stability. */
  if (sample_rate < 8000 || sample_rate > 384000)
    return NULL; /* far above, float decay factors round to 1 and never end */
  struct midi_synth *s = (struct midi_synth *)calloc(1, sizeof(*s));
  if (!s)
    return NULL;
  s->sample_rate = sample_rate;
  s->inv_sr = 1.0f / (float)sample_rate;
  s->rng = 0x12345678u;
  /* One-pole highpass at about 2.73 kHz (exactly 0.72 at 44.1 kHz, where the
   * drums were voiced), and white noise scaled so its density per Hz matches
   * 44.1 kHz: drums sound alike at 8 kHz and at 192 kHz. */
  s->hp_a = 1.0f / (1.0f + (1.0f / 0.72f - 1.0f) * 44100.0f * s->inv_sr);
  s->noise_gain = sqrtf((float)sample_rate / 44100.0f);
  for (int ch = 0; ch < MS_CHANNELS; ++ch) {
    s->ch[ch].program = 0;
    s->ch[ch].volume = 100; /* GM power-on default */
    s->ch[ch].expression = 127;
    s->ch[ch].pan = 64;
    s->ch[ch].mod = 0;
    s->ch[ch].brightness = 64;
    s->ch[ch].pedal = 0;
    s->ch[ch].rpn_msb = s->ch[ch].rpn_lsb = 127;
    s->ch[ch].bend_range = 2.0f;
    s->ch[ch].gain_smooth = ms_channel_target_gain(&s->ch[ch]);
    ms_channel_pan(&s->ch[ch], &s->ch[ch].pan_l, &s->ch[ch].pan_r);
  }
  return s;
}

void midi_synth_destroy(struct midi_synth *s) {
  free(s);
}

static void ms_note_on(struct midi_synth *s, int ch, int note, int vel) {
  /* A repeated note fades its previous voice out in a few ms rather than
   * resetting it mid-cycle, which would click. */
  if (ch != MS_DRUM_CH) {
    for (int i = 0; i < MS_MAX_VOICES; ++i) {
      struct ms_voice *o = &s->voices[i];
      if (o->active && o->channel == ch && o->note == note)
        ms_fast_release(s, o, 0.005f);
    }
  }
  struct ms_voice *v = ms_alloc_voice(s);
  ms_kill_voice(s, v); /* stolen voice */
  memset(v, 0, sizeof(*v));
  v->active = 1;
  v->channel = (unsigned char)ch;
  v->note = (unsigned char)note;
  v->stage = ENV_ATTACK;
  v->age = ++s->tick;
  v->velocity = (float)vel * (1.0f / 127.0f);
  v->env = 0.0f;
  v->fenv = 1.0f;

  if (ch == MS_DRUM_CH) {
    ms_init_drum(v, note);
    if (v->choke_group) {
      for (int i = 0; i < MS_MAX_VOICES; ++i) {
        struct ms_voice *o = &s->voices[i];
        if (o != v && o->active && o->channel == MS_DRUM_CH &&
            o->choke_group == v->choke_group)
          ms_fast_release(s, o, 0.015f);
      }
    }
  } else {
    v->patch = ms_gm_patch(s->ch[ch].program);
    v->base_freq = 440.0f * exp2f((float)(note - 69) * (1.0f / 12.0f));
  }
  v->attack_inc =
      s->inv_sr / (v->patch.attack_s > 0.001f ? v->patch.attack_s : 0.001f);
  v->decay_mul = expf(-s->inv_sr /
                      (v->patch.decay_s > 0.005f ? v->patch.decay_s : 0.005f));
  v->rel_mul = expf(
      -s->inv_sr / (v->patch.release_s > 0.005f ? v->patch.release_s : 0.005f));
  v->fdecay_mul = v->patch.filter_decay_s > 0.0f
                      ? expf(-s->inv_sr / v->patch.filter_decay_s)
                      : 1.0f;
  v->detune_mul = v->patch.detune > 0
                      ? exp2f((float)v->patch.detune * (1.0f / 1200.0f))
                      : 1.0f;
}

static void ms_note_off(struct midi_synth *s, int ch, int note) {
  if (ch == MS_DRUM_CH)
    return; /* drums play out their natural decay */
  for (int i = 0; i < MS_MAX_VOICES; ++i) {
    struct ms_voice *v = &s->voices[i];
    if (v->active && v->channel == ch && v->note == note &&
        v->stage != ENV_RELEASE) {
      if (s->ch[ch].pedal)
        v->held_by_pedal = 1;
      else
        v->stage = ENV_RELEASE;
    }
  }
}

/* A note-off for every note on the channel: the sustain pedal still holds
 * melodic notes, while drums (which ignore note-off) stop quickly. */
static void ms_all_notes_off(struct midi_synth *s, int ch) {
  for (int i = 0; i < MS_MAX_VOICES; ++i) {
    struct ms_voice *v = &s->voices[i];
    if (!v->active || v->channel != ch || v->stage == ENV_RELEASE)
      continue;
    if (ch == MS_DRUM_CH)
      v->stage = ENV_RELEASE;
    else if (s->ch[ch].pedal)
      v->held_by_pedal = 1;
    else
      v->stage = ENV_RELEASE;
  }
}

void midi_synth_message(struct midi_synth *s, unsigned status, unsigned value) {
  int ch = (int)(status & 15u);
  int a = (int)(value & 127u);
  int b = (int)((value >> 8) & 127u);
  switch (status & 0xf0u) {
    case 0x80:
      ms_note_off(s, ch, a);
      break;
    case 0x90:
      if (b > 0)
        ms_note_on(s, ch, a, b);
      else
        ms_note_off(s, ch, a);
      break;
    case 0xc0:
      if (ch != MS_DRUM_CH)
        s->ch[ch].program = (unsigned char)a;
      break;
    case 0xe0: {
      s->ch[ch].bend = ((b << 7) | a) - 8192;
      break;
    }
    case 0xb0:
      switch (a) {
        case 1:
          s->ch[ch].mod = (unsigned char)b;
          break;
        case 7:
          s->ch[ch].volume = (unsigned char)b;
          break;
        case 10:
          s->ch[ch].pan = (unsigned char)b; /* voices follow via smoothing */
          break;
        case 11:
          s->ch[ch].expression = (unsigned char)b;
          break;
        case 64:
          if (b >= 64)
            s->ch[ch].pedal = 1;
          else
            ms_pedal_up(s, ch);
          break;
        case 74:
          s->ch[ch].brightness = (unsigned char)b;
          break;
        case 120: /* All Sound Off */
          for (int i = 0; i < MS_MAX_VOICES; ++i) {
            if (s->voices[i].channel == ch)
              ms_kill_voice(s, &s->voices[i]);
          }
          break;
        case 6:  /* Data Entry MSB */
        case 38: /* Data Entry LSB */
          if (s->ch[ch].rpn_msb == 0 && s->ch[ch].rpn_lsb == 0) { /* RPN 0 */
            float semis = floorf(s->ch[ch].bend_range);
            float cents = s->ch[ch].bend_range - semis;
            if (a == 6)
              semis = (float)b; /* a new MSB keeps the cents */
            else
              cents = (float)b * 0.01f;
            s->ch[ch].bend_range = semis + cents;
          }
          break;
        case 98: /* NRPN select: data entry no longer addresses an RPN */
        case 99:
          s->ch[ch].rpn_msb = s->ch[ch].rpn_lsb = 127;
          break;
        case 100:
          s->ch[ch].rpn_lsb = (unsigned char)b;
          break;
        case 101:
          s->ch[ch].rpn_msb = (unsigned char)b;
          break;
        case 121: /* Reset All Controllers (RP-015: not volume, pan, CC70-79 or
                     RPN values) */
          s->ch[ch].expression = 127;
          s->ch[ch].mod = 0;
          s->ch[ch].bend = 0;
          s->ch[ch].rpn_msb = s->ch[ch].rpn_lsb = 127;
          ms_pedal_up(s, ch); /* releases notes the pedal was holding */
          break;
        case 123: /* All Notes Off */
        case 124: /* Omni Off, Omni On, Mono On and Poly On imply All Notes Off
                   */
        case 125:
        case 126:
        case 127:
          ms_all_notes_off(s, ch);
          break;
      }
      break;
  }
}

static float ms_step_drum(struct midi_synth *s, struct ms_voice *v) {
  float dt_s = s->inv_sr;
  v->drum_t += dt_s;
  float noise = ms_rand_f32(&s->rng) * s->noise_gain;
  /* 1-pole highpass (~2.7 kHz) for crisp hats & cymbals. */
  float hp = s->hp_a * (v->hp_prev_y + noise - v->hp_prev_x);
  v->hp_prev_x = noise;
  v->hp_prev_y = hp;

  float out = 0.0f;
  switch (v->drum_kind) {
    case DRUM_KICK: {
      float f = v->drum_f1 + (v->drum_f0 - v->drum_f1) * v->fenv;
      v->phase += f * dt_s;
      if (v->phase >= 1.0f)
        v->phase -= 1.0f;
      float body = sinf(MS_TAU * v->phase);
      float click = noise * v->fenv * v->fenv * 0.25f;
      out = body + click;
      break;
    }
    case DRUM_SNARE: {
      float f = v->drum_f1 + (v->drum_f0 - v->drum_f1) * v->fenv;
      v->phase += f * dt_s;
      if (v->phase >= 1.0f)
        v->phase -= 1.0f;
      float body = sinf(MS_TAU * v->phase) * (0.45f * v->fenv + 0.15f);
      float wires = (0.65f * hp + 0.35f * noise) * 0.65f;
      out = body + wires;
      break;
    }
    case DRUM_CLAP: {
      float burst = 1.0f;
      if (v->drum_t < 0.030f) {
        float m = fmodf(v->drum_t, 0.010f);
        burst = m < 0.004f ? 1.2f : 0.25f;
      }
      out = (0.7f * hp + 0.3f * noise) * burst * 0.85f;
      break;
    }
    case DRUM_RIM: {
      v->phase += v->drum_f0 * dt_s;
      if (v->phase >= 1.0f)
        v->phase -= 1.0f;
      out = 0.65f * ms_tri(v->phase) + 0.35f * hp;
      break;
    }
    case DRUM_TOM: {
      float f = v->drum_f1 + (v->drum_f0 - v->drum_f1) * v->fenv;
      v->phase += f * dt_s;
      if (v->phase >= 1.0f)
        v->phase -= 1.0f;
      out = sinf(MS_TAU * v->phase);
      break;
    }
    case DRUM_HAT_CLOSED:
    case DRUM_HAT_OPEN: {
      static const float hz[3] = {3217.0f, 4871.0f, 6547.0f};
      float *ph[3] = {&v->phase, &v->phase2, &v->phase3};
      float metal = 1.0f;
      for (int k = 0; k < 3; ++k) {
        if (hz[k] >= 0.45f * (float)s->sample_rate)
          continue; /* would fold back below Nyquist at low rates */
        *ph[k] += hz[k] * dt_s;
        if (*ph[k] >= 1.0f)
          *ph[k] -= 1.0f;
        metal *= *ph[k] < 0.5f ? 1.0f : -1.0f;
      }
      out = 0.72f * hp + 0.28f * metal;
      break;
    }
    case DRUM_CRASH:
    case DRUM_RIDE: {
      float f1 = v->drum_kind == DRUM_RIDE ? 2630.0f : 1970.0f;
      float f2 = v->drum_kind == DRUM_RIDE ? 3910.0f : 2963.0f;
      v->phase += f1 * dt_s;
      v->phase2 += f2 * dt_s;
      if (v->phase >= 1.0f)
        v->phase -= 1.0f;
      if (v->phase2 >= 1.0f)
        v->phase2 -= 1.0f;
      float ring = sinf(MS_TAU * v->phase + 1.4f * sinf(MS_TAU * v->phase2));
      out = 0.65f * hp + 0.35f * ring;
      break;
    }
    case DRUM_COWBELL: {
      v->phase += 540.0f * dt_s;
      v->phase2 += 800.0f * dt_s;
      if (v->phase >= 1.0f)
        v->phase -= 1.0f;
      if (v->phase2 >= 1.0f)
        v->phase2 -= 1.0f;
      out = 0.5f * ((v->phase < 0.5f ? 1.0f : -1.0f) +
                    (v->phase2 < 0.5f ? 1.0f : -1.0f));
      break;
    }
    default: /* DRUM_SHAKER */
      out = hp;
      break;
  }
  return out;
}

int midi_synth_active(const struct midi_synth *s) {
  if (s->dc_l != 0.0f || s->dc_r != 0.0f)
    return 1;
  for (int i = 0; i < MS_MAX_VOICES; ++i)
    if (s->voices[i].active)
      return 1;
  return 0;
}

void midi_synth_render(struct midi_synth *s, float *out, int frames,
                       int channels) {
  float inv_sr = s->inv_sr;
  float smooth_a = 1.0f - expf(-inv_sr / 0.004f);
  float dc_mul = expf(-inv_sr / 0.003f);
  float lfo_inc = 5.5f * inv_sr;
  float max_cut = 0.40f * (float)s->sample_rate;
  float ch_target[MS_CHANNELS], ch_bend[MS_CHANNELS], ch_cc74[MS_CHANNELS];
  float ch_pan_l[MS_CHANNELS], ch_pan_r[MS_CHANNELS];
  for (int ch = 0; ch < MS_CHANNELS; ++ch) {
    ch_target[ch] = ms_channel_target_gain(&s->ch[ch]);
    ms_channel_pan(&s->ch[ch], &ch_pan_l[ch], &ch_pan_r[ch]);
    ch_bend[ch] = s->ch[ch].bend == 0
                      ? 1.0f
                      : exp2f((float)s->ch[ch].bend * s->ch[ch].bend_range *
                              (1.0f / (8192.0f * 12.0f)));
    ch_cc74[ch] =
        s->ch[ch].brightness == 64
            ? 1.0f
            : exp2f(((float)s->ch[ch].brightness - 64.0f) * (1.0f / 32.0f));
  }

  for (int i = 0; i < frames; ++i) {
    s->lfo_phase += lfo_inc;
    if (s->lfo_phase >= 1.0f)
      s->lfo_phase -= 1.0f;
    float lfo = sinf(MS_TAU * s->lfo_phase);

    for (int ch = 0; ch < MS_CHANNELS; ++ch) {
      struct ms_channel *c = &s->ch[ch];
      c->gain_smooth = ms_smooth(c->gain_smooth, ch_target[ch], smooth_a);
      c->pan_l = ms_smooth(c->pan_l, ch_pan_l[ch], smooth_a);
      c->pan_r = ms_smooth(c->pan_r, ch_pan_r[ch], smooth_a);
    }

    float mix_l = 0.0f, mix_r = 0.0f;
    for (int vi = 0; vi < MS_MAX_VOICES; ++vi) {
      struct ms_voice *v = &s->voices[vi];
      if (!v->active)
        continue;
      const struct ms_channel *c = &s->ch[v->channel];
      const struct ms_patch *p = &v->patch;

      /* Advance amplitude envelope. */
      if (v->stage == ENV_ATTACK) {
        v->env += v->attack_inc;
        if (v->env >= 1.0f) {
          v->env = 1.0f;
          v->stage = ENV_DECAY;
        }
      } else if (v->stage == ENV_DECAY) {
        v->env = p->sustain + (v->env - p->sustain) * v->decay_mul;
        if (p->sustain <= 0.001f && v->env < 1e-4f) {
          v->active = 0;
          continue;
        }
        if (v->env <= p->sustain + 1e-4f) {
          v->env = p->sustain;
          v->stage = ENV_SUSTAIN;
        }
      } else if (v->stage == ENV_RELEASE) {
        v->env *= v->rel_mul;
        if (v->env < 1e-4f) {
          v->active = 0;
          continue;
        }
      }

      /* Advance filter / FM / pitch-sweep decay envelope. */
      v->fenv *= v->fdecay_mul;
      if (v->fenv < 1e-6f)
        v->fenv = 0.0f; /* a long-held note would otherwise sit in denormals */

      float sig;
      if (p->wave == WAVE_DRUM) {
        sig = ms_step_drum(s, v);
      } else {
        float freq = v->base_freq * ch_bend[v->channel];
        if (c->mod) {
          freq *= 1.0f + ((float)c->mod * (0.0204f / 127.0f)) * lfo;
        }
        float dt = freq * inv_sr;
        if (dt > 0.45f)
          dt = 0.45f;
        v->phase += dt;
        if (v->phase >= 1.0f)
          v->phase -= 1.0f;

        switch (p->wave) {
          case WAVE_SINE:
            sig = sinf(MS_TAU * v->phase);
            break;
          case WAVE_TRI:
            sig = ms_tri(v->phase);
            break;
          case WAVE_SQUARE:
            sig = ms_square(v->phase, dt);
            break;
          case WAVE_ORGAN: {
            float p2 = v->phase * 2.0f;
            p2 -= floorf(p2);
            float p3 = v->phase * 3.0f;
            p3 -= floorf(p3);
            sig = 0.55f * sinf(MS_TAU * v->phase) + 0.30f * sinf(MS_TAU * p2) +
                  0.15f * sinf(MS_TAU * p3);
            break;
          }
          case WAVE_FM: {
            float dt2 = dt * p->fm_ratio;
            if (dt2 > 0.45f)
              dt2 = 0.45f;
            v->phase2 += dt2;
            if (v->phase2 >= 1.0f)
              v->phase2 -= 1.0f;
            float mod = sinf(MS_TAU * v->phase2) *
                        (p->fm_index * (0.15f + 0.85f * v->fenv) * v->velocity);
            sig = sinf(MS_TAU * v->phase + mod);
            break;
          }
          default: /* WAVE_SAW */
            sig = ms_saw(v->phase, dt);
            break;
        }

        /* Detuned twin of the basic waves, on its own phase (phase2 is the FM
         * modulator's); FM and organ patches have no twin. */
        if (p->detune > 0 && p->wave <= WAVE_SAW) {
          float dt2 = dt * v->detune_mul;
          if (dt2 > 0.45f)
            dt2 = 0.45f;
          v->phase3 += dt2;
          if (v->phase3 >= 1.0f)
            v->phase3 -= 1.0f;
          float sig2 = p->wave == WAVE_SQUARE ? ms_square(v->phase3, dt2)
                       : p->wave == WAVE_TRI  ? ms_tri(v->phase3)
                       : p->wave == WAVE_SINE ? sinf(MS_TAU * v->phase3)
                                              : ms_saw(v->phase3, dt2);
          sig = 0.55f * sig + 0.45f * sig2;
        }

        if (p->drive > 1.0f) {
          sig = tanhf(sig * p->drive) / tanhf(p->drive);
        }

        /* Unconditionally stable 2-pole TPT SVF lowpass (tracks key, velocity,
         * env, CC74). */
        float cut_mult = (p->cutoff_mult + p->filter_env * v->fenv *
                                               (0.4f + 0.6f * v->velocity)) *
                         ch_cc74[v->channel];
        float cut = ms_clampf(freq * cut_mult, 80.0f, max_cut);
        float w = M_PIf * cut * inv_sr;
        /* Pade approximation of tan(w) accurate to <1% for w <= 0.40*pi. */
        float w2 = w * w;
        float g = w * (15.0f - w2) / (15.0f - 6.0f * w2);
        float k = p->resonance > 0.5f ? p->resonance : 1.0f;
        float a1 = 1.0f / (1.0f + g * (g + k));
        float a2 = g * a1;
        float a3 = g * a2;
        float v3 = sig - v->svf_ic2;
        float v1 = a1 * v->svf_ic1 + a2 * v3;
        float v2 = v->svf_ic2 + a2 * v->svf_ic1 + a3 * v3;
        v->svf_ic1 = 2.0f * v1 - v->svf_ic1;
        v->svf_ic2 = 2.0f * v2 - v->svf_ic2;
        sig = v2;
      }

      /* Squared velocity is the DLS default (40 log10) loudness curve; timbre
       * (FM index, filter envelope) keeps linear velocity. */
      float amp = v->env * v->velocity * v->velocity * c->gain_smooth *
                  p->gain * MS_VOICE_GAIN;
      v->out_l = sig * amp * c->pan_l;
      v->out_r = sig * amp * c->pan_r;
      mix_l += v->out_l;
      mix_r += v->out_r;
    }

    mix_l += s->dc_l;
    mix_r += s->dc_r;
    s->dc_l = fabsf(s->dc_l) > 1e-6f ? s->dc_l * dc_mul : 0.0f;
    s->dc_r = fabsf(s->dc_r) > 1e-6f ? s->dc_r * dc_mul : 0.0f;

    mix_l = ms_softclip(mix_l);
    mix_r = ms_softclip(mix_r);
    if (channels == 1) {
      out[i] = 0.5f * (mix_l + mix_r);
    } else {
      float *dst = out + i * channels;
      dst[0] = mix_l;
      dst[1] = mix_r;
      for (int c = 2; c < channels; ++c)
        dst[c] = 0.0f;
    }
  }
}
