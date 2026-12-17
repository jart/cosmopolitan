/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2021 Justin Alexander Roberts Tunney                               │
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
#include "libc/assert.h"
#include "libc/ctype.h"
#include "libc/errno.h"
#include "libc/fmt/conv.h"
#include "libc/fmt/divmod10.internal.h"
#include "libc/fmt/internal.h"
#include "libc/fmt/itoa.h"
#include "libc/intrin/bsr.h"
#include "libc/intrin/nomultics.h"
#include "libc/intrin/safemacros.h"
#include "libc/limits.h"
#include "libc/macros.h"
#include "libc/math.h"
#include "libc/mem/mem.h"
#include "libc/mem/reverse.internal.h"
#include "libc/runtime/fenv.h"
#include "libc/runtime/internal.h"
#include "libc/serialize.h"
#include "libc/str/str.h"
#include "libc/str/tab.h"
#include "libc/str/thompike.h"
#include "libc/str/unicode.h"
#include "libc/str/utf16.h"
#include "libc/sysv/errfuns.h"
#include "third_party/gdtoa/gdtoa.h"

// in tiny mode we don't link dtoa() or gdtoa(), which means %efg support
// 17 digits of precision (that's DBL_DECIMAL_DIG, which is all standards
// recommend) and then zeros, and always round to nearest. float128 isn't
// supported either, so long double is printed as ? if it isn't a double
#ifdef NOGDTOA
#define USE_GDTOA 0
#else
#define USE_GDTOA 1
#endif

#define BUFFER_SIZE 144

#define PRINTF_NTOA_BUFFER_SIZE 144

#define FLAGS_ZEROPAD   0x01
#define FLAGS_LEFT      0x02
#define FLAGS_PLUS      0x04
#define FLAGS_SPACE     0x08
#define FLAGS_HASH      0x10
#define FLAGS_PRECISION 0x20
#define FLAGS_ISSIGNED  0x40
#define FLAGS_NOQUOTE   0x80
#define FLAGS_REPR      0x100
#define FLAGS_QUOTE     0x200
#define FLAGS_GROUPING  FLAGS_NOQUOTE

#define __FMT_PUT(C)              \
  do {                            \
    char Buf[1] = {C};            \
    if (out(Buf, arg, 1) == -1) { \
      return -1;                  \
    }                             \
  } while (0)

struct FPBits {
  uint32_t bits[4];
  FPI fpi;
  int sign;
  int ex;  // exponent
  int kind;
};

union U {
  double d;
  uint64_t q;
  long double ld;
  uint32_t ui[4];
  uint16_t us[5];
};

static const FPI kFpiDbl = {
    .nbits = DBL_MANT_DIG,
    .emin = 3 - DBL_MAX_EXP - DBL_MANT_DIG,
    .emax = DBL_MAX_EXP - DBL_MANT_DIG,
    .rounding = FPI_Round_near,
    .sudden_underflow = 0,
};

#if USE_GDTOA
static const FPI kFpiLdbl = {
    .nbits = LDBL_MANT_DIG,
    .emin = 3 - LDBL_MAX_EXP - LDBL_MANT_DIG,
    .emax = LDBL_MAX_EXP - LDBL_MANT_DIG,
    .rounding = FPI_Round_near,
    .sudden_underflow = 0,
};
#endif

static const char kSpecialFloats[2][2][4] = {
    {"INF", "inf"},
    {"NAN", "nan"},
};

typedef int (*out_f)(const char *, void *, size_t);
typedef int (*emit_f)(out_f, void *, uint64_t);

uint128_t __udivmodti4(uint128_t, uint128_t, uint128_t *);

static int __fmt_atoi(const char **str) {
  int i;
  for (i = 0; '0' <= **str && **str <= '9'; ++*str) {
    i *= 10;
    i += **str - '0';
  }
  return i;
}

static int __fmt_pad(int out(const char *, void *, size_t), void *arg,
                     unsigned long n) {
  int i, rc;
  for (rc = i = 0; i < n; ++i)
    rc |= out(" ", arg, 1);
  return rc;
}

static int __fmt_ntoa_format(int out(const char *, void *, size_t), void *arg,
                             char *buf, unsigned len, bool negative,
                             unsigned log2base, unsigned prec, unsigned width,
                             unsigned char flags, const char *alphabet) {
  unsigned i, prec_width_zeros;
  char alternate_form_middle_char, sign_character;
  unsigned actual_buf_len;
  actual_buf_len = len;
  prec_width_zeros = 0;
  /* pad leading zeros */
  if (width && (flags & FLAGS_ZEROPAD) &&
      (negative || (flags & (FLAGS_PLUS | FLAGS_SPACE)))) {
    width--;
  }
  if (len < prec) {
    prec_width_zeros += (prec - len);
    len = prec;
  }
  if ((flags & FLAGS_ZEROPAD) && (len < width)) {
    prec_width_zeros += (width - len);
    len = width;
  }
  /* handle hash */
  if (flags & FLAGS_HASH) {
    if ((!(flags & FLAGS_PRECISION) || log2base == 3) && len &&
        ((len >= prec) || (len >= width)) &&
        (prec_width_zeros || buf[len - 1] == '0')) {
      if (prec_width_zeros) {
        --prec_width_zeros;
      }
      --len;
      if (len < actual_buf_len) {
        actual_buf_len = len;
      }
      if (len && (log2base == 4 || log2base == 1) &&
          (prec_width_zeros || buf[len - 1] == '0')) {
        if (prec_width_zeros) {
          --prec_width_zeros;
        }
        --len;
        if (len < actual_buf_len) {
          actual_buf_len = len;
        }
      }
    }
    alternate_form_middle_char = '\0';
    if ((log2base == 4 || log2base == 1)) {
      ++len;
      alternate_form_middle_char =
          alphabet[17];  // x, X or b (for the corresponding conversion
                         // specifiers)
    }
    ++len;
  }
  sign_character = '\0';
  if (negative) {
    ++len;
    sign_character = '-';
  } else if (flags & FLAGS_PLUS) {
    ++len;
    sign_character = '+'; /* ignore the space if the '+' exists */
  } else if (flags & FLAGS_SPACE) {
    ++len;
    sign_character = ' ';
  }
  /* pad spaces up to given width */
  if (!(flags & FLAGS_LEFT) && !(flags & FLAGS_ZEROPAD)) {
    if (len < width) {
      if (__fmt_pad(out, arg, width - len) == -1)
        return -1;
    }
  }
  if (sign_character != '\0' && out(&sign_character, arg, 1) == -1)
    return -1;
  if (flags & FLAGS_HASH) {
    if (out("0", arg, 1) == -1)
      return -1;
    if (alternate_form_middle_char != '\0' &&
        out(&alternate_form_middle_char, arg, 1) == -1)
      return -1;
  }
  for (i = 0; i < prec_width_zeros; ++i)
    if (out("0", arg, 1) == -1)
      return -1;
  reverse(buf, actual_buf_len);
  if (out(buf, arg, actual_buf_len) == -1)
    return -1;
  /* append pad spaces up to given width */
  if (flags & FLAGS_LEFT) {
    if (len < width) {
      if (__fmt_pad(out, arg, width - len) == -1)
        return -1;
    }
  }
  return 0;
}

static int __fmt_ntoa2(int out(const char *, void *, size_t), void *arg,
                       uint128_t value, bool neg, unsigned log2base,
                       unsigned prec, unsigned width, unsigned flags,
                       const char *alphabet) {
  uint128_t remainder;
  unsigned len, count, digit;
  char buf[BUFFER_SIZE];
  len = 0;
  // we check for log2base!=3, since otherwise we'll print nothing for
  // a value of 0 with precision 0 when # mandates that one be printed
  if (!value && log2base != 3)
    flags &= ~FLAGS_HASH;
  if (value || !(flags & FLAGS_PRECISION)) {
    count = 0;
    do {
      if (!log2base) {
        if (value <= UINT64_MAX) {
          value = __divmod10(value, &digit);
        } else {
          value = __udivmodti4(value, 10, &remainder);
          digit = remainder;
        }
      } else {
        digit = value;
        digit &= (1u << log2base) - 1;
        value >>= log2base;
      }
      if ((flags & FLAGS_GROUPING) && count == 3) {
        buf[len++] = ',';
        count = 1;
      } else {
        count++;
      }
      buf[len++] = alphabet[digit];
    } while (value);
    npassert(count <= BUFFER_SIZE);
  }
  return __fmt_ntoa_format(out, arg, buf, len, neg, log2base, prec, width,
                           flags, alphabet);
}

