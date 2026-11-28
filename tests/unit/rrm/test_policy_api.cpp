// SPDX-License-Identifier: MIT
// The policy interface of the plug-in API (pharos/plugin_api.hpp: IPolicy, PolicyContext, PluginMeta::events) on the
// rrm harness: LOOK_END for every job kind before the dispatch of its microsecond, the actions of every owned role
// in every hook, deferred admission with its time limit, zero-delay timers with the chain limit, and the delivery
// order (policy.order; without the key, the order of the layer interfaces).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/errors.hpp"
#include "harness.hpp"

using namespace rrmtest;
using sim::EndReason;
using AS = sim::plugin::ApiStatus;
using PE = sim::plugin::PolicyEvent;
using JS = sim::plugin::JobState;

namespace {

constexpr pl::LayerMask kL1 = static_cast<pl::LayerMask>(pl::Layer::L1);
constexpr pl::LayerMask kL2 = static_cast<pl::LayerMask>(pl::Layer::L2);
constexpr pl::LayerMask kL3 = static_cast<pl::LayerMask>(pl::Layer::L3);
constexpr Time kT = 100000;   // revisit period of the test requests (= T_min of the harness)

std::vector<std::string> calls_at(const Harness& h, Time t) {
  std::vector<std::string> out;
  for (const Row& r : h.trace)
    if (r.t == t && r.token == "CALL") out.push_back(r.tag + " " + std::to_string(r.track));
  return out;
}

std::size_t calls_named(const Harness& h, const std::string& tag, TrackId track) {
  std::size_t n = 0;
  for (const Row& r : h.trace)
    if (r.token == "CALL" && r.tag == tag && r.track == track) ++n;
  return n;
}

Time call_time(const Harness& h, const std::string& tag, TrackId track) {
  for (const Row& r : h.trace)
    if (r.token == "CALL" && r.tag == tag && r.track == track) return r.t;
  return -1;
}

pl::RequestResult periodic(pl::PolicyContext& ctx, TrackId id) {
  return ctx.request_look(pl::LookRequest{.track = id, .mode = pl::ReleaseMode::PERIODIC, .period_us = kT, .k = 1});
}

pl::MayChangeMask all_changes() {
  return static_cast<pl::MayChangeMask>(static_cast<pl::MayChangeMask>(pl::MayChange::K) |
                                        static_cast<pl::MayChangeMask>(pl::MayChange::SHED) |
                                        static_cast<pl::MayChangeMask>(pl::MayChange::REJECT));
}

// A policy that owns L1: a periodic look per track, renewed at each TRACK look end.
void revisit_policy(PolicyScript& p) {
  p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) { REQUIRE(periodic(ctx, v.id).status == AS::OK); };
  p.look_end = [](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
    if (o != nullptr && !o->deleted) REQUIRE(periodic(ctx, o->track_id).status == AS::OK);
  };
}

}  // namespace

// ---------------------------------------------------------------------------------------------------- LOOK_END

TEST_CASE("policy interface: LOOK_END once per finished look of every kind, before the next LOOK_START",
          "[rrm][policy]") {
  RunSpec s = default_spec(700000);
  s.plugins = {"ALG-EXT-TU-v1"};
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 500000, .dwells_per_frame = 2, .phase_us = 0};
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = kT}, {.id = 7, .t_conf = 50000, .period_us = kT, .init_track = true,
                                                         .host_looks = 2}};
  s.script.pol.layers = kL1;
  revisit_policy(s.script.pol);
  std::map<JobId, Time> seen_now;   // ctx.now() inside the hook
  std::map<JobId, pl::JobView> seen_job;
  const auto base = s.script.pol.look_end;
  s.script.pol.look_end = [&](pl::PolicyContext& ctx, const pl::JobView& j, const sim::LookOutcome* o) {
    seen_now[j.id] = ctx.now();
    seen_job[j.id] = j;
    base(ctx, j, o);
  };
  Harness h(s);
  h.run();

  std::map<pl::JobKind, int> kinds;
  int done = 0;
  for (const JobOut& j : h.jobs_out) {
    if (j.state != JS::DONE) continue;
    ++done;
    const rrm::JobRecord& rec = h.job(j.id);
    INFO("job " << j.id << " kind " << static_cast<int>(rec.kind));
    const bool track_look = rec.kind == pl::JobKind::TRACK;
    const std::size_t with = calls_named(h, "P on_look_end outcome", static_cast<TrackId>(j.id));
    const std::size_t without = calls_named(h, "P on_look_end", static_cast<TrackId>(j.id));
    CHECK(with == (track_look ? 1u : 0u));      // the tracker outcome for a TRACK look only
    CHECK(without == (track_look ? 0u : 1u));   // exactly one delivery per finished look
    REQUIRE(seen_now.count(j.id) == 1);
    CHECK(seen_now[j.id] == rec.end_us);        // at the LOOK_END microsecond
    CHECK(seen_job[j.id].state == JS::DONE);
    if (!track_look) CHECK(seen_job[j.id].track == 0);   // host jobs: the track stays masked
    ++kinds[rec.kind];
  }
  CHECK(kinds[pl::JobKind::TRACK] >= 2);
  CHECK(kinds[pl::JobKind::INIT] == 1);
  CHECK(kinds[pl::JobKind::CONFIRM] == 1);
  CHECK(kinds[pl::JobKind::SEARCH] >= 2);
  CHECK(h.count("HOOK_LOOK_COMPLETE") == static_cast<std::size_t>(done));

  // Between the LOOK_END row of a job and its hook no look starts; a look that starts in the same microsecond starts
  // after the hook.
  int same_us_starts = 0;
  for (std::size_t i = 0; i < h.trace.size(); ++i) {
    const Row& r = h.trace[i];
    if (r.token != "LOOK_END") continue;
    bool delivered = false;
    for (std::size_t k = i + 1; k < h.trace.size() && h.trace[k].t == r.t; ++k) {
      const Row& x = h.trace[k];
      if (x.token == "CALL" && x.tag.rfind("P on_look_end", 0) == 0 && x.track == static_cast<TrackId>(r.job)) {
        delivered = true;
      } else if (x.token == "LOOK_START") {
        CHECK(delivered);
        if (delivered) ++same_us_starts;
      }
    }
    CHECK(delivered);
  }
  CHECK(same_us_starts >= 1);   // the second search look of a frame starts at the end of the first
}

TEST_CASE("policy interface: a run of layer plug-ins gets no look-end item for host looks", "[rrm][policy]") {
  RunSpec s = default_spec(700000);
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 500000, .dwells_per_frame = 2, .phase_us = 0};
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = kT}, {.id = 7, .t_conf = 50000, .period_us = kT, .init_track = true,
                                                         .host_looks = 2}};
  Harness h(s);   // ALG-EXT-TL1-v1 alone
  h.run();
  std::size_t track_done = 0;
  for (const JobOut& j : h.jobs_out)
    if (j.state == JS::DONE && h.job(j.id).kind == pl::JobKind::TRACK) ++track_done;
  CHECK(h.count("HOOK_LOOK_COMPLETE") == track_done);
  CHECK(h.host().admission_stats().deferred == 0);
}

// ---------------------------------------------------------------------------------------------------- permissions

TEST_CASE("policy interface: an L1+L3 plug-in uses the five actions in every hook", "[rrm][policy]") {
  RunSpec s = default_spec(450000);
  s.plugins = {"ALG-EXT-TU-v1"};
  s.host.may_change = all_changes();
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 200000, .dwells_per_frame = 1, .phase_us = 0};
  // Track 1 is revisited; 4 is rejected at its confirmation; 11 - 16 are never looked at and are dropped one per hook.
  s.tracks = {{.id = 1, .t_conf = 1000, .period_us = kT},  {.id = 4, .t_conf = 2000, .period_us = kT},
              {.id = 11, .t_conf = 3000, .period_us = kT}, {.id = 12, .t_conf = 3000, .period_us = kT},
              {.id = 13, .t_conf = 3000, .period_us = kT}, {.id = 14, .t_conf = 3000, .period_us = kT},
              {.id = 15, .t_conf = 3000, .period_us = kT}, {.id = 16, .t_conf = 3000, .period_us = kT}};
  PolicyScript& p = s.script.pol;
  p.layers = static_cast<pl::LayerMask>(kL1 | kL3);
  std::set<std::string> ok;   // "<hook> <action>" that returned OK
  const std::map<std::string, TrackId> victim = {{"confirmed", 11}, {"look_end", 12}, {"timer", 13},
                                                 {"idle", 14},      {"frame", 15},    {"deleted", 16}};
  const auto exercise = [&](pl::PolicyContext& ctx, const std::string& hook) {
    CHECK(ctx.roles() == static_cast<pl::LayerMask>(kL1 | kL3));
    if (const auto pend = ctx.pending_job(1)) {   // update, cancel, request again
      pl::PendingUpdate u;
      u.deadline_us = pend->deadline_us + 1;
      if (ctx.update_pending(1, u) == AS::OK) ok.insert(hook + " update_pending");
      if (ctx.cancel_pending(1) == AS::OK) ok.insert(hook + " cancel_pending");
      if (periodic(ctx, 1).status == AS::OK) ok.insert(hook + " request_look");
    }
    const TrackId v = victim.at(hook);
    if (ctx.track(v) != nullptr && ctx.drop(v) == AS::OK) ok.insert(hook + " drop");
  };
  p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
    if (v.id == 4) {
      CHECK(ctx.admission_state(4) == pl::AdmissionState::OFFERED);
      REQUIRE(ctx.reject(4) == AS::OK);
      ok.insert("confirmed reject");
      return;
    }
    if (v.id == 1) {
      REQUIRE(ctx.admit(1) == AS::OK);              // admitted inside the hook: the look can be requested here
      REQUIRE(periodic(ctx, 1).status == AS::OK);
      REQUIRE(ctx.set_timer(150000, 1) == AS::OK);
    }
    if (v.id == 16) exercise(ctx, "confirmed");     // the last confirmation: track 1 has a pending job, 11 is admitted
  };
  p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
    if (o != nullptr) REQUIRE(periodic(ctx, o->track_id).status == AS::OK);
    exercise(ctx, "look_end");
  };
  p.timer = [&](pl::PolicyContext& ctx, std::uint64_t) { exercise(ctx, "timer"); };
  p.idle = [&](pl::PolicyContext& ctx, Time) { exercise(ctx, "idle"); };
  p.frame = [&](pl::PolicyContext& ctx, std::uint64_t) { exercise(ctx, "frame"); };
  p.deleted = [&](pl::PolicyContext& ctx, TrackId, EndReason) { exercise(ctx, "deleted"); };
  Harness h(s);
  h.run();
  for (const char* hook : {"confirmed", "look_end", "timer", "idle", "frame", "deleted"}) {
    for (const char* action : {"update_pending", "cancel_pending", "request_look", "drop"}) {
      INFO(hook << " " << action);
      CHECK(ok.count(std::string(hook) + " " + action) == 1);
    }
  }
  CHECK(ok.count("confirmed reject") == 1);
  CHECK(h.count("TRACK_REJECT") == 1);
  CHECK(h.count("TRACK_SHED") == 6);
  CHECK(h.count("PLUGIN_ERROR") == 0);
}

