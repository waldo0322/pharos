// SPDX-License-Identifier: MIT
// ALG-TB-v1 (CH09 9.8): TV-ALG-016 (order of five jobs, time balance values, deferred update of tau_due), the first
// sight rule of EQ-09-054, its interval behind a policy that changes the revisit time from look to look and for a job
// whose release the minimum revisit spacing moved, the levels of EQ-09-055, L2 on_track_deleted and the metadata
// against the registry entry (CH02 2.7a.2).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <functional>
#include <memory>
#include <optional>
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

// A TRACK job requested for [release_req, deadline] whose release the minimum revisit spacing moved (CH08 EQ-08-002).
JobView moved_job(JobId id, TrackId track, Time release_req_us, Time release_us, Time deadline_us) {
  JobView j = job_view(id, JobKind::TRACK, track, release_us, deadline_us);
  j.release_req_us = release_req_us;
  j.clamped = true;
  return j;
}

// A TRACK job of a PERIODIC request. job_view and moved_job give EXPLICIT ones.
JobView periodic(JobId id, TrackId track, Time release_us, Time deadline_us) {
  JobView j = job_view(id, JobKind::TRACK, track, release_us, deadline_us);
  j.mode = sim::plugin::ReleaseMode::PERIODIC;
  j.period_us = deadline_us - release_us;
  return j;
}

