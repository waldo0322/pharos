// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "unit/rrm/harness.hpp"

extern const sim::plugin::detail::Registration sim_reg_ext_classfp;

TEST_CASE("CLASSFP and NP-EDF start three jobs in the expected order", "[extension-order][TST-SYS-011]") {
  using namespace rrmtest;
  const bool weighted = GENERATE(false, true);
  RunSpec spec = default_spec(5000);
  spec.tracks = {{.id = 1, .weight = 1.0}, {.id = 2, .weight = 10.0}};
  spec.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 200000, .dwells_per_frame = 1,
                     .phase_us = 0};
  spec.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& track) {
    pl::LookRequest request{.track = track.id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = 0,
                            .deadline_us = track.id == 1 ? 300000 : 900000, .k = 2};
    (void)ctx.request_look(request);
  };
  auto policy = sim_reg_ext_classfp.factory();
  if (weighted) {
    spec.plugins.push_back("ALG-EXT-TL2-v1");
    spec.script.l2_key = [&](const pl::ReadContext& ctx, const pl::JobView& job, Time now) {
      return policy->l2()->key(ctx, job, now);
    };
  }
  Harness h(std::move(spec));
  h.run();
  auto starts = h.rows("LOOK_START");
  REQUIRE(starts.size() == 3);
  const std::vector<JobId> ids = weighted ? std::vector<JobId>{2, 3, 1} : std::vector<JobId>{3, 1, 2};
  const std::vector<Time> times = weighted ? std::vector<Time>{0, 2000, 3000} : std::vector<Time>{0, 1000, 3000};
  for (std::size_t i = 0; i < starts.size(); ++i) {
    CHECK(starts[i].job == ids[i]);
    CHECK(starts[i].t == times[i]);
  }
}
