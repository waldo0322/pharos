// SPDX-License-Identifier: MIT
// tests/harness/tv/binding.hpp. The binding table from test-vector ID to evaluation function: a binding reads the inputs of one case and produces one actual value per expected key; judge()
// compares them. The Catch2 front end (tests/unit/tv) registers one test case per binding; a --verify vectors front
// end can iterate the same table and run the bindings whose runner is kEngine.
#pragma once

#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "tv/compare.hpp"
#include "tv/tv_file.hpp"

namespace sim::test::tv {

// Who can compute the expected values: the release engine code alone (kEngine), the test executable only, with test
// code such as INF-VVSTAT-v1 or a harness (kTests), or the test executable of the test-hooks build only, through a
// seam that pharos.exe does not contain (kTestHooks, PHAROS_TEST_HOOKS; CH14 14.1.2, 14.2.4 rule S6). The entry of a
// kTestHooks binding has no evaluation function outside that build.
enum class Runner : std::uint8_t { kEngine, kTests, kTestHooks };

// Typed read access to case.input. Every getter marks its key as read; a missing key or a value of another type is
// a TvError. After the binding returns, unread input keys are reported as errors (exact key set).
class Inputs {
 public:
  explicit Inputs(const serial::TomlValue& table) : table_(&table) {}

  bool has(std::string_view key) const;  // marks nothing
  const serial::TomlValue& raw(std::string_view key) const;
  double f64(std::string_view key) const;          // TOML real
  std::int64_t i64(std::string_view key) const;    // TOML integer
  std::uint64_t u64(std::string_view key) const;   // "0x" + 16 hex digits
  bool boolean(std::string_view key) const;
  const std::string& str(std::string_view key) const;
  std::vector<double> f64s(std::string_view key) const;
  std::vector<std::int64_t> i64s(std::string_view key) const;
  std::vector<std::uint64_t> u64s(std::string_view key) const;
  std::vector<std::string> strs(std::string_view key) const;
  std::vector<std::vector<double>> f64_matrix(std::string_view key) const;

  std::vector<std::string> unread() const;

 private:
  const serial::TomlValue* table_;
  mutable std::set<std::string, std::less<>> read_;
};

// Actual values of one case, one per expected key, in the order the binding sets them.
class Actuals {
 public:
  void set(std::string_view key, serial::TomlValue v);
  void f64(std::string_view key, double x) { set(key, serial::TomlValue::real(x)); }
  void i64(std::string_view key, std::int64_t x) { set(key, serial::TomlValue::integer(x)); }
  void u64(std::string_view key, std::uint64_t x) { set(key, serial::TomlValue::string(u64_text(x))); }
  void boolean(std::string_view key, bool b) { set(key, serial::TomlValue::boolean(b)); }
  void str(std::string_view key, std::string s) { set(key, serial::TomlValue::string(std::move(s))); }
  void f64s(std::string_view key, std::span<const double> xs);
  void i64s(std::string_view key, std::span<const std::int64_t> xs);
  void u64s(std::string_view key, std::span<const std::uint64_t> xs);
  void strs(std::string_view key, std::span<const std::string> xs);
  void f64_matrix(std::string_view key, const std::vector<std::vector<double>>& m);

  const std::vector<std::pair<std::string, serial::TomlValue>>& items() const noexcept { return items_; }

 private:
  std::vector<std::pair<std::string, serial::TomlValue>> items_;
};

// What a binding sees: the TV (for its [[data]] files), the case and its inputs.
struct CaseContext {
  const TvFile& tv;
  const Case& c;
  const Inputs& in;
};

using EvalFn = void (*)(const CaseContext&, Actuals&);

struct Binding {
  std::string_view id;  // TV ID
  Runner runner;
  EvalFn eval;
};

struct CaseResult {
  std::string name;
  std::vector<KeyVerdict> keys;
  std::string error;                   // exception text of the binding, empty when it returned
  std::vector<std::string> unread;     // input keys the binding never read
  bool pass() const;                   // no error, no unread key, every key passed or is not run
};

// Runs the binding on one case and judges the result.
CaseResult evaluate_case(const TvFile& tv, const Case& c, const Binding& b);

const Binding* find_binding(std::span<const Binding> table, std::string_view id) noexcept;

}  // namespace sim::test::tv
