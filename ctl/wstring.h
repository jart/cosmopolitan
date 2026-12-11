// -*-mode:c++;indent-tabs-mode:nil;c-basic-offset:4;tab-width:8;coding:utf-8-*-
// vi: set et ft=cpp ts=4 sts=4 sw=4 fenc=utf-8 :vi
#ifndef CTL_WSTRING_H_
#define CTL_WSTRING_H_
#include "reverse_iterator.h"
#include "wstring_view.h"

namespace ctl {

// wide character string
//
// This is a plain heap allocated buffer. There's no small string
// optimization. A default constructed string doesn't allocate. When
// memory has been allocated, it always holds capacity() + 1 elements,
// so there's room for a nul terminator, which is always maintained.
class wstring
{
  public:
    using value_type = wchar_t;
    using size_type = size_t;
    using difference_type = ptrdiff_t;
    using pointer = value_type*;
    using const_pointer = const value_type*;
    using reference = value_type&;
    using const_reference = const value_type&;
    using iterator = pointer;
    using const_iterator = const_pointer;
    using reverse_iterator = ctl::reverse_iterator<iterator>;
    using const_reverse_iterator = ctl::reverse_iterator<const_iterator>;

    static constexpr size_t npos = -1;

    wstring() noexcept : p_(nullptr), n_(0), c_(0)
    {
    }

    wstring(ctl::wstring_view) noexcept;
    wstring(const wstring&) noexcept;
    explicit wstring(size_t, wchar_t = 0) noexcept;

    wstring(const wchar_t* const s) noexcept : wstring(ctl::wstring_view(s))
    {
    }

    wstring(const wchar_t* const s, const size_t n) noexcept
      : wstring(ctl::wstring_view(s, n))
    {
    }

    wstring(wstring&& s) noexcept : p_(s.p_), n_(s.n_), c_(s.c_)
    {
        s.p_ = nullptr;
        s.n_ = 0;
        s.c_ = 0;
    }

    ~wstring() noexcept;

    wstring& operator=(wstring) noexcept;
    const wchar_t* c_str() const noexcept;

    void pop_back() noexcept;
    void reserve(size_t) noexcept;
    void resize(size_t, wchar_t = 0) noexcept;
    void append(wchar_t) noexcept;
    void append(wchar_t, size_t) noexcept;
    void append(const wchar_t*, size_t) noexcept;
    void append(ctl::wstring_view, size_t, size_t = npos) noexcept;
    wstring& insert(size_t, ctl::wstring_view) noexcept;
    wstring& erase(size_t = 0, size_t = npos) noexcept;
    wstring substr(size_t = 0, size_t = npos) const noexcept;
    wstring& replace(size_t, size_t, ctl::wstring_view) noexcept;

    void swap(wstring& s) noexcept
    {
        ctl::swap(p_, s.p_);
        ctl::swap(n_, s.n_);
        ctl::swap(c_, s.c_);
    }

    void clear() noexcept
    {
        n_ = 0;
        if (p_)
            p_[0] = 0;
    }

    bool empty() const noexcept
    {
        return !n_;
    }

    wchar_t* data() noexcept
    {
        return p_ ? p_ : const_cast<wchar_t*>(L"");
    }

    const wchar_t* data() const noexcept
    {
        return p_ ? p_ : L"";
    }

    size_t size() const noexcept
    {
        return n_;
    }

    size_t length() const noexcept
    {
        return n_;
    }

    size_t capacity() const noexcept
    {
        return c_;
    }

    iterator begin() noexcept
    {
        return data();
    }

    const_iterator begin() const noexcept
    {
        return data();
    }

    const_iterator cbegin() const noexcept
    {
        return data();
    }

    iterator end() noexcept
    {
        return data() + n_;
    }

    const_iterator end() const noexcept
    {
        return data() + n_;
    }

    const_iterator cend() const noexcept
    {
        return data() + n_;
    }

    reverse_iterator rbegin() noexcept
    {
        return reverse_iterator(end());
    }

    const_reverse_iterator rbegin() const noexcept
    {
        return const_reverse_iterator(end());
    }

    const_reverse_iterator crbegin() const noexcept
    {
        return const_reverse_iterator(end());
    }

    reverse_iterator rend() noexcept
    {
        return reverse_iterator(begin());
    }

    const_reverse_iterator rend() const noexcept
    {
        return const_reverse_iterator(begin());
    }

    const_reverse_iterator crend() const noexcept
    {
        return const_reverse_iterator(begin());
    }

    wchar_t& front() noexcept
    {
        return (*this)[0];
    }

    const wchar_t& front() const noexcept
    {
        return (*this)[0];
    }

