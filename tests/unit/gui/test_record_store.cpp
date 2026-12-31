// SPDX-License-Identifier: MIT
// TapRing and RecordStore increments after acknowledgment, missed records on the render side,
// store caps, the string table and a_str.
#include <catch2/catch_test_macros.hpp>

#include <random>
#include <vector>

#include "gui/model/record_store.hpp"
#include "gui/model/tap_ring.hpp"

using namespace sim::gui;

namespace {

// Engine publishes the increment (a_q, head]; the reader takes the latest snapshot with probability p_read (the
// triple buffer overwrites unread ones); the last publication is always taken (on_run_ending).
struct Sim {
  std::uint64_t head = 0, received = 0, missed = 0, engine_side = 0;
};

Sim simulate(std::size_t n_ring, std::uint64_t n_rec, unsigned seed, double p_read) {
  std::mt19937 rng(seed);
  std::uniform_int_distribution<int> burst(0, 6);
  std::uniform_real_distribution<double> u(0.0, 1.0);
  TapRing ring(Ring::EVENT, n_ring);
  RecordStore store;
  store.reset(Ring::EVENT, 0);
  RingIncrement pending;
  Sim s;
  while (ring.head() < n_rec) {
    const int k = burst(rng);
    for (int i = 0; i < k && ring.head() < n_rec; ++i) {
      Cell* c = ring.append();
      c[1] = cell_int(static_cast<std::int64_t>(ring.head()) * 1000);  // t_us
    }
    const std::uint64_t ack = store.last_seq();
    s.engine_side += ring.head() > n_ring + ack ? ring.head() - n_ring - ack : 0;  // the rule that is not used
    ring.copy_increment(ack, pending);
    if (u(rng) < p_read) store.merge(pending);
  }
  ring.copy_increment(store.last_seq(), pending);
  store.merge(pending);
  s.head = ring.head();
  s.received = store.received();
  s.missed = store.missed();
  // received rows are exactly the sequence numbers that arrived, ascending, with their time column
  for (std::size_t i = 1; i < store.size(); ++i) {
    CHECK(store.seq(i) > store.seq(i - 1));
    CHECK(cell_as_int(store.row(i)[1]) == static_cast<std::int64_t>(store.seq(i)) * 1000);
  }
  return s;
}

}  // namespace

TEST_CASE("Every reset gives a store a generation that no store had before", "[gui_shell][store]") {
  RecordStores stores, others;
  stores.reset(GuiParams{}, true);
  others.reset(GuiParams{}, false);
  const auto looks = stores[Ring::LOOK].generation();
  const auto events = stores[Ring::EVENT].generation();
  CHECK(looks != 0);
  CHECK(others[Ring::LOOK].generation() != looks);
  const std::vector<Cell> row(static_cast<std::size_t>(stores[Ring::LOOK].columns()));
  stores[Ring::LOOK].append(1, row.data());
  CHECK(stores[Ring::LOOK].generation() == looks);
  stores.reset(GuiParams{}, true);
  for (const auto old : {looks, events, others[Ring::LOOK].generation()}) {
    CHECK(stores[Ring::LOOK].generation() != old);
    CHECK(stores[Ring::EVENT].generation() != old);
  }
}

TEST_CASE("TapRing simulation: ring_head = received + missed", "[gui_shell][store][REQ-GUI-027]") {
  struct Case {
    std::size_t n;
    std::uint64_t rec;
    unsigned seed;
  };
  for (const Case& c : {Case{8, 30, 1}, Case{8, 200, 2}, Case{1024, 100000, 3}, Case{16, 5000, 4}}) {
    for (double p : {0.4, 0.1, 1.0}) {
      const Sim s = simulate(c.n, c.rec, c.seed, p);
      INFO("N " << c.n << " records " << c.rec << " p_read " << p);
      CHECK(s.head == c.rec);
      CHECK(s.head == s.received + s.missed);
      if (p == 1.0 && c.n >= 8) CHECK(s.missed == 0);  // a reader every publication loses nothing (burst <= 6)
      if (s.missed > 0) CHECK(s.engine_side >= s.missed);  // summing on the engine side counts losses again
    }
  }
}

TEST_CASE("increment bounds: max(a_q, head - N_ring) + 1 .. head", "[gui_shell][store]") {
  TapRing ring(Ring::OCC, 4);
  RingIncrement inc;
  ring.copy_increment(0, inc);
  CHECK(inc.n_rows == 0);
  CHECK(inc.first_seq == 0);
  for (int i = 0; i < 10; ++i) ring.append()[0] = cell_int(i);
  ring.copy_increment(0, inc);  // nothing acknowledged: the 4 rows still in the ring, 7..10
  CHECK(inc.first_seq == 7);
  CHECK(inc.n_rows == 4);
  CHECK(cell_as_int(inc.cells[0]) == 6);
  ring.copy_increment(8, inc);  // acknowledged up to 8: 9..10
  CHECK(inc.first_seq == 9);
  CHECK(inc.n_rows == 2);
  ring.copy_increment(10, inc);
  CHECK(inc.n_rows == 0);
  // new rows start with the empty marker of their column format
  TapRing look(Ring::LOOK, 2);
  const Cell* row = look.append();
  for (int c = 0; c < kRingColumns[ring_index(Ring::LOOK)]; ++c) {
    CHECK(row[c] == empty_cell_for(kRingColumnTypes[ring_index(Ring::LOOK)][static_cast<std::size_t>(c)]));
  }
}

