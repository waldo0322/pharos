// SPDX-License-Identifier: MIT
// INF-EVENTQ-v1 queue part (CH03 3.2, 3.3.1): the kind table, the key, TV-EXE-004 and the 1000 random insertion
// orders of REQ-EXE-006 / TST-EXE-005.
#include "core/event_queue.hpp"  // first: the header must be self-contained

#include <cstdint>
#include <iterator>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <pharos/rng.hpp>

#include "core/engine.hpp"
#include "core/errors.hpp"
#include "core/rng/key.hpp"
#include "kernel_test_util.hpp"

using sim::Time;
using sim::core::EventKind;
using sim::core::QueueItem;

namespace {

struct Ins {
  Time t;
  EventKind kind;
  std::uint64_t target;
};

// CH03 3.3.6: insertion order of TV-EXE-004 (seq 1-14).
const std::vector<Ins> kTv004Input = {
    {1000000, EventKind::SCENARIO_END, 0},       {1000000, EventKind::JOB_RELEASE, 12},
    {1000000, EventKind::CUE, 3},                {1000000, EventKind::TM_TICK, 0},
    {1000000, EventKind::EVAL_TICK, 0},          {1000000, EventKind::CUE, 1},
    {1000000, EventKind::LOOK_END, 2},           {999999, EventKind::PLUGIN_TIMER, 0},
    {1000000, EventKind::TRUTH_END, 4},          {1000000, EventKind::TRUTH_SPAWN, 9},
    {1000000, EventKind::PLUGIN_TIMER, 0},       {1000000, EventKind::JOB_RELEASE, 11},
    {1000000, EventKind::RESERVED_BLOCK_END, 0}, {1000000, EventKind::RESERVED_BLOCK_START, 0},
};

struct Out {
  Time t;
  int cls;
  int rank;
  std::uint64_t target;
  std::uint64_t seq;
  std::string name;
  bool operator==(const Out&) const = default;
};

// CH03 3.3.6 expected table.
const std::vector<Out> kTv004Expected = {
    {999999, 6, 5, 0, 8, "PLUGIN_TIMER"},          {1000000, 1, 0, 9, 10, "TRUTH_SPAWN"},
    {1000000, 1, 2, 4, 9, "TRUTH_END"},            {1000000, 2, 0, 2, 7, "LOOK_END"},
    {1000000, 3, 0, 0, 5, "EVAL_TICK"},            {1000000, 5, 0, 1, 6, "CUE"},
    {1000000, 5, 0, 3, 3, "CUE"},                  {1000000, 6, 0, 0, 13, "RESERVED_BLOCK_END"},
    {1000000, 6, 2, 0, 14, "RESERVED_BLOCK_START"}, {1000000, 6, 4, 0, 4, "TM_TICK"},
    {1000000, 6, 5, 0, 11, "PLUGIN_TIMER"},        {1000000, 7, 0, 11, 12, "JOB_RELEASE"},
    {1000000, 7, 0, 12, 2, "JOB_RELEASE"},         {1000000, 9, 0, 0, 1, "SCENARIO_END"},
};

Out out_of(const QueueItem& e) {
  return {e.key.t_us, e.key.cls, sim::core::rank_of(e.key), sim::core::target_of(e.key), e.key.seq, kt::name_of(e)};
}

// Pushes the items in the given order with seq 1, 2, ... and pops everything.
std::vector<Out> drain(const std::vector<Ins>& in) {
  sim::core::EventQueue q;
  std::uint64_t seq = 0;
  for (const Ins& i : in) {
    QueueItem e = kt::item(i.kind, i.t, i.target);
    e.key.seq = ++seq;
    q.push(e);
  }
  std::vector<Out> got;
  while (!q.empty()) got.push_back(out_of(q.pop_min()));
  return got;
}

// Handlers that only record: no dispatch (beam busy), nothing stale.
class RecordOnly : public sim::core::IEngineHandlers {
 public:
  bool stale(const QueueItem&) const override { return false; }
  bool wakes_control(const QueueItem& e) const override { return sim::core::wakes_control_class(e.key.cls); }
  void handle(const QueueItem& e) override { order.push_back(out_of(e)); }
  sim::core::DispatchResult dispatch(Time) override { return sim::core::DispatchResult::BEAM_BUSY; }
  bool idle_hook_due(Time) override { return false; }
  void call_idle_hook(Time) override {}
  const sim::core::EngineReadView& read_view() const override { return view; }
  std::vector<Out> order;
  kt::NullReadView view;
};

}  // namespace

