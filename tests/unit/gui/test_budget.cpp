// SPDX-License-Identifier: MIT
// CH13 13.3b.8: TV-GUI-007 ring sizes and snapshot capacity (tv_gui_budget.py), relative 1e-6. The ring element sizes
// come from kRingColumns (one 8-byte cell per column, 13.1.4) and the slot capacity from slot_budget() with the ring
// sizes of GuiParams. The state-table element sizes of the TV are the spec's estimates (open item U-5); the last test
// prints the sizeof values of the real structs for the U-5 recomputation.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>

#include "gui/model/gui_params.hpp"
#include "gui/model/snapshot.hpp"

using namespace sim::gui;
using Catch::Approx;

namespace {

constexpr double kRel = 1e-6;
std::uint64_t element_bytes(Ring r) { return static_cast<std::uint64_t>(kRingColumns[ring_index(r)]) * sizeof(Cell); }
constexpr double kMiB = 1024.0 * 1024.0;

}  // namespace

TEST_CASE("TV-GUI-007 element sizes and EQ-13-013", "[gui_shell][TV-GUI-007]") {
  CHECK(element_bytes(Ring::DWELL) == 176);
  CHECK(element_bytes(Ring::DWELL_TRUTH) == 360);
  CHECK(element_bytes(Ring::DET) == 232);
  CHECK(element_bytes(Ring::LOOK) == 1000);
  CHECK(element_bytes(Ring::EVENT) == 136);
  CHECK(element_bytes(Ring::EVAL) == 136);
  CHECK(element_bytes(Ring::TRUTH) == 136);
  CHECK(element_bytes(Ring::OCC) == 72);
  for (std::size_t q = 0; q < kRingCount; ++q) CHECK(kRingColumnTypes[q].size() == static_cast<std::size_t>(kRingColumns[q]));
  // EQ-13-013: N_ring,DWELL = 2^ceil(log2(ceil(W_p / t_d))) with the default W_p = 5 000 000 us, t_d = 1000 us.
  const GuiParams p;
  const std::int64_t n = (p.gantt_window_past_us + 1000 - 1) / 1000;
  CHECK(n == 5000);
  CHECK(static_cast<std::int64_t>(std::bit_ceil(static_cast<std::uint64_t>(n))) == 8192);
  CHECK(p.dwell_ring_size == 8192);
  CHECK(std::ceil(900.24 * 5.0) == 4502.0);  // LOOK rows in the past window at the demand rate, < 8192
}

