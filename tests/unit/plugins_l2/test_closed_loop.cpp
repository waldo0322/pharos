// SPDX-License-Identifier: MIT
// tests/unit/plugins_l2/test_closed_loop.cpp: one closed loop per plug-in on the rrm unit's test harness
// (tests/unit/rrm/harness.*, the CH08 8.16.1 harness on the kernel engine): the dispatch order of the run is the one
// the plug-in's equation gives at every dispatch.
//
// SPEC-GAP (test only): the rrm harness hosts only the plug-ins of its own registration table. The plug-in under test
// is therefore an object of its own registration (made by its factory and initialised with its ParamSet), and the
// harness's generic L2 test plug-in of the same L2 mode (ALG-EXT-TL2-v1 KEY, ALG-EXT-TL2S-v1 SELECT) forwards the
// host's key / select_next calls to it, with the host's own ReadContext / L2SelectContext. The host-side path is the
// product one: the resource manager calls the key for every eligible job and appends (d, r, JobId) (CH08 EQ-08-013),
// or calls select_next once per dispatch with the eligible set in ascending JobId (CH08 Algorithm 8.4).
//
// Every check recomputes the expectation from the run's job records, independently of the plug-in: the eligible set
// at each dispatch, the key of EQ-09-005, EQ-09-006 / EQ-09-008 or EQ-09-060, and the HPEDF ranks of EQ-09-061 -
// EQ-09-064 by pairwise counting (as vf_hpedf_dm.py does), with N^H counted from the started picks.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "plugins/dm/dm.hpp"
#include "plugins/hpedf/hpedf.hpp"
#include "plugins/wedd/wedd.hpp"
#include "plugins/wmdd/wmdd.hpp"
#include "unit/plugins_l2/l2_test_util.hpp"
#include "unit/rrm/harness.hpp"

using namespace l2test;
using rrmtest::Harness;
using rrmtest::RunSpec;
using rrmtest::TrackSpec;
using sim::control::rrm::JobRecord;
using sim::core::DispatchResult;
using K = sim::plugin::JobKind;

namespace {

// n confirmed tracks with periods 100 - 200 ms, 1 - 5 dwells and class weights 1, 2, 3 (period, dwells and weight
// vary independently): 0.0225 of nominal utilisation per track on average, about 1.44 for 64 tracks, so that jobs
// queue, some start after their deadline (WEDD's negative branch) and the eligible sets mix execution times, weights
// and relative deadlines.
std::vector<TrackSpec> loaded_tracks(TrackId n) {
  const Time periods[] = {100000, 120000, 150000, 200000};
  const double weights[] = {1.0, 2.0, 3.0};
  std::vector<TrackSpec> v;
  for (TrackId i = 1; i <= n; ++i) {
    TrackSpec t;
    t.id = i;
    t.t_conf = 1000 * static_cast<Time>(i);
    t.period_us = periods[i % 4];
    t.k = static_cast<int>(1 + (i * 7) % 5);
    t.weight = weights[(i / 4) % 3];
    v.push_back(t);
  }
  return v;
}

struct KeyCall { Time t; JobId job; pl::DispatchKey key; };

// The jobs eligible at a dispatch at t (CH08 EQ-08-004), from the final records: released by t, not started before
// t, and ending by T_end (condition (4)). No job of these runs expires, is cancelled or is updated before its start,
// no block or fixed start exists, so conditions (3), (5), (6) hold.
std::set<JobId> eligible_at(const Harness& h, Time t) {
  std::set<JobId> out;
  const Time t_end = h.spec().rrm.t_end_us;
  for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) {
    const JobRecord& j = h.job(id);
    if (j.release_us <= t && (j.start_us == pl::kNoTime || j.start_us >= t) && t + j.exec_us <= t_end) out.insert(id);
  }
  return out;
}

bool npedf_before(const JobRecord& a, const JobRecord& b) {
  if (a.deadline_us != b.deadline_us) return a.deadline_us < b.deadline_us;
  if (a.release_us != b.release_us) return a.release_us < b.release_us;
  return a.id < b.id;
}

