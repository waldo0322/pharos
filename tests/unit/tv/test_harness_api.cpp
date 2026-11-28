// SPDX-License-Identifier: MIT
// Tests of tests/harness/harness_api.hpp: the truth-override decorator of hook 1 (CH14 Algorithm 14.7 line 11) and
// the per-run seam object.
#include "harness_api.hpp"  // first: the header must be self-contained

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

namespace {

using sim::Time;
using sim::test::TargetId;
using sim::world::TargetClass;
using sim::world::TruthState;
using sim::world::TruthStateEnu;

// Two scenario targets with IDs 3 and 7 (CH10 EQ-10-006 IDs need not be contiguous) moving along east.
class ScenarioTargets final : public sim::world::ITargetSim {
 public:
  std::uint32_t target_count() const override { return 2; }
  TruthState query(TargetId id, Time t_us) const override {
    ++n_queries;
    return {t_us, id, TargetClass::AIRCRAFT, true, {{1e-6 * static_cast<double>(t_us), 0.0, 0.0}}, {{1.0, 0.0, 0.0}},
            {{0.0, 0.0, 0.0}}, 1.0};
  }
  TruthStateEnu query_enu(TargetId id, Time t_us) const override {
    ++n_queries;
    return {t_us, id, TargetClass::AIRCRAFT, true, {{1e-6 * static_cast<double>(t_us), 0.0, 0.0}}, {{1.0, 0.0, 0.0}},
            {{0.0, 0.0, 0.0}}, 1.0};
  }
  sim::world::Lifetime lifetime(TargetId id) const override { return {id == 3 ? 0 : 500, 4'000'000}; }
  std::optional<sim::world::CueEvent> cue(TargetId id) const override {
    if (id != 7) return std::nullopt;
    sim::world::CueEvent e{id, 250'000, {}};
    e.cue.range_m = 60e3;
    return e;
  }
  std::span<const TargetId> target_ids() const { return ids_; }   // the member the world package adds

  mutable std::size_t n_queries = 0;

 private:
  std::array<TargetId, 2> ids_{3, 7};
};

// FIXED-BE-like override of target 7 only: a point at rest 80 km north.
class FixedPoint final : public sim::test::ITruthOverride {
 public:
  bool overrides(TargetId id) const override { return id == 7; }
  TruthState query(TargetId id, Time t_us) const override {
    return {t_us, id, TargetClass::AIRCRAFT, true, {{0.0, 0.0, 6.4e6}}, {{0.0, 0.0, 0.0}}, {{0.0, 0.0, 0.0}}, 2.0};
  }
  TruthStateEnu query_enu(TargetId id, Time t_us) const override {
    return {t_us, id, TargetClass::AIRCRAFT, true, {{0.0, 80e3, 0.0}}, {{0.0, 0.0, 0.0}}, {{0.0, 0.0, 0.0}}, 2.0};
  }
  void on_track_look_start(Time look_start_us) override { last_look_start_us = look_start_us; }
  Time last_look_start_us = -1;
};

}  // namespace

TEST_CASE("TruthOverrideSim gives the override's truth for the listed targets only", "[harness][seams]") {
  const ScenarioTargets scenario;
  const FixedPoint fixed;
  const sim::test::TruthOverrideSim<ScenarioTargets> decorated(scenario, &fixed);
  const sim::world::ITargetSim& as_seen = decorated;   // what the sensor, the evaluator and the oracle hold

  const TruthStateEnu t7 = as_seen.query_enu(7, 2'000'000);
  CHECK(t7.p_enu_m.v[1] == 80e3);
  CHECK(t7.rcs_mean_m2 == 2.0);
  CHECK(as_seen.query(7, 2'000'000).p_ecef_m.v[2] == 6.4e6);
  CHECK(scenario.n_queries == 0);   // the scenario model is not asked for an overridden target

  const TruthStateEnu t3 = as_seen.query_enu(3, 2'000'000);
  CHECK(t3.p_enu_m.v[0] == 2.0);
  CHECK(as_seen.query(3, 1'000'000).p_ecef_m.v[0] == 1.0);
  CHECK(scenario.n_queries == 2);

  // Lifetimes, cues, the target count and the ID list stay those of the scenario.
  CHECK(as_seen.target_count() == 2);
  CHECK(as_seen.lifetime(7).t_spawn_us == 500);
  REQUIRE(as_seen.cue(7).has_value());
  CHECK(as_seen.cue(7)->t_us == 250'000);
  CHECK_FALSE(as_seen.cue(3).has_value());
  const std::span<const TargetId> ids = decorated.target_ids();
  REQUIRE(ids.size() == 2);
  CHECK(ids.data() == scenario.target_ids().data());   // forwarded, not copied
  CHECK(ids[0] < ids[1]);
}

TEST_CASE("TruthOverrideSim without an override is the scenario's target simulation", "[harness][seams]") {
  const ScenarioTargets scenario;
  const sim::test::TruthOverrideSim<ScenarioTargets> decorated(scenario, nullptr);
  CHECK(decorated.query_enu(7, 3'000'000).p_enu_m.v[0] == 3.0);
  CHECK(decorated.query(3, 0).p_ecef_m.v[0] == 0.0);
  CHECK(scenario.n_queries == 2);
}

TEST_CASE("Seams: defaults are the release behaviour; the set functions change one run's object only",
          "[harness][seams]") {
  sim::test::Seams a;
  const sim::test::Seams b;
  CHECK(a.truth == nullptr);
  CHECK(a.amplitude == nullptr);
  CHECK(a.injector == nullptr);
  CHECK_FALSE(a.gate_bypass);
  CHECK_FALSE(a.imm_mode_dump);
  CHECK_FALSE(static_cast<bool>(a.make_rrm));

  sim::test::set_gate_bypass(a, true);
  sim::test::set_imm_mode_dump(a, true);
  CHECK(a.gate_bypass);
  CHECK(a.imm_mode_dump);
  CHECK_FALSE(b.gate_bypass);   // no library-global state
  CHECK_FALSE(b.imm_mode_dump);
  sim::test::set_gate_bypass(a, false);
  CHECK_FALSE(a.gate_bypass);

  // The replay resource manager enters through the factory, which owns nothing until the run calls it.
  bool called = false;
  a.make_rrm = [&called](const sim::test::RrmSeamContext&) -> std::unique_ptr<sim::control::IResourceManager> {
    called = true;
    return nullptr;
  };
  CHECK(static_cast<bool>(a.make_rrm));
  CHECK_FALSE(called);
  static_assert(std::is_abstract_v<sim::test::ITruthOverride> && std::is_abstract_v<sim::test::IAmplitudeGate> &&
                std::is_abstract_v<sim::test::ITrackInjector>);
}
