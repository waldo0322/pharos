// SPDX-License-Identifier: MIT
// tests/harness/arch/field_names.cpp. See field_names.hpp.
#include "arch/field_names.hpp"

#include <array>
#include <cstddef>

namespace sim::test::arch {

namespace {

struct UnitSuffix {
  std::string_view unit;
  std::string_view suffix;
};

constexpr std::array<UnitSuffix, 15> kSfx = {{{"us", "_us"},       {"s", "_s"},       {"m", "_m"},
                                               {"mps", "_mps"},     {"mps2", "_mps2"}, {"rad", "_rad"},
                                               {"radps", "_radps"}, {"db", "_db"},     {"dbsm", "_dbsm"},
                                               {"m2", "_m2"},       {"m3ps2", "_m3ps2"}, {"hz", "_hz"},
                                               {"j", "_j"},         {"w", "_w"},       {"kgpm2", "_kgpm2"}}};

constexpr bool lower(char c) noexcept { return c >= 'a' && c <= 'z'; }
constexpr bool digit(char c) noexcept { return c >= '0' && c <= '9'; }

// re(n): ^[a-z][a-z0-9]*(_[a-z0-9]+)*$
bool name_form(std::string_view n) noexcept {
  if (n.empty() || !lower(n.front()) || n.back() == '_') return false;
  for (std::size_t i = 1; i < n.size(); ++i) {
    const char c = n[i];
    if (c == '_') {
      if (n[i - 1] == '_') return false;
    } else if (!lower(c) && !digit(c)) {
      return false;
    }
  }
  return true;
}

}  // namespace

FieldCategory category_of(std::string_view t) noexcept {
  if (t == "Time") return FieldCategory::kTime;
  if (t == "double" || t.starts_with("Vec<") || t.starts_with("Mat<")) return FieldCategory::kReal;
  return FieldCategory::kOther;
}

std::string_view unit_suffix(std::string_view unit) noexcept {
  for (const UnitSuffix& p : kSfx)
    if (p.unit == unit) return p.suffix;
  return {};
}

std::string_view rule_suffix(std::string_view name) noexcept {
  std::string_view best;
  const auto consider = [&](std::string_view s) {
    if (name.size() > s.size() && name.ends_with(s) && s.size() > best.size()) best = s;
  };
  for (const UnitSuffix& p : kSfx) consider(p.suffix);
  consider("_lin");
  return best;
}

bool field_name_ok(std::string_view n, FieldCategory category, std::string_view u) noexcept {
  if (!name_form(n) || u == "deg" || u == "km") return false;
  const std::string_view s = rule_suffix(n);
  switch (category) {
    case FieldCategory::kTime: return s == "_us" && u == "us";
    case FieldCategory::kReal:
      if (u != "-") return !unit_suffix(u).empty() && s == unit_suffix(u);
      return s.empty() || s == "_lin";
    case FieldCategory::kOther: return s.empty() && u == "-";
  }
  return false;
}

}  // namespace sim::test::arch
