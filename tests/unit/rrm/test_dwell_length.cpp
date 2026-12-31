// SPDX-License-Identifier: MIT
// Length of the dwells of a look in the resource manager and the plug-in host (EQ-06-092, CH08 8.1 and 8.2): the
// choice at the creation of a job, the updates that keep or repeat it, the antenna time of the look, its records and
// the two previews of the plug-in API. The stub tracks fly along the face normal, so that their range is linear in
// time. With the default settings a dwell of 1 ms is enough up to 130 865.9 m, one of 1.5 ms up to 205 814.1 m.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <pharos/geo.hpp>

#include "core/dwell_rule.hpp"
#include "harness.hpp"
#include "unit/plugins_l1/fakes.hpp"

using namespace rrmtest;
using sim::control::rrm::JobRecord;
using sim::control::rrm::kNoTime;
using AS = sim::plugin::ApiStatus;
using JS = sim::plugin::JobState;

namespace {

RunSpec by_range_spec(Time t_end) {
  RunSpec s = default_spec(t_end);
  s.rrm.dwell = sim::core::DwellRule{.shortest_us = 1000, .longest_us = 2000, .step_us = 500, .margin_m = 5000.0,
                                     .tau_e_s = 93.6e-6};
  s.rrm.geo.td_s = sim::to_seconds(2000);
  return s;
}

// A track on the face normal at the range range_m + rate_mps t.
TrackSpec radial(TrackId id, Time t_conf, double range_m, double rate_mps = 0.0) {
  TrackSpec t;
  t.id = id;
  t.t_conf = t_conf;
  t.range_m = range_m;
  const sim::geo::Site site = test_geo().site;
  const sim::Vec<3> u = sim::geo::rbe_to_enu(site, sim::geo::Rbe{1.0, 0.0, site.tilt_rad});
  for (int i = 0; i < 3; ++i) t.vel.v[i] = rate_mps * u.v[i];
  return t;
}

pl::LookRequest explicit_req(TrackId id, Time r, Time d, std::int8_t k = 0, Time latest = kNoTime) {
  return pl::LookRequest{.track = id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = r, .deadline_us = d, .k = k,
                         .latest_start_us = latest};
}

pl::LookRequest periodic_req(TrackId id, Time period, std::int8_t k = 0) {
  return pl::LookRequest{.track = id, .mode = pl::ReleaseMode::PERIODIC, .period_us = period, .k = k};
}

const auto kNoComplete = [](pl::L1Context&, const sim::LookOutcome&, const pl::JobView&) {};

// The whole antenna time from 0 to the end of the block, so that a job requested at 0 waits until then.
void block_until(RunSpec& s, Time t) {
  s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .block_us = t, .block_period_us = 1000000};
}

std::string text(const Row& r) {
  return r.token + " " + std::to_string(r.t) + " " + std::to_string(r.job) + " " + std::to_string(r.track) + " " +
         std::to_string(r.i1) + " " + std::to_string(r.i2) + " " + std::to_string(r.f1) + " " +
         (r.f2 ? std::to_string(*r.f2) : std::string("-")) + " " + r.reason + " " + r.tag;
}

std::vector<std::string> texts(const Harness& h) {
  std::vector<std::string> out;
  for (const Row& r : h.trace) out.push_back(text(r));
  return out;
}

}  // namespace

// ------------------------------------------------------------------------------------- creation of a look

TEST_CASE("Every dwell of a look lasts as long as the predicted range needs (EQ-06-092, EQ-08-001)",
          "[rrm][dwell_length]") {
  struct Case { double range_m; Time dwell_us; };
  for (const Case& w : {Case{20000.0, 1000}, Case{100000.0, 1000}, Case{130865.0, 1000}, Case{130867.0, 1500},
                        Case{205813.0, 1500}, Case{205815.0, 2000}, Case{280000.0, 2000}, Case{400000.0, 2000}}) {
    CAPTURE(w.range_m);
    RunSpec s = by_range_spec(100000);
    s.rrm.beam_switch_us = 200;
    s.tracks = {radial(1, 10000, w.range_m)};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 20000, 60000, 3)).status == AS::OK);
    };
    std::optional<pl::JobView> done;
    s.script.l1_complete = [&done](pl::L1Context&, const sim::LookOutcome&, const pl::JobView& j) { done = j; };
    Harness h(s);
    h.run();

    const Time cost = 3 * w.dwell_us + 200;
    const JobRecord& j = h.job(1);
    CHECK(j.dwell_us == w.dwell_us);
    CHECK(j.exec_us == cost);
    CHECK(j.start_us == 20000);
    CHECK(j.end_us == 20000 + cost);
    REQUIRE(done);
    CHECK(done->exec_us == cost);
    CHECK(done->end_us - done->start_us == cost);

    REQUIRE(h.dwells.size() == 3);
    for (int i = 0; i < 3; ++i) {
      const sim::core::DwellCommand& d = h.dwells[static_cast<std::size_t>(i)];
      CHECK(d.key.start_us == 20200 + i * w.dwell_us);
      CHECK(d.look_start_us == 20200);
      CHECK(d.dwell_us == w.dwell_us);
    }
    CHECK(h.pointing_dwells == std::vector<Time>{w.dwell_us});
    const pl::OccupancyUs o = h.rrm().occupancy(100000);
    CHECK(o.track_us == 3 * w.dwell_us);
    CHECK(o.sw_us == 200);

    const std::vector<Row> request = h.rows("JOB_REQUEST");
    REQUIRE(request.size() == 1);
    CHECK(request[0].f1 == static_cast<double>(w.dwell_us));
    REQUIRE(request[0].f2);
    CHECK(std::abs(*request[0].f2 - w.range_m) < 1e-6);
    const std::vector<Row> start = h.rows("LOOK_START");
    REQUIRE(start.size() == 1);
    CHECK(start[0].f1 == static_cast<double>(w.dwell_us));
    REQUIRE(h.look_cols.size() == 1);
    CHECK(h.look_cols[0].c.dwell_us == w.dwell_us);
  }
}

