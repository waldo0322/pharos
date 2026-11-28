// SPDX-License-Identifier: MIT
// src/core/config/values.cpp (sim_core). See values.hpp.
#include "core/config/values.hpp"

#include <charconv>
#include <cstdlib>
#include <span>

#include "core/serial/number.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;
using K = TypeSpec::Kind;

constexpr std::int64_t kTwo53 = std::int64_t{1} << 53;

struct FieldType {
  std::string_view name;
  K kind;
  std::string_view values;  // kEnum: the values separated by single spaces
};

// CH10 10.3.4: turn element fields.
constexpr FieldType kTurnFields[] = {
    {"t_on_us", K::kInt, ""},       {"n_g", K::kFloat, ""},
    {"a_pl_mps2", K::kFloat, ""},   {"angle_deg", K::kFloat, ""},
    {"side", K::kEnum, "TOWARD AWAY"},
};

// CH10 10.3.3: macro element fields of the three types.
constexpr FieldType kMacroFields[] = {
    {"type", K::kEnum, "TURN PITCH-TRI PITCH-TRAP"},
    {"t_on_us", K::kInt, ""},
    {"t_off_us", K::kInt, ""},
    {"dir", K::kEnum, "RIGHT LEFT"},
    {"a_pl_mps2", K::kFloat, ""},
    {"n_g", K::kFloat, ""},
    {"a_pk_mps2", K::kFloat, ""},
    {"t0_us", K::kInt, ""},
    {"tp_us", K::kInt, ""},
    {"t1_us", K::kInt, ""},
    {"t2_us", K::kInt, ""},
    {"t3_us", K::kInt, ""},
    {"dgamma_deg", K::kFloat, ""},
    {"level", K::kBool, ""},
};

TypeCheckResult issue(TypeIssue i, std::string detail) { return {i, std::move(detail)}; }

// values: the enumeration values separated by single spaces (kEnum only).
bool in_values(std::string_view values, std::string_view v) {
  std::size_t start = 0;
  while (start <= values.size()) {
    const auto sp = values.find(' ', start);
    if (values.substr(start, sp == std::string_view::npos ? std::string_view::npos : sp - start) == v) return true;
    if (sp == std::string_view::npos) return false;
    start = sp + 1;
  }
  return false;
}

TypeCheckResult scalar(K kind, std::string_view values, const TypeSpec* spec, TomlValue& v) {
  switch (kind) {
    case K::kInt:
      if (v.is_int()) return {};
      return issue(TypeIssue::kType, "int64 key holds a " + std::string(kind_name(v)) + " value");
    case K::kFloat:
      if (v.is_float()) return {};
      if (v.is_int()) {
        const std::int64_t i = v.as_int();
        if (i >= -kTwo53 && i <= kTwo53) {
          v = TomlValue::real(static_cast<double>(i), v.pos());
          return {};
        }
        return issue(TypeIssue::kType, "float64 key holds an integer beyond 2^53");
      }
      return issue(TypeIssue::kType, "float64 key holds a " + std::string(kind_name(v)) + " value");
    case K::kBool:
      if (v.is_bool()) return {};
      return issue(TypeIssue::kType, "bool key holds a " + std::string(kind_name(v)) + " value");
    case K::kString:
      if (v.is_string()) return {};
      return issue(TypeIssue::kType, "string key holds a " + std::string(kind_name(v)) + " value");
    case K::kEnum:
      if (!v.is_string()) {
        return issue(TypeIssue::kType, "enumeration key holds a " + std::string(kind_name(v)) + " value");
      }
      if (spec != nullptr ? spec->has_value(v.as_string()) : in_values(values, v.as_string())) return {};
      return issue(TypeIssue::kEnum, "value is not in the enumeration");
    default:
      return {};
  }
}

// CH10 10.3.3: S1 checks the field types of macro-list and turn-list elements, and an unknown field is CFG_UNKNOWN_KEY
// (E-CFG with --allow-unknown-keys too). Which fields an element needs is S3 (SCN_MACRO, SCN_TEMPLATE).
TypeCheckResult fields(std::span<const FieldType> table, std::string_view what, TomlValue& v) {
  if (!v.is_array()) {
    return issue(TypeIssue::kType, std::string(what) + " key holds a " + std::string(kind_name(v)) + " value");
  }
  std::size_t index = 0;
  for (TomlValue& el : v.as_array()) {
    if (!el.is_table()) {
      return issue(TypeIssue::kType,
                   "element " + std::to_string(index) + " of a " + std::string(what) + " is not a table");
    }
    for (serial::TomlMember& m : el.as_table()) {
      const FieldType* f = nullptr;
      for (const FieldType& x : table) {
        if (x.name == m.key) f = &x;
      }
      if (f == nullptr) {
        return issue(TypeIssue::kUnknownField,
                     "element " + std::to_string(index) + " has the unknown field " + m.key);
      }
      TypeCheckResult r = scalar(f->kind, f->values, nullptr, m.value);
      if (r.issue != TypeIssue::kNone) {
        r.detail = "field " + m.key + " of element " + std::to_string(index) + ": " + r.detail;
        return r;
      }
    }
    ++index;
  }
  return {};
}

}  // namespace

