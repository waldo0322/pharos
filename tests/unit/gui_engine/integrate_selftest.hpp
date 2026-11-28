// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/integrate_selftest.hpp: the hidden-window check of the whole application on the real engine.
// A script through the shell (gui::IGuiScript) on app::GuiEngineServices:
//   open the scenario, Start at maximum speed, pause once in the run (the busy picture, analyst view), run to the end;
//   in FINISHED the docked screens (every front tab in turn) and the floating RESULTS, MANIFEST, MODEL-CARD and
//   TARGET-DETAIL; REPLAY_THIS with the replay controls, scrubbed to three times; back to FINISHED, NEXT_RUN, Start
//   again, COMPARE_WITH the first run folder (refused: REQ-GUI-020 needs the same M and rho); the first run index again,
//   Start into the existing folder, another output root, COMPARE_WITH the first run folder.
// Every capture is one PNG of the whole window, never shown and never focused. The report checks the state sequence,
// the run folder of the view model, the screens drawn, the replay times, the replay RunStatic against the live one
// (one build_run_static for both, 13.2.15) and the pair of COMPARE.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <utility>

#include "gui/app/gui_main.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/shell_core.hpp"

namespace gtest {

struct IntegrateOptions {
  std::filesystem::path out_dir;   // PNG frames
  std::filesystem::path scenario;  // the scenario file
  std::string tag;                 // file-name prefix of the frames
  sim::Time pause_at_us = 60'000'000;  // the busy picture
};

class IntegrateSelfTest final : public sim::gui::IGuiScript {
 public:
  explicit IntegrateSelfTest(IntegrateOptions opt);

  std::optional<std::string> pick_results_folder() override { return std::exchange(replacement_, {}); }
  void before_draw(sim::gui::ShellCore& core) override;
  std::string after_draw(sim::gui::ShellCore& core, const sim::gui::ShellUi& ui, ImFont* font) override;
  void captured(const std::string& png, const std::string& error) override;
  bool done() const override { return step_ >= steps_.size() || failed_; }
  int report(const sim::gui::ShellCore& core, const sim::gui::ShellUi& ui, bool window_never_shown,
             bool session_first_run_ok, const std::string& session_detail) override;

 private:
  // One step: act() is called every frame until it returns true; then, with a capture name, layout() is called for
  // the settle frames and the frame after them is written.
  struct Step {
    std::string name;
    std::function<bool(sim::gui::ShellCore&, int)> act;
    std::string capture;
    std::function<void(sim::gui::ShellCore&)> layout;
  };
  struct Frame {
    std::string name;
    std::string png;
    std::string error = "not captured";
    sim::gui::GuiState state = sim::gui::GuiState::EMPTY;
    sim::Time t_disp_us = -1;
    std::array<bool, sim::gui::kScreenCount> drawn{};
    std::array<bool, 3> waiting_regions{};
    bool replay_bar = false;
    std::string run_folder;
  };
  void build_steps();
  void add_capture(std::string name, std::function<void(sim::gui::ShellCore&)> layout);
  void fail(const std::string& why);

  IntegrateOptions opt_;
  std::vector<Step> steps_;
  std::size_t step_ = 0;
  int step_frame_ = 0;
  int settle_ = -1;               // >= 0 while a capture settles
  bool capture_now_ = false;
  bool startup_captured_ = false;
  int frame_ = 0;
  bool failed_ = false;
  std::string failure_;
  std::vector<Frame> frames_;
  std::vector<std::pair<std::string, int>> step_frames_;   // frames each step waited (the report names the slow ones)
  // Facts the report checks.
  std::optional<std::string> replacement_;
  std::string first_folder_;      // run folder of the first run
  std::string second_folder_;
  std::string third_folder_;
  std::string other_root_;
  bool refused_other_index_ = false;
  std::string refusal_text_;
  std::optional<sim::gui::RunStatic> live_rs_;    // RunStatic of the first run (END snapshot)
  std::optional<sim::gui::RunStatic> replay_rs_;  // RunStatic replay built from its folder
  std::size_t replay_occ_rows_ = 0;
  std::vector<sim::Time> seek_times_;
  bool compare_ok_ = false;
  std::string compare_detail_;
  sim::TrackId detail_track_ = 0;
};

}  // namespace gtest