struct LoopStats {
  int dispatches = 0;        // dispatches that started a look with two or more eligible jobs
  int differs_from_edf = 0;  // of those, dispatches where the rule's pick is not the NP-EDF first job
};

// A KEY closed loop: run, then check every started look against the argmin of (kappa_ref, d, r, JobId).
template <class KappaRef>
LoopStats check_key_loop(const Harness& h, const std::vector<KeyCall>& calls, KappaRef kappa_ref) {
  LoopStats st;
  std::map<Time, std::vector<const KeyCall*>> by_t;
  for (const KeyCall& c : calls) by_t[c.t].push_back(&c);
  for (const Harness::DispatchObs& d : h.dispatch_log) {
    if (d.r != DispatchResult::STARTED || d.look == 0) continue;
    INFO("dispatch at " << d.t << ", look " << d.look);
    const std::set<JobId> want = eligible_at(h, d.t);
    std::set<JobId> got;
    for (const KeyCall* c : by_t[d.t]) {
      got.insert(c->job);
      const double ref = kappa_ref(h.job(c->job), d.t);
      CHECK(c->key.k0 == ref);   // the plug-in's key is the equation's value, bit for bit
      CHECK(c->key.k1 == 0.0);
    }
    CHECK(got == want);   // the host keyed exactly the eligible set
    const JobRecord* best = nullptr;
    const JobRecord* first = nullptr;
    for (JobId id : want) {
      const JobRecord& j = h.job(id);
      const double kj = kappa_ref(j, d.t);
      if (best == nullptr) best = &j;
      else {
        const double kb = kappa_ref(*best, d.t);
        if (kj < kb || (kj == kb && npedf_before(j, *best))) best = &j;
      }
      if (first == nullptr || npedf_before(j, *first)) first = &j;
    }
    REQUIRE(best != nullptr);
    CHECK(d.look == best->id);   // EQ-09-003
    if (want.size() >= 2) {
      ++st.dispatches;
      st.differs_from_edf += best->id != first->id ? 1 : 0;
    }
  }
  return st;
}

// CATCHUP (CH08 Algorithm 8.2): a late periodic job does not push the next release, so the overload builds a
// backlog and eligible jobs past their deadline occur (under DEFER-MINREV the deferral keeps every wait below T).
RunSpec key_spec(Time t_end) {
  RunSpec s = rrmtest::default_spec(t_end);
  s.rrm.overload = sim::control::rrm::OverloadVariant::CATCHUP;
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"};
  s.tracks = loaded_tracks(64);
  return s;
}

template <class P>
void forward_key(RunSpec& s, const P* p, std::vector<KeyCall>& calls) {
  s.script.l2_key = [p, &calls](const pl::ReadContext& ctx, const pl::JobView& j, Time now) {
    const pl::DispatchKey k = p->key(ctx, j, now);
    calls.push_back({now, j.id, k});
    return k;
  };
}

}  // namespace

TEST_CASE("ALG-WMDD-v1 closed loop: every dispatch starts the argmin of EQ-09-005", "[policies_l2][loop][wmdd]") {
  const Params none;
  const auto p = make_initialized<sim::plugins::wmdd::WmddPlugin>(sim_reg_wmdd, none);
  std::vector<KeyCall> calls;
  RunSpec s = key_spec(1500000);
  forward_key(s, p.get(), calls);
  Harness h(s);
  h.run();
  const LoopStats st = check_key_loop(h, calls, [](const JobRecord& j, Time t) {
    return static_cast<double>(std::max(j.exec_us, j.deadline_us - t)) / j.weight;
  });
  INFO(st.dispatches << " dispatches, " << st.differs_from_edf << " differ from NP-EDF");
  CHECK(st.dispatches > 100);
  CHECK(st.differs_from_edf > 0);
  CHECK(h.count("PLUGIN_ERROR") == 0);
}

