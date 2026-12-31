// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/engine_test_util.hpp: fixtures of the gui_engine tests.
//   - CSV rows as the record bus hands them to the tap (core::Cell rows of a CH12 schema);
//   - a thread-safe scripted wall clock (13.3b.9: SCRIPTED-RATE / SCRIPTED-PER-INSTANT kinds);
//   - an EngineReadView over hand-made state, for the content filler without an engine;
//   - a GUI run on the real engine: RunLauncher::make_run on the engine thread of an EngineSession and a render loop
//     on the test thread (13.3b.10 frame order), with every snapshot checked.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "app/run_launcher.hpp"
#include "app/shared_data.hpp"
#include "core/engine_read_view.hpp"
#include "core/records/log_schema.hpp"
#include "core/services.hpp"
#include "eval/evaluator_api.hpp"
#include "gui/model/engine_session.hpp"
#include "gui/model/gui_fsm.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/wall_clock.hpp"

namespace gtest {

namespace fs = std::filesystem;
using sim::Time;

// ---- rows ----------------------------------------------------------------------------------------------------------

class Row {
 public:
  explicit Row(sim::core::FileId f);
  template <class Col, class V>
  Row& set(Col c, V v) {
    cells_[static_cast<std::size_t>(c.no) - 1u] = sim::core::Cell{v};
    return *this;
  }
  [[nodiscard]] sim::core::RowView view() const { return sim::core::RowView{file_, cells_}; }
  [[nodiscard]] sim::core::FileId file() const noexcept { return id_; }

 private:
  sim::core::FileId id_;
  std::string_view file_;
  std::vector<sim::core::Cell> cells_;
};

// ---- scripted wall clock -------------------------------------------------------------------------------------------

// The pacing wait jumps to its deadline at once (no real waiting), each processed instant adds per_instant_us, and a
// PAUSED wait is a short real wait that also advances the scripted time. Shared by the engine and the test thread.
class JumpClock final : public sim::gui::IWallClock {
 public:
  explicit JumpClock(std::int64_t per_instant_us = 0) : per_instant_(per_instant_us) {}
  std::int64_t now_us() const override { return w_.load(std::memory_order_acquire); }
  void wait_pacing_until_us(std::condition_variable&, std::unique_lock<std::mutex>&, std::int64_t w_us) override;
  void wait_real_for_us(std::condition_variable& cv, std::unique_lock<std::mutex>& lock, std::int64_t d_us) override;
  void on_instant_processed() override { w_.fetch_add(per_instant_, std::memory_order_acq_rel); }
  void advance(std::int64_t d_us) { w_.fetch_add(d_us, std::memory_order_acq_rel); }
  // Single-thread tests: played (with the command lock released) at every PAUSED wait, as the render thread would.
  std::function<void()> on_wait;

 private:
  std::atomic<std::int64_t> w_{1'000'000};
  std::int64_t per_instant_;
};

// ---- a read view over hand-made state ----------------------------------------------------------------------------

class FakeTimeline final : public sim::plugin::TimelineView {
 public:
  Time t_now = 0;
  sim::plugin::BeamState state = sim::plugin::BeamState::FREE;
  Time busy_until = 0;
  std::optional<sim::plugin::JobView> run;
  sim::plugin::OccupancyUs occ{};
  double u_nom = 0.0;
  Time next_block = sim::plugin::kNoTime;
  Time overhead = 0;

  Time now() const override { return t_now; }
  sim::plugin::BeamState beam_state() const override { return state; }
  Time busy_until_us() const override { return busy_until; }
  std::optional<sim::plugin::JobView> running() const override { return run; }
  std::span<const sim::plugin::JobView> unstarted_jobs() const override { return {}; }
  Time last_deadline_us(sim::TrackId) const override { return sim::plugin::kNoTime; }
  std::span<const sim::plugin::DeletedTrack> deleted_tracks() const override { return {}; }
  sim::plugin::OccupancyUs occupancy() const override { return occ; }
  std::span<const sim::plugin::StopRecord> stops() const override { return {}; }
  double nominal_utilization() const override { return u_nom; }
  Time next_block_start_us() const override { return next_block; }
  Time pending_overhead_us() const override { return overhead; }
};

class FakeEval final : public sim::eval::IEvalReadView {
 public:
  std::vector<std::pair<sim::TrackId, sim::eval::TrackEval>> tracks;
  std::vector<std::pair<sim::world::TargetId, sim::eval::TargetEval>> targets;
  std::optional<sim::world::TargetId> bound_target(sim::TrackId id) const override;
  sim::eval::TrackEval track_eval(sim::TrackId id) const override;
  sim::eval::TargetEval target_eval(sim::world::TargetId id) const override;
};

class FakeView final : public sim::core::EngineReadView {
 public:
  Time next = -1;
  FakeTimeline tl;
  std::vector<sim::plugin::JobView> jobs;            // ascending JobId
  std::vector<sim::TrackId> ids;
  std::vector<sim::TrackView> views;                 // same order as ids
  std::vector<std::uint8_t> phases;                  // same order as ids
  std::vector<sim::core::RunningDwell> dwells;
  FakeEval ev;
  std::vector<sim::core::CounterValue> counts;
  std::vector<sim::core::PluginCounterValue> plugin_counts;
  std::uint16_t last_kind = 0;
  std::optional<sim::core::FinishedLook> last_look;

