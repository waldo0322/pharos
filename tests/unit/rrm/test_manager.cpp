// SPDX-License-Identifier: MIT
// Further cases of the resource manager: the PLANNED plan replacement, record times of the pointing warnings, host
// jobs (REQ-RRM-031), the end of the run, pointing variants and the field-of-view cut through the run path
// (TV-RRM-011), PLANNED unfix and the gap rule, frame hooks and search cells, job changes before the start, error paths
// and read services, and IResourceManager::started_look() after every dispatch() result. Reference values are derived
// from CH08.
#include <catch2/catch_test_macros.hpp>

#include <xmmintrin.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/geo.hpp>
#include <pharos/rng.hpp>

#include "control/rrm/accounting.hpp"
#include "control/rrm/pointing.hpp"
#include "core/errors.hpp"
#include "core/records/record_writer.hpp"
#include "harness.hpp"

using namespace rrmtest;
using sim::EndReason;
using sim::control::rrm::JobRecord;
using sim::control::rrm::kNoTime;
using JS = sim::plugin::JobState;
using AS = sim::plugin::ApiStatus;

namespace {

pl::LookRequest explicit_req(TrackId id, Time r, Time d, std::int8_t k = 0, Time latest = kNoTime) {
  return pl::LookRequest{.track = id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = r, .deadline_us = d, .k = k,
                         .latest_start_us = latest};
}

constexpr pl::MayChangeMask mask(std::initializer_list<pl::MayChange> items) {
  pl::MayChangeMask m = 0;
  for (pl::MayChange i : items) m |= static_cast<pl::MayChangeMask>(i);
  return m;
}

const auto kNoComplete = [](pl::L1Context&, const sim::LookOutcome&, const pl::JobView&) {};

Time occ_sum(const pl::OccupancyUs& o) {
  return o.track_us + o.init_us + o.confirm_us + o.search_us + o.sw_us + o.stop_decision_us + o.reserved_us +
         o.idle_us;   // EQ-08-038
}

const JobRecord* first_of_kind(const Harness& h, pl::JobKind kind) {
  for (JobId id = 1; id <= h.rrm().jobs().size(); ++id)
    if (h.job(id).kind == kind) return &h.job(id);
  return nullptr;
}

// The prediction of the harness stub at time t (same expression as Harness::predict_state).
sim::Vec<6> stub_prediction(const RunSpec& s, const TrackSpec& t, Time at) {
  const double e = t.elev_rad ? *t.elev_rad : s.rrm.geo.site.tilt_rad;
  const sim::Vec<3> p0 = sim::geo::rbe_to_enu(s.rrm.geo.site, sim::geo::Rbe{t.range_m, t.bearing_rad, e});
  const double dt = sim::to_seconds(at);
  sim::Vec<6> x{};
  for (int i = 0; i < 3; ++i) {
    x.v[i] = p0.v[i] + t.vel.v[i] * dt;
    x.v[i + 3] = t.vel.v[i];
  }
  return x;
}

struct Expected { double r, b, e, rdot; };
Expected aim_of(const RunSpec& s, const sim::Vec<6>& x) {
  const sim::Vec<3> p{{x.v[0], x.v[1], x.v[2]}};
  const sim::Vec<3> v{{x.v[3], x.v[4], x.v[5]}};
  const sim::geo::Rbe rbe = sim::geo::enu_to_rbe(s.rrm.geo.site, p);
  return {rbe.range_m, rbe.b_rad, rbe.e_rad, sim::geo::range_rate(p, v)};
}

}  // namespace

// ---------------------------------------------------------------------------------- plan replacement

TEST_CASE("PLANNED: a new plan may move a job to the start another job had in the earlier plan", "[rrm]") {
  for (const bool reversed : {false, true}) {
    INFO("second plan listed in reverse: " << reversed);
    RunSpec s = default_spec(1000000);
    s.rrm.timeline = rrm::TimelineVariant::PLANNED;
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
    s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 0}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 0, 500000)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    s.script.l2_select = [](pl::L2SelectContext&, std::span<const pl::JobView>, Time) -> std::optional<JobId> {
      return std::nullopt;
    };
    s.script.l2_init = [](pl::InitContext& ctx) { REQUIRE(ctx.set_timer(pl::Layer::L2, 5000, 0) == AS::OK); };
    std::vector<AS> res;
    bool first = true;
    s.script.l2_idle = [&res, &first](pl::L2Context& ctx, Time) {
      if (!first) return;
      first = false;
      const pl::PlanEntry plan[2] = {{1, 10000}, {2, 20000}};
      res.push_back(ctx.submit_plan(plan));
    };
    s.script.l2_timer = [&res, reversed](pl::L2Context& ctx, std::uint64_t) {
      const pl::PlanEntry a{1, 20000}, b{2, 30000};
      const pl::PlanEntry plan[2] = {reversed ? b : a, reversed ? a : b};
      res.push_back(ctx.submit_plan(plan));
    };
    Harness h(s);
    h.run();
    CHECK(res == std::vector<AS>{AS::OK, AS::OK});
    CHECK(h.job(1).fixed_start_us == 20000);
    CHECK(h.job(1).start_us == 20000);
    CHECK(h.job(2).fixed_start_us == 30000);
    CHECK(h.job(2).start_us == 30000);
    CHECK(h.job(1).state == JS::DONE);
    CHECK(h.job(2).state == JS::DONE);
    CHECK(h.count("JOB_UNSERVED") == 0);
  }
}

// ---------------------------------------------------------------------------------- warning times

TEST_CASE("W-POINTRMIN carries the processing time; t_p is its field (CH03 3.2.1, CH08 8.3a.1)", "[rrm]") {
  SECTION("LOOK-START with t_sw = 500") {
    RunSpec s = default_spec(300000);
    s.rrm.beam_switch_us = 500;
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000, .range_m = 0.5}};
    Harness h(s);
    h.run();
    const auto w = h.rows("W-POINTRMIN");
    REQUIRE(w.size() == 2);
    CHECK((w[0].t == 0 && w[0].i1 == 500));
    CHECK((w[1].t == 250000 && w[1].i1 == 250500));
    CHECK(w[0].tag == "MDL-RRM-POINTING-v1");
    for (std::size_t i = 1; i < h.trace.size(); ++i) CHECK(h.trace[i].t >= h.trace[i - 1].t);   // time order
  }
  SECTION("REQUEST-TIME: one warning at the request") {
    RunSpec s = default_spec(400000);
    s.rrm.pointing = rrm::PointingVariant::REQUEST_TIME;
    s.tracks = {{.id = 1, .t_conf = 1000, .range_m = 0.5}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 200000, 300000)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    Harness h(s);
    h.run();
    const auto w = h.rows("W-POINTRMIN");
    REQUIRE(w.size() == 1);
    CHECK((w[0].t == 1000 && w[0].i1 == 200000));
    REQUIRE(h.dwells.size() == 1);
    CHECK(h.dwells[0].r_hat_m == 1.0);
    CHECK(h.job(1).start_us == 200000);
  }
}

// ----------------------------------------------------------------------------------------- host jobs

