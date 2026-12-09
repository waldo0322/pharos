// SPDX-License-Identifier: MIT
// CH08 8.16.2 decision-overhead and counter vectors: TV-RRM-005 (three variants), TV-RRM-016 (stops split at reserved
// blocks), TV-RRM-026 (two reports in one call), TV-RRM-028 (finalize counters).
#include <catch2/catch_test_macros.hpp>

#include <utility>
#include <vector>

#include "harness.hpp"

using namespace rrmtest;
using DV = sim::control::rrm::DecisionOverheadVariant;

namespace {

// 8.16.1 harness: the test L1 reports its decision kinds at every completion hook, then requests PERIODIC (T, k).
RunSpec reporting_spec(DV v, int k2, std::vector<pl::DecisionKindDecl> kinds) {
  RunSpec s = default_spec(300000);
  s.rrm.decision_overhead = v;
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000, .k = 1}, {.id = 2, .t_conf = 0, .period_us = 250000, .k = k2}};
  s.script.l1_decisions = std::move(kinds);
  const std::size_t n = s.script.l1_decisions.size();
  s.script.l1_complete = [n](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    for (std::size_t i = 0; i < n; ++i)
      REQUIRE(ctx.report_decision(static_cast<pl::DecisionKindId>(i)) == pl::ApiStatus::OK);
    if (!o.deleted) harness_l1_request(ctx, o.track_id);
  };
  return s;
}

std::vector<std::pair<Time, Time>> stops(Harness& h) {
  std::vector<std::pair<Time, Time>> v;
  for (const pl::StopRecord& s : h.rrm().stops()) v.emplace_back(s.start_us, s.end_us);
  return v;
}

using Stops = std::vector<std::pair<Time, Time>>;

}  // namespace

TEST_CASE("TV-RRM-005 decision overhead, three variants (WCET 12 000 us)", "[rrm][tv]") {
  struct Case { DV v; Time s2, s4; Stops stops; Time o_decl; };
  const std::vector<Case> cases = {
      {DV::ZERO, 1000, 251000, {}, 0},
      {DV::RESERVE_ONLY, 1000, 251000, {}, 48000},
      {DV::HOLD_DECLARED, 13000, 263000, {{1000, 13000}, {18000, 30000}, {251000, 263000}, {268000, 280000}}, 48000},
  };
  for (const Case& c : cases) {
    INFO("variant " << static_cast<int>(c.v));
    Harness h(reporting_spec(c.v, 5, {{"D", 12000}}));
    h.run();
    CHECK(h.job(1).track == 1);
    CHECK(h.job(1).start_us == 0);        // JobId 1, 3 (track 1) at 0 and 250 000 in all variants
    CHECK(h.job(3).track == 1);
    CHECK(h.job(3).start_us == 250000);
    CHECK(h.job(2).start_us == c.s2);
    CHECK(h.job(4).start_us == c.s4);
    CHECK(stops(h) == c.stops);
    CHECK(h.rrm().declared_overhead_us() == c.o_decl);
    CHECK(h.count("DECISION_REPORT") == 4);
    const sim::plugin::OccupancyUs o = h.rrm().occupancy(300000);
    CHECK(o.track_us + o.stop_decision_us + o.idle_us == 300000);   // EQ-08-038
  }
}

TEST_CASE("TV-RRM-016 decision stops split at reserved blocks", "[rrm][tv]") {
  RunSpec s = reporting_spec(DV::HOLD_DECLARED, 1, {{"D", 12000}});
  s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 5000, .block_us = 1000, .block_period_us = 100000};
  Harness h(s);
  h.run();
  CHECK(stops(h) == Stops{{1000, 5000}, {6000, 14000}, {15000, 27000}, {251000, 263000}, {264000, 276000}});
  CHECK(h.job(2).start_us == 14000);
  CHECK(h.job(4).start_us == 263000);
  std::vector<Time> blocks;
  for (const Row& r : h.rows("BLOCK_START")) blocks.push_back(r.t);
  CHECK(blocks == std::vector<Time>{5000, 105000, 205000});
  const sim::plugin::OccupancyUs o = h.rrm().occupancy(300000);
  CHECK(o.track_us + o.stop_decision_us + o.reserved_us + o.idle_us == 300000);
}

