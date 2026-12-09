// SPDX-License-Identifier: MIT
// CH08 8.16.2 vectors of the job rules: TV-RRM-001 (clamp), TV-RRM-007 (relook), TV-RRM-010 (submit_plan check),
// TV-RRM-011 (pointing), TV-RRM-012 (utilisation, EQ-08-021), TV-RRM-019 (a)(b)(c) (execution time, dwell times,
// waveform), plus the EQ-08-028 thresholds against the CH06 table (REQ-RRM-029) and the 8.16.3 rules of check_config.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "control/rrm/accounting.hpp"
#include "control/rrm/plan.hpp"
#include "control/rrm/pointing.hpp"
#include "control/rrm/relook.hpp"
#include "control/rrm/release_rule.hpp"
#include "control/rrm/threshold.hpp"
#include "core/errors.hpp"
#include "harness.hpp"

using namespace rrmtest;
using sim::control::rrm::JobRecord;
using sim::control::rrm::kNoTime;

namespace {
double deg(double d) { return sim::geo::deg_to_rad(d); }
}  // namespace

TEST_CASE("TV-RRM-001 minimum revisit clamp (EQ-08-002)", "[rrm][tv]") {
  struct Row { std::optional<Time> s_prev; Time t_req, r_req, d, r, release_event; bool clamp; };
  const std::vector<Row> rows = {
      {1000000, 1001000, 1050000, 1300000, 1100000, 1100000, true},
      {1000000, 1001000, 900000, 1200000, 1100000, 1100000, true},
      {1000000, 1001000, 1150000, 1400000, 1150000, 1150000, false},
      {1000000, 1001000, 1100000, 1100000, 1100000, 1100000, false},   // r = d allowed
      {std::nullopt, 0, 0, 250000, 0, 0, false},
  };
  for (const Row& w : rows) {
    // EQ-08-002 itself
    CHECK(rrm::clamp_release(w.r_req, w.s_prev, 100000, w.t_req) == w.r);
    // through Algorithm 8.1: an EXPLICIT request of the harness L1 at the request time
    RunSpec s = default_spec(2000000);
    s.tracks = {{.id = 1, .t_conf = w.t_req, .s_prev = w.s_prev}};
    const Time r_req = w.r_req, d = w.d;
    s.script.l1_confirmed = [r_req, d](pl::L1Context& ctx, const sim::TrackView& v) {
      pl::LookRequest q;
      q.track = v.id;
      q.mode = pl::ReleaseMode::EXPLICIT;
      q.release_us = r_req;
      q.deadline_us = d;
      REQUIRE(ctx.request_look(q).status == pl::ApiStatus::OK);
    };
    s.script.l1_complete = [](pl::L1Context&, const sim::LookOutcome&, const pl::JobView&) {};
    Harness h(s);
    h.run();
    const JobRecord& j = h.job(1);
    CHECK(j.release_req_us == w.r_req);
    CHECK(j.release_us == w.r);
    CHECK(j.clamped == w.clamp);
    CHECK(h.count("CLAMP_MIN_REVISIT") == (w.clamp ? 1u : 0u));
    const auto rel = h.rows("JOB_RELEASE");
    REQUIRE(rel.size() == 1);
    CHECK(rel[0].t == w.release_event);
  }
}

TEST_CASE("TV-RRM-007 relook after a miss (EQ-08-029)", "[rrm][tv][TST-RRM-017]") {
  struct Row { rrm::RelookVariant v; int i; bool pending; Time r, d; rrm::RelookAction act; Time r_out, d_out; };
  using A = rrm::RelookAction;
  using V = rrm::RelookVariant;
  const std::vector<Row> rows = {
      {V::FAST, 1, true, 2250000, 2500000, A::ADVANCE, 2100000, 2350000},
      {V::FAST, 3, false, 0, 0, A::CREATE, 2100000, 2200000},
      {V::NOMINAL, 1, true, 2250000, 2500000, A::NONE, kNoTime, kNoTime},
  };
  for (const Row& w : rows) {
    JobRecord j;
    j.release_req_us = j.release_us = w.r;
    j.deadline_us = w.d;
    const rrm::RelookDecision d = rrm::relook_decide(w.v, w.i, 2000000, w.pending ? &j : nullptr, 100000, 2001000);
    CHECK(d.action == w.act);
    CHECK(d.release_us == w.r_out);
    CHECK(d.deadline_us == w.d_out);
  }
  // The four job fields through the resource manager (TV-RRM-029 (a) runs the same advance inside a hook): r_req and
  // r both t_rl, clamped false, so the EQ-08-039 share stays 1000 / 250 000 (first row with k = 1).
  RunSpec s = default_spec(3000000);
  s.rrm.relook = rrm::RelookVariant::FAST;
  s.tracks = {{.id = 1, .t_conf = 1999000, .period_us = 250000, .s_prev = 1899000}};
  s.miss_jobs = {1};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {   // look at 2 000 000
    pl::LookRequest q{.track = v.id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = 2000000, .deadline_us = 2100000};
    REQUIRE(ctx.request_look(q).status == pl::ApiStatus::OK);
  };
  s.script.l1_complete = [](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    if (o.job_id != 1) return;
    pl::LookRequest q{.track = o.track_id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = 2250000,
                      .deadline_us = 2500000};
    REQUIRE(ctx.request_look(q).status == pl::ApiStatus::OK);
    CHECK(ctx.timeline().nominal_utilization() == Catch::Approx(1000.0 / 250000.0).epsilon(1e-15));
  };
  Harness h(s);
  h.run();
  const JobRecord& j2 = h.job(2);
  CHECK(j2.release_req_us == 2100000);
  CHECK(j2.release_us == 2100000);
  CHECK(j2.deadline_us == 2350000);
  CHECK_FALSE(j2.clamped);
  CHECK(j2.start_us == 2100000);
  CHECK(sim::control::rrm::utilization_share(j2.exec_us, j2.deadline_us, j2.release_req_us) ==
        Catch::Approx(0.004).epsilon(1e-15));
  CHECK(h.count("RELOOK_ADVANCE") == 1);
  CHECK(h.count("CLAMP_MIN_REVISIT") == 0);
}