TEST_CASE("host jobs: release, deadline and dwell count of INIT / CONFIRM jobs (REQ-RRM-031, EQ-08-030)",
          "[rrm][TST-RRM-018]") {
  SECTION("first host look at TRACK_INIT, the next one T_min after its start") {
    RunSpec s = default_spec(1500000);
    s.rrm.init_dwells = 2;
    s.rrm.acq_deadline_us = 200000;
    s.tracks = {{.id = 1, .t_conf = 1000000, .init_track = true, .host_looks = 2}};
    Harness h(s);
    h.run();
    const JobRecord* init = first_of_kind(h, pl::JobKind::INIT);
    REQUIRE(init != nullptr);
    CHECK(init->release_req_us == 1000000);
    CHECK(init->release_us == 1000000);
    CHECK(init->deadline_us == 1200000);
    CHECK(init->k == 2);
    CHECK(init->exec_us == 2000);
    CHECK(init->start_us == 1000000);
    const JobRecord* conf = first_of_kind(h, pl::JobKind::CONFIRM);
    REQUIRE(conf != nullptr);
    CHECK(conf->release_req_us == 1100000);
    CHECK(conf->release_us == 1100000);
    CHECK(conf->deadline_us == 1300000);
    CHECK_FALSE(conf->clamped);
    CHECK(h.count("CLAMP_MIN_REVISIT") == 0);
  }
  SECTION("the INIT look starts late behind a k = 5 look") {
    RunSpec s = default_spec(1500000);
    s.rrm.init_dwells = 2;
    s.rrm.acq_deadline_us = 200000;
    s.tracks = {{.id = 2, .t_conf = 997000, .period_us = 1000000, .k = 5},
                {.id = 1, .t_conf = 1000000, .init_track = true, .host_looks = 2}};
    Harness h(s);
    h.run();
    const JobRecord* init = first_of_kind(h, pl::JobKind::INIT);
    REQUIRE(init != nullptr);
    CHECK(init->start_us == 1002000);
    const JobRecord* conf = first_of_kind(h, pl::JobKind::CONFIRM);
    REQUIRE(conf != nullptr);
    CHECK(conf->release_req_us == 1102000);
    CHECK(conf->release_us == 1102000);
    CHECK(conf->deadline_us == 1302000);
    CHECK(h.count("CLAMP_MIN_REVISIT") == 0);
  }
}

// ------------------------------------------------------------------------------------- end of the run

TEST_CASE("end of the run: a look ending at T_end, a job 1 us too late, blocks and stops past T_end",
          "[rrm]") {
  constexpr Time kEnd = 100000;
  for (const Time tsw : {Time{0}, Time{500}}) {
    INFO("t_sw = " << tsw);
    const Time c = 2000 + tsw;
    for (const Time late : {Time{0}, Time{1}}) {
      INFO("released " << late << " us after T_end - C");
      RunSpec s = default_spec(kEnd);
      s.rrm.beam_switch_us = tsw;
      s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000, .k = 2, .k_decl = 2}};
      s.script.l1_confirmed = [c, late](pl::L1Context& ctx, const sim::TrackView& v) {
        REQUIRE(ctx.request_look(explicit_req(v.id, kEnd - c + late, kEnd + 100000)).status == AS::OK);
      };
      Harness h(s);
      h.run();
      const pl::OccupancyUs o = h.rrm().occupancy(kEnd);
      CHECK(occ_sum(o) == kEnd);
      const auto unserved = h.rows("JOB_UNSERVED");
      if (late == 0) {
        CHECK(h.job(1).start_us == kEnd - c);
        CHECK(h.job(1).end_us == kEnd);
        CHECK(h.job(1).state == JS::DONE);
        const auto ends = h.rows("LOOK_END");
        REQUIRE(ends.size() == 1);
        CHECK(ends[0].t == kEnd);
        CHECK(std::count_if(h.trace.begin(), h.trace.end(), [](const Row& r) {
                return r.token == "CALL" && r.tag == "L1 on_look_complete" && r.t == kEnd;
              }) == 1);
        REQUIRE(unserved.size() == 1);
        CHECK(unserved[0].job == 2);
        CHECK(unserved[0].reason == "PENDING");
        CHECK(o.sw_us == tsw);
      } else {
        CHECK(h.job(1).start_us == kNoTime);
        REQUIRE(unserved.size() == 1);
        CHECK(unserved[0].job == 1);
        CHECK(unserved[0].reason == "RELEASED");
        CHECK(o.sw_us == 0);
      }
    }
  }
  SECTION("a reserved block that passes T_end") {
    RunSpec s = default_spec(100500);
    s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 100000, .block_us = 1000,
                    .block_period_us = 10000000};
    Harness h(s);
    h.run();
    CHECK(h.rrm().occupancy(100500).reserved_us == 500);
    CHECK(h.count("BLOCK_START") == 1);
    CHECK(h.count("BLOCK_END") == 0);
  }
  SECTION("a decision stop that passes T_end; reads behind the last read") {
    RunSpec s = default_spec(5000);
    s.rrm.decision_overhead = rrm::DecisionOverheadVariant::HOLD_DECLARED;
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000}};
    s.script.l1_decisions = {{"D", 12000}};
    s.script.l1_complete = [](pl::L1Context& ctx, const sim::LookOutcome&, const pl::JobView&) {
      REQUIRE(ctx.report_decision(0) == AS::OK);
    };
    Harness h(s);
    h.run();
    for (int pass = 0; pass < 2; ++pass) {
      const pl::OccupancyUs early = h.rrm().occupancy(3000);
      CHECK(early.stop_decision_us == 2000);
      CHECK(occ_sum(early) == 3000);
      const pl::OccupancyUs o = h.rrm().occupancy(5000);
      CHECK(o.stop_decision_us == 4000);
      CHECK(occ_sum(o) == 5000);
    }
  }
}

// ---------------------------------------------------------------------------------------- pointing

TEST_CASE("pointing variants through the run path (EQ-08-008, EQ-08-010, REQ-RRM-009)", "[rrm][TST-RRM-007]") {
  TrackSpec moving{.id = 1, .t_conf = 0, .range_m = 50000.0, .bearing_rad = 0.1};
  moving.elev_rad = sim::geo::deg_to_rad(15.0) + 0.05;
  moving.vel = sim::Vec<3>{{100.0, -50.0, 20.0}};
  auto spec = [&moving](rrm::PointingVariant v) {
    RunSpec s = default_spec(300000);
    s.rrm.pointing = v;
    s.rrm.beam_switch_us = 500;
    s.tracks = {moving};
    s.script.l1_complete = kNoComplete;
    return s;
  };
  auto check_cmd = [](const sim::core::DwellCommand& c, const Expected& e) {
    CHECK(c.r_hat_m == e.r);
    CHECK(c.b_hat_rad == e.b);
    CHECK(c.e_hat_rad == e.e);
    CHECK(c.rdot_hat_mps == e.rdot);
  };
  SECTION("LOOK-START: one prediction at s + t_sw for every dwell") {
    RunSpec s = spec(rrm::PointingVariant::LOOK_START);
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 0, 100000, 3)).status == AS::OK);
    };
    Harness h(s);
    h.run();
    REQUIRE(h.dwells.size() == 3);
    const Expected e = aim_of(s, stub_prediction(s, moving, 500));
    for (const auto& c : h.dwells) check_cmd(c, e);
  }
  SECTION("REQUEST-TIME (experimental): max(r_J, t_q), also when the start is delayed from 10 000 to 60 000") {
    RunSpec s = spec(rrm::PointingVariant::REQUEST_TIME);
    s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 10000, .block_us = 50000,
                    .block_period_us = 10000000};
    s.tracks[0].t_conf = 1000;
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 10000, 200000, 2)).status == AS::OK);
    };
    Harness h(s);
    h.run();
    CHECK(h.job(1).start_us == 60000);
    REQUIRE(h.dwells.size() == 2);
    const Expected e = aim_of(s, stub_prediction(s, moving, 10000));
    for (const auto& c : h.dwells) check_cmd(c, e);
  }
}

