// SPDX-License-Identifier: MIT
// Stand-ins for the editor, the run start and replay (pilot only), so that the shell runs end to end before the real
// work packages exist: the "scenario" is a name and two numbers, validation passes after session.validate_debounce_us,
// Start runs the fake run source, and replay / compare report that they are not built. Each class follows the
// condition and action rules of 13.3a.2 so that the state machine sees what a real editor would give it.
#pragma once

#include <cstdint>
#include <limits>
#include <set>
#include <tuple>
#include <string>
#include <utility>
#include <vector>

#include "gui/model/fake_run.hpp"
#include "gui/model/shell_services.hpp"

namespace sim::gui {

class DemoEditor final : public IEditorService {
 public:
  explicit DemoEditor(std::int64_t debounce_us) : debounce_us_(debounce_us) {}
  void set_debounce(std::int64_t us) noexcept { debounce_us_ = us; }

  bool open(const std::string& path) override;  // any path passes S0 unless it ends in ".bad"
  bool prepare_open(const std::string& path) override;
  std::vector<std::string> open_messages() const override { return open_messages_; }
  void create(const UserEventArgs& args) override;
  void edit(const UserEventArgs& args) override;
  SaveCheck check_save(const UserEventArgs& args) const override;
  void save(const UserEventArgs& args) override;
  bool hashes_match() const override { return true; }
  void record_h_in() override {}
  void restart_validation() override;
  bool has_unsaved_edits() const override { return loaded_ && dirty_; }
  void close() override;
  bool can_next_seed() const override { return seed_ < std::numeric_limits<std::int64_t>::max(); }
  bool can_next_run() const override { return run_index_ < std::numeric_limits<std::uint32_t>::max(); }
  void next_seed() override { ++seed_; }
  void next_run() override { ++run_index_; }
  void poll(std::int64_t wall_us, std::vector<SystemEvent>& out) override;
  const GuiParams* validated_gui() const override { return validated_ ? &gui_ : nullptr; }
  ScenarioIdentity identity() const override;
  std::string file_path() const override { return path_; }
  StartRequest start_request(UserEventArgs::StartChoice choice, const std::string& other_root) const override;
  const PreviewData* preview() const override { return nullptr; }

  void set_out_root(std::string root) { out_root_ = std::move(root); }
  void set_speed(std::int64_t s_pm) noexcept { speed_pm_ = s_pm; }
  GuiParams& gui() noexcept { return gui_; }

 private:
  std::int64_t debounce_us_;
  bool loaded_ = false;
  std::string path_;
  std::string scenario_id_;
  std::int64_t seed_ = 20261023;
  std::uint32_t run_index_ = 0;
  bool dirty_ = false;
  bool validating_ = false;
  bool validated_ = false;
  std::uint64_t edits_ = 0;            // edit counter: "bytes" of the document
  std::uint64_t validated_edits_ = 0;  // edit counter the last finished validation saw
  std::int64_t restart_at_ = -1;       // wall time of the last restart (set by the first poll after it)
  bool restart_pending_ = false;
  std::vector<std::string> open_messages_;
  std::string out_root_ = "out";
  std::int64_t speed_pm_ = 1000;
  GuiParams gui_;
};

// Start = the fake run. A second start of the same (seed, run index) without overwrite returns OUTPUT_EXISTS, so the
// overwrite dialog of 13.3a.2 can be exercised.
class FakeLauncher final : public IRunLauncher {
 public:
  explicit FakeLauncher(FakeRunConfig base) : base_(std::move(base)) {}
  EngineSession::RunFn make_run(const StartRequest& req) override;
  FakeRunConfig& base() noexcept { return base_; }

 private:
  FakeRunConfig base_;
  std::set<std::tuple<std::string, std::int64_t, std::uint32_t>> started_;  // (out_root, M, rho)
};

class NoReplay final : public IReplayService {
 public:
  bool open_run(const std::string&) override { return false; }
  bool open_pair(const std::string&, const std::string&) override { return false; }
  std::string last_error() const override { return {}; }  // the shell shows status.replay_unavailable
  void close() override {}
  void fill(ViewModel&, std::int64_t) override {}
};

// The demo set: the demo editor, the fake run source and no replay. The program pharos_gui and the shell's self-test
// run on it; the GUI on the real engine uses app::GuiEngineServices (app/run_launcher.hpp).
class DemoServices final : public IGuiServices {
 public:
  DemoServices(std::int64_t validate_debounce_us, std::string out_root)
      : editor_(validate_debounce_us), launcher_(FakeRunConfig{}) {
    editor_.set_out_root(std::move(out_root));
  }
  IEditorService& editor() override { return editor_; }
  IRunLauncher& launcher() override { return launcher_; }
  IReplayService& replay() override { return replay_; }
  bool stand_ins() const override { return true; }
  DemoEditor& demo_editor() noexcept { return editor_; }
  FakeLauncher& fake_launcher() noexcept { return launcher_; }

 private:
  DemoEditor editor_;
  FakeLauncher launcher_;
  NoReplay replay_;
};

}  // namespace sim::gui