TEST_CASE("ALG-WEDD-v1 closed loop, SIGN-AWARE and PLAIN: every dispatch starts the argmin of EQ-09-006",
          "[policies_l2][loop][wedd]") {
  std::map<bool, std::vector<JobId>> starts;   // plain -> started looks in order
  for (const bool plain : {false, true}) {
    INFO((plain ? "PLAIN" : "SIGN-AWARE"));
    Params ps;
    if (plain) ps.set_string("negative", "PLAIN");
    const auto p = make_initialized<sim::plugins::wedd::WeddPlugin>(sim_reg_wedd, ps);
    std::vector<KeyCall> calls;
    RunSpec s = key_spec(1500000);
    forward_key(s, p.get(), calls);
    Harness h(s);
    h.run();
    int negative = 0;
    const LoopStats st = check_key_loop(h, calls, [plain, &negative](const JobRecord& j, Time t) {
      const Time x = j.deadline_us - t;
      if (x < 0) ++negative;
      return plain || x >= 0 ? static_cast<double>(x) / j.weight : static_cast<double>(x) * j.weight;
    });
    INFO(st.dispatches << " dispatches, " << st.differs_from_edf << " differ from NP-EDF, " << negative
                       << " late keys");
    CHECK(st.dispatches > 100);
    CHECK(st.differs_from_edf > 0);
    CHECK(negative > 0);   // the loop reaches the deadline-passed branch of EQ-09-008
    for (const Harness::DispatchObs& d : h.dispatch_log)
      if (d.r == DispatchResult::STARTED && d.look != 0) starts[plain].push_back(d.look);
  }
  CHECK(starts[false] != starts[true]);   // the two weightings give different schedules on this load
}

TEST_CASE("ALG-DM-v1 closed loop with clamped EXPLICIT requests: every dispatch starts the argmin of EQ-09-060",
          "[policies_l2][loop][dm]") {
  const Params none;
  const auto p = make_initialized<sim::plugins::dm::DmPlugin>(sim_reg_dm, none);
  std::vector<KeyCall> calls;
  RunSpec s = key_spec(1500000);
  forward_key(s, p.get(), calls);
  // Every third track asks for its next look EXPLICIT 40 ms after the look end, earlier than s + T_min: the host
  // clamps the release and keeps the deadline (CH08 EQ-08-002), so d - r < d - r_req = T for those jobs.
  std::map<TrackId, std::pair<Time, int>> period_k;
  for (const TrackSpec& t : s.tracks) period_k[t.id] = {t.period_us, t.k};
  s.script.l1_complete = [period_k](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    if (o.deleted) return;
    if (o.track_id % 3 != 0) {
      rrmtest::harness_l1_request(ctx, o.track_id);
      return;
    }
    const auto [period, k] = period_k.at(o.track_id);
    pl::LookRequest r;
    r.track = o.track_id;
    r.mode = pl::ReleaseMode::EXPLICIT;
    r.release_us = ctx.now() + 40000;
    r.deadline_us = r.release_us + period;
    r.k = static_cast<std::int8_t>(k);
    REQUIRE(ctx.request_look(r).status == pl::ApiStatus::OK);
  };
  Harness h(s);
  h.run();
  const LoopStats st = check_key_loop(h, calls, [](const JobRecord& j, Time) {
    return static_cast<double>(j.deadline_us - j.release_req_us);
  });
  INFO(st.dispatches << " dispatches, " << st.differs_from_edf << " differ from NP-EDF");
  CHECK(st.dispatches > 100);
  CHECK(st.differs_from_edf > 0);
  int clamped_started = 0;
  for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) {
    const JobRecord& j = h.job(id);
    if (j.start_us != pl::kNoTime && j.release_req_us != j.release_us) ++clamped_started;
  }
  CHECK(clamped_started > 0);   // the key is taken from the requested release (9.3a.1)
  CHECK(h.count("CLAMP_MIN_REVISIT") > 0);
}