TEST_CASE("TV-RRM-011 rows through the run path: W-POINTFOV only for the cut rows (REQ-RRM-010)",
          "[rrm][tv][TST-RRM-007]") {
  struct R { double b, e, bc, ec; bool cut; };
  const std::vector<R> rows = {{10, 20, 10, 20, false}, {65, 20, 60, 20, true}, {-70, 80, -60, 75, true},
                               {30, -50, 30, -45, true}, {0, 75, 0, 75, false}};
  RunSpec s = default_spec(100000);
  for (std::size_t i = 0; i < rows.size(); ++i) {
    TrackSpec t{.id = static_cast<TrackId>(i + 1), .t_conf = 0, .bearing_rad = sim::geo::deg_to_rad(rows[i].b)};
    t.elev_rad = sim::geo::deg_to_rad(rows[i].e);
    s.tracks.push_back(t);
  }
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.request_look(explicit_req(v.id, 0, 50000)).status == AS::OK);
  };
  s.script.l1_complete = kNoComplete;
  Harness h(s);
  h.run();
  REQUIRE(h.dwells.size() == rows.size());
  const auto fov = h.rows("W-POINTFOV");
  for (const auto& c : h.dwells) {
    const R& w = rows[c.track_id - 1];
    INFO("row " << c.track_id);
    CHECK(std::fabs(c.b_hat_rad - sim::geo::deg_to_rad(w.bc)) <= 1e-12);
    CHECK(std::fabs(c.e_hat_rad - sim::geo::deg_to_rad(w.ec)) <= 1e-12);
    CHECK(sim::geo::fov_angle_inside(s.rrm.geo, c.b_hat_rad, c.e_hat_rad));
    const auto n = std::count_if(fov.begin(), fov.end(), [&](const Row& r) { return r.job == c.job_id; });
    CHECK(n == (w.cut ? 1 : 0));
  }
}

// ------------------------------------------------------------------------------- unfix and gap rule

TEST_CASE("PLANNED: replacement, unfix by update_pending and by a new plan, gap rule (8.3.5, EQ-08-004 (6))",
          "[rrm]") {
  RunSpec s = default_spec(1000000);
  s.rrm.timeline = rrm::TimelineVariant::PLANNED;
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
  s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 0}, {.id = 3, .t_conf = 0}, {.id = 4, .t_conf = 0}};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    const pl::LookRequest q = v.id == 3 ? explicit_req(3, 87000, 500000, 5) : explicit_req(v.id, 50000, 500000);
    REQUIRE(ctx.request_look(q).status == AS::OK);
  };
  s.script.l1_complete = kNoComplete;
  s.script.l1_init = [](pl::InitContext& ctx) { REQUIRE(ctx.set_timer(pl::Layer::L1, 60000, 0) == AS::OK); };
  s.script.l1_timer = [](pl::L1Context& ctx, std::uint64_t) {
    pl::PendingUpdate u;
    u.deadline_us = 400000;
    REQUIRE(ctx.update_pending(4, u) == AS::OK);
  };
  s.script.l2_init = [](pl::InitContext& ctx) {
    REQUIRE(ctx.set_timer(pl::Layer::L2, 1000, 1) == AS::OK);
    REQUIRE(ctx.set_timer(pl::Layer::L2, 2000, 2) == AS::OK);
  };
  s.script.l2_timer = [](pl::L2Context& ctx, std::uint64_t tag) {
    if (tag == 1) {
      const pl::PlanEntry plan[3] = {{1, 80000}, {2, 90000}, {4, 95000}};
      REQUIRE(ctx.submit_plan(plan) == AS::OK);
    } else {
      const pl::PlanEntry plan[2] = {{2, 90000}, {4, 95000}};
      REQUIRE(ctx.submit_plan(plan) == AS::OK);
    }
  };
  Harness h(s);
  h.run();
  CHECK(h.job(1).start_us == 50000);
  CHECK(h.job(4).start_us == 60000);
  CHECK(h.job(2).start_us == 90000);
  CHECK(h.job(3).start_us == 91000);
  const auto unfix = h.rows("PLAN_UNFIX");
  REQUIRE(unfix.size() == 2);
  CHECK((unfix[0].t == 2000 && unfix[0].job == 1));
  CHECK((unfix[1].t == 60000 && unfix[1].job == 4));
  std::vector<std::string> at60;
  for (const std::string& line : h.trace_at(60000)) {
    for (const char* tok : {"PLAN_UNFIX", "JOB_UPDATE", "JOB_RELEASE"})
      if (line.rfind(tok, 0) == 0) at60.push_back(tok);
  }
  CHECK(at60 == std::vector<std::string>{"PLAN_UNFIX", "JOB_UPDATE", "JOB_RELEASE"});
}

// ------------------------------------------------------------------------------------- frame hooks

TEST_CASE("frame boundaries: search jobs, then L2 and L3 on_frame (8.8.1, TV-RRM-006)", "[rrm]") {
  RunSpec s = default_spec(250000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"};
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 100000, .dwells_per_frame = 4, .phase_us = 7};
  Harness h(s);
  h.run();
  const std::vector<std::string> at7 = h.trace_at(7);
  REQUIRE(at7.size() >= 7);
  CHECK(at7[0] == "FRAME_BOUNDARY");   // the queue event's row first (CH03 3.2.1, CH12 12.3.2)
  for (int c = 0; c < 4; ++c) {
    CHECK(at7[static_cast<std::size_t>(c) + 1].rfind("JOB_REQUEST job=" + std::to_string(c + 1), 0) == 0);
  }
  CHECK(at7[5] == "CALL L2 on_frame 0");
  CHECK(at7[6] == "CALL L3 on_frame 0");
  const auto req = h.rows("JOB_REQUEST");
  for (int c = 0; c < 4; ++c) {
    const Row& r = req[static_cast<std::size_t>(c)];
    CHECK(r.i1 == 7 + 25000 * c);
    CHECK(r.i2 == 7 + 25000 * c + 100000);
    CHECK(h.job(r.job).search_cell == c);
  }
  std::vector<std::pair<Time, TrackId>> l2, l3;
  for (const Row& r : h.trace) {
    if (r.token != "CALL") continue;
    if (r.tag == "L2 on_frame") l2.emplace_back(r.t, r.track);
    if (r.tag == "L3 on_frame") l3.emplace_back(r.t, r.track);
  }
  const std::vector<std::pair<Time, TrackId>> want{{7, 0}, {100007, 1}, {200007, 2}};
  CHECK(l2 == want);
  CHECK(l3 == want);
}

// ------------------------------------------------------------------------------------- job changes

