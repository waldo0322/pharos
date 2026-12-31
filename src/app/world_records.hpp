// SPDX-License-Identifier: MIT
// src/app/world_records.hpp (sim_app). The records and rows that the run assembler makes from world data
// (CH02 2.2.5: truth and meas records are built by the run assembler, because the target simulation has no record
// path and sim_log does not depend on sim_world):
//
//   events.csv   RUN_START, CFG_WARNING, TRUTH_SPAWN, TRUTH_END, CUE, SCENARIO_END (CH12 12.3.2)
//   truth/1      SPAWN, SAMPLE, END (CH12 12.8.3) and the truth.csv rows (12.6.3)
//   timeline/1   DWELL at DWELL_START, before the sensor runs (12.8.4)
//   meas/1       DET (DetectionId ascending) then TRUTH_ROW ((dwell, TargetId) ascending) at LOOK_END (12.8.4)
//   dwells.csv   every column a producer owes (12.4.1): the DwellCommand columns at DWELL_START, the DwellReturn and
//                TruthSidecar columns when the sensor returns, then the binding column and rows added for the
//                bound target when the sensor left it out. Close rows in dwell order at LOOK_END.
//   detections.csv   the sensor's and the truth columns (12.4.2); row_close in DetectionId order
#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "control/control_api.hpp"
#include "core/config/messages.hpp"
#include "core/messages.hpp"
#include "core/records/record_writer.hpp"
#include "core/services.hpp"
#include "eval/evaluator_api.hpp"
#include "world/radar/truth_sidecar.hpp"
#include "world/target/target_api.hpp"

namespace sim::app {

class WorldRecorder {
 public:
  struct Setup {
    geo::GeoConfig geo;                  // coverage and BE conversion (truth.csv, added rows for the bound target);
                                         // an added row uses the receive window of its look in place of geo.td_s
    double tau_e_s = 0.0;                // tau_e of radar.waveform.id (CH11 EQ-11-001 coverage)
    int waveform_id = 0;                 // radar.waveform.id
  };

  WorldRecorder(core::IRecordSink& sink, const Setup& setup);

  // ---- run start (CH12 12.3.2): RUN_START, then one CFG_WARNING row per validation warning, in message order
  void run_start(std::string_view scenario_id, std::span<const core::config::Message> validation);

  // ---- truth items (classes 1 and 3) and CUE
  void truth_spawn(const world::TruthStateEnu& s, Time t);
  void truth_end(world::TargetId id, Time t, world::TruthEndReason why);
  void truth_sample(const world::TruthStateEnu& s, Time t);        // truth/1 SAMPLE and the truth.csv row
  void cue(const world::CueEvent& ev);
  void scenario_end(Time t, std::int64_t live_targets, std::int64_t live_tracks);

  // ---- one look (CH02 Algorithm 2.1)
  void dwell_start(const control::LookExec& exec, const core::DwellCommand& cmd);
  // Right after IRadarSensor::finish_look, before the evaluator and the control software see the return.
  void look_returned(const control::StartedLook& look, const core::LookReturn& ret, const world::TruthSidecar& side,
                     Time now);
  // At LOOK_END fill the binding column and add a row for the bound target wherever the sensor left it out
  // (CH12 12.4.1). Then close the dwells.csv and detections.csv rows.
  void look_closed(const control::StartedLook& look, const world::TruthSidecar& side,
                   const eval::IEvalReadView& eval, const world::ITargetSim& targets);

 private:
  template <class R>
  void hash(const R& rec);
  void collect_detections(const core::LookReturn& ret);

  core::IRecordSink& sink_;
  Setup setup_;
  core::records::RecordBuffer buf_;
  std::vector<const core::Detection*> dets_;                       // the look's detections, DetectionId ascending
  std::vector<std::pair<DetectionId, const world::TruthDet*>> truth_dets_;   // TruthSidecar.det by DetectionId
};

}  // namespace sim::app