TEST_CASE("TV-RRM-010 submit_plan check (EQ-08-007)", "[rrm][tv]") {
  // now 1 000 000, beam busy to 1 002 000, block [1 050 000, 1 060 000); s_prev track 1 = 900 000, track 2 = 950 000.
  struct J { JobId id; TrackId track; int k; Time r; Time x = kNoTime; };
  auto facts = [](const J& j) {
    rrm::PlanJobFacts f;
    f.unstarted = true;
    f.release_us = j.r;
    f.expiry_us = j.x;
    f.exec_us = 1000 * j.k;
    if (j.track == 1) f.s_prev = 900000;
    if (j.track == 2) f.s_prev = 950000;
    return std::optional<rrm::PlanJobFacts>(f);
  };
  const std::optional<rrm::PlanBlocks> blocks = rrm::PlanBlocks{1050000, 10000, 100000000};
  struct Case { std::vector<std::pair<J, Time>> entries; bool ok; JobId job; const char* cond; };
  const J j11{11, 1, 1, 1000000}, j12_2{12, 2, 2, 1050000}, j12_5{12, 2, 5, 1050000}, j13{13, 3, 1, 1000000};
  const J j15{15, 3, 1, 1200000}, j16{16, 6, 1, 1000000, 1100000};
  const std::vector<Case> cases = {
      {{{j11, 1060000}, {j12_2, 1090000}}, true, 0, ""},
      {{{j11, 1001000}}, false, 11, "P1"},
      {{{j11, 1048000}}, true, 0, ""},
      {{{j11, 1049500}}, false, 11, "P5"},
      {{{j11, 1060000}, {j12_5, 1061500}, {j13, 1061000}}, false, 12, "P6"},
      {{{j15, 1100000}}, false, 15, "P2"},
      {{{j16, 1100000}}, false, 16, "P3"},
      {{{j11, 1060000}, {j11, 1150000}}, false, 11, "P0"},
      {{{j11, 1999500}}, true, 0, ""},   // T_end is not read (P4 removed)
  };
  for (const Case& c : cases) {
    std::vector<pl::PlanEntry> e;
    std::vector<std::optional<rrm::PlanJobFacts>> f;
    for (const auto& [j, s] : c.entries) {
      e.push_back({j.id, s});
      f.push_back(facts(j));
    }
    const rrm::PlanVerdict v = rrm::check_plan(e, f, 1000000, 1002000, blocks, 100000);
    CHECK(v.ok == c.ok);
    if (!c.ok) {
      CHECK(v.failed_job == c.job);
      CHECK(v.condition == c.cond);
    }
  }
}

