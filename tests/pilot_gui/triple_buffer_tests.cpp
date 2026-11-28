// SPDX-License-Identifier: MIT
// Snapshot triple buffer: TV-GUI-006 (CH13 13.3b.5), TV-ARC-004 (CH02 2.6.3) and a two-thread
// stress run in the style of REQ-ARC-020.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <algorithm>
#include <set>
#include <string>
#include <utility>
#include <thread>
#include <vector>

#include "gui/snapshot_buffer.hpp"

using sim::gui::TripleBuffer;
using sim::gui::TripleIndex;

namespace {

int slot_of(std::uint8_t word) { return word & TripleIndex::kSlotMask; }
int fresh_of(std::uint8_t word) { return (word & TripleIndex::kFresh) != 0 ? 1 : 0; }

// Atomic-step model driver over the real TripleIndex: writer steps W.write and W.xchg, reader
// steps R.load, R.xchg (no-op when the load saw no FRESH) and R.read, as in tv_gui_triplebuf.py.
struct StepRun {
  TripleIndex idx;
  std::array<int, 3> slot{0, 0, 0};
  int wq = 0;
  int wstage = 0;
  int rstage = 0;
  bool dirty = false;
  long t = 0;
  long last_pub_done = -1;
  long acq_start = 0;
  std::vector<std::pair<int, long>> seen;  // (sequence number read, start step of that acquire)

  bool step_writer(int total_publishes) {
    if (wstage == 0) {
      slot[idx.back()] = ++wq;
      wstage = 1;
    } else {
      idx.publish();
      wstage = 0;
      if (wq == total_publishes) last_pub_done = t;
    }
    return true;
  }
  void step_reader() {
    if (rstage == 0) {
      acq_start = t;
      dirty = idx.poll();
      rstage = 1;
    } else if (rstage == 1) {
      if (dirty) idx.take();
      rstage = 2;
    } else {
      seen.emplace_back(slot[idx.front()], acq_start);
      rstage = 0;
    }
  }
  bool indices_distinct() const {
    const std::set<int> s{idx.back(), idx.front(), slot_of(idx.word())};
    return s.size() == 3;
  }
};

// 'violation' is "" when I1, I2 and I3 hold for this order.
std::string run_order(const std::vector<char>& order, int publishes) {
  StepRun r;
  for (char who : order) {
    ++r.t;
    if (who == 'W') {
      r.step_writer(publishes);
    } else {
      r.step_reader();
    }
    if (!r.indices_distinct()) return "I1";
  }
  for (std::size_t i = 1; i < r.seen.size(); ++i) {
    if (r.seen[i - 1].first > r.seen[i].first) return "I2";
  }
  if (r.last_pub_done >= 0) {
    for (const auto& [q, start] : r.seen) {
      if (start > r.last_pub_done && q != publishes) return "I3";
    }
  }
  return "";
}

struct Exhaustive {
  long interleavings = 0;
  long violations = 0;
};

Exhaustive check_all_orders(int publishes, int acquires) {
  const int n_w = 2 * publishes;
  const int n = n_w + 3 * acquires;
  Exhaustive ex;
  std::vector<char> order(static_cast<std::size_t>(n));
  // Enumerate every placement of the writer's steps among n positions (combinations in lexicographic order).
  std::vector<int> pos(static_cast<std::size_t>(n_w));
  for (int i = 0; i < n_w; ++i) pos[static_cast<std::size_t>(i)] = i;
  for (;;) {
    std::fill(order.begin(), order.end(), 'R');
    for (int p : pos) order[static_cast<std::size_t>(p)] = 'W';
    ++ex.interleavings;
    if (!run_order(order, publishes).empty()) ++ex.violations;
    int i = n_w - 1;
    while (i >= 0 && pos[static_cast<std::size_t>(i)] == n - n_w + i) --i;
    if (i < 0) break;
    ++pos[static_cast<std::size_t>(i)];
    for (int j = i + 1; j < n_w; ++j) pos[static_cast<std::size_t>(j)] = pos[static_cast<std::size_t>(j - 1)] + 1;
  }
  return ex;
}

}  // namespace

