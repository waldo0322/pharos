// SPDX-License-Identifier: MIT
// ALG-WB-v1 (CH09 9.7): TV-ALG-010 (threshold and integer roots for lambda_WB = 1 and 0.5), the lambda rule of
// EQ-09-052, the measurement record of 9.7.2, the metadata against the registry entry (CH02 2.7a.2) and the request
// rules of 9.7.4.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fakes.hpp"
#include "plugins/wb/wb.hpp"
#include "registry_check.hpp"

extern const sim::plugin::detail::Registration sim_reg_wb;   // src/plugins/wb/wb.cpp (sim_plugin_wb)

using namespace l1test;
using Catch::Matchers::WithinRel;
using sim::plugins::wb::WbPlugin;
using Params = sim::core::config::ConfigParamSet;

namespace {

std::unique_ptr<WbPlugin> make_wb(const std::function<void(Params&)>& edit = {}) {
  const std::shared_ptr<Params> ps = default_params("ALG-WB-v1");
  if (edit) edit(*ps);
  auto p = std::make_unique<WbPlugin>();
  FakeInit init("IMM-TRACE");
  p->init(init, *ps);
  REQUIRE_FALSE(ps->violated());
  return p;
}

constexpr Time kSq = 10'000'000;      // s_q, t_post and the interval bounds of TV-ALG-009
constexpr Time kTpost = kSq + 1500;

// TV-ALG-010 measurement: R = 60 km, sigma_R = 20 m, sigma_B = sigma_E = 1.75 mrad.
sim::TrackView tv010_view(TrackId id, Time t_last_look, double mu_cv = 0.9) {
  sim::TrackView v = make_view(id, t_last_look);
  v.meas_last = sim::MeasLast{t_last_look, 60000.0, 20.0, 1.75e-3, 1.75e-3};
  set_modes(v, {{sim::ModeId::CV, mu_cv}, {sim::ModeId::CT, 1.0 - mu_cv}});
  return v;
}

// Predicted position covariance with trace 3 (2000 + 400 dt^2 + dt^3 / 3) m^2.
void tv010_context(FakeL1& ctx) {
  ctx.pos_cov = [](TrackId, Time t) {
    const double dt = static_cast<double>(t - kTpost) / 1e6;
    const double p = 2000.0 + 400.0 * dt * dt + 1.0 * std::pow(dt, 3) / 3.0;
    return pos_cov_enu(p, p, p);
  };
  ctx.t_now = kTpost;
}

sim::LookOutcome outcome(TrackId id, Time t_start, const sim::TrackView& after) {
  sim::LookOutcome o{};
  o.job_id = 1;
  o.track_id = id;
  o.kind = sim::LookKind::TRACK;
  o.t_start_us = t_start;
  o.t_end_us = t_start + 1000;
  o.detected = true;
  o.view_after = after;
  return o;
}

Time interval_of(const WbPlugin& p, const sim::TrackView& v) {
  FakeL1 ctx;
  tv010_context(ctx);
  return p.revisit(ctx, v, kSq).t_rev_us;
}

}  // namespace