  Time next_time() const override { return next; }
  const sim::plugin::TimelineView& timeline() const override { return tl; }
  std::span<const sim::plugin::JobView> host_jobs() const override { return jobs; }
  std::span<const sim::TrackId> tracks() const override { return ids; }
  const sim::TrackView* track(sim::TrackId id) const override;
  std::uint8_t init_phase(sim::TrackId id) const override;
  std::span<const sim::core::RunningDwell> running_dwells() const override { return dwells; }
  const sim::eval::IEvalReadView* eval() const override { return &ev; }
  std::span<const sim::core::CounterValue> counters() const override { return counts; }
  std::span<const sim::core::PluginCounterValue> plugin_counters() const override { return plugin_counts; }
  std::uint16_t last_queue_item_kind() const override { return last_kind; }
  std::optional<sim::core::FinishedLook> last_finished_look() const override { return last_look; }
};

sim::plugin::JobView job_view(sim::JobId id, sim::plugin::JobKind kind, sim::TrackId track, sim::plugin::JobState state,
                              Time release, Time deadline, int k);
sim::TrackView track_view(sim::TrackId id, sim::TrackStatus status, const char* cls);

// ---- a GUI run on the real engine ----------------------------------------------------------------------------------

struct GuiRunCase {
  std::string scenario = "scn_blair_t1";       // file in scenarios/ without .toml
  std::string tag = "gui";                     // output folder under the test output root (removed first)
  std::int64_t master_seed = 1996;
  std::uint32_t run_index = 0;
  std::int64_t speed_pm = 0;                   // 0: maximum speed
  sim::gui::GuiParams gui;                     // the start request's GuiParams (render-side store caps); the run's
                                               // tap rings are sized by RunStatic::gui, the values of C
  bool overwrite = false;
  bool keep_out = false;                       // do not remove the output folder first
  sim::gui::IWallClock* clock = nullptr;       // null: the steady clock
  std::string config_hash;                     // H_cfg of the start request; empty: computed by --validate stages
  // Called once per frame after the frame's events with the session; may send commands. Return false to stop
  // calling it.
  std::function<bool(sim::gui::EngineSession&, const sim::gui::Snapshot*)> on_frame;
  // The engine-thread function; empty: RunLauncher::make_run of the start request.
  sim::gui::EngineSession::RunFn run_fn;
  // The render thread takes no snapshot after Start until this returns true (checked every 10 ms, at most 4 min).
  std::function<bool()> render_hold_until;
};

struct GuiRunOut {
  sim::gui::RunOutcome outcome;
  std::vector<sim::gui::GuiEvent> events;
  sim::gui::GuiState state = sim::gui::GuiState::EMPTY;
  std::vector<std::string> snapshot_errors;   // check_snapshot failures, one per bad snapshot
  std::uint64_t snapshots = 0;                // consumed
  std::uint64_t checksum_errors = 0;
  std::uint64_t seq_decreases = 0;
  bool stores_ok = false;                     // ring_head = received + missed for every ring (REQ-GUI-027)
  std::optional<sim::gui::Snapshot> last;     // copy of the last snapshot; its header points to run_static below
  std::shared_ptr<const sim::gui::RunStatic> run_static;   // copy of the session's RunStatic (it dies with the session)
  sim::gui::RecordStores stores;              // copy of the render-side stores at the end
  fs::path run_dir;                           // the run folder (empty without one)
  std::string manifest_text;
};

// The shared data of the tests: embedded schema and registry, this tree's deploy root.
const sim::app::SharedData& shared_data();
fs::path test_out_root();
// H_cfg of a scenario file as run_one computes it (stages S0 - S2 with the same inputs).
std::string config_hash_of(const std::string& scenario, std::int64_t master_seed, std::uint32_t run_index);
GuiRunOut run_gui(const GuiRunCase& c);

// Manifest members as text ("" when absent).
std::string json_text(const std::string& manifest, std::string_view a, std::string_view b = {}, std::string_view c = {},
                      std::string_view d = {});
std::string read_file(const fs::path& p);

}  // namespace gtest
