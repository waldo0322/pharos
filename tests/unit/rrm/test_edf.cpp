// SPDX-License-Identifier: MIT
// CH09 9.12.1 vectors of ALG-EDF-v1 and the host NP-EDF: TV-ALG-001 (a) band selection, (b) release chain with the
// start delays 10 000, 200 000, 0, 290 000 (made with PLANNED fixed starts), the EDF rows of TV-ALG-002 and
// TV-ALG-020, and plain-EDF runs (REQ-ALG-006, the first request of 9.2.2, the registration of CH02 2.7a.1).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

#include "control/rrm/dispatch.hpp"
#include "core/errors.hpp"
#include "harness.hpp"
#include "plugins/edf/edf.hpp"

using namespace rrmtest;
using sim::control::rrm::JobRecord;
using sim::control::rrm::kNoTime;
using sim::plugins::edf::EdfPlugin;

TEST_CASE("TV-ALG-001 (a) ALG-EDF-v1 band selection (EQ-09-004)", "[edf][tv][TST-ALG-006]") {
  const std::vector<double> edges{0.0, 80000.0};
  const std::vector<Time> period{1000000, 500000};
  const std::vector<int> k{1, 2};
  struct Row { double r; std::size_t band; };
  for (const Row& w : {Row{70000, 0}, Row{79999.999, 0}, Row{80000, 1}, Row{150000, 1}, Row{200000, 1}, Row{250000, 1}}) {
    const std::size_t b = EdfPlugin::band_of(edges, w.r);
    CHECK(b == w.band);
    CHECK(period[b] == (w.band == 0 ? 1000000 : 500000));
    CHECK(k[b] == (w.band == 0 ? 1 : 2));
  }
}

TEST_CASE("TV-ALG-001 (b) ALG-EDF-v1 releases with DEFER-MINREV (EQ-09-001, EQ-08-015)", "[edf][tv][TST-ALG-006]") {
  // s_ref = 5 000 000, T = 250 000, k = 2 (k_decl 2), start delays s - r = 10 000, 200 000, 0, 290 000.
  // The delays are made with PLANNED: a SELECT L2 that never selects fixes each EDF job at r + delay in on_beam_idle.
  RunSpec s = default_spec(7000000);
  s.rrm.timeline = sim::control::rrm::TimelineVariant::PLANNED;
  s.plugins = {"ALG-EDF-v1", "ALG-EXT-TL2S-v1"};
  s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {250000}, {2}, 2);
  s.tracks = {{.id = 1, .t_conf = 5002000, .s_prev = 5000000, .k_decl = 2}};
  s.script.l2_select = [](pl::L2SelectContext&, std::span<const pl::JobView>, Time) -> std::optional<JobId> {
    return std::nullopt;
  };
  const std::vector<Time> delay{10000, 200000, 0, 290000, 0};
  s.script.l2_idle = [delay](pl::L2Context& ctx, Time) {
    for (const pl::JobView& j : ctx.timeline().unstarted_jobs()) {
      if (j.fixed_start_us != kNoTime || j.id > delay.size()) continue;
      const pl::PlanEntry e{j.id, j.release_us + delay[j.id - 1]};
      REQUIRE(ctx.submit_plan(std::span<const pl::PlanEntry>(&e, 1)) == pl::ApiStatus::OK);
    }
  };
  Harness h(s);
  h.run();
  struct Exp { JobId id; Time r, d, st, f; };
  for (const Exp& e : {Exp{1, 5250000, 5500000, 5260000, 5262000}, Exp{2, 5500000, 5750000, 5700000, 5702000},
                       Exp{3, 5800000, 6050000, 5800000, 5802000}, Exp{4, 6050000, 6300000, 6340000, 6342000},
                       Exp{5, 6440000, 6690000, 6440000, 6442000}}) {
    INFO("job " << e.id);
    const JobRecord& j = h.job(e.id);
    CHECK(j.release_us == e.r);
    CHECK(j.deadline_us == e.d);
    CHECK(j.start_us == e.st);
    CHECK(j.end_us == e.f);
    CHECK(j.k == 2);
  }
  CHECK(h.job(1).mode == pl::ReleaseMode::EXPLICIT);   // first request EXPLICIT (EQ-09-001), then PERIODIC
  CHECK(h.job(2).mode == pl::ReleaseMode::PERIODIC);
  CHECK(h.job(2).period_us == 250000);
  CHECK(h.count("CLAMP_MIN_REVISIT") == 0);           // the L1 requests never get clamped (9.1.4)
  CHECK(h.job(4).end_us > h.job(4).deadline_us);      // job 4 is a late job and runs
}