TEST_CASE("CH03 3.2.2 kind table: codes, classes, ranks, names", "[kernel][eventq]") {
  using sim::core::kEventKinds;
  REQUIRE(kEventKinds.size() == 24);
  // Classes are non-decreasing in code order except where the table interleaves; (class, rank) pairs are unique.
  std::set<std::pair<int, int>> pairs;
  std::set<std::string> names;
  for (std::uint16_t c = 1; c <= sim::core::kMaxKindCode; ++c) {
    if (!sim::core::is_known_kind(c)) continue;
    const auto& info = kEventKinds[c];
    INFO("code " << c << " " << info.name);
    CHECK(info.cls >= 1);
    CHECK(info.cls <= 9);
    CHECK(pairs.insert({info.cls, info.rank}).second);
    CHECK(names.insert(std::string(info.name)).second);
  }
  CHECK(sim::core::kind_info(EventKind::DWELL_START).cls == 8);
  CHECK(sim::core::kind_info(EventKind::JOB_EXPIRE).rank == 1);
  CHECK(sim::core::kind_info(EventKind::HOOK_JOB_DISCARDED).rank == 3);
  CHECK(sim::core::kind_info(EventKind::SCENARIO_END).cls == sim::core::kClassScenarioEnd);
  // Class 9 holds SCENARIO_END only (the kernel relies on it).
  int class9 = 0;
  for (std::uint16_t c = 1; c <= sim::core::kMaxKindCode; ++c) class9 += kEventKinds[c].cls == 9 ? 1 : 0;
  CHECK(class9 == 1);
  // ctrl classes 2, 4, 5, 6, 7 (CH03 3.3.3)
  for (int cls = 1; cls <= 9; ++cls) {
    const bool want = cls == 2 || cls == 4 || cls == 5 || cls == 6 || cls == 7;
    CHECK(sim::core::wakes_control_class(static_cast<std::uint8_t>(cls)) == want);
  }
}

TEST_CASE("CH03 3.2.2 kind table, row by row: code, name, class, rank", "[kernel][eventq]") {
  // The table of CH03 3.2.2 written out, so that a changed class or rank of any kind fails here (the order of two
  // kinds of one class at one microsecond depends on nothing else: TRUTH_SPAWN before TRUTH_END, the four hooks
  // in rank order, RESERVED_BLOCK_END before OVERHEAD_END before RESERVED_BLOCK_START, JOB_RELEASE before
  // JOB_EXPIRE).
  struct RowOf {
    std::uint16_t code;
    EventKind kind;
    const char* name;
    int cls;
    int rank;
  };
  const RowOf table[] = {
      {1, EventKind::TRUTH_SPAWN, "TRUTH_SPAWN", 1, 0},
      {3, EventKind::TRUTH_END, "TRUTH_END", 1, 2},
      {4, EventKind::LOOK_END, "LOOK_END", 2, 0},
      {5, EventKind::EVAL_TICK, "EVAL_TICK", 3, 0},
      {6, EventKind::HOOK_LOOK_COMPLETE, "HOOK_LOOK_COMPLETE", 4, 0},
      {7, EventKind::HOOK_TRACK_DELETED, "HOOK_TRACK_DELETED", 4, 1},
      {8, EventKind::HOOK_TRACK_CONFIRMED, "HOOK_TRACK_CONFIRMED", 4, 2},
      {9, EventKind::HOOK_JOB_DISCARDED, "HOOK_JOB_DISCARDED", 4, 3},
      {10, EventKind::CUE, "CUE", 5, 0},
      {11, EventKind::TRACK_INIT, "TRACK_INIT", 5, 1},
      {12, EventKind::TRACK_CONFIRM, "TRACK_CONFIRM", 5, 2},
      {13, EventKind::RESERVED_BLOCK_END, "RESERVED_BLOCK_END", 6, 0},
      {14, EventKind::OVERHEAD_END, "OVERHEAD_END", 6, 1},
      {15, EventKind::RESERVED_BLOCK_START, "RESERVED_BLOCK_START", 6, 2},
      {16, EventKind::FRAME_BOUNDARY, "FRAME_BOUNDARY", 6, 3},
      {17, EventKind::TM_TICK, "TM_TICK", 6, 4},
      {18, EventKind::PLUGIN_TIMER, "PLUGIN_TIMER", 6, 5},
      {19, EventKind::JOB_RELEASE, "JOB_RELEASE", 7, 0},
      {20, EventKind::JOB_EXPIRE, "JOB_EXPIRE", 7, 1},
      {21, EventKind::DWELL_START, "DWELL_START", 8, 0},
      {22, EventKind::SCENARIO_END, "SCENARIO_END", 9, 0},
  };
  REQUIRE(std::size(table) == 21);
  for (const RowOf& r : table) {
    INFO("code " << r.code << " " << r.name);
    CHECK(static_cast<std::uint16_t>(r.kind) == r.code);
    const sim::core::EventKindInfo& info = sim::core::kind_info(r.kind);
    CHECK(info.name == r.name);
    CHECK(info.cls == r.cls);
    CHECK(info.rank == r.rank);
    CHECK(sim::core::kind_name(r.code) == r.name);
    // make_item builds the key of that row, and the key passes the kernel's check.
    const QueueItem e = kt::item(r.kind, 3, 7);
    CHECK(e.kind == r.code);
    CHECK(e.key.cls == r.cls);
    CHECK(sim::core::rank_of(e.key) == r.rank);
    CHECK(sim::core::target_of(e.key) == 7);
    CHECK(sim::core::key_matches_kind(e));
  }
  CHECK(sim::core::kind_name(0).empty());
  CHECK(sim::core::kind_name(2).empty());    // a code without a kind
  CHECK_FALSE(sim::core::is_known_kind(2));
  CHECK(sim::core::kind_name(23) == "ADMISSION_TIMEOUT");
  CHECK(sim::core::kind_name(24).empty());
}