namespace {

struct SelectCall {
  Time t;
  std::vector<pl::JobView> eligible;
  std::map<TrackId, std::int32_t> misses;   // consecutive misses of the TRACK jobs' tracks at the call
  std::optional<JobId> sel;
};

bool view_before(const pl::JobView& a, const pl::JobView& b) {   // NP-EDF order (d, r, JobId)
  if (a.deadline_us != b.deadline_us) return a.deadline_us < b.deadline_us;
  if (a.release_us != b.release_us) return a.release_us < b.release_us;
  return a.id < b.id;
}

// EQ-09-061 - EQ-09-063 by pairwise counting; N^H from the started picks of earlier calls (EQ-09-064).
struct RefStats { int calls = 0, big = 0, differs = 0, miss_mode = 0; };
RefStats check_select_loop(const Harness& h, const std::vector<SelectCall>& calls,
                           const sim::plugins::hpedf::HpedfParams& prm) {
  RefStats st;
  std::map<TrackId, std::int64_t> started;   // N^H_i before the current call
  std::map<Time, JobId> look_at;
  for (const Harness::DispatchObs& d : h.dispatch_log)
    if (d.r == DispatchResult::STARTED && d.look != 0) look_at[d.t] = d.look;
  for (const SelectCall& c : calls) {
    INFO("select_next at " << c.t << " over " << c.eligible.size() << " jobs");
    ++st.calls;
    REQUIRE(c.sel.has_value());
    CHECK(std::is_sorted(c.eligible.begin(), c.eligible.end(),
                         [](const pl::JobView& a, const pl::JobView& b) { return a.id < b.id; }));
    std::set<JobId> got;
    for (const pl::JobView& j : c.eligible) got.insert(j.id);
    CHECK(got == eligible_at(h, c.t));
    const std::size_t n = c.eligible.size();
    std::vector<std::int64_t> p(n), m(n), nn(n), pi(n);
    for (std::size_t i = 0; i < n; ++i) {
      const pl::JobView& j = c.eligible[i];
      if (j.kind == K::INIT || j.kind == K::CONFIRM) p[i] = prm.prio_confirm;
      else if (j.kind == K::SEARCH) p[i] = prm.prio_search;
      else {
        const auto ms = c.misses.find(j.track);
        const auto ns = started.find(j.track);
        const bool miss = ms != c.misses.end() && ms->second >= 1 && ns != started.end() &&
                          ns->second > prm.miss_stable_looks;
        p[i] = miss ? prm.prio_miss : prm.prio_track;
        st.miss_mode += miss ? 1 : 0;
      }
    }
    for (std::size_t i = 0; i < n; ++i) {
      for (std::size_t q = 0; q < n; ++q) {
        const bool i_first = q == i || view_before(c.eligible[i], c.eligible[q]);   // J_i precedes or is J_q
        m[i] += i_first ? 1 : 0;
        nn[i] += (p[q] < p[i] || (p[q] == p[i] && i_first)) ? 1 : 0;
      }
      pi[i] = prm.chi * m[i] + (1000 - prm.chi) * nn[i];
    }
    std::size_t best = 0, first = 0;
    for (std::size_t i = 1; i < n; ++i) {
      if (pi[i] > pi[best] || (pi[i] == pi[best] && view_before(c.eligible[i], c.eligible[best]))) best = i;
      if (view_before(c.eligible[i], c.eligible[first])) first = i;
    }
    CHECK(*c.sel == c.eligible[best].id);
    CHECK(look_at[c.t] == *c.sel);   // the pick starts at this dispatch
    if (n >= 6) ++st.big;
    st.differs += best != first ? 1 : 0;
    // The pick started at this call's time: it counts from the next call on (deferred commit).
    const pl::JobView& pick = c.eligible[best];
    if (pick.kind == K::TRACK && h.job(pick.id).start_us == c.t) ++started[pick.track];
    for (const pl::JobView& j : c.eligible)
      if (j.kind == K::TRACK) started.try_emplace(j.track, 0);
  }
  return st;
}

}  // namespace

