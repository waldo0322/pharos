// SPDX-License-Identifier: MIT
// tests/harness/tv/compare.cpp. See compare.hpp.
#include "tv/compare.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>

namespace sim::test::tv {

namespace {

using serial::TomlKind;
using serial::TomlValue;

std::string num_text(double x) {
  char buf[48];
  std::snprintf(buf, sizeof buf, "%.17g", x);
  return std::string(buf) + " (" + hex_double_text(x) + ")";
}

std::string kind_name(TomlKind k) {
  switch (k) {
    case TomlKind::kInt: return "integer";
    case TomlKind::kFloat: return "real";
    case TomlKind::kString: return "string";
    case TomlKind::kBool: return "boolean";
    case TomlKind::kArray: return "array";
    case TomlKind::kTable: return "table";
  }
  return "?";
}

std::string short_text(const TomlValue& v) {
  std::string out;
  if (v.is_float()) return num_text(v.as_float());
  if (!serial::append_toml_value(out, v)) return "<non-finite>";
  return out.size() > 160 ? out.substr(0, 160) + "..." : out;
}

ValueVerdict compare_real(double e, double a, const Tolerance& tol) {
  ValueVerdict v;
  if (!std::isfinite(a) || !std::isfinite(e)) {
    v.detail = "expected " + num_text(e) + ", actual " + num_text(a) + ": not finite";
    return v;
  }
  const std::uint64_t d = ulp_distance(e, a);
  const double diff = std::fabs(a - e);
  switch (tol.mode) {
    case Mode::kExact: v.pass = d == 0; break;
    case Mode::kUlp: v.pass = d <= tol.ulp; break;
    case Mode::kTol: v.pass = pass_tol(a, e, tol.abs, tol.rel); break;
    case Mode::kStat: v.pass = false; break;
  }
  if (!v.pass) {
    char buf[96];
    std::snprintf(buf, sizeof buf, ": d_ulp = %llu, |y - y*| = %.3g, limit = %.3g", static_cast<unsigned long long>(d),
                  diff, std::max(tol.abs, tol.rel * std::fabs(e)));
    v.detail = "expected " + num_text(e) + ", actual " + num_text(a) + buf;
  }
  return v;
}

}  // namespace

std::int64_t ulp_order(double x) noexcept {
  const std::int64_t b = std::bit_cast<std::int64_t>(x);
  return b >= 0 ? b : -(b & INT64_MAX);
}

std::uint64_t ulp_distance(double x, double y) noexcept {
  const std::int64_t ox = ulp_order(x);
  const std::int64_t oy = ulp_order(y);
  const std::int64_t hi = std::max(ox, oy);
  const std::int64_t lo = std::min(ox, oy);
  return static_cast<std::uint64_t>(hi) - static_cast<std::uint64_t>(lo);  // modular uint64 difference (EQ-14-002)
}

bool pass_tol(double y, double y_star, double eps_abs, double eps_rel) noexcept {
  if (!std::isfinite(y) || !std::isfinite(y_star)) return false;
  return std::fabs(y - y_star) <= std::max(eps_abs, eps_rel * std::fabs(y_star));
}

ValueVerdict compare_value(const TomlValue& expected, const TomlValue& actual, const Tolerance& tol) {
  ValueVerdict v;
  if (expected.kind() != actual.kind()) {
    v.detail = "expected a " + kind_name(expected.kind()) + " (" + short_text(expected) + "), actual a " +
               kind_name(actual.kind()) + " (" + short_text(actual) + ")";
    return v;
  }
  switch (expected.kind()) {
    case TomlKind::kFloat:
      return compare_real(expected.as_float(), actual.as_float(), tol);
    case TomlKind::kInt:
      if (tol.mode == Mode::kTol) {
        v.pass = pass_tol(static_cast<double>(actual.as_int()), static_cast<double>(expected.as_int()), tol.abs,
                          tol.rel);
      } else {
        v.pass = expected.as_int() == actual.as_int();
      }
      break;
    case TomlKind::kString: v.pass = expected.as_string() == actual.as_string(); break;
    case TomlKind::kBool: v.pass = expected.as_bool() == actual.as_bool(); break;
    case TomlKind::kArray: {
      const auto& e = expected.as_array();
      const auto& a = actual.as_array();
      if (e.size() != a.size()) {
        v.detail = "expected " + std::to_string(e.size()) + " elements, actual " + std::to_string(a.size());
        return v;
      }
      for (std::size_t i = 0; i < e.size(); ++i) {
        ValueVerdict ev = compare_value(e[i], a[i], tol);
        if (!ev.pass) {
          ev.detail = "[" + std::to_string(i) + "] " + ev.detail;
          return ev;
        }
      }
      v.pass = true;
      return v;
    }
    case TomlKind::kTable: {
      const auto& e = expected.as_table();
      const auto& a = actual.as_table();
      if (e.size() != a.size()) {
        v.detail = "expected " + std::to_string(e.size()) + " members, actual " + std::to_string(a.size());
        return v;
      }
      for (std::size_t i = 0; i < e.size(); ++i) {
        if (e[i].key != a[i].key) {
          v.detail = "member " + e[i].key + " expected, actual " + a[i].key;
          return v;
        }
        ValueVerdict ev = compare_value(e[i].value, a[i].value, tol);
        if (!ev.pass) {
          ev.detail = "." + e[i].key + " " + ev.detail;
          return ev;
        }
      }
      v.pass = true;
      return v;
    }
  }
  if (!v.pass) v.detail = "expected " + short_text(expected) + ", actual " + short_text(actual);
  return v;
}

std::vector<KeyVerdict> judge(const Case& c, const std::vector<std::pair<std::string, TomlValue>>& actual) {
  std::vector<KeyVerdict> out;
  for (const serial::TomlMember& m : c.expected.as_table()) {
    KeyVerdict k;
    k.key = m.key;
    const Tolerance& tol = c.tolerance_of(m.key);
    const auto it = std::find_if(actual.begin(), actual.end(), [&](const auto& p) { return p.first == m.key; });
    if (tol.mode == Mode::kStat) {
      k.not_run = true;
      k.detail = "mode STAT is judged by INF-VVSTAT-v1 (tests/vvstat), not by EQ-14-001/002";
    } else if (it == actual.end()) {
      k.detail = "the binding produced no value for this key";
    } else {
      ValueVerdict v = compare_value(m.value, it->second, tol);
      k.pass = v.pass;
      k.detail = std::move(v.detail);
    }
    out.push_back(std::move(k));
  }
  for (const auto& [key, value] : actual) {
    if (c.expected.find(key) != nullptr) continue;
    out.push_back(KeyVerdict{key, false, false, "the binding produced a key the case does not expect"});
  }
  return out;
}

}  // namespace sim::test::tv
