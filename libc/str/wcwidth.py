#!/usr/bin/env python3
"""Prints C source for wcwidth() using a two-level bitmap table.

Usage: python3 libc/str/wcwidth.py >libc/str/wcwidth.c

The Unicode data comes from the unicodedata module of whichever Python
runs this script, so use the newest Python you have: each Python
release ships one Unicode version (3.15 has Unicode 17.0).

The generated function returns:

  -1  for C0 and C1 control codes, DEL, noncharacters ending in
      FFFE or FFFF, and values that aren't Unicode (negative or
      above 0x10FFFF), as POSIX requires for nonprintable characters
   0  for NUL, combining marks (Mn, Me), format characters (Cf), and
      Hangul medial vowels and final consonants (U+1160..U+11FF and
      U+D7B0..U+D7FF), which join a preceding syllable
   2  for East Asian Wide (W) and Fullwidth (F) characters, which
      includes emoji with emoji presentation
   1  for everything else, including unassigned code points, except
      that unassigned code points in blocks reserved for CJK default
      to 2, as EastAsianWidth.txt says

Like glibc, the soft hyphen and the prepended concatenation marks
(e.g. U+0600 ARABIC NUMBER SIGN) are visible format characters and so
get a width of 1.

How the table works: planes 0 and 1 are cut into pages of 2**n code
points. Each page becomes a bitmap, identical bitmaps are stored once,
and an index holds one byte per page naming its bitmap. Most pages are
all zeros or all ones, so they share a single copy. A lookup is two
loads and no branches. The planes above 1 hold only a few long runs,
so they're plain range comparisons.
"""

import sys
import unicodedata

MAXCHAR = 0x10FFFF
TRIE_LIMIT = 0x1FFFF  # planes 0 and 1 go in the tables
VERSION = unicodedata.unidata_version

# Format characters that are visible, so they get a width of one: the
# soft hyphen, and Unicode's Prepended_Concatenation_Mark property
# (PropList.txt), which the unicodedata module doesn't expose.
VISIBLE_FORMAT = {0x00AD, 0x06DD, 0x070F, 0x0890, 0x0891, 0x08E2, 0x110BD, 0x110CD}
VISIBLE_FORMAT.update(range(0x0600, 0x0606))


def is_invalid(c):
    """Code points the C code rejects with -1 before any table lookup."""
    return c < 0xA0 and not (0x20 <= c < 0x7F) and c != 0 or (c & 0xFFFE) == 0xFFFE


def is_zero_width(c):
    if is_invalid(c):
        return False
    if c == 0:
        return True
    if 0x1160 <= c <= 0x11FF or 0xD7B0 <= c <= 0xD7FF:
        return True
    k = unicodedata.category(chr(c))
    if k in ("Mn", "Me"):
        return True
    return k == "Cf" and c not in VISIBLE_FORMAT


def is_wide(c):
    if is_invalid(c) or is_zero_width(c):
        return False
    return unicodedata.east_asian_width(chr(c)) in ("W", "F")


def ranges(pred, lo, hi):
    out = []
    start = None
    for c in range(lo, hi + 2):
        hit = c <= hi and pred(c)
        if hit and start is None:
            start = c
        elif not hit and start is not None:
            out.append((start, c - 1))
            start = None
    return out


def wrap(items, indent, width=80):
    lines = []
    line = ""
    for item in items:
        piece = item + ","
        if line and len(indent) + len(line) + 1 + len(piece) > width:
            lines.append(indent + line)
            line = piece
        else:
            line = piece if not line else line + " " + piece
    if line:
        lines.append(indent + line)
    return "\n".join(lines)


class Trie:
    def __init__(self, name, pred):
        self.name = name
        self.pred = pred
        best = None
        for shift in (6, 7, 8, 9):
            index, pages = self.build(shift)
            if len(pages) > 256:
                continue  # index entries must fit in a byte
            size = len(index) + sum(len(p) for p in pages)
            if best is None or size < best[0]:
                best = (size, shift, index, pages)
        if best is None:
            sys.exit("wcwidth.py: %s needs more than 256 pages" % name)
        self.size, self.shift, self.index, self.pages = best

    def build(self, shift):
        span = 1 << shift
        seen = {}
        index = []
        for base in range(0, TRIE_LIMIT + 1, span):
            page = bytes(
                sum(self.pred(base + i + j) << j for j in range(8))
                for i in range(0, span, 8))
            index.append(seen.setdefault(page, len(seen)))
        return index, list(seen)

    def tables(self):
        index = [str(x) for x in self.index]
        data = [str(b) for page in self.pages for b in page]
        return (
            "// %d bytes: %d distinct pages of %d code points\n"
            % (self.size, len(self.pages), 1 << self.shift)
            + "static const unsigned char %sIndex[%d] = {\n" % (self.name, len(index))
            + wrap(index, "    ")
            + "\n};\n"
            "static const unsigned char %sPages[%d] = {\n" % (self.name, len(data))
            + wrap(data, "    ")
            + "\n};\n"
        )

    def lookup(self, c):
        return "(%sPages[(%sIndex[%s >> %d] << %d) + ((%s & %d) >> 3)] >> (%s & 7)) & 1" % (
            self.name, self.name, c, self.shift, self.shift - 3,
            c, (1 << self.shift) - 1, c)

    def beyond(self, c):
        rs = ranges(self.pred, TRIE_LIMIT + 1, MAXCHAR)
        if not rs:
            return "0"
        return " ||\n      ".join(
            "%s == %s" % (c, "0x%x" % a) if a == b else
            "(0x%x <= %s && %s <= 0x%x)" % (a, c, c, b) for a, b in rs)


def main():
    zero = Trie("kZero", is_zero_width)
    wide = Trie("kWide", is_wide)
    sys.stdout.write(
        "// generated by libc/str/wcwidth.py from unicode %s\n" % VERSION
        + "// do not edit; rerun the script with a newer python instead\n"
        "#include \"libc/str/unicode.h\"\n"
        "\n"
        + zero.tables()
        + "\n"
        + wide.tables()
        + "\n"
        "/**\n"
        " * Returns monospace display width of character.\n"
        " *\n"
        " * @return 0 for NUL, combining marks and format characters, 2 for\n"
        " *     East Asian wide and fullwidth characters (e.g. CJK, emoji),\n"
        " *     -1 for control codes, noncharacters and values that aren't\n"
        " *     Unicode, and 1 for everything else\n"
        " */\n"
        "int wcwidth(wchar_t wc) {\n"
        "  unsigned c = wc;\n"
        "  if (c < 0xff) // latin-1 is 1 except control codes and nul\n"
        "    return ((c + 1) & 0x7f) >= 0x21 ? 1 : c ? -1 : 0;\n"
        "  if (c > 0x10ffff || (c & 0xfffe) == 0xfffe)\n"
        "    return -1;\n"
        "  if (c <= 0x%x) {\n" % TRIE_LIMIT
        + "    if (%s)\n" % zero.lookup("c")
        + "      return 0;\n"
        "    if (%s)\n" % wide.lookup("c")
        + "      return 2;\n"
        "    return 1;\n"
        "  }\n"
        "  if (%s)\n" % zero.beyond("c")
        + "    return 0;\n"
        "  if (%s)\n" % wide.beyond("c")
        + "    return 2;\n"
        "  return 1;\n"
        "}\n"
    )


if __name__ == "__main__":
    main()