TEST_CASE("ALG-HPEDF-v1 closed loop with host jobs and misses: every pick is the argmax of EQ-09-063",
          "[policies_l2][loop][hpedf]") {
  for (const std::int64_t chi : {800, 0}) {
    INFO("chi^H = " << chi);
    Params ps;
    ps.set_int("k_permille", chi);
    auto p = make_initialized<sim::plugins::hpedf::HpedfPlugin>(sim_reg_hpedf, ps);
    std::vector<SelectCall> calls;
    RunSpec s = rrmtest::default_spec(2000000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
    s.tracks = loaded_tracks(40);
    // Eight tracks start as INIT tracks spread over the run: INIT and two CONFIRM host looks each (D_acq 200 ms),
    // competing with the loaded TRACK jobs; then they are tracks like the others.
    for (TrackId i = 41; i <= 48; ++i)
      s.tracks.push_back(TrackSpec{.id = i, .t_conf = 150000 * static_cast<Time>(i - 40), .period_us = 100000,
                                   .k = 2, .init_track = true, .host_looks = 3});
    // One look in three ends without a detection: consecutive misses of 1 and 2 occur.
    for (JobId id = 3; id < 2000; id += 3) s.miss_jobs.insert(id);
    s.script.l2_select = [hp = p.get(), &calls](pl::L2SelectContext& ctx, std::span<const pl::JobView> e, Time now) {
      SelectCall c{now, std::vector<pl::JobView>(e.begin(), e.end()), {}, std::nullopt};
      for (const pl::JobView& j : e) {
        if (j.kind != K::TRACK) continue;
        const sim::TrackView* v = ctx.track(j.track);
        REQUIRE(v != nullptr);
        c.misses[j.track] = v->consecutive_misses;
      }
      c.sel = hp->select_next(ctx, e, now);
      calls.push_back(c);
      return c.sel;
    };
    Harness h(s);
    h.run();
    const RefStats st = check_select_loop(h, calls, p->run_params());
    INFO(st.calls << " calls, " << st.big << " with 6 or more jobs, " << st.differs << " differ from NP-EDF, "
                  << st.miss_mode << " miss-mode jobs");
    CHECK(st.calls > 100);
    CHECK(st.big > 0);
    CHECK(st.differs > 0);
    CHECK(st.miss_mode > 0);
    std::size_t host_jobs = 0;
    for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) {
      const JobRecord& j = h.job(id);
      host_jobs += (j.kind == K::INIT || j.kind == K::CONFIRM) && j.start_us != pl::kNoTime ? 1 : 0;
    }
    CHECK(host_jobs == 24);   // 8 INIT tracks x 3 host looks
    CHECK(h.count("PLUGIN_ERROR") == 0);
  }
}

TEST_CASE("REQ-ALG-002: a new plug-in object on the same input gives the same schedule (all four)",
          "[policies_l2][loop]") {
  using Starts = std::vector<std::pair<Time, JobId>>;
  auto starts_of = [](const Harness& h) {
    Starts v;
    for (const Harness::DispatchObs& d : h.dispatch_log)
      if (d.r == DispatchResult::STARTED && d.look != 0) v.emplace_back(d.t, d.look);
    return v;
  };
  auto key_run = [&](const pl::detail::Registration& reg) {
    const std::unique_ptr<pl::IPlugin> obj = reg.factory();
    MockInit ctx(default_variant(reg.alg_id));
    const Params ps;
    obj->init(ctx, ps);
    const pl::IDispatchPolicy* p = obj->l2();
    std::vector<KeyCall> calls;
    RunSpec s = key_spec(1000000);
    forward_key(s, p, calls);
    Harness h(s);
    h.run();
    return starts_of(h);
  };
  auto select_run = [&] {
    auto p = make_initialized<sim::plugins::hpedf::HpedfPlugin>(sim_reg_hpedf, Params{});
    RunSpec s = rrmtest::default_spec(1000000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
    s.tracks = loaded_tracks(40);
    for (JobId id = 3; id < 2000; id += 3) s.miss_jobs.insert(id);
    s.script.l2_select = [hp = p.get()](pl::L2SelectContext& ctx, std::span<const pl::JobView> e, Time now) {
      return hp->select_next(ctx, e, now);
    };
    Harness h(s);
    h.run();
    return starts_of(h);
  };
  for (const pl::detail::Registration* reg : {&sim_reg_dm, &sim_reg_wedd, &sim_reg_wmdd}) {
    INFO(reg->alg_id);
    const Starts a = key_run(*reg);
    CHECK(a.size() > 100);
    CHECK(key_run(*reg) == a);
  }
  const Starts a = select_run();
  CHECK(a.size() > 100);
  CHECK(select_run() == a);
}