static int __fmt_ntoa(int out(const char *, void *, size_t), void *arg,
                      uint128_t value, unsigned char signbit,
                      unsigned long log2base, unsigned long prec,
                      unsigned long width, unsigned char flags,
                      const char *lang) {
  bool neg;
  uint128_t sign;

  /* ignore '0' flag when prec or minus flag is given */
  if (flags & (FLAGS_PRECISION | FLAGS_LEFT)) {
    flags &= ~FLAGS_ZEROPAD;
  }

  /* no plus / space flag for u, x, X, o, b */
  if (!(flags & FLAGS_ISSIGNED)) {
    flags &= ~(FLAGS_PLUS | FLAGS_SPACE);
  }

  neg = 0;
  sign = 1;
  sign <<= signbit;
  value &= sign | (sign - 1);
  if (flags & FLAGS_ISSIGNED) {
    if (value != sign) {
      if (value & sign) {
        value = ~value + 1;
        value &= sign | (sign - 1);
        neg = 1;
      }
      value &= sign - 1;
    } else {
      neg = 1;
    }
  }

  return __fmt_ntoa2(out, arg, value, neg, log2base, prec, width, flags, lang);
}

/**
 * Converts byte to word-encoded C string literal representation.
 */
static int __fmt_cescapec(int c) {
  switch ((c &= 255)) {
    case '\a':
      return '\\' | 'a' << 8;
    case '\b':
      return '\\' | 'b' << 8;
    case '\t':
      return '\\' | 't' << 8;
    case '\n':
      return '\\' | 'n' << 8;
    case '\v':
      return '\\' | 'v' << 8;
    case '\f':
      return '\\' | 'f' << 8;
    case '\r':
      return '\\' | 'r' << 8;
    case '"':
      return '\\' | '"' << 8;
    case '\'':
      return '\\' | '\'' << 8;
    case '\\':
      return '\\' | '\\' << 8;
    default:
      if (' ' <= c && c <= '~') {
        return c;
      } else {
        return '\\' |                          //
               ('0' + (c >> 6)) << 8 |         //
               ('0' + ((c >> 3) & 7)) << 16 |  //
               ('0' + (c & 7)) << 24;
      }
  }
}

static int __fmt_stoa_byte(out_f out, void *a, uint64_t c) {
  char buf[1] = {c};
  return out(buf, a, 1);
}

static int __fmt_stoa_wide(out_f out, void *a, uint64_t w) {
  char buf[8];
  if (!isascii(w))
    w = tpenc(w);
  WRITE64LE(buf, w);
  return out(buf, a, w ? (bsr(w) >> 3) + 1 : 1);
}

static int __fmt_stoa_bing(out_f out, void *a, uint64_t w) {
  char buf[8];
  w = tpenc(kCp437[w & 0xFF]);
  WRITE64LE(buf, w);
  return out(buf, a, w ? (bsr(w) >> 3) + 1 : 1);
}

static int __fmt_stoa_quoted(out_f out, void *a, uint64_t w) {
  char buf[8];
  if (isascii(w)) {
    w = __fmt_cescapec(w);
  } else {
    w = tpenc(w);
  }
  WRITE64LE(buf, w);
  return out(buf, a, w ? (bsr(w) >> 3) + 1 : 1);
}

/**
 * Converts string to array.
 *
 * This is used by __fmt() to implement the %s and %c directives. The
 * content outputted to the array is always UTF-8, but the input may be
 * UTF-16 or UTF-32.
 *
 * @see __fmt()
 */
static int __fmt_stoa(int out(const char *, void *, size_t), void *arg,
                      void *data, unsigned long flags, unsigned long precision,
                      unsigned long width, unsigned char signbit,
                      unsigned char qchar) {
  wint_t wc;
  unsigned n;
  emit_f emit;
  char *p, buf[1];
  unsigned w, pad;
  bool justdobytes, ignorenul;

  p = data;
  if (!p) {
    p = ((flags & FLAGS_REPR) ? "NULL" : "(null)");
    signbit = 0;
    flags |= FLAGS_NOQUOTE;
    if (flags & FLAGS_PRECISION) {
      precision = min(strlen(p), precision);
    }
  }

  ignorenul = false;
  justdobytes = false;
  if (signbit == 15 || signbit == 63) {
    if (flags & FLAGS_QUOTE) {
      emit = __fmt_stoa_quoted;
      ignorenul = flags & FLAGS_PRECISION;
    } else {
      emit = __fmt_stoa_wide;
    }
  } else if (flags & FLAGS_HASH) {
    justdobytes = true;
    emit = __fmt_stoa_bing;
    ignorenul = flags & FLAGS_PRECISION;
  } else if (flags & FLAGS_QUOTE) {
    emit = __fmt_stoa_quoted;
    ignorenul = flags & FLAGS_PRECISION;
  } else {
    justdobytes = true;
    emit = __fmt_stoa_byte;
  }

  if (!(flags & FLAGS_PRECISION))
    precision = -1;
  if (!(flags & FLAGS_PRECISION) || !ignorenul) {
    if (signbit == 63) {
      precision = wcsnlen((const wchar_t *)p, precision);
    } else if (signbit == 15) {
      precision = strnlen16((const char16_t *)p, precision);
    } else {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-overread"
      precision = strnlen(p, precision);
#pragma GCC diagnostic pop
    }
  }

  pad = 0;
  if (width) {
    w = precision;
    if (!(flags & FLAGS_NOQUOTE) && (flags & FLAGS_REPR))
      w += 2 + (signbit == 63) + (signbit == 15);
    if (w < width)
      pad = width - w;
  }

  if (pad && !(flags & FLAGS_LEFT)) {
    if (__fmt_pad(out, arg, pad) == -1)
      return -1;
  }

  if (!(flags & FLAGS_NOQUOTE) && (flags & FLAGS_REPR)) {
    if (signbit == 63) {
      if (out("L", arg, 1) == -1)
        return -1;
    } else if (signbit == 15) {
      if (out("u", arg, 1) == -1)
        return -1;
    }
    buf[0] = qchar;
    if (out(buf, arg, 1) == -1)
      return -1;
  }

  if (justdobytes) {
    while (precision--) {
      wc = *p++ & 0xff;
      if (!wc && !ignorenul)
        break;
      if (emit(out, arg, wc) == -1)
        return -1;
    }
  } else {
    while (precision--) {
      if (signbit == 15) {
        wc = *(const char16_t *)p;
        if (!wc && !ignorenul)
          break;
        if (IsUcs2(wc)) {
          p += sizeof(char16_t);
        } else if (IsUtf16Cont(wc)) {
          p += sizeof(char16_t);
          continue;
        } else if (!precision) {
          break;
        } else {
          --precision;
          wc = MergeUtf16(wc, *(const char16_t *)p);
        }
      } else if (signbit == 63) {
        wc = *(const wint_t *)p;
        if (!wc && !ignorenul)
          break;
        p += sizeof(wint_t);
        if (!wc)
          break;
      } else {
        wc = *p++ & 0xff;
        if (!wc && !ignorenul)
          break;
        if (!isascii(wc)) {
          if (ThomPikeCont(wc))
            continue;
          n = ThomPikeLen(wc) - 1;
          wc = ThomPikeByte(wc);
          if (n > precision)
            break;
          precision -= n;
          while (n--) {
            wc = ThomPikeMerge(wc, *p++);
          }
        }
      }
      if (emit(out, arg, wc) == -1)
        return -1;
    }
  }

  if (!(flags & FLAGS_NOQUOTE) && (flags & FLAGS_REPR)) {
    buf[0] = qchar;
    if (out(buf, arg, 1) == -1)
      return -1;
  }

  if (pad && (flags & FLAGS_LEFT)) {
    if (__fmt_pad(out, arg, pad) == -1)
      return -1;
  }

  return 0;
}

