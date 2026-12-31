// SPDX-License-Identifier: MIT
// src/app/run_context.hpp (sim_app). RunContext: the run assembler of CH02 2.4.5 / 2.4.6. It owns every object of
// one run in the member order of 2.4.6, wires them (wire()), implements the engine handlers of CH02 2.4.1 with the
// queue-item table of 2.3.2a and the look data flow of Algorithm 2.1, forwards the control software's
// notifications to the evaluator (core::IEvalTap) and its queue items to the engine (core::IEventSink), and makes
// the records and rows that come from world data (app/world_records.hpp).
//
// Only run_one (app/run.cpp, CH02 Algorithm 2.3) constructs a RunContext (CH02 REQ-ARC-011).
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "app/engine_read_view.hpp"
#include "app/oracle_access_impl.hpp"
#include "app/radar_view_impl.hpp"
#include "app/rng_service.hpp"
#include "app/run_static.hpp"
#include "app/shared_data.hpp"
#include "app/unit_config.hpp"
#include "app/world_records.hpp"
#include "control/control_api.hpp"
#include "control/plugin_host/host.hpp"
#include "control/rrm/timeline.hpp"
#include "control/trackmgmt/track_management.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/resolve.hpp"
#include "core/engine.hpp"
#include "core/messages.hpp"
#include "core/services.hpp"
#include "eval/evaluator.hpp"
#include "log/log_api.hpp"
#include "world/radar/radar_sensor.hpp"
#include "world/radar/truth_sidecar.hpp"
#include "world/scenario/scenario.hpp"
#include "world/target/rcs_fluct.hpp"
#include "world/target/target_sim.hpp"

namespace sim::app {

class IRunObserver;

class RunContext final : public core::IEngineHandlers, public core::IEvalTap, public core::IEventSink {
 public:
  // units: the unit configurations made from c and s (build_unit_configs); copied, because the components keep
  // references into them. bus, shared and the observer outlive the object.
  RunContext(const UnitConfigs& units, const core::config::ResolvedConfig& c,
             const world::scenario::ResolvedScenario& s, const SharedData& shared, log::ILogSink& bus,
             IRunObserver* observer_or_null);
  ~RunContext() override;
  RunContext(const RunContext&) = delete;
  RunContext& operator=(const RunContext&) = delete;

  // ---- CH02 Algorithm 2.3, in call order ----
  void wire();                        // 2.4.6: tracks.connect(rrm, plugins), rrm.connect(plugins, plugins)
  [[nodiscard]] RunStatic run_static() const;
  // RUN_START and the CFG_WARNING rows (CH12 12.3.2), after the bus was begun and the tap attached.
  void write_run_start(std::span<const core::config::Message> validation);
  void enqueue_initial_items();       // CH03 3.3.2 steps 1 - 5
  void init_plugins();                // step 6: plugins.init_all(0)
  [[nodiscard]] core::Engine& engine() noexcept { return engine_; }
  // The run-end stage of a run that ended at SCENARIO_END with status OK (CH12 Algorithm 12.1b steps 5, 6).
  void finish_run();

  // ---- core::IEngineHandlers (CH02 2.4.1) ----
  bool stale(const core::QueueItem& item) const override;
  bool wakes_control(const core::QueueItem& item) const override;
  void handle(const core::QueueItem& item) override;
  core::DispatchResult dispatch(Time now) override;
  bool idle_hook_due(Time now) override;
  void call_idle_hook(Time now) override;
  const core::EngineReadView& read_view() const override { return view_; }

  // ---- core::IEvalTap: control software -> evaluator, forwarded 1:1 (CH02 2.3.2) ----
  void before_pointing(TrackId track, Time t0, const PredictResult& x, const core::DwellAim& aim) override;
  void track_record(const core::TrackRecordView& r) override;
  void before_track_removed(TrackId track, Time t, core::TerminationReason why) override;
  void job_record(const core::JobRecordView& r) override;
  void policy_action(TrackId track, Time t, core::PolicyAction action) override;
  void stop_record(core::StopKind kind, Time start_us, Time end_us) override;
  void reserved_block(std::uint64_t block, Time start_us, Time end_us) override;
  void clamp_record(JobId job, Time release_req_us, Time release_us) override;
  void decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) override;

  // ---- core::IEventSink: queue items of the control software ----
  void enqueue(const core::QueueItem& item) override;

