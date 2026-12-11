// -*- mode:c++; indent-tabs-mode:nil; c-basic-offset:4; coding:utf-8 -*-
// vi: set et ft=cpp ts=4 sts=4 sw=4 fenc=utf-8 :vi
//
// Copyright 2026 Justin Alexander Roberts Tunney
//
// Permission to use, copy, modify, and/or distribute this software for
// any purpose with or without fee is hereby granted, provided that the
// above copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
// WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE
// AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
// DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR
// PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
// TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
// PERFORMANCE OF THIS SOFTWARE.

#include "utf8.h"

#include "libc/str/str.h"
#include "libc/str/thompike.h"
#include "string.h"
#include "wstring.h"

namespace ctl {

wstring
widen(const string_view s) noexcept
{
    wstring res;
    res.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        wint_t x = s[i++] & 0xff;
        if (x >= 0300) {
            wint_t a = ThomPikeByte(x);
            size_t m = ThomPikeLen(x) - 1;
            if (i + m <= s.size()) {
                for (size_t j = 0;;) {
                    wint_t b = s[i + j] & 0xff;
                    if (!ThomPikeCont(b))
                        break;
                    a = ThomPikeMerge(a, b);
                    if (++j == m) {
                        x = a;
                        i += j;
                        break;
                    }
                }
            }
        }
        res += x;
    }
    return res;
}

string
narrow(const wstring_view s) noexcept
{
    string res;
    res.reserve(s.size());
    for (wchar_t c : s) {
        uint64_t w = tpenc(c);
        do
            res += w & 255;
        while ((w >>= 8));
    }
    return res;
}

} // namespace ctl
