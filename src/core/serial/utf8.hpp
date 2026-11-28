// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/serial/utf8.hpp (sim_serial, internal). UTF-8 decoding and encoding (RFC 3629) and the UTF-16 code
// unit order that RFC 8785 sec. 3.2.3 uses for object member names (CH12 12.2.3, EQ-12-004).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace sim::serial::utf8 {

// Decodes the code point at s[i] and advances i past it. Returns false for a malformed sequence: bad lead or
// continuation byte, truncation, overlong form, a surrogate code point or a value above U+10FFFF.
inline bool decode(std::string_view s, std::size_t& i, char32_t& cp) noexcept {
  const auto b0 = static_cast<unsigned char>(s[i]);
  if (b0 < 0x80) {
    cp = b0;
    ++i;
    return true;
  }
  std::size_t n = 0;
  char32_t c = 0;
  char32_t min = 0;
  if ((b0 & 0xE0) == 0xC0) {
    n = 1; c = b0 & 0x1Fu; min = 0x80;
  } else if ((b0 & 0xF0) == 0xE0) {
    n = 2; c = b0 & 0x0Fu; min = 0x800;
  } else if ((b0 & 0xF8) == 0xF0) {
    n = 3; c = b0 & 0x07u; min = 0x10000;
  } else {
    return false;
  }
  if (s.size() - i <= n) return false;
  for (std::size_t k = 1; k <= n; ++k) {
    const auto b = static_cast<unsigned char>(s[i + k]);
    if ((b & 0xC0) != 0x80) return false;
    c = (c << 6) | (b & 0x3Fu);
  }
  if (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) return false;
  cp = c;
  i += n + 1;
  return true;
}

inline bool valid(std::string_view s) noexcept {
  std::size_t i = 0;
  char32_t cp = 0;
  while (i < s.size()) {
    if (!decode(s, i, cp)) return false;
  }
  return true;
}

// Number of code points of a valid UTF-8 string (JSON Schema minLength counts code points).
inline std::size_t code_points(std::string_view s) noexcept {
  std::size_t n = 0;
  for (const char ch : s) {
    if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80) ++n;
  }
  return n;
}

inline void append(std::string& out, char32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

// Reads the next UTF-16 code unit of a valid UTF-8 string: i is the byte position, pending the low surrogate
// still owed by the last supplementary code point (0 = none). False at the end of the string.
inline bool next_utf16_unit(std::string_view s, std::size_t& i, char16_t& pending, char16_t& unit) noexcept {
  if (pending != 0) {
    unit = pending;
    pending = 0;
    return true;
  }
  char32_t cp = 0;
  if (i >= s.size() || !decode(s, i, cp)) return false;
  if (cp >= 0x10000) {
    unit = static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10));
    pending = static_cast<char16_t>(0xDC00 + ((cp - 0x10000) & 0x3FF));
  } else {
    unit = static_cast<char16_t>(cp);
  }
  return true;
}

// Three-way comparison of two strings by their UTF-16 code units (RFC 8785 sec. 3.2.3). UTF-8 byte order is code
// point order, which equals UTF-16 order unless a supplementary code point (4-byte sequence) is compared with one of
// U+E000 - U+FFFF, so the slow path runs only when a 4-byte lead byte is present. The order is total on any byte
// strings, so that it is a strict weak order for the standard sorts: every valid UTF-8 string comes before every
// malformed one, and two malformed strings compare by bytes.
inline int compare_utf16(std::string_view a, std::string_view b) noexcept {
  const bool va = valid(a);
  const bool vb = valid(b);
  if (va != vb) return va ? -1 : 1;
  bool supplementary = false;
  if (va) {
    for (const char ch : a) supplementary |= static_cast<unsigned char>(ch) >= 0xF0;
    for (const char ch : b) supplementary |= static_cast<unsigned char>(ch) >= 0xF0;
  }
  if (supplementary) {
    std::size_t i = 0;
    std::size_t j = 0;
    char16_t pa = 0;
    char16_t pb = 0;
    while (true) {
      char16_t ua = 0;
      char16_t ub = 0;
      const bool ha = next_utf16_unit(a, i, pa, ua);
      const bool hb = next_utf16_unit(b, j, pb, ub);
      if (!ha || !hb) return ha == hb ? 0 : (ha ? 1 : -1);
      if (ua != ub) return ua < ub ? -1 : 1;
    }
  }
  const int c = a.compare(b);  // char_traits<char> compares as unsigned char
  return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

}  // namespace sim::serial::utf8