TEST_CASE("TV-GUI-007 slot capacity", "[gui_shell][TV-GUI-007]") {
  const GuiParams p;  // ring sizes 8192, 16384, 8192, 8192, 16384, 4096, 8192 and OCC 1024 (13.6.1)
  // SCN-OVERLOAD-DEMO: 300 tracks, 300 truth rows, 910 unstarted jobs = 300 + 600 + 10; spec estimates 256/400/160/128.
  const SlotBudget b = slot_budget(p, 300, 300, 910, 256, 400, 160, 128);
  CHECK(b.static_bytes == 284'736);
  CHECK(b.ring_bytes == 21'405'696);
  CHECK(b.string_bytes == 262'144);
  CHECK(b.ring_bytes + b.string_bytes == 21'667'840);
  CHECK(b.slot_bytes == 21'952'576);
  CHECK(3 * b.slot_bytes == 65'857'728);
  CHECK(static_cast<double>(3 * b.slot_bytes) / kMiB == Approx(62.81).margin(0.005));  // printed to 2 decimals
  // Record stores at the gui.history.* caps: 470.0 MiB, with the three slots 532.81 MiB.
  std::uint64_t hist = 0;
  for (std::size_t q = 0; q < kRingCount; ++q) {
    hist += static_cast<std::uint64_t>(history_cap(p, static_cast<Ring>(q))) * element_bytes(static_cast<Ring>(q));
  }
  CHECK(static_cast<double>(hist) / kMiB == Approx(470.0).epsilon(kRel));
  CHECK(static_cast<double>(hist + 3 * b.slot_bytes) / kMiB == Approx(532.81).margin(0.005));
  // The alternative that was not taken (13.3b.8): DWELL 2^20 elements of a full dwells.csv row (the DWELL_TRUTH
  // width) and LOOK, EVENT, TRUTH, DET 2^19 each: 2^20 x 360 B + 2^19 x (1000 + 136 + 136 + 232) B = 360 + 752 MiB.
  const double alt = (std::pow(2.0, 20) * static_cast<double>(element_bytes(Ring::DWELL_TRUTH)) +
                      std::pow(2.0, 19) * static_cast<double>(element_bytes(Ring::LOOK) + element_bytes(Ring::EVENT) +
                                                          element_bytes(Ring::TRUTH) + element_bytes(Ring::DET))) /
                     kMiB;
  CHECK(alt == Approx(360.0 + 752.0).epsilon(kRel));
  CHECK(alt > 1000.0);   // above the 1 GB the history limits were chosen to stay within
}

TEST_CASE("TV-GUI-007 increments and frames covered (SCN-OVERLOAD-DEMO)", "[gui_shell][TV-GUI-007]") {
  const double n = 300, k = 2, T = 1.0, search = 600.0 / 0.9996;
  const double kappa = std::min(1.0, 1.0 / (1e-3 * (n * k / T + search)));  // CH01 EQ-01-004
  CHECK(kappa == Approx(0.833167).epsilon(kRel));
  struct Rates {
    double dwell, look, trk_dwell, trk_look;
  };
  const Rates dem{n * k / T + search, n / T + search, n * k / T, n / T};
  const Rates rea{kappa * dem.dwell, kappa * dem.look, kappa * dem.trk_dwell, kappa * dem.trk_look};
  CHECK(dem.dwell == Approx(1200.240).epsilon(kRel));
  CHECK(dem.look == Approx(900.240).epsilon(kRel));
  CHECK(rea.dwell == Approx(1000.000).epsilon(kRel));
  CHECK(rea.look == Approx(750.050).epsilon(kRel));
  CHECK(rea.trk_dwell == Approx(499.900).epsilon(kRel));
  const auto per_s = [&](const Rates& r) {  // records per second per ring (tv_gui_budget.py per_s_records)
    return std::map<Ring, double>{{Ring::DWELL, r.trk_dwell}, {Ring::DWELL_TRUTH, r.trk_dwell}, {Ring::DET, r.trk_look},
                                  {Ring::LOOK, r.look},       {Ring::EVENT, 2 * r.look},      {Ring::TRUTH, n * 1.0}};
  };
  const auto bytes_per_snapshot = [&](const Rates& r) {
    double bps = 0;
    for (const auto& [q, v] : per_s(r)) bps += v * static_cast<double>(element_bytes(q));
    return bps / 60.0;
  };
  CHECK(bytes_per_snapshot(rea) == Approx(22013.3).margin(0.05));  // printed to 0.1 B (exact 22 013.31)
  CHECK(bytes_per_snapshot(dem) == Approx(26285.1).margin(0.05));
  CHECK((284'736 + bytes_per_snapshot(rea)) * 60 / 1e6 == Approx(18.41).epsilon(1e-3));
  const GuiParams p;
  const std::map<double, std::array<double, 2>> look_cover{{10, {65.53, 54.60}}, {50, {13.11, 10.92}},
                                                            {100, {6.55, 5.46}}, {300, {2.18, 1.82}}};
  const std::map<double, std::array<double, 2>> dwell_cover{{10, {98.32, 81.92}}, {50, {19.66, 16.38}},
                                                             {100, {9.83, 8.19}}, {300, {3.28, 2.73}}};
  for (const auto& [S, want] : look_cover) {
    const double cover_rea = static_cast<double>(p.look_ring_size) / (S / 60.0 * per_s(rea)[Ring::LOOK]);
    const double cover_dem = static_cast<double>(p.look_ring_size) / (S / 60.0 * per_s(dem)[Ring::LOOK]);
    CHECK(cover_rea == Approx(want[0]).margin(0.005));
    CHECK(cover_dem == Approx(want[1]).margin(0.005));
    const double ev = static_cast<double>(p.event_ring_size) / (S / 60.0 * per_s(rea)[Ring::EVENT]);
    CHECK(ev == Approx(want[0]).margin(0.005));  // EVENT: twice the rows, twice the ring
  }
  for (const auto& [S, want] : dwell_cover) {
    CHECK(static_cast<double>(p.dwell_ring_size) / (S / 60.0 * per_s(rea)[Ring::DWELL]) == Approx(want[0]).margin(0.005));
    CHECK(static_cast<double>(p.dwell_ring_size) / (S / 60.0 * per_s(dem)[Ring::DWELL]) == Approx(want[1]).margin(0.005));
  }
}

TEST_CASE("U-5: sizeof of the real snapshot state tables", "[gui_shell][TV-GUI-007][U-5]") {
  // The spec estimates header 256, track 400, truth 160, job 128 bytes (13.3b.8). Printed for the U-5 recomputation.
  const SlotBudget real = slot_budget(GuiParams{}, 300, 300, 910, sizeof(SnapshotHeader), sizeof(TrackRow),
                                      sizeof(TruthRow), sizeof(JobRow));
  std::printf("U-5 sizeof: header %zu, track %zu, truth %zu, job %zu; static part %llu B, slot %llu B, three %llu B\n",
              sizeof(SnapshotHeader), sizeof(TrackRow), sizeof(TruthRow), sizeof(JobRow),
              static_cast<unsigned long long>(real.static_bytes), static_cast<unsigned long long>(real.slot_bytes),
              static_cast<unsigned long long>(3 * real.slot_bytes));
  CHECK(sizeof(TrackRow) <= 400);
  CHECK(sizeof(TruthRow) <= 160);
  CHECK(sizeof(JobRow) <= 160);
}