static void __fmt_dfpbits(union U *u, struct FPBits *b) {
  int ex, i;
  b->fpi = kFpiDbl;

#if USE_GDTOA
  // dtoa doesn't need this, unlike gdtoa, but we use it for __fmt_bround
  i = FLT_ROUNDS;
  if (i != -1)
    b->fpi.rounding = i;
#endif

  b->sign = u->ui[1] & 0x80000000L;
  b->bits[1] = u->ui[1] & 0xfffff;
  b->bits[0] = u->ui[0];
  if ((ex = (u->ui[1] & 0x7ff00000L) >> 20) != 0) {
    if (ex != 0x7ff) {
      i = STRTOG_Normal;
      b->bits[1] |= 1 << (52 - 32);  // set lowest exponent bit
    } else if (b->bits[0] | b->bits[1]) {
      i = STRTOG_NaN;
    } else {
      i = STRTOG_Infinite;
    }
  } else if (b->bits[0] | b->bits[1]) {
    i = STRTOG_Denormal;
    ex = 1;
  } else {
    i = STRTOG_Zero;
  }
  i |= signbit(u->d) ? STRTOG_Neg : 0;
  b->kind = i;
  b->ex = ex - (0x3ff + 52);
}

#if USE_GDTOA
static void __fmt_ldfpbits(union U *u, struct FPBits *b) {
#if LDBL_MANT_DIG == 53
  __fmt_dfpbits(u, b);
#else
  int ex, i;
  uint16_t sex;
#if LDBL_MANT_DIG == 64
  b->bits[3] = 0;
  b->bits[2] = 0;
  b->bits[1] = ((unsigned)u->us[3] << 16) | u->us[2];
  b->bits[0] = ((unsigned)u->us[1] << 16) | u->us[0];
  sex = u->us[4];
#elif LDBL_MANT_DIG == 113
  b->bits[3] = u->ui[3] & 0xffff;
  b->bits[2] = u->ui[2];
  b->bits[1] = u->ui[1];
  b->bits[0] = u->ui[0];
  sex = u->ui[3] >> 16;
#else
#error "unsupported architecture"
#endif
  b->fpi = kFpiLdbl;

#if USE_GDTOA
  // gdtoa doesn't check for FLT_ROUNDS but for fpi.rounding (which has the
  // same valid values as FLT_ROUNDS), so handle this here
  // (we also use this in __fmt_bround now)
  i = FLT_ROUNDS;
  if (i != -1)
    b->fpi.rounding = i;
#endif

  b->sign = sex & 0x8000;
  if ((ex = sex & 0x7fff) != 0) {
    if (ex != 0x7fff) {
      i = STRTOG_Normal;
#if LDBL_MANT_DIG == 113
      b->bits[3] |= 1 << (112 - 32 * 3);  // set lowest exponent bit
#endif
    } else if (isnan(u->ld)) {
      i = STRTOG_NaN;
    } else {
      i = STRTOG_Infinite;
    }
  } else if (b->bits[0] | b->bits[1] | b->bits[2] | b->bits[3]) {
    i = STRTOG_Denormal;
    ex = 1;
  } else {
    i = STRTOG_Zero;
  }
  i |= signbit(u->ld) ? STRTOG_Neg : 0;
  b->kind = i;
  b->ex = ex - (0x3fff + (LDBL_MANT_DIG - 1));
#endif
}
#endif /* USE_GDTOA */

// returns number of hex digits minus 1, or 0 for zero
static int __fmt_fpiprec(struct FPBits *b) {
  const FPI *fpi;
  int i, j, k, m;
  uint32_t *bits;
  if ((b->kind & STRTOG_Retmask) == STRTOG_Zero)
    return (b->ex = 0);
  fpi = &b->fpi;
  bits = b->bits;
  for (k = (fpi->nbits - 1) >> 2; k > 0; --k) {
    if ((bits[k >> 3] >> 4 * (k & 7)) & 0xf) {
      m = k >> 3;
      for (i = 0; i <= m; ++i)
        if (bits[i]) {
          if (i > 0) {
            k -= 8 * i;
            b->ex += 32 * i;
            for (j = i; j <= m; ++j) {
              bits[j - i] = bits[j];
            }
          }
          break;
        }
      for (i = 0; i < 28 && !((bits[0] >> i) & 0xf); i += 4)
        donothing;
      if (i) {
        b->ex += i;
        m = k >> 3;
        k -= (i >> 2);
        for (j = 0;; ++j) {
          bits[j] >>= i;
          if (j == m)
            break;
          bits[j] |= bits[j + 1] << (32 - i);
        }
      }
      break;
    }
  }
  return k;
}

// round to prec hex digits after the "."
// prec1 = incoming precision (after ".")
static int __fmt_bround(struct FPBits *b, int prec, int prec1) {
  uint32_t *bits, t;
  int i, j, k, m, n;
  bool inc = false;
  m = prec1 - prec;
  bits = b->bits;
  k = m - 1;

#if USE_GDTOA
  // The first two ifs here handle cases where rounding is simple, i.e. where we
  // always know in which direction we must round because of the current
  // rounding mode (note that if the correct value for inc is `false` then it
  // doesn't need to be set as we have already done so above)
  // They use the FLT_ROUNDS value, which are the same as gdtoa's FPI_Round_*
  // enum values
  if (b->fpi.rounding == FPI_Round_zero ||
      (b->fpi.rounding == FPI_Round_up && b->sign) ||
      (b->fpi.rounding == FPI_Round_down && !b->sign))
    goto have_inc;
  if ((b->fpi.rounding == FPI_Round_up && !b->sign) ||
      (b->fpi.rounding == FPI_Round_down && b->sign))
    goto inc_true;
#endif

  // Rounding to nearest, ties to even
  if ((t = bits[k >> 3] >> (j = (k & 7) * 4)) & 8) {
    if (t & 7)
      goto inc_true;
    // ((1 << (j * 4)) - 1) will mask appropriately for the lower bits
    if ((bits[k >> 3] & ((1 << (j * 4)) - 1)) != 0)
      goto inc_true;
    // If exactly halfway and all lower bits are zero (tie), round to even
    if ((bits[k >> 3] >> (j + 1) * 4) & 1)
      goto inc_true;
    while (k >= 8) {
      k -= 8;
      if (bits[k >> 3]) {
      inc_true:
        inc = true;
        goto have_inc;
      }
    }
  }

have_inc:
  b->ex += m * 4;
  i = m >> 3;
  k = prec1 >> 3;
  j = i;
  if ((n = 4 * (m & 7)))
    for (;; ++j) {
      bits[j - i] = bits[j] >> n;
      if (j == k)
        break;
      bits[j - i] |= bits[j + 1] << (32 - n);
    }
  else
    for (;; ++j) {
      bits[j - i] = bits[j];
      if (j == k)
        break;
    }
  k = prec >> 3;
  if (inc) {
    for (j = 0; !(++bits[j] & 0xffffffff); ++j)
      donothing;
    if (j > k) {
    onebit:
      // We use 0x10 instead of 1 here to ensure that the digit before the
      // decimal-point is non-0 (the C standard mandates this, i.e. considers
      // that printing 0x0.1p+5 is illegal where 0x1.0p+1 is even though both
      // evaluate to the same value because the first has 0 as the digit before
      // the decimal-point character)
      bits[0] = 0x10;
      b->ex += 4 * prec;
      return 1;
    }
    if ((j = prec & 7) < 7 && bits[k] >> (j + 1) * 4)
      goto onebit;
  }
  for (i = 0; !(bits[i >> 3] & (0xf << 4 * (i & 7))); ++i)
    donothing;
  if (i) {
    b->ex += 4 * i;
    prec -= i;
    j = i >> 3;
    i &= 7;
    i *= 4;
    for (m = j;; ++m) {
      bits[m - j] = bits[m] >> i;
      if (m == k)
        break;
      bits[m - j] |= bits[m + 1] << (32 - i);
    }
  }
  return prec;
}