TEST_CASE("The range is predicted for the later of the effective release and the time of the request",
          "[rrm][dwell_length]") {
  struct Case { const char* what; double r0_m, rate_mps; Time now, release; std::optional<Time> s_prev; double range_m;
                Time dwell_us; };
  const std::vector<Case> cases = {
      {"a release ahead", 131000.0, -300.0, 0, 1000000, std::nullopt, 130700.0, 1000},
      {"a release at the request", 131000.0, -300.0, 0, 0, std::nullopt, 131000.0, 1500},
      {"a release in the past", 131000.0, -300.0, 500000, 0, std::nullopt, 130850.0, 1000},
      {"a release moved by the minimum spacing", 130850.0, 300.0, 0, 0, Time{0}, 130880.0, 1500},
  };
  for (const Case& w : cases) {
    CAPTURE(w.what);
    RunSpec s = by_range_spec(1200000);
    TrackSpec t = radial(1, w.now, w.r0_m, w.rate_mps);
    t.s_prev = w.s_prev;
    s.tracks = {t};
    const Time release = w.release;
    s.script.l1_confirmed = [release](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, release, 1100000, 2)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    Harness h(s);
    h.run();
    CHECK(h.job(1).dwell_us == w.dwell_us);
    CHECK(h.job(1).exec_us == 2 * w.dwell_us);
    CHECK(h.job(1).end_us - h.job(1).start_us == 2 * w.dwell_us);
    const std::vector<Row> request = h.rows("JOB_REQUEST");
    REQUIRE(request.size() == 1);
    REQUIRE(request[0].f2);
    CHECK(std::abs(*request[0].f2 - w.range_m) < 1e-6);
  }
}

TEST_CASE("A look requested in the callback of a finished look has the length for its own release",
          "[rrm][dwell_length]") {
  // The second periodic look is released one period after the first. At 300 m/s the target is at 130 830 m after
  // 0.1 s and at 131 100 m after 1 s.
  struct Case { Time period_us, dwell_us; };
  for (const Case& w : {Case{100000, 1000}, Case{1000000, 1500}}) {
    CAPTURE(w.period_us);
    RunSpec s = by_range_spec(w.period_us + 50000);
    TrackSpec t = radial(1, 0, 130800.0, 300.0);
    t.period_us = w.period_us;
    t.k = 2;
    s.tracks = {t};
    Harness h(s);
    h.run();
    REQUIRE(h.rrm().jobs().size() >= 2);
    CHECK(h.job(1).exec_us == 2000);
    CHECK(h.job(2).request_us == 2000);
    CHECK(h.job(2).release_us == w.period_us);
    CHECK(h.job(2).dwell_us == w.dwell_us);
    CHECK(h.job(2).exec_us == 2 * w.dwell_us);
    CHECK(h.job(2).end_us == w.period_us + 2 * w.dwell_us);
  }
}

TEST_CASE("A look keeps its length when it starts late", "[rrm][dwell_length]") {
  // Chosen for 130 870 m. The antenna is reserved until 0.3 s, when the target is 90 m closer.
  RunSpec s = by_range_spec(400000);
  block_until(s, 300000);
  s.tracks = {radial(1, 0, 130870.0, -300.0)};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.request_look(explicit_req(v.id, 0, 900000, 2)).status == AS::OK);
  };
  s.script.l1_complete = kNoComplete;
  Harness h(s);
  h.run();
  CHECK(h.job(1).start_us == 300000);
  CHECK(h.job(1).dwell_us == 1500);
  CHECK(h.job(1).end_us == 303000);
}

