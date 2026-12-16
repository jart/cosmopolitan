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
#include "libc/errno.h"
#include "libc/limits.h"
#include "libc/mem/mem.h"
#include "libc/str/str.h"
#include "libc/str/unicode.h"

/**
 * @fileoverview Unicode Bidirectional Algorithm (UAX #9)
 *
 * The comments name the rules in https://www.unicode.org/reports/tr9/
 * which is needed to make sense of this code.
 */

#define MAX_DEPTH    125
#define MAX_BRACKETS 63

struct Bidi {
  const wchar_t *s;
  unsigned char *type;   // current class of each character
  unsigned char *level;  // explicit level of each character
  int *link;             // see resolve_explicit() and resolve_brackets()
  int *seq;              // indices of characters in isolating run sequence
  int n;
  int base;
};

static bool is_isolate_initiator(wchar_t c) {
  return 0x2066 <= c && c <= 0x2068;
}

// returns number of characters up to the pdi matching an isolate
static int isolate_length(const wchar_t *s, int n) {
  int i, depth = 1;
  for (i = 0; i < n; ++i) {
    if (is_isolate_initiator(s[i])) {
      ++depth;
    } else if (s[i] == 0x2069) {
      if (!--depth)
        break;
    } else if (wcbidi(s[i]) == kBidiB) {
      break;
    }
  }
  return i;
}

// rules X1 through X8
//
// characters that rule X9 removes get the type BN. each isolate that
// opened a new level has its link set to the index of its matching pdi
static void resolve_explicit(struct Bidi *b) {
  struct {
    unsigned char level;
    unsigned char override;  // kBidiON if there isn't one
    int isolate;             // index of isolate initiator or -1
  } stack[MAX_DEPTH + 2];
  int sp = 0;
  int valid_isolates = 0;
  int overflow_isolates = 0;
  int overflow_embeddings = 0;
  stack[0].level = b->base;
  stack[0].override = kBidiON;
  stack[0].isolate = -1;
  for (int i = 0; i < b->n; ++i) {
    int type = wcbidi(b->s[i]);
    int rtl = 0;
    int isolate = 0;
    int override = kBidiON;
    b->link[i] = 0;
    switch (type) {
      case kBidiRLO:
        rtl = 1;
        override = kBidiR;
        break;
      case kBidiLRO:
        override = kBidiL;
        break;
      case kBidiRLE:
        rtl = 1;
        break;
      case kBidiLRE:
        break;
      case kBidiRLI:
        rtl = 1;
        isolate = 1;
        break;
      case kBidiLRI:
        isolate = 1;
        break;
      case kBidiFSI:
        isolate = 1;
        if (!overflow_isolates && !overflow_embeddings)
          rtl = wcsdir(b->s + i + 1,
                       isolate_length(b->s + i + 1, b->n - i - 1)) == 1;
        break;
      case kBidiPDI:
        if (overflow_isolates) {
          --overflow_isolates;
        } else if (valid_isolates) {
          overflow_embeddings = 0;
          while (stack[sp].isolate < 0)
            --sp;
          b->link[stack[sp].isolate] = i;
          --sp;
          --valid_isolates;
        }
        b->level[i] = stack[sp].level;
        b->type[i] = stack[sp].override;
        continue;
      case kBidiPDF:
        b->level[i] = stack[sp].level;
        b->type[i] = kBidiBN;
        if (overflow_isolates) {
          // do nothing
        } else if (overflow_embeddings) {
          --overflow_embeddings;
        } else if (sp && stack[sp].isolate < 0) {
          --sp;
        }
        continue;
      case kBidiB:
        sp = 0;
        valid_isolates = 0;
        overflow_isolates = 0;
        overflow_embeddings = 0;
        b->level[i] = b->base;
        b->type[i] = kBidiB;
        continue;
      default:
        b->level[i] = stack[sp].level;
        if (type != kBidiBN && stack[sp].override != kBidiON)
          type = stack[sp].override;
        b->type[i] = type;
        continue;
    }
    // handle characters that open a new level
    b->level[i] = stack[sp].level;
    b->type[i] = isolate ? stack[sp].override : kBidiBN;
    int level = stack[sp].level;
    level = rtl ? (level + 1) | 1 : (level + 2) & ~1;
    if (level <= MAX_DEPTH && !overflow_isolates && !overflow_embeddings) {
      ++sp;
      stack[sp].level = level;
      stack[sp].override = override;
      stack[sp].isolate = isolate ? i : -1;
      valid_isolates += isolate;
    } else if (isolate) {
      ++overflow_isolates;
    } else if (!overflow_isolates) {
      ++overflow_embeddings;
    }
  }
}