  // ---- read access for run_one (manifest, observer) and for tests ----
  [[nodiscard]] const UnitConfigs& units() const noexcept { return units_; }
  [[nodiscard]] const RngService& rng() const noexcept { return rng_; }
  [[nodiscard]] const control::plugin_host::PluginHost& plugin_host() const noexcept { return plugins_impl_; }
  [[nodiscard]] const control::TrackManagement& track_management() const noexcept { return tracks_impl_; }
  [[nodiscard]] const control::rrm::ResourceManager& resource_manager() const noexcept { return rrm_impl_; }
  [[nodiscard]] const eval::Evaluator& evaluator() const noexcept { return evaluator_impl_; }
  [[nodiscard]] const world::target::TargetSim& targets() const noexcept { return targets_impl_; }
  // Calls that the control software made (queue items, evaluator notifications) while a truth item or EVAL_TICK
  // was being handled. Always 0: such items reach no control code (CH02 REQ-ARC-010).
  [[nodiscard]] std::int64_t control_calls_in_truth_items() const noexcept { return control_calls_in_truth_items_; }

 private:
  void on_truth_spawn(world::TargetId id, Time t);
  void on_eval_tick(Time t);
  void on_cue(world::TargetId id, Time t);
  void on_dwell_start(std::uint64_t index, Time t);
  void on_look_end(JobId job, Time t);
  void on_scenario_end(Time t);
  void close_look_row(JobId job, TrackId track, Time now);
  void close_pending_look_rows(Time now);
  void note_control_call() noexcept;
  // The target whose cue opened the track, for the sensor alone (MDL-RAD-MULTITGT-v1:OWN-ECHO). kNoTarget for track 0.
  [[nodiscard]] world::TargetId target_of(TrackId track) const noexcept;

  // ---- not owned ----
  log::ILogSink& bus_;
  const SharedData& shared_;
  IRunObserver* observer_;
  const core::config::ResolvedConfig& config_;          // C and S of the run (locals of run_one)
  const world::scenario::ResolvedScenario& scenario_;

  // ---- owned; declared in the order of CH02 2.4.6, destroyed in reverse ----
  UnitConfigs units_;                                   // the unit configurations (components refer into it)
  std::shared_ptr<const world::scenario::ScenarioEnv> env_;   // S3 values the target simulation points into
  RngService rng_;                                      //  1
  RadarViewImpl radar_;                                 //  2
  world::target::Findings target_findings_;
  world::target::TargetSim targets_impl_;               //  3
  world::target::RcsSampler rcs_;
  world::radar::RadarSensor sensor_impl_;               //  4
  // 5 and 8: tracker and track management are one object. It is built before the evaluator, whose IPredictService
  // it is, and destroyed after it, although CH02 2.4.6 builds the evaluator before the objects that notify it. That
  // is safe because neither destructor makes a call: the destructor of TrackManagement sends no notification, and the
  // evaluator's reads no prediction. Keep both so.
  control::TrackManagement tracks_impl_;
  eval::Evaluator evaluator_impl_;                      //  6
  std::unique_ptr<OracleAccessImpl> oracle_;            //  7 (null unless oracle.enabled)
  control::rrm::ResourceManager rrm_impl_;              //  9
  std::vector<std::unique_ptr<core::config::ConfigParamSet>> plugin_params_;   // alg.<s>.* of each plug-in
  control::plugin_host::PluginHost plugins_impl_;       // 10
  core::Engine engine_;                                 // 11
  core::LookReturn ret_;                                // 12: the look slot buffers the assembler owns; the dwell
  world::TruthSidecar side_;                            //     commands and LookExec stay in the resource manager
  LiveState live_;
  EngineReadViewImpl view_;
  WorldRecorder recorder_;

  // The assembler reaches the components through their interfaces.
  world::ITargetSim& targets_ = targets_impl_;
  world::IRadarSensor& sensor_ = sensor_impl_;
  control::ITrackManager& tracks_ = tracks_impl_;
  eval::IEvaluator& evaluator_ = evaluator_impl_;
  control::IResourceManager& rrm_ = rrm_impl_;
  control::IPluginHost& plugins_ = plugins_impl_;

  // ---- run state of the assembler ----
  std::uint32_t cue_counter_ = 0;                       // cue_id of the next CUE item (CH05 5.9.2)
  std::vector<world::TargetId> cue_target_;             // [cue_id]: the target of the cue
  std::vector<world::TargetId> track_target_;           // [TrackId]: the target whose cue opened the track
  std::int64_t live_targets_ = 0;                       // spawned and not ended
  bool in_truth_item_ = false;
  std::int64_t control_calls_in_truth_items_ = 0;
  bool in_look_end_ = false;
  bool look_hook_enqueued_ = false;                     // the LOOK_END being handled enqueued HOOK_LOOK_COMPLETE
  struct LookRow { JobId job; TrackId track; bool after_hook; };
  std::vector<LookRow> look_rows_;                      // looks.csv rows to close (CH12 12.5.1)
  std::vector<TrackId> track_ids_;                      // every track of the run, creation order (tracks.csv)
};

}  // namespace sim::app
