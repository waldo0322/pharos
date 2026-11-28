// SPDX-License-Identifier: MIT
// tests/harness/arch/field_names.hpp. The boundary-type field name rule EQ-02-008 (CH02 2.2a.1) as a test-side
// checker: TV-ARC-005 is bound to it, and unit tests can check the fields of their boundary types with it.
// SPEC-GAP: CH02 2.2a.1 gives the rule to tools/arch/check_fields.py over schemas/types/*.toml, which do not exist
// yet. This C++ statement of the rule is test code; the arch tool will read the same TV file.
#pragma once

#include <cstdint>
#include <string_view>

namespace sim::test::arch {

enum class FieldCategory : std::uint8_t {
  kTime,   // Time
  kReal,   // double, Vec<N>, Mat<R,C>
  kOther,  // integers, enumerations, booleans, IDs, structures
};

// The category of a C++ field type as the field tables write it ("Time", "double", "Vec<3>", "uint16_t", ...).
FieldCategory category_of(std::string_view cxx_type) noexcept;

// sfx(u) of the 2.2a.1 table for an ASCII unit token ("us", "mps2", "db", ...); empty for "-" and other tokens.
std::string_view unit_suffix(std::string_view unit) noexcept;

// suf(n): the longest of the sfx values and "_lin" that ends n with at least one character before it; empty if none.
std::string_view rule_suffix(std::string_view name) noexcept;

// ok(n, tau, u) of EQ-02-008. unit is the ASCII token of 2.2a.1, "-" for no unit.
bool field_name_ok(std::string_view name, FieldCategory category, std::string_view unit) noexcept;

}  // namespace sim::test::arch