TEST_CASE("latest_start (J7): start at l, discard at l + 1", "[rrm]") {
  for (const Time wcet : {Time{50000}, Time{50001}}) {
    INFO("beam free at " << wcet);
    RunSpec s = default_spec(200000);
    s.rrm.decision_overhead = rrm::DecisionOverheadVariant::HOLD_DECLARED;
    s.tracks = {{.id = 1, .t_conf = 0}};
    s.script.l1_decisions = {{"HOLD", wcet}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.report_decision(0) == AS::OK);   // a stop [0, wcet)
      REQUIRE(ctx.request_look(explicit_req(v.id, 20000, 90000, 0, 50000)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    Harness h(s);
    h.run();
    CHECK(h.job(1).expiry_us == 50001);
    if (wcet == 50000) {
      CHECK(h.job(1).start_us == 50000);
      CHECK(h.job(1).state == JS::DONE);
    } else {
      CHECK(h.job(1).state == JS::DISCARDED);
      const auto d = h.rows("JOB_DISCARD");
      REQUIRE(d.size() == 1);
      CHECK(d[0].t == 50001);
      CHECK(d[0].reason == "EXPIRY");
      CHECK(std::count_if(h.trace.begin(), h.trace.end(), [](const Row& r) {
              return r.token == "CALL" && r.tag == "L1 on_job_discarded" && r.t == 50001;
            }) == 1);
      CHECK(h.count("LOOK_START") == 0);
    }
  }
}

TEST_CASE("update_pending: RELEASED back to PENDING, stale release items (Algorithms 8.14, 8.17)", "[rrm]") {
  RunSpec s = default_spec(300000);
  s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 0, .block_us = 100000,
                  .block_period_us = 10000000};
  s.tracks = {{.id = 1, .t_conf = 0}};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.request_look(explicit_req(v.id, 0, 300000)).status == AS::OK);
  };
  s.script.l1_complete = kNoComplete;
  s.script.l1_init = [](pl::InitContext& ctx) {
    REQUIRE(ctx.set_timer(pl::Layer::L1, 10000, 1) == AS::OK);
    REQUIRE(ctx.set_timer(pl::Layer::L1, 20000, 2) == AS::OK);
  };
  std::vector<std::pair<JS, std::uint32_t>> seen;
  s.script.l1_timer = [&seen](pl::L1Context& ctx, std::uint64_t tag) {
    pl::PendingUpdate u;
    u.release_us = tag == 1 ? 150000 : 5000;
    REQUIRE(ctx.update_pending(1, u) == AS::OK);
    const std::optional<pl::JobView> j = ctx.pending_job(1);
    REQUIRE(j.has_value());
    seen.emplace_back(j->state, j->version);
  };
  Harness h(s);
  h.run();
  REQUIRE(seen.size() == 2);
  CHECK(seen[0] == std::pair<JS, std::uint32_t>{JS::PENDING, 1});
  CHECK(seen[1].second == 2);
  std::vector<Time> rel;
  for (const Row& r : h.rows("JOB_RELEASE")) rel.push_back(r.t);
  CHECK(rel == std::vector<Time>{0, 20000});
  CHECK(h.job(1).start_us == 100000);
}

TEST_CASE("Random updates and cancellations leave only the last release live", "[rrm][TST-RRM-003]") {
  RunSpec s = default_spec(300000);
  s.tracks = {{.id = 1, .t_conf = 0}};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.request_look(explicit_req(v.id, 180000, 280000)).status == AS::OK);
  };
  s.script.l1_complete = kNoComplete;
  s.script.l1_init = [](pl::InitContext& ctx) {
    for (int i = 1; i <= 59; ++i) REQUIRE(ctx.set_timer(pl::Layer::L1, i * 1000, i) == AS::OK);
  };
  std::mt19937 gen(42);
  Time release = 180000;
  std::vector<Time> replaced;  // earlier releases of the live job
  JobId id = 1;
  std::uint32_t version = 0;
  int actions = 0;
  s.script.l1_timer = [&](pl::L1Context& ctx, std::uint64_t) {
    ++actions;
    const Time before = release;
    release = 100000 + gen() % 100000;
    if (gen() % 4 == 0) {
      REQUIRE(ctx.cancel_pending(1) == AS::OK);
      REQUIRE_FALSE(ctx.pending_job(1).has_value());
      REQUIRE(ctx.request_look(explicit_req(1, release, 280000)).status == AS::OK);
      ++id;
      version = 0;
      replaced.clear();
    } else {
      pl::PendingUpdate u;
      u.release_us = release;
      REQUIRE(ctx.update_pending(1, u) == AS::OK);
      ++version;
      replaced.push_back(before);
    }
    const auto job = ctx.pending_job(1);
    REQUIRE(job.has_value());
    CHECK(job->state == JS::PENDING);
    CHECK(job->version == version);
    CHECK(job->release_us == release);
  };
  Harness h(s);
  h.run();
  REQUIRE(actions == 59);
  // The live job had an earlier release, so a run that ignored the version would release it too soon.
  REQUIRE(std::any_of(replaced.begin(), replaced.end(), [&](Time r) { return r < release; }));
  CHECK(h.count("JOB_RELEASE") == 1);
  CHECK(h.count("LOOK_START") == 1);
  CHECK(h.job(id).start_us == release);
}

TEST_CASE("a policy can replace an expired job at its original deadline", "[rrm][TST-RRM-009]") {
  for (const bool periodic : {false, true}) {
    CAPTURE(periodic);
    RunSpec s = default_spec(650000);
    s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 0, .block_us = 600000,
                    .block_period_us = 10000000};
    s.tracks = {{.id = 1, .t_conf = 2000, .s_prev = 0}};
    s.script.l1_confirmed = [periodic](pl::L1Context& ctx, const sim::TrackView& v) {
      auto req = periodic ? pl::LookRequest{.track = v.id, .period_us = 250000}
                          : explicit_req(v.id, 250000, 500000);
      req.latest_start_us = 399999;
      REQUIRE(ctx.request_look(req).status == AS::OK);
    };
    int calls = 0;
    s.script.l1_discarded = [&](pl::L1Context& ctx, const pl::JobView& j) {
      ++calls;
      CHECK(ctx.now() == 400000);
      CHECK(j.state == JS::DISCARDED);
      CHECK(j.deadline_us == 500000);
      REQUIRE(ctx.request_look(pl::LookRequest{.track = j.track, .period_us = 250000}).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    Harness h(s);
    h.run();
    REQUIRE(calls == 1);
    REQUIRE(h.rrm().jobs().size() == 2);
    CHECK(h.job(2).request_us == 400000);
    CHECK(h.job(2).release_us == 500000);
    CHECK(h.job(2).deadline_us == 750000);
    CHECK(h.job(2).expiry_us == kNoTime);
    CHECK(h.job(2).start_us == 600000);
  }
}

TEST_CASE("REQ-RRM-030: the policy chooses the queue after a missed look", "[rrm][TST-RRM-025]") {
  SECTION("the policy leaves no job") {
    RunSpec s = default_spec(700000);
    s.tracks = {{.id = 1, .t_conf = 0, .k_decl = 2}};
    s.miss_jobs = {1};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 0, 100000)).status == AS::OK);
    };
    bool missed = false;
    s.script.l1_complete = [&](pl::L1Context&, const sim::LookOutcome& o, const pl::JobView&) {
      missed = !o.detected && !o.deleted;
    };
    Harness h(s);
    h.run();
    CHECK(missed);
    CHECK(h.rrm().jobs().size() == 1);
    CHECK(h.rrm().host_jobs().empty());
  }
  SECTION("the policy leaves one periodic job with or without a latest start") {
    for (const bool with_latest : {false, true}) {
      INFO("latest_start 300 000: " << with_latest);
      RunSpec s = default_spec(200000);
      s.tracks = {{.id = 1, .t_conf = 0}};
      s.miss_jobs = {1};
      s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
        REQUIRE(ctx.request_look(explicit_req(v.id, 0, 200000)).status == AS::OK);
      };
      s.script.l1_complete = [with_latest](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
        if (o.job_id != 1) return;
        pl::LookRequest q{.track = o.track_id, .mode = pl::ReleaseMode::PERIODIC, .period_us = 250000};
        if (with_latest) q.latest_start_us = 300000;
        const pl::RequestResult r = ctx.request_look(q);
        REQUIRE(r.status == AS::OK);
        REQUIRE(ctx.job(r.job)->expiry_us == (with_latest ? 300001 : kNoTime));
      };
      Harness h(s);
      h.run();
      const JobRecord& j = h.job(2);
      REQUIRE(h.rrm().jobs().size() == 2);
      REQUIRE(h.rrm().host_jobs().size() == 1);
      CHECK(h.rrm().host_jobs().front().id == 2);
      CHECK(j.release_req_us == 200000);
      CHECK(j.release_us == 200000);
      CHECK(j.deadline_us == 450000);
      CHECK(j.expiry_us == (with_latest ? 300001 : kNoTime));
      CHECK(j.deadline_req_us == 450000);
      CHECK(j.period_us == 250000);
    }
  }
}

