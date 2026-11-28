// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "harness.hpp"
#include "unit/plugins_l1/fakes.hpp"
#include "unit/plugins_l1/registry_check.hpp"

extern const sim::plugin::detail::Registration sim_reg_vkb, sim_reg_wb, sim_reg_mwmr;

namespace {
using namespace rrmtest;
using AS = pl::ApiStatus;
using PE = pl::PolicyEvent;
enum class Admission { Legacy, Immediate, Explicit, Timeout };
constexpr Time confirmed = 1000;
constexpr Time man_interval = 175000, non_interval = 325000;

// As in test_harness_runs.cpp, TL1 forwards the real plug-in's hooks. The only synthetic inputs are
// tracker/sensor data. The host handles the admission, records the request and dispatches the look.
rrm::JobRecord first_request(const pl::detail::Registration& reg, bool maneuvering, Admission path, Time at) {
  auto plugin = reg.factory();
  const auto params = l1test::default_params(reg.alg_id);
  const bool mwmr = reg.alg_id == "ALG-MWMR-v1";
  if (mwmr) {
    params->set_int("revisit_man_us", man_interval);
    params->set_int("revisit_non_us", non_interval);
  } else {
    params->set_int("t_max_us", 425000);
  }
  RunSpec s = default_spec(std::max<Time>(425000, at) + 5000);
  s.host.error_mode = ph::ErrorMode::STRICT;
  s.rrm.overload = rrm::OverloadVariant::SKIP;
  s.tracks = {{.id = 1, .t_conf = confirmed, .s_prev = 0, .k_decl = 2}};
  s.delete_at_look_end[1] = sim::EndReason::COUNT_K;   // one completed look in every run
  const auto& meta = plugin->meta();
  s.script.l1_decisions.assign(meta.decision_kinds.begin(), meta.decision_kinds.end());
  if (mwmr) {
    s.plugins.push_back("ALG-EXT-TL2S-v1");
    s.script.l2_select = [&](pl::L2SelectContext& ctx, std::span<const pl::JobView> jobs, Time now) {
      return plugin->l2()->select_next(ctx, jobs, now);
    };
  }
  s.script.l1_init = [&](pl::InitContext& ctx) {
    l1test::InitOver init(ctx, std::string(meta.variant));
    plugin->init(init, *params);
  };
  s.script.l1_confirmed = [&](pl::L1Context& ctx, const sim::TrackView& stored) {
    sim::TrackView v = stored;
    v.meas_last = sim::MeasLast{0, 50000.0, 20.0, 0.001, 0.001};
    l1test::set_modes(v, {{sim::ModeId::CV, maneuvering ? 0.1 : 0.9}, {sim::ModeId::CT, maneuvering ? 0.9 : 0.1}});
    l1test::L1Over sensing(ctx,
        [](TrackId, Time t) {
          const double seconds = sim::to_seconds(t);
          auto cov = l1test::pos_cov_enu(10000 * seconds, 10000 * seconds, 10000 * seconds);
          cov.s_rbe.m[1][1] = cov.s_rbe.m[2][2] = 0.0001 * seconds;
          return cov;
        },
        [](TrackId, std::int8_t, std::int8_t, Time) { return sim::SnrPlan{sim::PlanStatus::NO_ESTIMATE}; },
        [](int, bool, double) { return 0.04; });
    plugin->l1()->on_track_confirmed(sensing, v);
  };
  s.script.l1_complete = [&](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& j) {
    plugin->l1()->on_look_complete(ctx, o, j);
  };
  if (path != Admission::Legacy) {
    s.plugins.push_back("ALG-EXT-TU-v1");
    s.script.pol.layers = static_cast<pl::LayerMask>(pl::Layer::L3);
    s.script.pol.events = PE::TRACK_CONFIRMED | PE::TIMER;
    s.host.admission_defer_max_us = (path == Admission::Timeout ? at : s.rrm.t_end_us + 1) - confirmed;
    s.script.pol.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      if (path == Admission::Immediate) return;
      REQUIRE(ctx.defer_admission(v.id) == AS::OK);
      if (path == Admission::Explicit) REQUIRE(ctx.set_timer(at - ctx.now(), v.id) == AS::OK);
    };
    s.script.pol.timer = [](pl::PolicyContext& ctx, std::uint64_t track) {
      REQUIRE(ctx.admit(static_cast<TrackId>(track)) == AS::OK);
    };
  }
  Harness h(s);
  REQUIRE_NOTHROW(h.run());
  CHECK(h.host().admission_stats().admitted == (path == Admission::Explicit ? 1 : 0));
  CHECK(h.host().admission_stats().auto_admitted == (path == Admission::Timeout ? 1 : 0));
  CHECK(h.count("DEADLINE_MISS") == 0);
  const auto decisions = h.rows("DECISION_REPORT");
  REQUIRE(decisions.size() == 1);
  CHECK(decisions.front().t == at);
  CHECK(decisions.front().tag == std::string(meta.short_name) + "-REVISIT");
  CHECK(decisions.front().i2 == 0);   // configured WCET
  const auto requests = h.rows("JOB_REQUEST");
  REQUIRE(requests.size() == 1);
  const auto& job = h.job(requests[0].job);
  CHECK(job.track == 1);
  CHECK(job.kind == pl::JobKind::TRACK);
  CHECK(job.mode == pl::ReleaseMode::EXPLICIT);
  CHECK(requests[0].t == at);
  CHECK(job.request_us == at);
  CHECK(job.start_us == std::max(at, job.release_us));
  CHECK(job.state == pl::JobState::DONE);
  return job;
}