TEST_CASE("TV-ALG-002 EDF row and TV-ALG-020 NP-EDF row (EQ-08-012)", "[edf][tv]") {
  auto job = [](JobId id, Time r, Time d) {
    JobRecord j;
    j.id = id;
    j.release_us = r;
    j.deadline_us = d;
    return j;
  };
  auto order = [](std::vector<JobRecord> v) {
    std::sort(v.begin(), v.end(), [](const JobRecord& a, const JobRecord& b) { return rrm::npedf_before(a, b); });
    std::vector<JobId> ids;
    for (const JobRecord& j : v) ids.push_back(j.id);
    return ids;
  };
  // TV-ALG-002: J1 (d 1 020 000), J2 (1 005 000), J3 (990 000), J4 (995 000), all eligible at 1 000 000
  CHECK(order({job(1, 900000, 1020000), job(2, 900000, 1005000), job(3, 900000, 990000), job(4, 900000, 995000)}) ==
        std::vector<JobId>{3, 4, 2, 1});
  // TV-ALG-020 at 5 000 000 (r is the clamped release)
  CHECK(order({job(11, 4000000, 6000000), job(12, 4900000, 5400000), job(13, 4850000, 5300000),
               job(14, 4950000, 5050000), job(15, 4500400, 5500000), job(16, 4400000, 5400000),
               job(17, 4998000, 5001332), job(18, 4990000, 5090000)}) ==
        std::vector<JobId>{17, 14, 18, 13, 16, 12, 15, 11});
  CHECK(order({job(21, 5050000, 7050000), job(22, 6900000, 7400000)}).front() == 21);
}

TEST_CASE("The default select_next and key of the API header equal the host NP-EDF (8.6.4, REQ-RRM-025)", "[edf]") {
  // An L2 plugin that overrides nothing (ALG-EXT-TL2-v1 KEY with the default key, ALG-EXT-TL2S-v1 with the header's
  // default select_next) gives the same timeline as no L2 plugin.
  auto starts = [](std::vector<std::string> plugins) {
    RunSpec s = default_spec(1000000);
    s.plugins = std::move(plugins);
    for (TrackId i = 1; i <= 6; ++i)
      s.tracks.push_back({.id = i, .t_conf = static_cast<Time>(1000 * (i % 3)), .period_us = 100000 + 50000 * (i % 2),
                          .k = static_cast<int>(1 + i % 3)});
    Harness h(s);
    h.run();
    std::vector<std::pair<JobId, Time>> v;
    for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) v.emplace_back(id, h.job(id).start_us);
    return v;
  };
  const auto base = starts({"ALG-EXT-TL1-v1"});
  CHECK(starts({"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"}) == base);
  CHECK(starts({"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"}) == base);
}

TEST_CASE("ALG-EDF-v1 stops the run at a track whose class has no band table", "[edf]") {
  RunSpec s = default_spec(300000);
  s.plugins = {"ALG-EDF-v1"};
  s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {250000}, {1});
  s.tracks = {{.id = 1, .t_conf = 1000, .cls = "c2"}};
  Harness h(s);
  try {
    h.run();
    FAIL("the run did not stop");
  } catch (const sim::core::RunAbort& e) {
    CHECK(e.error().cls == sim::core::ErrorClass::PLG);
    CHECK(e.error().rule == "PLUGIN_EXCEPTION");
    CHECK(e.error().message.view() ==
          "ALG-EDF-v1 threw in on_track_confirmed: no band table for the class of the track");
  }
}