TEST_CASE("TV-GUI-006 fixed order", "[pilot][gui_skeleton][TV-GUI-006]") {
  // Columns of the 13.3b.5 table: b, f, Ms slot, Ms FRESH, value read.
  StepRun r;
  auto state = [&r] {
    return std::array<int, 4>{r.idx.back(), r.idx.front(), slot_of(r.idx.word()), fresh_of(r.idx.word())};
  };
  r.step_writer(3);  // 1: write 1 -> slot 0
  CHECK(state() == std::array<int, 4>{0, 2, 1, 0});
  CHECK(r.slot[0] == 1);
  r.step_writer(3);  // 2: publish
  CHECK(state() == std::array<int, 4>{1, 2, 0, 1});
  r.step_reader();  // 3-5: load (FRESH), exchange, read
  r.step_reader();
  r.step_reader();
  CHECK(state() == std::array<int, 4>{1, 0, 2, 0});
  CHECK(r.seen.back().first == 1);
  r.step_writer(3);  // 6-7: write 2 -> slot 1, publish
  CHECK(r.slot[1] == 2);
  r.step_writer(3);
  CHECK(state() == std::array<int, 4>{2, 0, 1, 1});
  r.step_writer(3);  // 8-9: write 3 -> slot 2, publish
  CHECK(r.slot[2] == 3);
  r.step_writer(3);
  CHECK(state() == std::array<int, 4>{1, 0, 2, 1});
  r.step_reader();  // 10-12
  r.step_reader();
  r.step_reader();
  CHECK(state() == std::array<int, 4>{1, 2, 0, 0});
  CHECK(r.seen.back().first == 3);
  r.step_reader();  // 13-15: load (no FRESH), read
  CHECK_FALSE(r.dirty);
  r.step_reader();
  r.step_reader();
  CHECK(state() == std::array<int, 4>{1, 2, 0, 0});
  CHECK(r.seen.back().first == 3);
}

TEST_CASE("TV-GUI-006 every interleaving keeps I1-I3", "[pilot][gui_skeleton][TV-GUI-006]") {
  struct Case {
    int p, a;
    long expected_orders;
  };
  const Case cases[] = {{1, 1, 10}, {2, 2, 210}, {3, 2, 924}, {3, 3, 5005}, {4, 3, 24310}};
  for (const Case& c : cases) {
    const Exhaustive ex = check_all_orders(c.p, c.a);
    INFO("n_P=" << c.p << " n_A=" << c.a);
    CHECK(ex.interleavings == c.expected_orders);
    CHECK(ex.violations == 0);
  }
}

