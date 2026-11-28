// SPDX-License-Identifier: MIT
// Public plug-in API member ParamSet::class_dwells (CH02 2.7.2). The check is that a static
// requires_may_change_of(const ParamSet&) can compute the K
// rule of ALG-EDF-v1 (CH09 9.1.3): K iff some class has a band whose k differs from the class's declared dwells.
#include <pharos/plugin_api.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

namespace {

using sim::plugin::MayChange;
using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;

// A host-side parameter set with class keys only: alg.<s>.<class>.k and track_class.<class>.dwells.
class TableParamSet final : public ParamSet {
 public:
  struct ClassRow {
    std::string name;
    std::int64_t dwells;                  // track_class.<class>.dwells
    std::vector<std::int64_t> band_k;     // alg.<s>.<class>.k
  };
  explicit TableParamSet(std::vector<ClassRow> rows) : rows_(std::move(rows)) {
    for (const ClassRow& r : rows_) names_.emplace_back(r.name);
  }
  bool has(std::string_view key, std::string_view cls) const override { return key == "k" && find(cls) != nullptr; }
  std::int64_t get_int(std::string_view, std::string_view) const override { return 0; }
  double get_float(std::string_view, std::string_view) const override { return 0.0; }
  bool get_bool(std::string_view, std::string_view) const override { return false; }
  std::string_view get_string(std::string_view, std::string_view) const override { return {}; }
  std::span<const std::int64_t> get_int_array(std::string_view key, std::string_view cls) const override {
    const ClassRow* r = find(cls);
    return (key == "k" && r != nullptr) ? std::span<const std::int64_t>(r->band_k) : std::span<const std::int64_t>();
  }
  std::span<const double> get_float_array(std::string_view, std::string_view) const override { return {}; }
  std::span<const bool> get_bool_array(std::string_view, std::string_view) const override { return {}; }
  std::span<const std::string_view> get_string_array(std::string_view, std::string_view) const override { return {}; }
  std::span<const std::string_view> class_names() const override { return names_; }
  std::int64_t class_dwells(std::string_view cls) const override {
    const ClassRow* r = find(cls);
    if (r == nullptr) {
      ++access_violations;   // PARAM_ACCESS: cls is not a track class of the run
      return 0;
    }
    return r->dwells;
  }
  mutable int access_violations = 0;

 private:
  const ClassRow* find(std::string_view cls) const {
    for (const ClassRow& r : rows_)
      if (r.name == cls) return &r;
    return nullptr;
  }
  std::vector<ClassRow> rows_;
  std::vector<std::string_view> names_;   // views into rows_, which never changes after construction
};

// The plug-in side: the K rule of CH09 9.1.3, written against the public header only.
class BandPlugin final : public sim::plugin::IPlugin {
 public:
  static constexpr sim::plugin::ApiVersion kApiRequired{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
  static MayChangeMask requires_may_change_of(const ParamSet& p) {
    for (const std::string_view cls : p.class_names())
      for (const std::int64_t k : p.get_int_array("k", cls))
        if (k != p.class_dwells(cls)) return static_cast<MayChangeMask>(MayChange::K);
    return 0;
  }
  const sim::plugin::PluginMeta& meta() const override { return meta_; }
  void init(sim::plugin::InitContext&, const ParamSet& p) override {
    meta_.requires_may_change = requires_may_change_of(p);   // same input at S2 and at init (CH08 8.6.3)
  }

 private:
  sim::plugin::PluginMeta meta_{};
};
std::unique_ptr<BandPlugin> make_band_plugin() { return std::make_unique<BandPlugin>(); }

}  // namespace

#define SIM_PLUGIN_REG_SYMBOL sim_reg_services_band_test
SIM_REGISTER_PLUGIN("ALG-BANDTEST-v1", make_band_plugin);
#undef SIM_PLUGIN_REG_SYMBOL

TEST_CASE("ParamSet::class_dwells lets requires_may_change_of compute the K rule of ALG-EDF-v1",
          "[services][plugin_api]") {
  const sim::plugin::detail::Registration& reg = sim_reg_services_band_test;
  REQUIRE(reg.alg_id == "ALG-BANDTEST-v1");
  REQUIRE(reg.requires_may_change_of != nullptr);

  SECTION("every band k equals the class dwells: no permission needed") {
    const TableParamSet p({{"aircraft", 1, {1, 1, 1}}, {"fighter", 2, {2, 2}}});
    CHECK(reg.requires_may_change_of(p) == 0);
    CHECK(p.access_violations == 0);
  }
  SECTION("one band differs: K, also when all bands of the class are equal among themselves") {
    const TableParamSet a({{"aircraft", 1, {1, 2, 1}}});
    CHECK(reg.requires_may_change_of(a) == static_cast<MayChangeMask>(MayChange::K));
    const TableParamSet b({{"aircraft", 1, {3, 3, 3}}});   // equal bands, all unlike the class dwells
    CHECK(reg.requires_may_change_of(b) == static_cast<MayChangeMask>(MayChange::K));
  }
  SECTION("registry-default parameter set (no track class): 0 (CH02 2.7a.2 self-check 6)") {
    const TableParamSet p({});
    CHECK(p.class_names().empty());
    CHECK(reg.requires_may_change_of(p) == 0);
  }
  SECTION("a class outside class_names(): 0 and one PARAM_ACCESS violation") {
    const TableParamSet p({{"aircraft", 1, {1}}});
    CHECK(p.class_dwells("fighter") == 0);
    CHECK(p.access_violations == 1);
    CHECK(p.class_dwells("aircraft") == 1);
  }
}
