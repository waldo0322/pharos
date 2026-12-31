// SPDX-License-Identifier: MIT
// ALG-MWMR-v1 (CH09 9.9, an experimental item): TV-ALG-017 (intervals, priorities, ageing, TRACK-FIRST and PRIORITY
// selection), the job type rules of EQ-09-057, the NON-CV rule, the request rules of 9.9.2 and the metadata against
// the registry entry (CH02 2.7a.2, CH08 8.6.4 citations, registry classes).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fakes.hpp"
#include "plugins/mwmr/mwmr.hpp"
#include "registry_check.hpp"

extern const sim::plugin::detail::Registration sim_reg_mwmr;   // src/plugins/mwmr/mwmr.cpp (sim_plugin_mwmr)

using namespace l1test;
using sim::plugin::JobKind;
using sim::plugin::JobView;
using sim::plugins::mwmr::MwmrPlugin;
using Params = sim::core::config::ConfigParamSet;
using Type = MwmrPlugin::TrackType;

namespace {

std::unique_ptr<MwmrPlugin> make_mwmr(const std::function<void(Params&)>& edit = {}) {
  const std::shared_ptr<Params> ps = default_params("ALG-MWMR-v1");
  if (edit) edit(*ps);
  auto p = std::make_unique<MwmrPlugin>();
  FakeInit init("DOC");
  p->init(init, *ps);
  REQUIRE_FALSE(ps->violated());
  return p;
}

sim::TrackView ct_view(TrackId id, Time t_last_look, double mu_ct) {
  sim::TrackView v = make_view(id, t_last_look);
  set_modes(v, {{sim::ModeId::CV, 1.0 - mu_ct}, {sim::ModeId::CT, mu_ct}});
  return v;
}

sim::LookOutcome outcome(TrackId id, Time t_start, const sim::TrackView& after) {
  sim::LookOutcome o{};
  o.job_id = 1;
  o.track_id = id;
  o.kind = sim::LookKind::TRACK;
  o.t_start_us = t_start;
  o.t_end_us = t_start + 1000;
  o.detected = true;
  o.view_after = after;
  return o;
}

}  // namespace

TEST_CASE("ALG-MWMR-v1 metadata equals its registry entry (CH02 2.7a.2 conditions 2 - 7)", "[mwmr][registry]") {
  CHECK(meta_params(MwmrPlugin().meta()) == canonical_params("ALG-MWMR-v1"));
  CHECK(self_check(sim_reg_mwmr).empty());
  const MwmrPlugin p;
  CHECK(p.meta().short_name == "MWMR");
  CHECK(p.meta().l2_mode == sim::plugin::L2Mode::SELECT);
  REQUIRE(p.meta().decision_kinds.size() == 1);
  CHECK(p.meta().decision_kinds[0].name == "MWMR-REVISIT");
  CHECK(p.meta().variant == "DOC");
  CHECK(meta_citations(p.meta()) == canonical_citations("ALG-MWMR-v1"));   // CH08 8.6.4
  CHECK(meta_citations(p.meta()) == std::vector<std::string>{"mw-managed-radar-example"});
  // CH09 9.9: an experimental item. Its only variant and every one of its keys are experimental.
  const std::vector<std::string> classes = non_standard_classes("ALG-MWMR-v1");
  CHECK(std::find(classes.begin(), classes.end(), "variant DOC EXPERIMENTAL") != classes.end());
  const sim::core::registry::Entry* e = registry().find("ALG-MWMR-v1");
  REQUIRE(e != nullptr);
  CHECK(e->params.size() == 14);
  for (const sim::core::registry::Param& prm : e->params) {
    INFO(prm.key);
    CHECK(prm.key_class == sim::core::registry::VariantClass::kExperimental);
    CHECK(std::find(classes.begin(), classes.end(), prm.key + " EXPERIMENTAL") != classes.end());
  }
  CHECK(classes.size() == 15);   // the variant and the 14 keys, no further enumeration value class
  MwmrPlugin q;
  FakeInit other("STANDARD");
  // Not a variant of the entry. The host puts the policy ID before the text.
  CHECK_THROWS_WITH(q.init(other, *default_params("ALG-MWMR-v1")), "unknown variant STANDARD");
  const auto no_step = default_params("ALG-MWMR-v1");
  no_step->set_int("age_step_us", 0);
  FakeInit own("DOC");
  CHECK_THROWS_WITH(q.init(own, *no_step), "age_step_us must be positive");
}

