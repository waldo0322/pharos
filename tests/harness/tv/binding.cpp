// SPDX-License-Identifier: MIT
// tests/harness/tv/binding.cpp. See binding.hpp.
#include "tv/binding.hpp"

#include <algorithm>
#include <exception>

namespace sim::test::tv {

namespace {

using serial::TomlValue;

[[noreturn]] void bad(std::string_view key, const char* what) {
  throw TvError("input " + std::string(key) + ": " + what);
}

const serial::TomlArray& array_at(const Inputs& in, std::string_view key) {
  const TomlValue& v = in.raw(key);
  if (!v.is_array()) bad(key, "not an array");
  return v.as_array();
}

double real_of(const TomlValue& v, std::string_view key) {
  if (!v.is_float()) bad(key, "element is not a real");
  return v.as_float();
}

}  // namespace

bool Inputs::has(std::string_view key) const { return table_->find(key) != nullptr; }

const TomlValue& Inputs::raw(std::string_view key) const {
  const TomlValue* v = table_->find(key);
  if (v == nullptr) bad(key, "missing");
  read_.emplace(key);
  return *v;
}

double Inputs::f64(std::string_view key) const { return real_of(raw(key), key); }

std::int64_t Inputs::i64(std::string_view key) const {
  const TomlValue& v = raw(key);
  if (!v.is_int()) bad(key, "not an integer");
  return v.as_int();
}

std::uint64_t Inputs::u64(std::string_view key) const {
  const TomlValue& v = raw(key);
  if (!v.is_string()) bad(key, "not a uint64 text");
  const auto u = parse_u64_text(v.as_string());
  if (!u) bad(key, "not \"0x\" + 16 lower-case hex digits");
  return *u;
}

bool Inputs::boolean(std::string_view key) const {
  const TomlValue& v = raw(key);
  if (!v.is_bool()) bad(key, "not a boolean");
  return v.as_bool();
}

const std::string& Inputs::str(std::string_view key) const {
  const TomlValue& v = raw(key);
  if (!v.is_string()) bad(key, "not a string");
  return v.as_string();
}

std::vector<double> Inputs::f64s(std::string_view key) const {
  std::vector<double> out;
  for (const TomlValue& e : array_at(*this, key)) out.push_back(real_of(e, key));
  return out;
}

std::vector<std::int64_t> Inputs::i64s(std::string_view key) const {
  std::vector<std::int64_t> out;
  for (const TomlValue& e : array_at(*this, key)) {
    if (!e.is_int()) bad(key, "element is not an integer");
    out.push_back(e.as_int());
  }
  return out;
}

std::vector<std::uint64_t> Inputs::u64s(std::string_view key) const {
  std::vector<std::uint64_t> out;
  for (const TomlValue& e : array_at(*this, key)) {
    const auto u = e.is_string() ? parse_u64_text(e.as_string()) : std::nullopt;
    if (!u) bad(key, "element is not a uint64 text");
    out.push_back(*u);
  }
  return out;
}

std::vector<std::string> Inputs::strs(std::string_view key) const {
  std::vector<std::string> out;
  for (const TomlValue& e : array_at(*this, key)) {
    if (!e.is_string()) bad(key, "element is not a string");
    out.push_back(e.as_string());
  }
  return out;
}

std::vector<std::vector<double>> Inputs::f64_matrix(std::string_view key) const {
  std::vector<std::vector<double>> out;
  for (const TomlValue& row : array_at(*this, key)) {
    if (!row.is_array()) bad(key, "row is not an array");
    std::vector<double> r;
    for (const TomlValue& e : row.as_array()) r.push_back(real_of(e, key));
    if (!out.empty() && r.size() != out.front().size()) bad(key, "rows of different length");
    out.push_back(std::move(r));
  }
  return out;
}

std::vector<std::string> Inputs::unread() const {
  std::vector<std::string> out;
  for (const serial::TomlMember& m : table_->as_table())
    if (read_.find(m.key) == read_.end()) out.push_back(m.key);
  return out;
}

void Actuals::set(std::string_view key, TomlValue v) {
  for (const auto& item : items_)
    if (item.first == key) throw TvError("binding set key " + std::string(key) + " twice");
  items_.emplace_back(std::string(key), std::move(v));
}

void Actuals::f64s(std::string_view key, std::span<const double> xs) {
  serial::TomlArray a;
  for (double x : xs) a.push_back(TomlValue::real(x));
  set(key, TomlValue::array(std::move(a)));
}

void Actuals::i64s(std::string_view key, std::span<const std::int64_t> xs) {
  serial::TomlArray a;
  for (std::int64_t x : xs) a.push_back(TomlValue::integer(x));
  set(key, TomlValue::array(std::move(a)));
}

void Actuals::u64s(std::string_view key, std::span<const std::uint64_t> xs) {
  serial::TomlArray a;
  for (std::uint64_t x : xs) a.push_back(TomlValue::string(u64_text(x)));
  set(key, TomlValue::array(std::move(a)));
}

void Actuals::strs(std::string_view key, std::span<const std::string> xs) {
  serial::TomlArray a;
  for (const std::string& x : xs) a.push_back(TomlValue::string(x));
  set(key, TomlValue::array(std::move(a)));
}

void Actuals::f64_matrix(std::string_view key, const std::vector<std::vector<double>>& m) {
  serial::TomlArray rows;
  for (const auto& r : m) {
    serial::TomlArray a;
    for (double x : r) a.push_back(TomlValue::real(x));
    rows.push_back(TomlValue::array(std::move(a)));
  }
  set(key, TomlValue::array(std::move(rows)));
}

bool CaseResult::pass() const {
  return error.empty() && unread.empty() &&
         std::all_of(keys.begin(), keys.end(), [](const KeyVerdict& k) { return k.pass || k.not_run; });
}

CaseResult evaluate_case(const TvFile& tv, const Case& c, const Binding& b) {
  CaseResult r;
  r.name = c.name;
  if (b.eval == nullptr) {
    r.error = std::string(b.id) + " has no evaluation function in this build (runner: the test-hooks build)";
    return r;
  }
  const Inputs in(c.input);
  Actuals act;
  try {
    b.eval(CaseContext{tv, c, in}, act);
  } catch (const std::exception& e) {
    r.error = e.what();
    return r;
  }
  r.unread = in.unread();
  r.keys = judge(c, act.items());
  return r;
}

const Binding* find_binding(std::span<const Binding> table, std::string_view id) noexcept {
  for (const Binding& b : table)
    if (b.id == id) return &b;
  return nullptr;
}

}  // namespace sim::test::tv