#if !USE_GDTOA

/**
 * Converts double to decimal using arbitrary precision arithmetic.
 *
 * This is only used in tiny mode, for the rare numbers __fmt_dtoa_fast()
 * doesn't know how to round. It's slow and small, and needs no malloc().
 *
 * @param x must be positive and finite
 * @param mode is 2 for `n` significant digits, or 3 for `n` digits after
 *     the decimal point, but there's never more than 17 digits
 * @return number of digits stored to `buf`, which may be 0 in mode 3
 */
relegated static int __fmt_slow_dtoa(double x, int mode, int n, char buf[18],
                                     int *decpt) {
  // x = big * 10**scale where big is in base 1e9 and little endian; the
  // largest value is (2**53-1) * 5**1074 which has 767 digits
  uint32_t big[88];
  int len = 2;
  int scale = 0;
  union U u = {x};
  int ex = u.q >> 52;
  uint64_t mant = u.q & 0xfffffffffffff;
  if (ex) {
    mant |= 1ull << 52;
  } else {
    ex = 1;
  }
  ex -= 1075;
  big[0] = mant % 1000000000;
  big[1] = mant / 1000000000;
  while (ex) {
    // 2**-k = 5**k * 10**-k
    uint64_t carry = 0;
    uint32_t mul;
    if (ex > 0) {
      int k = MIN(ex, 29);
      mul = 1u << k;
      ex -= k;
    } else {
      int k = MIN(-ex, 12);
      ex += k;
      scale -= k;
      for (mul = 1; k--;)
        mul *= 5;
    }
    for (int i = 0; i < len; ++i) {
      carry += (uint64_t)big[i] * mul;
      big[i] = carry % 1000000000;
      carry /= 1000000000;
    }
    if (carry)
      big[len++] = carry;
  }

  // generate leading digits, one more than wanted, so we can round it
  int got = 0;
  int want = n;
  int next = 0;       // first digit that's not wanted
  bool more = false;  // if any digits after that are nonzero
  bool started = false;
  for (int i = len; i--;) {
    uint32_t w = big[i];
    for (uint32_t p = 100000000; p; p /= 10) {
      int digit = w / p;
      w %= p;
      if (!started) {
        if (!digit)
          continue;
        started = true;
        *decpt = i * 9 + scale + 1;
        for (uint32_t q = p; q >= 10; q /= 10)
          ++*decpt;
        if (mode == 3)
          want += *decpt;
        want = MIN(want, 17);
        if (want < 0)
          return 0;  // less than a tenth of the last place
      }
      if (got < want) {
        buf[got++] = '0' + digit;
      } else if (got == want) {
        next = digit;
        ++got;
      } else {
        more |= !!digit;
      }
    }
  }
  while (got < want)
    buf[got++] = '0';

  // round to nearest with ties to even
  if (next > 5 ||
      (next == 5 && (more || (want && ((buf[want - 1] - '0') & 1))))) {
    int i = want;
    while (i && buf[i - 1] == '9')
      buf[--i] = '0';
    if (i) {
      ++buf[i - 1];
    } else {
      buf[0] = '1';
      ++*decpt;
      want = 1;
    }
  }
  return want;
}

#endif /* !USE_GDTOA */

// a 64-bit binary floating point number: f * 2^e
struct Flot {
  uint64_t f;
  int e;
};

// approximations of 10^k for every 8th k, normalized to 64 bits
// from double-conversion's cached-powers.cc
static const struct {
  uint64_t significand;
  int16_t binary_exponent;
  int16_t decimal_exponent;
} kCachedPowers[] = {
    {0xfa8fd5a0081c0288, -1220, -348},  //
    {0xbaaee17fa23ebf76, -1193, -340},  //
    {0x8b16fb203055ac76, -1166, -332},  //
    {0xcf42894a5dce35ea, -1140, -324},  //
    {0x9a6bb0aa55653b2d, -1113, -316},  //
    {0xe61acf033d1a45df, -1087, -308},  //
    {0xab70fe17c79ac6ca, -1060, -300},  //
    {0xff77b1fcbebcdc4f, -1034, -292},  //
    {0xbe5691ef416bd60c, -1007, -284},  //
    {0x8dd01fad907ffc3c, -980, -276},   //
    {0xd3515c2831559a83, -954, -268},   //
    {0x9d71ac8fada6c9b5, -927, -260},   //
    {0xea9c227723ee8bcb, -901, -252},   //
    {0xaecc49914078536d, -874, -244},   //
    {0x823c12795db6ce57, -847, -236},   //
    {0xc21094364dfb5637, -821, -228},   //
    {0x9096ea6f3848984f, -794, -220},   //
    {0xd77485cb25823ac7, -768, -212},   //
    {0xa086cfcd97bf97f4, -741, -204},   //
    {0xef340a98172aace5, -715, -196},   //
    {0xb23867fb2a35b28e, -688, -188},   //
    {0x84c8d4dfd2c63f3b, -661, -180},   //
    {0xc5dd44271ad3cdba, -635, -172},   //
    {0x936b9fcebb25c996, -608, -164},   //
    {0xdbac6c247d62a584, -582, -156},   //
    {0xa3ab66580d5fdaf6, -555, -148},   //
    {0xf3e2f893dec3f126, -529, -140},   //
    {0xb5b5ada8aaff80b8, -502, -132},   //
    {0x87625f056c7c4a8b, -475, -124},   //
    {0xc9bcff6034c13053, -449, -116},   //
    {0x964e858c91ba2655, -422, -108},   //
    {0xdff9772470297ebd, -396, -100},   //
    {0xa6dfbd9fb8e5b88f, -369, -92},    //
    {0xf8a95fcf88747d94, -343, -84},    //
    {0xb94470938fa89bcf, -316, -76},    //
    {0x8a08f0f8bf0f156b, -289, -68},    //
    {0xcdb02555653131b6, -263, -60},    //
    {0x993fe2c6d07b7fac, -236, -52},    //
    {0xe45c10c42a2b3b06, -210, -44},    //
    {0xaa242499697392d3, -183, -36},    //
    {0xfd87b5f28300ca0e, -157, -28},    //
    {0xbce5086492111aeb, -130, -20},    //
    {0x8cbccc096f5088cc, -103, -12},    //
    {0xd1b71758e219652c, -77, -4},      //
    {0x9c40000000000000, -50, 4},       //
    {0xe8d4a51000000000, -24, 12},      //
    {0xad78ebc5ac620000, 3, 20},        //
    {0x813f3978f8940984, 30, 28},       //
    {0xc097ce7bc90715b3, 56, 36},       //
    {0x8f7e32ce7bea5c70, 83, 44},       //
    {0xd5d238a4abe98068, 109, 52},      //
    {0x9f4f2726179a2245, 136, 60},      //
    {0xed63a231d4c4fb27, 162, 68},      //
    {0xb0de65388cc8ada8, 189, 76},      //
    {0x83c7088e1aab65db, 216, 84},      //
    {0xc45d1df942711d9a, 242, 92},      //
    {0x924d692ca61be758, 269, 100},     //
    {0xda01ee641a708dea, 295, 108},     //
    {0xa26da3999aef774a, 322, 116},     //
    {0xf209787bb47d6b85, 348, 124},     //
    {0xb454e4a179dd1877, 375, 132},     //
    {0x865b86925b9bc5c2, 402, 140},     //
    {0xc83553c5c8965d3d, 428, 148},     //
    {0x952ab45cfa97a0b3, 455, 156},     //
    {0xde469fbd99a05fe3, 481, 164},     //
    {0xa59bc234db398c25, 508, 172},     //
    {0xf6c69a72a3989f5c, 534, 180},     //
    {0xb7dcbf5354e9bece, 561, 188},     //
    {0x88fcf317f22241e2, 588, 196},     //
    {0xcc20ce9bd35c78a5, 614, 204},     //
    {0x98165af37b2153df, 641, 212},     //
    {0xe2a0b5dc971f303a, 667, 220},     //
    {0xa8d9d1535ce3b396, 694, 228},     //
    {0xfb9b7cd9a4a7443c, 720, 236},     //
    {0xbb764c4ca7a44410, 747, 244},     //
    {0x8bab8eefb6409c1a, 774, 252},     //
    {0xd01fef10a657842c, 800, 260},     //
    {0x9b10a4e5e9913129, 827, 268},     //
    {0xe7109bfba19c0c9d, 853, 276},     //
    {0xac2820d9623bf429, 880, 284},     //
    {0x80444b5e7aa7cf85, 907, 292},     //
    {0xbf21e44003acdd2d, 933, 300},     //
    {0x8e679c2f5e44ff8f, 960, 308},     //
    {0xd433179d9c8cb841, 986, 316},     //
    {0x9e19db92b4e31ba9, 1013, 324},    //
    {0xeb96bf6ebadf77d9, 1039, 332},    //
    {0xaf87023b9bf0ee6b, 1066, 340},    //
};

