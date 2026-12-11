// -*-mode:c++;indent-tabs-mode:nil;c-basic-offset:4;tab-width:8;coding:utf-8-*-
// vi: set et ft=cpp ts=4 sts=4 sw=4 fenc=utf-8 :vi
#ifndef CTL_UTF8_H_
#define CTL_UTF8_H_

namespace ctl {

class string;
class wstring;
struct string_view;
struct wstring_view;

// Decodes utf-8. Bytes that aren't part of valid utf-8 are passed
// through as is, so they come out as latin-1.
ctl::wstring
widen(ctl::string_view) noexcept;

// Encodes utf-8.
ctl::string
narrow(ctl::wstring_view) noexcept;

} // namespace ctl

#endif // CTL_UTF8_H_
