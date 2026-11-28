// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include "control/policy_name.hpp"
#include "harness.hpp"

TEST_CASE("A policy subscriber receives the TRACK job that expired while the beam was busy", "[rrm][policy]") {
  using namespace rrmtest;
  RunSpec s = default_spec(10'000);
  s.plugins = {"ALG-EXT-TU-v1"};
  s.tracks = {{.id = 1}, {.id = 2}};
  s.script.pol.events = pl::PolicyEvent::TRACK_CONFIRMED | pl::PolicyEvent::JOB_DISCARDED;
  s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& track) {
    const auto job = ctx.request_look({.track = track.id, .mode = pl::ReleaseMode::EXPLICIT,
                                       .release_us = 0, .deadline_us = 5000, .latest_start_us = 0});
    REQUIRE(job.status == pl::ApiStatus::OK);
  };
  std::vector<pl::JobView> discarded;
  s.script.pol.discarded = [&](pl::PolicyContext& ctx, const pl::JobView& job) {
    CHECK(ctx.now() == 1);
    CHECK(job.kind == pl::JobKind::TRACK);
    CHECK(job.state == pl::JobState::DISCARDED);
    discarded.push_back(job);
  };
  Harness h(s);
  h.run();
  REQUIRE(discarded.size() == 1);
  const auto rows = h.rows("JOB_DISCARD");
  REQUIRE(rows.size() == 1);
  CHECK(discarded.front().id == rows.front().job);
  CHECK(discarded.front().track == rows.front().track);
}

TEST_CASE("Policy names distinguish equal labels from shared role ownership", "[rrm][policy]") {
  using sim::control::PolicyOwnerName;
  using sim::control::compose_policy_name;
  const PolicyOwnerName x{"ALG-X-v1", "X", true};
  const PolicyOwnerName legacy_x{"ALG-X-v1", "X"};
  const PolicyOwnerName y{"ALG-Y-v1", "Y"};
  const PolicyOwnerName alias{"ALG-Y-v1", "X"};
  CHECK(compose_policy_name({x, {}, x}) == "X+EDF");
  CHECK(compose_policy_name({x, y, x}) == "X+Y");
  CHECK(compose_policy_name({x, alias, x}) == "X+X");
  CHECK(compose_policy_name({legacy_x, y, legacy_x}) == "X+Y+X");
}