TEST_CASE("INIT and CONFIRM looks have the length for their own range (EQ-08-030)", "[rrm][dwell_length]") {
  struct Case { double r0_m, rate_mps; Time init_us, confirm_us; };
  for (const Case& w : {Case{130850.0, 300.0, 1000, 1500}, Case{130880.0, -300.0, 1500, 1000},
                        Case{250000.0, 0.0, 2000, 2000}}) {
    CAPTURE(w.r0_m);
    RunSpec s = by_range_spec(400000);
    s.rrm.init_dwells = 2;
    s.rrm.beam_switch_us = 100;
    TrackSpec t = radial(1, 0, w.r0_m, w.rate_mps);
    t.init_track = true;
    t.host_looks = 2;
    s.tracks = {t};
    s.script.l1_confirmed = [](pl::L1Context&, const sim::TrackView&) {};
    Harness h(s);
    h.run();
    REQUIRE(h.rrm().jobs().size() == 2);
    const JobRecord& init = h.job(1);
    const JobRecord& confirm = h.job(2);
    REQUIRE(init.kind == pl::JobKind::INIT);
    REQUIRE(confirm.kind == pl::JobKind::CONFIRM);
    CHECK(init.dwell_us == w.init_us);
    CHECK(init.exec_us == 2 * w.init_us + 100);
    CHECK(init.end_us == init.start_us + init.exec_us);
    CHECK(confirm.release_us == 100000);
    CHECK(confirm.dwell_us == w.confirm_us);
    CHECK(confirm.exec_us == 2 * w.confirm_us + 100);
    CHECK(confirm.end_us == confirm.start_us + confirm.exec_us);
    CHECK(h.host().radar().host_look_us() == 4100);   // the bound: two dwells of 2 ms and the switch
  }
}

TEST_CASE("Search looks and runs with one length use the shortest dwell without a prediction", "[rrm][dwell_length]") {
  {
    RunSpec s = by_range_spec(100000);
    s.rrm.beam_switch_us = 100;
    s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 50000, .dwells_per_frame = 2, .phase_us = 0};
    REQUIRE_FALSE(rrm::check_config(s.rrm).has_value());
    CHECK(rrm::rho_search(s.rrm) == Catch::Approx(2.0 * 1100.0 / 50000.0).epsilon(1e-15));
    Harness h(s);
    h.run();
    const std::vector<Row> request = h.rows("JOB_REQUEST");
    REQUIRE(request.size() >= 4);
    for (const Row& r : request) {
      CHECK(r.tag == "SEARCH");
      CHECK(r.f1 == 1000.0);
      CHECK_FALSE(r.f2);
      CHECK(h.job(r.job).exec_us == 1100);
    }
  }
  {
    RunSpec s = default_spec(100000);   // one length of 1 ms
    s.tracks = {radial(1, 0, 250000.0)};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 0, 50000, 3)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    Harness h(s);
    h.run();
    CHECK(h.job(1).dwell_us == 1000);
    CHECK(h.job(1).exec_us == 3000);
    const std::vector<Row> request = h.rows("JOB_REQUEST");
    REQUIRE(request.size() == 1);
    CHECK(request[0].f1 == 1000.0);
    CHECK_FALSE(request[0].f2);
  }
}

TEST_CASE("A look without a usable prediction has the longest dwells", "[rrm][dwell_length]") {
  RunSpec s = by_range_spec(100000);
  s.rrm.beam_switch_us = 100;
  TrackSpec bad = radial(2, 0, 50000.0);
  bad.vel.v[0] = std::numeric_limits<double>::quiet_NaN();
  s.tracks = {radial(1, 0, 50000.0), bad};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {   // released after the end of the run
    REQUIRE(ctx.request_look(explicit_req(v.id, 500000, 600000, 2)).status == AS::OK);
  };
  Harness h(s);
  const rrm::LookCost lost = h.rrm().look_cost(pl::JobKind::TRACK, 99, 0, 2, 0);   // no such track
  CHECK(lost.dwell_us == 2000);
  CHECK(lost.exec_us == 4100);
  CHECK_FALSE(lost.range_m);
  h.run();
  const std::vector<Row> request = h.rows("JOB_REQUEST");
  REQUIRE(request.size() == 2);
  CHECK(request[0].track == 1);
  CHECK(request[0].f1 == 1000.0);
  CHECK(request[0].f2);
  CHECK(request[1].track == 2);
  CHECK(request[1].f1 == 2000.0);
  CHECK_FALSE(request[1].f2);
  CHECK(h.job(2).exec_us == 4100);
}

// ------------------------------------------------------------------------------------- updates of a waiting look