TEST_CASE("TV-RRM-011 field-of-view clamp and near-site pointing (EQ-08-011, 8.3a.1)", "[rrm][tv][TST-RRM-007]") {
  const sim::geo::GeoConfig geo = test_geo();
  struct Row { double b, e, bc, ec; bool clamped; };
  const std::vector<Row> rows = {{10, 20, 10, 20, false}, {65, 20, 60, 20, true}, {-70, 80, -60, 75, true},
                                 {30, -50, 30, -45, true}, {0, 75, 0, 75, false}};
  for (const Row& w : rows) {
    const rrm::FovClamp c = rrm::fov_clamp(geo, deg(w.b), deg(w.e));
    CHECK(std::fabs(c.b_rad - deg(w.bc)) <= 1e-12);
    CHECK(std::fabs(c.e_rad - deg(w.ec)) <= 1e-12);
    CHECK(c.clamped == w.clamped);   // W-POINTFOV only for the clamped rows
  }
  const sim::Vec<6> near{{0.3, 0.4, 0.0, 0.0, 0.0, 0.0}};   // r = 0.5 m < r_min
  const rrm::PointingResult p = rrm::point_at(geo, near);
  CHECK(p.near_site);                                        // W-POINTRMIN, no W-POINTFOV
  CHECK_FALSE(p.clamped);
  CHECK(p.aim.b_hat_rad == 0.0);
  CHECK(std::fabs(p.aim.e_hat_rad - deg(15.0)) <= 1e-12);
  CHECK(p.aim.r_hat_m == 1.0);
  CHECK(p.aim.rdot_hat_mps == 0.0);
  // The record path: a look of a track predicted at the site still runs and records W-POINTRMIN.
  RunSpec s = default_spec(300000);
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000, .range_m = 0.5}};
  Harness h(s);
  h.run();
  CHECK(h.count("W-POINTRMIN") == 2);   // looks at 0 and 250 000
  CHECK(h.count("W-POINTFOV") == 0);
  CHECK(h.count("LOOK_START") == 2);
}

TEST_CASE("TV-RRM-012 nominal utilisation and the NP-EDF sufficient condition (EQ-08-021, EQ-08-039)", "[rrm][tv]") {
  using T = rrm::TaskCT;
  auto many = [](std::vector<T>& v, int n, Time c, Time t) {
    for (int i = 0; i < n; ++i) v.push_back({c, t});
  };
  std::vector<T> a, b, d, e;
  many(a, 50, 1000, 1000000);
  many(a, 10, 1000, 250000);
  many(b, 60, 1000, 500000);
  many(d, 100, 2000, 500000);
  many(d, 100, 1000, 1000000);   // search: 100 cell tasks (C_s, T_f)
  many(e, 190, 5000, 1000000);
  many(e, 10, 5000, 250000);
  CHECK(rrm::edf_sufficient_lhs(a) == Catch::Approx(0.094).epsilon(1e-12));
  CHECK(rrm::edf_sufficient_lhs(b) == Catch::Approx(0.122).epsilon(1e-12));
  CHECK(rrm::edf_sufficient_lhs(d) == Catch::Approx(0.504).epsilon(1e-12));
  CHECK(rrm::edf_sufficient_lhs(e) == Catch::Approx(1.170).epsilon(1e-12));
  // U_nom of the first set through the host (EQ-08-039): 50 tracks k = 1, T = 1 s and 10 tracks T = 0.25 s.
  RunSpec s = default_spec(400000);
  for (TrackId i = 1; i <= 60; ++i) s.tracks.push_back({.id = i, .t_conf = 0, .period_us = i <= 50 ? 1000000 : 250000});
  double u = -1.0;
  s.script.l1_timer = [&u](pl::L1Context& ctx, std::uint64_t) { u = ctx.timeline().nominal_utilization(); };
  s.script.l1_init = [](pl::InitContext& ctx) { REQUIRE(ctx.set_timer(pl::Layer::L1, 300000, 0) == pl::ApiStatus::OK); };
  Harness h(s);
  h.run();
  CHECK(u == Catch::Approx(0.09).epsilon(1e-12));
}

TEST_CASE("TV-RRM-019 execution time, dwell times and the single waveform", "[rrm][tv]") {
  // (a) EQ-08-001, k = 1 .. 5; the largest value 15 000 us is shorter than T_min
  for (Time tsw : {0, 500, 10000})
    for (int k = 1; k <= 5; ++k) CHECK(rrm::exec_time(k, 1000, tsw) == k * 1000 + tsw);
  CHECK(rrm::exec_time(5, 1000, 10000) == 15000);
  // (b) dwell starts t_s + i t_d and the look end for s_J = 1 234 000 (the NCI time tag is the sensor's, CH06)
  struct Row { int k; Time tsw; };
  for (const Row& w : {Row{1, 0}, Row{3, 500}, Row{5, 0}}) {
    RunSpec s = default_spec(2000000);
    s.rrm.beam_switch_us = w.tsw;
    s.tracks = {{.id = 1, .t_conf = 1234000, .period_us = 1000000, .k = w.k}};
    Harness h(s);
    h.run();
    REQUIRE(h.dwells.size() == static_cast<std::size_t>(w.k));
    for (int i = 0; i < w.k; ++i) {
      CHECK(h.dwells[static_cast<std::size_t>(i)].key.start_us == 1234000 + w.tsw + i * 1000);
      CHECK(h.dwells[static_cast<std::size_t>(i)].key.idx == i);
      CHECK(h.dwells[static_cast<std::size_t>(i)].look_start_us == 1234000 + w.tsw);
      CHECK(h.dwells[static_cast<std::size_t>(i)].waveform == 8);   // (c) DwellCommand.waveform
    }
    CHECK(h.job(1).end_us == 1234000 + w.k * 1000 + w.tsw);
    CHECK(h.job(1).waveform == 8);                                 // (c) JobView.waveform
    CHECK(h.host().radar().waveform_id() == 8);                    // (c) RadarView::waveform_id()
    CHECK(h.job(1).exec_us == w.k * 1000 + w.tsw);
  }
}

