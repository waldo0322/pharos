// SPDX-License-Identifier: MIT
// ALG-TB-v1 (CH09 9.8): TV-ALG-016 (order of five jobs, time balance values, deferred update of tau_due), the first
// sight rule of EQ-09-054, the levels of EQ-09-055, L2 on_track_deleted and the metadata against the registry entry
// (CH02 2.7a.2).
#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fakes.hpp"
#include "plugins/tb/tb.hpp"
#include "registry_check.hpp"

extern const sim::plugin::detail::Registration sim_reg_tb;   // src/plugins/tb/tb.cpp (sim_plugin_tb)

using namespace l1test;
using sim::plugin::JobKind;
using sim::plugin::JobView;
using sim::plugins::tb::TbPlugin;
using Params = sim::core::config::ConfigParamSet;

namespace {

std::unique_ptr<TbPlugin> make_tb(const std::function<void(Params&)>& edit = {}) {
  const std::shared_ptr<Params> ps = default_params("ALG-TB-v1");
  if (edit) edit(*ps);
  auto p = std::make_unique<TbPlugin>();
  FakeInit init("CAYIR2018");
  p->init(init, *ps);
  REQUIRE_FALSE(ps->violated());
  return p;
}

constexpr TrackId kA = 1, kB = 2, kC = 3;
constexpr Time kNow = 3'000'000;

// TV-ALG-016 jobs at t = 3 000 000: (name, level, tau_due, r). Track C's job has the revisit time 500 000.
std::vector<JobView> tv016_jobs() {
  return {job_view(11, JobKind::TRACK, kA, 2'800'000, 3'300'000),
          job_view(12, JobKind::TRACK, kB, 2'950'000, 3'450'000),
          job_view(13, JobKind::TRACK, kC, 2'650'000, 3'150'000),
          job_view(14, JobKind::SEARCH, 0, 2'500'000, 3'500'000),
          job_view(15, JobKind::INIT, 0, 2'990'000, 3'090'000)};
}

// Gives tracks A, B, C the due times 2 700 000, 2 650 000, 2 650 000 of the vector: their first jobs are seen first
// (EQ-09-054), and the job chosen then never starts, so nothing is committed.
void seed_due_times(TbPlugin& p, FakeL2Select& ctx) {
  const std::vector<JobView> first = {job_view(1, JobKind::TRACK, kA, 2'700'000, 3'000'000),
                                      job_view(2, JobKind::TRACK, kB, 2'650'000, 2'950'000),
                                      job_view(3, JobKind::TRACK, kC, 2'650'000, 2'950'000)};
  for (const JobView& j : first) ctx.jobs[j.id] = j;   // all unstarted (start_us = kNoTime)
  REQUIRE(p.select_next(ctx, first, 2'700'000) == JobId{2});
  REQUIRE(p.due_of(kA) == Time{2'700'000});
  REQUIRE(p.due_of(kB) == Time{2'650'000});
  REQUIRE(p.due_of(kC) == Time{2'650'000});
}

}  // namespace

TEST_CASE("ALG-TB-v1 metadata equals its registry entry (CH02 2.7a.2 conditions 2 - 7)", "[tb][registry]") {
  CHECK(meta_params(TbPlugin().meta()) == canonical_params("ALG-TB-v1"));
  CHECK(self_check(sim_reg_tb).empty());
  const TbPlugin p;
  CHECK(p.meta().short_name == "TB");
  CHECK(p.meta().l2_mode == sim::plugin::L2Mode::SELECT);
  CHECK(p.meta().decision_kinds.empty());   // CH09 9.1.6
  CHECK(p.meta().variant == "CAYIR2018");
  // CH08 8.6.4: registry order, each key once (the entry cites cayir2018performance twice).
  CHECK(meta_citations(p.meta()) == canonical_citations("ALG-TB-v1"));
  CHECK(meta_citations(p.meta()) == std::vector<std::string>{"cayir2018performance", "stafford1990multifunction"});
  CHECK(non_standard_classes("ALG-TB-v1").empty());   // standard item, variant and keys
  TbPlugin q;
  FakeInit other("STANDARD");
  CHECK_THROWS(q.init(other, *default_params("ALG-TB-v1")));   // not a variant of the entry
}