namespace {
struct Step {
  const char* what;
  pl::PendingUpdate upd;
  Time release_us, dwell_us;
  int k;
  std::optional<double> range_m;   // the range of a new choice
};

// The track closes with 300 m/s from 130 900 m. The look waits behind a block until 0.3 s and is changed at 0.2 s,
// when the target is at 130 840 m, where 1 ms is enough.
std::vector<Step> steps() {
  return {
      {"nothing", {}, 0, 1500, 2, std::nullopt},
      {"the deadline", {.deadline_us = 900000}, 0, 1500, 2, std::nullopt},
      {"the latest start", {.latest_start_us = 500000}, 0, 1500, 2, std::nullopt},
      {"the count", {.k = std::int8_t{3}}, 0, 1500, 3, std::nullopt},
      {"the same release", {.release_us = 0}, 0, 1500, 3, std::nullopt},
      {"a later release", {.release_us = 250000}, 250000, 1000, 3, 130825.0},
      {"a release in the past", {.release_us = 0}, 0, 1000, 3, 130840.0},
      {"the count again", {.k = std::int8_t{5}}, 0, 1000, 5, std::nullopt},
      {"the release and the count", {.release_us = 260000, .k = std::int8_t{4}}, 260000, 1000, 4, 130822.0},
  };
}

RunSpec update_spec() {
  RunSpec s = by_range_spec(400000);
  s.rrm.beam_switch_us = 100;
  block_until(s, 300000);
  s.tracks = {radial(1, 0, 130900.0, -300.0)};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.request_look(explicit_req(v.id, 0, 1000000, 2)).status == AS::OK);
    REQUIRE(ctx.set_timer(200000, 1) == AS::OK);
  };
  s.script.l1_complete = kNoComplete;
  return s;
}
}  // namespace

TEST_CASE("An update repeats the choice of the length only with a new effective release", "[rrm][dwell_length]") {
  RunSpec s = update_spec();
  s.script.l1_timer = [](pl::L1Context& ctx, std::uint64_t) {
    REQUIRE(ctx.job(1)->exec_us == 3100);
    for (const Step& w : steps()) {
      CAPTURE(w.what);
      REQUIRE(ctx.update_pending(1, w.upd) == AS::OK);
      const pl::JobView j = ctx.job(1).value();
      CHECK(j.release_us == w.release_us);
      CHECK(j.k == w.k);
      CHECK(j.exec_us == w.k * w.dwell_us + 100);
      // EQ-08-039: the search share and the cost of the waiting look over its requested window
      const double window = static_cast<double>(j.deadline_us - j.release_req_us);
      CHECK(ctx.timeline().nominal_utilization() ==
            Catch::Approx(0.3 + static_cast<double>(j.exec_us) / window).epsilon(1e-14));
    }
  };
  Harness h(s);
  h.run();
  const std::vector<Row> update = h.rows("JOB_UPDATE");
  const std::vector<Step> want = steps();
  REQUIRE(update.size() == want.size());
  for (std::size_t i = 0; i < want.size(); ++i) {
    CAPTURE(want[i].what);
    CHECK(update[i].f1 == static_cast<double>(want[i].dwell_us));
    REQUIRE(update[i].f2.has_value() == want[i].range_m.has_value());
    if (want[i].range_m) CHECK(std::abs(*update[i].f2 - *want[i].range_m) < 1e-6);
  }
  // The look then runs with the last values.
  CHECK(h.job(1).start_us == 300000);
  CHECK(h.job(1).end_us == 304100);
  REQUIRE(h.dwells.size() == 4);
  CHECK(h.dwells[3].key.start_us == 303100);
}

TEST_CASE("Moving a waiting look across a range step changes the dwell used at dispatch", "[rrm][dwell_length]") {
  // At 0.2 s the target is still at 130 880 m. Only the prediction for the new release at 0.25 s
  // reaches 130 855 m, just inside the 130 865.9 m limit. A deadline edit keeps that choice.
  RunSpec s = update_spec();
  s.tracks = {radial(1, 0, 130980.0, -500.0)};
  s.script.l1_timer = [](pl::L1Context& ctx, std::uint64_t) {
    REQUIRE(ctx.job(1)->exec_us == 3100);
    REQUIRE(ctx.update_pending(1, {.release_us = 250000}) == AS::OK);
    CHECK(ctx.job(1)->exec_us == 2100);
    REQUIRE(ctx.update_pending(1, {.deadline_us = 900000}) == AS::OK);
  };
  Harness h(s);
  h.run();
  const auto request = h.rows("JOB_REQUEST");
  REQUIRE(request.size() == 1);
  CHECK(request[0].f1 == 1500.0);
  const auto updates = h.rows("JOB_UPDATE");
  REQUIRE(updates.size() == 2);
  CHECK(updates[0].job == request[0].job);
  CHECK(updates[0].i1 == 250000);
  CHECK(updates[0].f1 == 1000.0);
  REQUIRE(updates[0].f2);
  CHECK(std::abs(*updates[0].f2 - 130855.0) < 1e-6);
  CHECK(updates[1].f1 == 1000.0);
  CHECK_FALSE(updates[1].f2);
  const auto start = h.rows("LOOK_START");
  REQUIRE(start.size() == 1);
  CHECK(start[0].job == request[0].job);
  CHECK(start[0].f1 == 1000.0);
  REQUIRE(h.dwells.size() == 2);
  CHECK(h.dwells[0].key.start_us == 300100);
  CHECK(h.dwells[1].key.start_us == 301100);
  CHECK(h.job(1).end_us == 302100);
  REQUIRE(h.look_cols.size() == 1);
  CHECK(h.look_cols[0].c.dwell_us == 1000);
}

