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
#include "dsp/midi/smf.h"
#include "libc/calls/calls.h"
#include "libc/limits.h"
#include "libc/mem/alg.h"
#include "libc/mem/mem.h"
#include "libc/stdio/stdio.h"
#include "libc/str/str.h"

/**
 * @fileoverview Standard MIDI File reader for playback.
 *
 * Formats 0 and 1 are merged into one timeline with tempo changes or
 * SMPTE timing applied. Damage common in real files is tolerated.
 */

/* Each event of 2 or more bytes becomes a 32-byte message, so this bounds
 * the event list at about 256 MiB. Real songs are well under 1 MiB. */
#define SMF_MAX_BYTES (16 << 20)

static unsigned smf_u16(const unsigned char *p) {
  return (unsigned)p[0] << 8 | p[1];
}

static uint32_t smf_u32(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 |
         p[3];
}

static int smf_vlq(const unsigned char *p, size_t n, size_t *pos,
                   uint64_t *out) {
  uint64_t v = 0;
  for (int i = 0; i < 4; ++i) {
    if (*pos >= n)
      return 0;
    unsigned char b = p[(*pos)++];
    v = v << 7 | (b & 0x7f);
    if (!(b & 0x80)) {
      *out = v;
      return 1;
    }
  }
  return 0;
}

static int smf_cmp(const void *left, const void *right) {
  const struct midi_message *a = left, *b = right;
  if (a->tick != b->tick)
    return a->tick < b->tick ? -1 : 1;
  return (a->order > b->order) - (a->order < b->order);
}

/* Reads one track's events. Like common players it accepts what real files
 * do: running status kept across meta and SysEx events, a track that ends
 * without an end-of-track event, and a track cut short mid-event (the events
 * before the cut are kept). Returns 0 only for bytes no file may contain, or
 * when memory runs out. */
static int smf_track(const unsigned char *d, size_t len,
                     struct midi_message **list, size_t *count,
                     size_t *capacity) {
  uint64_t tick = 0;
  unsigned running = 0;
  for (size_t pos = 0; pos < len;) {
    uint64_t delta, size;
    if (!smf_vlq(d, len, &pos, &delta))
      return pos == len; /* cut short */
    if (pos == len)
      return 1;
    tick += delta;
    unsigned status = d[pos], value = 0;
    if (status & 0x80) {
      ++pos;
      if (status < 0xf0)
        running = status;
    } else if (!(status = running)) {
      return 0; /* data byte with no status to run on */
    }
    if (status == 0xff || status == 0xf0 || status == 0xf7) {
      int meta = -1;
      if (status == 0xff) {
        if (pos == len)
          return 1;
        meta = d[pos++];
      }
      if (!smf_vlq(d, len, &pos, &size))
        return pos == len;
      if (size > len - pos)
        return 1;
      if (meta == 0x51 && size == 3)
        value = (unsigned)d[pos] << 16 | d[pos + 1] << 8 | d[pos + 2];
      pos += size;
      if (meta == 0x2f)
        status = 0x2f;
      else if (meta == 0x51 && value)
        status = 0x51;
      else
        continue; /* other meta, SysEx, or an unusable tempo */
    } else {
      if (status >= 0xf0)
        return 0;
      if (pos == len)
        return 1;
      if (d[pos] >= 128)
        return 0;
      value = d[pos++];
      if ((status & 0xe0) != 0xc0) {
        if (pos == len)
          return 1;
        if (d[pos] >= 128)
          return 0;
        value |= d[pos++] << 8;
      }
    }
    if (*count == *capacity) {
      if (*capacity > SIZE_MAX / sizeof(**list) / 2)
        return 0;
      size_t next = *capacity ? *capacity * 2 : 64;
      void *p = realloc(*list, next * sizeof(**list));
      if (!p)
        return 0;
      *list = p;
      *capacity = next;
    }
    (*list)[*count] = (struct midi_message){tick, *count, 0, status, value};
    ++*count;
    if (status == 0x2f)
      return 1;
  }
  return 1; /* no end-of-track event */
}

/**
 * Reads Standard MIDI File as one timeline of messages.
 *
 * Formats 0 and 1 are supported, with tempo changes or SMPTE timing. A
 * file holding fewer tracks than its header declares, or whose last chunk
 * is cut short, yields what it has. Tempo (0x51) and end-of-track (0x2f)
 * events are kept so callers can follow the file's own timing.
 *
 * @param path is the file to read, of at most 16 MiB
 * @param out receives array sorted by time, which caller must free()
 * @param count receives number of messages in `out`
 * @return 1 on success, or 0 if file is missing, malformed, or too large
 */
int midi_read_messages(const char *path, struct midi_message **out,
                       size_t *count) {
  *out = NULL;
  *count = 0;
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  unsigned char *data = NULL;
  struct midi_message *list = NULL;
  size_t used = 0, capacity = 0;
  int ok = 0;
  if (fseek(f, 0, SEEK_END))
    goto done;
  long length = ftell(f);
  if (length < 14 || length > SMF_MAX_BYTES || fseek(f, 0, SEEK_SET))
    goto done;
  data = malloc(length);
  if (!data || fread(data, 1, length, f) != (size_t)length)
    goto done;
  uint32_t header = smf_u32(data + 4);
  unsigned format = smf_u16(data + 8), tracks = smf_u16(data + 10);
  unsigned division = smf_u16(data + 12);
  if (memcmp(data, "MThd", 4) || header < 6 || header > (size_t)length - 8 ||
      format > 1 || !tracks || (!format && tracks != 1) || !division)
    goto done;
  double seconds_per_tick = 0.5 / division;
  if (division & 0x8000) {
    int fps = 256 - (division >> 8), subframes = division & 255;
    if (!subframes || (fps != 24 && fps != 25 && fps != 29 && fps != 30))
      goto done;
    seconds_per_tick = 1.0 / ((fps == 29 ? 30000.0 / 1001 : fps) * subframes);
  }
  size_t pos = 8 + (size_t)header;
  unsigned found = 0;
  while (found < tracks && (size_t)length - pos >= 8) {
    size_t size = smf_u32(data + pos + 4);
    if (size > (size_t)length - pos - 8)
      size = (size_t)length - pos - 8;
    if (!memcmp(data + pos, "MTrk", 4)) {
      if (!smf_track(data + pos + 8, size, &list, &used, &capacity))
        goto done;
      ++found;
    }
    pos += 8 + size;
  }
  if (!found)
    goto done;
  if (used)
    qsort(list, used, sizeof(*list), smf_cmp);
  uint64_t previous = 0;
  double time = 0;
  for (size_t i = 0; i < used; ++i) {
    time += (list[i].tick - previous) * seconds_per_tick;
    list[i].seconds = time;
    previous = list[i].tick;
    if (list[i].status == 0x51 && !(division & 0x8000))
      seconds_per_tick = list[i].value * 1e-6 / division;
  }
  *out = list;
  *count = used;
  ok = 1;
done:
  if (!ok)
    free(list);
  free(data);
  fclose(f);
  return ok;
}