TEST_CASE("policy interface: an action of a role the plug-in does not own is ERR_FORBIDDEN_FOR_LAYER",
          "[rrm][policy]") {
  SECTION("L1 only: no admission action, no plan") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.host.may_change = all_changes();
    s.tracks = {{.id = 1, .t_conf = 1000, .period_us = kT}};
    s.script.pol.layers = kL1;
    int checked = 0;
    s.script.pol.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      CHECK(ctx.reject(v.id) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.drop(v.id) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.defer_admission(v.id) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.admit(v.id) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.submit_plan({}) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(periodic(ctx, v.id).status == AS::OK);   // its own role
      ++checked;
    };
    Harness h(s);
    h.run();
    CHECK(checked == 1);
    CHECK(h.count("TRACK_REJECT") + h.count("TRACK_SHED") == 0);
    CHECK(h.count("W-PLG") == 5);
  }
  SECTION("L3 only, beside a layer L1: no revisit action") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1"};
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 1, .t_conf = 1000, .period_us = kT}};
    s.script.pol.layers = kL3;
    int checked = 0;
    s.script.pol.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
      if (o == nullptr || checked != 0) return;
      const pl::RequestResult r = periodic(ctx, o->track_id);
      CHECK(r.status == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(r.job == 0);
      CHECK(ctx.update_pending(o->track_id, pl::PendingUpdate{}) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.cancel_pending(o->track_id) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.set_timer(5, 1) == AS::OK);
      ++checked;
    };
    Harness h(s);
    h.run();
    CHECK(checked == 1);
    CHECK(h.count("JOB_CANCEL") == 0);
    // Default order of a mixed policy: the admission owner first, then the layer L1.
    CHECK(calls_at(h, 1000) == std::vector<std::string>{"P on_track_confirmed 1", "L1 on_track_confirmed 1"});
  }
  SECTION("STRICT: the forbidden action stops the run when the hook returns") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.tracks = {{.id = 1, .t_conf = 1000, .period_us = kT}};
    s.script.pol.layers = kL1;
    s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) { (void)ctx.drop(v.id); };
    Harness h(s);
    try {
      h.run();
      FAIL("no RunAbort");
    } catch (const sim::core::RunAbort& a) {
      CHECK(a.error().cls == sim::core::ErrorClass::PLG);
      CHECK(a.error().rule == "PLUGIN_ERROR");
      CHECK(a.error().t_us == 1000);
    }
  }
}

// ---------------------------------------------------------------------------------------------------- admission

namespace {
// Track 1 is revisited from t = 0 (its looks end at 1000, 101000, ...); track 2 is confirmed at 500 and deferred.
RunSpec defer_spec(Time t_end) {
  RunSpec s = default_spec(t_end);
  s.host.may_change = all_changes();
  s.host.error_mode = ph::ErrorMode::LENIENT;   // the refused request_look of a deferred track is observed
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = kT}, {.id = 2, .t_conf = 500, .period_us = kT}};
  return s;
}
std::size_t timeout_rows(const Harness& h) {
  std::size_t n = 0;
  for (const Row& r : h.trace)
    if (r.token == "W-PLG" && r.tag.rfind("admission_timeout", 0) == 0) ++n;
  return n;
}
}  // namespace

TEST_CASE("policy interface: deferred admission of an L1+L3 plug-in", "[rrm][policy]") {
  for (const int decision : {0, 1}) {   // at the next look end: 0 admit, 1 reject
    INFO("decision " << decision);
    RunSpec s = defer_spec(300000);
    s.plugins = {"ALG-EXT-TU-v1"};
    PolicyScript& p = s.script.pol;
    p.layers = static_cast<pl::LayerMask>(kL1 | kL3);
    bool decided = false;
    Time first_request = -1;
    p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      if (v.id == 1) {
        CHECK(periodic(ctx, 1).status == AS::ERR_NOT_ADMITTED);   // not admitted yet inside its confirmation
        REQUIRE(ctx.admit(1) == AS::OK);
        REQUIRE(periodic(ctx, 1).status == AS::OK);
        return;
      }
      REQUIRE(ctx.defer_admission(2) == AS::OK);
      CHECK(ctx.defer_admission(2) == AS::OK);                    // a repeat changes nothing
      CHECK(ctx.admission_state(2) == pl::AdmissionState::DEFERRED);
      const pl::RequestResult r = periodic(ctx, 2);
      CHECK(r.status == AS::ERR_NOT_ADMITTED);
      CHECK(r.job == 0);
      CHECK(ctx.drop(2) == AS::ERR_NOT_ADMITTED);
    };
    p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
      if (o != nullptr) REQUIRE(periodic(ctx, o->track_id).status == AS::OK);
      if (decided) return;
      decided = true;
      CHECK(ctx.track(2) != nullptr);   // the owner of L3 sees the track it deferred
      CHECK(periodic(ctx, 2).status == AS::ERR_NOT_ADMITTED);
      if (decision == 0) {
        REQUIRE(ctx.admit(2) == AS::OK);
        CHECK(ctx.admission_state(2) == pl::AdmissionState::ADMITTED);
        REQUIRE(periodic(ctx, 2).status == AS::OK);   // the first request succeeds in the same hook
        first_request = ctx.now();
        CHECK(ctx.admit(2) == AS::ERR_ADMISSION_STATE);
        CHECK(ctx.reject(2) == AS::ERR_ADMISSION_STATE);
      } else {
        REQUIRE(ctx.reject(2) == AS::OK);
        CHECK(ctx.track(2) == nullptr);
        CHECK(ctx.admit(2) == AS::ERR_NO_TRACK);
      }
    };
    Harness h(s);
    h.run();
    const ph::AdmissionStats& st = h.host().admission_stats();
    CHECK(st.deferred == 1);
    CHECK(timeout_rows(h) == 0);   // the decision came before the limit: the timeout item is stale
    CHECK(st.auto_admitted == 0);
    CHECK(calls_named(h, "P on_track_confirmed", 2) == 1);   // no second confirmation hook for the deciding plug-in
    if (decision == 0) {
      CHECK(first_request == 1000);
      CHECK(st.admitted == 1);
      std::size_t looks2 = 0;
      for (const Row& r : h.trace)
        if (r.token == "LOOK_START" && r.track == 2) ++looks2;
      CHECK(looks2 >= 1);
    } else {
      CHECK(st.rejected == 1);
      CHECK(h.count("TRACK_REJECT") == 1);
      CHECK(calls_named(h, "EVAL policy_action REJECT", 2) == 1);   // the F3 REJECT path of the evaluator
      CHECK(call_time(h, "EVAL policy_action REJECT", 2) == 1000);
      CHECK(calls_named(h, "P on_track_deleted", 2) == 0);
      for (const Row& r : h.trace) CHECK_FALSE((r.token == "JOB_REQUEST" && r.track == 2));
    }
  }
}

TEST_CASE("policy interface: the time limit of a deferred admission", "[rrm][policy]") {
  RunSpec s = defer_spec(300000);
  s.plugins = {"ALG-EXT-TU-v1"};
  s.host.admission_defer_max_us = 25000;
  PolicyScript& p = s.script.pol;
  p.layers = static_cast<pl::LayerMask>(kL1 | kL3);
  Time seen_admitted = -1;
  p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
    if (v.id == 2) {
      REQUIRE(ctx.defer_admission(2) == AS::OK);
      return;
    }
    REQUIRE(ctx.admit(1) == AS::OK);
    REQUIRE(periodic(ctx, 1).status == AS::OK);
  };
  p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
    if (o != nullptr) REQUIRE(periodic(ctx, o->track_id).status == AS::OK);
    if (seen_admitted < 0 && ctx.admission_state(2) == pl::AdmissionState::ADMITTED) seen_admitted = ctx.now();
  };
  Harness h(s);
  h.run();
  REQUIRE(timeout_rows(h) == 1);
  for (const Row& r : h.trace) {
    if (r.token != "W-PLG") continue;
    CHECK(r.t == 25500);   // exactly the limit after the deferral at 500
    CHECK(r.tag == "admission_timeout:2");
    CHECK(r.i1 == 0);
  }
  CHECK(h.host().admission_stats().auto_admitted == 1);
  CHECK(h.host().admission_stats().admitted == 0);
  CHECK(seen_admitted == 101000);   // the plug-in reads the state at its next hook
  CHECK(calls_named(h, "P on_track_confirmed", 2) == 1);
}

TEST_CASE("policy interface: a layer L1 gets its confirmation hook at the admission time", "[rrm][policy]") {
  for (const int how : {0, 1, 2, 3}) {   // 0 admit at a look end, 1 time limit, 2 reject, 3 the track ends deferred
    INFO("case " << how);
    RunSpec s = defer_spec(300000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1"};
    s.host.admission_defer_max_us = 25000;
    if (how == 3) s.tm_ticks[10000] = {{2, EndReason::COVARIANCE}};
    PolicyScript& p = s.script.pol;
    p.layers = kL3;
    p.events = PE::TRACK_CONFIRMED | PE::LOOK_END | PE::TRACK_DELETED;
    bool decided = false;
    p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      if (v.id == 2) REQUIRE(ctx.defer_admission(2) == AS::OK);
    };
    p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome*) {
      if (decided) return;
      decided = true;
      if (how == 0) REQUIRE(ctx.admit(2) == AS::OK);
      if (how == 2) REQUIRE(ctx.reject(2) == AS::OK);
    };
    Harness h(s);
    h.run();
    const Time expected = how == 0 ? 1000 : (how == 1 ? 25500 : -1);
    CHECK(calls_named(h, "L1 on_track_confirmed", 2) == (expected < 0 ? 0u : 1u));
    CHECK(call_time(h, "L1 on_track_confirmed", 2) == expected);
    CHECK(calls_named(h, "L1 on_track_confirmed", 1) == 1);
    CHECK(timeout_rows(h) == (how == 1 ? 1u : 0u));
    bool requested = false;
    for (const Row& r : h.trace) {
      if (r.token != "JOB_REQUEST" || r.track != 2) continue;
      CHECK(r.t >= expected);
      CHECK(expected >= 0);
      requested = true;
    }
    CHECK(requested == (expected >= 0));
    if (how == 3) {   // only the policy-interface plug-in knew the deferred track
      CHECK(calls_named(h, "P on_track_deleted", 2) == 1);
      CHECK(call_time(h, "P on_track_deleted", 2) == 10000);
      CHECK(calls_named(h, "L1 on_track_deleted", 2) == 0);
      CHECK(h.host().admission_stats().ended == 1);
    }
  }
}