TEST_CASE("Two release edits, a replacement and a first request get the same prediction and cost",
          "[rrm][dwell_length]") {
  // At 0.2 s the target has closed from 130 900 to 130 840 m. Each fresh choice for release 0 uses
  // that range. Only the untouched job keeps 1 500 us per dwell. All four looks start at 0.3 s.
  enum class Action { Keep, Edit, Replace, First };
  for (const Action action : {Action::Keep, Action::Edit, Action::Replace, Action::First}) {
    CAPTURE(action);
    RunSpec s = update_spec();
    if (action == Action::First) {
      s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView&) {
        REQUIRE(ctx.set_timer(200000, 1) == AS::OK);
      };
    }
    s.script.l1_timer = [action](pl::L1Context& ctx, std::uint64_t) {
      REQUIRE(ctx.now() == 200000);
      if (action != Action::First) REQUIRE(ctx.job(1)->exec_us == 3100);
      if (action == Action::Edit) {
        REQUIRE(ctx.update_pending(1, {.release_us = 250000}) == AS::OK);
        REQUIRE(ctx.update_pending(1, {.release_us = 0}) == AS::OK);
      } else if (action == Action::Replace || action == Action::First) {
        if (action == Action::Replace) REQUIRE(ctx.cancel_pending(1) == AS::OK);
        REQUIRE(ctx.request_look(explicit_req(1, 0, 1000000, 2)).status == AS::OK);
      }
    };
    Harness h(s);
    h.run();
    const bool keep = action == Action::Keep;
    const bool edit = action == Action::Edit;
    const bool replace = action == Action::Replace;
    REQUIRE(h.count("JOB_REQUEST") == (replace ? 2u : 1u));
    REQUIRE(h.count("JOB_CANCEL") == (replace ? 1u : 0u));
    REQUIRE(h.count("JOB_UPDATE") == (edit ? 2u : 0u));
    if (replace) CHECK(h.job(1).state == JS::CANCELLED);
    const auto choices = h.rows(edit ? "JOB_UPDATE" : "JOB_REQUEST");
    const Row& last = choices.back();
    CHECK(last.t == (keep ? 0 : 200000));
    REQUIRE(last.f2);
    CHECK(std::abs(*last.f2 - (keep ? 130900.0 : 130840.0)) < 1e-6);
    REQUIRE(h.count("LOOK_START") == 1);
    const JobRecord& j = h.job(last.job);
    CHECK(j.release_us == 0);
    CHECK(j.k == 2);
    CHECK(j.dwell_us == (keep ? 1500 : 1000));
    CHECK(j.exec_us == (keep ? 3100 : 2100));
    CHECK(j.start_us == 300000);
    CHECK(j.end_us == (keep ? 303100 : 302100));
  }
}

TEST_CASE("An update that the minimum spacing moves to the same release keeps the length", "[rrm][dwell_length]") {
  // Last look at 0.15 s, so no release before 0.25 s, where the target is at 130 870 m. At 0.28 s it is at 130 861 m.
  RunSpec s = by_range_spec(400000);
  block_until(s, 300000);
  TrackSpec t = radial(1, 160000, 130945.0, -300.0);
  t.s_prev = 150000;
  s.tracks = {t};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.request_look(explicit_req(v.id, 0, 900000, 2)).status == AS::OK);
    REQUIRE(ctx.set_timer(120000, 1) == AS::OK);
  };
  s.script.l1_complete = kNoComplete;
  s.script.l1_timer = [](pl::L1Context& ctx, std::uint64_t) {
    REQUIRE(ctx.job(1)->release_us == 250000);
    REQUIRE(ctx.job(1)->exec_us == 3000);
    REQUIRE(ctx.update_pending(1, pl::PendingUpdate{.release_us = 100000}) == AS::OK);
    CHECK(ctx.job(1)->release_req_us == 100000);
    CHECK(ctx.job(1)->release_us == 250000);
    CHECK(ctx.job(1)->exec_us == 3000);
  };
  Harness h(s);
  h.run();
  const std::vector<Row> update = h.rows("JOB_UPDATE");
  REQUIRE(update.size() == 1);
  CHECK(update[0].f1 == 1500.0);
  CHECK_FALSE(update[0].f2);
  CHECK(h.job(1).end_us == 303000);
}

