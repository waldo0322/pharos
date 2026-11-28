// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/engine_selftest.hpp: the hidden-window self-test of the GUI on the real engine. A script
// through the shell (gui::IGuiScript) on the services of the GUI program (app::GuiEngineServices): open
// scenarios/scn_blair_t1.toml, wait for the validation, Start at x20, pause at 30 s and at 90 s simulated time, run
// to the end; at each of the three stops it writes the whole window (PPI, GANTT, TRACKS, RESOURCES in the default
// layout of 13.2.0) as a PNG. The report checks the state sequence, the screens, the snapshots and stores, and
// REQ-ARC-011: the GUI run has the result hash and the five stream digests of the same run through --run.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "app/run_launcher.hpp"
#include "gui/app/gui_main.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/model/shell_core.hpp"

namespace gtest {

class EngineSelfTest final : public sim::gui::IGuiScript {
 public:
  // out_dir: the PNG frames and the --run comparison folder; scenario: the file to open; shared: the program's
  // shared data (the --run comparison runs with it).
  EngineSelfTest(std::filesystem::path out_dir, std::filesystem::path scenario, const sim::app::SharedData* shared);

  void before_draw(sim::gui::ShellCore& core) override;
  std::string after_draw(sim::gui::ShellCore& core, const sim::gui::ShellUi& ui, ImFont* font) override;
  void captured(const std::string& png, const std::string& error) override;
  bool done() const override { return phase_ == Phase::DONE || failed_; }
  int report(const sim::gui::ShellCore& core, const sim::gui::ShellUi& ui, bool window_never_shown,
             bool session_first_run_ok, const std::string& session_detail) override;

  void set_shared(const sim::app::SharedData* shared) noexcept { shared_ = shared; }

 private:
  enum class Phase { OPEN, WAIT_READY, WAIT_RUNNING, RUN_TO, WAIT_PAUSED, SETTLE, CAPTURE, RESUME, WAIT_FINISHED,
                     SETTLE_END, CAPTURE_END, EXIT, DONE };
  struct Frame {
    std::string png;
    std::string error = "not captured";
    sim::Time t_disp_us = -1;
    sim::gui::GuiState state = sim::gui::GuiState::EMPTY;
    std::size_t tracks = 0;          // view-model tracks at the capture
    std::size_t look_rows = 0;       // LOOK store rows
    std::size_t occ_rows = 0;        // OCC store rows (closed bins)
    std::size_t wedges = 0;
    bool truth_shown = false;
    // The four screens of the check: drawn this frame, visible in the window (front tab), their window rectangles.
    std::array<bool, 4> visible{};
    std::array<unsigned, 4> dock{};
    std::array<std::array<float, 4>, 4> rect{};
  };
  void go(Phase p);
  void fail(const std::string& why);
  void record_screens(const sim::gui::ShellCore& core, const sim::gui::ShellUi& ui, Frame& f) const;

  std::filesystem::path out_dir_;
  std::filesystem::path scenario_;
  const sim::app::SharedData* shared_;
  Phase phase_ = Phase::OPEN;
  int phase_frame_ = 0;
  int frame_ = 0;
  bool failed_ = false;
  std::string failure_;
  std::size_t stop_index_ = 0;                  // which of the pause times is next
  std::vector<Frame> frames_;
  bool paused_held_ = true;                     // t_disp constant while PAUSED (13.3b.2)
  sim::Time paused_t_ = -1;
};

}  // namespace gtest
