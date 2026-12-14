/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2025 Justine Alexandra Roberts Tunney                              │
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
#include "dsp/audio/cosmoaudio/cosmoaudio.h"
#include "dsp/audio/describe.h"
#include "dsp/midi/midisynth.h"
#include "dsp/midi/smf.h"
#include "libc/calls/struct/sigaction.h"
#include "libc/errno.h"
#include "libc/fmt/conv.h"
#include "libc/mem/mem.h"
#include "libc/runtime/runtime.h"
#include "libc/stdio/stdio.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/sig.h"
#include "third_party/getopt/getopt.internal.h"
#include "third_party/miniaudio/miniaudio.h"

/**
 * @fileoverview audio file player
 *
 * This program provides a command line interface for playing .wav,
 * .mp3, .flac, .ogg, and Standard MIDI Files on the system speaker.
 */

volatile int gotsig;

void onsig(int sig) {
  gotsig = sig;
}

void usage(FILE *f) {
  fprintf(f, "usage: %s [-hrv] [-s 44100] [-c 2] FILE...\n",
          program_invocation_short_name);
}

static int write_frames(struct CosmoAudio *ca, const float *pcm, int n,
                        int channels) {
  while (n && !gotsig) {
    int available = 1;
    if (cosmoaudio_poll(ca, NULL, &available) < 0)
      return 0;
    int wrote = cosmoaudio_write(ca, pcm, n < available ? n : available);
    if (wrote <= 0)
      return 0;
    pcm += wrote * channels;
    n -= wrote;
  }
  return 1;
}

static int is_midi(const char *path) {
  unsigned char tag[4];
  FILE *file = fopen(path, "rb");
  if (!file)
    return 0;
  int midi = fread(tag, 1, 4, file) == 4 && !memcmp(tag, "MThd", 4);
  fclose(file);
  return midi;
}

static int render_until(struct CosmoAudio *ca, struct midi_synth *synth,
                        uint64_t frames, int channels) {
  float output[512];
  int max_frames = (int)(sizeof(output) / sizeof(*output)) / channels;
  while (frames && !gotsig) {
    int n = frames > (uint64_t)max_frames ? max_frames : (int)frames;
    midi_synth_render(synth, output, n, channels);
    if (!write_frames(ca, output, n, channels))
      return 0;
    frames -= (uint64_t)n;
  }
  return 1;
}

static int play_midi(struct CosmoAudio *ca, const char *path, int rate,
                     int channels) {
  size_t count;
  struct midi_message *events;
  if (!midi_read_messages(path, &events, &count)) {
    fprintf(stderr, "%s: invalid or unsupported Standard MIDI File\n", path);
    return 0;
  }
  struct midi_synth *synth = midi_synth_create(rate);
  int ok = 0;
  if (synth) {
    uint64_t frame = 0;
    ok = 1;
    for (size_t i = 0; i < count && ok && !gotsig; ++i) {
      double target = events[i].seconds * (double)rate;
      if (target >= 0x1p64) {
        ok = 0;
        break;
      }
      uint64_t next = (uint64_t)(target + 0.5);
      if (next > frame) {
        ok = render_until(ca, synth, next - frame, channels);
        frame = next;
      }
      if (events[i].status & 0x80)  // tempo and end-of-track only mark time
        midi_synth_message(synth, events[i].status, events[i].value);
    }
    if (ok && !gotsig) {
      // let every release ring out: pedal up, then All Notes Off
      for (int ch = 0; ch < 16; ++ch) {
        midi_synth_message(synth, 0xb0u | (unsigned)ch, 64u);
        midi_synth_message(synth, 0xb0u | (unsigned)ch, 123u);
      }
      while (ok && !gotsig && midi_synth_active(synth))
        ok = render_until(ca, synth, (uint64_t)(rate / 100), channels);
    }
    midi_synth_destroy(synth);
  } else {
    if (rate < 8000 || rate > 384000)
      fprintf(stderr,
              "%s: MIDI playback needs a sampling rate from 8000 to 384000\n",
              path);
    else
      fprintf(stderr, "%s: out of memory\n", path);
    free(events);
    return 0;
  }
  free(events);
  if (!ok)
    fprintf(stderr, "%s: MIDI playback failed\n", path);
  return ok;
}