// ---------------------------------------------------------------------------------------------------- timers

TEST_CASE("policy interface: zero-delay timers run in their microsecond before the dispatch", "[rrm][policy]") {
  RunSpec s = default_spec(50000);
  s.plugins = {"ALG-EXT-TU-v1"};
  s.tracks = {{.id = 1, .t_conf = 5000, .period_us = kT}};
  PolicyScript& p = s.script.pol;
  p.layers = kL1;
  p.events = PE::TRACK_CONFIRMED | PE::TIMER;
  p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView&) {
    REQUIRE(ctx.set_timer(0, 9) == AS::OK);
    REQUIRE(ctx.set_timer(0, 3) == AS::OK);
    REQUIRE(ctx.set_timer(7, 5) == AS::OK);
    CHECK(ctx.set_timer(-1, 1) == AS::ERR_OUT_OF_RANGE);
  };
  p.timer = [](pl::PolicyContext& ctx, std::uint64_t tag) {
    if (tag == 3) REQUIRE(periodic(ctx, 1).status == AS::OK);   // the look requested here starts at 5000
  };
  s.host.error_mode = ph::ErrorMode::LENIENT;
  Harness h(s);
  h.run();
  // Creation order of the two timers, both before the look of this microsecond starts.
  CHECK(calls_at(h, 5000) == std::vector<std::string>{"P on_track_confirmed 1", "P on_timer 9", "P on_timer 3"});
  CHECK(calls_at(h, 5007) == std::vector<std::string>{"P on_timer 5"});
  std::size_t timer3 = 0, start = 0;
  for (std::size_t i = 0; i < h.trace.size(); ++i) {
    if (h.trace[i].token == "CALL" && h.trace[i].tag == "P on_timer" && h.trace[i].track == 3) timer3 = i;
    if (h.trace[i].token == "LOOK_START" && h.trace[i].t == 5000) start = i;
  }
  CHECK(timer3 != 0);
  CHECK(start > timer3);
}

TEST_CASE("policy interface: the chain of zero-delay timers is limited", "[rrm][policy]") {
  for (const bool over : {false, true}) {
    INFO("over the limit: " << over);
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.host.error_mode = over ? ph::ErrorMode::LENIENT : ph::ErrorMode::STRICT;   // the limit holds in both modes
    s.tracks = {{.id = 1, .t_conf = 5000, .period_us = kT}};
    PolicyScript& p = s.script.pol;
    p.layers = kL1;
    p.events = PE::TRACK_CONFIRMED | PE::TIMER;
    const std::uint64_t last = 1000 + ph::kZeroTimerChainMax - 1;   // tag of the 64th timer of the chain
    p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView&) { REQUIRE(ctx.set_timer(0, 1000) == AS::OK); };
    p.timer = [&](pl::PolicyContext& ctx, std::uint64_t tag) {
      if (tag < last || over) (void)ctx.set_timer(0, tag + 1);
    };
    Harness h(s);
    bool aborted = false;
    try {
      h.run();
    } catch (const sim::core::RunAbort& a) {
      aborted = true;
      CHECK(a.error().cls == sim::core::ErrorClass::PLG);
      CHECK(a.error().rule == "PLUGIN_ZERO_TIMER_LIMIT");
      CHECK(a.error().t_us == 5000);
    }
    CHECK(aborted == over);
    std::size_t timers = 0;
    for (const Row& r : h.trace)
      if (r.token == "CALL" && r.tag == "P on_timer") {
        CHECK(r.t == 5000);
        ++timers;
      }
    CHECK(timers == ph::kZeroTimerChainMax);   // 64 delivered; the 65th is refused
  }
}

TEST_CASE("policy interface: timer rules that did not change, and the subscription", "[rrm][policy]") {
  SECTION("a layer timer still needs a delay of 1 us or more") {
    RunSpec s = default_spec(50000);
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 1, .t_conf = 5000, .period_us = kT}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView&) {
      CHECK(ctx.set_timer(0, 1) == AS::ERR_OUT_OF_RANGE);
      CHECK(ctx.set_timer(1, 2) == AS::OK);
    };
    Harness h(s);
    h.run();
    CHECK(calls_at(h, 5001) == std::vector<std::string>{"L1 on_timer 0"});
  }
  SECTION("set_timer without the TIMER event") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.tracks = {{.id = 1, .t_conf = 5000, .period_us = kT}};
    s.script.pol.layers = kL1;
    s.script.pol.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
    s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView&) {
      CHECK(ctx.set_timer(0, 1) == AS::ERR_NOT_SUBSCRIBED);
      CHECK(ctx.set_timer(10, 1) == AS::ERR_NOT_SUBSCRIBED);
    };
    s.script.pol.init = [](pl::InitContext& ctx) {
      CHECK(ctx.set_timer(pl::Layer::L1, 10, 1) == AS::ERR_NOT_SUBSCRIBED);
    };
    Harness h(s);
    h.run();
    CHECK(h.count("PLUGIN_TIMER") == 0);
  }
}

// ---------------------------------------------------------------------------------------------------- order

namespace {
// The scenario of TV-RRM-014 case 1 with search frames: confirmation, look ends, a deletion, frames and a timer.
RunSpec order_spec() {
  RunSpec s = default_spec(2100000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"};
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 700000, .dwells_per_frame = 2, .phase_us = 3};
  s.tracks = {{.id = 3, .t_conf = 0, .period_us = 1000000},
              {.id = 7, .t_conf = 1999000, .period_us = 250000, .init_track = true},
              {.id = 9, .t_conf = 1999500, .period_us = 1000000}};
  s.tm_ticks[2000000] = {{3, EndReason::COVARIANCE}};
  return s;
}
}  // namespace

TEST_CASE("policy.order: the default is the order of the layer interfaces", "[rrm][policy]") {
  RunSpec a = order_spec();
  Harness ha(a);
  ha.run();
  RunSpec b = order_spec();   // the same list as policy.order: routed delivery, the same calls and records
  b.host.order = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL3-v1"};
  Harness hb(b);
  hb.run();
  REQUIRE(ha.trace.size() == hb.trace.size());
  for (std::size_t i = 0; i < ha.trace.size(); ++i) {
    const Row& x = ha.trace[i];
    const Row& y = hb.trace[i];
    INFO("row " << i << " " << x.token << " " << x.tag);
    const bool same = x.token == y.token && x.t == y.t && x.job == y.job && x.track == y.track && x.i1 == y.i1 &&
                      x.i2 == y.i2 && x.reason == y.reason && x.tag == y.tag;
    REQUIRE(same);
  }
  CHECK(hb.host().explicit_order() == b.host.order);
  CHECK(ha.host().explicit_order().empty());
  // The layer order itself, as v1.0.0 delivers it.
  const std::vector<std::string> at = calls_at(ha, 2000000);
  const std::vector<std::string> want = {"L3 on_track_confirmed 7", "L1 on_track_confirmed 7",
                                         "EVAL check_at_termination 3", "L1 on_track_deleted 3",
                                         "L2 on_track_deleted 3", "L3 on_track_deleted 3"};
  REQUIRE(at.size() >= want.size());
  CHECK(std::vector<std::string>(at.begin(), at.begin() + static_cast<std::ptrdiff_t>(want.size())) == want);
}

TEST_CASE("policy.order changes the call order of the plug-ins", "[rrm][policy]") {
  RunSpec s = order_spec();
  s.host.order = {"ALG-EXT-TL3-v1", "ALG-EXT-TL2-v1", "ALG-EXT-TL1-v1"};
  Harness h(s);
  h.run();
  const std::vector<std::string> at = calls_at(h, 2000000);
  // The admission owner stays first at a confirmation; the deletion follows policy.order.
  const std::vector<std::string> want = {"L3 on_track_confirmed 7", "L1 on_track_confirmed 7",
                                         "EVAL check_at_termination 3", "L3 on_track_deleted 3",
                                         "L2 on_track_deleted 3", "L1 on_track_deleted 3"};
  REQUIRE(at.size() >= want.size());
  CHECK(std::vector<std::string>(at.begin(), at.begin() + static_cast<std::ptrdiff_t>(want.size())) == want);
  // Look end: L3 before L1; frame: L3 before L2.
  const std::vector<std::string> end0 = calls_at(h, 1000);
  REQUIRE(end0.size() >= 2);
  CHECK(end0[0] == "L3 on_look_complete 3");
  CHECK(end0[1] == "L1 on_look_complete 3");
  std::vector<std::string> frame;
  for (const std::string& c : calls_at(h, 3))
    if (c.find("on_frame") != std::string::npos) frame.push_back(c);
  CHECK(frame == std::vector<std::string>{"L3 on_frame 0", "L2 on_frame 0"});
  CHECK(h.host().explicit_order() == s.host.order);
}

