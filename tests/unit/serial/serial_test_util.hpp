// SPDX-License-Identifier: MIT
// tests/unit/serial/serial_test_util.hpp: helpers shared by the sim_serial tests.
#pragma once

#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

#include "core/hash/sha256.hpp"
#include "core/serial/json.hpp"
#include "core/serial/jcs.hpp"

#ifndef PILOT_SERIAL_DATA_DIR
#error "PILOT_SERIAL_DATA_DIR must name the copied test data folder (cmake/units/serial.cmake)"
#endif

namespace serial_test {

// Bytes of a data file copied by cmake/units/serial.cmake (spec blocks and generator data). The build tree path
// may hold non-ASCII characters; the macro is UTF-8 (/utf-8), so the path is built through char8_t (the
// narrow-string constructors would use the ANSI code page).
inline std::string read_data(std::string_view name) {
  const std::string full = std::string(PILOT_SERIAL_DATA_DIR) + "/" + std::string(name);
  const std::filesystem::path p(std::u8string(reinterpret_cast<const char8_t*>(full.data()), full.size()));
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("cannot open test data file " + std::string(name));
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

inline double from_bits(std::uint64_t b) { return std::bit_cast<double>(b); }

inline std::string sha_hex(std::string_view bytes) { return sim::hash::to_hex(sim::hash::sha256(bytes)); }

inline std::string jcs_text(const sim::serial::Value& v) {
  std::string s;
  const auto r = sim::serial::write_jcs(v, s);
  if (!r.ok()) throw std::runtime_error("write_jcs failed at " + r.path);
  return s;
}

inline sim::serial::Value parse_or_throw(std::string_view text) {
  auto r = sim::serial::parse_json(text);
  if (!r.ok) throw std::runtime_error("parse_json: " + r.error.message + " at offset " + std::to_string(r.error.offset));
  return std::move(r.value);
}

}  // namespace serial_test
