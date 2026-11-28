// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/eval_rows.hpp (sim_eval). The evaluator's outputs on the record bus (CH12 12.0.3): eval/1 hash records
// (CH12 12.8.3) and the rows of eval_events.csv, targets.csv, grid_err.csv, gospa.csv, quant.csv (CH12 12.6) and the
// evaluator's columns of looks.csv (98 - 125), updates.csv (51 - 61) and tracks.csv (21 - 31), and its WARNING rows.
// Column 1 (run) of every complete row is left missing; the bus fills it (CH12 12.0.3).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "core/records/eval_records.hpp"
#include "core/records/record_writer.hpp"
#include "core/records/row_view.hpp"
#include "core/services.hpp"
#include "eval/assignment.hpp"
#include "eval/summary.hpp"

namespace sim::eval {

// The evaluator's looks.csv columns 98 - 125 (CH12 12.5.2), missing = nullopt.
struct LookTruthCells {
  std::optional<world::TargetId> truth_target_id;
  std::optional<double> truth_aim_r_m, truth_aim_b_rad, truth_aim_e_rad;
  std::optional<double> aim_err_r_m, aim_err_b_rad, aim_err_e_rad, aim_err_cross_m, aim_err_b_bw, aim_err_e_bw;
  std::optional<Time> truth_t_us;
  std::optional<Vec<3>> truth_p, truth_v;
  std::optional<double> truth_a_mps2, est_err_pos_m, est_err_vel_mps, nees3, nees6;
  std::optional<bool> f1_pre_ok, f1_lost;
  std::array<std::optional<bool>, 4> man{};
};

// The evaluator's updates.csv columns 51 - 61 (CH12 12.5.4).
struct UpdateTruthCells {
  std::optional<world::TargetId> truth_target_id;
  std::optional<Vec<3>> truth_p, truth_v;
  std::optional<double> est_err_pos_m, est_err_vel_mps, nees3, nees6;
};

// The evaluator's tracks.csv columns 21 - 31 (CH12 12.6.1).
struct TrackEvalCells {
  std::optional<world::TargetId> bind_target_id;
  core::records::TrackRole role;
  Time t_mis_us;                       // -1: missing
  std::int32_t n_swap;
  const TargetResult* target;          // the bound target's row; nullptr: no binding
  std::optional<double> rmse_pos_m, rmse_vel_mps;
  std::int64_t n_err;
};

class EvalOutput {
 public:
  explicit EvalOutput(core::IRecordSink& bus);

  void event(const core::records::EvalEventRec& ev);                 // EVENT record and eval_events.csv row
  void target(const TargetResult& t, std::size_t n_thr);             // TARGET record and targets.csv row
  void grid_err(const TargetResult& t, const GridSample& g);         // grid_err.csv row
  void gospa_row(Time t, const GospaValue& g);                       // gospa.csv row
  void quant(const QuantGroup& q);                                   // QUANT record and quant.csv rows
  // The parts of multi-producer rows, keyed with the makers of core/records/row_builder.hpp (looks_key, update_key,
  // tracks_key) as every producer and the run assembler key them.
  void look_part(JobId job, TrackId track, const LookTruthCells& c, std::size_t n_thr);
  void update_part(TrackId track, DetectionId first_det, const UpdateTruthCells& c);   // first_det 0: no detection
  void track_part(TrackId track, const TrackEvalCells& c);
  // A WARNING row (CH02 2.4b.2): source EVALUATOR, the target and track cells when known.
  void warn(std::string_view w_class, Time t_us, world::TargetId target, TrackId track);

 private:
  void hash(core::StreamId s, std::span<const std::byte> b) { bus_.hash_record(s, b); }

  core::IRecordSink& bus_;
  core::records::RecordBuffer buf_;
  std::vector<core::Cell> cells_;
  std::string axes_;
};

}  // namespace sim::eval