TEST_CASE("TV-ALG-016 TB order, time balance and deferred update (EQ-09-053 - EQ-09-055)", "[tb][tv]") {
  SECTION("order of the five jobs: D, C, B, A, search; t_TB values") {
    const auto p = make_tb();
    FakeL2Select ctx;
    seed_due_times(*p, ctx);
    std::vector<JobView> ready = tv016_jobs();
    for (const JobView& j : ready) ctx.jobs[j.id] = j;   // none of the chosen jobs starts between the calls
    // t_TB = t - tau_due (EQ-09-053); tau_due of the host and search jobs is their release.
    CHECK(kNow - *p->due_of(kA) == 300'000);
    CHECK(kNow - *p->due_of(kB) == 350'000);
    CHECK(kNow - *p->due_of(kC) == 350'000);
    CHECK(kNow - 2'500'000 == 500'000);
    CHECK(kNow - 2'990'000 == 10'000);
    std::vector<JobId> order;
    while (!ready.empty()) {
      const std::optional<JobId> pick = p->select_next(ctx, ready, kNow);
      REQUIRE(pick);
      order.push_back(*pick);
      std::erase_if(ready, [&](const JobView& j) { return j.id == *pick; });
    }
    CHECK(order == std::vector<JobId>{15, 13, 12, 11, 14});
    // No job started, so no due time moved.
    CHECK(p->due_of(kC) == Time{2'650'000});
  }
  SECTION("track C chosen and started: tau_due_C = 3 150 000 at the next call") {
    const auto p = make_tb();
    FakeL2Select ctx;
    seed_due_times(*p, ctx);
    std::vector<JobView> ready = tv016_jobs();
    ready.pop_back();   // the initialisation job has gone
    for (const JobView& j : ready) ctx.jobs[j.id] = j;
    REQUIRE(p->select_next(ctx, ready, kNow) == JobId{13});
    CHECK(p->due_of(kC) == Time{2'650'000});   // not yet: deferred commit (9.1.5)
    ctx.jobs[13].start_us = 3'000'000;          // started in that microsecond
    ctx.jobs[13].state = sim::plugin::JobState::DONE;
    std::erase_if(ready, [](const JobView& j) { return j.id == 13; });
    REQUIRE(p->select_next(ctx, ready, 3'001'000).has_value());
    CHECK(p->due_of(kC) == Time{3'150'000});
    CHECK(p->due_of(kA) == Time{2'700'000});
  }
  SECTION("track C chosen but never started (held job lost eligibility): tau_due_C unchanged") {
    const auto p = make_tb();
    FakeL2Select ctx;
    seed_due_times(*p, ctx);
    std::vector<JobView> ready = tv016_jobs();
    ready.pop_back();
    for (const JobView& j : ready) ctx.jobs[j.id] = j;
    REQUIRE(p->select_next(ctx, ready, kNow) == JobId{13});
    REQUIRE(p->select_next(ctx, ready, kNow).has_value());
    CHECK(p->due_of(kC) == Time{2'650'000});
  }
}

TEST_CASE("ALG-TB-v1 levels, first sight and track deletion", "[tb]") {
  SECTION("search at the track level competes by its release (ATB-like, 9.8.2)") {
    const auto p = make_tb([](Params& ps) { ps.set_int("level_search", 1); });
    FakeL2Select ctx;
    seed_due_times(*p, ctx);
    std::vector<JobView> ready = tv016_jobs();
    ready.pop_back();
    CHECK(p->select_next(ctx, ready, kNow) == JobId{14});   // tau 2 500 000 < 2 650 000
  }
  SECTION("the first job of a track sets tau_due = r; an empty list chooses nothing") {
    const auto p = make_tb();
    FakeL2Select ctx;
    CHECK_FALSE(p->select_next(ctx, {}, 0).has_value());
    const std::vector<JobView> one = {job_view(5, JobKind::TRACK, 9, 1'234'000, 1'734'000)};
    CHECK(p->select_next(ctx, one, 1'300'000) == JobId{5});
    CHECK(p->due_of(9) == Time{1'234'000});
    CHECK_FALSE(p->due_of(8).has_value());
  }
  SECTION("on_track_deleted forgets tau_due and the pending commit of that track") {
    const auto p = make_tb();
    FakeL2Select sel;
    const std::vector<JobView> one = {job_view(5, JobKind::TRACK, 9, 1'000'000, 1'500'000)};
    sel.jobs[5] = one[0];
    REQUIRE(p->select_next(sel, one, 1'000'000) == JobId{5});
    FakeL2 l2;
    p->on_track_deleted(l2, 9, sim::EndReason::NO_UPDATE);
    CHECK_FALSE(p->due_of(9).has_value());
    sel.jobs[5].start_us = 1'000'000;   // even if it started, the commit is forgotten with the track
    const std::vector<JobView> other = {job_view(6, JobKind::TRACK, 10, 1'100'000, 1'600'000)};
    REQUIRE(p->select_next(sel, other, 1'100'000) == JobId{6});
    CHECK_FALSE(p->due_of(9).has_value());
    CHECK(p->due_of(10) == Time{1'100'000});
  }
}