// returns (a * b) / 2^64 rounded half up
static struct Flot Multiply(struct Flot a, struct Flot b) {
  uint128_t p = (uint128_t)a.f * b.f;
  p += (uint64_t)1 << 63;
  return (struct Flot){(uint64_t)(p >> 64), a.e + b.e + 64};
}

// returns x normalized so the top bit of its significand is set
static struct Flot Normalize(double x) {
  int e, s;
  uint64_t i;
  union {
    double f;
    uint64_t i;
  } u = {x};
  i = u.i;
  e = i >> 52;
  i &= 0x000fffffffffffff;
  if (e) {
    i |= 0x0010000000000000;  // the hidden bit
  } else {
    e = 1;  // subnormal
  }
  s = __builtin_clzll(i);
  return (struct Flot){i << s, e - 1075 - s};
}

/**
 * Converts double to decimal quickly, or gives up.
 *
 * The result is correctly rounded to nearest. This fails when that can't
 * be proven using 64-bit arithmetic, which is always the case for ties.
 *
 * @param x must be positive and finite
 * @param n is number of significant digits, from 1 to 17
 * @param buf receives `n` digits and a nul terminator
 * @param decpt receives position of decimal point relative to `buf`
 * @return true on success, otherwise a slower algorithm must be used
 */
static bool __fmt_dtoa_fast(double x, int n, char buf[18], int *decpt) {
  static const uint32_t kSmallPowersOfTen[] = {
      0,           //
      1,           //
      10,          //
      100,         //
      1000,        //
      10000,       //
      100000,      //
      1000000,     //
      10000000,    //
      100000000,   //
      1000000000,  //
  };

  // Pick the cached power 10^-k that puts w * 10^-k within 2^-60 to
  // 2^-32, so its integer part fits in 32 bits. In C++ this index was
  // ceil((-60 - (w.e + 64) + 63) * log10(2)) using floating point.
  struct Flot w = Normalize(x);
  int k = -(((61 + w.e) * 78913) >> 18);  // ceil(-(61 + w.e) * log10(2))
  int i = (347 + k) / 8 + 1;
  struct Flot ten_mk = {kCachedPowers[i].significand,
                        kCachedPowers[i].binary_exponent};
  int mk = kCachedPowers[i].decimal_exponent;

  // scaled_w is off from w * 10^-mk by less than one unit, i.e.
  // (f - 1) * 2^e < w * 10^-mk < (f + 1) * 2^e
  w = Multiply(w, ten_mk);

  // Split w into an integral part and a fractional part. We don't emit a
  // decimal point, but adapt kappa instead, so buf = w / 10^kappa.
  int len = 0;
  int kappa;
  uint64_t unit = 1;  // error in w
  int shift = -w.e;   // 32 through 60
  uint64_t one = (uint64_t)1 << shift;
  uint32_t integrals = w.f >> shift;
  uint64_t fractionals = w.f & (one - 1);

  // find the biggest power of ten that's at most integrals
  kappa = ((64 - shift + 1) * 1233 >> 12) + 1;
  if (integrals < kSmallPowersOfTen[kappa])
    --kappa;
  uint32_t divisor = kSmallPowersOfTen[kappa];

  // generate integral digits
  // kappa is at least one, since the top bit of w.f is set
  for (;;) {
    buf[len++] = '0' + integrals / divisor;
    integrals %= divisor;
    --kappa;
    if (!--n || !kappa)
      break;
    divisor /= 10;
  }

  // generate fractional digits, multiplying the error along with them
  // if we get here then integrals is zero and divisor is one
  while (n && fractionals > unit) {
    fractionals *= 10;
    unit *= 10;
    buf[len++] = '0' + (fractionals >> shift);
    fractionals &= one - 1;
    --n;
    --kappa;
  }
  if (n)
    return false;

  // Round using what's left over, in units where 10^kappa is ten_kappa,
  // and `unit` is the error. The tests are ordered to avoid overflow.
  uint64_t rest = ((uint64_t)integrals << shift) + fractionals;
  uint64_t ten_kappa = (uint64_t)divisor << shift;
  if (unit >= ten_kappa || ten_kappa - unit <= unit)
    return false;  // error too big to know which way to round
  if (ten_kappa - rest > rest && ten_kappa - 2 * rest >= 2 * unit) {
    // 2 * (rest + unit) <= 10^kappa so we round down
  } else if (rest > unit && ten_kappa - (rest - unit) <= rest - unit) {
    // 2 * (rest - unit) >= 10^kappa so we round up
    int i = len - 1;
    while (i > 0 && buf[i] == '9')
      buf[i--] = '0';
    if (buf[i] == '9') {
      buf[0] = '1';  // all nines became 1000...
      ++kappa;
    } else {
      ++buf[i];
    }
  } else {
    return false;  // too close to a tie
  }

  *decpt = len + kappa - mk;
  buf[len] = 0;
  return true;
}

/**
 * Converts double to decimal.
 *
 * This has the same contract as dtoa() in modes 2 and 3, except the
 * result might be stored to `buf` rather than being allocated.
 *
 * @param mode is 2 for `n` significant digits, or 3 for `n` digits after
 *     the decimal point
 * @param buf is used for result, if returned pointer is equal to it
 */
static char *__fmt_dtoa(double x, int mode, int n, int *decpt, int *sign,
                        char **se, char buf[18]) {
  // powers of ten that are either exact, or are the closest double, which
  // means comparing against them can only be wrong in case of equality.
  // then the digits are the same anyway, since 17 digits can't tell the
  // difference between a power of ten and the double that's nearest to it
  static const double kTens[] = {
      1e-8, 1e-7, 1e-6, 1e-5, 1e-4, 1e-3, 1e-2, 1e-1, 1e0,
      1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,
      1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17,
  };
  int len = 0;
  double y = fabs(x);
#if !USE_GDTOA
  *sign = !!signbit(x);
  if (!isfinite(x)) {
    *decpt = 9999;
    return strcpy(buf, isnan(x) ? "NaN" : "Infinity");
  }
  if (!y) {
    *decpt = 1;
    buf[len++] = '0';
    goto Finish;
  }
#else
  if (!y || !isfinite(x) || FLT_ROUNDS != 1)
    goto Fallback;
#endif

  // figure out number of significant digits
  int places = MIN(n, 4096);  // avoid overflow
  int digits = places;
  if (mode == 3) {
    int i = 8;
    if (y >= 1) {
      while (i < ARRAYLEN(kTens) && y >= kTens[i])
        ++i;
    } else {
      while (i && y < kTens[i - 1])
        --i;
    }
    // now i - 8 is the decimal point position, unless y is off the end of
    // the table. big numbers have over 17 digits no matter what it is
    digits = i ? places + i - 8 : 0;
  }
#if !USE_GDTOA
  digits = MIN(digits, 17);
#endif
  if (1 <= digits && digits <= 17 && __fmt_dtoa_fast(y, digits, buf, decpt)) {
    len = digits;
#if !USE_GDTOA
  } else {
    len = __fmt_slow_dtoa(y, mode, places, buf, decpt);
#else
  } else {
  Fallback:
    return dtoa(x, mode, n, decpt, sign, se);
#endif
  }

#if !USE_GDTOA
Finish:
#else
  *sign = !!signbit(x);
#endif
  while (len > 1 && buf[len - 1] == '0')
    --len;
  if (!len)
    *decpt = -n;
  buf[len] = 0;
  *se = buf + len;
  return buf;
}