TEST_CASE("policy.order with two policy-interface plug-ins", "[rrm][policy]") {
  for (const bool swapped : {false, true}) {
    INFO("swapped " << swapped);
    RunSpec s = default_spec(150000);
    s.plugins = {"ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
    s.tracks = {{.id = 1, .t_conf = 1000, .period_us = kT}};
    s.script.pol.layers = kL1;
    s.script.pol.events = PE::TRACK_CONFIRMED | PE::LOOK_END;
    revisit_policy(s.script.pol);
    s.script.pol2.layers = kL2;
    s.script.pol2.events = PE::TRACK_CONFIRMED | PE::LOOK_END;
    if (swapped) s.host.order = {"ALG-EXT-TU2-v1", "ALG-EXT-TU-v1"};
    Harness h(s);
    h.run();
    std::vector<std::string> conf, end;
    for (const std::string& c : calls_at(h, 1000))
      if (c.find("on_track_confirmed") != std::string::npos) conf.push_back(c);
    for (const std::string& c : calls_at(h, 2000))
      if (c.find("on_look_end") != std::string::npos) end.push_back(c);
    if (swapped) {
      CHECK(conf == std::vector<std::string>{"P2 on_track_confirmed 1", "P on_track_confirmed 1"});
      CHECK(end == std::vector<std::string>{"P2 on_look_end outcome 1", "P on_look_end outcome 1"});
    } else {
      CHECK(conf == std::vector<std::string>{"P on_track_confirmed 1", "P2 on_track_confirmed 1"});
      CHECK(end == std::vector<std::string>{"P on_look_end outcome 1", "P2 on_look_end outcome 1"});
    }
    CHECK(calls_named(h, "P2 key", 1) >= 1);   // the L2 owner of the policy interface decides the dispatch
  }
}

TEST_CASE("policy.order must name every plug-in once", "[rrm][policy]") {
  for (const std::vector<std::string>& bad :
       {std::vector<std::string>{"ALG-EXT-TL1-v1"}, std::vector<std::string>{"ALG-EXT-TL1-v1", "ALG-EXT-TL1-v1"},
        std::vector<std::string>{"ALG-EXT-TL1-v1", "ALG-EXT-TL3-v1"}}) {
    RunSpec s = default_spec(1000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"};
    s.host.order = bad;
    try {
      Harness h(s);
      FAIL("no RunAbort");
    } catch (const sim::core::RunAbort& a) {
      CHECK(a.error().rule == "PLUGIN_META");
    }
  }
}

TEST_CASE("policy interface: metadata checks at construction", "[rrm][policy]") {
  RunSpec s = default_spec(1000);
  s.plugins = {"ALG-EXT-TU-v1"};
  s.script.pol.layers = kL1;
  s.script.pol.events = 0x80;   // not an event
  try {
    Harness h(s);
    FAIL("no RunAbort");
  } catch (const sim::core::RunAbort& a) {
    CHECK(a.error().rule == "PLUGIN_META");
  }
}

// ------------------------------------------------------------------------------------------ admission: recipients

namespace {
// The on_track_confirmed calls for `track` at time t, in call order.
std::vector<std::string> confirmations_at(const Harness& h, Time t, TrackId track) {
  std::vector<std::string> out;
  for (const Row& r : h.trace)
    if (r.t == t && r.token == "CALL" && r.track == track && r.tag.find("on_track_confirmed") != std::string::npos)
      out.push_back(r.tag);
  return out;
}
}  // namespace

TEST_CASE("policy interface: every other confirmation recipient is called when a deferred track is admitted",
          "[rrm][policy]") {
  for (const bool ordered : {false, true}) {
    // 0 accepted at once, 1 deferred then admitted, 2 deferred to the time limit, 3 rejected, 4 deferred then rejected
    for (const int how : {0, 1, 2, 3, 4}) {
      INFO("policy.order " << ordered << ", case " << how);
      RunSpec s = defer_spec(300000);
      s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
      s.host.admission_defer_max_us = 25000;
      if (ordered) s.host.order = {"ALG-EXT-TU2-v1", "ALG-EXT-TU-v1", "ALG-EXT-TL1-v1"};
      PolicyScript& p = s.script.pol;   // the owner of L3
      p.layers = kL3;
      p.events = PE::TRACK_CONFIRMED | PE::LOOK_END;
      s.script.pol2.layers = kL2;       // owns L2 and observes the confirmations
      s.script.pol2.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
      bool decided = false;
      p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
        if (v.id != 2) return;
        if (how == 1 || how == 2 || how == 4) REQUIRE(ctx.defer_admission(2) == AS::OK);
        if (how == 3) REQUIRE(ctx.reject(2) == AS::OK);
      };
      p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome*) {
        if (decided) return;
        decided = true;
        if (how == 1) REQUIRE(ctx.admit(2) == AS::OK);
        if (how == 4) REQUIRE(ctx.reject(2) == AS::OK);
      };
      Harness h(s);
      h.run();
      const Time admitted = how == 0 ? 500 : (how == 1 ? 1000 : (how == 2 ? 25500 : -1));
      CHECK(calls_named(h, "P on_track_confirmed", 2) == 1);   // the plug-in that had the offer: once, at 500
      CHECK(call_time(h, "P on_track_confirmed", 2) == 500);
      for (const char* other : {"P2 on_track_confirmed", "L1 on_track_confirmed"}) {
        INFO(other);
        CHECK(calls_named(h, other, 2) == (admitted < 0 ? 0u : 1u));
        CHECK(call_time(h, other, 2) == admitted);
      }
      if (admitted >= 0) {   // the order of the confirmation route at the admission microsecond
        std::vector<std::string> got = confirmations_at(h, admitted, 2);
        got.erase(std::remove(got.begin(), got.end(), std::string("P on_track_confirmed")), got.end());
        CHECK(got == (ordered ? std::vector<std::string>{"P2 on_track_confirmed", "L1 on_track_confirmed"}
                              : std::vector<std::string>{"L1 on_track_confirmed", "P2 on_track_confirmed"}));
      }
      CHECK(timeout_rows(h) == (how == 2 ? 1u : 0u));
      // What the evaluator is told: the deferral at the confirmation, the admission at its time; nothing else.
      const bool deferred = how == 1 || how == 2 || how == 4;
      CHECK(calls_named(h, "EVAL policy_action DEFER", 2) == (deferred ? 1u : 0u));
      CHECK(call_time(h, "EVAL policy_action DEFER", 2) == (deferred ? 500 : -1));
      CHECK(calls_named(h, "EVAL policy_action ADMIT", 2) == ((how == 1 || how == 2) ? 1u : 0u));
      CHECK(call_time(h, "EVAL policy_action ADMIT", 2) == ((how == 1 || how == 2) ? admitted : -1));
      CHECK(calls_named(h, "EVAL policy_action REJECT", 2) == ((how == 3 || how == 4) ? 1u : 0u));
      CHECK(call_time(h, "EVAL policy_action REJECT", 2) == (how == 3 ? 500 : (how == 4 ? 1000 : -1)));
      CHECK(calls_named(h, "EVAL policy_action DEFER", 1) + calls_named(h, "EVAL policy_action ADMIT", 1) == 0);
    }
  }
}

TEST_CASE("policy interface: confirmation after a deferral with policy-interface plug-ins on both sides",
          "[rrm][policy]") {
  SECTION("the L1 owner is another policy-interface plug-in") {
    RunSpec s = defer_spec(300000);
    s.plugins = {"ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
    PolicyScript& p = s.script.pol;    // L3
    p.layers = kL3;
    p.events = PE::TRACK_CONFIRMED | PE::LOOK_END;
    PolicyScript& q = s.script.pol2;   // L1
    q.layers = kL1;
    q.events = PE::TRACK_CONFIRMED | PE::LOOK_END;
    revisit_policy(q);
    bool decided = false;
    p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      if (v.id == 2) REQUIRE(ctx.defer_admission(2) == AS::OK);
    };
    p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome*) {
      if (decided) return;
      decided = true;
      REQUIRE(ctx.admit(2) == AS::OK);
    };
    Harness h(s);
    h.run();
    CHECK(calls_named(h, "P on_track_confirmed", 2) == 1);
    CHECK(calls_named(h, "P2 on_track_confirmed", 2) == 1);
    CHECK(call_time(h, "P2 on_track_confirmed", 2) == 1000);
    std::size_t requests = 0;
    for (const Row& r : h.trace) {
      if (r.token != "JOB_REQUEST" || r.track != 2) continue;
      CHECK(r.t >= 1000);
      ++requests;
    }
    CHECK(requests >= 1);
  }
  SECTION("one plug-in owns L1 and L3: no second hook for it, one hook for an observer") {
    RunSpec s = defer_spec(300000);
    s.plugins = {"ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
    PolicyScript& p = s.script.pol;
    p.layers = static_cast<pl::LayerMask>(kL1 | kL3);
    s.script.pol2.layers = kL2;
    s.script.pol2.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
    bool decided = false;
    p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      if (v.id == 2) {
        REQUIRE(ctx.defer_admission(2) == AS::OK);
        return;
      }
      REQUIRE(ctx.admit(v.id) == AS::OK);
      REQUIRE(periodic(ctx, v.id).status == AS::OK);
    };
    p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
      if (o != nullptr) REQUIRE(periodic(ctx, o->track_id).status == AS::OK);
      if (decided) return;
      decided = true;
      REQUIRE(ctx.admit(2) == AS::OK);
      REQUIRE(periodic(ctx, 2).status == AS::OK);
    };
    Harness h(s);
    h.run();
    CHECK(calls_named(h, "P on_track_confirmed", 2) == 1);
    CHECK(call_time(h, "P on_track_confirmed", 2) == 500);
    CHECK(calls_named(h, "P2 on_track_confirmed", 2) == 1);
    CHECK(call_time(h, "P2 on_track_confirmed", 2) == 1000);
    CHECK(calls_named(h, "P2 on_track_confirmed", 1) == 1);
    CHECK(call_time(h, "P2 on_track_confirmed", 1) == 0);
  }
}

TEST_CASE("policy interface: an explicit admission makes the time limit of the deferral stale", "[rrm][policy]") {
  RunSpec s = defer_spec(300000);   // the run goes far past the limit time 25 500
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1"};
  s.host.admission_defer_max_us = 25000;
  PolicyScript& p = s.script.pol;
  p.layers = kL3;
  p.events = PE::TRACK_CONFIRMED | PE::LOOK_END;
  bool decided = false;
  p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
    if (v.id == 2) REQUIRE(ctx.defer_admission(2) == AS::OK);
  };
  p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome*) {
    if (decided) return;
    decided = true;
    REQUIRE(ctx.admit(2) == AS::OK);   // at 1000
  };
  Harness h(s);
  h.run();
  CHECK(timeout_rows(h) == 0);
  CHECK(h.count("W-PLG") == 0);
  const ph::AdmissionStats& st = h.host().admission_stats();
  CHECK(st.deferred == 1);
  CHECK(st.admitted == 1);
  CHECK(st.auto_admitted == 0);
  CHECK(calls_named(h, "L1 on_track_confirmed", 2) == 1);   // no second admission at the limit time
  CHECK(call_time(h, "L1 on_track_confirmed", 2) == 1000);
  CHECK(calls_at(h, 25500).empty());
}

TEST_CASE("policy interface: the end of a deferred track is told only to the plug-in that had the offer",
          "[rrm][policy]") {
  RunSpec s = defer_spec(300000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
  s.tm_ticks[10000] = {{2, EndReason::COVARIANCE}};    // ends while its admission is deferred
  s.tm_ticks[150000] = {{1, EndReason::COVARIANCE}};   // an admitted track
  PolicyScript& p = s.script.pol;   // L3
  p.layers = kL3;
  p.events = PE::TRACK_CONFIRMED | PE::TRACK_DELETED;
  p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
    if (v.id == 2) REQUIRE(ctx.defer_admission(2) == AS::OK);
  };
  s.script.pol2.layers = kL2;       // a subscriber that never saw track 2
  s.script.pol2.events = static_cast<pl::EventMask>(PE::TRACK_DELETED);
  Harness h(s);
  h.run();
  CHECK(calls_named(h, "P on_track_deleted", 2) == 1);
  CHECK(call_time(h, "P on_track_deleted", 2) == 10000);
  CHECK(calls_named(h, "P2 on_track_deleted", 2) == 0);
  CHECK(calls_named(h, "L1 on_track_deleted", 2) == 0);
  for (const char* who : {"L1 on_track_deleted", "P on_track_deleted", "P2 on_track_deleted"}) {
    INFO(who);
    CHECK(calls_named(h, who, 1) == 1);
    CHECK(call_time(h, who, 1) == 150000);
  }
  // TimelineView::deleted_tracks holds the admitted track only.
  const std::span<const pl::DeletedTrack> gone = h.host().timeline().deleted_tracks();
  REQUIRE(gone.size() == 1);
  CHECK(gone[0].id == 1);
  CHECK(gone[0].t_us == 150000);
  CHECK(h.host().admission_stats().ended == 1);
}

