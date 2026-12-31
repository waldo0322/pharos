// SPDX-License-Identifier: MIT
// tests/unit/plugin_route/test_template.cpp: the plug-in template src/plugins/_template/template.cpp, compiled as a
// plug-in translation unit (SIM_PLUGIN_TU) under the test symbol sim_reg_template_check. CH02 2.7a.5 step 1: the
// template holds empty L1, L2 and L3 implementations, the metadata, requires_may_change_of and the registration macro.
// Checked here: the registration against the metadata (CH02 2.7a.2 conditions 2, 5, 6, 7), the fields the template
// leaves empty (CH08 8.6.4), the default validate_of (CH02 2.7a.1) and the three layer accessors.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

#include <pharos/plugin_api.hpp>

extern const sim::plugin::detail::Registration sim_reg_template_check;

namespace {

namespace pl = sim::plugin;

// A ParamSet without keys: the template declares no parameter and reads none.
class EmptyParams final : public pl::ParamSet {
 public:
  bool has(std::string_view, std::string_view) const override { return false; }
  std::int64_t get_int(std::string_view, std::string_view) const override { return 0; }
  double get_float(std::string_view, std::string_view) const override { return 0.0; }
  bool get_bool(std::string_view, std::string_view) const override { return false; }
  std::string_view get_string(std::string_view, std::string_view) const override { return {}; }
  std::span<const std::int64_t> get_int_array(std::string_view, std::string_view) const override { return {}; }
  std::span<const double> get_float_array(std::string_view, std::string_view) const override { return {}; }
  std::span<const bool> get_bool_array(std::string_view, std::string_view) const override { return {}; }
  std::span<const std::string_view> get_string_array(std::string_view, std::string_view) const override { return {}; }
  std::span<const std::string_view> class_names() const override { return {}; }
  std::int64_t class_dwells(std::string_view) const override { return 0; }
};

// 00 0.6.1a ALG ID form (the regex of valid_alg_id), with the extension prefix of 00 0.6.3.
static_assert(pl::detail::valid_alg_id("ALG-EXT-TEMPLATE-v1"));
static_assert(!pl::detail::valid_alg_id("ALG-EXT-TEMPLATE-v0"));
static_assert(!pl::detail::valid_alg_id("ALG-EXT-TEMPLATE-v01"));
static_assert(pl::detail::valid_alg_id("ALG-EXT-TEMPLATE-v123456789012345678"));
static_assert(!pl::detail::valid_alg_id("ALG-EXT-TEMPLATE-v1234567890123456789"));

}  // namespace

TEST_CASE("plug-in template: registration and metadata agree", "[plugin_route][template]") {
  const pl::detail::Registration& reg = sim_reg_template_check;
  CHECK(reg.alg_id == "ALG-EXT-TEMPLATE-v1");
  CHECK(reg.alg_id.substr(0, 8) == "ALG-EXT-");   // extension ID (00 0.6.3, CH02 2.7a.5 step 2)
  CHECK(reg.api.major == SIM_PLUGIN_API_MAJOR);
  CHECK(reg.api.minor <= SIM_PLUGIN_API_MINOR);
  REQUIRE(reg.factory != nullptr);
  REQUIRE(reg.requires_may_change_of != nullptr);
  // No validate_of in the template: the macro registers the message-free default (CH02 2.7a.1).
  CHECK(reg.validate_of == &pl::detail::validate_none);

  const std::unique_ptr<pl::IPlugin> p = reg.factory();
  REQUIRE(p != nullptr);
  const pl::PluginMeta& m = p->meta();
  // Condition 2: the metadata ID and API equal the registration's.
  CHECK(m.alg_id == reg.alg_id);
  CHECK(m.api_required.major == reg.api.major);
  CHECK(m.api_required.minor == reg.api.minor);
  // Condition 5: non-empty layers; the template takes L1, L2 and L3 (Layer values 1, 2, 4 of CH08 8.6.4).
  CHECK(m.layers == 7);
  CHECK(p->l1() != nullptr);
  CHECK(p->l2() != nullptr);
  CHECK(p->l3() != nullptr);
  CHECK(m.l2_mode == pl::L2Mode::KEY);
  // Condition 6: requires_may_change_of on the default ParamSet equals the metadata; empty mask, no permission.
  const EmptyParams params;
  CHECK(reg.requires_may_change_of(params) == 0);
  CHECK(m.requires_may_change == 0);
  // Condition 7: no admission test, so an empty release rule.
  CHECK(m.admission_release_rule.empty());
  // The fields the template leaves for the author (CH08 8.6.4).
  CHECK(m.variant == "STANDARD");
  CHECK(m.short_name == "TEMPLATE");
  CHECK(m.decision_kinds.empty());
  CHECK(m.counters.empty());
  CHECK(m.params.empty());
  CHECK(m.citations.empty());
  CHECK_FALSE(m.uses_rng);
  CHECK_FALSE(m.reads_class_meta);
}

TEST_CASE("plug-in template: a new object per factory call", "[plugin_route][template]") {
  // CH02 2.7.2: the factory creates the plug-in objects of one run; two calls give two objects.
  const std::unique_ptr<pl::IPlugin> a = sim_reg_template_check.factory();
  const std::unique_ptr<pl::IPlugin> b = sim_reg_template_check.factory();
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  CHECK(a.get() != b.get());
}