static void __fmt_freedtoa(char *s, char buf[18]) {
#if USE_GDTOA
  if (s && s != buf)
    freedtoa(s);
#endif
}

static int __fmt_noop(const char *, void *, size_t) {
  return 0;
}

/**
 * Implements {,v}{,s{,n},{,{,x}as},f,d}printf domain-specific language.
 *
 * Type Specifiers
 *
 *   - `%s`   char * (thompson-pike unicode)
 *   - `%ls`  wchar_t * (32-bit unicode → thompson-pike unicode)
 *   - `%hs`  char16_t * (16-bit unicode → thompson-pike unicode)
 *   - `%b`   int (radix 2 binary)
 *   - `%o`   int (radix 8 octal)
 *   - `%d`   int (radix 10 decimal)
 *   - `%x`   int (radix 16 hexadecimal)
 *   - `%X`   int (radix 16 hexadecimal uppercase)
 *   - `%p`   pointer (48-bit hexadecimal)
 *   - `%u`   unsigned
 *   - `%g`   double (smart formatting)
 *   - `%e`   double (expo formatting)
 *   - `%f`   double (ugly formatting)
 *   - `%a`   double (hex formatting)
 *
 * Size Modifiers
 *
 *   - `%hhd` char (8-bit)
 *   - `%hd`  short (16-bit)
 *   - `%ld`  long (64-bit)
 *   - `%lu`  unsigned long (64-bit)
 *   - `%lx`  unsigned long (64-bit hexadecimal)
 *   - `%jd`  intmax_t (64-bit)
 *   - `%jjd` int128_t (128-bit)
 *   - `%Lg`  long double
 *
 * Width Modifiers
 *
 *   - `%08d` fixed columns w/ zero leftpadding
 *   - `%8d`  fixed columns w/ space leftpadding
 *   - `%*s`  variable column string (thompson-pike)
 *
 * Precision Modifiers
 *
 *   - `%.8s`    supplied byte length (obeys nul terminator)
 *   - `%.*s`    supplied byte length argument (obeys nul terminator)
 *   - ``%`.*s`` supplied byte length argument c escaped (ignores nul term)
 *   - `%#.*s`   supplied byte length argument visualized (ignores nul term)
 *   - `%.*hs`   supplied char16_t length argument (obeys nul terminator)
 *   - `%.*ls`   supplied wchar_t length argument (obeys nul terminator)
 *
 * Formatting Modifiers
 *
 *   - `%,d`    thousands separators
 *   - `%'s`    escaped c string literal
 *   - ``%`c``  c escaped character
 *   - ``%`'c`` c escaped character quoted
 *   - ``%`s``  c escaped string
 *   - ``%`'s`` c escaped string quoted
 *   - ``%`s``  escaped double quoted c string literal
 *   - ``%`c``  escaped double quoted c character literal
 *   - `%+d`    plus leftpad if positive (aligns w/ negatives)
 *   - `% d`    space leftpad if positive (aligns w/ negatives)
 *   - `%#s`    datum (radix 256 null-terminated ibm cp437)
 *   - `%#x`    int (radix 16 hexadecimal w/ 0x prefix if not zero)
 *
 * This implements most of ANSI C's printf floating-point directives,
 * omitting L, with %.0g and %.0G giving the shortest decimal string
 * that rounds to the number being converted, and with negative
 * precisions allowed for %f.
 *
 * @note implementation detail of printf(), snprintf(), etc.
 * @see printf() for wordier documentation
 * @note netlib.org is so helpful
 * @asyncsignalsafe if floating point isn't used
 * @vforksafe if floating point isn't used
 */
