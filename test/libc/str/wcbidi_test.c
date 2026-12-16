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
#include "libc/str/str.h"
#include "libc/str/unicode.h"
#include "libc/testlib/testlib.h"

static const wchar_t *bidi(const wchar_t *s, int base) {
  static wchar_t b[128];
  wcscpy(b, s);
  EXPECT_NE(-1, wcsbidi(b, wcslen(b), base));
  return b;
}

#define EXPECT_BIDI(WANT, TEXT, BASE) \
  EXPECT_EQ(0, wcscmp(WANT, bidi(TEXT, BASE)))

TEST(wcbidi, test) {
  EXPECT_EQ(kBidiL, wcbidi('a'));
  EXPECT_EQ(kBidiL, wcbidi('Z'));
  EXPECT_EQ(kBidiL, wcbidi(0x4e00));
  EXPECT_EQ(kBidiL, wcbidi(0x20000));
  EXPECT_EQ(kBidiR, wcbidi(0x05d0));
  EXPECT_EQ(kBidiR, wcbidi(0x200f));
  EXPECT_EQ(kBidiAL, wcbidi(0x0627));
  EXPECT_EQ(kBidiEN, wcbidi('0'));
  EXPECT_EQ(kBidiES, wcbidi('+'));
  EXPECT_EQ(kBidiET, wcbidi('$'));
  EXPECT_EQ(kBidiAN, wcbidi(0x0660));
  EXPECT_EQ(kBidiCS, wcbidi(','));
  EXPECT_EQ(kBidiNSM, wcbidi(0x05b8));
  EXPECT_EQ(kBidiNSM, wcbidi(0xe0100));
  EXPECT_EQ(kBidiBN, wcbidi(0));
  EXPECT_EQ(kBidiBN, wcbidi(0xffff));
  EXPECT_EQ(kBidiBN, wcbidi(0x10fffe));
  EXPECT_EQ(kBidiB, wcbidi('\n'));
  EXPECT_EQ(kBidiS, wcbidi('\t'));
  EXPECT_EQ(kBidiWS, wcbidi(' '));
  EXPECT_EQ(kBidiON, wcbidi('!'));
  EXPECT_EQ(kBidiLRE, wcbidi(0x202a));
  EXPECT_EQ(kBidiRLO, wcbidi(0x202e));
  EXPECT_EQ(kBidiLRI, wcbidi(0x2066));
  EXPECT_EQ(kBidiPDI, wcbidi(0x2069));
  EXPECT_EQ(kBidiON, wcbidi(-1));
  EXPECT_EQ(kBidiON, wcbidi(0x110000));
}

TEST(wcmirror, test) {
  EXPECT_EQ(')', wcmirror('('));
  EXPECT_EQ('(', wcmirror(')'));
  EXPECT_EQ('<', wcmirror('>'));
  EXPECT_EQ(0xbb, wcmirror(0xab));
  EXPECT_EQ('a', wcmirror('a'));
  EXPECT_EQ((wchar_t)-1, wcmirror(-1));
}

TEST(wcsdir, test) {
  EXPECT_EQ(-1, wcsdir(L"", 0));
  EXPECT_EQ(-1, wcsdir(L"123!", 4));
  EXPECT_EQ(0, wcsdir(L"1 a\u05d0", 4));
  EXPECT_EQ(1, wcsdir(L"1 \u05d0a", 4));
  EXPECT_EQ(1, wcsdir(L"\u2066a\u2069\u05d0", 4));
}

TEST(wcsbidi, leftToRight_isUnchanged) {
  EXPECT_BIDI(L"", L"", -1);
  EXPECT_BIDI(L"hello (world) 42", L"hello (world) 42", -1);
}

TEST(wcsbidi, hebrew) {
  EXPECT_BIDI(L"\u05d2\u05d1\u05d0", L"\u05d0\u05d1\u05d2", -1);
  // in an english sentence
  EXPECT_BIDI(L"say \u05d1\u05d0!", L"say \u05d0\u05d1!", -1);
  // punctuation goes on the left in a hebrew sentence
  EXPECT_BIDI(L"!\u05d1\u05d0", L"\u05d0\u05d1!", -1);
}

TEST(wcsbidi, bracketsAreMirrored_numbersAreNotReversed) {
  EXPECT_BIDI(L"42 (\u05d2) \u05d1\u05d0", L"\u05d0\u05d1 (\u05d2) 42", -1);
}

TEST(wcsbidi, vowelsStayAfterTheirLetter) {
  // shin, shin dot, qamats, lamed, vav, holam, final mem
  EXPECT_BIDI(L"\u05dd\u05d5\u05b9\u05dc\u05e9\u05c1\u05b8",
              L"\u05e9\u05c1\u05b8\u05dc\u05d5\u05b9\u05dd", -1);
}

TEST(wcsbidi, joinedEmojiStaysTogether) {
  EXPECT_BIDI(L"\U0001f469\u200d\U0001f4bb\u05d0",
              L"\u05d0\U0001f469\u200d\U0001f4bb", -1);
}

TEST(wcsbidilevels, nestedIsolateAndNumber) {
  unsigned char got[6];
  static const unsigned char want[6] = {1, 1, 2, 1, 1, 2};
  EXPECT_EQ(1, wcsbidilevels(L"\u05d0\u2066a\u2069 1", 6, -1, got));
  EXPECT_EQ(0, memcmp(want, got, 6));
}
