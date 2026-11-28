// SPDX-License-Identifier: MIT
// Record stores with synthetic looks.csv and dwells.csv truth rows for the TARGET-DETAIL tests and the hidden-window
// visual check: rows are built cell by cell in the 13.1.4 encoding, tokens go through a string table as the GUI tap
// sends them, so the decoders see exactly what a run would give them.
#pragma once

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/record_store.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"

namespace detail_fixture {

using sim::Time;
using sim::TrackId;
using sim::gui::Cell;
using sim::gui::Ring;

inline constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// One ring element with every cell at its empty marker; setters by column name.
class Row {
 public:
  explicit Row(Ring r);
  Row& i(std::string_view column, std::int64_t v);
  Row& u(std::string_view column, std::uint64_t v);
  Row& f(std::string_view column, double v);  // NaN leaves the cell empty
  Row& b(std::string_view column, bool v);
  Row& s(std::string_view column, Cell string_index);
  Ring ring() const noexcept { return ring_; }
  const Cell* cells() const noexcept { return cells_.data(); }
  Cell cell(std::string_view column) const;

 private:
  int col(std::string_view column) const;
  Ring ring_;
  std::vector<Cell> cells_;
};

class Records {
 public:
  // caps 0 = no cap (as a replay store)
  explicit Records(std::size_t look_cap = 0, std::size_t dwell_cap = 0);
  Cell token(std::string_view text);  // string-table index of a token (added on first use)
  void add(const Row& r);             // with the next sequence number of its ring
  void skip(Ring r, std::uint64_t n); // n sequence numbers lost before the next row (ring overflow)
  // Holds back string-table entries from index `from` on (a cell of such a token shows "?") until release_strings().
  void hold_strings_from(std::uint64_t from) { hold_from_ = from; }
  void release_strings();
  sim::gui::RecordStores stores;

 private:
  void publish(std::uint64_t index);
  std::vector<std::string> tokens_;
  std::uint64_t hold_from_ = 0;  // 0 = no hold
  std::array<std::uint64_t, sim::gui::kRingCount> next_seq_{};
};

// A look of a track; NaN doubles and -1 integers stay empty.
struct Look {
  TrackId track = 1;  // 0 = search job (no track)
  std::uint64_t job = 1;
  std::string_view kind = "TRACK";
  std::string_view state = "DONE";
  std::string_view combine = "BLAIR-OR";
  Time release = 0, deadline = 0, start = -1, end = -1, term = 0;
  std::int64_t k = 1;
  double threshold = 13.0;
  int detected = 1;  // -1 empty, 0, 1
  std::array<double, 6> y{kNaN, kNaN, kNaN, kNaN, kNaN, kNaN};
  double snr = kNaN;
  double nis = kNaN;
  std::int64_t nis_dim = -1;
  double p_exist = kNaN, pd_hat = kNaN;
  std::int64_t cons_miss = -1;
  std::int64_t interval = -1;
  std::int64_t target = 0;  // truth_target_id; 0 = empty
  double aim_b_bw = kNaN, aim_e_bw = kNaN, aim_r_m = kNaN;
  double est_pos = kNaN, est_vel = kNaN, nees3 = kNaN, nees6 = kNaN;
  double truth_a = kNaN;
  std::array<int, 4> man{-1, -1, -1, -1};
};
Row look_row(Records& rec, const Look& l);

// A dwells.csv truth row of one dwell.
struct DwellTruth {
  TrackId track = 1;  // 0 = search dwell
  std::uint64_t job = 1;
  Time start = 0;
  std::int64_t idx = 0;
  std::int64_t k = 1;
  std::int64_t target = 1;  // 0 = no truth row (n_rows = 0)
  bool bound = true;
  double obs_snr = 20.0;
  bool bin_det = true;
};
Row dwell_row(Records& rec, const DwellTruth& d);

// A track history with realistic values: n looks of k dwells every period_us from t0 (t_d = 1000 us, t_sw = 50 us),
// BLAIR-OR or NCI, every 7th look a miss, NIS of dimension 3, existence and P_D estimate, revisit and resource
// columns, truth columns bound to `target` (0 = none), a manoeuvre between 40 % and 60 % of the history, one
// discarded job, and the dwells.csv truth rows of every dwell.
struct SynthTrack {
  TrackId track = 1;
  std::int64_t target = 1;
  Time t0 = 1'000'000;
  Time period_us = 250'000;
  int n = 120;
  std::int64_t k = 2;
  std::uint64_t seed = 1;
  bool nci = false;
};

// The rows of several tracks in time order as a run writes them, with search looks every 100 ms in between.
void synth_run(Records& rec, const std::vector<SynthTrack>& tracks, Time t_end);

// RunStatic of the synthetic run: t_d = 1000 us, t_sw = 50 us, tau_del = 0.05, manoeuvre thresholds [5, 1], targets.
sim::gui::RunStatic run_static(const std::vector<SynthTrack>& tracks, Time t_end);
sim::gui::TrackRow track_row(TrackId id, sim::TrackStatus status, std::string_view cls);

}  // namespace detail_fixture