// ------------------------------------------------------------------------------- errors and reads

TEST_CASE("exceptions in hooks: E-PLG in both modes, sim::geo::DomainError is E-NUM (8.6b, Algorithm 2.6)",
          "[rrm]") {
  for (const ph::ErrorMode mode : {ph::ErrorMode::STRICT, ph::ErrorMode::LENIENT}) {
    RunSpec s = default_spec(300000);
    s.host.error_mode = mode;
    s.tracks = {{.id = 1, .t_conf = 1000}};
    s.script.l1_confirmed = [](pl::L1Context&, const sim::TrackView&) { throw std::runtime_error("plug-in fault"); };
    Harness h(s);
    try {
      h.run();
      FAIL("the run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == sim::core::ErrorClass::PLG);
      CHECK(e.error().t_us == 1000);
      CHECK(e.error().rule == "PLUGIN_EXCEPTION");
      CHECK(e.error().message.view() == "ALG-EXT-TL1-v1 threw in on_track_confirmed: plug-in fault");
      CHECK(e.error().src == sim::core::Source::PLUGIN);
    }
    const auto err = h.rows("PLUGIN_ERROR");
    REQUIRE(err.size() == 1);
    CHECK(err[0].reason == "EXCEPTION");
    CHECK(err[0].tag == "on_track_confirmed");
  }
  // The other texts: an exception without a text, and the exceptions with a numeric rule, whose text follows the ALG
  // ID and the hook.
  struct Thrown {
    void (*raise)(const sim::geo::Site&);
    sim::core::ErrorClass cls;
    std::string_view rule, message;
    std::size_t errors;   // PLUGIN_ERROR rows
  };
  const Thrown cases[] = {
      {[](const sim::geo::Site&) { throw 5; }, sim::core::ErrorClass::PLG, "PLUGIN_EXCEPTION",
       "ALG-EXT-TL1-v1 threw in on_track_confirmed", 1},
      {[](const sim::geo::Site& site) { (void)sim::geo::enu_to_rbe(site, sim::Vec<3>{{0.0, 0.0, 0.0}}); },
       sim::core::ErrorClass::NUM, "GEO_R_MIN",
       "ALG-EXT-TL1-v1 on_track_confirmed: range must be at least 1 m and cannot be NaN", 0},
      {[](const sim::geo::Site&) { throw sim::rng::DomainError("RNG_DOMAIN"); }, sim::core::ErrorClass::NUM,
       "RNG_DOMAIN",
       "ALG-EXT-TL1-v1 on_track_confirmed: arguments of a random draw must be inside its domain and cannot be NaN", 0},
      {[](const sim::geo::Site&) { throw sim::core::records::EncodeError("timeline/COUNT", 2); },
       sim::core::ErrorClass::NUM, "NONFINITE", "ALG-EXT-TL1-v1 on_track_confirmed: timeline/COUNT 2", 0},
  };
  for (const Thrown& c : cases) {
    INFO(c.message);
    RunSpec s = default_spec(300000);
    s.tracks = {{.id = 1, .t_conf = 1000}};
    s.script.l1_confirmed = [&c](pl::L1Context& ctx, const sim::TrackView&) { c.raise(ctx.radar().geo().site); };
    Harness h(s);
    try {
      h.run();
      FAIL("the run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == c.cls);
      CHECK(e.error().t_us == 1000);
      CHECK(e.error().rule == c.rule);
      CHECK(e.error().message.view() == c.message);
      CHECK(e.error().src == sim::core::Source::PLUGIN);
    }
    CHECK(h.count("PLUGIN_ERROR") == c.errors);
  }
}

namespace {

// An L1 policy that fails: in its constructor, by reading an undeclared key in init, or at its first track.
class FaultyL1 final : public pl::IPlugin, public pl::IRevisitPolicy {
 public:
  struct Fault {
    std::string id;
    std::string text;           // of the exception
    std::string key;            // read in init
    bool in_factory = false;
  };
  static inline Fault fault;    // of the next object
  FaultyL1() {
    if (fault.in_factory) throw std::runtime_error(fault.text);
    meta_ = pl::PluginMeta{.alg_id = fault.id, .variant = "STANDARD", .short_name = "FAULTY",
                           .layers = static_cast<pl::LayerMask>(pl::Layer::L1), .api_required = {1, 0},
                           .l2_mode = pl::L2Mode::KEY, .requires_may_change = 0, .decision_kinds = {},
                           .counters = {}, .params = {}, .citations = {}, .uses_rng = false,
                           .reads_class_meta = false, .admission_release_rule = ""};
  }
  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext&, const pl::ParamSet& ps) override {
    if (!fault.key.empty()) (void)ps.get_int(fault.key);
  }
  pl::IRevisitPolicy* l1() override { return this; }
  void on_track_confirmed(pl::L1Context&, const sim::TrackView&) override { throw std::runtime_error(fault.text); }

 private:
  pl::PluginMeta meta_{};
};

}  // namespace

TEST_CASE("The message of a stop keeps its cause and marks a cut within 200 bytes", "[rrm]") {
  const auto message = [](FaultyL1::Fault fault) {
    FaultyL1::fault = std::move(fault);
    const std::string& id = FaultyL1::fault.id;
    const pl::detail::Registration reg{id, {1, 0},
                                       +[]() -> std::unique_ptr<pl::IPlugin> { return std::make_unique<FaultyL1>(); },
                                       +[](const pl::ParamSet&) -> pl::MayChangeMask { return 0; },
                                       &pl::detail::validate_none};
    const pl::detail::Registration* const table[] = {&reg};
    RunSpec s = default_spec(300000);
    s.plugins = {id};
    s.params[id] = std::make_shared<Params>();
    s.tracks = {{.id = 1, .t_conf = 1000}};
    try {
      Harness h(s, table);
      h.run();
    } catch (const sim::core::RunAbort& e) {
      return std::string(e.error().message.view());
    }
    return std::string("the run did not stop");
  };
  const auto id_with = [](std::size_t letters) { return "ALG-EXT-" + std::string(letters, 'A') + "-v1"; };
  const std::string which = ", which is absent, undeclared or has another type";

  // 61 + 10 + 18 + 2 = 91 bytes before the text leave 109: 106 letters and the three dots.
  const std::string id61 = id_with(50);
  std::string got = message({.id = id61, .text = std::string(121, 'x')});
  CHECK(got.size() == 200);
  CHECK(got == id61 + " threw in on_track_confirmed: " + std::string(106, 'x') + "...");
  // 61 + 19 + 2 = 82 bytes before the text leave 118.
  got = message({.id = id61, .text = std::string(121, 'x'), .in_factory = true});
  CHECK(got.size() == 200);
  CHECK(got == id61 + ": the factory threw: " + std::string(115, 'x') + "...");
  // 43 + 12 bytes before the key and 49 after it leave 96.
  const std::string id43 = id_with(32);
  got = message({.id = id43, .key = std::string(120, 'k')});
  CHECK(got.size() == 200);
  CHECK(got == id43 + ": init read " + std::string(93, 'k') + "..." + which);
  // With a short ID, a text of 120 bytes fits whole, and a longer one is cut to 120.
  const std::string id14 = id_with(3);
  CHECK(message({.id = id14, .text = std::string(120, 'x')}) == id14 + " threw in on_track_confirmed: " + std::string(120, 'x'));
  CHECK(message({.id = id14, .key = std::string(120, 'k')}) == id14 + ": init read " + std::string(120, 'k') + which);
  CHECK(message({.id = id14, .key = std::string(121, 'k')}) ==
        id14 + ": init read " + std::string(117, 'k') + "..." + which);
  // An ID longer than the whole message is cut to 80 bytes.
  CHECK(message({.id = id_with(240), .text = "bad table"}) ==
        "ALG-EXT-" + std::string(69, 'A') + "... threw in on_track_confirmed: bad table");
}

TEST_CASE("L2 keys: -0.0 and +0.0 tie and fall to (d, r, JobId); a NaN key is E-NUM (EQ-08-013)",
          "[rrm]") {
  for (const bool nan : {false, true}) {
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"};
    s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 0}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 0, v.id == 1 ? 200000 : 100000)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    s.script.l2_key = [nan](const pl::ReadContext&, const pl::JobView& j, Time) {
      if (nan) return pl::DispatchKey{std::numeric_limits<double>::quiet_NaN(), 0.0};
      return pl::DispatchKey{j.track == 1 ? -0.0 : 0.0, 0.0};
    };
    Harness h(s);
    if (nan) {
      try {
        h.run();
        FAIL("the run did not stop");
      } catch (const sim::core::RunAbort& e) {
        CHECK(e.error().cls == sim::core::ErrorClass::NUM);
        CHECK(e.error().rule == "NONFINITE");
      }
    } else {
      h.run();
      CHECK(h.job(2).start_us == 0);   // smaller deadline
      CHECK(h.job(1).start_us == 1000);
    }
  }
}