void check_windows(const pl::detail::Registration& reg, bool maneuvering = false) {
  const auto immediate = first_request(reg, maneuvering, Admission::Immediate, confirmed);
  const Time period = reg.alg_id == "ALG-MWMR-v1" ? (maneuvering ? man_interval : non_interval)
                                                  : immediate.deadline_us - immediate.release_req_us;
  REQUIRE(period > confirmed);
  CHECK(immediate.release_req_us == period);  // last look at 0, EQ-09-001
  CHECK(immediate.deadline_us == 2 * period);
  CHECK(immediate.k == 2);
  const auto legacy = first_request(reg, maneuvering, Admission::Legacy, confirmed);
  const Time inside = immediate.release_req_us + period / 2;
  const auto open = first_request(reg, maneuvering, Admission::Explicit, inside);
  for (const auto& j : {legacy, open}) {
    CHECK(j.release_req_us == immediate.release_req_us);
    CHECK(j.release_us == immediate.release_us);
    CHECK(j.deadline_req_us == immediate.deadline_req_us);
    CHECK(j.deadline_us == immediate.deadline_us);
    CHECK(j.latest_start_us == immediate.latest_start_us);
    CHECK(j.k == immediate.k);
  }
  for (const Time at : {immediate.deadline_us, immediate.deadline_us + period / 2}) {
    for (const auto path : {Admission::Explicit, Admission::Timeout}) {
      CAPTURE(at, static_cast<int>(path));
      const auto j = first_request(reg, maneuvering, path, at);
      CHECK(j.release_req_us == at);
      CHECK(j.release_us == at);
      CHECK(j.deadline_req_us == at + period);
      CHECK(j.deadline_us == at + period);
      CHECK(j.k == immediate.k);
      CHECK(j.start_us == at);
    }
  }
}
}  // namespace

TEST_CASE("VKB first window after deferred admission", "[vkb][admission-fix]") {
  check_windows(sim_reg_vkb);
}

TEST_CASE("WB first window after deferred admission", "[wb][admission-fix]") {
  check_windows(sim_reg_wb);
}

TEST_CASE("MWMR first window after deferred admission", "[mwmr][admission-fix]") {
  for (const bool maneuvering : {false, true}) {
    CAPTURE(maneuvering);
    check_windows(sim_reg_mwmr, maneuvering);
  }
}
