// SPDX-License-Identifier: MIT
// src/app/gui_observer.hpp -- the GUI's run observer on the real engine (CH13 13.1.3, Algorithm 13.5 GUI_OBSERVER).
// run_one (CH02 Algorithm 2.3) calls it at the observer points of Algorithm 13.1; it forwards each call to the
// engine-side observer core of the GUI model (gui/model/observer_core.hpp: pacing, commands, publication rules,
// single steps, lag, observer failure) and fills every published snapshot (13.3b.4) from the engine read view and the
// GUI tap (app/gui_tap.hpp). It changes no engine state, queue item, random stream or record (REQ-GUI-004): it only
// reads the view and copies rows.
//
// Placement: CH13 INF-GUI-v1 names src/gui/gui_observer.cpp (sim_gui). This build keeps it in src/app next to the
// tap and the run launcher (unit gui_engine), the one library that names both sim_app and the GUI model.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "app/gui_tap.hpp"
#include "app/run_observer.hpp"
#include "app/run_static.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/model/engine_channels.hpp"
#include "gui/model/observer_core.hpp"

namespace sim::app {

struct GuiObserverConfig {
  std::int64_t speed_pm = 1000;    // the status-bar speed at Start; 0 = maximum speed
  bool compute_checksum = false;   // snapshot checksum (test builds only)
};

class GuiObserver final : public IRunObserver, private gui::ISnapshotContent {
 public:
  // ch: the channels of this run (owned by the render-side session); every call runs on the engine thread.
  GuiObserver(gui::EngineChannels& ch, GuiObserverConfig cfg);
  GuiObserver(const GuiObserver&) = delete;
  GuiObserver& operator=(const GuiObserver&) = delete;

  // ---- IRunObserver (CH13 Algorithm 13.1 call points). No exception leaves these bodies (13.1.3). ----
  void on_run_start(const RunStatic& rs) override;
  Control before_instant(Time t_next, const EngineReadView& view) override;
  Control at_step(StepKind kind, Time t, std::int64_t step_in_instant, const EngineReadView& view) override;
  void after_instant(Time t, Time t_next_or_minus1, const EngineReadView& view) override;
  void on_run_ending(log::RunStatus status, const EngineReadView& view) override;
  void on_run_end(const RunEnd& end) override { run_end_ = end; }
  core::IRecordSink* tap() override { return &tap_; }
  std::vector<std::pair<std::string, double>> perf() override;   // the four pacing entries of env.perf (13.3b.2)

  // ---- after run_one returned ----
  [[nodiscard]] const std::optional<RunEnd>& run_end() const noexcept { return run_end_; }
  [[nodiscard]] const gui::PerfEntries& last_perf() const noexcept { return perf_; }
  // ---- for tests ----
  [[nodiscard]] const gui::ObserverCore* core() const noexcept { return core_ ? &*core_ : nullptr; }
  [[nodiscard]] const GuiTap& gui_tap() const noexcept { return tap_; }
  [[nodiscard]] bool failed() const noexcept;

 private:
  // gui::ISnapshotContent: the state tables, the open bins and the increments of one publication.
  void fill(gui::Snapshot& s, gui::Boundary b, Time t_cur) override;
  void fill_beam(gui::Snapshot& s, const gui::RunStatic& rs, const EngineReadView& v) const;
  void fill_tracks(gui::Snapshot& s, const EngineReadView& v) const;
  void fill_truth(gui::Snapshot& s, const EngineReadView* v);
  void fill_counters(gui::Snapshot& s, const gui::RunStatic& rs, const EngineReadView& v);
  gui::ObserverCore& core_or_default();
  void after_call() noexcept;   // a failed observer core or tap: stop copying and raise display_failed
  void fail() noexcept;

  gui::EngineChannels& ch_;
  GuiObserverConfig cfg_;
  GuiTap tap_;
  std::optional<gui::ObserverCore> core_;   // made at on_run_start, when RunStatic::gui gives L_max and P_snap
  const EngineReadView* view_ = nullptr;    // the view of the observer call in progress; null at on_run_start
  log::RunStatus end_status_ = log::RunStatus::OK;
  std::optional<RunEnd> run_end_;
  gui::PerfEntries perf_;
};

// The GUI display copy of the run constants (13.3b.4): every member of app::RunStatic, with the resolved [gui] table
// read into the 40 typed gui.* values (a key that is missing keeps the 13.6.1 default).
gui::RunStatic gui_run_static(const RunStatic& rs);
// The 40 gui.* keys of a resolved [gui] table (the "gui" member of app::RunStatic).
gui::GuiParams gui_params_of_table(const serial::TomlValue& gui_table);

}  // namespace sim::app
