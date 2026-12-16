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
#include "libc/mem/mem.h"
#include "libc/str/unicode.h"

static void reverse(wchar_t *s, size_t i, size_t j) {
  while (i + 1 < j) {
    wchar_t t = s[i];
    s[i++] = s[--j];
    s[j] = t;
  }
}

// returns end of the user-perceived character starting at i
static size_t cluster(const wchar_t *s, size_t i, size_t n,
                      const unsigned char *levels) {
  size_t j = i + 1;
  for (; j < n && levels[j] == levels[i]; ++j) {
    if (!wcwidth(s[j]) && wcbidi(s[j]) < kBidiLRE)
      continue;  // combining mark
    if (0x1f3fb <= s[j] && s[j] <= 0x1f3ff)
      continue;  // emoji skin tone
    if (s[j - 1] == 0x200d && wcbidi(s[j]) == kBidiON)
      continue;  // emoji joined to previous one
    break;
  }
  return j;
}

/**
 * Puts line of text in the order it's displayed, from left to right.
 *
 * This lets programs display languages like Hebrew on terminals that
 * don't support bidirectional text. For example, if uppercase letters
 * were Hebrew, then `SHALOM (OLAM) 42` would become `42 (MALO) MOLAHS`,
 * since brackets get mirrored and numbers don't get reversed. Combining marks
 * remain after the letter they belong to, as terminals require. Text that's
 * entirely left-to-right is unchanged.
 *
 * Text should be broken into lines before calling this function. The
 * lines of a paragraph should all be passed the same `base`, which can
 * be had by calling wcsdir() on the paragraph.
 *
 * @param s is a line of text in the order it's read, modified in place
 * @param n is number of characters in `s`
 * @param base is 0 if the paragraph is left-to-right, 1 if right-to-left
 *     or -1 to have that be detected using wcsdir()
 * @return direction of paragraph (0 or 1) or -1 w/ errno, in which case
 *     `s` isn't modified
 * @raise EOVERFLOW if `n` is too large
 * @raise ENOMEM if out of memory
 */
int wcsbidi(wchar_t *s, size_t n, int base) {
  unsigned char *levels;
  if (!(levels = malloc(n + !n)))
    return -1;
  if ((base = wcsbidilevels(s, n, base, levels)) != -1) {

    // rules L3 and L4: odd levels get reversed an odd number of times, so
    // reverse each cluster beforehand, so it'll end up the right way round
    int highest = 0;
    for (size_t j, i = 0; i < n; i = j) {
      j = i + 1;
      if (levels[i] > highest)
        highest = levels[i];
      if (levels[i] & 1) {
        j = cluster(s, i, n, levels);
        s[i] = wcmirror(s[i]);
        reverse(s, i, j);
      }
    }

    // rule L2: levels are unaffected by reversal, since every reversed
    // run is contiguous, and each lower run wholly contains higher ones
    for (int level = highest; level > 0; --level) {
      for (size_t j, i = 0; i < n; i = j) {
        for (j = i; j < n && levels[j] >= level;)
          ++j;
        reverse(s, i, j);
        j += j == i;
      }
    }
  }
  free(levels);
  return base;
}
