// SPDX-License-Identifier: MIT
// ALG-VKB-v1 (CH09 9.6): TV-ALG-009 (COVARIANCE root), the experimental parts TV-ALG-008 (ANALYTIC) and TV-ALG-018
// (K-SELECT), the metadata against the registry entry (CH02 2.7a.2, CH08 8.6.4 citations, registry classes),
// requires_may_change_of (CH09 9.1.3) and the request rules of 9.6.5.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <pharos/geo.hpp>

#include "fakes.hpp"
#include "plugins/vkb/vkb.hpp"
#include "registry_check.hpp"

extern const sim::plugin::detail::Registration sim_reg_vkb;   // src/plugins/vkb/vkb.cpp (sim_plugin_vkb)

using namespace l1test;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using sim::plugins::vkb::VkbPlugin;
using Params = sim::core::config::ConfigParamSet;

namespace {

std::unique_ptr<VkbPlugin> make_vkb(const std::string& variant, const std::function<void(Params&)>& edit = {}) {
  const std::shared_ptr<Params> ps = default_params("ALG-VKB-v1");
  if (edit) edit(*ps);
  auto p = std::make_unique<VkbPlugin>();
  FakeInit init(variant);
  p->init(init, *ps);
  REQUIRE_FALSE(ps->violated());   // no read of an undeclared or absent key (CH02 2.7.2)
  return p;
}

// TV-ALG-009 synthetic angular covariance (rad^2) as a function of the prediction span dt (s).
sim::PosCovResult tv009_cov(double dt) {
  const double vb = 1.0e-6 + std::pow(1.5e-3, 2) * dt * dt + std::pow(1.0e-3, 2) * std::pow(dt, 3) / 3.0;
  const double ve = 0.5 * vb;
  return pos_cov_be(vb, ve, 0.3 * std::sqrt(vb * ve));
}

constexpr Time kSq = 10'000'000;          // s_q of TV-ALG-009 and TV-ALG-010
constexpr Time kTpost = kSq + 1500;       // t_post

void tv009_context(FakeL1& ctx) {
  ctx.radar_v.bw = [](int, bool two_way, double) { return two_way ? 0.0 : sim::geo::deg_to_rad(2.2); };
  ctx.pos_cov = [](TrackId, Time t) { return tv009_cov(static_cast<double>(t - kTpost) / 1e6); };
  ctx.t_now = kTpost;
}

sim::LookOutcome outcome(TrackId id, Time t_start, const sim::TrackView& after) {
  sim::LookOutcome o{};
  o.job_id = 1;
  o.track_id = id;
  o.kind = sim::LookKind::TRACK;
  o.t_start_us = t_start;
  o.t_first_dwell_us = t_start;
  o.t_end_us = t_start + 1000;
  o.detected = true;
  o.view_after = after;
  return o;
}

}  // namespace

TEST_CASE("ALG-VKB-v1 metadata equals its registry entry (CH02 2.7a.2 conditions 2 - 7)", "[vkb][registry]") {
  CHECK(meta_params(VkbPlugin().meta()) == canonical_params("ALG-VKB-v1"));
  CHECK(self_check(sim_reg_vkb).empty());
  const VkbPlugin p;
  CHECK(p.meta().short_name == "VKB");
  CHECK(p.meta().variant == "COVARIANCE");                   // registry default variant before init (CH08 8.6.5)
  REQUIRE(p.meta().decision_kinds.size() == 1);
  CHECK(p.meta().decision_kinds[0].name == "VKB-REVISIT");   // CH09 9.1.6
  CHECK_FALSE(p.meta().reads_class_meta);                     // CH09 9.1.3
  CHECK_FALSE(p.meta().uses_rng);
  CHECK(meta_citations(p.meta()) == canonical_citations("ALG-VKB-v1"));   // CH08 8.6.4
  CHECK(meta_citations(p.meta()) == std::vector<std::string>{"vankeuk1993phased"});
  // CH09 9.6: COVARIANCE and snr_control = OFF are the standard reading; the ANALYTIC variant, the K-SELECT value and
  // the keys only they and the experimental decision overhead read are experimental (registry classes).
  CHECK(non_standard_classes("ALG-VKB-v1") ==
        std::vector<std::string>{"alg.vkb.analytic.sigma_mps2 EXPERIMENTAL", "alg.vkb.analytic.theta_s EXPERIMENTAL",
                                 "alg.vkb.sn0_db EXPERIMENTAL", "alg.vkb.snr_control=K-SELECT EXPERIMENTAL",
                                 "alg.vkb.wcet_basis EXPERIMENTAL", "alg.vkb.wcet_revisit_us EXPERIMENTAL",
                                 "alg.vkb.wcet_source EXPERIMENTAL", "variant ANALYTIC EXPERIMENTAL"});
}