TEST_CASE("All 22 kinds at one microsecond come out in (class, rank, target, seq) order", "[kernel][eventq]") {
  // Inserted in descending code order, with two more CUEs and a second JOB_RELEASE of the same job.
  std::vector<Ins> in;
  for (std::uint16_t c = sim::core::kMaxKindCode; c >= 1; --c) {
    if (!sim::core::is_known_kind(c)) continue;
    const auto kind = static_cast<EventKind>(c);
    in.push_back({500, kind, kind == EventKind::CUE ? std::uint64_t{7} : std::uint64_t{0}});
  }
  in.push_back({500, EventKind::CUE, 9});
  in.push_back({500, EventKind::CUE, 2});
  in.push_back({500, EventKind::JOB_RELEASE, 0});   // seq 25; the first JOB_RELEASE has seq 5
  const std::vector<Out> got = drain(in);
  std::vector<std::string> names;
  for (const Out& o : got) names.push_back(o.name);
  CHECK(names == std::vector<std::string>{
                     "TRUTH_SPAWN", "TRUTH_END", "LOOK_END", "EVAL_TICK", "HOOK_LOOK_COMPLETE",
                     "HOOK_TRACK_DELETED", "HOOK_TRACK_CONFIRMED", "HOOK_JOB_DISCARDED", "CUE", "CUE", "CUE",
                     "TRACK_INIT", "TRACK_CONFIRM", "RESERVED_BLOCK_END", "OVERHEAD_END", "RESERVED_BLOCK_START",
                     "FRAME_BOUNDARY", "TM_TICK", "PLUGIN_TIMER", "JOB_RELEASE", "JOB_RELEASE", "JOB_EXPIRE",
                     "ADMISSION_TIMEOUT", "DWELL_START", "SCENARIO_END"});
  REQUIRE(got.size() == 25);
  CHECK(got[8].target == 2);    // the three CUEs by target ID
  CHECK(got[9].target == 7);
  CHECK(got[10].target == 9);
  CHECK(got[19].seq == 5);      // the two JOB_RELEASE items of one job by creation sequence
  CHECK(got[20].seq == 25);
}