int main(int argc, char *argv[]) {

  // parse flags
  int opt;
  int flag_repeat = 0;
  int flag_verbose = 0;
  int flag_channels = 2;
  int flag_samprate = 44100;
  while ((opt = getopt(argc, argv, "hrvc:s:")) != -1) {
    switch (opt) {
      case 'c':
        flag_channels = atoi(optarg);
        if (flag_channels < 1 || flag_channels > MA_MAX_CHANNELS) {
          fprintf(stderr, "error: invalid channel count\n");
          exit(1);
        }
        break;
      case 's':
        flag_samprate = atoi(optarg);
        if (flag_samprate < 1) {
          fprintf(stderr, "error: invalid sampling rate\n");
          exit(1);
        }
        break;
      case 'v':
        ++flag_verbose;
        break;
      case 'r':
        ++flag_repeat;
        break;
      case 'h':
        usage(stdout);
        exit(0);
      default:
        usage(stderr);
        exit(1);
    }
  }

  // open speaker
  if (optind == argc) {
    usage(stderr);
    return 1;
  }
  int status;
  struct CosmoAudio *ca;
  struct CosmoAudioOpenOptions cao = {0};
  cao.sizeofThis = sizeof(struct CosmoAudioOpenOptions);
  cao.deviceType = kCosmoAudioDeviceTypePlayback;
  cao.sampleRate = flag_samprate;
  cao.debugLog = flag_verbose > 1;
  cao.channels = flag_channels;
  status = cosmoaudio_open(&ca, &cao);
  if (status != COSMOAUDIO_SUCCESS) {
    char sbuf[64];
    fprintf(stderr, "failed to open speaker: %s\n",
            cosmoaudio_describe_status(sbuf, 64, status));
    exit(1);
  }

  // intercept ctrl-c
  signal(SIGINT, onsig);

  // play files
  int exit_code = 0;
  do {
    for (int arg = optind; arg < argc; ++arg) {
      const char *fname = argv[arg];

      if (flag_verbose)
        fprintf(stderr, "playing %s\n", fname);

      if (gotsig)
        goto exit;
      if (is_midi(fname)) {
        if (!play_midi(ca, fname, flag_samprate, flag_channels)) {
          exit_code = 1;
          goto exit;
        }
        continue;
      }

      // create decoder
      ma_decoder_config decoderConfig =
          ma_decoder_config_init(ma_format_f32, flag_channels, flag_samprate);
      decoderConfig.resampling.algorithm = ma_resample_algorithm_linear;
      decoderConfig.resampling.linear.lpfOrder = 8;

      // open input file
      ma_decoder decoder;
      ma_result rc = ma_decoder_init_file(fname, &decoderConfig, &decoder);
      if (rc != MA_SUCCESS) {
        fprintf(stderr,
                "%s: failed to open audio file: %s (we support "
                "wav, mp3, flac, ogg, and midi)\n",
                fname, ma_result_description(rc));
        exit_code = 1;
        goto exit;
      }

      // decode audio and transfer to speaker
      while (!gotsig) {
        float buf[512];
        ma_uint64 got = 0;
        ma_uint64 max = sizeof(buf) / sizeof(*buf) / flag_channels;
        ma_decoder_read_pcm_frames(&decoder, buf, max, &got);
        if (!got)
          break;
        if (!write_frames(ca, buf, got, flag_channels)) {
          fprintf(stderr, "%s: audio output failed\n", fname);
          exit_code = 1;
          break;
        }
      }

      // cleanup
      ma_decoder_uninit(&decoder);
      if (exit_code)
        goto exit;
    }
  } while (!gotsig && flag_repeat);

  // we're done
exit:
  cosmoaudio_flush(ca);
  cosmoaudio_close(ca);
  exit(exit_code);
}
