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

#include "wstring_view.h"

namespace ctl {

static bool
same(const wchar_t* a, const wchar_t* b, size_t n) noexcept
{
    for (size_t i = 0; i < n; ++i)
        if (a[i] != b[i])
            return false;
    return true;
}

static bool
has(const wstring_view set, const wchar_t c) noexcept
{
    for (wchar_t x : set)
        if (x == c)
            return true;
    return false;
}

int
wstring_view::compare(const wstring_view s) const noexcept
{
    size_t m = n < s.n ? n : s.n;
    for (size_t i = 0; i < m; ++i)
        if (p[i] != s.p[i])
            return p[i] < s.p[i] ? -1 : +1;
    if (n == s.n)
        return 0;
    return n < s.n ? -1 : +1;
}

bool
wstring_view::operator==(const wstring_view s) const noexcept
{
    return n == s.n && same(p, s.p, n);
}

bool
wstring_view::operator!=(const wstring_view s) const noexcept
{
    return !(*this == s);
}

bool
wstring_view::starts_with(const wstring_view s) const noexcept
{
    return n >= s.n && same(p, s.p, s.n);
}

bool
wstring_view::ends_with(const wstring_view s) const noexcept
{
    return n >= s.n && same(p + n - s.n, s.p, s.n);
}

bool
wstring_view::contains(const wstring_view s) const noexcept
{
    return find(s) != npos;
}

wstring_view
wstring_view::substr(const size_t pos, size_t count) const noexcept
{
    if (pos > n)
        __builtin_trap();
    if (count > n - pos)
        count = n - pos;
    return wstring_view(p + pos, count);
}

size_t
wstring_view::find(const wchar_t c, const size_t pos) const noexcept
{
    for (size_t i = pos; i < n; ++i)
        if (p[i] == c)
            return i;
    return npos;
}

size_t
wstring_view::find(const wstring_view s, const size_t pos) const noexcept
{
    if (pos > n || s.n > n - pos)
        return npos;
    for (size_t i = pos; i <= n - s.n; ++i)
        if (same(p + i, s.p, s.n))
            return i;
    return npos;
}

size_t
wstring_view::find_first_of(const wchar_t c, const size_t pos) const noexcept
{
    return find(c, pos);
}

size_t
wstring_view::find_first_of(const wstring_view set,
                            const size_t pos) const noexcept
{
    for (size_t i = pos; i < n; ++i)
        if (has(set, p[i]))
            return i;
    return npos;
}

size_t
wstring_view::find_last_of(const wchar_t c, size_t pos) const noexcept
{
    if (!n)
        return npos;
    if (pos >= n)
        pos = n - 1;
    for (;;) {
        if (p[pos] == c)
            return pos;
        if (!pos)
            return npos;
        --pos;
    }
}

size_t
wstring_view::find_last_of(const wstring_view set, size_t pos) const noexcept
{
    if (!n)
        return npos;
    if (pos >= n)
        pos = n - 1;
    for (;;) {
        if (has(set, p[pos]))
            return pos;
        if (!pos)
            return npos;
        --pos;
    }
}

} // namespace ctl