TEST_CASE("TV-ARC-004 thirteen steps on TripleBuffer", "[pilot][gui_skeleton][TV-ARC-004]") {
  // P n: write snapshot number n into back() and publish; A: acquire_latest.
  // Expected (w, m, phi, g) after each step, value returned by A, and whether it was new.
  TripleBuffer<int> tb;
  auto st = [&tb] {
    const TripleIndex& i = tb.index();
    return std::array<int, 4>{i.back(), slot_of(i.word()), fresh_of(i.word()), i.front()};
  };
  auto P = [&tb](int n) {
    tb.back() = n;
    tb.publish();
  };
  auto A = [&tb](int* value) {
    bool fresh = false;
    *value = *tb.acquire_latest(&fresh);
    return fresh;
  };
  CHECK(st() == std::array<int, 4>{0, 1, 0, 2});  // initial state
  int v = -1;
  P(1);
  CHECK(st() == std::array<int, 4>{1, 0, 1, 2});
  P(2);
  CHECK(st() == std::array<int, 4>{0, 1, 1, 2});
  CHECK(A(&v));
  CHECK(v == 2);
  CHECK(st() == std::array<int, 4>{0, 2, 0, 1});
  CHECK_FALSE(A(&v));
  CHECK(v == 2);
  CHECK(st() == std::array<int, 4>{0, 2, 0, 1});
  P(3);
  CHECK(st() == std::array<int, 4>{2, 0, 1, 1});
  CHECK(A(&v));
  CHECK(v == 3);
  CHECK(st() == std::array<int, 4>{2, 1, 0, 0});
  P(4);
  CHECK(st() == std::array<int, 4>{1, 2, 1, 0});
  P(5);
  CHECK(st() == std::array<int, 4>{2, 1, 1, 0});
  P(6);
  CHECK(st() == std::array<int, 4>{1, 2, 1, 0});
  CHECK(A(&v));
  CHECK(v == 6);
  CHECK(st() == std::array<int, 4>{1, 0, 0, 2});
  CHECK_FALSE(A(&v));
  CHECK(v == 6);
  P(7);
  CHECK(st() == std::array<int, 4>{0, 1, 1, 2});
  CHECK(A(&v));
  CHECK(v == 7);
  CHECK(st() == std::array<int, 4>{0, 2, 0, 1});
}

TEST_CASE("unread() reports FRESH to the writer", "[pilot][gui_skeleton]") {
  TripleBuffer<int> tb;
  CHECK_FALSE(tb.unread());
  tb.back() = 1;
  tb.publish();
  CHECK(tb.unread());
  bool fresh = false;
  tb.acquire_latest(&fresh);
  CHECK(fresh);
  CHECK_FALSE(tb.unread());
}

TEST_CASE("two threads never hold the same slot; reader sees non-decreasing, untorn snapshots",
          "[pilot][gui_skeleton][stress]") {
  // REQ-ARC-020 asks for 10^7 iterations of each side with per-slot ownership flags.
  struct Snap {
    std::uint64_t seq = 0;
    std::uint64_t check = 0;  // ~seq: detects a torn read
  };
  constexpr std::uint64_t kPublishes = 10'000'000;
  TripleBuffer<Snap> tb;
  std::array<std::atomic<int>, 3> owner{};
  const Snap* base = &tb.front() - tb.index().front();  // slot 0 of the buffer array
  std::atomic<bool> writer_done{false};
  std::atomic<long> collisions{0};

  std::thread writer([&] {
    for (std::uint64_t q = 1; q <= kPublishes; ++q) {
      Snap& s = tb.back();
      const auto k = static_cast<std::size_t>(&s - base);
      if (owner[k].fetch_add(1, std::memory_order_acq_rel) != 0) collisions.fetch_add(1);
      s.seq = q;
      s.check = ~q;
      owner[k].fetch_sub(1, std::memory_order_acq_rel);
      tb.publish();
    }
    writer_done.store(true, std::memory_order_release);
  });

  std::uint64_t last = 0;
  long torn = 0;
  long decreases = 0;
  std::uint64_t reads = 0;
  bool final_ok = false;
  for (;;) {
    const bool done = writer_done.load(std::memory_order_acquire);
    bool fresh = false;
    const Snap* s = tb.acquire_latest(&fresh);
    const auto k = static_cast<std::size_t>(s - base);
    if (owner[k].fetch_add(1, std::memory_order_acq_rel) != 0) collisions.fetch_add(1);
    const std::uint64_t seq = s->seq;
    if (s->check != ~seq && seq != 0) ++torn;
    owner[k].fetch_sub(1, std::memory_order_acq_rel);
    if (seq < last) ++decreases;
    last = seq;
    ++reads;
    if (done) {  // I3: a read started after the last publish returns the last snapshot
      final_ok = (seq == kPublishes);
      break;
    }
  }
  writer.join();
  INFO("reader iterations " << reads);
  CHECK(collisions.load() == 0);
  CHECK(torn == 0);
  CHECK(decreases == 0);
  CHECK(final_ok);
}