// rules W1 through W7
static void resolve_weak(struct Bidi *b, int m, int sos) {
  unsigned char *t = b->type;
  int *q = b->seq;
  int prev = sos;
  int strong = sos;
  for (int k = 0; k < m; ++k) {
    int c = t[q[k]];
    if (c == kBidiNSM)
      c = prev;  // W1
    prev = c;
    if (c == kBidiL || c == kBidiR || c == kBidiAL)
      strong = c;
    if (c == kBidiEN && strong == kBidiAL)
      c = kBidiAN;  // W2
    if (c == kBidiAL)
      c = kBidiR;  // W3
    t[q[k]] = c;
  }
  for (int k = 1; k + 1 < m; ++k) {
    int c = t[q[k]];
    int p = t[q[k - 1]];
    if ((c == kBidiES || c == kBidiCS) && p == t[q[k + 1]])
      if (p == kBidiEN || (p == kBidiAN && c == kBidiCS))
        t[q[k]] = p;  // W4
  }
  strong = sos;
  for (int k = 0; k < m; ++k) {
    int c = t[q[k]];
    if (c == kBidiET) {
      int e = k;
      while (e < m && t[q[e]] == kBidiET)
        ++e;
      if ((k && b->link[q[k]] == -2) || (e < m && t[q[e]] == kBidiEN)) {
        c = kBidiEN;  // W5
      } else {
        c = kBidiON;  // W6
      }
      for (int j = k; j < e; ++j)
        t[q[j]] = c;
    } else if (c == kBidiES || c == kBidiCS) {
      c = kBidiON;  // W6
    }
    if (c == kBidiL || c == kBidiR)
      strong = c;
    // let terminators after this know it was a number, since W7 hides it
    if (c == kBidiEN && k + 1 < m)
      b->link[q[k + 1]] = -2;
    if (c == kBidiEN && strong == kBidiL)
      c = kBidiL;  // W7
    t[q[k]] = c;
  }
}

// returns direction neutrals see, where numbers count as right-to-left
static int get_strong(int type) {
  switch (type) {
    case kBidiL:
      return kBidiL;
    case kBidiR:
    case kBidiEN:
    case kBidiAN:
      return kBidiR;
    default:
      return -1;
  }
}

static void set_bracket(struct Bidi *b, int m, int k, int dir) {
  b->type[b->seq[k]] = dir;
  while (++k < m && b->type[b->seq[k]] == kBidiON &&
         wcbidi(b->s[b->seq[k]]) == kBidiNSM)
    b->type[b->seq[k]] = dir;
}

// rule N0
static void resolve_brackets(struct Bidi *b, int m, int sos, int embed) {
  struct {
    int id;
    int k;
  } stack[MAX_BRACKETS];
  int sp = 0;
  int pairs = 0;
  unsigned char *t = b->type;
  int *q = b->seq;

  // find pairs, storing where each one closes in the opening one's link
  // as a number below -1, since links need to stay negative once visited
  for (int k = 0; k < m; ++k)
    b->link[q[k]] = -1;
  for (int k = 0; k < m; ++k) {
    int id;
    if (t[q[k]] != kBidiON || !(id = __wcbracket(b->s[q[k]])))
      continue;
    if (id > 0) {
      if (sp == MAX_BRACKETS)
        return;
      stack[sp].id = id;
      stack[sp++].k = k;
    } else {
      for (int j = sp; j--;) {
        if (stack[j].id == -id) {
          b->link[q[stack[j].k]] = -2 - k;
          sp = j;
          ++pairs;
          break;
        }
      }
    }
  }
  if (!pairs)
    return;

  // resolve pairs in order of their opening bracket
  int before = sos;
  for (int k = 0; k < m; ++k) {
    int close = -2 - b->link[q[k]];
    if (close > 0) {
      int dir = -1;
      for (int j = k + 1; j < close; ++j) {
        int d = get_strong(t[q[j]]);
        if (d != -1)
          dir = d;
        if (d == embed)
          break;
      }
      if (dir != -1) {
        if (dir != embed)
          dir = before == dir ? dir : embed;
        set_bracket(b, m, k, dir);
        set_bracket(b, m, close, dir);
      }
    }
    int d = get_strong(t[q[k]]);
    if (d != -1)
      before = d;
  }
}