// Calls select_next until the list is empty; every chosen job starts before the next call.
std::vector<JobId> run_all(TbPlugin& p, FakeL2Select& ctx, std::vector<JobView> ready, Time now) {
  for (const JobView& j : ready) ctx.jobs[j.id] = j;
  std::vector<JobId> order;
  while (!ready.empty()) {
    const std::optional<JobId> pick = p.select_next(ctx, ready, now);
    REQUIRE(pick);
    order.push_back(*pick);
    ctx.jobs[*pick].start_us = now;
    ctx.jobs[*pick].state = sim::plugin::JobState::DONE;
    std::erase_if(ready, [&](const JobView& j) { return j.id == *pick; });
    now += 1000;
  }
  CHECK_FALSE(p.select_next(ctx, {}, now).has_value());   // accounts for the last start
  return order;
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
  // CH08 8.6.4: registry order, each key once.
  CHECK(meta_citations(p.meta()) == canonical_citations("ALG-TB-v1"));
  CHECK(meta_citations(p.meta()) == std::vector<std::string>{"cayir2018performance"});
  CHECK(non_standard_classes("ALG-TB-v1").empty());   // standard item, variant and keys
  TbPlugin q;
  FakeInit other("STANDARD");
  // Not a variant of the entry. The host puts the policy ID before the text.
  CHECK_THROWS_WITH(q.init(other, *default_params("ALG-TB-v1")), "unknown variant STANDARD");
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
  SECTION("guard against a missing start for track C: tau_due_C unchanged") {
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

TEST_CASE("ALG-TB-v1 follows the interval that an adaptive policy plans next (EQ-09-054)", "[tb]") {
  // Each EXPLICIT job is requested for the start of the track's last look plus the interval chosen after that look.
  const auto p = make_tb();
  FakeL2Select ctx;
  // Intervals of 4 000 000 for A and 500 000 for B. Equal due times and releases: the lower ID starts first.
  CHECK(run_all(*p, ctx, {job_view(1, JobKind::TRACK, kA, 1'000'000, 5'000'000),
                          job_view(2, JobKind::TRACK, kB, 1'000'000, 1'500'000)}, 1'000'000) ==
        std::vector<JobId>{1, 2});   // starts at 1 000 000 and 1 001 000
  SECTION("a shorter interval makes the track due earlier, a longer one keeps the delay of its last look") {
    // A missed and asks for a look 100 000 after its start. The antenna is free only at 1 600 000.
    CHECK(run_all(*p, ctx, {job_view(3, JobKind::TRACK, kA, 1'100'000, 1'200'000),
                            job_view(4, JobKind::TRACK, kB, 1'501'000, 2'001'000)}, 1'600'000) ==
          std::vector<JobId>{3, 4});   // due at 1 100 000 and 1 500 000
    // A started 500 000 after its due time and asks for 2 000 000, B 101 000 after its own and asks for 1 900 000.
    const std::vector<JobView> next = {job_view(5, JobKind::TRACK, kA, 3'600'000, 5'600'000),
                                       job_view(6, JobKind::TRACK, kB, 3'501'000, 5'401'000)};
    for (const JobView& j : next) ctx.jobs[j.id] = j;
    CHECK(p->select_next(ctx, next, 3'700'000) == JobId{5});   // although B's job was released earlier
    CHECK(p->due_of(kA) == Time{3'100'000});
    CHECK(p->due_of(kB) == Time{3'400'000});
  }
  SECTION("the due time follows a job that the policy moves or replaces before it starts") {
    const JobView init = job_view(9, JobKind::INIT, 0, 1'100'000, 1'900'000);   // goes first and never starts
    ctx.jobs[9] = init;
    const auto due_with = [&](const JobView& j) {
      ctx.jobs[j.id] = j;
      REQUIRE(p->select_next(ctx, std::vector<JobView>{j, init}, 1'800'000) == JobId{9});
      return p->due_of(kA);
    };
    CHECK(due_with(job_view(3, JobKind::TRACK, kA, 1'300'000, 1'600'000)) == Time{1'300'000});
    CHECK(due_with(job_view(3, JobKind::TRACK, kA, 1'200'000, 1'400'000)) == Time{1'200'000});   // moved earlier
    CHECK(due_with(job_view(4, JobKind::TRACK, kA, 1'700'000, 2'400'000)) == Time{1'700'000});   // another job
    CHECK(due_with(job_view(5, JobKind::TRACK, kA, 1'700'000, 1'700'000)) == Time{1'000'000});   // no interval at all
    CHECK(due_with(periodic(6, kA, 1'700'000, 2'000'000)) == Time{5'000'000});   // the interval of the last look
  }
  SECTION("a late look leaves the due times of explicit requests on their fixed grid") {
    // B asks for a look every 500 000. The one of 1 500 000 starts 400 000 late.
    CHECK(run_all(*p, ctx, {job_view(3, JobKind::TRACK, kB, 1'500'000, 2'000'000)}, 1'900'000) == std::vector<JobId>{3});
    CHECK(p->due_of(kB) == Time{2'000'000});
    CHECK(run_all(*p, ctx, {job_view(4, JobKind::TRACK, kB, 2'000'000, 2'500'000)}, 2'000'000) == std::vector<JobId>{4});
    CHECK(p->due_of(kB) == Time{2'500'000});
  }
}

TEST_CASE("ALG-TB-v1 advances the due time by the requested interval when the spacing moved the release", "[tb]") {
  // The minimum revisit spacing is 500 000: each job is released at least that long after the last start of its track.
  // Track C is adaptive (EXPLICIT), A and B have a fixed period (PERIODIC).
  const auto p = make_tb();
  FakeL2Select ctx;
  seed_due_times(*p, ctx);   // A 2 700 000, B 2 650 000, C 2 650 000
  SECTION("the release moved past the deadline") {
    // C asks for intervals of 200 000, shorter than the spacing. Every start advances its due time by 200 000.
    CHECK(run_all(*p, ctx, {moved_job(21, kC, 2'650'000, 3'000'000, 2'850'000)}, kNow) == std::vector<JobId>{21});
    CHECK(p->due_of(kC) == Time{2'850'000});
    CHECK(run_all(*p, ctx, {periodic(22, kA, 2'700'000, 3'200'000), periodic(23, kB, 2'660'000, 3'160'000),
                            moved_job(24, kC, 3'200'000, 3'500'000, 3'400'000)}, 3'500'000) ==
          std::vector<JobId>{23, 22, 24});   // due at 2 650 000, 2 700 000 and 2 850 000
    CHECK(p->due_of(kA) == Time{3'200'000});
    CHECK(p->due_of(kB) == Time{3'150'000});
    CHECK(p->due_of(kC) == Time{3'050'000});
    CHECK(run_all(*p, ctx, {periodic(25, kA, 4'001'000, 4'501'000), periodic(26, kB, 4'000'000, 4'500'000),
                            moved_job(27, kC, 3'702'000, 4'002'000, 3'902'000)}, 4'002'000) ==
          std::vector<JobId>{27, 26, 25});   // due at 3 050 000, 3 150 000 and 3 200 000
  }
  SECTION("the release moved and stays before the deadline") {
    // C asks for [2 650 000, 3 250 000]: 600 000, of which 250 000 are left after the release at 3 000 000.
    CHECK(run_all(*p, ctx, {moved_job(21, kC, 2'650'000, 3'000'000, 3'250'000)}, kNow) == std::vector<JobId>{21});
    CHECK(p->due_of(kC) == Time{3'250'000});
    CHECK(run_all(*p, ctx, {periodic(22, kA, 2'700'000, 3'100'000), periodic(23, kB, 2'660'000, 3'060'000)},
                  3'100'000) == std::vector<JobId>{23, 22});
    CHECK(run_all(*p, ctx, {job_view(24, JobKind::TRACK, kC, 3'600'000, 4'200'000), periodic(25, kA, 3'601'000, 4'001'000),
                            periodic(26, kB, 3'600'000, 4'000'000)}, 3'601'000) ==
          std::vector<JobId>{26, 25, 24});   // due at 3 050 000, 3 100 000 and 3 250 000
  }
  SECTION("a due time stays inside [0, 2^62)") {
    // First sight sets both due times to the release 2^62 - 500 000. D adds 499 999 and reaches the last valid time.
    // E adds 500 000, which leaves the range, so its due time stays.
    constexpr TrackId kD = 4, kE = 5;
    constexpr Time kEnd = sim::kTimeEnd;
    CHECK(run_all(*p, ctx, {moved_job(31, kD, kEnd - 600'000, kEnd - 500'000, kEnd - 100'001),
                            moved_job(32, kE, kEnd - 600'000, kEnd - 500'000, kEnd - 100'000)}, kEnd - 100'000) ==
          std::vector<JobId>{31, 32});
    CHECK(p->due_of(kD) == kEnd - 1);
    CHECK(p->due_of(kE) == kEnd - 500'000);
    // The next look of D starts before its due time and asks for one 30 000 later, which again leaves the range.
    CHECK(run_all(*p, ctx, {periodic(33, kD, kEnd - 60'000, kEnd - 10'000)}, kEnd - 50'000) == std::vector<JobId>{33});
    CHECK(run_all(*p, ctx, {job_view(34, JobKind::TRACK, kD, kEnd - 20'000, kEnd - 15'000)}, kEnd - 20'000) ==
          std::vector<JobId>{34});
    CHECK(p->due_of(kD) == kEnd - 1);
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
