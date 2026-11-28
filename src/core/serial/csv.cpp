// SPDX-License-Identifier: MIT
// src/core/serial/csv.cpp (sim_serial). See csv.hpp.
#include "core/serial/csv.hpp"

#include <cmath>

#include "core/serial/number.hpp"

namespace sim::serial {

bool is_csv_token(std::string_view s) noexcept {
  for (const char c : s) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                    c == '.' || c == ':' || c == '+' || c == '-';
    if (!ok) return false;
  }
  return true;
}

std::string csv_header(std::span<const std::string_view> names) {
  std::string h;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i > 0) h.push_back(',');
    h.append(names[i]);
  }
  h.push_back('\n');
  return h;
}

void CsvRow::clear() noexcept {
  line_.clear();
  cells_ = 0;
}

void CsvRow::separator() {
  if (cells_ > 0) line_.push_back(',');
  ++cells_;
}

void CsvRow::add_int(std::int64_t v) {
  separator();
  append_int(line_, v);
}

void CsvRow::add_uint(std::uint64_t v) {
  separator();
  append_uint(line_, v);
}

void CsvRow::add_bool(bool b) {
  separator();
  line_.push_back(b ? '1' : '0');
}

bool CsvRow::add_float(double x) {
  const NumberText t = format_txt(x);
  if (!t.ok) return false;
  separator();
  line_.append(t.buf, t.len);
  return true;
}

bool CsvRow::add_float_or_absent(double x) {
  if (std::isnan(x)) {
    add_absent();
    return true;
  }
  return add_float(x);
}

bool CsvRow::add_token(std::string_view s) {
  if (!is_csv_token(s)) return false;
  separator();
  line_.append(s);
  return true;
}

void CsvRow::add_absent() { separator(); }

const std::string& CsvRow::finish() {
  line_.push_back('\n');
  return line_;
}

}  // namespace sim::serial