// ------------------------------------------------------------------------------------- plug-in API

TEST_CASE("RadarView gives the lengths of the rule (8.6.4)", "[rrm][dwell_length]") {
  RunSpec s = by_range_spec(100000);
  s.rrm.init_dwells = 3;
  s.rrm.beam_switch_us = 250;
  Harness h(s);
  const pl::RadarView& r = h.host().radar();
  CHECK(r.dwell_us() == 1000);
  CHECK(r.dwell_max_us() == 2000);
  CHECK(r.dwell_us_at(100000.0) == 1000);
  CHECK(r.dwell_us_at(150000.0) == 1500);
  CHECK(r.dwell_us_at(250000.0) == 2000);
  CHECK(r.dwell_us_at(std::numeric_limits<double>::quiet_NaN()) == 2000);
  CHECK(r.host_look_us() == 6250);

  RunSpec one = default_spec(100000);
  one.rrm.init_dwells = 3;
  one.rrm.beam_switch_us = 250;
  Harness h1(one);
  const pl::RadarView& r1 = h1.host().radar();
  CHECK(r1.dwell_us() == 1000);
  CHECK(r1.dwell_max_us() == 1000);
  CHECK(r1.dwell_us_at(250000.0) == 1000);
  CHECK(r1.host_look_us() == 3250);
}

namespace {
// Two tracks with periodic looks. Every request is made by ask.
RunSpec preview_spec(const std::function<void(pl::L1Context&, const pl::LookRequest&)>& ask) {
  RunSpec s = by_range_spec(700000);
  s.rrm.beam_switch_us = 100;
  TrackSpec near = radial(1, 0, 130800.0, 300.0);
  near.k_decl = 2;
  TrackSpec far = radial(2, 500, 205850.0, -400.0);
  far.s_prev = 0;
  s.tracks = {near, far};
  s.script.l1_confirmed = [ask](pl::L1Context& ctx, const sim::TrackView& v) {
    if (v.id == 1) ask(ctx, periodic_req(1, 150000));
    else ask(ctx, explicit_req(2, 0, 200000, 3));   // moved to 0.1 s by the minimum spacing
  };
  s.script.l1_complete = [ask](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    ask(ctx, periodic_req(o.track_id, 150000, o.track_id == 1 ? std::int8_t{0} : std::int8_t{3}));
  };
  return s;
}
}  // namespace

TEST_CASE("preview gives what request_look then does and leaves no trace (8.6.4)", "[rrm][dwell_length]") {
  std::size_t requests = 0;
  std::vector<Time> lengths;
  Harness with(preview_spec([&](pl::L1Context& ctx, const pl::LookRequest& q) {
    const pl::LookPreview p = ctx.preview(q);
    const pl::LookPreview again = ctx.preview(q);
    const pl::RequestResult r = ctx.request_look(q);
    REQUIRE(r.status == AS::OK);
    REQUIRE(p.status == AS::OK);
    const pl::JobView j = ctx.job(r.job).value();
    CHECK(p.release_us == j.release_us);
    CHECK(p.k == j.k);
    CHECK(p.exec_us == j.exec_us);
    CHECK(p.exec_us == p.k * p.dwell_us + 100);
    CHECK(again.release_us == p.release_us);
    CHECK(again.dwell_us == p.dwell_us);
    lengths.push_back(p.dwell_us);
    ++requests;
  }));
  with.run();
  REQUIRE(requests == with.rrm().jobs().size());
  CHECK(requests >= 8);
  // Both sides of a step occur: track 1 leaves 130 866 m at 0.22 s, track 2 enters 205 814 m at 0.09 s.
  CHECK(std::count(lengths.begin(), lengths.end(), Time{1000}) >= 2);
  CHECK(std::count(lengths.begin(), lengths.end(), Time{1500}) >= 2);

  Harness without(preview_spec([](pl::L1Context& ctx, const pl::LookRequest& q) {
    REQUIRE(ctx.request_look(q).status == AS::OK);
  }));
  without.run();
  CHECK(texts(with) == texts(without));
}