TEST_CASE("STRICT in init and in finalize; set_timer range (8.6a.1, 8.6b)", "[rrm]") {
  SECTION("STRICT stop in init at t = 0") {
    RunSpec s = default_spec(300000);
    s.script.l1_init = [](pl::InitContext& ctx) { (void)ctx.set_timer(pl::Layer::L1, 0, 0); };
    Harness h(s);
    try {
      h.run();
      FAIL("the run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == sim::core::ErrorClass::PLG);
      CHECK(e.error().t_us == 0);
    }
    CHECK(h.count("PLUGIN_ERROR") == 1);
  }
  SECTION("STRICT stop in finalize at T_end: no PLUGIN_COUNT row") {
    RunSpec s = default_spec(300000);
    s.script.l1_counters = {{"c0", true}};
    s.script.l1_finalize = [](pl::FinalizeContext& ctx) { (void)ctx.count(5, 1.0); };
    Harness h(s);
    try {
      h.run();
      FAIL("the run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == sim::core::ErrorClass::PLG);
      CHECK(e.error().t_us == 300000);
    }
    CHECK(h.count("PLUGIN_COUNT") == 0);
    CHECK(h.counts.empty());
  }
  SECTION("set_timer: delay 0, negative, t + delay = 2^62 refused; 2^62 - 1 accepted") {
    RunSpec s = default_spec(300000);
    s.host.error_mode = ph::ErrorMode::LENIENT;
    std::vector<AS> st;
    s.script.l1_init = [&st](pl::InitContext& ctx) {
      for (const Time d : {Time{0}, Time{-5}, sim::kTimeEnd, sim::kTimeEnd - 1})
        st.push_back(ctx.set_timer(pl::Layer::L1, d, 0));
      st.push_back(ctx.set_timer(pl::Layer::L2, 10, 0));   // a layer the plug-in does not own
    };
    Harness h(s);
    h.run();
    CHECK(st == std::vector<AS>{AS::ERR_OUT_OF_RANGE, AS::ERR_OUT_OF_RANGE, AS::ERR_OUT_OF_RANGE, AS::OK,
                                AS::ERR_FORBIDDEN_FOR_LAYER});
    CHECK(h.count("W-PLG") == 4);
  }
}

TEST_CASE("request_look: the first failing check in table order (8.6a.1)", "[rrm][TST-RRM-002]") {
  RunSpec s = default_spec(300000);
  s.host.error_mode = ph::ErrorMode::LENIENT;
  s.host.may_change = 0;   // K not permitted
  s.tracks = {{.id = 1, .t_conf = 1000}};
  std::vector<std::pair<std::string, AS>> got;
  s.script.l1_confirmed = [&got](pl::L1Context& ctx, const sim::TrackView&) {
    auto ask = [&](std::string what, const pl::LookRequest& q) { got.emplace_back(std::move(what), ctx.request_look(q).status); };
    ask("invisible track, bad k", explicit_req(9, 0, 1000, 9));
    ask("PERIODIC with a release", pl::LookRequest{.track = 1, .mode = pl::ReleaseMode::PERIODIC, .release_us = 0,
                                                   .period_us = 200000});
    ask("k = 7 and r > d", explicit_req(1, 5000, 1000, 7));
    ask("k not permitted and r > d", explicit_req(1, 5000, 1000, 3));
    ask("r > d", explicit_req(1, 5000, 1000));
    ask("T < T_min", pl::LookRequest{.track = 1, .mode = pl::ReleaseMode::PERIODIC, .period_us = 99999});
    ask("latest_start before the release", explicit_req(1, 5000, 9000, 0, 4999));
    ask("valid", explicit_req(1, 5000, 9000, 0, 5000));
    ask("pending exists, bad k", explicit_req(1, 5000, 9000, 9));
  };
  s.script.l1_complete = kNoComplete;
  Harness h(s);
  h.run();
  const std::vector<std::pair<std::string, AS>> want = {
      {"invisible track, bad k", AS::ERR_NO_TRACK},
      {"PERIODIC with a release", AS::ERR_OUT_OF_RANGE},
      {"k = 7 and r > d", AS::ERR_OUT_OF_RANGE},
      {"k not permitted and r > d", AS::ERR_NOT_PERMITTED},
      {"r > d", AS::ERR_OUT_OF_RANGE},
      {"T < T_min", AS::ERR_OUT_OF_RANGE},
      {"latest_start before the release", AS::ERR_OUT_OF_RANGE},
      {"valid", AS::OK},
      {"pending exists, bad k", AS::ERR_PENDING_EXISTS}};
  CHECK(got == want);
}

TEST_CASE("request_look: a release mode other than EXPLICIT and PERIODIC is refused (8.6a.1)", "[rrm][TST-RRM-002]") {
  RunSpec s = default_spec(300000);
  s.tracks = {{.id = 1, .t_conf = 1000}};
  pl::RequestResult got{};
  s.script.l1_confirmed = [&got](pl::L1Context& ctx, const sim::TrackView&) {
    pl::LookRequest q = explicit_req(1, 5000, 9000);   // valid times for EXPLICIT, period_us = kNoTime
    q.mode = static_cast<pl::ReleaseMode>(2);
    got = ctx.request_look(q);
  };
  s.script.l1_complete = kNoComplete;
  SECTION("LENIENT: the run goes on without the job") {
    s.host.error_mode = ph::ErrorMode::LENIENT;
    Harness h(s);
    h.run();
    CHECK(got.status == AS::ERR_OUT_OF_RANGE);
    CHECK(got.job == 0);
    CHECK(h.rrm().jobs().size() == 0);
    CHECK(h.count("W-PLG") == 1);
  }
  SECTION("STRICT: the run stops when the hook returns") {
    s.host.error_mode = ph::ErrorMode::STRICT;
    Harness h(s);
    try {
      h.run();
      FAIL("the run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == sim::core::ErrorClass::PLG);
      CHECK(e.error().rule == "PLUGIN_ERROR");
      CHECK(e.error().t_us == 1000);
    }
    CHECK(got.status == AS::ERR_OUT_OF_RANGE);
    CHECK(h.rrm().jobs().size() == 0);
  }
}

TEST_CASE("actions on a track whose look is running (J6); a late periodic request (8.5.1)", "[rrm]") {
  SECTION("J6") {
    RunSpec s = default_spec(300000);
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 1, .t_conf = 0}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 0, 100000, 5)).status == AS::OK);   // look [0, 5000)
      REQUIRE(ctx.set_timer(2000, 0) == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    std::vector<AS> st;
    s.script.l1_timer = [&st](pl::L1Context& ctx, std::uint64_t) {
      pl::PendingUpdate u;
      u.deadline_us = 200000;
      st.push_back(ctx.update_pending(1, u));
      st.push_back(ctx.cancel_pending(1));
      st.push_back(ctx.request_look(pl::LookRequest{.track = 1, .mode = pl::ReleaseMode::PERIODIC, .period_us = 250000}).status);
    };
    Harness h(s);
    h.run();
    CHECK(st == std::vector<AS>{AS::ERR_ALREADY_STARTED, AS::ERR_ALREADY_STARTED, AS::ERR_ALREADY_STARTED});
  }
  SECTION("latest_start_us: refused at x, accepted 1 us before with x = d") {
    for (const Time at : {Time{1100000}, Time{1099999}}) {
      INFO("request at " << at);
      RunSpec s = default_spec(1200000);
      s.host.error_mode = ph::ErrorMode::LENIENT;
      s.tracks = {{.id = 1, .t_conf = 0}};
      s.script.l1_confirmed = [at](pl::L1Context& ctx, const sim::TrackView& v) {
        REQUIRE(ctx.request_look(explicit_req(v.id, 0, 850000)).status == AS::OK);   // basis job, DONE at 1000
        REQUIRE(ctx.set_timer(at, 0) == AS::OK);
      };
      s.script.l1_complete = kNoComplete;
      pl::RequestResult res{};
      std::optional<pl::JobView> job;
      s.script.l1_timer = [&res, &job](pl::L1Context& ctx, std::uint64_t) {
        res = ctx.request_look(pl::LookRequest{.track = 1, .mode = pl::ReleaseMode::PERIODIC, .period_us = 250000,
                                              .latest_start_us = 1099999});
        if (res.status == AS::OK) job = ctx.job(res.job);
      };
      Harness h(s);
      h.run();
      if (at == 1100000) {
        CHECK(res.status == AS::ERR_OUT_OF_RANGE);
      } else {
        CHECK(res.status == AS::OK);
        REQUIRE(job.has_value());
        CHECK(job->release_us == 850000);
        CHECK(job->expiry_us == 1100000);
      }
    }
  }
}