    wchar_t& back() noexcept
    {
        return (*this)[n_ - 1];
    }

    const wchar_t& back() const noexcept
    {
        return (*this)[n_ - 1];
    }

    wchar_t& operator[](const size_t i) noexcept
    {
        if (i >= n_)
            __builtin_trap();
        return p_[i];
    }

    const wchar_t& operator[](const size_t i) const noexcept
    {
        if (i >= n_)
            __builtin_trap();
        return p_[i];
    }

    operator ctl::wstring_view() const noexcept
    {
        return ctl::wstring_view(data(), n_);
    }

    void push_back(const wchar_t c) noexcept
    {
        append(c);
    }

    void append(const ctl::wstring_view s) noexcept
    {
        append(s.p, s.n);
    }

    bool operator==(const ctl::wstring_view s) const noexcept
    {
        return ctl::wstring_view(*this) == s;
    }

    bool operator!=(const ctl::wstring_view s) const noexcept
    {
        return ctl::wstring_view(*this) != s;
    }

    bool contains(const ctl::wstring_view s) const noexcept
    {
        return ctl::wstring_view(*this).contains(s);
    }

    bool ends_with(const ctl::wstring_view s) const noexcept
    {
        return ctl::wstring_view(*this).ends_with(s);
    }

    bool starts_with(const ctl::wstring_view s) const noexcept
    {
        return ctl::wstring_view(*this).starts_with(s);
    }

    size_t find(const wchar_t c, const size_t pos = 0) const noexcept
    {
        return ctl::wstring_view(*this).find(c, pos);
    }

    size_t find(const ctl::wstring_view s, const size_t pos = 0) const noexcept
    {
        return ctl::wstring_view(*this).find(s, pos);
    }

    size_t find_first_of(const wchar_t c, const size_t pos = 0) const noexcept
    {
        return ctl::wstring_view(*this).find_first_of(c, pos);
    }

    size_t find_first_of(const ctl::wstring_view s,
                         const size_t pos = 0) const noexcept
    {
        return ctl::wstring_view(*this).find_first_of(s, pos);
    }

    size_t find_last_of(const wchar_t c, const size_t pos = npos) const noexcept
    {
        return ctl::wstring_view(*this).find_last_of(c, pos);
    }

    size_t find_last_of(const ctl::wstring_view s,
                        const size_t pos = npos) const noexcept
    {
        return ctl::wstring_view(*this).find_last_of(s, pos);
    }

    wstring& operator=(const wchar_t* s) noexcept
    {
        return *this = ctl::wstring_view(s);
    }

    wstring& operator=(const ctl::wstring_view s) noexcept
    {
        // s may point into our own buffer, so build a copy first
        return *this = wstring(s);
    }

    wstring& operator+=(const wchar_t c) noexcept
    {
        append(c);
        return *this;
    }

    wstring& operator+=(const ctl::wstring_view s) noexcept
    {
        append(s);
        return *this;
    }

    wstring operator+(wchar_t) const noexcept __wur;
    wstring operator+(ctl::wstring_view) const noexcept __wur;

    int compare(const ctl::wstring_view s) const noexcept
    {
        return ctl::wstring_view(*this).compare(s);
    }

    bool operator<(const ctl::wstring_view s) const noexcept
    {
        return compare(s) < 0;
    }

    bool operator<=(const ctl::wstring_view s) const noexcept
    {
        return compare(s) <= 0;
    }

    bool operator>(const ctl::wstring_view s) const noexcept
    {
        return compare(s) > 0;
    }

    bool operator>=(const ctl::wstring_view s) const noexcept
    {
        return compare(s) >= 0;
    }

  private:
    void grow(size_t) noexcept;

    wchar_t* p_; // nullptr iff c_ == 0
    size_t n_; // number of characters, excluding nul terminator
    size_t c_; // number of characters p_ can hold, excluding nul
};

ctl::wstring
to_wstring(int) noexcept;

ctl::wstring
to_wstring(long) noexcept;

ctl::wstring
to_wstring(long long) noexcept;

ctl::wstring
to_wstring(unsigned) noexcept;

ctl::wstring
to_wstring(unsigned long) noexcept;

ctl::wstring
to_wstring(unsigned long long) noexcept;

ctl::wstring
to_wstring(float) noexcept;

ctl::wstring
to_wstring(double) noexcept;

ctl::wstring
to_wstring(long double) noexcept;

} // namespace ctl

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wliteral-suffix"
inline ctl::wstring
operator""s(const wchar_t* s, size_t n)
{
    return ctl::wstring(s, n);
}
#pragma GCC diagnostic pop

#endif // CTL_WSTRING_H_