TEST_CASE("ALG-VKB-v1 requires_may_change_of and init (CH09 9.1.3, 9.1.6)", "[vkb]") {
  CHECK(VkbPlugin::requires_may_change_of(*default_params("ALG-VKB-v1")) == 0);
  auto ks = default_params("ALG-VKB-v1");
  ks->set_string("snr_control", "K-SELECT");
  CHECK(VkbPlugin::requires_may_change_of(*ks) == static_cast<sim::plugin::MayChangeMask>(sim::plugin::MayChange::K));
  const auto p = make_vkb("COVARIANCE", [](Params& ps) {
    ps.set_string("snr_control", "K-SELECT");
    ps.set_int("wcet_revisit_us", 1234);
  });
  CHECK(p->meta().requires_may_change == static_cast<sim::plugin::MayChangeMask>(sim::plugin::MayChange::K));
  CHECK(p->meta().decision_kinds[0].wcet_us == 1234);
  CHECK(p->meta().variant == "COVARIANCE");
  CHECK(make_vkb("ANALYTIC", [](Params& ps) {
          ps.set_float("analytic.sigma_mps2", 10.0);
          ps.set_float("analytic.theta_s", 60.0);
        })->meta().variant == "ANALYTIC");
  CHECK(make_vkb("COVARIANCE")->meta().decision_kinds[0].wcet_us == 0);   // ZERO without the key (ADR-0031)
  // ANALYTIC without its declared constants, and an unknown variant, are refused in init. The host puts the policy ID
  // before the text of an exception, so the text does not repeat it.
  auto bare = default_params("ALG-VKB-v1");
  VkbPlugin q;
  FakeInit analytic("ANALYTIC");
  CHECK_THROWS_WITH(q.init(analytic, *bare), "ANALYTIC needs analytic.sigma_mps2 and analytic.theta_s");
  FakeInit other("STANDARD");
  CHECK_THROWS_WITH(q.init(other, *bare), "unknown variant STANDARD");
  bare->set_int("t_min_us", 200'000);
  bare->set_int("t_max_us", 199'999);
  FakeInit covariance("COVARIANCE");
  CHECK_THROWS_WITH(q.init(covariance, *bare), "t_min_us > t_max_us");
}

TEST_CASE("TV-ALG-009 VKB COVARIANCE integer root (EQ-09-045, EQ-09-046)", "[vkb][tv]") {
  SECTION("V0 = 0.3: crossing; the interval is the floor of the continuous root") {
    const auto p = make_vkb("COVARIANCE");
    FakeL1 ctx;
    tv009_context(ctx);
    const sim::TrackView v = make_view(1, kSq);
    p->on_look_complete(ctx, outcome(1, kSq, v), sim::plugin::JobView{});
    REQUIRE(ctx.requests.size() == 1);
    const sim::plugin::LookRequest& r = ctx.requests[0];
    CHECK(r.track == 1);
    CHECK(r.mode == sim::plugin::ReleaseMode::EXPLICIT);
    CHECK(r.release_us == kSq + 3'024'761);              // EQ-09-002: r = s_q + T_rev
    CHECK(r.deadline_us == kSq + 2 * 3'024'761);         // d = r + T_rev
    CHECK(r.k == 0);                                     // snr_control = OFF: k_decl (9.1.4)
    CHECK(r.latest_start_us == sim::plugin::kNoTime);
    CHECK(ctx.decisions == std::vector<sim::plugin::DecisionKindId>{0});
    CHECK(ctx.order == std::vector<std::string>{"decision", "request"});   // REVISIT reports, then the request
    // At most 24 predictions per look (2 ends + 22 bisection steps, 9.6).
    CHECK(ctx.pos_cov_times.size() <= 24);
    // zeta at T_rev and T_rev + 1 (the continuous root is 3 024 761.667 us).
    const auto zeta_at = [&](Time t_rev) {
      return VkbPlugin::zeta(ctx.radar_v, tv009_cov(static_cast<double>(kSq + t_rev - kTpost) / 1e6));
    };
    CHECK_THAT(zeta_at(3'024'761), WithinAbs(0.299999926, 5e-10));
    CHECK_THAT(zeta_at(3'024'762), WithinAbs(0.300000037, 5e-10));
    CHECK_THAT(0.5 * ctx.radar_v.beamwidth_rad(0, false, 0.0), WithinAbs(0.019198622, 5e-10));   // B of the TV
  }
  SECTION("V0 = 0.01: already violated at T_rev,min") {
    const auto p = make_vkb("COVARIANCE", [](Params& ps) { ps.set_float("v0", 0.01); });
    FakeL1 ctx;
    tv009_context(ctx);
    const VkbPlugin::Revisit rv = p->revisit(ctx, make_view(1, kSq), kSq);
    CHECK(rv.t_rev_us == 100'000);
    CHECK_FALSE(rv.upper_clamp);
    p->on_look_complete(ctx, outcome(1, kSq, make_view(1, kSq)), sim::plugin::JobView{});
    REQUIRE(ctx.requests.size() == 1);
    CHECK(ctx.requests[0].release_us == kSq + 100'000);
  }
  SECTION("V0 = 5: no crossing, T_rev,max") {
    // Set directly above the allowed range (0, 2]. The plug-in records no W-NUMBOUND.
    const auto p = make_vkb("COVARIANCE", [](Params& ps) { ps.set_float("v0", 5.0); });
    FakeL1 ctx;
    tv009_context(ctx);
    const VkbPlugin::Revisit rv = p->revisit(ctx, make_view(1, kSq), kSq);
    CHECK(rv.t_rev_us == 4'000'000);
    CHECK(rv.upper_clamp);
    CHECK(ctx.pos_cov_times.size() == 2);   // g(T_min), g(T_max): one int_bisect call evaluates each end once
  }
}

TEST_CASE("ALG-VKB-v1 COVARIANCE reads the beamwidth at the predicted broadside angles", "[vkb]") {
  // EQ-09-045: D = diag(1 / B^B(b), 1 / B^E(e - e_b)); angles beyond 60 deg are read at 60 deg (ADR-0098).
  FakeRadar radar;
  radar.tilt_rad = 0.25;
  std::vector<std::pair<int, double>> asked;
  radar.bw = [&](int axis, bool, double x) {
    asked.emplace_back(axis, x);
    return axis == 0 ? 0.04 : 0.02;   // one-way widths: B^B = 0.02, B^E = 0.01
  };
  const double z = VkbPlugin::zeta(radar, pos_cov_be(4.0e-6, 1.0e-6, 0.0, 0.3, 1.5));
  REQUIRE(asked.size() == 2);
  CHECK(asked[0] == std::pair<int, double>{0, 0.3});
  CHECK(asked[1].first == 1);
  CHECK_THAT(asked[1].second, WithinAbs(sim::geo::deg_to_rad(60.0), 1e-15));   // 1.5 - 0.25 > 60 deg: clipped
  // D S D = diag(4e-6 / 4e-4, 1e-6 / 1e-4) = diag(0.01, 0.01): zeta = 0.1.
  CHECK_THAT(z, WithinRel(0.1, 1e-14));
  // A point whose prediction status is not OK counts as a violation (9.6.2): T_rev,min.
  const auto p = make_vkb("COVARIANCE");
  FakeL1 ctx;
  CHECK(p->revisit(ctx, make_view(1, kSq), kSq).t_rev_us == 100'000);
}

TEST_CASE("TV-ALG-008 VKB ANALYTIC interval (EQ-09-047, EQ-09-048)", "[vkb][tv]") {
  struct Row {
    double sn0, v0, snrt, sigma, u, t_a;
    Time t_rev;
  };
  const Row rows[] = {
      {40, 0.1, 50.502868, 2.455949012e-3, 0.710654, 0.935912, 935'912},
      {40, 0.3, 43.655022, 2.641558688e-3, 1.982158, 4.773962, 4'000'000},
      {60, 0.3, 60.604174, 2.241950910e-3, 2.335460, 5.271254, 4'000'000},
      {30, 0.3, 35.180445, 2.942569312e-3, 1.779393, 4.415190, 4'000'000},
  };
  const double b = sim::geo::deg_to_rad(1.0);
  for (const Row& row : rows) {
    INFO("SN0 = " << row.sn0 << ", V0 = " << row.v0);
    const VkbPlugin::Analytic a = VkbPlugin::analytic(60000.0, 10.0, 60.0, b, row.sn0, 1e-5, row.v0);
    // The printed values have 6 to 10 significant digits; rel 1e-9 holds for the 10-digit sigma column.
    CHECK_THAT(a.sigma_rad, WithinRel(row.sigma, 1e-9));
    CHECK_THAT(a.snrt, WithinAbs(row.snrt, 5e-7));
    CHECK_THAT(a.u, WithinAbs(row.u, 5e-7));
    CHECK_THAT(a.t_a_s, WithinAbs(row.t_a, 5e-7));
    // Through the hook: SN_0 from the planned k_decl-dwell SNR at s_ref, B from the broadside one-way beamwidth.
    const auto p = make_vkb("ANALYTIC", [&](Params& ps) {
      ps.set_float("v0", row.v0);
      ps.set_float("analytic.sigma_mps2", 10.0);
      ps.set_float("analytic.theta_s", 60.0);
    });
    FakeL1 ctx;
    ctx.radar_v.pfa_v = 1e-5;
    ctx.radar_v.bw = [](int, bool, double) { return sim::geo::deg_to_rad(2.0); };
    const double sn0_db = 10.0 * std::log10(row.sn0);
    ctx.snr = [&](TrackId, std::int8_t, std::int8_t, Time) {
      return sim::SnrPlan{sim::PlanStatus::OK, sn0_db - 3.0, sn0_db};
    };
    const sim::TrackView v = make_view(7, 5'000'000, 60000.0, 2);
    ctx.t_now = 5'002'000;
    p->on_track_confirmed(ctx, v);   // EQ-09-001: s_ref = t_last_look_us
    REQUIRE(ctx.requests.size() == 1);
    CHECK(ctx.requests[0].release_us == 5'000'000 + row.t_rev);
    CHECK(ctx.requests[0].deadline_us == 5'000'000 + 2 * row.t_rev);
    REQUIRE(ctx.snr_calls.size() == 1);
    CHECK(ctx.snr_calls[0] == std::pair<std::int8_t, Time>{2, 5'000'000});   // (k_decl, s_ref)
  }
  SECTION("NO_ESTIMATE: alg.vkb.sn0_db is SN_0 (PRM-920)") {
    const auto p = make_vkb("ANALYTIC", [](Params& ps) {
      ps.set_float("v0", 0.1);
      ps.set_float("sn0_db", 10.0 * std::log10(40.0));
      ps.set_float("analytic.sigma_mps2", 10.0);
      ps.set_float("analytic.theta_s", 60.0);
    });
    FakeL1 ctx;
    ctx.radar_v.pfa_v = 1e-5;
    ctx.radar_v.bw = [](int, bool, double) { return sim::geo::deg_to_rad(2.0); };
    p->on_track_confirmed(ctx, make_view(7, 5'000'000));
    REQUIRE(ctx.requests.size() == 1);
    CHECK(ctx.requests[0].release_us == 5'000'000 + 935'912);
  }
  SECTION("a range that is not positive, and an interval that is not a number, stop the policy") {
    const auto p = make_vkb("ANALYTIC", [](Params& ps) {
      ps.set_float("analytic.sigma_mps2", 10.0);
      ps.set_float("analytic.theta_s", 60.0);
    });
    FakeL1 ctx;
    ctx.radar_v.bw = [](int, bool, double) { return sim::geo::deg_to_rad(2.0); };
    CHECK_THROWS_WITH(p->on_track_confirmed(ctx, make_view(7, 5'000'000, 0.0, 2)),
                      "ANALYTIC needs a positive range estimate");
    // 4000 dB is an infinite SN_0. The angle error is then 0 and T_A the product of 0 and infinity.
    ctx.snr = [](TrackId, std::int8_t, std::int8_t, Time) {
      return sim::SnrPlan{sim::PlanStatus::OK, 4000.0, 4000.0};
    };
    CHECK_THROWS_WITH(p->on_track_confirmed(ctx, make_view(7, 5'000'000, 60000.0, 2)),
                      "ANALYTIC interval is not a number");
    CHECK(ctx.requests.empty());
  }
}

TEST_CASE("TV-ALG-018 VKB K-SELECT (EQ-09-049)", "[vkb][tv]") {
  struct Case {
    std::optional<double> snr1_db;   // nothing: NO_ESTIMATE
    std::int8_t k_star;
    std::int8_t k_request;           // 0 when k* = k_decl = 2
  };
  const Case cases[] = {{19.0, 1, 1}, {15.5, 2, 0}, {13.5, 3, 3}, {12.5, 4, 4}, {11.0, 5, 5}, {std::nullopt, 2, 0}};
  for (const Case& c : cases) {
    INFO("SNR_1 = " << (c.snr1_db ? std::to_string(*c.snr1_db) : std::string("NO_ESTIMATE")));
    if (c.snr1_db) CHECK(VkbPlugin::k_select(*c.snr1_db, 18.0, 5) == c.k_star);
    const auto p = make_vkb("COVARIANCE", [](Params& ps) { ps.set_string("snr_control", "K-SELECT"); });
    FakeL1 ctx;
    tv009_context(ctx);
    if (c.snr1_db) {
      const double s1 = *c.snr1_db;
      ctx.snr = [s1](TrackId, std::int8_t, std::int8_t k, Time) {
        return sim::SnrPlan{sim::PlanStatus::OK, s1, s1 + 10.0 * std::log10(static_cast<double>(k))};
      };
    }
    const sim::TrackView v = make_view(1, kSq, 60000.0, 2);
    CHECK(p->revisit(ctx, v, kSq).k == c.k_star);
    p->on_look_complete(ctx, outcome(1, kSq, v), sim::plugin::JobView{});
    REQUIRE(ctx.requests.size() == 1);
    CHECK(ctx.requests[0].k == c.k_request);
    CHECK(ctx.requests[0].release_us == kSq + 3'024'761);   // K-SELECT is chosen after T_rev (9.6.3)
    // SNR_1 is read for one dwell at the next release s_ref + T_rev (ADR-0098).
    REQUIRE_FALSE(ctx.snr_calls.empty());
    CHECK(ctx.snr_calls.back() == std::pair<std::int8_t, Time>{1, kSq + 3'024'761});
  }
}

TEST_CASE("ALG-VKB-v1 request rules (EQ-09-001, 9.6.5)", "[vkb]") {
  const auto p = make_vkb("COVARIANCE");
  FakeL1 ctx;
  tv009_context(ctx);
  SECTION("confirmation: s_ref = t_last_look_us") {
    p->on_track_confirmed(ctx, make_view(3, kSq));
    REQUIRE(ctx.requests.size() == 1);
    CHECK(ctx.requests[0].track == 3);
    CHECK(ctx.requests[0].release_us == kSq + 3'024'761);
    CHECK(ctx.pos_cov_times.front() == kSq + 100'000);   // g(T_rev,min) is predicted at s_ref + T_rev,min
  }
  SECTION("a deleted track gets no request") {
    sim::LookOutcome o = outcome(1, kSq, make_view(1, kSq));
    o.deleted = true;
    o.delete_reason = sim::EndReason::NO_UPDATE;
    p->on_look_complete(ctx, o, sim::plugin::JobView{});
    CHECK(ctx.requests.empty());
    CHECK(ctx.decisions.empty());
  }
}