TEST_CASE("store cap: the oldest rows go first and the store start time moves", "[gui_shell][store]") {
  RecordStore st;
  st.reset(Ring::EVENT, 1500);
  std::vector<Cell> row(17, kEmptyCell);
  for (std::uint64_t s = 1; s <= 4000; ++s) {
    row[1] = cell_int(static_cast<std::int64_t>(s) * 10);
    st.append(s, row.data());
  }
  CHECK(st.size() == 1500);
  CHECK(st.dropped() == 2500);
  CHECK(st.seq(0) == 2501);
  CHECK(st.first_time() == 25010);
  CHECK(st.seq(1499) == 4000);
  CHECK(st.received() == 4000);
  CHECK(st.missed() == 0);
}

TEST_CASE("a store that grows leaves the rows it holds in place", "[gui_shell][store]") {
  RecordStore st;
  st.reset(Ring::EVENT, 0);
  std::vector<Cell> row(17, kEmptyCell);
  row[1] = cell_int(10);
  st.append(1, row.data());
  const Cell* first = st.row(0);
  for (std::uint64_t s = 2; s <= 70000; ++s) {
    row[1] = cell_int(static_cast<std::int64_t>(s) * 10);
    st.append(s, row.data());
  }
  CHECK(st.row(0) == first);
  REQUIRE(st.size() == 70000);
  bool same = true;
  for (std::size_t i = 0; i < st.size(); ++i) {
    same = same && st.seq(i) == i + 1 && st.row(i)[1] == cell_int(static_cast<std::int64_t>(i + 1) * 10);
  }
  CHECK(same);
  CHECK(st.dropped() == 0);
}

TEST_CASE("store cap inside a page: every kept row after the store has wrapped", "[gui_shell][store]") {
  for (const std::size_t cap : {1u, 1023u, 1024u, 1025u, 2500u, 4096u}) {
    RecordStore st;
    st.reset(Ring::EVENT, cap);
    std::vector<Cell> row(17, kEmptyCell);
    const std::uint64_t n = 3 * cap + 7;
    for (std::uint64_t s = 1; s <= n; ++s) {
      row[1] = cell_int(static_cast<std::int64_t>(s) * 10);
      st.append(s, row.data());
    }
    REQUIRE(st.size() == cap);
    CHECK(st.dropped() == n - cap);
    bool same = true;
    for (std::size_t i = 0; i < cap; ++i) {
      const std::uint64_t s = n - cap + 1 + i;
      same = same && st.seq(i) == s && st.row(i)[1] == cell_int(static_cast<std::int64_t>(s) * 10);
    }
    CHECK(same);
  }
}

TEST_CASE("string table: increments, a_str, unknown index shown as ?", "[gui_shell][store]") {
  TapStrings tap;
  CHECK(tap.intern("TRACK_INIT") == 1);
  CHECK(tap.intern("SEARCH") == 2);
  CHECK(tap.intern("TRACK_INIT") == 1);
  StringIncrement inc;
  REQUIRE(tap.copy_increment(0, inc));
  CHECK(inc.entries.size() == 2);
  CHECK(inc.str_head == 2);
  StringTable table;
  CHECK_FALSE(table.closed());
  CHECK(table.text(1) == "?");
  REQUIRE(table.merge(inc));
  CHECK(table.acked() == 2);
  CHECK(table.text(2) == "SEARCH");
  CHECK(tap.intern("\uD55C\uAE00 \uD45C\uC9C0") == 3);  // UTF-8 bytes pass unchanged
  REQUIRE(tap.copy_increment(table.acked(), inc));
  CHECK(inc.entries.size() == 1);
  REQUIRE(table.merge(inc));
  CHECK(table.text(3) == "\uD55C\uAE00 \uD45C\uC9C0");
  CHECK(table.text(0) == "?");
  CHECK(table.text(kEmptyCell) == "?");
  table.close();
  CHECK(table.closed());
  CHECK(table.text(2) == "SEARCH");
  CHECK_FALSE(table.has(4));
  CHECK(table.text(4) == "?");
  table.clear();
  CHECK_FALSE(table.closed());
  CHECK(table.acked() == 0);
  // An entry larger than the 262 144 B area is an observer failure; entries that do not fit wait for the next slot.
  TapStrings big;
  big.intern(std::string(kStringAreaBytes, 'x'));
  CHECK_FALSE(big.copy_increment(0, inc));
  TapStrings many;
  for (int i = 0; i < 6000; ++i) many.intern("token_" + std::to_string(i) + std::string(40, 'y'));
  REQUIRE(many.copy_increment(0, inc));
  CHECK(inc.entries.size() < 6000);
  CHECK(inc.entries.front().index == 1);
  std::size_t used = 0;
  for (const StringEntry& e : inc.entries) used += kStringEntryOverheadBytes + e.size;
  CHECK(used <= kStringAreaBytes);
}