TEST_CASE("ALG-EDF-v1 plain EDF closed loop with the host NP-EDF (REQ-ALG-006)", "[edf]") {
  RunSpec s = default_spec(3000000);
  s.plugins = {"ALG-EDF-v1"};
  s.params["ALG-EDF-v1"] = edf_params("c1", {0.0, 80000.0}, {1000000, 500000}, {1, 1});
  s.tracks = {{.id = 1, .t_conf = 102000, .s_prev = 100000, .range_m = 50000.0},
              {.id = 2, .t_conf = 102000, .s_prev = 101000, .range_m = 120000.0}};
  Harness h(s);
  h.run();
  CHECK(h.host().policy_name() == "EDF");
  CHECK(h.host().meta_of(0).variant == "STATIC");
  // track 1 (band 0, T = 1 s): r_1 = s_ref + T = 1 100 000; track 2 (band 1, T = 0.5 s): r_1 = 601 000
  const JobRecord& j1 = h.job(1);
  const JobRecord& j2 = h.job(2);
  CHECK((j1.track == 1 && j1.release_us == 1100000 && j1.deadline_us == 2100000));
  CHECK((j2.track == 2 && j2.release_us == 601000 && j2.deadline_us == 1101000));
  std::vector<Time> t1, t2;
  for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) {
    const JobRecord& j = h.job(id);
    if (j.start_us == kNoTime) continue;
    (j.track == 1 ? t1 : t2).push_back(j.start_us);
  }
  CHECK(t1 == std::vector<Time>{1100000, 2100000});
  CHECK(t2 == std::vector<Time>{601000, 1101000, 1601000, 2101000, 2601000});
  CHECK(h.count("DEADLINE_MISS") == 0);
  CHECK(h.count("CLAMP_MIN_REVISIT") == 0);
  for (const pl::JobView& v : {rrm::to_view(j1, true)}) CHECK(v.k == 1);
}

TEST_CASE("ALG-EDF-v1: a late first request completes and releases its successor (9.2.2)", "[edf]") {
  RunSpec s = default_spec(1000000);
  s.rrm.search = {.variant = sim::control::rrm::SearchVariant::RESERVED, .phase_us = 0, .block_us = 600000,
                  .block_period_us = 10000000};
  s.plugins = {"ALG-EDF-v1"};
  s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {250000}, {1});
  s.tracks = {{.id = 1, .t_conf = 2000, .s_prev = 0}};
  Harness h(s);
  h.run();
  const JobRecord& j1 = h.job(1);
  CHECK(j1.release_us == 250000);
  CHECK(j1.deadline_us == 500000);
  CHECK(j1.latest_start_us == kNoTime);
  CHECK(j1.expiry_us == kNoTime);
  CHECK(j1.state == pl::JobState::DONE);
  CHECK(j1.start_us == 600000);
  CHECK(h.count("JOB_DISCARD") == 0);
  const JobRecord& j2 = h.job(2);
  CHECK(j2.mode == pl::ReleaseMode::PERIODIC);
  CHECK(j2.release_us == 700000);
  CHECK(j2.deadline_us == 950000);
  CHECK(j2.start_us == 700000);
}

TEST_CASE("ALG-EDF-v1 registration and requires_may_change_of (CH02 2.7a.1, CH09 9.1.3)", "[edf]") {
  const pl::detail::Registration* r = registration("ALG-EDF-v1");
  REQUIRE(r != nullptr);
  CHECK(r->api.major == 1);
  CHECK(r->api.minor == 0);
  CHECK(r->validate_of == &pl::detail::validate_none);
  const auto k = static_cast<pl::MayChangeMask>(pl::MayChange::K);
  // CH09 9.1.3 with ParamSet::class_dwells: K iff some band k differs from the class dwells.
  const auto same = edf_params("c1", {0.0, 80000.0}, {1000000, 500000}, {2, 2}, 2);
  const auto diff = edf_params("c1", {0.0, 80000.0}, {1000000, 500000}, {1, 2}, 2);
  const auto all_other = edf_params("c1", {0.0, 80000.0}, {1000000, 500000}, {3, 3}, 1);
  CHECK(r->requires_may_change_of(*same) == 0);
  CHECK(r->requires_may_change_of(*diff) == k);
  CHECK(r->requires_may_change_of(*all_other) == k);   // equal bands, all unlike the dwells: still K
  CHECK_FALSE(same->violated());
  CHECK_FALSE(all_other->violated());
  const std::unique_ptr<pl::IPlugin> p = r->factory();
  CHECK(p->meta().alg_id == "ALG-EDF-v1");
  CHECK(p->meta().layers == static_cast<pl::LayerMask>(pl::Layer::L1));
  CHECK(p->l1() != nullptr);
  CHECK(p->l2() == nullptr);
  CHECK(p->meta().reads_class_meta);
  // the registration table is in ALG ID byte order (REQ-ARC-025)
  const auto table = registrations();
  for (std::size_t i = 1; i < table.size(); ++i) CHECK(table[i - 1]->alg_id < table[i]->alg_id);
}
