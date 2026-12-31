// SPDX-License-Identifier: MIT
// src/app/gui_tap.hpp -- the GUI tap of CH13 13.1.4: the consumer that the record bus calls synchronously on the
// engine thread with every complete CSV row and every warning, before the log-level and file filters (CH12 Algorithm
// 12.0, ILogSink::attach). It only copies: each row goes into its ring as one 8-byte cell per column, and four side
// tables follow the rows (last grid truth row per target, open occupancy bins, recently ended tracks, the string
// index table). The GUI observer (app/gui_observer.hpp) reads the tables and the ring increments at each snapshot
// publication. It never recomputes a value of a row (CH12 12.0.1).
//
// Placement: CH13 INF-GUI-v1 puts GuiTap in sim_app (src/app/gui_tap.cpp). Its ring cells and snapshot types are the
// GUI model's (src/gui/model), so this file belongs to the GUI engine link (unit gui_engine), which sits between
// sim_app and sim_gui; sim_app's run_one never names it.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "app/occupancy.hpp"
#include "core/records/log_codes.hpp"
#include "core/services.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/tap_ring.hpp"

namespace sim::app {

class GuiTap final : public core::IRecordSink {
 public:
  // On IRunObserver::on_run_start, before the first row (the ring sizes come from RunStatic::gui; no row reaches the
  // bus between attach and on_run_start, CH02 Algorithm 2.3). Rows before it are not kept.
  void configure(const gui::GuiParams& p, Time t_end_us, Time t_sw_us);
  [[nodiscard]] bool configured() const noexcept { return !rings_.empty(); }

  // ---- core::IRecordSink (the bus): complete rows and warnings; hash records and row parts are not forwarded ----
  void hash_record(core::StreamId, std::span<const std::byte>) override {}
  void row(core::FileId f, const core::RowView& row) override;
  void row_part(core::FileId, const core::RowKey&, const core::RowPart&) override {}
  void row_close(core::FileId, const core::RowKey&) override {}
  // The bus hands the completed 17-cell events.csv WARNING row; the tap counts it per class (Counters.warnings) and
  // keeps it in the EVENT ring under the ring's level filter.
  void warn(std::string_view w_class, Time t_us, const core::RowView& row) override;

  // ---- the GUI observer at a publication (engine thread) ----
  gui::Cell intern(std::string_view s) { return gui::cell_string(strings_.intern(s)); }
  // Occupancy bins of 13.2.9 for a publication of boundary b: bins close only at the instant boundaries START and
  // INSTANT, never at STEP; END closes every bin (at T_end after SCENARIO_END, at t_last after a stop). The closed
  // bins go into the OCC ring; the open bins (none at END) into open.
  void publish_bins(gui::Boundary b, Time t_last, const std::optional<OccRunningLook>& running, bool stopped,
                    std::vector<gui::OccBin>& open);
  // ended[] of 13.3b.4: the TRACK_DELETE and COVERAGE_EXIT rows with t_ref - t <= GuiParams::track_ended_fade_us, row order.
  void ended_rows(Time t_ref, std::vector<gui::EndedTrackRow>& out);
  // The last grid truth row of every live target, TargetId ascending (13.1.4 table (1)).
  [[nodiscard]] const std::map<std::int64_t, std::array<gui::Cell, 17>>& truth() const noexcept { return truth_; }
  // WARN_COUNT per class so far, in the CH02 2.4b.2 table order; classes with no warning are left out.
  void warning_rows(std::vector<gui::CounterRow>& out);
  // Ring increments after the acknowledged sequence numbers and the string increment after a_str (13.3b.6). Throws
  // std::length_error when one string is larger than the slot's string area (an observer failure, 13.1.3).
  void copy_increments(gui::Snapshot& s, const std::array<std::atomic<std::uint64_t>, gui::kRingCount>& ack,
                       const std::atomic<std::uint64_t>& ack_str) const;

  // Observer failure (13.1.3): from now on the tap copies nothing. Also set by the tap itself when copying a row
  // failed (an exception never goes back into the bus).
  void stop() noexcept { stopped_ = true; }
  [[nodiscard]] bool stopped() const noexcept { return stopped_; }
  [[nodiscard]] bool failed() const noexcept { return failed_; }

  // For tests and DUMP_VIEW-like checks.
  [[nodiscard]] const gui::TapRing& ring(gui::Ring r) const { return rings_[gui::ring_index(r)]; }
  [[nodiscard]] const gui::TapStrings& strings() const noexcept { return strings_; }
  [[nodiscard]] const OccupancyBins& bins() const noexcept { return occ_; }
  [[nodiscard]] std::int64_t warning_count(std::string_view w_class) const noexcept;

 private:
  struct Ended {
    TrackId id;
    Time t_us;
    gui::Cell event;
    gui::Cell reason;
    std::array<double, 3> p_last;
  };
  gui::TapRing& ring_of(gui::Ring r) { return rings_[gui::ring_index(r)]; }
  // Appends the first cells of a row to ring r, as many as the ring element has columns (13.1.4); a missing cell
  // keeps the empty marker of its column format.
  void copy_row(gui::Ring r, std::span<const core::Cell> cells);
  void on_dwell(std::span<const core::Cell> c);
  void on_look(std::span<const core::Cell> c);
  void on_event(std::span<const core::Cell> c);
  void on_truth(std::span<const core::Cell> c);
  // The last posterior position of a track (ended[] p_last): from a looks.csv row with posterior columns or an
  // updates.csv row; columns x_e_m, x_n_m, x_u_m at 0-based x0 .. x0 + 2 and the TrackId at track_col.
  void note_position(std::span<const core::Cell> c, std::size_t track_col, std::size_t x0);
  gui::Cell encode(const core::Cell& c);

  gui::GuiParams p_;
  std::uint8_t ring_level_ = core::records::kLevelL2;   // EVENT ring: minimum level <= max(L2, GuiParams::console_level)
  std::vector<gui::TapRing> rings_;                      // kRingCount rings once configured
  gui::TapStrings strings_;
  OccupancyBins occ_;
  std::vector<OccBinValues> closed_;                     // publish_bins scratch
  std::vector<OccBinValues> open_;
  std::map<std::int64_t, std::array<gui::Cell, 17>> truth_;
  std::deque<Ended> ended_;
  std::map<TrackId, std::array<double, 3>> last_pos_;   // live tracks; erased when the track ends
  std::array<std::int64_t, core::records::kWarnClassCount> warn_counts_{};
  bool stopped_ = false;
  bool failed_ = false;
};

}  // namespace sim::app