// ------------------------------------------------------------------------- a recipient ends the track of the event

TEST_CASE("policy.order: a recipient that sheds the track inside a look-end or discard delivery", "[rrm][policy]") {
  SECTION("look end, the stock EDF plug-in after the shedding plug-in, STRICT") {
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EDF-v1", "ALG-EXT-TU-v1"};
    s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {100000}, {1});
    s.host.may_change = all_changes();
    s.host.order = {"ALG-EXT-TU-v1", "ALG-EDF-v1"};
    s.tracks = {{.id = 1, .t_conf = 2000, .s_prev = 0}};
    PolicyScript& p = s.script.pol;
    p.layers = kL3;
    p.events = PE::LOOK_END | PE::TRACK_DELETED;
    p.look_end = [](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
      if (o != nullptr && !o->deleted) REQUIRE(ctx.drop(o->track_id) == AS::OK);
    };
    Harness h(s);
    REQUIRE_NOTHROW(h.run());   // a look request for the track that just ended would stop the run
    CHECK(h.count("TRACK_SHED") == 1);
    CHECK(h.count("PLUGIN_ERROR") == 0);
    CHECK(h.count("JOB_REQUEST") == 1);
    CHECK(calls_named(h, "P on_track_deleted", 1) == 1);
    CHECK(call_time(h, "P on_track_deleted", 1) == 101000);
  }
  SECTION("look end, a layer L1 after the shedding plug-in: the deletion hook and no look-complete hook") {
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1"};
    s.host.may_change = all_changes();
    s.host.order = {"ALG-EXT-TU-v1", "ALG-EXT-TL1-v1"};
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = kT}};
    PolicyScript& p = s.script.pol;
    p.layers = kL3;
    p.events = PE::LOOK_END | PE::TRACK_DELETED;
    p.look_end = [](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
      if (o != nullptr && !o->deleted) REQUIRE(ctx.drop(o->track_id) == AS::OK);
    };
    Harness h(s);
    REQUIRE_NOTHROW(h.run());
    CHECK(calls_at(h, 1000) ==
          std::vector<std::string>{"P on_look_end outcome 1", "EVAL policy_action SHED 1",
                                   "EVAL check_at_termination 1", "P on_track_deleted 1", "L1 on_track_deleted 1"});
    CHECK(calls_named(h, "L1 on_look_complete", 1) == 0);
    CHECK(h.count("JOB_REQUEST") == 1);
  }
  SECTION("look end, the track deleted by the tracker: every recipient still gets the outcome") {
    RunSpec s = default_spec(300000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1"};
    s.host.order = {"ALG-EXT-TU-v1", "ALG-EXT-TL1-v1"};
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = kT}};
    s.delete_at_look_end[1] = EndReason::COUNT_K;
    s.script.pol.layers = kL3;
    s.script.pol.events = PE::LOOK_END | PE::TRACK_DELETED;
    Harness h(s);
    REQUIRE_NOTHROW(h.run());
    CHECK(calls_at(h, 1000) ==
          std::vector<std::string>{"EVAL check_at_termination 1", "P on_look_end outcome 1", "L1 on_look_complete 1",
                                   "P on_track_deleted 1", "L1 on_track_deleted 1"});
  }
  SECTION("a discarded job: the later recipient gets the deletion hook only") {
    for (const char* l1 : {"ALG-EXT-TL1-v1", "ALG-EDF-v1"}) {
      INFO(l1);
      RunSpec s = default_spec(1000000);
      s.rrm.overload = rrm::OverloadVariant::SKIP;   // the job expires at its deadline: the block holds the beam
      s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 0, .block_us = 600000,
                      .block_period_us = 10000000};
      s.plugins = {l1, "ALG-EXT-TU-v1"};
      s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {250000}, {1});
      s.host.may_change = all_changes();
      s.host.order = {"ALG-EXT-TU-v1", l1};
      s.tracks = {{.id = 1, .t_conf = 2000, .period_us = 250000, .s_prev = 0}};
      PolicyScript& p = s.script.pol;
      p.layers = kL3;
      p.events = PE::JOB_DISCARDED | PE::TRACK_DELETED;
      p.discarded = [](pl::PolicyContext& ctx, const pl::JobView& j) { REQUIRE(ctx.drop(j.track) == AS::OK); };
      Harness h(s);
      REQUIRE_NOTHROW(h.run());
      CHECK(calls_named(h, "P on_job_discarded", 1) == 1);
      CHECK(call_time(h, "P on_job_discarded", 1) == 500000);
      CHECK(h.count("TRACK_SHED") == 1);
      CHECK(h.count("PLUGIN_ERROR") == 0);
      CHECK(h.count("JOB_REQUEST") == 1);
      CHECK(calls_named(h, "P on_track_deleted", 1) == 1);
      if (std::string(l1) == "ALG-EXT-TL1-v1") {
        CHECK(calls_named(h, "L1 on_job_discarded", 1) == 0);
        CHECK(calls_named(h, "L1 on_track_deleted", 1) == 1);
      }
    }
  }
}

// ------------------------------------------------------------------------------ stock EDF after a deferred admission

TEST_CASE("ALG-EDF-v1 after a deferred admission under SKIP: a window that has passed starts at the admission",
          "[rrm][policy][edf]") {
  // Period 100 000, last host look at 0: the window of EQ-09-001 is [100 000, 200 000).
  for (const int how : {0, 1, 2}) {   // 0 admit at 250 000, 1 the time limit at 250 000, 2 admit at 150 000
    INFO("case " << how);
    RunSpec s = default_spec(300000);
    s.rrm.overload = rrm::OverloadVariant::SKIP;
    s.plugins = {"ALG-EDF-v1", "ALG-EXT-TU-v1"};
    s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {100000}, {1});
    s.host.may_change = all_changes();
    s.tracks = {{.id = 1, .t_conf = 1000, .s_prev = 0}};
    const Time t_admit = how == 2 ? 150000 : 250000;
    if (how == 1) s.host.admission_defer_max_us = t_admit - 1000;
    PolicyScript& p = s.script.pol;
    p.layers = kL3;
    p.events = PE::TRACK_CONFIRMED | PE::TIMER;
    p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.defer_admission(v.id) == AS::OK);
      if (how != 1) REQUIRE(ctx.set_timer(t_admit - ctx.now(), 1) == AS::OK);
    };
    p.timer = [](pl::PolicyContext& ctx, std::uint64_t) { REQUIRE(ctx.admit(1) == AS::OK); };
    Harness h(s);
    REQUIRE_NOTHROW(h.run());   // STRICT: a refused first request would stop the run
    CHECK(h.count("PLUGIN_ERROR") == 0);
    CHECK(timeout_rows(h) == (how == 1 ? 1u : 0u));
    std::size_t at_admission = 0;
    for (const Row& r : h.trace) {
      if (r.token != "JOB_REQUEST" || r.track != 1) continue;
      CHECK(r.t >= t_admit);
      if (r.t == t_admit) ++at_admission;
    }
    CHECK(at_admission == 1);
    REQUIRE(h.rrm().jobs().size() >= 1);
    const rrm::JobRecord& j = h.job(1);
    CHECK(j.track == 1);
    CHECK(j.mode == pl::ReleaseMode::EXPLICIT);
    CHECK(j.request_us == t_admit);
    if (how == 2) {   // the window is still open: EQ-09-001 as at an immediate admission
      CHECK(j.release_req_us == 100000);
      CHECK(j.deadline_us == 200000);
      CHECK(j.latest_start_us == 199999);
    } else {
      CHECK(j.release_req_us == 250000);
      CHECK(j.deadline_us == 350000);
      CHECK(j.latest_start_us == 349999);
    }
    CHECK(j.start_us == t_admit);
    CHECK(j.state == JS::DONE);
  }
}

TEST_CASE("a first EXPLICIT request without latest_start is accepted after a deferred admission, its window passed",
          "[rrm][policy]") {
  // The form of the first request of ALG-VKB-v1, ALG-WB-v1 and ALG-MWMR-v1 (EQ-09-001: r = s_ref + T, d = r + T, no
  // latest_start), here with T = 100 000 and the last host look at 0, admitted at 250 000: the host accepts it under
  // every overload variant; the job is released at once and is late from its request on.
  for (const rrm::OverloadVariant overload :
       {rrm::OverloadVariant::DEFER_MINREV, rrm::OverloadVariant::SKIP, rrm::OverloadVariant::CATCHUP}) {
    INFO("overload " << static_cast<int>(overload));
    RunSpec s = default_spec(300000);
    s.rrm.overload = overload;
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1"};
    s.host.may_change = all_changes();
    s.tracks = {{.id = 1, .t_conf = 1000, .period_us = kT, .s_prev = 0}};
    s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
      pl::LookRequest req;
      req.track = v.id;
      req.mode = pl::ReleaseMode::EXPLICIT;
      req.release_us = v.t_last_look_us + kT;
      req.deadline_us = req.release_us + kT;
      REQUIRE(ctx.request_look(req).status == AS::OK);
    };
    s.script.l1_complete = [](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
      if (o.deleted) return;
      pl::LookRequest req;
      req.track = o.track_id;
      req.mode = pl::ReleaseMode::EXPLICIT;
      req.release_us = o.t_start_us + kT;
      req.deadline_us = req.release_us + kT;
      REQUIRE(ctx.request_look(req).status == AS::OK);
    };
    PolicyScript& p = s.script.pol;
    p.layers = kL3;
    p.events = PE::TRACK_CONFIRMED | PE::TIMER;
    p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.defer_admission(v.id) == AS::OK);
      REQUIRE(ctx.set_timer(250000 - ctx.now(), 1) == AS::OK);
    };
    p.timer = [](pl::PolicyContext& ctx, std::uint64_t) { REQUIRE(ctx.admit(1) == AS::OK); };
    Harness h(s);
    REQUIRE_NOTHROW(h.run());   // STRICT
    CHECK(h.count("PLUGIN_ERROR") == 0);
    REQUIRE(h.rrm().jobs().size() >= 1);
    const rrm::JobRecord& j = h.job(1);
    CHECK(j.request_us == 250000);
    CHECK(j.release_req_us == 100000);
    CHECK(j.deadline_us == 200000);
    CHECK(j.start_us == 250000);
    CHECK(j.state == JS::DONE);
    CHECK(h.count("DEADLINE_MISS") == 1);
  }
}