TEST_CASE("TV-RRM-026 two decision reports in one call (TEST-A 1 000, TEST-B 4 000)", "[rrm][tv][TST-RRM-025]") {
  struct Case { DV v; Time s2, s4; Stops stops; std::size_t stop_starts; };
  const std::vector<Case> cases = {
      {DV::HOLD_DECLARED, 6000, 256000, {{1000, 6000}, {11000, 16000}, {251000, 256000}, {261000, 266000}}, 4},
      {DV::RESERVE_ONLY, 1000, 251000, {}, 0},
  };
  for (const Case& c : cases) {
    INFO("variant " << static_cast<int>(c.v));
    Harness h(reporting_spec(c.v, 5, {{"TEST-A", 1000}, {"TEST-B", 4000}}));
    h.run();
    CHECK(h.job(1).start_us == 0);
    CHECK(h.job(3).start_us == 250000);
    CHECK(h.job(2).start_us == c.s2);
    CHECK(h.job(4).start_us == c.s4);
    CHECK(stops(h) == c.stops);
    CHECK(h.count("STOP_START") == c.stop_starts);
    CHECK(h.count("DECISION_REPORT") == 8);
    CHECK(h.rrm().declared_overhead_us() == 20000);
  }
}

TEST_CASE("TV-RRM-028 counters and finalize", "[rrm][tv][TST-RRM-025]") {
  RunSpec s = default_spec(300000);
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000, .k = 1}, {.id = 2, .t_conf = 0, .period_us = 250000, .k = 5}};
  s.script.l1_counters = {{"c0", true}, {"c1", false}};
  std::vector<Time> completions;
  s.script.l1_complete = [&completions](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    completions.push_back(o.t_end_us);
    REQUIRE(ctx.count(0, 1.0) == pl::ApiStatus::OK);
    harness_l1_request(ctx, o.track_id);
  };
  s.script.l1_finalize = [](pl::FinalizeContext& ctx) { REQUIRE(ctx.count(1, 2.5) == pl::ApiStatus::OK); };
  Harness h(s);
  h.run();
  CHECK(completions == std::vector<Time>{1000, 6000, 251000, 256000});
  const std::vector<Row> rows = h.rows("PLUGIN_COUNT");   // (plugin index, counter order)
  REQUIRE(rows.size() == 2);
  CHECK(rows[0].i1 == 0);
  CHECK(rows[0].tag == "c0");
  CHECK(rows[0].f1 == 4.0);
  CHECK(rows[1].i1 == 0);
  CHECK(rows[1].tag == "c1");
  CHECK(rows[1].f1 == 2.5);
  // the timeline/1 COUNT records of the normal end, same order (CH12 12.8.4)
  REQUIRE(h.counts.size() == 2);
  CHECK((h.counts[0].i1 == 0 && h.counts[0].tag == "c0" && h.counts[0].f1 == 4.0));
  CHECK((h.counts[1].i1 == 0 && h.counts[1].tag == "c1" && h.counts[1].f1 == 2.5));
  const std::span<const sim::core::PluginCounterValue> sums = h.host().counter_sums();
  REQUIRE(sums.size() == 2);
  CHECK((sums[0].plugin_index == 0 && sums[0].counter == 0 && sums[0].sum == 4.0));
  CHECK((sums[1].counter == 1 && sums[1].sum == 2.5));
  // An integer counter rejects a fraction; a non-finite value ends the run with E-NUM (8.6a.1).
  RunSpec s2 = default_spec(300000);
  s2.host.error_mode = ph::ErrorMode::LENIENT;
  s2.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000}};
  s2.script.l1_counters = {{"c0", true}};
  s2.script.l1_complete = [](pl::L1Context& ctx, const sim::LookOutcome&, const pl::JobView&) {
    CHECK(ctx.count(0, 0.5) == pl::ApiStatus::ERR_OUT_OF_RANGE);
    CHECK(ctx.count(1, 1.0) == pl::ApiStatus::ERR_OUT_OF_RANGE);   // undeclared counter
  };
  Harness h2(s2);
  h2.run();
  CHECK(h2.count("W-PLG") == 2);
}
