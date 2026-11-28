// SPDX-License-Identifier: MIT
// src/core/serial/number.cpp (sim_serial). See number.hpp.
#include "core/serial/number.hpp"

#include <charconv>
#include <cmath>
#include <system_error>

namespace sim::serial {

namespace {

NumberText failed() noexcept {
  NumberText t{};
  t.ok = false;
  return t;
}

NumberText zero_text(const char* s, std::size_t n) noexcept {
  NumberText t{};
  for (std::size_t i = 0; i < n; ++i) t.buf[i] = s[i];
  t.len = static_cast<std::uint8_t>(n);
  t.ok = true;
  return t;
}

}  // namespace

NumberText format_txt(double x) noexcept {
  if (!std::isfinite(x)) return failed();
  if (x == 0.0) return zero_text("0", 1);  // -0.0 is written as +0.0 (CH12 12.2.2)
  NumberText t{};
  // CH12 12.2.2: the plain overload is EQ-12-001, including the exact integer value of fix(x) for q >= 0.
  const auto r = std::to_chars(t.buf, t.buf + kNumberTextMax, x);
  t.len = static_cast<std::uint8_t>(r.ptr - t.buf);
  t.ok = r.ec == std::errc{};
  return t;
}

NumberText format_toml_float(double x) noexcept {
  if (!std::isfinite(x)) return failed();
  if (x == 0.0) return zero_text("0.0", 3);
  NumberText t = format_txt(x);
  bool has_point_or_exp = false;
  for (std::size_t i = 0; i < t.len; ++i) has_point_or_exp |= t.buf[i] == '.' || t.buf[i] == 'e';
  if (!has_point_or_exp) {
    t.buf[t.len++] = '.';
    t.buf[t.len++] = '0';
  }
  return t;
}

NumberText format_jcs_number(double x) noexcept {
  if (!std::isfinite(x)) return failed();
  if (x == 0.0) return zero_text("0", 1);  // 0 and -0 are both "0"
  // Shortest round-trip digits d1..dk and exponent: the scientific overload without precision gives the same
  // shortest digit string as the plain overload ("d.ddde+XX"), ties resolved to the nearer value.
  char sci[kNumberTextMax];
  const auto r = std::to_chars(sci, sci + kNumberTextMax, x, std::chars_format::scientific);
  if (r.ec != std::errc{}) return failed();
  const char* p = sci;
  const char* end = r.ptr;
  NumberText t{};
  std::size_t o = 0;
  if (*p == '-') {
    t.buf[o++] = '-';
    ++p;
  }
  char d[kNumberTextMax];
  int k = 0;
  for (; p < end && *p != 'e'; ++p) {
    if (*p != '.') d[k++] = *p;
  }
  ++p;  // 'e'
  const bool neg_exp = *p == '-';
  ++p;  // sign
  int e = 0;
  for (; p < end; ++p) e = e * 10 + (*p - '0');
  if (neg_exp) e = -e;
  const int n = e + 1;  // |x| = 0.d1..dk * 10^n
  if (k <= n && n <= 21) {
    for (int i = 0; i < k; ++i) t.buf[o++] = d[i];
    for (int i = k; i < n; ++i) t.buf[o++] = '0';
  } else if (0 < n && n <= 21) {
    for (int i = 0; i < n; ++i) t.buf[o++] = d[i];
    t.buf[o++] = '.';
    for (int i = n; i < k; ++i) t.buf[o++] = d[i];
  } else if (-6 < n && n <= 0) {
    t.buf[o++] = '0';
    t.buf[o++] = '.';
    for (int i = 0; i < -n; ++i) t.buf[o++] = '0';
    for (int i = 0; i < k; ++i) t.buf[o++] = d[i];
  } else {
    t.buf[o++] = d[0];
    if (k > 1) {
      t.buf[o++] = '.';
      for (int i = 1; i < k; ++i) t.buf[o++] = d[i];
    }
    t.buf[o++] = 'e';
    const int m = n - 1;
    t.buf[o++] = m >= 0 ? '+' : '-';
    const auto rr = std::to_chars(t.buf + o, t.buf + kNumberTextMax, m >= 0 ? m : -m);
    o = static_cast<std::size_t>(rr.ptr - t.buf);
  }
  t.len = static_cast<std::uint8_t>(o);
  t.ok = true;
  return t;
}

bool append_txt(std::string& out, double x) {
  const NumberText t = format_txt(x);
  if (t.ok) out.append(t.buf, t.len);
  return t.ok;
}

bool append_toml_float(std::string& out, double x) {
  const NumberText t = format_toml_float(x);
  if (t.ok) out.append(t.buf, t.len);
  return t.ok;
}

bool append_jcs_number(std::string& out, double x) {
  const NumberText t = format_jcs_number(x);
  if (t.ok) out.append(t.buf, t.len);
  return t.ok;
}

void append_int(std::string& out, std::int64_t v) {
  char b[24];
  const auto r = std::to_chars(b, b + sizeof b, v);
  out.append(b, r.ptr);
}

void append_uint(std::string& out, std::uint64_t v) {
  char b[24];
  const auto r = std::to_chars(b, b + sizeof b, v);
  out.append(b, r.ptr);
}

}  // namespace sim::serial