TEST_CASE("preview returns the status of the first failing check without an error record (8.6a.1)",
          "[rrm][dwell_length]") {
  RunSpec s = by_range_spec(300000);   // STRICT: a refused request_look would stop the run
  s.host.may_change = 0;               // K not permitted
  s.tracks = {radial(1, 1000, 150000.0)};
  std::vector<std::pair<std::string, AS>> got;
  s.script.l1_confirmed = [&got](pl::L1Context& ctx, const sim::TrackView&) {
    auto ask = [&](std::string what, const pl::LookRequest& q) {
      const pl::LookPreview p = ctx.preview(q);
      got.emplace_back(std::move(what), p.status);
      if (p.status != AS::OK) {
        CHECK(p.release_us == kNoTime);
        CHECK(p.k == 0);
        CHECK(p.dwell_us == 0);
        CHECK(p.exec_us == 0);
      }
    };
    ask("invisible track, bad k", explicit_req(9, 0, 1000, 9));
    ask("k = 7 and r > d", explicit_req(1, 5000, 1000, 7));
    ask("k not permitted and r > d", explicit_req(1, 5000, 1000, 3));
    ask("r > d", explicit_req(1, 5000, 1000));
    ask("T < T_min", periodic_req(1, 99999));
    ask("latest_start before the release", explicit_req(1, 5000, 9000, 0, 4999));
    ask("valid", explicit_req(1, 5000, 9000, 0, 5000));
    ask("valid again", explicit_req(1, 5000, 9000, 0, 5000));   // no job came from the first one
    REQUIRE(ctx.request_look(explicit_req(1, 5000, 9000)).status == AS::OK);
    ask("a look waits", explicit_req(1, 5000, 9000));
  };
  s.script.l1_complete = kNoComplete;
  Harness h(s);
  h.run();
  const std::vector<std::pair<std::string, AS>> want = {
      {"invisible track, bad k", AS::ERR_NO_TRACK},
      {"k = 7 and r > d", AS::ERR_OUT_OF_RANGE},
      {"k not permitted and r > d", AS::ERR_NOT_PERMITTED},
      {"r > d", AS::ERR_OUT_OF_RANGE},
      {"T < T_min", AS::ERR_OUT_OF_RANGE},
      {"latest_start before the release", AS::ERR_OUT_OF_RANGE},
      {"valid", AS::OK},
      {"valid again", AS::OK},
      {"a look waits", AS::ERR_PENDING_EXISTS}};
  CHECK(got == want);
  CHECK(h.count("PLUGIN_ERROR") == 0);
  CHECK(h.count("JOB_REQUEST") == 1);
}

TEST_CASE("preview_update gives what update_pending then does (8.6.4)", "[rrm][dwell_length]") {
  RunSpec s = update_spec();
  s.script.l1_timer = [](pl::L1Context& ctx, std::uint64_t) {
    for (const Step& w : steps()) {
      CAPTURE(w.what);
      const pl::JobView before = ctx.job(1).value();
      const pl::LookPreview p = ctx.preview_update(1, w.upd);
      REQUIRE(p.status == AS::OK);
      CHECK(ctx.job(1)->exec_us == before.exec_us);
      CHECK(ctx.job(1)->version == before.version);
      CHECK(p.release_us == w.release_us);
      CHECK(p.k == w.k);
      CHECK(p.dwell_us == w.dwell_us);
      REQUIRE(ctx.update_pending(1, w.upd) == AS::OK);
      CHECK(p.release_us == ctx.job(1)->release_us);
      CHECK(p.k == ctx.job(1)->k);
      CHECK(p.exec_us == ctx.job(1)->exec_us);
    }
  };
  Harness h(s);
  h.run();
  CHECK(h.count("JOB_UPDATE") == steps().size());
}

TEST_CASE("preview_update names the state of the job (8.6a.1)", "[rrm][dwell_length]") {
  // Job 1: INIT look of track 3. Job 2: look of track 1, running at 0.05 s, when track 2 is confirmed.
  RunSpec s = by_range_spec(400000);
  s.host.may_change = 0;   // K not permitted
  TrackSpec host_track = radial(3, 0, 60000.0);
  host_track.init_track = true;
  s.tracks = {host_track, radial(1, 48000, 150000.0), radial(2, 50000, 150000.0)};
  std::vector<std::pair<std::string, AS>> got;
  auto ask = [&got](pl::L1Context& ctx, std::string what, JobId job, const pl::PendingUpdate& u = {}) {
    got.emplace_back(std::move(what), ctx.preview_update(job, u).status);
  };
  s.script.l1_confirmed = [&ask](pl::L1Context& ctx, const sim::TrackView& v) {
    if (v.id == 1) {
      ask(ctx, "no such job", 99);
      ask(ctx, "the look of the host", 1);
      REQUIRE(ctx.request_look(explicit_req(1, 49000, 200000)).job == 2);
      ask(ctx, "waiting", 2);
      ask(ctx, "r > d", 2, {.release_us = 300000});
      ask(ctx, "k not permitted", 2, {.k = std::int8_t{3}});
    } else if (v.id == 2) {
      ask(ctx, "running", 2);
    }
  };
  s.script.l1_complete = [&ask](pl::L1Context& ctx, const sim::LookOutcome&, const pl::JobView& j) {
    if (j.id != 2) return;
    ask(ctx, "finished", 2);
    const pl::RequestResult next = ctx.request_look(explicit_req(1, 200000, 300000));
    REQUIRE(next.status == AS::OK);
    ask(ctx, "finished, the next one waits", 2);
    ask(ctx, "the next one", next.job);
  };
  Harness h(s);
  h.run();
  const std::vector<std::pair<std::string, AS>> want = {
      {"no such job", AS::ERR_NO_PENDING},      {"the look of the host", AS::ERR_NO_TRACK},
      {"waiting", AS::OK},                      {"r > d", AS::ERR_OUT_OF_RANGE},
      {"k not permitted", AS::ERR_NOT_PERMITTED}, {"running", AS::ERR_ALREADY_STARTED},
      {"finished", AS::ERR_NO_PENDING},         {"finished, the next one waits", AS::ERR_NO_PENDING},
      {"the next one", AS::OK}};
  CHECK(got == want);
  CHECK(h.count("PLUGIN_ERROR") == 0);
}

