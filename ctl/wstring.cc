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

#include "wstring.h"

#include <stdckdint.h>
#include <stdint.h>
#include <stdlib.h>

#include "string.h"

namespace ctl {

static size_t
wadd(size_t a, size_t b) noexcept
{
    size_t c;
    if (ckd_add(&c, a, b))
        __builtin_trap();
    return c;
}

static wstring
concat(const wstring_view a, const wstring_view b) noexcept
{
    wstring res;
    res.reserve(wadd(a.n, b.n));
    res.append(a);
    res.append(b);
    return res;
}

wstring
wstring::operator+(const wchar_t c) const noexcept
{
    return concat(*this, wstring_view(&c, 1));
}

wstring
wstring::operator+(const wstring_view s) const noexcept
{
    return concat(*this, s);
}

static void
wcopy(wchar_t* dst, const wchar_t* src, size_t n) noexcept
{
    for (size_t i = 0; i < n; ++i)
        dst[i] = src[i];
}

static void
wfill(wchar_t* dst, wchar_t c, size_t n) noexcept
{
    for (size_t i = 0; i < n; ++i)
        dst[i] = c;
}

// copies n characters from src to dst, where they may overlap
static void
wmove(wchar_t* dst, const wchar_t* src, size_t n) noexcept
{
    if (dst < src) {
        for (size_t i = 0; i < n; ++i)
            dst[i] = src[i];
    } else if (dst > src) {
        for (size_t i = n; i--;)
            dst[i] = src[i];
    }
}

// returns true if s points somewhere inside our allocation
static bool
overlaps(const wchar_t* p, size_t c, const wstring_view s) noexcept
{
    uintptr_t a = (uintptr_t)p;
    uintptr_t b = (uintptr_t)s.p;
    return p && s.n && b >= a && (b - a) / sizeof(wchar_t) <= c;
}

wstring::wstring(const wstring_view s) noexcept : wstring()
{
    append(s);
}

wstring::wstring(const wstring& s) noexcept : wstring()
{
    append(s);
}

wstring::wstring(const size_t n, const wchar_t c) noexcept : wstring()
{
    append(c, n);
}

wstring::~wstring() noexcept
{
    free(p_);
}

wstring&
wstring::operator=(wstring s) noexcept
{
    swap(s);
    return *this;
}

const wchar_t*
wstring::c_str() const noexcept
{
    return data();
}

void
wstring::reserve(size_t c2) noexcept
{
    if (c2 <= c_)
        return;
    size_t bytes;
    if (ckd_mul(&bytes, wadd(c2, 1), sizeof(wchar_t)))
        __builtin_trap();
    wchar_t* p2 = (wchar_t*)realloc(p_, bytes);
    if (!p2)
        __builtin_trap();
    p2[n_] = 0;
    p_ = p2;
    c_ = c2;
}

// ensures there's room for `extra` more characters
void
wstring::grow(const size_t extra) noexcept
{
    size_t need = wadd(n_, extra);
    if (need <= c_)
        return;
    size_t c2 = wadd(c_, c_ / 2);
    if (c2 < need)
        c2 = need;
    if (c2 < 7)
        c2 = 7;
    reserve(c2);
}

void
wstring::resize(const size_t n2, const wchar_t c) noexcept
{
    if (n2 > n_) {
        append(c, n2 - n_);
    } else if (n2 < n_) {
        n_ = n2;
        p_[n_] = 0;
    }
}

void
wstring::append(const wchar_t c) noexcept
{
    grow(1);
    p_[n_++] = c;
    p_[n_] = 0;
}

void
wstring::append(const wchar_t c, const size_t n) noexcept
{
    if (!n)
        return;
    grow(n);
    wfill(p_ + n_, c, n);
    n_ += n;
    p_[n_] = 0;
}

void
wstring::append(const wchar_t* s, const size_t n) noexcept
{
    if (!n)
        return;
    if (overlaps(p_, c_, wstring_view(s, n))) {
        size_t off = s - p_;
        grow(n);
        s = p_ + off;
    } else {
        grow(n);
    }
    wcopy(p_ + n_, s, n);
    n_ += n;
    p_[n_] = 0;
}

void
wstring::append(const wstring_view s, size_t pos, size_t count) noexcept
{
    append(s.substr(pos, count));
}

void
wstring::pop_back() noexcept
{
    if (!n_)
        __builtin_trap();
    p_[--n_] = 0;
}

wstring
wstring::substr(const size_t pos, const size_t count) const noexcept
{
    return wstring(wstring_view(*this).substr(pos, count));
}

wstring&
wstring::replace(const size_t pos, size_t count, const wstring_view s) noexcept
{
    if (pos > n_)
        __builtin_trap();
    if (count > n_ - pos)
        count = n_ - pos;
    if (overlaps(p_, c_, s))
        return replace(pos, count, wstring(s));
    size_t tail = n_ - pos - count;
    if (s.n > count)
        grow(s.n - count);
    if (s.n != count)
        wmove(p_ + pos + s.n, p_ + pos + count, tail);
    wcopy(p_ + pos, s.p, s.n);
    n_ = pos + s.n + tail;
    if (p_)
        p_[n_] = 0;
    return *this;
}

wstring&
wstring::insert(const size_t pos, const wstring_view s) noexcept
{
    return replace(pos, 0, s);
}

wstring&
wstring::erase(const size_t pos, const size_t count) noexcept
{
    return replace(pos, count, wstring_view());
}

} // namespace ctl