TEST_CASE("TV-ALG-017 MWMR intervals, priorities, ageing and selection (EQ-09-056 - EQ-09-058)", "[mwmr][tv]") {
  const auto p = make_mwmr();
  SECTION("revisit interval for four CT mode probabilities (threshold is strict)") {
    struct Row {
      double mu_ct;
      Time t_rev;
    };
    for (const Row& r : {Row{0.65, 250'000}, Row{0.6, 1'250'000}, Row{0.6000001, 250'000}, Row{0.2, 1'250'000}}) {
      INFO("mu_CT = " << r.mu_ct);
      CHECK(p->interval_of(p->classify(ct_view(1, 0, r.mu_ct))) == r.t_rev);
      FakeL1 ctx;
      const Time s_q = 2'000'000;
      p->on_look_complete(ctx, outcome(1, s_q, ct_view(1, s_q, r.mu_ct)), JobView{});
      REQUIRE(ctx.requests.size() == 1);
      CHECK(ctx.requests[0].mode == sim::plugin::ReleaseMode::EXPLICIT);
      CHECK(ctx.requests[0].release_us == s_q + r.t_rev);       // EQ-09-002
      CHECK(ctx.requests[0].deadline_us == s_q + 2 * r.t_rev);
      CHECK(ctx.requests[0].k == 0);
      CHECK(ctx.order == std::vector<std::string>{"decision", "request"});
    }
  }
  SECTION("priorities and time-based ageing of search jobs") {
    struct Wait {
      Time wait;
      double p;
    };
    for (const Wait& w : {Wait{0, 1000}, Wait{49'999, 1000}, Wait{150'000, 1300}, Wait{199'999, 1300},
                          Wait{750'000, 2500}, Wait{799'999, 2500}}) {
      INFO("wait = " << w.wait);
      CHECK(p->priority(job_view(1, JobKind::SEARCH, 0, 1'000'000, 2'000'000), 1'000'000 + w.wait) == w.p);
    }
    CHECK(p->priority(job_view(2, JobKind::CONFIRM, 0, 0, 100'000), 0) == 3000);
    CHECK(p->priority(job_view(3, JobKind::INIT, 0, 0, 100'000), 0) == 3000);
    // TRACK: the type decided when the job was requested.
    FakeL1 ctx;
    p->on_look_complete(ctx, outcome(4, 0, ct_view(4, 0, 0.9)), JobView{});   // manoeuvring: JobId 1000
    CHECK(p->priority(job_view(1000, JobKind::TRACK, 4, 250'000, 500'000), 250'000) == 2500);
    p->on_look_complete(ctx, outcome(5, 0, ct_view(5, 0, 0.1)), JobView{});   // non-manoeuvring: JobId 1001
    CHECK(p->priority(job_view(1001, JobKind::TRACK, 5, 1'250'000, 2'500'000), 1'250'000) == 1500);
  }
  SECTION("selection at t = 1 800 000: TRACK-FIRST picks N, PRIORITY picks S; no state change") {
    const std::vector<JobView> e = {job_view(7, JobKind::SEARCH, 0, 1'000'000, 2'000'000),
                                    job_view(9, JobKind::TRACK, 3, 1'100'000, 2'350'000)};
    CHECK(p->priority(e[0], 1'800'000) == 2600);   // n_post = 16
    CHECK(p->priority(e[1], 1'800'000) == 1500);   // no decision for track 3 yet: non-manoeuvring
    FakeL2Select ctx;
    CHECK(p->select_next(ctx, e, 1'800'000) == JobId{9});
    CHECK(p->select_next(ctx, e, 1'800'000) == JobId{9});   // select_next keeps no state
    const auto q = make_mwmr([](Params& ps) { ps.set_string("search_select", "PRIORITY"); });
    CHECK(q->select_next(ctx, e, 1'800'000) == JobId{7});
    CHECK(q->select_next(ctx, e, 1'800'000) == JobId{7});
  }
}

TEST_CASE("ALG-MWMR-v1 job types, ties, NON-CV and track deletion", "[mwmr]") {
  const auto p = make_mwmr();
  FakeL1 l1;
  SECTION("priority follows the track decision until deletion") {
    p->on_track_confirmed(l1, ct_view(6, 500'000, 0.8));   // JobId 1000, manoeuvring
    REQUIRE(l1.requests.size() == 1);
    CHECK(l1.requests[0].release_us == 750'000);            // EQ-09-001: s_ref = t_last_look_us
    CHECK(p->priority(job_view(1000, JobKind::TRACK, 6, 750'000, 1'000'000), 750'000) == 2500);
    CHECK(p->priority(job_view(1077, JobKind::TRACK, 6, 600'000, 700'000), 600'000) == 2500);
    p->on_track_deleted(l1, 6, sim::EndReason::NO_UPDATE);
    CHECK(p->priority(job_view(1000, JobKind::TRACK, 6, 750'000, 1'000'000), 750'000) == 1500);
  }
  SECTION("ties: higher priority, then earlier release, then smaller JobId") {
    FakeL2Select ctx;
    const std::vector<JobView> e = {job_view(21, JobKind::CONFIRM, 0, 1'000'000, 1'100'000),
                                    job_view(20, JobKind::INIT, 0, 1'000'000, 1'100'000),
                                    job_view(19, JobKind::INIT, 0, 1'000'500, 1'100'500),
                                    job_view(18, JobKind::TRACK, 1, 900'000, 1'200'000)};
    CHECK(p->select_next(ctx, e, 1'001'000) == JobId{20});
    // Only search jobs eligible under TRACK-FIRST: the oldest (highest aged priority) one.
    const std::vector<JobView> s = {job_view(31, JobKind::SEARCH, 0, 990'000, 2'000'000),
                                    job_view(30, JobKind::SEARCH, 0, 900'000, 2'000'000)};
    CHECK(p->select_next(ctx, s, 1'000'000) == JobId{30});
    CHECK_FALSE(p->select_next(ctx, {}, 1'000'000).has_value());
  }
  SECTION("NON-CV: pi_man = 1 - mu_CV (PRM-924)") {
    const auto q = make_mwmr([](Params& ps) { ps.set_string("maneuver_mode", "NON-CV"); });
    sim::TrackView v = make_view(1, 0);
    set_modes(v, {{sim::ModeId::CV, 0.3}, {sim::ModeId::CA, 0.7}});
    CHECK(q->classify(v) == Type::MANEUVERING);
    set_modes(v, {{sim::ModeId::CV, 0.4}, {sim::ModeId::CA, 0.6}});
    CHECK(q->classify(v) == Type::NON_MANEUVERING);   // 0.6 is not > 0.6
    // With CT mode: an IMM without a CT mode is E-CFG before the run (rule 19); here it reads as non-manoeuvring.
    CHECK(p->classify(v) == Type::NON_MANEUVERING);
  }
  SECTION("a deleted track gets no request") {
    sim::LookOutcome o = outcome(1, 0, ct_view(1, 0, 0.9));
    o.deleted = true;
    p->on_look_complete(l1, o, JobView{});
    CHECK(l1.requests.empty());
    CHECK(l1.decisions.empty());
  }
}
