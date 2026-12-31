// SPDX-License-Identifier: MIT
// IReplayService of the application shell (gui/model/shell_services.hpp) for REPLAY (CH13 13.2.15, CH12 12.11.4):
// open_run runs the checks of CH12 12.11.4 (row 3 condition of 13.3a.2) and starts the index worker, which reads the
// folder's files (already in memory) into the replay index on its own thread; until it is done fill() gives a view
// model without run content and the replay controls show the progress bar only. Afterwards fill() puts the state
// tables at the replay clock's display time into the view model, with the complete run in the record stores.
// The controls (play, pause, speed list, scrub bar, jumps) act on the clock; the shell or the controls screen calls
// them with the frame's wall time.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include <pharos/types.hpp>

#include "core/serial/schema.hpp"
#include "gui/model/shell_services.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/replay/open_checks.hpp"
#include "gui/replay/replay_clock.hpp"
#include "gui/replay/replay_index.hpp"

namespace sim::gui::replay {

enum class ReplayPhase : std::uint8_t { CLOSED, INDEXING, READY, FAILED };

struct ReplayProgress {
  ReplayPhase phase = ReplayPhase::CLOSED;
  std::uint64_t bytes_done = 0;
  std::uint64_t bytes_total = 0;
  double fraction() const noexcept {
    return bytes_total == 0 ? (phase == ReplayPhase::READY ? 1.0 : 0.0)
                            : static_cast<double>(bytes_done) / static_cast<double>(bytes_total);
  }
};

class ReplayService final : public IReplayService {
 public:
  // strings: kept by reference (it outlives the service). run_static: the RunStatic of a folder (13.2.15: sim_app's
  // build_run_static on the two resolved files, which the program passes); empty: the configuration-only form.
  explicit ReplayService(const Strings& strings, RunStaticBuilder run_static = {});
  ~ReplayService() override;
  ReplayService(const ReplayService&) = delete;
  ReplayService& operator=(const ReplayService&) = delete;

  // IReplayService
  bool open_run(const std::string& folder) override;   // UTF-8 folder name
  // This service opens single runs. CompareService handles pairs.
  bool open_pair(const std::string& a, const std::string& b) override;
  std::string last_error() const override;
  std::string index_failure() const;
  void close() override;
  void fill(ViewModel& vm, std::int64_t wall_us) override;

  // State of the open run.
  ReplayProgress progress() const noexcept;
  bool ready() const noexcept { return progress().phase == ReplayPhase::READY; }
  const OpenError& open_error() const noexcept { return open_error_; }
  const std::string& folder() const noexcept { return folder_; }
  const std::string& failed_folder() const noexcept { return failed_folder_; }
  bool retry();
  const ReplayIndex* index() const noexcept { return ready_ ? index_.get() : nullptr; }
  // GuiParams for the run, applied by the shell at OPEN_RUN (13.3.1); nullptr until the index is ready.
  const GuiParams* run_gui() const noexcept override { return ready_ ? &index_->run_static().gui : nullptr; }
  // Blocks until the index worker has finished (tests, the script runner). True when the index is ready.
  bool wait_ready();

  // Controls (13.2.15). w: wall time of the frame.
  const ReplayClock& clock() const noexcept { return clock_; }
  Time t_disp(std::int64_t w) const noexcept { return clock_.t_disp(w); }
  void play(std::int64_t w) noexcept;
  void pause(std::int64_t w) noexcept { clear_time_feedback(); clock_.pause(w); }
  void toggle(std::int64_t w) noexcept override { clock_.playing() ? pause(w) : play(w); }
  void set_speed(std::int64_t s_pm, std::int64_t w) noexcept override {
    clear_time_feedback();
    if (ready_) clock_.set_speed(s_pm, w);
  }
  void speed_up(std::int64_t w) noexcept;
  void speed_down(std::int64_t w) noexcept;
  void seek(Time t, std::int64_t w) noexcept override;
  bool seek_seconds(std::string_view seconds, std::int64_t w);
  const std::string& time_feedback() const noexcept { return time_feedback_; }
  std::string& time_feedback() noexcept { return time_feedback_; }
  void clear_time_feedback() noexcept { time_feedback_.clear(); }
  std::optional<ReplayBookmark> bookmark(std::int64_t w) const;
  bool restore(const ReplayBookmark& place, std::int64_t w);
  std::optional<std::size_t> event_cursor() const noexcept { return event_cursor_; }
  bool analyst_view() const noexcept { return analyst_; }
  std::optional<std::size_t> adjacent_event(bool forward, std::int64_t w,
                                            const ReplayIndex::EventFilter& filter = {}) const;
  bool jump_next_event(std::int64_t w, const ReplayIndex::EventFilter& filter = {});
  bool jump_prev_event(std::int64_t w, const ReplayIndex::EventFilter& filter = {});
  bool jump_event_row(std::size_t event_store_row, std::int64_t w);  // EVENTS row selection (13.2.10)
  bool jump_track(TrackId id, std::int64_t w);                       // to the track's creation
  bool jump_target(std::int64_t target_id, std::int64_t w);          // to the target's spawn

 private:
  struct Worker {
    std::unique_ptr<ReplayIndex> index = std::make_unique<ReplayIndex>();
    std::atomic<bool> cancel{false};
    std::atomic<bool> finished{false};
    std::atomic<std::uint64_t> bytes_done{0};
    std::uint64_t bytes_total = 0;
    std::optional<Time> initial_time;
    bool ok = false;
    bool setting_refused = false;
    std::string error;
    std::thread thread;
  };
  void collect();      // takes the worker's result once it has finished
  void take_result();  // after the worker thread has been joined
  bool jump(std::optional<Time> t, std::int64_t w);
  bool event_visible(std::size_t row) const;

  const Strings* strings_;
  RunStaticBuilder run_static_;
  std::optional<serial::JsonSchema> schema_;
  std::string schema_error_;
  OpenError open_error_;
  std::string index_error_;
  bool setting_refused_ = false;   // index_error_ names a setting that this version refuses
  std::string time_feedback_;
  std::string folder_, failed_folder_;
  std::optional<std::size_t> event_cursor_;
  bool analyst_ = false;
  std::unique_ptr<Worker> worker_;
  std::unique_ptr<ReplayIndex> index_;
  bool ready_ = false;
  bool failed_ = false;
  bool pair_refused_ = false;
  ReplayClock clock_;
  ReplayTables tables_;
  bool tables_valid_ = false;
  SnapshotHeader head_;
};

}  // namespace sim::gui::replay
