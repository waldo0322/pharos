// SPDX-License-Identifier: MIT
// tests/harness/tv/compare.hpp. The deterministic comparison rules of CH14 14.1.4: EQ-14-001 (absolute and relative
// tolerance), EQ-14-002 (ulp distance), exact equality for integers, strings, booleans and hex texts; and the judge
// that applies the case tolerance to every expected key. This is not INF-VVSTAT-v1: STAT cases are reported as
// not run here.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "tv/tv_file.hpp"

namespace sim::test::tv {

// EQ-14-002 order map o(x) and d_ulp(x, y) = |o(x) - o(y)|, computed in uint64 (the difference can exceed 2^63).
// +0 and -0 map to 0. Defined for finite x and y; callers reject NaN and +-Inf first.
std::int64_t ulp_order(double x) noexcept;
std::uint64_t ulp_distance(double x, double y) noexcept;

// EQ-14-001: |y - y*| <= max(eps_abs, eps_rel |y*|); false when y or y* is NaN or +-Inf.
bool pass_tol(double y, double y_star, double eps_abs, double eps_rel) noexcept;

// One value against its expected value under one tolerance; detail names the first failing element with numbers.
struct ValueVerdict {
  bool pass = false;
  std::string detail;
};
ValueVerdict compare_value(const serial::TomlValue& expected, const serial::TomlValue& actual, const Tolerance& tol);

// Verdict of one expected key of a case.
struct KeyVerdict {
  std::string key;
  bool pass = false;
  bool not_run = false;  // mode STAT: judged by INF-VVSTAT-v1 (tests/vvstat), not here
  std::string detail;
};

// Every expected key of the case against the actual values: a missing actual key fails, and so does an actual key
// the case does not expect (the binding must produce exactly the expected key set).
std::vector<KeyVerdict> judge(const Case& c, const std::vector<std::pair<std::string, serial::TomlValue>>& actual);

}  // namespace sim::test::tv
