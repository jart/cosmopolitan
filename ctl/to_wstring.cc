// -*- mode:c++; indent-tabs-mode:nil; c-basic-offset:4; coding:utf-8 -*-
// vi: set et ft=cpp ts=4 sts=4 sw=4 fenc=utf-8 :vi
//
// Copyright 2024 Justine Alexandra Roberts Tunney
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

#include "string.h"
#include "wstring.h"

namespace ctl {

static wstring
widen(const string& s) noexcept
{
    wstring res;
    res.reserve(s.size());
    for (char c : s)
        res.append((wchar_t)(unsigned char)c);
    return res;
}

wstring
to_wstring(int x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(long x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(long long x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(unsigned x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(unsigned long x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(unsigned long long x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(float x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(double x) noexcept
{
    return widen(to_string(x));
}

wstring
to_wstring(long double x) noexcept
{
    return widen(to_string(x));
}

} // namespace ctl