TEST_CASE("A target of 2^48 or more is refused also when the carry gives another rank of the class",
          "[kernel][eventq]") {
  // JOB_RELEASE has rank 0 and JOB_EXPIRE rank 1 in class 7: a target of 2^48 + 5 carries into the rank bits and
  // gives the key of JOB_EXPIRE for target 5.
  const QueueItem e = kt::item(EventKind::JOB_RELEASE, 0, sim::core::kTargetLimit + 5);
  CHECK(sim::core::rank_of(e.key) == sim::core::kind_info(EventKind::JOB_EXPIRE).rank);
  CHECK(sim::core::target_of(e.key) == 5);
  CHECK_FALSE(sim::core::key_matches_kind(e));
  RecordOnly h;
  sim::core::Engine eng({16, 16}, h, nullptr);
  try {
    eng.enqueue(e);
    FAIL("no RunAbort");
  } catch (const sim::core::RunAbort& a) {
    CHECK(a.error().cls == sim::core::ErrorClass::RES);
    CHECK(a.error().rule == "INTERNAL");
  }
  CHECK(eng.queue_size() == 0);

  constexpr std::uint64_t high = std::uint64_t{1} << 56;
  for (const auto target : {high, high + 5}) {
    CAPTURE(target);
    const auto bad = kt::item(EventKind::JOB_RELEASE, 0, target);
    CHECK_FALSE(sim::core::key_matches_kind(bad));
    try {
      eng.enqueue(bad);
      FAIL("no RunAbort");
    } catch (const sim::core::RunAbort& a) {
      CHECK(a.error().cls == sim::core::ErrorClass::RES);
      CHECK(a.error().rule == "INTERNAL");
      CHECK(a.error().message.view().ends_with("rank 256"));
    }
    CHECK(eng.queue_size() == 0);
  }
}

TEST_CASE("EQ-03-008 key layout and item size", "[kernel][eventq]") {
  STATIC_REQUIRE(sizeof(QueueItem) == 64);
  const QueueItem e = kt::item(EventKind::HOOK_TRACK_DELETED, 7, 5);
  CHECK(e.key.cls == 4);
  CHECK(e.key.rank_target == (std::uint64_t{1} << 48) + 5);
  CHECK(sim::core::rank_of(e.key) == 1);
  CHECK(sim::core::target_of(e.key) == 5);
  CHECK(e.kind == 7);
  CHECK(sim::core::key_matches_kind(e));
  // Largest legal target and the first illegal one.
  CHECK(sim::core::key_matches_kind(kt::item(EventKind::JOB_RELEASE, 0, sim::core::kTargetLimit - 1)));
  CHECK_FALSE(sim::core::key_matches_kind(kt::item(EventKind::JOB_RELEASE, 0, sim::core::kTargetLimit)));
  CHECK_FALSE(sim::core::key_matches_kind(kt::item(EventKind::HOOK_LOOK_COMPLETE, 0, sim::core::kTargetLimit)));
  QueueItem bad = e;
  bad.kind = 0;
  CHECK_FALSE(sim::core::key_matches_kind(bad));
  bad = e;
  bad.key.cls = 5;
  CHECK_FALSE(sim::core::key_matches_kind(bad));
  // EQ-03-009 is lexicographic over (t, cls, rank_target, seq).
  using K = sim::core::QueueKey;
  CHECK(K{1, 9, 0, 1} < K{2, 1, 0, 0});
  CHECK(K{1, 1, 9, 1} < K{1, 2, 0, 0});
  CHECK(K{1, 1, 1, 9} < K{1, 1, 2, 0});
  CHECK(K{1, 1, 1, 1} < K{1, 1, 1, 2});
  CHECK_FALSE(K{1, 1, 1, 2} < K{1, 1, 1, 2});
}

TEST_CASE("TV-EXE-004 static processing order (queue only)", "[kernel][eventq][TV-EXE-004][TST-EXE-005]") {
  const std::vector<Out> got = drain(kTv004Input);
  REQUIRE(got.size() == kTv004Expected.size());
  for (std::size_t i = 0; i < got.size(); ++i) {
    INFO("row " << (i + 1));
    CHECK(got[i] == kTv004Expected[i]);
  }
  // The first three key components are pairwise distinct (CH03 3.3.6, REQ-EXE-006).
  std::set<std::tuple<Time, int, std::uint64_t>> first3;
  for (const Out& o : got) first3.insert({o.t, o.cls, (std::uint64_t(o.rank) << 48) + o.target});
  CHECK(first3.size() == got.size());
}

TEST_CASE("TV-EXE-004 static processing order (through Engine::enqueue and run)", "[kernel][eventq][TV-EXE-004][TST-EXE-005]") {
  RecordOnly h;
  sim::core::Engine eng({4194304, 1000000}, h, nullptr);
  for (const Ins& i : kTv004Input) eng.enqueue(kt::item(i.kind, i.t, i.target));
  CHECK(eng.queue_size() == 14);
  CHECK(eng.run() == sim::core::EndState::SCENARIO_END);
  CHECK(eng.now() == 1000000);
  REQUIRE(h.order == kTv004Expected);
  CHECK(eng.queue_size() == 0);
}