TEST_CASE("policy interface: the previews need the L1 role", "[rrm][policy][dwell_length]") {
  for (const pl::Layer role : {pl::Layer::L1, pl::Layer::L3}) {
    CAPTURE(static_cast<int>(role));
    RunSpec s = by_range_spec(300000);
    s.plugins = {"ALG-EXT-TU-v1"};
    if (role != pl::Layer::L1) s.plugins.insert(s.plugins.begin(), "ALG-EXT-TL1-v1");
    s.tracks = {radial(1, 0, 150000.0)};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 200000, 250000)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    s.script.pol.layers = static_cast<pl::LayerMask>(role);
    int calls = 0;
    s.script.pol.confirmed = [&calls, role](pl::PolicyContext& ctx, const sim::TrackView& v) {
      ++calls;
      const pl::LookRequest q = explicit_req(v.id, 200000, 250000, 2);
      if (role == pl::Layer::L3) {
        CHECK(ctx.preview(q).status == AS::ERR_FORBIDDEN_FOR_LAYER);
        CHECK(ctx.preview_update(1, {}).status == AS::ERR_FORBIDDEN_FOR_LAYER);
        return;
      }
      const pl::LookPreview p = ctx.preview(q);
      REQUIRE(p.status == AS::OK);
      CHECK(p.dwell_us == 1500);
      CHECK(p.exec_us == 3000);
      REQUIRE(ctx.request_look(q).job == 1);
      const pl::LookPreview u = ctx.preview_update(1, {.k = std::int8_t{4}});
      REQUIRE(u.status == AS::OK);
      CHECK(u.exec_us == 6000);
      CHECK(ctx.job(1)->exec_us == 3000);
    };
    Harness h(s);
    h.run();
    CHECK(calls == 1);
    CHECK(h.count("PLUGIN_ERROR") == 0);
  }
}

TEST_CASE("A gap between reserved blocks holds a look only if the look with its own length fits", "[rrm][dwell_length]") {
  // Blocks of 1 ms every 2 ms leave gaps of 1 ms, every 3 ms gaps of 2 ms. One dwell takes 1 ms at 100 km and 1.5 ms
  // at 150 km.
  struct Case {
    double range_m;
    Time block_period_us;
    Time end_us;   // of the look; kNoTime: the look never starts
  };
  for (const Case& c : {Case{100000.0, 2000, 2000}, Case{150000.0, 2000, kNoTime}, Case{150000.0, 3000, 2500}}) {
    INFO("range " << c.range_m << " m, block period " << c.block_period_us << " us");
    RunSpec s = by_range_spec(50000);
    s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .block_us = 1000, .block_period_us = c.block_period_us};
    s.tracks = {radial(1, 0, c.range_m)};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.request_look(explicit_req(v.id, 0, 40000, 1)).status == AS::OK);
    };
    s.script.l1_complete = kNoComplete;
    Harness h(s);
    h.run();
    CHECK(h.count("LOOK_START") == (c.end_us == kNoTime ? 0u : 1u));
    CHECK(h.job(1).end_us == c.end_us);
  }
}

TEST_CASE("The interface functions of version 1.1 have default answers", "[rrm][plugin][dwell_length]") {
  // Both fakes override the functions of version 1.0 only.
  const l1test::FakeRadar radar;
  REQUIRE(radar.dwell_us() == 1000);
  CHECK(radar.dwell_max_us() == 1000);
  CHECK(radar.dwell_us_at(400000.0) == 1000);
  const l1test::FakeL1 ctx;
  for (const pl::LookPreview& p : {ctx.preview(explicit_req(1, 0, 10000)), ctx.preview_update(1, {})}) {
    CHECK(p.status == AS::ERR_NOT_PERMITTED);
    CHECK(p.release_us == kNoTime);
    CHECK(p.k == 0);
    CHECK(p.dwell_us == 0);
    CHECK(p.exec_us == 0);
  }
}
