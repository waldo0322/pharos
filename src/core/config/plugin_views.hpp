// SPDX-License-Identifier: MIT
// src/core/config/plugin_views.hpp (sim_core). The host implementations of the read-only dictionaries of CH02
// 2.7.2 over the resolved configuration C (sim_core holds them; the plug-in host reuses the ParamSet
// for init()), and the stage-S2 part of CH02 Algorithm 2.6: the list-level CFG_PLUGIN checks, S2_CALL of
// requires_may_change_of (CFG_COMBINATION rule 11) and validate_of (CFG_PLUGIN_RULE, W-PLGRULE), and the plug-in
// order of policy.plugins (CH10 10.2.4).
#pragma once

#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/layers.hpp"
#include "core/config/schema.hpp"
#include "core/errors.hpp"
#include "core/registry/registry.hpp"

namespace sim::core::config {

// Typed, contiguous copies of leaf values (CH02 2.7.2: int64, float64, bool, string or enumeration, and
// one-level arrays of them; the elements of bool and string arrays are stored contiguously).
class LeafTable {
 public:
  enum class Type : std::uint8_t { kInt, kFloat, kBool, kString, kIntArray, kFloatArray, kBoolArray, kStringArray };
  struct Leaf {
    Type type = Type::kInt;
    std::int64_t i = 0;
    double f = 0.0;
    bool b = false;
    std::string s;
    std::vector<std::int64_t> ia;
    std::vector<double> fa;
    std::unique_ptr<bool[]> ba;
    std::size_t bn = 0;
    std::vector<std::string> sa;
    std::vector<std::string_view> sv;  // views of sa
  };
  // Adds the value when the schema type is a readable leaf type; false otherwise.
  bool add(std::string key, const TypeSpec& type, const serial::TomlValue& v);
  // Stores a value given directly (a key set twice keeps the last value).
  void put(std::string key, Leaf leaf);
  const Leaf* find(std::string_view key) const;

 private:
  std::map<std::string, Leaf, std::less<>> leaves_;  // node-based: the views stay valid
};

// Contract violations of one S2 call or one init() (CH02 2.7.2): reads of undeclared keys, of paths with has()
// false and with another type. The calls return 0, "" or an empty span and never throw into plug-in code.
class AccessRecord {
 public:
  bool violated() const noexcept { return violated_; }
  std::string_view refused_key() const noexcept { return key_.view(); }   // the key of the first violation
  void clear() const noexcept {
    violated_ = false;
    key_.clear();
  }
  // From now on a refused read of this object is noted in `other`, which so keeps the first one of both objects.
  void note_in(const AccessRecord& other) const noexcept { other_ = &other; }
  // A refused read. The parts together are the key; they are copied, because a plug-in may pass a temporary string.
  void note(std::initializer_list<std::string_view> parts) const noexcept {
    if (other_ != nullptr) return other_->note(parts);
    if (violated_) return;
    violated_ = true;
    key_ = plugin_text(parts);
  }

 private:
  mutable const AccessRecord* other_ = nullptr;
  mutable bool violated_ = false;
  mutable PluginText key_;
};

// ParamSet of one plug-in: alg.<s>.<key> and, with cls, alg.<s>.<cls>.<key> of C, typed by the plug-in's
// parameter schema (the alg.<s>. elements of the configuration schema). The one ParamSet implementation of the tree:
// stage S2 and the plug-in host's init() both use it.
class ConfigParamSet final : public plugin::ParamSet, public AccessRecord {
 public:
  ConfigParamSet(const serial::TomlValue& c, const Schema& schema, std::string_view config_prefix,
                 std::span<const std::string> classes);
  // A set filled value by value instead of from C, for runs assembled in code and for plug-ins whose keys are not
  // in the configuration schema (test plug-ins). The declared keys are the keys set; classes are the track classes
  // of the run in any order. Keys and cls as for the getters.
  explicit ConfigParamSet(std::vector<std::string> classes = {});
  void set_int(std::string_view key, std::int64_t v, std::string_view cls = {});
  void set_float(std::string_view key, double v, std::string_view cls = {});
  void set_bool(std::string_view key, bool v, std::string_view cls = {});
  void set_string(std::string_view key, std::string v, std::string_view cls = {});
  void set_int_array(std::string_view key, std::vector<std::int64_t> v, std::string_view cls = {});
  void set_float_array(std::string_view key, std::vector<double> v, std::string_view cls = {});
  void set_bool_array(std::string_view key, const std::vector<bool>& v, std::string_view cls = {});
  void set_string_array(std::string_view key, std::vector<std::string> v, std::string_view cls = {});
  void set_class_dwells(std::string_view cls, std::int64_t dwells);   // track_class.<cls>.dwells