// ---------------------------------------------------------------------------------------------- timers: the chain

TEST_CASE("policy interface: the zero-delay timer limit stops the run in both error modes, also when swallowed",
          "[rrm][policy]") {
  for (const ph::ErrorMode mode : {ph::ErrorMode::STRICT, ph::ErrorMode::LENIENT}) {
    for (const bool swallow : {false, true}) {
      INFO("mode " << static_cast<int>(mode) << ", swallow " << swallow);
      RunSpec s = default_spec(50000);
      s.plugins = {"ALG-EXT-TU-v1"};
      s.host.error_mode = mode;
      s.tracks = {{.id = 1, .t_conf = 5000, .period_us = kT}};
      PolicyScript& p = s.script.pol;
      p.layers = kL1;
      p.events = PE::TRACK_CONFIRMED | PE::TIMER;
      int swallowed = 0;
      p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView&) { REQUIRE(ctx.set_timer(0, 1000) == AS::OK); };
      p.timer = [&](pl::PolicyContext& ctx, std::uint64_t tag) {
        if (!swallow) {
          (void)ctx.set_timer(0, tag + 1);
          return;
        }
        try {
          (void)ctx.set_timer(0, tag + 1);
        } catch (...) {   // a plug-in that catches everything inside its hook
          ++swallowed;
        }
      };
      Harness h(s);
      bool aborted = false;
      try {
        h.run();
      } catch (const sim::core::RunAbort& a) {
        aborted = true;
        CHECK(a.error().cls == sim::core::ErrorClass::PLG);
        CHECK(a.error().rule == "PLUGIN_ZERO_TIMER_LIMIT");
        CHECK(a.error().t_us == 5000);
      }
      CHECK(aborted);
      CHECK(swallowed == (swallow ? 1 : 0));
      std::size_t timers = 0;
      for (const Row& r : h.trace)
        if (r.token == "CALL" && r.tag == "P on_timer") ++timers;
      CHECK(timers == ph::kZeroTimerChainMax);
      std::size_t limit_rows = 0;
      for (const Row& r : h.trace)
        if (r.token == "PLUGIN_ERROR" && r.reason == "ZERO_TIMER_LIMIT") ++limit_rows;
      CHECK(limit_rows == 1);
    }
  }
}

TEST_CASE("policy interface: the zero-delay timer chain continues through the hooks it causes", "[rrm][policy]") {
  // timer k drops track k; the deletion hook of track k sets the zero-delay timer k + 1: one causal chain.
  for (const bool over : {false, true}) {
    INFO("over the limit: " << over);
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.host.may_change = all_changes();
    const TrackId n_tracks = 70;
    for (TrackId i = 1; i <= n_tracks; ++i) s.tracks.push_back({.id = i, .t_conf = 1000});
    PolicyScript& p = s.script.pol;
    p.layers = static_cast<pl::LayerMask>(kL1 | kL3);
    p.events = PE::TRACK_CONFIRMED | PE::TIMER | PE::TRACK_DELETED;
    const std::uint64_t links = ph::kZeroTimerChainMax;
    p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
      if (v.id == 1) REQUIRE(ctx.set_timer(1000, 0) == AS::OK);   // a timer with a delay starts the chain at 2000
    };
    p.timer = [](pl::PolicyContext& ctx, std::uint64_t tag) {
      if (tag == 0) {
        REQUIRE(ctx.set_timer(0, 1) == AS::OK);
        return;
      }
      if (ctx.track(static_cast<TrackId>(tag)) != nullptr) REQUIRE(ctx.drop(static_cast<TrackId>(tag)) == AS::OK);
    };
    p.deleted = [&](pl::PolicyContext& ctx, TrackId id, EndReason) {
      if (id < links || over) (void)ctx.set_timer(0, id + 1);
    };
    Harness h(s);
    bool aborted = false;
    try {
      h.run();
    } catch (const sim::core::RunAbort& a) {
      aborted = true;
      CHECK(a.error().cls == sim::core::ErrorClass::PLG);
      CHECK(a.error().rule == "PLUGIN_ZERO_TIMER_LIMIT");
      CHECK(a.error().t_us == 2000);
    }
    CHECK(aborted == over);
    std::size_t zero_timers = 0;
    for (const Row& r : h.trace)
      if (r.token == "CALL" && r.tag == "P on_timer" && r.track != 0) {
        CHECK(r.t == 2000);
        ++zero_timers;
      }
    CHECK(zero_timers == links);         // 64 links pass; the 65th is refused
    CHECK(h.count("TRACK_SHED") == links);
  }
}

TEST_CASE("policy interface: zero-delay timers of two plug-ins and from the idle hook", "[rrm][policy]") {
  SECTION("same microsecond, two plug-ins: by plug-in index, then by creation") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
    s.host.order = {"ALG-EXT-TU2-v1", "ALG-EXT-TU-v1"};   // the plug-in with the higher index sets its timers first
    s.tracks = {{.id = 1, .t_conf = 5000, .period_us = kT}};
    s.script.pol.layers = kL1;    // plug-in index 0
    s.script.pol.events = PE::TRACK_CONFIRMED | PE::TIMER;
    s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView&) {
      REQUIRE(ctx.set_timer(0, 12) == AS::OK);
      REQUIRE(ctx.set_timer(0, 11) == AS::OK);
    };
    s.script.pol2.layers = kL2;   // plug-in index 1
    s.script.pol2.events = PE::TRACK_CONFIRMED | PE::TIMER;
    s.script.pol2.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView&) {
      REQUIRE(ctx.set_timer(0, 22) == AS::OK);
      REQUIRE(ctx.set_timer(0, 21) == AS::OK);
    };
    Harness h(s);
    h.run();
    CHECK(calls_at(h, 5000) ==
          std::vector<std::string>{"P2 on_track_confirmed 1", "P on_track_confirmed 1", "P on_timer 12",
                                   "P on_timer 11", "P2 on_timer 22", "P2 on_timer 21"});
  }
  SECTION("a zero-delay timer set in the idle hook runs before the next dispatch attempt") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = kT}};
    PolicyScript& p = s.script.pol;
    p.layers = kL1;
    p.events = PE::TRACK_CONFIRMED | PE::TIMER | PE::BEAM_IDLE;
    bool armed = false;
    p.idle = [&](pl::PolicyContext& ctx, Time) {
      if (armed) return;
      armed = true;
      REQUIRE(ctx.set_timer(0, 77) == AS::OK);
    };
    p.timer = [](pl::PolicyContext& ctx, std::uint64_t tag) {
      if (tag == 77) REQUIRE(periodic(ctx, 1).status == AS::OK);
    };
    Harness h(s);
    h.run();
    const std::vector<std::string> at0 = calls_at(h, 0);
    REQUIRE(at0.size() >= 3);
    CHECK(at0[0] == "P on_track_confirmed 1");
    CHECK(at0[1] == "P on_beam_idle 0");
    CHECK(at0[2] == "P on_timer 77");
    std::size_t timer = 0, start = 0;
    for (std::size_t i = 0; i < h.trace.size(); ++i) {
      if (h.trace[i].token == "CALL" && h.trace[i].tag == "P on_timer" && h.trace[i].track == 77) timer = i;
      if (h.trace[i].token == "LOOK_START" && h.trace[i].t == 0 && start == 0) start = i;
    }
    CHECK(timer != 0);
    CHECK(start > timer);   // the look requested by the timer starts in the same microsecond
  }
}

TEST_CASE("policy interface: a timer set in init follows the layer rule", "[rrm][policy]") {
  SECTION("with the TIMER event: a delay of 1 us or more, an owned layer") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.script.pol.layers = kL1;
    s.script.pol.events = static_cast<pl::EventMask>(PE::TIMER);
    s.script.pol.init = [](pl::InitContext& ctx) {
      CHECK(ctx.set_timer(pl::Layer::L1, 0, 7) == AS::ERR_OUT_OF_RANGE);          // no zero delay from init
      CHECK(ctx.set_timer(pl::Layer::L2, 0, 7) == AS::ERR_OUT_OF_RANGE);          // the delay is checked first
      CHECK(ctx.set_timer(pl::Layer::L2, 5, 8) == AS::ERR_FORBIDDEN_FOR_LAYER);   // a layer the plug-in does not own
      CHECK(ctx.set_timer(pl::Layer::L1, 5, 9) == AS::OK);
    };
    Harness h(s);
    h.run();
    CHECK(h.count("PLUGIN_TIMER") == 1);
    CHECK(calls_at(h, 5) == std::vector<std::string>{"P on_timer 9"});   // delivered through the policy interface
    CHECK(h.count("W-PLG") == 3);
  }
  SECTION("without the TIMER event: ERR_NOT_SUBSCRIBED before every other check") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1"};
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.script.pol.layers = kL1;
    s.script.pol.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
    s.script.pol.init = [](pl::InitContext& ctx) {
      CHECK(ctx.set_timer(pl::Layer::L1, 0, 1) == AS::ERR_NOT_SUBSCRIBED);
      CHECK(ctx.set_timer(pl::Layer::L2, 5, 1) == AS::ERR_NOT_SUBSCRIBED);
      CHECK(ctx.set_timer(pl::Layer::L1, 5, 1) == AS::ERR_NOT_SUBSCRIBED);
    };
    Harness h(s);
    h.run();
    CHECK(h.count("PLUGIN_TIMER") == 0);
    CHECK(h.count("W-PLG") == 3);
  }
}

// ------------------------------------------------------------------------------------------- permissions, continued

