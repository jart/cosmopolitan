// -*-mode:c++;indent-tabs-mode:nil;c-basic-offset:4;tab-width:8;coding:utf-8-*-
// vi: set et ft=cpp ts=4 sts=4 sw=4 fenc=utf-8 :vi
#ifndef CTL_WSTRING_VIEW_H_
#define CTL_WSTRING_VIEW_H_
#include "utility.h"

namespace ctl {

struct wstring_view
{
    const wchar_t* p;
    size_t n;

    using value_type = wchar_t;
    using size_type = size_t;
    using iterator = const wchar_t*;
    using const_iterator = const wchar_t*;
    static constexpr size_t npos = -1;

    static constexpr size_t length_of(const wchar_t* s) noexcept
    {
        size_t n = 0;
        while (s[n])
            ++n;
        return n;
    }

    constexpr wstring_view() noexcept : p(nullptr), n(0)
    {
    }

    constexpr wstring_view(const wchar_t* s) noexcept
      : p(s), n(s ? length_of(s) : 0)
    {
    }

    constexpr wstring_view(const wchar_t* s, const size_t n) noexcept
      : p(s), n(n)
    {
    }

    bool operator==(wstring_view) const noexcept;
    bool operator!=(wstring_view) const noexcept;
    bool contains(wstring_view) const noexcept;
    bool ends_with(wstring_view) const noexcept;
    bool starts_with(wstring_view) const noexcept;
    wstring_view substr(size_t = 0, size_t = npos) const noexcept;
    size_t find(wchar_t, size_t = 0) const noexcept;
    size_t find(wstring_view, size_t = 0) const noexcept;
    size_t find_first_of(wchar_t, size_t = 0) const noexcept;
    size_t find_first_of(wstring_view, size_t = 0) const noexcept;
    size_t find_last_of(wchar_t, size_t = npos) const noexcept;
    size_t find_last_of(wstring_view, size_t = npos) const noexcept;

    constexpr bool empty() const noexcept
    {
        return !n;
    }

    constexpr const wchar_t* data() const noexcept
    {
        return p;
    }

    constexpr size_t size() const noexcept
    {
        return n;
    }

    constexpr size_t length() const noexcept
    {
        return n;
    }

    constexpr const wchar_t& operator[](const size_t i) const noexcept
    {
        if (i >= n)
            __builtin_trap();
        return p[i];
    }

    constexpr void remove_prefix(const size_t count) noexcept
    {
        if (count > n)
            __builtin_trap();
        p += count;
        n -= count;
    }

    constexpr void remove_suffix(const size_t count) noexcept
    {
        if (count > n)
            __builtin_trap();
        n -= count;
    }

    constexpr const wchar_t& front() const noexcept
    {
        if (!n)
            __builtin_trap();
        return p[0];
    }

    constexpr const wchar_t& back() const noexcept
    {
        if (!n)
            __builtin_trap();
        return p[n - 1];
    }

    constexpr const_iterator begin() const noexcept
    {
        return p;
    }

    constexpr const_iterator end() const noexcept
    {
        return p + n;
    }

    constexpr const_iterator cbegin() const noexcept
    {
        return p;
    }

    constexpr const_iterator cend() const noexcept
    {
        return p + n;
    }

    int compare(wstring_view) const noexcept;

    bool operator<(const wstring_view s) const noexcept
    {
        return compare(s) < 0;
    }

    bool operator<=(const wstring_view s) const noexcept
    {
        return compare(s) <= 0;
    }

    bool operator>(const wstring_view s) const noexcept
    {
        return compare(s) > 0;
    }

    bool operator>=(const wstring_view s) const noexcept
    {
        return compare(s) >= 0;
    }
};

} // namespace ctl

#endif // CTL_WSTRING_VIEW_H_