int __fmt(void *fn, void *arg, const char *format, va_list va, size_t *wrote) {
  long ld;
  void *p;
  double x;
  unsigned u;
  union U un;
  char ibuf[21];
  bool longdouble;
  unsigned long lu;
  struct FPBits fpb;
  wchar_t charbuf[1];
  const char *alphabet;
  unsigned char signbit, log2base;
  int c, k, i1, bw, rc, bex, prec1, decpt;
  int (*out)(const char *, void *, size_t);
  char *se, *s0, *s, *q, qchar, special[8], digits[18];
  int d, w, n, sign, prec, flags, width, lasterr;

  x = 0;
  lasterr = errno;
  out = fn ? fn : (void *)__fmt_noop;

  while (*format) {
    if (*format != '%') {
      for (n = 1; format[n]; ++n) {
        if (format[n] == '%')
          break;
      }
      if (out(format, arg, n) == -1)
        return -1;
      format += n;
      continue;
    }

    if (!IsTiny()) {
      if (format[1] == 's') {  // FAST PATH: PLAIN STRING
        s = va_arg(va, char *);
        if (!s)
          s = "(null)";
        if (out(s, arg, strlen(s)) == -1)
          return -1;
        format += 2;
        continue;
      } else if (format[1] == 'd') {  // FAST PATH: PLAIN INTEGER
        d = va_arg(va, int);
        if (out(ibuf, arg, FormatInt32(ibuf, d) - ibuf) == -1)
          return -1;
        format += 2;
        continue;
      } else if (format[1] == 'u') {  // FAST PATH: PLAIN UNSIGNED
        u = va_arg(va, unsigned);
        if (out(ibuf, arg, FormatUint32(ibuf, u) - ibuf) == -1)
          return -1;
        format += 2;
        continue;
      } else if (format[1] == 'x') {  // FAST PATH: PLAIN HEX
        u = va_arg(va, unsigned);
        if (out(ibuf, arg, uint64toarray_radix16(u, ibuf)) == -1)
          return -1;
        format += 2;
        continue;
      } else if (format[1] == 'l' && format[2] == 'x') {
        lu = va_arg(va, unsigned long);  // FAST PATH: PLAIN LONG HEX
        if (out(ibuf, arg, uint64toarray_radix16(lu, ibuf)) == -1)
          return -1;
        format += 3;
        continue;
      } else if (format[1] == 'l' && format[2] == 'd') {
        ld = va_arg(va, long);  // FAST PATH: PLAIN LONG
        if (out(ibuf, arg, FormatInt64(ibuf, ld) - ibuf) == -1)
          return -1;
        format += 3;
        continue;
      } else if (format[1] == 'l' && format[2] == 'u') {
        lu = va_arg(va, unsigned long);  // FAST PATH: PLAIN UNSIGNED LONG
        if (out(ibuf, arg, FormatUint64(ibuf, lu) - ibuf) == -1)
          return -1;
        format += 3;
        continue;
      } else if (format[1] == '.' && format[2] == '*' && format[3] == 's') {
        n = va_arg(va, unsigned);  // FAST PATH: PRECISION STRING
        const char *s = va_arg(va, const char *);
        if (s) {
          n = strnlen(s, n);
        } else {
          s = "(null)";
          n = MIN(6, n);
        }
        if (out(s, arg, n) == -1)
          return -1;
        format += 4;
        continue;
      }
    }

    // GENERAL PATH
    format++;
    sign = 0;
    flags = 0;
  getflag:
    switch (*format++) {
      case '0':
        flags |= FLAGS_ZEROPAD;
        goto getflag;
      case '-':
        flags |= FLAGS_LEFT;
        goto getflag;
      case '+':
        sign = '+';
        flags |= FLAGS_PLUS;
        goto getflag;
      case ' ':
        sign = ' ';
        flags |= FLAGS_SPACE;
        goto getflag;
      case '#':
        flags |= FLAGS_HASH;
        goto getflag;
      case ',':
        flags |= FLAGS_GROUPING;
        goto getflag;
      case '`':
        flags |= FLAGS_REPR;
        // fallthrough
      case '\'':
        flags |= FLAGS_QUOTE;
        goto getflag;
      default:
        format--;
        break;
    }

    // evaluate width field
    width = 0;
    if (isdigit(*format)) {
      width = __fmt_atoi(&format);
    } else if (*format == '*') {
      w = va_arg(va, int);
      if (w < 0) {
        flags |= FLAGS_LEFT;  // reverse padding
        width = -w;
        sign = '-';
      } else {
        width = w;
      }
      format++;
    }

    // evaluate prec field
    prec = 0;
    if (*format == '.') {
      flags |= FLAGS_PRECISION;
      format++;
      if (isdigit(*format)) {
        prec = __fmt_atoi(&format);
      } else if (*format == '*') {
        prec = va_arg(va, int);
        format++;
      }
    }
    if (prec < 0) {
      prec = 0;
      flags &= ~FLAGS_PRECISION;
    }

    // evaluate length field
    signbit = 31;
    longdouble = false;
    switch (*format) {
      case 'j':  // intmax_t
        format++;
        signbit = sizeof(intmax_t) * 8 - 1;
        if (*format == 'j') {
          format++;
          signbit = sizeof(int128_t) * 8 - 1;
        }
        break;
      case 'l':
        if (format[1] == 'f' || format[1] == 'F') {
          format++;
          break;
        }
        if (format[1] == 'l')
          format++;
        // fallthrough
      case 't':  // ptrdiff_t
      case 'z':  // size_t
      case 'Z':  // size_t
        format++;
        signbit = 63;
        break;
      case 'L':  // long double
        format++;
#if !(LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024)
        longdouble = true;
#endif
        break;
      case 'h':
        format++;
        if (*format == 'h') {
          format++;
          signbit = 7;
        } else {
          signbit = 15;
        }
        break;
      default:
        break;
    }

    // evaluate specifier
    qchar = '"';
    log2base = 0;
    alphabet = "0123456789abcdefpx";
    d = *format++;
#if !USE_GDTOA
    if (longdouble && strchr("aefgAEFG", d) && d) {
      (void)va_arg(va, long double);
      p = "?";
      signbit = 0;
      flags &= FLAGS_LEFT;
      goto FormatString;
    }
#endif
    switch (d) {
      case 'p':
        flags |= FLAGS_HASH;
        log2base = 4;
        signbit = 63;
        goto FormatNumber;
      case 'X':
        alphabet = "0123456789ABCDEFPX";
        // fallthrough
      case 'x':
        log2base = 4;
        goto FormatNumber;
      case 'B':
      case 'b':
        log2base = 1;
        alphabet = (d == 'b' ? "0123456789abcdefpb" : "0123456789ABCDEFPB");
        goto FormatNumber;
      case 'o':
        log2base = 3;
        goto FormatNumber;
      case 'd':
      case 'i':
        flags |= FLAGS_ISSIGNED;
        // fallthrough
      case 'u': {
        uint128_t value;
        flags &= ~FLAGS_HASH;  // no hash for dec format
      FormatNumber:
        if (signbit > 63) {
          value = va_arg(va, uint128_t);
        } else {
          value = va_arg(va, uint64_t);
        }
        if (__fmt_ntoa(out, arg, value, signbit, log2base, prec, width, flags,
                       alphabet) == -1) {
          return -1;
        }
        break;
      }
      case 'C':
        signbit = 63;
        // fallthrough
      case 'c':
        if ((charbuf[0] = va_arg(va, int))) {
          p = charbuf;
          qchar = '\'';
          flags |= FLAGS_PRECISION;
          prec = 1;
          goto FormatString;
        } else if (flags & (FLAGS_QUOTE | FLAGS_REPR)) {
          p = "'\\0'";
          flags &= ~(FLAGS_QUOTE | FLAGS_REPR | FLAGS_HASH);
          goto FormatString;
        } else if (flags & FLAGS_HASH) {
          flags &= ~FLAGS_HASH;
          p = " ";
          goto FormatString;
        } else {
          __FMT_PUT('\0');
          break;
        }
      case 'm':
        p = strerror(lasterr);
        signbit = 0;
        goto FormatString;
      case 'r':
        // undocumented %r specifier
        // used for good carriage return
        // helps integrate loggers with repls
        if (!__ttyconf.replstderr) {
          break;
        } else {
          p = "\r\e[K";
          goto FormatString;
        }
      case 'S':
        // Specified by POSIX to be equivalent to %ls
        signbit = 63;
        goto FormatStringPNotFetchedYet;
      case 'q':
        flags |= FLAGS_QUOTE;
        // fallthrough
      case 's':
      FormatStringPNotFetchedYet:
        p = va_arg(va, void *);
      FormatString:
        if (__fmt_stoa(out, arg, p, flags, prec, width, signbit, qchar) == -1) {
          return -1;
        }
        break;
      case 'n':
        switch (signbit) {
          case 7:
            *va_arg(va, int8_t *) = *wrote;
            break;
          case 15:
            *va_arg(va, int16_t *) = *wrote;
            break;
          case 31:
            *va_arg(va, int32_t *) = *wrote;
            break;
          case 63:
            *va_arg(va, int64_t *) = *wrote;
            break;
          case 127:
            *va_arg(va, int128_t *) = *wrote;
            break;
          default:
            npassert(false);
        }
        break;

      case 'F':
      case 'f':
        if (!(flags & FLAGS_PRECISION))
          prec = 6;
        if (!longdouble) {
          x = va_arg(va, double);
          s = s0 = __fmt_dtoa(x, 3, prec, &decpt, &fpb.sign, &se, digits);
          if (decpt == 9999) {
            if (s && s[0] == 'N') {
              fpb.kind = STRTOG_NaN;
            } else {
              fpb.kind = STRTOG_Infinite;
            }
          }
#if USE_GDTOA
        } else {
          un.ld = va_arg(va, long double);
          __fmt_ldfpbits(&un, &fpb);
          s = s0 = gdtoa(&fpb.fpi, fpb.ex, fpb.bits, &fpb.kind, 3, prec, &decpt,
                         &se);
#else
        } else {
          __builtin_unreachable();  // handled earlier
#endif
        }
        if (s0 == NULL)
          return -1;
        if (decpt == 9999 || decpt == -32768) {
        FormatDecpt9999Or32768:
          __fmt_freedtoa(s0, digits);
          bzero(special, sizeof(special));
          s = q = special;
          if (fpb.sign) {
            *q++ = '-';
          } else if (flags & FLAGS_PLUS) {
            *q++ = '+';
          } else if (flags & FLAGS_SPACE) {
            *q++ = ' ';
          }
          memcpy(q,
                 kSpecialFloats[(fpb.kind & STRTOG_Retmask) == STRTOG_NaN]
                               [d >= 'a'],
                 4);
          flags &= ~(FLAGS_PRECISION | FLAGS_PLUS | FLAGS_HASH | FLAGS_SPACE);
          prec = 0;
          rc = __fmt_stoa(out, arg, s, flags, prec, width, signbit, qchar);
          if (rc == -1)
            return -1;
          break;
        }
      FormatReal:
        if (fpb.sign /* && (x || sign) */)
          sign = '-';
        if (prec > 0)
          width -= prec;
        if (width > 0) {
          if (sign)
            --width;
          if (decpt <= 0) {
            --width;
            if (prec > 0)
              --width;
          } else {
            if (s == se)
              decpt = 1;
            width -= decpt;
            if (prec > 0 || (flags & FLAGS_HASH))
              --width;
          }
        }
        if (width > 0 && !(flags & FLAGS_LEFT)) {
          if ((flags & FLAGS_ZEROPAD)) {
            if (sign)
              __FMT_PUT(sign);
            sign = 0;
            do
              __FMT_PUT('0');
            while (--width > 0);
          } else
            do
              __FMT_PUT(' ');
            while (--width > 0);
        }
        if (sign)
          __FMT_PUT(sign);
        if (decpt <= 0) {
          __FMT_PUT('0');
          if (prec > 0 || (flags & FLAGS_HASH))
            __FMT_PUT('.');
          while (decpt < 0) {
            __FMT_PUT('0');
            prec--;
            decpt++;
          }
        } else {
          do {
            if ((c = *s)) {
              s++;
            } else {
              c = '0';
            }
            __FMT_PUT(c);
          } while (--decpt > 0);
          if (prec > 0 || (flags & FLAGS_HASH))
            __FMT_PUT('.');
        }
        while (--prec >= 0) {
          if ((c = *s)) {
            s++;
          } else {
            c = '0';
          }
          __FMT_PUT(c);
        }
        while (--width >= 0)
          __FMT_PUT(' ');
        __fmt_freedtoa(s0, digits);
        break;

      case 'G':
      case 'g':
        if (!(flags & FLAGS_PRECISION))
          prec = 6;
        if (prec < 1)
          prec = 1;
        if (!longdouble) {
          x = va_arg(va, double);
          s = s0 = __fmt_dtoa(x, 2, prec, &decpt, &fpb.sign, &se, digits);
          if (decpt == 9999) {
            if (s && s[0] == 'N') {
              fpb.kind = STRTOG_NaN;
            } else {
              fpb.kind = STRTOG_Infinite;
            }
          }
#if USE_GDTOA
        } else {
          un.ld = va_arg(va, long double);
          __fmt_ldfpbits(&un, &fpb);
          s = s0 = gdtoa(&fpb.fpi, fpb.ex, fpb.bits, &fpb.kind, prec ? 2 : 0,
                         prec, &decpt, &se);
#else
        } else {
          __builtin_unreachable();  // handled earlier
#endif
        }
        if (s0 == NULL)
          return -1;
        if (decpt == 9999 || decpt == -32768)
          goto FormatDecpt9999Or32768;
        c = se - s;
        prec1 = prec;
        if (!prec) {
          prec = c;
          prec1 = c + (s[1] || (flags & FLAGS_HASH) ? 5 : 4);
          // %.0g gives 10 rather than 1e1
        }
        if (decpt > -4 && decpt <= prec1) {
          if ((flags & FLAGS_HASH))
            prec -= decpt;
          else
            prec = c - decpt;
          if (prec < 0)
            prec = 0;
          goto FormatReal;
        }
        d -= 2;
        if (!(flags & FLAGS_HASH) && prec > c)
          prec = c;
        --prec;
        goto FormatExpo;

      case 'e':
      case 'E':
        if (!(flags & FLAGS_PRECISION))
          prec = 6;
        if (prec < 0)
          prec = 0;
        if (!longdouble) {
          x = va_arg(va, double);
          s = s0 = __fmt_dtoa(x, 2, prec + 1, &decpt, &fpb.sign, &se, digits);
          if (decpt == 9999) {
            if (s && s[0] == 'N') {
              fpb.kind = STRTOG_NaN;
            } else {
              fpb.kind = STRTOG_Infinite;
            }
          }
#if USE_GDTOA
        } else {
          un.ld = va_arg(va, long double);
          __fmt_ldfpbits(&un, &fpb);
          s = s0 = gdtoa(&fpb.fpi, fpb.ex, fpb.bits, &fpb.kind, prec ? 2 : 0,
                         prec + 1, &decpt, &se);
#else
        } else {
          __builtin_unreachable();  // handled earlier
#endif
        }
        if (s0 == NULL)
          return -1;
        if (decpt == 9999 || decpt == -32768)
          goto FormatDecpt9999Or32768;
      FormatExpo:
        if (fpb.sign /* && (x || sign) */)
          sign = '-';
        if ((width -= prec + 5) > 0) {
          if (sign)
            --width;
          if (prec || (flags & FLAGS_HASH))
            --width;
        }
        if ((c = --decpt) < 0)
          c = -c;
        while (c >= 100) {
          --width;
          c /= 10;
        }
        if (width > 0 && !(flags & FLAGS_LEFT)) {
          if ((flags & FLAGS_ZEROPAD)) {
            if (sign)
              __FMT_PUT(sign);
            sign = 0;
            do
              __FMT_PUT('0');
            while (--width > 0);
          } else
            do
              __FMT_PUT(' ');
            while (--width > 0);
        }
        if (sign)
          __FMT_PUT(sign);
        __FMT_PUT(*s++);
        if (prec || (flags & FLAGS_HASH))
          __FMT_PUT('.');
        while (--prec >= 0) {
          if ((c = *s)) {
            s++;
          } else {
            c = '0';
          }
          __FMT_PUT(c);
        }
        __FMT_PUT(d);
        if (decpt < 0) {
          __FMT_PUT('-');
          decpt = -decpt;
        } else {
          __FMT_PUT('+');
        }
        for (c = 2, k = 10; 10 * k <= decpt; c++, k *= 10) {
          donothing;
        }
        for (;;) {
          i1 = decpt / k;
          __FMT_PUT(i1 + '0');
          if (--c <= 0)
            break;
          decpt -= i1 * k;
          decpt *= 10;
        }
        while (--width >= 0) {
          __FMT_PUT(' ');
        }
        __fmt_freedtoa(s0, digits);
        break;

      case 'A':
        alphabet = "0123456789ABCDEFPX";
        goto FormatBinary;
      case 'a':
        alphabet = "0123456789abcdefpx";
      FormatBinary:
        if (!longdouble) {
          un.d = va_arg(va, double);
          __fmt_dfpbits(&un, &fpb);
#if USE_GDTOA
        } else {
          un.ld = va_arg(va, long double);
          __fmt_ldfpbits(&un, &fpb);
#else
        } else {
          __builtin_unreachable();  // handled earlier
#endif
        }
        if ((fpb.kind & STRTOG_Retmask) == STRTOG_Infinite ||
            (fpb.kind & STRTOG_Retmask) == STRTOG_NaN) {
          s0 = 0;
          goto FormatDecpt9999Or32768;
        }
        prec1 = __fmt_fpiprec(&fpb);
        if ((flags & FLAGS_PRECISION) && prec < prec1) {
          prec1 = __fmt_bround(&fpb, prec, prec1);
        }
        bw = 1;
        bex = fpb.ex + 4 * prec1;
        if (bex) {
          if ((i1 = bex) < 0)
            i1 = -i1;
          while (i1 >= 10) {
            ++bw;
            i1 /= 10;
          }
        }
        if (fpb.sign /* && (sign || (fpb.kind & STRTOG_Retmask) != STRTOG_Zero) */) {
          sign = '-';
        }
        if ((width -= bw + 5) > 0) {
          if (sign)
            --width;
          if (prec1 || (flags & FLAGS_HASH))
            --width;
        }
        if ((width -= MAX(prec, prec1)) > 0 && !(flags & FLAGS_LEFT) &&
            !(flags & FLAGS_ZEROPAD)) {
          do
            __FMT_PUT(' ');
          while (--width > 0);
        }
        if (sign)
          __FMT_PUT(sign);
        __FMT_PUT('0');
        __FMT_PUT(alphabet[17]);  // x or X
        if ((flags & FLAGS_ZEROPAD) && width > 0 && !(flags & FLAGS_LEFT)) {
          do
            __FMT_PUT('0');
          while (--width > 0);
        }
        i1 = prec1 & 7;
        k = prec1 >> 3;
        __FMT_PUT(alphabet[(fpb.bits[k] >> 4 * i1) & 0xf]);

        // decimal-point character appears if the precision isn't 0
        // or the # flag is specified
        if (prec1 > 0 || prec > 0 || (flags & FLAGS_HASH)) {
          __FMT_PUT('.');
        }

        while (prec1 > 0) {
          if (--i1 < 0) {
            if (--k < 0)
              break;
            i1 = 7;
          }
          __FMT_PUT(alphabet[(fpb.bits[k] >> 4 * i1) & 0xf]);
          --prec1;
          --prec;
        }
        while (prec-- > 0) {
          __FMT_PUT('0');
        }
        __FMT_PUT(alphabet[16]);  // p or P
        if (bex < 0) {
          __FMT_PUT('-');
          bex = -bex;
        } else {
          __FMT_PUT('+');
        }
        for (c = 1; 10 * c <= bex; c *= 10) {
          donothing;
        }
        for (;;) {
          i1 = bex / c;
          __FMT_PUT('0' + i1);
          if (!--bw)
            break;
          bex -= i1 * c;
          bex *= 10;
        }
        while (--width >= 0) {
          __FMT_PUT(' ');
        }
        break;

      case '%':
        __FMT_PUT('%');
        break;
      default:
        __FMT_PUT(format[-1]);
        break;
    }
  }

  return 0;
}