TEST_CASE("policy interface: the actions of the owned roles in the JOB_DISCARDED hook", "[rrm][policy]") {
  RunSpec s = default_spec(450000);
  s.rrm.overload = rrm::OverloadVariant::SKIP;   // the first job of track 1 expires: the block holds the beam
  s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 0, .block_us = 300000,
                  .block_period_us = 10000000};
  s.plugins = {"ALG-EXT-TU-v1"};
  s.host.may_change = all_changes();
  s.tracks = {{.id = 1, .t_conf = 2000, .period_us = kT}, {.id = 21, .t_conf = 3000, .period_us = kT}};
  PolicyScript& p = s.script.pol;
  p.layers = static_cast<pl::LayerMask>(kL1 | kL3);
  p.events = PE::TRACK_CONFIRMED | PE::JOB_DISCARDED;
  std::set<std::string> ok;
  int hooks = 0;
  p.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
    if (v.id != 1) return;
    REQUIRE(ctx.admit(1) == AS::OK);
    REQUIRE(periodic(ctx, 1).status == AS::OK);
  };
  p.discarded = [&](pl::PolicyContext& ctx, const pl::JobView& j) {
    if (hooks++ != 0) return;
    CHECK(j.track == 1);
    CHECK(j.state == JS::DISCARDED);
    CHECK_FALSE(ctx.pending_job(1).has_value());
    if (periodic(ctx, 1).status == AS::OK) ok.insert("request_look");
    if (const auto pend = ctx.pending_job(1)) {
      pl::PendingUpdate u;
      u.deadline_us = pend->deadline_us + 1;
      if (ctx.update_pending(1, u) == AS::OK) ok.insert("update_pending");
      if (ctx.cancel_pending(1) == AS::OK) ok.insert("cancel_pending");
    }
    if (ctx.drop(21) == AS::OK) ok.insert("drop");
  };
  Harness h(s);
  h.run();
  CHECK(hooks >= 1);
  CHECK(call_time(h, "P on_job_discarded", 1) == 102000);
  for (const char* action : {"request_look", "update_pending", "cancel_pending", "drop"}) {
    INFO(action);
    CHECK(ok.count(action) == 1);
  }
  CHECK(h.count("TRACK_SHED") == 1);
  CHECK(h.count("PLUGIN_ERROR") == 0);
}

TEST_CASE("policy interface: world permissions and the order of the checks", "[rrm][policy]") {
  SECTION("the owning role without the world permission: ERR_NOT_PERMITTED") {
    RunSpec s = defer_spec(50000);   // LENIENT
    s.host.may_change = 0;           // neither K, SHED nor REJECT
    s.plugins = {"ALG-EXT-TU-v1"};
    s.tracks.push_back({.id = 3, .t_conf = 600, .period_us = kT});
    s.tracks.push_back({.id = 4, .t_conf = 100, .period_us = kT});   // admitted, never looked at
    PolicyScript& p = s.script.pol;
    p.layers = static_cast<pl::LayerMask>(kL1 | kL3);
    p.events = PE::TRACK_CONFIRMED | PE::LOOK_END;
    int checked = 0;
    p.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      if (v.id == 1) {
        REQUIRE(ctx.admit(1) == AS::OK);
        REQUIRE(periodic(ctx, 1).status == AS::OK);
      } else if (v.id == 4) {
        return;                                                       // admitted when the hook returns
      } else if (v.id == 2) {
        CHECK(ctx.reject(2) == AS::ERR_NOT_PERMITTED);                // REJECT, the track being confirmed
        CHECK(ctx.admission_state(2) == pl::AdmissionState::OFFERED);
        CHECK(ctx.drop(4) == AS::ERR_NOT_PERMITTED);                  // SHED, an admitted track
        REQUIRE(ctx.defer_admission(2) == AS::OK);                    // needs no world permission
        ++checked;
      } else {
        REQUIRE(ctx.admit(3) == AS::OK);
        const pl::RequestResult r = ctx.request_look(
            pl::LookRequest{.track = 3, .mode = pl::ReleaseMode::PERIODIC, .period_us = kT, .k = 2});
        CHECK(r.status == AS::ERR_NOT_PERMITTED);                     // K: another dwell count than the declared one
        CHECK(r.job == 0);
        CHECK(periodic(ctx, 3).status == AS::OK);                     // the declared dwell count
        ++checked;
      }
    };
    p.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
      if (o != nullptr) (void)periodic(ctx, o->track_id);
      if (checked != 2) return;
      CHECK(ctx.reject(2) == AS::ERR_NOT_PERMITTED);                  // REJECT, a deferred track
      CHECK(ctx.admission_state(2) == pl::AdmissionState::DEFERRED);
      ++checked;
    };
    Harness h(s);
    h.run();
    CHECK(checked == 3);
    CHECK(h.count("TRACK_REJECT") + h.count("TRACK_SHED") == 0);
    std::size_t denied = 0;
    for (const Row& r : h.trace)
      if (r.token == "W-PLG" && r.reason == "ERR_NOT_PERMITTED") ++denied;
    CHECK(denied == 4);
  }
  SECTION("the role check comes before the target check") {
    RunSpec s = default_spec(50000);
    s.plugins = {"ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
    s.host.error_mode = ph::ErrorMode::LENIENT;
    s.host.may_change = all_changes();
    s.tracks = {{.id = 1, .t_conf = 1000, .period_us = kT}};
    s.script.pol.layers = kL1;
    s.script.pol.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
    s.script.pol2.layers = kL3;
    s.script.pol2.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
    int checked = 0;
    const TrackId none = 999;   // no such track
    s.script.pol.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
      CHECK(ctx.drop(none) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.reject(none) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.admit(none) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.defer_admission(none) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.cancel_pending(none) == AS::ERR_NO_TRACK);   // its own role: the target check
      CHECK(periodic(ctx, v.id).status == AS::OK);
      ++checked;
    };
    s.script.pol2.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView&) {
      CHECK(periodic(ctx, none).status == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.update_pending(none, pl::PendingUpdate{}) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.cancel_pending(none) == AS::ERR_FORBIDDEN_FOR_LAYER);
      CHECK(ctx.drop(none) == AS::ERR_NO_TRACK);             // its own role: the target check
      CHECK(ctx.admit(none) == AS::ERR_NO_TRACK);
      ++checked;
    };
    Harness h(s);
    h.run();
    CHECK(checked == 2);
  }
}

TEST_CASE("EDF shifts its SKIP window at the old deadline", "[rrm][policy][admission-fix]") {
  RunSpec s = default_spec(202000);
  s.rrm.overload = rrm::OverloadVariant::SKIP;
  s.plugins = {"ALG-EDF-v1", "ALG-EXT-TU-v1"};
  s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {kT}, {1});
  s.tracks = {{.id = 1, .t_conf = 1000, .s_prev = 0}};
  s.host.admission_defer_max_us = 2 * kT - 1000;
  s.script.pol.layers = kL3;
  s.script.pol.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
  s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.defer_admission(v.id) == AS::OK);
  };
  Harness h(s);
  REQUIRE_NOTHROW(h.run());
  const auto requests = h.rows("JOB_REQUEST");
  REQUIRE_FALSE(requests.empty());
  CHECK(std::count_if(requests.begin(), requests.end(), [](const Row& r) { return r.t == 2 * kT; }) == 1);
  const auto& j = h.job(requests.front().job);
  CHECK(j.kind == pl::JobKind::TRACK);
  CHECK(j.request_us == 2 * kT);
  CHECK(j.release_req_us == 2 * kT);
  CHECK(j.deadline_us == 3 * kT);
  CHECK(j.latest_start_us == 3 * kT - 1);
  CHECK(j.start_us == 2 * kT);
  CHECK(j.state == JS::DONE);
  CHECK(h.count("DEADLINE_MISS") == 0);
}

TEST_CASE("A deferred admission survives a drop in the admitting callback", "[rrm][policy][admission-fix]") {
  for (const auto mode : {ph::ErrorMode::STRICT, ph::ErrorMode::LENIENT}) {
    CAPTURE(static_cast<int>(mode));
    RunSpec s = default_spec(20000);
    s.host.may_change = all_changes();
    s.host.error_mode = mode;
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
    s.tracks = {{.id = 7, .t_conf = 1000}};
    s.script.pol.layers = kL3;
    s.script.pol.events = PE::TRACK_CONFIRMED | PE::TIMER | PE::TRACK_DELETED;
    s.script.pol2.layers = kL2;
    s.script.pol2.events = PE::TRACK_CONFIRMED | PE::TRACK_DELETED;
    s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.defer_admission(v.id) == AS::OK);
      REQUIRE(ctx.set_timer(100, 1) == AS::OK);
    };
    s.script.pol.timer = [](pl::PolicyContext& ctx, std::uint64_t tag) {
      if (tag == 1) {
        REQUIRE(ctx.admit(7) == AS::OK);
        CHECK(ctx.drop(7) == AS::ERR_ADMISSION_STATE);
        CHECK(ctx.admission_state(7) == pl::AdmissionState::ADMITTED);
        REQUIRE(ctx.set_timer(1, 2) == AS::OK);
      } else {
        REQUIRE(ctx.admission_state(7) == pl::AdmissionState::ADMITTED);
        REQUIRE(ctx.drop(7) == AS::OK);
      }
    };
    Harness h(s);
    if (mode == ph::ErrorMode::STRICT) {
      try {
        h.run();
        FAIL("the invalid drop must stop the run");
      } catch (const sim::core::RunAbort& e) {
        CHECK(e.error().rule == "PLUGIN_ERROR");
        CHECK(e.error().t_us == 1100);
      }
      const auto errors = h.rows("PLUGIN_ERROR");
      REQUIRE(errors.size() == 1);
      CHECK(errors[0].tag == "on_timer:drop");
      CHECK(errors[0].reason == "ERR_ADMISSION_STATE");
      CHECK(h.count("TRACK_SHED") == 0);
    } else {
      REQUIRE_NOTHROW(h.run());
      CHECK(h.host().admission_stats().admitted == 1);
      for (const char* tag : {"L1 on_track_confirmed", "P2 on_track_confirmed"}) {
        CHECK(calls_named(h, tag, 7) == 1);
        CHECK(call_time(h, tag, 7) == 1100);
      }
      for (const char* tag : {"L1 on_track_deleted", "P on_track_deleted", "P2 on_track_deleted"}) {
        CHECK(calls_named(h, tag, 7) == 1);
        CHECK(call_time(h, tag, 7) == 1101);
      }
      REQUIRE(h.rows("TRACK_SHED").size() == 1);
      CHECK(h.rows("TRACK_SHED").front().t == 1101);
    }
  }
}

TEST_CASE("Batched admissions preserve order and refresh each pending look", "[rrm][policy][admission-fix]") {
  RunSpec s = default_spec(10000);
  s.plugins = {"ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
  s.tracks = {{.id = 3, .t_conf = 30}, {.id = 8, .t_conf = 80}, {.id = 5, .t_conf = 50}};
  s.script.pol.layers = static_cast<pl::LayerMask>(kL1 | kL3);
  s.script.pol.events = PE::TRACK_CONFIRMED | PE::TIMER;
  s.script.pol2.layers = kL2;
  s.script.pol2.events = static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
  const std::vector<TrackId> order{8, 5, 3};
  s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
    REQUIRE(ctx.defer_admission(v.id) == AS::OK);
    if (v.id == 8) REQUIRE(ctx.set_timer(1000 - ctx.now(), 0) == AS::OK);
  };
  s.script.pol.timer = [&](pl::PolicyContext& ctx, std::uint64_t) {
    for (const TrackId id : order) REQUIRE(ctx.admit(id) == AS::OK);
    for (const TrackId id : order) {
      pl::LookRequest req;
      req.track = id;
      req.mode = pl::ReleaseMode::EXPLICIT;
      req.release_us = 20000 + id;
      req.deadline_us = 30000 + id;
      REQUIRE(ctx.request_look(req).status == AS::OK);
    }
  };
  std::vector<TrackId> observed;
  s.script.pol2.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView& v) {
    observed.push_back(v.id);
    CHECK(ctx.now() == 1000);
    CHECK(v.t_confirmed_us == 10 * v.id);
    REQUIRE(v.pending.has_value());
    CHECK(v.pending->release_us == 20000 + v.id);
    CHECK(v.pending->deadline_us == 30000 + v.id);
    CHECK_FALSE(v.pending->started);
  };
  Harness h(s);
  REQUIRE_NOTHROW(h.run());
  CHECK(observed == order);
  for (const TrackId id : order) CHECK(calls_named(h, "P on_track_confirmed", id) == 1);
}