TEST_CASE("metadata and parameter contracts after init; MXCSR around plug-in calls (CH02 2.7.2, EQ-03-022)",
          "[rrm]") {
  SECTION("PARAM_ACCESS: init read an undeclared key") {
    RunSpec s = default_spec(100000);
    s.params["ALG-EXT-TL1-v1"] = std::make_shared<Params>();
    s.script.l1_init_params = [](const pl::ParamSet& ps) { (void)ps.get_int("not_declared"); };
    Harness h(s);
    try {
      h.run();
      FAIL("the run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == sim::core::ErrorClass::PLG);
      CHECK(e.error().rule == "PARAM_ACCESS");
      CHECK(e.error().message.view() ==
            "ALG-EXT-TL1-v1: init read not_declared, which is absent, undeclared or has another type");
      CHECK(e.error().t_us == 0);
    }
  }
  SECTION("PLUGIN_META: the variant after init differs from the [models] variant") {
    RunSpec s = default_spec(100000);
    s.script.l1_variant_after_init = "OTHER";
    Harness h(s);
    try {
      h.run();
      FAIL("the run did not stop");
    } catch (const sim::core::RunAbort& e) {
      CHECK(e.error().cls == sim::core::ErrorClass::PLG);
      CHECK(e.error().rule == "PLUGIN_META");
      CHECK(e.error().message.view() == "ALG-EXT-TL1-v1: metadata after init: variant is not the selected one");
    }
  }
  SECTION("MXCSR_PLUGIN: a hook returns with other rounding bits") {
    RunSpec s = default_spec(100000);
    s.tracks = {{.id = 1, .t_conf = 1000}};
    const unsigned saved = _mm_getcsr();
    s.script.l1_confirmed = [saved](pl::L1Context&, const sim::TrackView&) { _mm_setcsr(saved | 0x6000u); };
    Harness h(s);
    std::optional<sim::core::RunError> err;
    try {
      h.run();
    } catch (const sim::core::RunAbort& e) {
      err = e.error();
    }
    // Restored after the handler: on x64 the code after a catch block resumes with the MXCSR of the throw.
    _mm_setcsr(saved);
    REQUIRE(err.has_value());
    CHECK(err->cls == sim::core::ErrorClass::PLG);
    CHECK(err->rule == "MXCSR_PLUGIN");
    CHECK(err->t_us == 1000);
  }
  SECTION("MXCSR_ENGINE: other control bits before a plug-in call; the plug-in is not called") {
    RunSpec s = default_spec(100000);
    bool init_called = false;
    s.script.l1_init = [&init_called](pl::InitContext&) { init_called = true; };
    Harness h(s);
    const unsigned saved = _mm_getcsr();
    std::optional<sim::core::RunError> err;
    _mm_setcsr(saved | 0x6000u);
    try {
      h.run();
    } catch (const sim::core::RunAbort& e) {
      err = e.error();
    }
    _mm_setcsr(saved);
    REQUIRE(err.has_value());
    CHECK(err->cls == sim::core::ErrorClass::RES);
    CHECK(err->rule == "MXCSR_ENGINE");
    CHECK(err->t_us == 0);
    CHECK_FALSE(init_called);
  }
}

namespace {
class FixedOracle final : public sim::core::IOracleAccess {
 public:
  std::optional<sim::Vec<3>> accel_enu_mps2(TrackId id, Time) const override {
    if (id != 1) return std::nullopt;
    return sim::Vec<3>{{1.0, 2.0, 3.0}};
  }
};
}  // namespace

TEST_CASE("read services: oracle_accel, next_block_start_us, pending_overhead_us, deleted_tracks (8.7, 8.15.4)",
          "[rrm]") {
  SECTION("oracle_accel") {
    for (const bool enabled : {false, true}) {
      FixedOracle oracle;
      RunSpec s = default_spec(100000);
      s.host.oracle_enabled = enabled;
      s.oracle = &oracle;
      s.tracks = {{.id = 1, .t_conf = 1000}};
      std::vector<pl::OracleResult> r;
      s.script.l1_confirmed = [&r](pl::L1Context& ctx, const sim::TrackView&) {
        r.push_back(ctx.oracle_accel(1, 1000));
        r.push_back(ctx.oracle_accel(1, 1001));   // t > now
        r.push_back(ctx.oracle_accel(9, 1000));   // not visible
      };
      Harness h(s);
      h.run();
      REQUIRE(r.size() == 3);
      if (!enabled) {
        for (const pl::OracleResult& x : r) CHECK(x.status == AS::ERR_NOT_PERMITTED);
      } else {
        CHECK(r[0].status == AS::OK);
        CHECK(r[0].accel_enu_mps2.v[2] == 3.0);
        CHECK(r[1].status == AS::ERR_OUT_OF_RANGE);
        CHECK(r[2].status == AS::ERR_NO_TRACK);
      }
    }
  }
  SECTION("next_block_start_us is nominal, not cut at T_end") {
    RunSpec s = default_spec(60000);
    s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 1000, .block_us = 1000,
                    .block_period_us = 50000};
    std::vector<Time> seen;
    s.script.l1_init = [](pl::InitContext& ctx) {
      REQUIRE(ctx.set_timer(pl::Layer::L1, 10000, 0) == AS::OK);
      REQUIRE(ctx.set_timer(pl::Layer::L1, 55000, 0) == AS::OK);
    };
    s.script.l1_timer = [&seen](pl::L1Context& ctx, std::uint64_t) { seen.push_back(ctx.timeline().next_block_start_us()); };
    Harness h(s);
    h.run();
    CHECK(seen == std::vector<Time>{51000, 101000});
  }
  SECTION("pending_overhead_us while the beam is busy, then the stop") {
    RunSpec s = default_spec(100000);
    s.rrm.decision_overhead = rrm::DecisionOverheadVariant::HOLD_DECLARED;
    s.tracks = {{.id = 1, .t_conf = 10000}};
    s.script.l1_decisions = {{"D", 700}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 10000, 50000)).status == AS::OK);   // look [10 000, 11 000)
      REQUIRE(ctx.set_timer(500, 0) == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    std::vector<Time> w;
    s.script.l1_timer = [&w](pl::L1Context& ctx, std::uint64_t) {
      REQUIRE(ctx.report_decision(0) == AS::OK);
      w.push_back(ctx.timeline().pending_overhead_us());
      REQUIRE(ctx.report_decision(0) == AS::OK);
      w.push_back(ctx.timeline().pending_overhead_us());
    };
    Harness h(s);
    h.run();
    CHECK(w == std::vector<Time>{700, 1400});
    REQUIRE(h.rrm().stops().size() == 1);
    CHECK(h.rrm().stops()[0].start_us == 11000);
    CHECK(h.rrm().stops()[0].end_us == 12400);
  }
  SECTION("last_deadline_us and U_nom with a cancelled job and with d - r_req < C (EQ-08-039)") {
    RunSpec s = default_spec(100000);
    s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 0}};
    double u = -1.0;
    std::vector<Time> last;
    s.script.l1_confirmed = [&u, &last](pl::L1Context& ctx, const sim::TrackView& v) {
      if (v.id == 1) {
        REQUIRE(ctx.request_look(explicit_req(1, 0, 500)).status == AS::OK);   // C = 1 000 > d - r_req
        return;
      }
      REQUIRE(ctx.request_look(explicit_req(2, 0, 250000)).status == AS::OK);
      REQUIRE(ctx.cancel_pending(2) == AS::OK);
      u = ctx.timeline().nominal_utilization();   // track 1: 1 000 / max(500, 1 000); track 2: only a cancelled job
      last = {ctx.timeline().last_deadline_us(1), ctx.timeline().last_deadline_us(2), ctx.timeline().last_deadline_us(9)};
    };
    s.script.l1_complete = kNoComplete;
    Harness h(s);
    h.run();
    CHECK(u == 1.0);
    CHECK(last == std::vector<Time>{500, 250000, kNoTime});   // any state, also CANCELLED; not visible: none
  }
  SECTION("deleted_tracks: end order and reasons, SCENARIO_END seen in finalize, a rejected track absent") {
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL3-v1"};
    s.host.may_change = mask({pl::MayChange::K, pl::MayChange::REJECT});
    s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 0}, {.id = 3, .t_conf = 0}};
    s.tm_ticks[100000] = {{1, EndReason::COVARIANCE}};
    s.script.l1_confirmed = [](pl::L1Context&, const sim::TrackView&) {};
    s.script.l3_confirmed = [](pl::L3Context& ctx, const sim::TrackView& v) {
      if (v.id == 3) REQUIRE(ctx.reject(3) == AS::OK);
    };
    std::vector<pl::DeletedTrack> at_end;
    s.script.l1_finalize = [&at_end](pl::FinalizeContext& ctx) {
      const auto d = ctx.timeline().deleted_tracks();
      at_end.assign(d.begin(), d.end());
    };
    Harness h(s);
    h.run();
    REQUIRE(at_end.size() == 2);
    CHECK((at_end[0].id == 1 && at_end[0].t_us == 100000 && at_end[0].reason == EndReason::COVARIANCE));
    CHECK((at_end[1].id == 2 && at_end[1].t_us == 300000 && at_end[1].reason == EndReason::SCENARIO_END));
    CHECK(h.count("TRACK_REJECT") == 1);
  }
}