TEST_CASE("EQ-08-028 thresholds at full precision (REQ-RRM-029, CH03 TV-EXE-008)", "[rrm]") {
  // eta_k of NCI: the full-precision values of CH03 TV-EXE-008 for k = 1 .. 5, compared at the REQ-RRM-029 tolerance
  // (relative 1e-12).
  const double pfa[] = {1e-4, 1e-5, 1e-6, 1e-8, 1e-12};
  const double tab[5][5] = {
      {9.210340371976182, 11.756371222495419, 13.928170618006957, 15.913814000631158, 17.782006970976052},
      {11.512925464970229, 14.236627712003017, 16.5535284084145, 18.665796822211107, 20.64807898438011},
      {13.815510557964274, 16.68842079085992, 19.129168188604844, 21.350456963272137, 23.431523423392193},
      {18.420680743952367, 21.53578524506429, 24.181313767666378, 26.584739102269623, 28.831980813099847},
      {27.631021115928547, 31.09987319576915, 34.05237419007569, 36.73300953308175, 39.235823281419236}};
  for (int p = 0; p < 5; ++p) {
    INFO("Pfa " << pfa[p]);
    const rrm::ThresholdTable nci(pfa[p], sim::LookCombine::NCI, 5);
    const rrm::ThresholdTable bor(pfa[p], sim::LookCombine::BLAIR_OR, 5);
    for (int k = 1; k <= 5; ++k) {
      INFO("k " << k);
      const double want = tab[p][k - 1];
      CHECK(std::fabs(nci.threshold(pl::JobKind::TRACK, k) - want) <= 1e-12 * want);
      CHECK(bor.threshold(pl::JobKind::TRACK, k) == -std::log(pfa[p]));   // BLAIR-OR: eta = -ln Pfa for every k
      CHECK(bor.track_threshold(k) == bor.threshold(pl::JobKind::TRACK, k));
      CHECK(bor.track_pfa(k) == pfa[p]);                                   // every dwell decision against Pfa
      CHECK(nci.track_pfa(k) == pfa[p]);
    }
    // A search look makes no dwell command and has no threshold (8.10).
    CHECK_THROWS_AS(nci.threshold(pl::JobKind::SEARCH, 1), sim::core::RunAbort);
    CHECK(std::isnan(nci.track_threshold(6)));   // k_max = 5
    CHECK(std::isnan(nci.track_pfa(6)));
  }
  CHECK_THROWS_AS(rrm::ThresholdTable(1e-6, sim::LookCombine::NCI, 6), sim::core::RunAbort);   // k_max outside [1, 5]
}

TEST_CASE("8.16.3 configuration rules of this unit (REQ-RRM-037 part)", "[rrm]") {
  RunSpec s = default_spec(1000000);
  CHECK_FALSE(rrm::check_config(s.rrm).has_value());
  rrm::RrmConfig c = s.rrm;
  c.timeline = rrm::TimelineVariant::PLANNED;   // kept with PLANNED (not offered in this version, 8.16.3)
  c.decision_overhead = rrm::DecisionOverheadVariant::HOLD_DECLARED;
  CHECK(rrm::check_config(c).has_value());
  c = s.rrm;
  c.max_dwells_per_look = 6;   // radar.max_dwells_per_look in [1, 5] (CH06 MDL-RAD-DWELL-v1)
  CHECK(rrm::check_config(c).has_value());
  c.max_dwells_per_look = 0;
  CHECK(rrm::check_config(c).has_value());
  c = s.rrm;
  c.search.variant = rrm::SearchVariant::RESERVED;
  c.search.block_us = 1500;
  c.search.block_period_us = 10000;
  CHECK(rrm::check_config(c).has_value());   // B_s not a multiple of t_d
  c.search.block_us = 10000;
  CHECK(rrm::check_config(c).has_value());   // B_s >= P_s
  c = s.rrm;
  c.search.variant = rrm::SearchVariant::SCHEDULED;
  c.search.frame_us = 1000000;
  c.search.dwells_per_frame = 3;
  CHECK(rrm::check_config(c).has_value());   // T_f / n_s not an integer
  c.search.dwells_per_frame = 1000;
  CHECK(rrm::check_config(c).has_value());   // T_s = C_s
  c.search.dwells_per_frame = 4;
  CHECK_FALSE(rrm::check_config(c).has_value());
}
