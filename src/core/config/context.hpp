// SPDX-License-Identifier: MIT
// src/core/config/context.hpp (sim_core). The facts of the merged tree D that the cond atoms of CH10 10.1.6a read
// (registry::CondContext), tree-wide or for one [[target]] / [[target_group]] element (element evaluation: an
// unprefixed path is a field of that element). Undeclared values are registry defaults; an undeclared element field
// takes the default_if / default of its schema element, evaluated for the same element.
#pragma once

#include <map>
#include <string>
#include <string_view>

#include "core/config/schema.hpp"
#include "core/registry/cond.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

// Item ID -> run variant (the [models] declaration, else the registry default variant), ID byte order.
using VariantMap = std::map<std::string, std::string, std::less<>>;

class TreeContext final : public registry::CondContext {
 public:
  TreeContext(const serial::TomlValue& tree, const Schema& schema, const VariantMap& variants);
  // The context of one element of section ("target" or "target_group").
  TreeContext for_element(std::string_view section, const serial::TomlValue& element) const;

  std::string_view variant_of(std::string_view item_id) const override;
  bool plugin_listed(std::string_view alg_id) const override;
  bool has_aircraft() const override;
  bool has_kind(std::string_view kind) const override;
  bool has_group() const override;
  bool key_equals(std::string_view path, std::string_view value) const override;
  bool declared(std::string_view path) const override;
  std::int64_t explicit_count() const override;

  // The value of a global key: declared, else its default_if / default; nullptr when it has none.
  const serial::TomlValue* global_value(std::string_view path) const;
  // The value of field f of an element of section: declared, else its default_if / default for that element.
  const serial::TomlValue* field_value(std::string_view section, const serial::TomlValue& element,
                                       std::string_view field) const;
  bool evaluate(const registry::Cond& c) const;

 private:
  const serial::TomlValue& tree_;
  const Schema& schema_;
  const VariantMap& variants_;
  std::string_view section_;
  const serial::TomlValue* element_ = nullptr;
  mutable int depth_ = 0;
};

// The physical class of a target kind (CH10 10.3.1): AIRCRAFT for the four kinds.
bool kind_is_aircraft(std::string_view kind) noexcept;

}  // namespace sim::core::config