TEST_CASE("IResourceManager::started_look() after every dispatch() result (CH02 Algorithm 2.1)", "[rrm][services]") {
  RunSpec s = default_spec(600000);
  s.rrm.decision_overhead = rrm::DecisionOverheadVariant::HOLD_DECLARED;
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 500000, .dwells_per_frame = 2, .phase_us = 0};
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000, .k = 3}};
  s.script.l1_decisions = {{"D", 2000}};
  s.script.l1_complete = [](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    REQUIRE(ctx.report_decision(0) == AS::OK);
    harness_l1_request(ctx, o.track_id);
  };
  Harness h(s);
  h.run();
  std::size_t looks = 0, stops = 0, none = 0;
  for (const Harness::DispatchObs& d : h.dispatch_log) {
    INFO("dispatch at " << d.t);
    if (d.r == sim::core::DispatchResult::NOT_STARTED) {
      CHECK(d.look == 0);
      ++none;
      continue;
    }
    REQUIRE(d.r == sim::core::DispatchResult::STARTED);
    if (d.look == 0) {   // a stop started: it began at this microsecond
      const bool stop_here = std::any_of(h.rrm().stops().begin(), h.rrm().stops().end(),
                                         [&](const pl::StopRecord& x) { return x.start_us == d.t; });
      CHECK(stop_here);
      ++stops;
      continue;
    }
    const JobRecord& j = h.job(d.look);
    CHECK(j.start_us == d.t);
    CHECK(d.cmds == (j.kind == pl::JobKind::SEARCH ? 0u : static_cast<std::size_t>(j.k)));   // search: none
    ++looks;
  }
  CHECK(looks == h.count("LOOK_START"));
  CHECK(stops == h.rrm().stops().size());
  CHECK(none > 0);
  CHECK(stops > 0);
}

TEST_CASE("init_all counts the plug-ins whose init returned and passed the 8.6.5 checks (CH12 12.7.5 plugins[])",
          "[rrm]") {
  RunSpec s = default_spec(100000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"};
  const auto stopped = [](Harness& h) -> std::optional<sim::core::RunError> {
    try {
      h.run();
    } catch (const sim::core::RunAbort& e) {
      return e.error();
    }
    return std::nullopt;
  };
  SECTION("both plug-ins initialize") {
    Harness h(s);
    CHECK_FALSE(stopped(h).has_value());
    CHECK(h.host().plugin_count() == 2);
    CHECK(h.host().initialized_count() == 2);
  }
  SECTION("the second plug-in throws in init: the first one stays") {
    s.script.l2_init = [](pl::InitContext&) { throw std::runtime_error("init"); };
    Harness h(s);
    const std::optional<sim::core::RunError> err = stopped(h);
    REQUIRE(err.has_value());
    CHECK(err->rule == "PLUGIN_EXCEPTION");
    CHECK(h.host().plugin_count() == 2);
    CHECK(h.host().initialized_count() == 1);
  }
  SECTION("the first plug-in breaks its metadata contract: none") {
    s.script.l1_variant_after_init = "OTHER";
    Harness h(s);
    const std::optional<sim::core::RunError> err = stopped(h);
    REQUIRE(err.has_value());
    CHECK(err->rule == "PLUGIN_META");
    CHECK(h.host().initialized_count() == 0);
  }
}
