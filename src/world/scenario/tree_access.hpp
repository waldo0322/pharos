// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/tree_access.hpp (sim_world). Typed reads of the resolved configuration tree C and writes of
// the resolved scenario tree S (CH10 10.4.4) by dotted path. C holds every active key with its default (10.1.4), so
// a missing key means "inactive" and the caller's fallback is used.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/toml_tree.hpp"

namespace sim::world::scenario::detail {

using serial::TomlValue;

std::optional<std::int64_t> opt_int(const TomlValue& t, std::string_view dotted);
// float64 places: an integer value is taken as its exact binary64 (CH10 10.1.1).
std::optional<double> opt_real(const TomlValue& t, std::string_view dotted);
std::optional<std::string> opt_string(const TomlValue& t, std::string_view dotted);
std::optional<bool> opt_bool(const TomlValue& t, std::string_view dotted);

std::int64_t get_int(const TomlValue& t, std::string_view dotted, std::int64_t fallback);
double get_real(const TomlValue& t, std::string_view dotted, double fallback);
std::string get_string(const TomlValue& t, std::string_view dotted, std::string_view fallback);
bool get_bool(const TomlValue& t, std::string_view dotted, bool fallback);

std::vector<double> get_reals(const TomlValue& t, std::string_view dotted);
std::vector<std::int64_t> get_ints(const TomlValue& t, std::string_view dotted);
std::vector<std::string> get_strings(const TomlValue& t, std::string_view dotted);

// Sets a value by dotted path, creating the intermediate tables.
void set_path(TomlValue& table, std::string_view dotted, TomlValue v);
// Removes a value by dotted path and every table the removal leaves empty; false when it was not there.
bool erase_path(TomlValue& table, std::string_view dotted);

// The array of tables at key of root ([[target]], [[target_group]]); empty when absent.
const std::vector<TomlValue>& elements(const TomlValue& root, std::string_view key);

}  // namespace sim::world::scenario::detail
