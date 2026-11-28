// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/app/platform/utc_text.hpp (sim_platform, internal). The text form of utc_now_text (CH02 2.4.6),
// YYYY-MM-DDThh:mm:ssZ, from calendar fields.
#pragma once

#include <string>

namespace sim::platform::detail {

// Appends the non-negative value with at least `width` decimal digits, zero-padded on the left.
inline void append_padded(std::string& out, int value, int width) {
  char digits[12];
  int n = 0;
  unsigned v = value < 0 ? 0u : static_cast<unsigned>(value);
  do {
    digits[n++] = static_cast<char>('0' + v % 10u);
    v /= 10u;
  } while (v != 0u);
  for (int i = n; i < width; ++i) out.push_back('0');
  while (n > 0) out.push_back(digits[--n]);
}

// Fields as the operating system gives them (second may be 60 on a leap second). A year above 9999, which no
// realistic clock gives, would be written with all its digits.
inline std::string utc_text(int year, int month, int day, int hour, int minute, int second) {
  std::string s;
  s.reserve(20);
  append_padded(s, year, 4);
  s.push_back('-');
  append_padded(s, month, 2);
  s.push_back('-');
  append_padded(s, day, 2);
  s.push_back('T');
  append_padded(s, hour, 2);
  s.push_back(':');
  append_padded(s, minute, 2);
  s.push_back(':');
  append_padded(s, second, 2);
  s.push_back('Z');
  return s;
}

}  // namespace sim::platform::detail