TypeCheckResult check_type(const TypeSpec& t, TomlValue& v) {
  switch (t.kind) {
    case K::kInt:
    case K::kFloat:
    case K::kBool:
    case K::kString:
      return scalar(t.kind, {}, nullptr, v);
    case K::kEnum:
      return scalar(K::kEnum, {}, &t, v);
    case K::kArray: {
      if (!v.is_array()) {
        return issue(TypeIssue::kType, t.text + " key holds a " + std::string(kind_name(v)) + " value");
      }
      std::size_t index = 0;
      for (TomlValue& el : v.as_array()) {
        TypeCheckResult r = check_type(*t.element, el);
        if (r.issue != TypeIssue::kNone) {
          r.detail = "element " + std::to_string(index) + ": " + r.detail;
          return r;
        }
        ++index;
      }
      return {};
    }
    case K::kTable:
      if (v.is_table()) return {};
      return issue(TypeIssue::kType, "table key holds a " + std::string(kind_name(v)) + " value");
    case K::kBreakpoints: {
      if (!v.is_array()) {
        return issue(TypeIssue::kType, "breakpoints key holds a " + std::string(kind_name(v)) + " value");
      }
      std::size_t index = 0;
      for (TomlValue& el : v.as_array()) {
        if (!el.is_array() || el.as_array().size() != 2) {
          return issue(TypeIssue::kType, "breakpoint " + std::to_string(index) + " is not a pair [t_us, value]");
        }
        TypeCheckResult r = scalar(K::kInt, {}, nullptr, el.as_array()[0]);
        if (r.issue == TypeIssue::kNone) r = scalar(K::kFloat, {}, nullptr, el.as_array()[1]);
        if (r.issue != TypeIssue::kNone) {
          r.detail = "breakpoint " + std::to_string(index) + ": " + r.detail;
          return r;
        }
        ++index;
      }
      return {};
    }
    case K::kTurnList:
      return fields(kTurnFields, "turn-list", v);
    case K::kMacroList:
      return fields(kMacroFields, "macro-list", v);
    case K::kSetList:
      if (v.is_array()) return {};
      return issue(TypeIssue::kType, "set-list key holds a " + std::string(kind_name(v)) + " value");
    case K::kAny:
      return {};
  }
  return {};
}

std::string value_text(const TomlValue& v) {
  std::string s;
  if (!serial::append_toml_value(s, v)) return "-";
  return s;
}

std::string_view kind_name(const TomlValue& v) noexcept {
  switch (v.kind()) {
    case serial::TomlKind::kInt: return "integer";
    case serial::TomlKind::kFloat: return "float";
    case serial::TomlKind::kString: return "string";
    case serial::TomlKind::kBool: return "boolean";
    case serial::TomlKind::kArray: return "array";
    case serial::TomlKind::kTable: return "table";
  }
  return "value";
}

bool value_matches(const TomlValue& v, std::string_view text) {
  switch (v.kind()) {
    case serial::TomlKind::kString:
      return v.as_string() == text;
    case serial::TomlKind::kBool:
      return text == (v.as_bool() ? "true" : "false");
    case serial::TomlKind::kInt: {
      std::string s;
      serial::append_int(s, v.as_int());
      return s == text;
    }
    case serial::TomlKind::kFloat: {
      double d = 0.0;
      const auto [p, ec] = std::from_chars(text.data(), text.data() + text.size(), d);
      return ec == std::errc() && p == text.data() + text.size() && d == v.as_float();
    }
    default:
      return false;
  }
}

bool same_value(const TomlValue& a, const TomlValue& b) {
  if (a.kind() != b.kind()) return false;
  switch (a.kind()) {
    case serial::TomlKind::kInt: return a.as_int() == b.as_int();
    case serial::TomlKind::kFloat: return a.as_float() == b.as_float();
    case serial::TomlKind::kString: return a.as_string() == b.as_string();
    case serial::TomlKind::kBool: return a.as_bool() == b.as_bool();
    case serial::TomlKind::kArray: {
      const auto& x = a.as_array();
      const auto& y = b.as_array();
      if (x.size() != y.size()) return false;
      for (std::size_t i = 0; i < x.size(); ++i) {
        if (!same_value(x[i], y[i])) return false;
      }
      return true;
    }
    case serial::TomlKind::kTable: {
      const auto& x = a.as_table();
      const auto& y = b.as_table();
      if (x.size() != y.size()) return false;
      for (std::size_t i = 0; i < x.size(); ++i) {
        if (x[i].key != y[i].key || !same_value(x[i].value, y[i].value)) return false;
      }
      return true;
    }
  }
  return false;
}

}  // namespace sim::core::config
