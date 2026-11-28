// SPDX-License-Identifier: MIT
// src/core/serial/toml_tree.hpp (sim_serial). The own configuration tree of CH02 2.8.5 (int64, binary64, string,
// boolean, array, table; integers and reals kept apart), the S0 parse of CH10 10.1.1 / 10.1.5 on top of toml++,
// the JSON mapping J of CH10 EQ-10-002 and the TOML value text of CH10 10.1.8 rule 4 and CH12 12.2.4.
// toml++ types do not appear here; toml_bridge.hpp has the conversion from a toml::table.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "core/serial/json.hpp"

namespace sim::serial {

// Position of a key or array element in the parsed bytes (CH10 10.5.1: 1-based line, 1-based UTF-8 byte column
// of the first byte of the key). 0 = unknown (values built in memory, layers L1, L4, L5).
struct SourcePos {
  std::uint32_t line = 0;
  std::uint32_t column = 0;
};

class TomlValue;
struct TomlMember;
using TomlArray = std::vector<TomlValue>;
// Sorted by key bytes, keys unique. TomlValue::table() sorts but does not check uniqueness, and as_table() hands
// out the vector: code that builds or edits a table directly keeps the keys unique (duplicate keys make write_jcs
// fail with kDuplicateName, so jcs_sha256_hex of to_json(...) returns an empty string).
using TomlTable = std::vector<TomlMember>;

enum class TomlKind : std::uint8_t { kInt, kFloat, kString, kBool, kArray, kTable };

class TomlValue {
 public:
  TomlValue();  // empty table
  static TomlValue integer(std::int64_t v, SourcePos p = {});
  static TomlValue real(double v, SourcePos p = {});
  static TomlValue string(std::string s, SourcePos p = {});
  static TomlValue boolean(bool b, SourcePos p = {});
  static TomlValue array(TomlArray a = {}, SourcePos p = {});
  static TomlValue table(TomlTable t = {}, SourcePos p = {});

  TomlKind kind() const noexcept { return static_cast<TomlKind>(v_.index()); }
  bool is_int() const noexcept { return kind() == TomlKind::kInt; }
  bool is_float() const noexcept { return kind() == TomlKind::kFloat; }
  bool is_string() const noexcept { return kind() == TomlKind::kString; }
  bool is_bool() const noexcept { return kind() == TomlKind::kBool; }
  bool is_array() const noexcept { return kind() == TomlKind::kArray; }
  bool is_table() const noexcept { return kind() == TomlKind::kTable; }
  SourcePos pos() const noexcept { return pos_; }
  void set_pos(SourcePos p) noexcept { pos_ = p; }

  std::int64_t as_int() const { return std::get<std::int64_t>(v_); }
  double as_float() const { return std::get<double>(v_); }
  const std::string& as_string() const { return std::get<std::string>(v_); }
  bool as_bool() const { return std::get<bool>(v_); }
  const TomlArray& as_array() const { return std::get<TomlArray>(v_); }
  TomlArray& as_array() { return std::get<TomlArray>(v_); }
  const TomlTable& as_table() const { return std::get<TomlTable>(v_); }
  TomlTable& as_table() { return std::get<TomlTable>(v_); }

  // Table only (nullptr / false otherwise): lookup, insert-or-replace keeping the key order, removal.
  const TomlValue* find(std::string_view key) const;
  TomlValue* find(std::string_view key);
  TomlValue& set(std::string_view key, TomlValue v);
  bool erase(std::string_view key);
  // Dotted path of bare keys from this table ("track_class.aircraft.dwells"); nullptr when absent.
  const TomlValue* find_path(std::string_view dotted) const;

 private:
  std::variant<std::int64_t, double, std::string, bool, TomlArray, TomlTable> v_;
  SourcePos pos_;
};

struct TomlMember {
  std::string key;
  TomlValue value;
};

// ---------------------------------------------------------------------------------------------- S0 parse

// Rule tokens of CH10 10.5.2 that stage S0 can give.
inline constexpr std::string_view kRuleTomlSyntax = "CFG_TOML_SYNTAX";
inline constexpr std::string_view kRuleBom = "CFG_BOM";
inline constexpr std::string_view kRuleForbiddenType = "CFG_FORBIDDEN_TYPE";

struct TomlIssue {
  std::string_view rule;  // one of the three tokens above
  SourcePos pos;
  std::string path;       // dotted key path with [i] for array elements; empty for file-level issues
  std::string detail;     // English, fixed template (parser text for CFG_TOML_SYNTAX)
};

struct TomlParseResult {
  TomlValue root;                 // valid only when issues is empty
  std::vector<TomlIssue> issues;  // ordered by (line, column), then by detection
  bool ok() const noexcept { return issues.empty(); }
};

// Stage S0 of one file (CH10 10.1.1): BOM check, TOML 1.0 parse with toml++, conversion to the own tree with the
// type checks that do not depend on the schema (date-time values, inf, nan, reals that overflow binary64).
// The tree is meaningful only when there is no issue. Every CFG_FORBIDDEN_TYPE value is reported at its key (or
// array element) with its path; a real that overflows binary64 gets the fixed text "real value is outside the
// binary64 range". A CFG_TOML_SYNTAX error ends the parse: it is reported at the parser's error position with the
// parser's text and no path, after the overflowing reals found before it (at their literal, no path). Other
// issues after a syntax error, and in a file with more than 64 overflowing reals the rest after the 64th, are not
// found. A real that underflows to zero (1e-400) is CFG_TOML_SYNTAX, as toml++ 3.4.0 refuses it.
TomlParseResult parse_toml(std::string_view bytes);

// ---------------------------------------------------------------------------------------------- J and text

// CH10 EQ-10-002: integers -> JSON strings of decimal digits, reals -> JSON numbers (-0.0 -> 0), strings and
// booleans unchanged, arrays element-wise, tables (inline tables included) -> objects in key byte order.
Value to_json(const TomlValue& v);

// CH10 10.1.8 rule 4 text of one value: decimal integers, CH12 12.2.4 reals, basic strings with the escapes of
// the rule, true / false, one-line arrays "[a, b]", inline tables "{ k = v, ... }" in key byte order ("{}", "[]"
// when empty). False (nothing appended) when a real is not finite.
[[nodiscard]] bool append_toml_value(std::string& out, const TomlValue& v);
void append_toml_string(std::string& out, std::string_view s);
// A key: bare when it is one or more of A-Z a-z 0-9 _ -, otherwise a basic string.
void append_toml_key(std::string& out, std::string_view key);

}  // namespace sim::serial