  bool has(std::string_view key, std::string_view cls = {}) const override;
  std::int64_t get_int(std::string_view key, std::string_view cls = {}) const override;
  double get_float(std::string_view key, std::string_view cls = {}) const override;
  bool get_bool(std::string_view key, std::string_view cls = {}) const override;
  std::string_view get_string(std::string_view key, std::string_view cls = {}) const override;
  std::span<const std::int64_t> get_int_array(std::string_view key, std::string_view cls = {}) const override;
  std::span<const double> get_float_array(std::string_view key, std::string_view cls = {}) const override;
  std::span<const bool> get_bool_array(std::string_view key, std::string_view cls = {}) const override;
  std::span<const std::string_view> get_string_array(std::string_view key, std::string_view cls = {}) const override;
  std::span<const std::string_view> class_names() const override { return class_views_; }
  // CH02 2.7.2: track_class.<cls>.dwells of C (= TrackView.k_decl); 0 and a violation for a class outside
  // class_names().
  std::int64_t class_dwells(std::string_view cls) const override;

 private:
  const LeafTable::Leaf* get(std::string_view key, std::string_view cls, LeafTable::Type t) const;
  void put(std::string_view key, std::string_view cls, LeafTable::Leaf leaf);
  LeafTable leaves_;
  std::map<std::string, std::int64_t, std::less<>> dwells_;
  std::vector<std::string> classes_;
  std::vector<std::string_view> class_views_;
};

// ResolvedConfigView of C (CH02 2.7.2): the readable sections only.
class ConfigView final : public plugin::ResolvedConfigView, public AccessRecord {
 public:
  ConfigView(const serial::TomlValue& c, const Schema& schema, std::span<const std::string> classes);

  bool has(std::string_view path) const override;
  std::int64_t get_int(std::string_view path) const override;
  double get_float(std::string_view path) const override;
  bool get_bool(std::string_view path) const override;
  std::string_view get_string(std::string_view path) const override;
  std::span<const std::int64_t> get_int_array(std::string_view path) const override;
  std::span<const double> get_float_array(std::string_view path) const override;
  std::span<const bool> get_bool_array(std::string_view path) const override;
  std::span<const std::string_view> get_string_array(std::string_view path) const override;
  std::span<const std::string_view> class_names() const override { return class_views_; }

  // CH02 2.7.2 readable sections and [models] prefixes.
  static bool readable(std::string_view path) noexcept;

 private:
  const LeafTable::Leaf* get(std::string_view path, LeafTable::Type t) const;
  LeafTable leaves_;
  std::vector<std::string> classes_;
  std::vector<std::string_view> class_views_;
};

using RegistrationTable = std::span<const plugin::detail::Registration* const>;

// The S2 part of CH02 Algorithm 2.6 for the policy.plugins of C, then the rewrite of policy.plugins in plug-in
// order (lowest layer of the registry entry, CH10 10.2.4). Message texts and order: CH10 10.5.3.
void check_plugins(serial::TomlValue& c, const Merged& d, const Schema& schema, const registry::Registry& reg,
                   std::span<const std::string> classes, RegistrationTable table, ValidationLog& log);

// The MayChange bits of radar_control.policy_may_change (CH08 8.6.3 token names).
plugin::MayChangeMask may_change_mask(const serial::TomlValue& c);

}  // namespace sim::core::config
