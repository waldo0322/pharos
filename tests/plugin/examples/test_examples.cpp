// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include "unit/rrm/harness.hpp"

extern const sim::plugin::detail::Registration sim_reg_demo_l1;
extern const sim::plugin::detail::Registration sim_reg_demo_l3;

TEST_CASE("Two-rate requests follow confirmations, misses, and detections", "[guide-l1]") {
  using namespace rrmtest;
  RunSpec spec = default_spec(3'000'000);
  spec.plugins = {"ALG-EXT-DEMO-L1-v1"};
  spec.tracks = {{.id = 1}};
  // The first look misses. The reserved block delays the next job past its deadline.
  spec.miss_jobs = {1};
  spec.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 950'000,
                     .block_us = 400'000, .block_period_us = 5'000'000};
  spec.delete_at_look_end[3] = sim::EndReason::COVERAGE_EXIT;
  const pl::detail::Registration* table[] = {&sim_reg_demo_l1};
  Harness h(std::move(spec), table);
  h.run();

  REQUIRE(h.count("JOB_REQUEST") == 3);
  CHECK(h.job(1).mode == pl::ReleaseMode::PERIODIC);
  CHECK(h.job(1).period_us == 1'000'000);
  CHECK(h.job(2).period_us == 250'000);
  CHECK(h.job(2).state == pl::JobState::DONE);
  CHECK(h.job(2).deadline_us == 1'250'000);
  CHECK(h.job(2).start_us == 1'350'000);
  CHECK(h.job(3).request_us == h.job(2).end_us);
  CHECK(h.job(3).period_us == 1'000'000);
  CHECK(h.job(3).start_us == 1'450'000);
  CHECK(h.count("TRACK_DELETE") == 1);
}

// The case that the policy guide shows for known start times.
TEST_CASE("A miss shortens the next period", "[guide-l1]") {
  using namespace rrmtest;
  RunSpec s = default_spec(1'500'000);
  s.plugins = {"ALG-EXT-DEMO-L1-v1"};
  s.tracks = {{.id = 1}};
  s.miss_jobs = {1};
  const pl::detail::Registration* table[] = {&sim_reg_demo_l1};
  Harness h(s, table);
  h.run();
  REQUIRE(h.count("LOOK_START") == 3);
  CHECK(h.job(1).start_us == 0);
  CHECK(h.job(2).start_us == 1'000'000);
  CHECK(h.job(2).deadline_us == 1'250'000);
  CHECK(h.job(3).start_us == 1'250'000);
}

TEST_CASE("The admission cap releases a place when a track ends", "[guide-l3]") {
  using namespace rrmtest;
  RunSpec spec = default_spec(300);
  spec.plugins.push_back("ALG-EXT-DEMO-L3-v1");
  for (TrackId id = 1; id <= 61; ++id) spec.tracks.push_back({.id = id, .t_conf = id});
  spec.tm_ticks[100] = {{1, sim::EndReason::COVERAGE_EXIT}};
  spec.tracks.push_back({.id = 62, .t_conf = 200});
  std::vector<TrackId> admitted;
  spec.script.l1_confirmed = [&](pl::L1Context&, const sim::TrackView& track) { admitted.push_back(track.id); };
  const pl::detail::Registration* table[] = {registration("ALG-EXT-TL1-v1"), &sim_reg_demo_l3};
  Harness h(std::move(spec), table);
  h.run();

  const auto rejected = h.rows("TRACK_REJECT");
  REQUIRE(rejected.size() == 1);
  CHECK(rejected.front().track == 61);
  REQUIRE(admitted.size() == 61);
  for (TrackId id = 1; id <= 60; ++id) CHECK(admitted[id - 1] == id);
  CHECK(admitted.back() == 62);
}
