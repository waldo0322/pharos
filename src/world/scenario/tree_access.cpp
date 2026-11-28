// SPDX-License-Identifier: MIT
// src/world/scenario/tree_access.cpp (sim_world). See tree_access.hpp.
#include "world/scenario/tree_access.hpp"

namespace sim::world::scenario::detail {

std::optional<std::int64_t> opt_int(const TomlValue& t, std::string_view dotted) {
  const TomlValue* v = t.find_path(dotted);
  if (v == nullptr || !v->is_int()) return std::nullopt;
  return v->as_int();
}

std::optional<double> opt_real(const TomlValue& t, std::string_view dotted) {
  const TomlValue* v = t.find_path(dotted);
  if (v == nullptr) return std::nullopt;
  if (v->is_float()) return v->as_float();
  if (v->is_int()) return static_cast<double>(v->as_int());
  return std::nullopt;
}

std::optional<std::string> opt_string(const TomlValue& t, std::string_view dotted) {
  const TomlValue* v = t.find_path(dotted);
  if (v == nullptr || !v->is_string()) return std::nullopt;
  return v->as_string();
}

std::optional<bool> opt_bool(const TomlValue& t, std::string_view dotted) {
  const TomlValue* v = t.find_path(dotted);
  if (v == nullptr || !v->is_bool()) return std::nullopt;
  return v->as_bool();
}

std::int64_t get_int(const TomlValue& t, std::string_view dotted, std::int64_t fallback) {
  return opt_int(t, dotted).value_or(fallback);
}

double get_real(const TomlValue& t, std::string_view dotted, double fallback) {
  return opt_real(t, dotted).value_or(fallback);
}

std::string get_string(const TomlValue& t, std::string_view dotted, std::string_view fallback) {
  const auto s = opt_string(t, dotted);
  return s ? *s : std::string(fallback);
}

bool get_bool(const TomlValue& t, std::string_view dotted, bool fallback) { return opt_bool(t, dotted).value_or(fallback); }

std::vector<double> get_reals(const TomlValue& t, std::string_view dotted) {
  std::vector<double> out;
  const TomlValue* v = t.find_path(dotted);
  if (v == nullptr || !v->is_array()) return out;
  for (const TomlValue& x : v->as_array()) {
    if (x.is_float()) out.push_back(x.as_float());
    else if (x.is_int()) out.push_back(static_cast<double>(x.as_int()));
  }
  return out;
}

std::vector<std::int64_t> get_ints(const TomlValue& t, std::string_view dotted) {
  std::vector<std::int64_t> out;
  const TomlValue* v = t.find_path(dotted);
  if (v == nullptr || !v->is_array()) return out;
  for (const TomlValue& x : v->as_array())
    if (x.is_int()) out.push_back(x.as_int());
  return out;
}

std::vector<std::string> get_strings(const TomlValue& t, std::string_view dotted) {
  std::vector<std::string> out;
  const TomlValue* v = t.find_path(dotted);
  if (v == nullptr || !v->is_array()) return out;
  for (const TomlValue& x : v->as_array())
    if (x.is_string()) out.push_back(x.as_string());
  return out;
}

void set_path(TomlValue& table, std::string_view dotted, TomlValue v) {
  TomlValue* cur = &table;
  for (;;) {
    const std::size_t dot = dotted.find('.');
    if (dot == std::string_view::npos) {
      cur->set(dotted, std::move(v));
      return;
    }
    const std::string_view head = dotted.substr(0, dot);
    TomlValue* next = cur->find(head);
    if (next == nullptr || !next->is_table()) next = &cur->set(head, TomlValue::table());
    cur = next;
    dotted = dotted.substr(dot + 1);
  }
}

bool erase_path(TomlValue& table, std::string_view dotted) {
  const std::size_t dot = dotted.find('.');
  if (dot == std::string_view::npos) return table.erase(dotted);
  const std::string_view head = dotted.substr(0, dot);
  TomlValue* sub = table.find(head);
  if (sub == nullptr || !sub->is_table()) return false;
  const bool removed = erase_path(*sub, dotted.substr(dot + 1));
  if (removed && sub->as_table().empty()) table.erase(head);
  return removed;
}

const std::vector<TomlValue>& elements(const TomlValue& root, std::string_view key) {
  static const std::vector<TomlValue> kNone;
  const TomlValue* v = root.find(key);
  if (v == nullptr || !v->is_array()) return kNone;
  return v->as_array();
}

}  // namespace sim::world::scenario::detail