TEST_CASE("ALG-WB-v1 metadata equals its registry entry (CH02 2.7a.2 conditions 2 - 7)", "[wb][registry]") {
  CHECK(meta_params(WbPlugin().meta()) == canonical_params("ALG-WB-v1"));
  CHECK(self_check(sim_reg_wb).empty());
  const WbPlugin p;
  CHECK(p.meta().short_name == "WB");
  CHECK(p.meta().variant == "IMM-TRACE");
  REQUIRE(p.meta().decision_kinds.size() == 1);
  CHECK(p.meta().decision_kinds[0].name == "WB-REVISIT");
  CHECK(p.meta().requires_may_change == 0);
  CHECK(make_wb([](Params& ps) { ps.set_int("wcet_revisit_us", 77); })->meta().decision_kinds[0].wcet_us == 77);
  CHECK(meta_citations(p.meta()) == canonical_citations("ALG-WB-v1"));   // CH08 8.6.4
  CHECK(meta_citations(p.meta()) == std::vector<std::string>{"watson1994tracking"});
  // IMM-TRACE is standard; only the keys of the experimental decision overhead are experimental (CH09 9.1.6).
  CHECK(non_standard_classes("ALG-WB-v1") ==
        std::vector<std::string>{"alg.wb.wcet_basis EXPERIMENTAL", "alg.wb.wcet_revisit_us EXPERIMENTAL",
                                 "alg.wb.wcet_source EXPERIMENTAL"});
  sim::plugins::wb::WbPlugin q;
  FakeInit other("COVARIANCE");
  // Not a variant of the entry. The host puts the policy ID before the text.
  CHECK_THROWS_WITH(q.init(other, *default_params("ALG-WB-v1")), "unknown variant COVARIANCE");
  const auto swapped = default_params("ALG-WB-v1");
  swapped->set_int("t_min_us", 200'000);
  swapped->set_int("t_max_us", 199'999);
  FakeInit own("IMM-TRACE");
  CHECK_THROWS_WITH(q.init(own, *swapped), "t_min_us > t_max_us");
}

TEST_CASE("TV-ALG-010 WB threshold and integer roots (EQ-09-050, EQ-09-051, EQ-09-046)", "[wb][tv]") {
  const sim::MeasLast m{0, 60000.0, 20.0, 1.75e-3, 1.75e-3};
  CHECK_THAT(WbPlugin::threshold(1.0, m), WithinRel(22450.0, 1e-12));   // Tr[R_q]
  CHECK_THAT(WbPlugin::threshold(0.5, m), WithinRel(11225.0, 1e-12));
  SECTION("lambda_WB = 1 (CONSTANT, default)") {
    const auto p = make_wb();
    FakeL1 ctx;
    tv010_context(ctx);
    const WbPlugin::Revisit rv = p->revisit(ctx, tv010_view(1, kSq), kSq);
    CHECK_THAT(rv.threshold_m2, WithinRel(22450.0, 1e-12));
    CHECK(rv.t_rev_us == 3'698'286);   // continuous root dt = 3.696786764 s
    CHECK_FALSE(rv.upper_clamp);
    p->on_look_complete(ctx, outcome(1, kSq, tv010_view(1, kSq)), sim::plugin::JobView{});
    REQUIRE(ctx.requests.size() == 1);
    CHECK(ctx.requests[0].mode == sim::plugin::ReleaseMode::EXPLICIT);
    CHECK(ctx.requests[0].release_us == kSq + 3'698'286);
    CHECK(ctx.requests[0].deadline_us == kSq + 2 * 3'698'286);
    CHECK(ctx.requests[0].k == 0);
    CHECK(ctx.decisions == std::vector<sim::plugin::DecisionKindId>{0});
    CHECK(ctx.order == std::vector<std::string>{"decision", "request"});
  }
  SECTION("lambda_WB = 0.5 (CONSTANT with alg.wb.lambda = 0.5)") {
    const auto p = make_wb([](Params& ps) { ps.set_float("lambda", 0.5); });
    CHECK(interval_of(*p, tv010_view(1, kSq)) == 2'086'353);   // continuous root 2.084853701 s
  }
  SECTION("lambda_WB = 0.5 from CV-ADJUSTED (mu_CV < pi_CV), lambda_WB,0 at mu_CV = pi_CV (EQ-09-052)") {
    const auto p = make_wb([](Params& ps) { ps.set_string("lambda_rule", "CV-ADJUSTED"); });
    CHECK(interval_of(*p, tv010_view(1, kSq, 0.3)) == 2'086'353);
    CHECK(interval_of(*p, tv010_view(1, kSq, 0.5)) == 3'698'286);   // equality keeps lambda_WB,0 [A]
    CHECK(interval_of(*p, tv010_view(1, kSq, 0.9)) == 3'698'286);
    CHECK(p->lambda_of(tv010_view(1, kSq, 0.49)) == 0.5);
    // CONSTANT ignores the mode probabilities.
    CHECK(make_wb()->lambda_of(tv010_view(1, kSq, 0.1)) == 1.0);
  }
}

TEST_CASE("ALG-WB-v1 interval ends and measurement record (9.7.2, EQ-09-046)", "[wb]") {
  const auto p = make_wb();
  FakeL1 ctx;
  tv010_context(ctx);
  SECTION("trace already above the threshold at T_rev,min") {
    sim::TrackView v = tv010_view(1, kSq);
    v.meas_last->sigma_r_m = 1.0;
    v.meas_last->sigma_b_rad = v.meas_last->sigma_e_rad = 1e-5;   // threshold 1.72 m^2 < 6000 m^2
    CHECK(p->revisit(ctx, v, kSq).t_rev_us == 100'000);
  }
  SECTION("trace never reaches the threshold: T_rev,max") {
    sim::TrackView v = tv010_view(1, kSq);
    v.meas_last->range_m = 1.0e6;
    const WbPlugin::Revisit rv = p->revisit(ctx, v, kSq);
    CHECK(rv.t_rev_us == 4'000'000);
    CHECK(rv.upper_clamp);
  }
  SECTION("a confirmed track without a measurement record is a defect (E-PLG)") {
    sim::TrackView v = tv010_view(1, kSq);
    v.meas_last.reset();
    CHECK_THROWS_WITH(p->on_track_confirmed(ctx, v), "the track has no measurement record (TrackView.meas_last)");
  }
  SECTION("confirmation: s_ref = t_last_look_us; mu of the confirmation view") {
    p->on_track_confirmed(ctx, tv010_view(4, kSq));
    REQUIRE(ctx.requests.size() == 1);
    CHECK(ctx.requests[0].track == 4);
    CHECK(ctx.requests[0].release_us == kSq + 3'698'286);
  }
  SECTION("a deleted track gets no request") {
    sim::LookOutcome o = outcome(1, kSq, tv010_view(1, kSq));
    o.deleted = true;
    p->on_look_complete(ctx, o, sim::plugin::JobView{});
    CHECK(ctx.requests.empty());
  }
}