TEST_CASE("TST-EXE-005: 1000 random insertion orders give the TV-EXE-004 order", "[kernel][eventq][TV-EXE-004][TST-EXE-005]") {
  // Shuffles come from an INF-RNG-v1 test stream (purpose TEST), not from <random> (CH03 3.7.1 #1).
  sim::rng::Stream s(sim::rng::derive_key(20261023, 0, sim::rng::Purpose::Test, 4, 0));
  int bad = 0;
  for (int trial = 0; trial < 1000; ++trial) {
    std::vector<Ins> perm = kTv004Input;
    for (std::int64_t i = static_cast<std::int64_t>(perm.size()) - 1; i > 0; --i) {
      const std::int64_t j = s.uniform_int(0, i);
      std::swap(perm[static_cast<std::size_t>(i)], perm[static_cast<std::size_t>(j)]);
    }
    std::vector<Out> got = drain(perm);
    // The generation number depends on the insertion order and is left out of the comparison (REQ-EXE-006).
    for (Out& o : got) o.seq = 0;
    std::vector<Out> want = kTv004Expected;
    for (Out& o : want) o.seq = 0;
    if (got != want) ++bad;
  }
  CHECK(bad == 0);
}

TEST_CASE("EventQueue pops in key order for interleaved pushes", "[kernel][eventq]") {
  sim::core::EventQueue q;
  sim::rng::Stream s(sim::rng::derive_key(1, 0, sim::rng::Purpose::Test, 5, 0));
  std::uint64_t seq = 0;
  for (int round = 0; round < 500; ++round) {
    const int pushes = static_cast<int>(s.uniform_int(0, 3));
    for (int p = 0; p < pushes; ++p) {
      QueueItem e = kt::item(EventKind::PLUGIN_TIMER, s.uniform_int(0, 50), 0);
      e.key.seq = ++seq;
      q.push(e);
    }
    if (!q.empty() && s.uniform_int(0, 1) == 1) {
      const QueueItem m = q.pop_min();
      // m is not larger than anything left in the queue
      sim::core::EventQueue copy = q;
      while (!copy.empty()) {
        REQUIRE(m.key < copy.pop_min().key);
      }
    }
  }
}

TEST_CASE("Kind table row of ADMISSION_TIMEOUT: code 23, class 7, rank 2", "[kernel][eventq]") {
  // The item of a deferred admission that reached its time limit: after the timers (class 6) and the job items
  // (class 7 ranks 0 and 1) of its microsecond, before the dispatch.
  const EventKind kind = EventKind::ADMISSION_TIMEOUT;
  CHECK(static_cast<std::uint16_t>(kind) == 23);
  const sim::core::EventKindInfo& info = sim::core::kind_info(kind);
  CHECK(info.name == "ADMISSION_TIMEOUT");
  CHECK(info.cls == 7);
  CHECK(info.rank == 2);
  CHECK(sim::core::kind_name(23) == "ADMISSION_TIMEOUT");
  const QueueItem e = kt::item(kind, 3, 7);
  CHECK(e.kind == 23);
  CHECK(e.key.cls == 7);
  CHECK(sim::core::rank_of(e.key) == 2);
  CHECK(sim::core::target_of(e.key) == 7);
  CHECK(sim::core::key_matches_kind(e));
  CHECK(sim::core::wakes_control_class(e.key.cls));
  // Same microsecond and target: PLUGIN_TIMER, JOB_RELEASE and JOB_EXPIRE come out first, DWELL_START after it.
  const std::vector<Out> got = drain({{500, EventKind::DWELL_START, 7}, {500, kind, 7}, {500, EventKind::JOB_EXPIRE, 7},
                                      {500, EventKind::JOB_RELEASE, 7}, {500, EventKind::PLUGIN_TIMER, 7}});
  std::vector<std::string> names;
  for (const Out& o : got) names.push_back(o.name);
  CHECK(names == std::vector<std::string>{"PLUGIN_TIMER", "JOB_RELEASE", "JOB_EXPIRE", "ADMISSION_TIMEOUT",
                                          "DWELL_START"});
}
