/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Justin Alexander Roberts Tunney                               │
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
#include "libc/str/unicode.h"

/**
 * Determines direction of text from its first strong character.
 *
 * Characters inside directional isolates are ignored. This implements
 * rules P2 and P3 of the Unicode Bidirectional Algorithm.
 *
 * @return 0 if left-to-right, 1 if right-to-left, or -1 if there aren't
 *     any strong characters (e.g. only digits and punctuation)
 */
int wcsdir(const wchar_t *s, size_t n) {
  size_t depth = 0;
  for (size_t i = 0; i < n; ++i) {
    switch (wcbidi(s[i])) {
      case kBidiL:
        if (!depth)
          return 0;
        break;
      case kBidiR:
      case kBidiAL:
        if (!depth)
          return 1;
        break;
      case kBidiLRI:
      case kBidiRLI:
      case kBidiFSI:
        ++depth;
        break;
      case kBidiPDI:
        if (depth)
          --depth;
        break;
      case kBidiB:
        return -1;
      default:
        break;
    }
  }
  return -1;
}
