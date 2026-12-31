// SPDX-License-Identifier: MIT
// src/core/config/values.hpp (sim_core). Value rules of the configuration tree: the type check of CH10 10.1.1 and
// 10.1.7 (with the integer-to-real conversion of float64 keys), the element fields of the turn-list (10.3.4) and
// macro-list (10.3.3) types, the canonical value text of messages (10.1.8 rule 4, 10.5.3) and the value test of
// the cond atom "key P = V" (10.1.6a).
#pragma once

#include <string>
#include <string_view>

#include "core/config/schema.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

enum class TypeIssue : std::uint8_t { kNone, kType, kEnum, kUnknownField };

struct TypeCheckResult {
  TypeIssue issue = TypeIssue::kNone;
  std::string detail;  // English, fixed template; empty when there is no issue
};

// Checks v against t. A TOML integer in a float64 place with |v| <= 2^53 is converted to the same real (CH10
// 10.1.1); larger integers are CFG_TYPE. Array elements, breakpoint pairs and the fields of turn-list and
// macro-list elements are checked one by one; the first issue is returned.
TypeCheckResult check_type(const TypeSpec& t, serial::TomlValue& v);

// The canonical TOML text of a value (CH10 10.1.8 rule 4), the <value> field of messages.
std::string value_text(const serial::TomlValue& v);

// The value kind with its indefinite article ("an integer", "a float", ...).
std::string_view kind_name(const serial::TomlValue& v) noexcept;

// The VALUE of a cond atom "key P = V" against a value: strings and enumeration values by bytes, booleans as
// true / false, integers by their decimal text, reals by numeric value.
bool value_matches(const serial::TomlValue& v, std::string_view text);

// Values equal by kind and content (reals by bits apart from -0.0 == 0.0).
bool same_value(const serial::TomlValue& a, const serial::TomlValue& b);

}  // namespace sim::core::config