namespace {
class EventRowSink final : public sim::core::IRecordSink {
 public:
  std::function<void(const sim::core::RowView&)> on_event;
  void row(sim::core::FileId file, const sim::core::RowView& row) override {
    if (file == sim::core::file_id::kEvents) on_event(row);
  }
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override {}
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override {}
  void row_close(sim::core::FileId, const sim::core::RowKey&) override {}
  void warn(std::string_view, Time, const sim::core::RowView&) override {}
};
}  // namespace

TEST_CASE("Deferred deletion emits a hook row only for a subscribed owner", "[rrm][policy][admission-fix]") {
  for (const bool subscribed : {false, true}) {
    CAPTURE(subscribed);
    RunSpec s = default_spec(5000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
    s.tracks = {{.id = 9, .t_conf = 1000}};
    s.tm_ticks[2000] = {{9, EndReason::COVARIANCE}};
    s.script.pol.layers = kL3;
    s.script.pol.events = subscribed ? PE::TRACK_CONFIRMED | PE::TRACK_DELETED
                                     : static_cast<pl::EventMask>(PE::TRACK_CONFIRMED);
    s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView& v) {
      REQUIRE(ctx.defer_admission(v.id) == AS::OK);
    };
    s.script.pol2.layers = kL2;
    s.script.pol2.events = static_cast<pl::EventMask>(PE::TRACK_DELETED);
    int csv_deletions = 0;
    EventRowSink sink;
    sink.on_event = [&](const sim::core::RowView& row) {
      if (std::get<std::string_view>(row.cells[2]) == "HOOK_TRACK_DELETED") ++csv_deletions;
    };
    s.bus = &sink;
    Harness h(s);
    h.run();
    CHECK(h.host().admission_stats().ended == 1);
    CHECK(csv_deletions == (subscribed ? 1 : 0));
    const auto rows = h.rows("HOOK_TRACK_DELETED");
    REQUIRE(rows.size() == (subscribed ? 1u : 0u));
    if (subscribed) {
      CHECK(rows.front().t == 2000);
      CHECK(rows.front().track == 9);
    }
    CHECK(calls_named(h, "P on_track_deleted", 9) == (subscribed ? 1u : 0u));
    CHECK(calls_named(h, "P2 on_track_deleted", 9) == 0);
    CHECK(calls_named(h, "L1 on_track_deleted", 9) == 0);
  }
}

namespace {
RunSpec timer_boundary_spec() {
  RunSpec s = default_spec(3000);
  s.plugins = {"ALG-EXT-TU-v1"};
  s.host.may_change = all_changes();
  s.tracks = {{.id = 7, .t_conf = 1000}};
  s.script.pol.layers = static_cast<pl::LayerMask>(kL1 | kL3);
  s.script.pol.events = PE::TRACK_CONFIRMED | PE::TIMER | PE::TRACK_DELETED;
  s.script.pol.confirmed = [](pl::PolicyContext& ctx, const sim::TrackView&) {
    REQUIRE(ctx.set_timer(0, 1) == AS::OK);
  };
  return s;
}

void require_timer_abort(Harness& h) {
  try {
    h.run();
    FAIL("expected a zero-delay chain overflow");
  } catch (const sim::core::RunAbort& error) {
    CHECK(error.error().cls == sim::core::ErrorClass::PLG);
    CHECK(error.error().rule == "PLUGIN_ZERO_TIMER_LIMIT");
    CHECK(error.error().t_us == 1000);
  }
}

// Simulate an events.csv write failure on the overflow diagnostic only.
struct DiagnosticWriteFailure {};
}  // namespace

TEST_CASE("Timer chains allow 64 links and identify the hook refusing link 65", "[rrm][policy][admission-fix]") {
  enum class End { At64, Timer, Deletion };
  for (const End end : {End::At64, End::Timer, End::Deletion}) {
    CAPTURE(static_cast<int>(end));
    RunSpec s = timer_boundary_spec();
    s.host.error_mode = ph::ErrorMode::LENIENT;
    std::vector<std::uint64_t> delivered;
    int caught = 0;
    s.script.pol.timer = [&](pl::PolicyContext& ctx, std::uint64_t link) {
      delivered.push_back(link);
      if (link < 64) {
        REQUIRE(ctx.set_timer(0, link + 1) == AS::OK);
      } else if (link == 64 && end == End::Timer) {
        for (int retry = 0; retry < 2; ++retry) {
          try {
            (void)ctx.set_timer(0, 65);
          } catch (const sim::core::RunAbort& error) {
            CHECK(error.error().rule == "PLUGIN_ZERO_TIMER_LIMIT");
            ++caught;
          }
        }
      } else if (link == 64 && end == End::Deletion) {
        REQUIRE(ctx.drop(7) == AS::OK);
      }
    };
    s.script.pol.deleted = [](pl::PolicyContext& ctx, TrackId, EndReason) { (void)ctx.set_timer(0, 65); };
    Harness h(s);
    if (end == End::At64) {
      REQUIRE_NOTHROW(h.run());
      CHECK(h.count("PLUGIN_ERROR") == 0);
    } else {
      require_timer_abort(h);
      const auto rows = h.rows("PLUGIN_ERROR");
      REQUIRE(rows.size() == 1);
      CHECK(rows.front().reason == "ZERO_TIMER_LIMIT");
      CHECK(rows.front().tag == (end == End::Timer ? "on_timer:set_timer" : "on_track_deleted:set_timer"));
    }
    REQUIRE(delivered.size() == 64);
    CHECK(delivered.front() == 1);
    CHECK(delivered.back() == 64);
    CHECK(caught == (end == End::Timer ? 2 : 0));
  }
}

TEST_CASE("65 sibling zero-delay timers all run", "[rrm][policy][admission-fix]") {
  RunSpec s = timer_boundary_spec();
  std::vector<std::uint64_t> requested, delivered;
  s.script.pol.confirmed = [&](pl::PolicyContext& ctx, const sim::TrackView&) {
    for (std::uint64_t tag = 1; tag <= 65; ++tag) {
      REQUIRE(ctx.set_timer(0, tag) == AS::OK);
      requested.push_back(tag);
    }
  };
  s.script.pol.timer = [&](pl::PolicyContext& ctx, std::uint64_t tag) {
    CHECK(ctx.now() == 1000);
    delivered.push_back(tag);
  };
  Harness h(s);
  REQUIRE_NOTHROW(h.run());
  CHECK(delivered.size() == 65);
  CHECK(delivered == requested);
  CHECK(h.count("PLUGIN_ERROR") == 0);
}

TEST_CASE("Timer overflow stays fatal when writing the diagnostic throws", "[rrm][policy][admission-fix]") {
  for (const auto mode : {ph::ErrorMode::STRICT, ph::ErrorMode::LENIENT}) {
    CAPTURE(static_cast<int>(mode));
    EventRowSink sink;
    sink.on_event = [](const sim::core::RowView& row) {
      if (std::get<std::string_view>(row.cells[2]) == "PLUGIN_ERROR") throw DiagnosticWriteFailure{};
    };
    auto s = timer_boundary_spec();
    s.host.error_mode = mode;
    s.bus = &sink;
    int caught = 0;
    s.script.pol.timer = [&](pl::PolicyContext& ctx, std::uint64_t link) {
      if (link <= 64) {
        try {
          (void)ctx.set_timer(0, link + 1);
        } catch (const DiagnosticWriteFailure&) {
          CHECK(link == 64);
          ++caught;
        }
      }
    };
    Harness h(s);
    require_timer_abort(h);
    CHECK(caught == 1);
    CHECK(h.count("PLUGIN_TIMER") == 64);
  }
}

TEST_CASE("Shedding skips the later LOOK_END subscriber and clears stock EDF state", "[rrm][policy][admission-fix]") {
  RunSpec s = default_spec(300000);
  s.plugins = {"ALG-EDF-v1", "ALG-EXT-TU-v1", "ALG-EXT-TU2-v1"};
  s.params["ALG-EDF-v1"] = edf_params("c1", {0.0}, {kT}, {1});
  s.host.order = {"ALG-EXT-TU-v1", "ALG-EDF-v1", "ALG-EXT-TU2-v1"};
  s.host.may_change = all_changes();
  s.tracks = {{.id = 7, .t_conf = 1000, .s_prev = 0}};
  s.script.pol.layers = kL3;
  s.script.pol2.layers = kL2;
  s.script.pol.events = s.script.pol2.events = PE::LOOK_END | PE::TRACK_DELETED;
  std::optional<sim::LookOutcome> original;
  s.script.pol.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome* o) {
    if (original) return;
    REQUIRE(o != nullptr);
    REQUIRE_FALSE(o->deleted);
    original = *o;
    REQUIRE(ctx.drop(o->track_id) == AS::OK);
  };
  // EDF's deletion callback only erases private state. Replay the original completion one microsecond later,
  // after deletion delivery. EDF would use a retained entry to request the dead track and abort in STRICT.
  ph::PluginHost* host = nullptr;
  s.script.pol2.deleted = [&](pl::PolicyContext& ctx, TrackId id, EndReason why) {
    REQUIRE(id == 7);
    REQUIRE(why == EndReason::SHED);
    REQUIRE(original.has_value());
    host->hook_look_complete(*original, ctx.now() + 1);
  };
  std::vector<Time> later_look_ends;
  s.script.pol2.look_end = [&](pl::PolicyContext& ctx, const pl::JobView&, const sim::LookOutcome*) {
    later_look_ends.push_back(ctx.now());
  };
  Harness h(s);
  host = &h.host();
  REQUIRE_NOTHROW(h.run());
  CHECK(call_time(h, "P on_track_deleted", 7) == 101000);
  CHECK(call_time(h, "P2 on_track_deleted", 7) == 101000);
  CHECK(later_look_ends == std::vector<Time>{101001});
  CHECK(h.count("JOB_REQUEST") == 1);
  CHECK(h.count("PLUGIN_ERROR") == 0);
}
