// SPDX-License-Identifier: MIT
// IReplayService of the application shell (gui/model/shell_services.hpp) for both REPLAY and COMPARE: one run folder
// goes to the replay service of gui_replay (13.2.15), a pair goes to a CompareSession (13.2.13). The shell constructs
// this service in place of replay::ReplayService; ShellCore calls open_run (rows 3, 33), open_pair (rows 4, 33),
// close (row 35) and fill once per frame in REPLAY and COMPARE.
//
// In COMPARE, fill() puts run A at the shared replay time into the shell's view model, so the docked screens show run A
// (SPEC-GAP: 13.2.13 shows the two replays only inside COMPARE; what the other screens show is not said), and sets
// ViewModel::compare to the pair for the COMPARE screen.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/serial/schema.hpp"
#include "gui/model/shell_services.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/replay/replay_service.hpp"

namespace sim::gui::compare {

// K_0 of CH12 EQ-12-013 from the embedded configuration schema (core::config::Schema::load_embedded and
// hash_exclusions); nullopt and *error when the schema is not embedded or does not parse.
std::optional<std::vector<std::string>> embedded_result_key_exclusions(std::string* error = nullptr);

class CompareService final : public IReplayService {
 public:
  // strings: the shell's string table (kept by reference; it must outlive the service), for last_error().
  // run_static: the RunStatic of every index, single run or pair (replay_index.hpp); the program on the engine passes
  // sim_app's build_run_static.
  explicit CompareService(const Strings& strings, replay::RunStaticBuilder run_static = {});
  ~CompareService() override;
  CompareService(const CompareService&) = delete;
  CompareService& operator=(const CompareService&) = delete;

  // IReplayService
  std::optional<TrialBaseline> read_baseline(const std::string& path) const override;
  bool open_run(const std::string& folder) override;                       // UTF-8 folder name
  bool open_pair(const std::string& a, const std::string& b) override;     // UTF-8 folder names; a is run A
  std::string last_error() const override;                                 // the reasons of the last refusal
  void close() override;
  void fill(ViewModel& vm, std::int64_t wall_us) override;
  void set_speed(std::int64_t s_pm, std::int64_t wall_us) override;
  void seek(Time t_us, std::int64_t wall_us) override;
  void toggle(std::int64_t wall_us) override;

  bool pair_mode() const noexcept { return mode_ == Mode::PAIR; }
  replay::ReplayService& replay() noexcept { return replay_; }
  CompareSession& pair() noexcept { return *pair_; }
  // Validate and index a prospective pair before releasing the open investigation.
  std::string stage_replacement(const std::string& a, const std::string& b, bool keep_baseline = true);
  // gui.* to apply at OPEN_RUN / OPEN_PAIR (13.3.1): the run's, or run A's for a pair; nullptr until indexed.
  // SPEC-GAP: 13.3.1 says "that run's config.resolved.toml values" for OPEN_PAIR without saying which of the two runs.
  const GuiParams* run_gui() const noexcept override;

 private:
  enum class Mode : std::uint8_t { NONE, RUN, PAIR };

  const Strings* strings_;
  std::optional<serial::JsonSchema> schema_;
  std::string setup_error_;
  replay::ReplayService replay_;
  std::vector<std::string> k0_;
  replay::RunStaticBuilder run_static_;
  std::unique_ptr<CompareSession> pair_, replacement_;
  std::array<std::string, 2> replacement_paths_;
  Mode mode_ = Mode::NONE;
  bool setup_refused_ = false;
};

}  // namespace sim::gui::compare