// rules N1 and N2
static void resolve_neutral(struct Bidi *b, int m, int sos, int eos,
                            int embed) {
  int before = sos;
  for (int k = 0; k < m;) {
    int d = get_strong(b->type[b->seq[k]]);
    if (d != -1) {
      before = d;
      ++k;
      continue;
    }
    int e = k;
    int after = eos;
    for (; e < m; ++e) {
      if ((d = get_strong(b->type[b->seq[e]])) != -1) {
        after = d;
        break;
      }
    }
    for (; k < e; ++k)
      b->type[b->seq[k]] = before == after ? before : embed;
  }
}

static int level_to_dir(int level) {
  return level & 1 ? kBidiR : kBidiL;
}

// rule X10
static void resolve_sequences(struct Bidi *b) {
  int before = b->base;
  for (int i = 0; i < b->n; ++i) {
    if (b->type[i] == kBidiBN)
      continue;
    int level = b->level[i];
    if (b->link[i] >= 0) {
      // sequences are found in order of their first character, therefore
      // any character that hasn't been visited yet starts a new one
      int m = 0;
      int after = b->base;
      for (int j = i;;) {
        int pdi = b->link[j];
        b->seq[m++] = j;
        b->link[j] = -1;
        if (b->type[j] == kBidiB)
          break;
        int next = j + 1;
        while (next < b->n && b->type[next] == kBidiBN)
          ++next;
        if (next < b->n && b->level[next] == level) {
          j = next;
        } else if (pdi > 0) {
          j = pdi;
        } else {
          if (next < b->n && !is_isolate_initiator(b->s[j]))
            after = b->level[next];
          break;
        }
      }
      int embed = level_to_dir(level);
      int sos = level_to_dir(before > level ? before : level);
      int eos = level_to_dir(after > level ? after : level);
      resolve_weak(b, m, sos);
      resolve_brackets(b, m, sos, embed);
      resolve_neutral(b, m, sos, eos, embed);
    }
    before = level;
  }
}

// rules I1, I2, and L1
static void resolve_implicit(struct Bidi *b) {
  int prev = b->base;
  for (int i = 0; i < b->n; ++i) {
    if (b->type[i] == kBidiBN) {
      b->level[i] = prev;
    } else if (b->level[i] & 1) {
      b->level[i] += b->type[i] != kBidiR;
    } else if (b->type[i] != kBidiL) {
      b->level[i] += b->type[i] == kBidiR ? 1 : 2;
    }
    prev = b->level[i];
  }
  bool trailing = true;
  for (int i = b->n; i--;) {
    int type = wcbidi(b->s[i]);
    if (type == kBidiB || type == kBidiS) {
      trailing = true;
    } else if (type != kBidiWS && type != kBidiBN && type < kBidiLRE) {
      trailing = false;
    }
    if (trailing)
      b->level[i] = b->base;
  }
}

/**
 * Computes embedding level of each character in line.
 *
 * Characters with an odd level are displayed right-to-left. This is the
 * Unicode Bidirectional Algorithm up to and including rule L1. It's the
 * lower-level alternative to wcsbidi(), for programs which need to know
 * where each character went, e.g. to position a cursor.
 *
 * @param s is a line of text, in the order it's read
 * @param n is number of characters in `s`
 * @param base is 0 if the paragraph is left-to-right, 1 if right-to-left
 *     or -1 to have that be detected using wcsdir()
 * @param levels receives `n` embedding levels
 * @return direction of paragraph (0 or 1) or -1 w/ errno
 * @raise EOVERFLOW if `n` is too large
 * @raise ENOMEM if out of memory
 */
int wcsbidilevels(const wchar_t *s, size_t n, int base, unsigned char *levels) {
  if (base < 0)
    base = wcsdir(s, n) == 1;
  base = !!base;

  // most text is purely left-to-right, so don't make it pay for this
  if (!base) {
    size_t i;
    for (i = 0; i < n; ++i) {
      int type = wcbidi(s[i]);
      if (type == kBidiR || type == kBidiAL || type == kBidiAN ||
          type >= kBidiLRE)
        break;
    }
    if (i == n) {
      bzero(levels, n);
      return base;
    }
  }
  if (!n)
    return base;

  struct Bidi b;
  if (n > INT_MAX / (2 * sizeof(int) + 1)) {
    errno = EOVERFLOW;
    return -1;
  }
  if (!(b.link = malloc(n * (2 * sizeof(int) + 1))))
    return -1;
  b.s = s;
  b.n = n;
  b.base = base;
  b.level = levels;
  b.seq = b.link + n;
  b.type = (unsigned char *)(b.seq + n);
  resolve_explicit(&b);
  resolve_sequences(&b);
  resolve_implicit(&b);
  free(b.link);
  return base;
}
