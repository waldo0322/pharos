// SPDX-License-Identifier: MIT
// One open pair of the COMPARE screen (CH13 13.2.13): the open checks (row 4 / 33 condition of 13.3a.2), the report,
// and the time-axis comparison: two replay indexes (gui/replay/replay_index.hpp) built on their own worker threads,
// locked to one replay clock (13.2.15, EQ-13-008), giving two view models at the same t_disp each frame.
// The render thread owns the session; the workers only build their index.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "core/serial/schema.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/compare/compare_report.hpp"
#include "gui/replay/replay_clock.hpp"
#include "gui/replay/replay_index.hpp"

namespace sim::gui::compare {

enum class AxisPhase : std::uint8_t {
  UNAVAILABLE,  // no pair, or a run below L2 (CompareReport::time_axis_block says why)
  INDEXING,
  READY,
  FAILED,
};

enum class CardAction { Results, Inputs, Files, ShowFolder, Replace, InspectTime, Close, ShowOutcomesFile };
struct CardRequest {
  Side side;
  CardAction action;
  Time time = 0;
  std::optional<TrackId> track;
  std::optional<std::int64_t> target;
};

class CompareSession {
 public:
  // k0: result_key_exclusions of the build's configuration schema (EQ-12-013). run_static: the RunStatic of each run's
  // index (replay_index.hpp; the program passes sim_app's build_run_static).
  explicit CompareSession(std::vector<std::string> k0 = {}, replay::RunStaticBuilder run_static = {});
  ~CompareSession();
  CompareSession(const CompareSession&) = delete;
  CompareSession& operator=(const CompareSession&) = delete;

  // The open checks of 13.2.13 on two folders. True: the pair is open (report() is set) and, when both runs are L2 or
  // higher, the two index workers have started. False: refusals() gives every reason; nothing stays open.
  bool open(const std::filesystem::path& a, const std::filesystem::path& b, const serial::JsonSchema& manifest_schema);
  void close();
  bool is_open() const noexcept { return report_ != nullptr; }
  const std::vector<Refusal>& refusals() const noexcept { return refusals_; }
  const CompareReport* report() const noexcept { return report_.get(); }
  std::uint64_t generation() const noexcept { return generation_; }
  void request(Side side, CardAction action) { card_request_ = CardRequest{side, action}; }
  void inspect(Side side, Time time, std::optional<TrackId> track, std::int64_t target) {
    card_request_ = CardRequest{side, CardAction::InspectTime, time, track, target};
  }
  std::optional<CardRequest> take_request() { return std::exchange(card_request_, std::nullopt); }
  bool showing_playback = false;
  bool independent_exit = false;
  void select(Side side, std::vector<TrackId> tracks, std::vector<std::int64_t> targets);
  void restore_selection(Side side, const Selection& selection);
  const GuiParams* run_gui() const noexcept;  // gui.* of run A once its index is ready (13.3.1 OPEN_PAIR)

  // Time axis.
  AxisPhase axis_phase() const noexcept;
  double axis_progress() const noexcept;      // 0 - 1 while indexing
  const std::string& axis_error() const noexcept { return axis_error_; }  // FAILED: the index error of axis_error_side
  Side axis_error_side() const noexcept { return axis_error_side_; }
  bool wait_ready();                          // joins the workers (tests, scripts); true when READY
  const replay::ReplayIndex* index(Side s) const noexcept;

  // The shared clock: one t_disp for both runs, from 0 to the later T_end.
  const replay::ReplayClock& clock() const noexcept { return clock_; }
  Time t_disp(std::int64_t w) const noexcept { return clock_.t_disp(w); }
  void toggle(std::int64_t w) noexcept { clock_.toggle(w); }
  void set_speed(std::int64_t s_pm, std::int64_t w) noexcept { clock_.set_speed(s_pm, w); }
  void seek(Time t, std::int64_t w) noexcept { clock_.seek(t, w); }

  // Once per frame: collects finished workers, advances the clock and fills view(A) and view(B) at the frame's display
  // time. Each run owns its selection and recorded GUI settings, and stops at its own end time.
  // SPEC-GAP: 13.2.13 does not say what the clock does when the two T_end differ; it runs to the later one.
  void frame(const ViewModel& shell, std::int64_t w);
  const ViewModel& view(Side s) const noexcept { return sides_[side_index(s)].vm; }

 private:
  friend class CompareService;
  struct Worker {
    std::unique_ptr<replay::ReplayIndex> index = std::make_unique<replay::ReplayIndex>();
    std::atomic<bool> cancel{false};
    std::atomic<bool> finished{false};
    std::atomic<std::uint64_t> bytes_done{0};
    std::uint64_t bytes_total = 0;
    bool ok = false;
    std::thread thread;
  };
  struct SideView {
    Selection selection;
    std::unique_ptr<Worker> worker;
    std::unique_ptr<replay::ReplayIndex> index;
    std::uint64_t indexed_bytes = 0;
    replay::ReplayTables tables;
    bool tables_valid = false;
    SnapshotHeader head;
    ViewModel vm;
  };
  void collect(bool block);
  void fill_side(SideView& s, const ViewModel& shell, Time t, std::int64_t w);

  std::vector<std::string> k0_;
  replay::RunStaticBuilder run_static_;
  std::vector<Refusal> refusals_;
  std::unique_ptr<CompareReport> report_;
  std::array<SideView, 2> sides_;
  std::uint64_t generation_ = 0;
  std::optional<CardRequest> card_request_;
  bool indexing_ = false;
  bool axis_ready_ = false;
  bool axis_failed_ = false;
  std::string axis_error_;
  Side axis_error_side_ = Side::A;
  replay::ReplayClock clock_;
};

}  // namespace sim::gui::compare
