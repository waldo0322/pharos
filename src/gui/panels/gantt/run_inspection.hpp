// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gui/app/panel.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/display_text.hpp"

namespace sim::gui {

inline bool queue_at_end(const ViewModel& vm) noexcept {
  return vm.state == GuiState::FINISHED || vm.state == GuiState::ABORTED ||
         (vm.source == ViewSource::REPLAY && vm.rs && vm.t_disp_us >=
           (vm.head && vm.head->stop && vm.head->stop->t_us >= 0 ? vm.head->stop->t_us : vm.rs->t_end_us));
}

// The time of the last snapshot of a live run that ended without a snapshot of its end, as after an error of a policy.
// The figures of this snapshot are not the final ones.
inline std::optional<Time> last_update(const ViewModel& vm) noexcept {
  if (vm.source != ViewSource::LIVE || !vm.head || vm.head->boundary == Boundary::END ||
      (vm.state != GuiState::FINISHED && vm.state != GuiState::ABORTED)) return std::nullopt;
  return std::max<Time>(0, vm.head->t_us);
}
// The words that name this time beside a figure.
inline std::string last_update_text(Time t, const Strings& str) {
  return str.fmt("scene.last_update", {{"t", time_readout(t)}});
}

// The number in a caption of the waiting jobs. A run stopped below L3 records only the jobs that left the queue before
// the stop.
inline std::string waiting_count(const ViewModel& vm, bool at_end) {
  const auto count = grouped_integer(static_cast<std::int64_t>(vm.unstarted.size()));
  return vm.waiting_recorded ? count : at_end ? "not recorded" : count + " recorded";
}

// Owned copies survive both frame changes and eviction from the live record stores.
struct InspectionField {
  std::string name, value, unit;
  std::optional<std::string> exact = std::nullopt;
  bool analyst = false;
  bool exact_only = false;
  std::string recorded_key;
  std::string copy_unit, missing_hint;
  std::string explanation = {};  // the tooltip of the value
};

inline std::string readable_token(std::string_view token) {
  std::string result(token);
  for (std::size_t i = 0; i < result.size(); ++i) {
    if (result[i] == '_') result[i] = ' ';
    else if (i && result[i] >= 'A' && result[i] <= 'Z') result[i] += 'a' - 'A';
  }
  return result;
}

inline std::string track_end_reason(std::string_view reason) {
  if (reason == "DELETED" || reason == "TRACK_DELETE" || reason == "EXISTENCE" || reason == "COUNT_K" ||
      reason == "SCORE" || reason == "NO_UPDATE" || reason == "COVARIANCE" || reason == "INIT_FAIL")
    return "Deleted by the tracker";
  return outcome_cell(reason);
}

// Whether a detail field in microseconds holds a duration and not a point in time.
inline bool duration_field(std::string_view name) {
  if (name == "wait_us") return true;   // composed by the timeline, no recorded column
  for (const Ring ring : {Ring::LOOK, Ring::OCC})
    for (const auto& column : display::ring_columns(ring))
      if (column.name == name) return column.quantity == display::Quantity::DURATION;
  return false;
}

inline std::string inspected_value(std::string_view name, std::string_view raw, std::string_view unit) {
  if (raw.empty() || raw == "Unavailable") return "Unavailable";
  if (raw == "-" || raw == "—") return "—";
  if ((name == "job_state" || name == "state") && raw == "DONE") return "Executed";
  if (name == "idx") {
    std::int64_t index = 0;
    const auto [end, error] = std::from_chars(raw.data(), raw.data() + raw.size(), index);
    if (error == std::errc{} && end == raw.data() + raw.size() && index >= 0 && index < 100)
      return std::to_string(index + 1);
  }
  if (name == "task_kind") {
    if (raw == "INIT") return "Start tracks";
    if (raw == "CONFIRM") return "Confirm tracks";
    if (raw == "TRACK") return "Track";
    if (raw == "SEARCH") return "Search";
  }
  if (name == "clamped") return raw == "1" ? "Yes" : "No";
  // Names that a policy or a scenario defines stay as recorded.
  if (name == "tag" || name == "Tag" || name == "Counter" || name == "Decision" || name == "Scenario ID") return std::string(raw);
  const bool outcome = name == "reason" || name == "end_cause";
  if (const auto entry = outcome ? outcome_text(raw) : variant_text(raw); entry.recognized) return entry.name;
  if (unit == "µs" || name.ends_with("_us")) {
    Time us = 0;
    const auto end = raw.data() + raw.size();
    const auto parsed = std::from_chars(raw.data(), end, us);
    if (parsed.ec == std::errc{} && parsed.ptr == end)
      return name == "dwell_us" ? txt_ms(us) + " ms" : duration_field(name) ? duration_readout(us) : time_readout(us);
  }
  double value = 0;
  const auto end = raw.data() + raw.size();
  const auto parsed = std::from_chars(raw.data(), end, value);
  if (parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(value)) {
    if (unit == "rad") { value *= 180.0 / std::numbers::pi; unit = "°"; }
    if (unit == "deg") unit = "°";
    if (unit == "m") { value /= 1000; unit = "km"; }
    const bool probability = unit == "prob." || name == "Existence probability" || name == "Estimated detection probability";
    if (unit == "prob.") unit = {};
    // The values in seconds are table texts. A time in them ends at the millisecond, a short duration does not.
    if (unit == "s") return duration_readout(static_cast<Time>(std::llround(value * 1e6)));
    if (probability || !unit.empty() || raw.find_first_of(".eE") != raw.npos) {
      if (probability) return probability_text(value);
      if (unit == "km" || unit == "°") return decimal_text(value,3) + (unit == "°" ? "°" : " km");
      const auto number = plain_number(std::round(value * 1000) / 1000);
      return unit.empty() ? number : number + " " + std::string(unit);
    }
  }
  return std::string(raw) + (unit.empty() ? "" : " " + std::string(unit));
}

struct RecordLabel {
  std::string_view key, label, description;
};

inline RecordLabel record_label(std::string_view key, const RunStatic* run = nullptr, bool dwell = false, bool evaluator = false) {
  if (dwell && key == "start_us") return {key, "Dwell start", "Time this dwell began on the antenna."};
  if (dwell && key == "end_us") return {key, "Dwell finish", "Time this dwell ended."};
  if (dwell && key == "idx") return {key, "Dwell", "Position of this dwell within its look, starting at 1."};
  if (dwell && key == "track_id") return {key, "Scheduled track", "Track that this look was scheduled for."};
  if (evaluator && key == "t_evt_us") return {key, "Outcome decided at", "Time the evaluator decided the target outcome."};
  if (key == "mu_0" || key == "mu_1" || key == "mu_2") {
    std::string_view label = "Model probability · model unavailable";
    if (run) for (const auto& model : run->models) {
      if (model.id != "MDL-TRK-IMM-v1") continue;
      if (key == "mu_0") label = "Model probability · constant velocity";
      if (key == "mu_1" && model.variant.starts_with("CV-CT"))
        label = "Model probability · coordinated turn";
      if ((key == "mu_1" && model.variant == "CV-CA") || (key == "mu_2" && model.variant == "CV-CT-CA"))
        label = "Model probability · constant acceleration";
      break;
    }
    return {key, label, "Posterior motion-model probability, μ. Following the update, this is the tracker’s estimated probability for the named motion model."};
  }
  static constexpr RecordLabel labels[]{
      {"Outcome", "Outcome", "The evaluator decides an outcome when a scoring condition is met or evaluation ends."},
      {"run", "Run number", "Run index. Single runs use --run-index (default 0). Campaigns start at campaign.run_index_base."},
      {"idx", "Dwell number", "Dwell: one transmit-receive interval of a look."},
      {"look_start_us", "Look start", "Start time of the first dwell in the look."},
      {"waveform", "Waveform", "Number identifying the radar waveform used for this dwell."},
      {"combine", "Integration method", "Method used to combine measurements from the dwells of this look."},
      {"b_hat_rad", "Pointing bearing", "Commanded beam bearing for this dwell."},
      {"e_hat_rad", "Pointing elevation", "Commanded beam elevation for this dwell."},
      {"r_hat_m", "Pointing range", "Distance to the center of the accepted range interval."},
      {"gate_half_m", "Range gate half-width", "Distance from the center to either end of the accepted range interval."},
      {"threshold_lin", "Detection threshold", "Threshold for declaring a detection, on a linear scale."},
      {"energy_j", "Energy", "Energy used by this dwell."},
      {"n_bins_gate", "Bins in gate", "Number of range bins inside the gate."},
      {"n_bins_computed", "Computed bins", "Number of range bins with a computed sample."},
      {"n_det", "Detections", "Number of detections credited to this dwell."},
      {"n_rows", "Recorded rows", "Number of target rows for this dwell. At zero, all target fields are empty."},
      {"row", "Row number", "Truth row index within the dwell (0-based)."},
      {"truth_target_id", "Simulated target ID", "ID of the simulated target described by this row."},
      {"truth_bound", "Target linked to track", "1 for the target linked to the track, even if the look ends the track. 0 for every other target and in a look without a track."},
      {"truth_in_gate", "Target inside gate", "1 if the sensor included this target in the dwell calculation."},
      {"truth_gate_reason", "Gate decision", "First failed inclusion condition. Empty for an in-gate target."},
      {"truth_t_us", "Target sample time", "Time used to sample the target's actual state."},
      {"truth_range_m", "Target range", "Simulated range of the target at this dwell."},
      {"truth_b_rad", "Target bearing", "Simulated bearing of the target at this dwell."},
      {"truth_e_rad", "Target elevation", "Simulated elevation of the target at this dwell."},
      {"truth_vr_mps", "Target radial velocity", "Simulated radial velocity of the target at this dwell."},
      {"truth_bin", "Target range bin", "Bin number that holds the target."},
      {"truth_snr_mean_lin", "Mean target SNR", "Signal-to-noise ratio. Mean signal-to-noise ratio before antenna pattern effects."},
      {"truth_snr_inst_lin", "Instantaneous target SNR", "Signal-to-noise ratio. Instantaneous signal-to-noise ratio before noise is added."},
      {"truth_sigma_lin", "Sum-channel response", "Signed antenna voltage response in the sum channel."},
      {"truth_pointing_loss_db", "Pointing loss", "Signal loss attributed to the beam pointing away from the target."},
      {"truth_scan_gain_db", "Scan gain", "Antenna gain at this scan angle."},
      {"truth_doppler_loss_db", "Doppler loss", "Doppler mismatch loss."},
      {"truth_illum", "Illumination count", "Illumination sequence number for the fluctuation sample."},
      {"truth_bin_det", "Target bin detected", "A detection occurred in the target's bin (with non-coherent integration: the look's decision)."},
      {"truth_det_id", "Target detection ID", "Detection ID of that bin; empty without a detection."},
      {"truth_n_contrib", "Contributing targets", "Number of contributing targets of the bin."},
      {"truth_merged", "Merged detection", "1 if multiple targets contributed to this detection's range bin, otherwise 0."},
      {"det_id", "Detection ID", "Sensor detection ID."},
      {"k_int", "Integrated dwells", "Number of integrated dwells."},
      {"bin", "Range bin", "Index of the range bin containing the detection."},
      {"range_m", "Range", "Measured distance from the radar."},
      {"r_e_lin", "Elevation monopulse ratio", "Elevation monopulse ratio (mean ratio for integrated dwells)."},
      {"r_b_lin", "Bearing monopulse ratio", "Bearing monopulse ratio."},
      {"e_rad", "Elevation", "Measured elevation."},
      {"b_rad", "Bearing", "Measured bearing."},
      {"sigma_e_rad", "Elevation uncertainty", "Standard deviation of the measured elevation."},
      {"sigma_b_rad", "Bearing uncertainty", "Standard deviation of the measured bearing."},
      {"rho_be", "Bearing–elevation correlation", "Correlation coefficient of the measured angles."},
      {"sigma_r_m", "Range uncertainty", "Sensor-reported standard deviation of the range measurement."},
      {"t_meas_us", "Measurement time", "Measurement time stamp."},
      {"angle_src", "Angle source", "Method used to measure the angles. Sensor detections use monopulse."},
      {"domain_warn", "Angle-domain warning", "1 if the sensor issued an angle-domain warning for this detection, otherwise 0."},
      {"assoc", "Association result", "How the tracker used this detection."},
      {"assoc_track_id", "Assigned track", "Track that received the detection. Empty when the detection was not assigned."},
      {"truth_provenance", "Detection origin", "ID of the simulated target attributed to this measurement. Empty for a false alarm."},
      {"truth_false_alarm", "False alarm", "1 if the sensor detected noise with no contributing targets, otherwise 0."},
      {"look_no", "Look number", "Sequence number of this completed look on its track, starting at one. Empty for search or unfinished jobs."},
      {"t_req_us", "Request time", "Time the job was created."},
      {"t_term_us", "Termination time", "Time the job ended, or the run end time for a job still waiting."},
      {"start_delay_us", "Start delay", "Time from release to dispatch. Empty without execution."},
      {"interval_us", "Look interval", "Time since the preceding executed look on this track. Empty for search, unexecuted jobs or the first look."},
      {"rel_deadline_us", "Relative deadline", "Time allowed from release until the deadline."},
      {"next_release_us", "Next release", "Release time of the next job requested for the same track during this job's termination processing."},
      {"next_deadline_us", "Next deadline", "Deadline of the next job requested for this track."},
      {"next_k", "Next dwell count", "Number of dwells requested for the next job."},
      {"next_waveform", "Next waveform", "Waveform number for the first dwell of the next job."},
      {"n_decisions", "Policy decisions", "Number of decisions the scheduling policy reported while this job was ending."},
      {"wf1", "Waveform · dwell 2", "Waveform number of dwell 2. Empty unless the job completed and included that dwell."},
      {"wf2", "Waveform · dwell 3", "Waveform number of dwell 3. Empty unless the job completed and included that dwell."},
      {"wf3", "Waveform · dwell 4", "Waveform number of dwell 4. Empty unless the job completed and included that dwell."},
      {"wf4", "Waveform · dwell 5", "Waveform number of dwell 5. Empty unless the job completed and included that dwell."},
      {"wf5", "Waveform · dwell 6", "Waveform number of dwell 6. Empty unless the job completed and included that dwell."},
      {"aim_t_us", "Pointing time", "Time of the first dwell used to compare the commanded direction with the actual target."},
      {"aim_r_m", "Pointing range", "Range at the center of the receive window for this look."},
      {"aim_b_rad", "Pointing bearing", "Commanded beam bearing."},
      {"aim_e_rad", "Pointing elevation", "Commanded beam elevation."},
      {"detected", "Detection recorded", "A detection was assigned to this track (finished looks only)."},
      {"n_det_assigned", "Assigned detections", "Number of detections assigned to this track."},
      {"y0_lin", "Detection score · dwell 1", "Assigned detection statistic for dwell 1. Empty if no value was recorded for that dwell."},
      {"y1_lin", "Detection score · dwell 2", "Assigned detection statistic for dwell 2. Empty if no value was recorded for that dwell."},
      {"y2_lin", "Detection score · dwell 3", "Assigned detection statistic for dwell 3. Empty if no value was recorded for that dwell."},
      {"y3_lin", "Detection score · dwell 4", "Assigned detection statistic for dwell 4. Empty if no value was recorded for that dwell."},
      {"y4_lin", "Detection score · dwell 5", "Assigned detection statistic for dwell 5. Empty if no value was recorded for that dwell."},
      {"y5_lin", "Detection score · dwell 6", "Assigned detection statistic for dwell 6. Empty if no value was recorded for that dwell."},
      {"nis", "NIS", "Normalized innovation squared. Measures the measurement residual relative to its predicted uncertainty."},
      {"nis_dim", "Innovation dimension", "Number of measurement dimensions in the discrepancy statistic (three)."},
      {"meas_t_us", "Measurement time", "Time stamp of the measurement."},
      {"meas_r_m", "Measured range", "Measured range."},
      {"meas_b_rad", "Measured bearing", "Measured bearing."},
      {"meas_e_rad", "Measured elevation", "Measured elevation."},
      {"innov_r_m", "Range innovation", "Measured range minus predicted range."},
      {"innov_b_rad", "Bearing innovation", "Measured bearing minus predicted bearing, wrapped to one turn."},
      {"innov_e_rad", "Elevation innovation", "Measured elevation minus predicted elevation."},
      {"t_post_us", "Estimate time", "Time of the track estimate after an own-look update or filter initialization."},
      {"x_e_m", "Estimated position · east", "East component of the updated position estimate after combining motion models."},
      {"x_n_m", "Estimated position · north", "North component of the updated position estimate after combining motion models."},
      {"x_u_m", "Estimated position · up", "Up component of the updated position estimate after combining motion models."},
      {"v_e_mps", "Velocity · east", "East component of the updated velocity estimate after combining motion models."},
      {"v_n_mps", "Velocity · north", "North component of the updated velocity estimate after combining motion models."},
      {"v_u_mps", "Velocity · up", "Up component of the updated velocity estimate after combining motion models."},
      {"cov_00", "Covariance 0, 0", "Estimated error variance of east position after the update."},
      {"cov_01", "Covariance 0, 1", "Estimated error covariance between east position and north position after the update."},
      {"cov_02", "Covariance 0, 2", "Estimated error covariance between east position and up position after the update."},
      {"cov_03", "Covariance 0, 3", "Estimated error covariance between east position and east velocity after the update."},
      {"cov_04", "Covariance 0, 4", "Estimated error covariance between east position and north velocity after the update."},
      {"cov_05", "Covariance 0, 5", "Estimated error covariance between east position and up velocity after the update."},
      {"cov_11", "Covariance 1, 1", "Estimated error variance of north position after the update."},
      {"cov_12", "Covariance 1, 2", "Estimated error covariance between north position and up position after the update."},
      {"cov_13", "Covariance 1, 3", "Estimated error covariance between north position and east velocity after the update."},
      {"cov_14", "Covariance 1, 4", "Estimated error covariance between north position and north velocity after the update."},
      {"cov_15", "Covariance 1, 5", "Estimated error covariance between north position and up velocity after the update."},
      {"cov_22", "Covariance 2, 2", "Estimated error variance of up position after the update."},
      {"cov_23", "Covariance 2, 3", "Estimated error covariance between up position and east velocity after the update."},
      {"cov_24", "Covariance 2, 4", "Estimated error covariance between up position and north velocity after the update."},
      {"cov_25", "Covariance 2, 5", "Estimated error covariance between up position and up velocity after the update."},
      {"cov_33", "Covariance 3, 3", "Estimated error variance of east velocity after the update."},
      {"cov_34", "Covariance 3, 4", "Estimated error covariance between east velocity and north velocity after the update."},
      {"cov_35", "Covariance 3, 5", "Estimated error covariance between east velocity and up velocity after the update."},
      {"cov_44", "Covariance 4, 4", "Estimated error variance of north velocity after the update."},
      {"cov_45", "Covariance 4, 5", "Estimated error covariance between north velocity and up velocity after the update."},
      {"cov_55", "Covariance 5, 5", "Estimated error variance of up velocity after the update."},
      {"cons_miss", "Consecutive looks without detection", "Consecutive own looks without a detection assigned to this track, this look included. Zero when this look has one. An update from another track's look also restarts the count."},
      {"n_opp_updates", "Opportunistic updates", "Number of other tracks updated with this look's detections."},
      {"deleted", "Track deleted", "The track ended in this look's processing."},
      {"delete_reason", "Deletion reason", "Why this track was deleted. Empty if the look did not end it."},
      {"truth_aim_r_m", "Target range at pointing", "Actual target range at the commanded aim time."},
      {"truth_aim_b_rad", "Target bearing at pointing", "Actual target bearing at the commanded aim time."},
      {"truth_aim_e_rad", "Target elevation at pointing", "Actual target elevation at the commanded aim time."},
      {"aim_err_r_m", "Range pointing error", "Commanded range minus actual target range at the aim time."},
      {"aim_err_b_rad", "Bearing pointing error", "Commanded bearing minus actual target bearing at the aim time, wrapped at half a turn."},
      {"aim_err_e_rad", "Elevation pointing error", "Commanded elevation minus actual target elevation at the aim time."},
      {"aim_err_cross_m", "Cross-range pointing error", "Distance across the line of sight corresponding to the beam's angular pointing error."},
      {"aim_err_b_bw", "Bearing error in beamwidths", "Bearing pointing error divided by bearing beamwidth, with the sign of that error."},
      {"aim_err_e_bw", "Elevation error in beamwidths", "Elevation pointing error divided by elevation beamwidth, with the sign of that error."},
      {"truth_p_e_m", "Target position · east", "Simulated position east of the target at the time of the compared estimate."},
      {"truth_p_n_m", "Target position · north", "Simulated position north of the target at the time of the compared estimate."},
      {"truth_p_u_m", "Target position · up", "Simulated position up of the target at the time of the compared estimate."},
      {"truth_v_e_mps", "Target velocity · east", "Simulated velocity east of the target at the time of the compared estimate."},
      {"truth_v_n_mps", "Target velocity · north", "Simulated velocity north of the target at the time of the compared estimate."},
      {"truth_v_u_mps", "Target velocity · up", "Simulated velocity up of the target at the time of the compared estimate."},
      {"truth_a_mps2", "Target acceleration", "Size of the target's actual acceleration used in the maneuver test."},
      {"est_err_pos_m", "Position error", "Distance between the estimated and actual positions."},
      {"est_err_vel_mps", "Velocity error", "Magnitude of the difference between the estimated and actual velocities."},
      {"nees3", "Position NEES", "Normalized estimation error squared. Squared position error scaled by the estimate's position uncertainty."},
      {"nees6", "Position–velocity NEES", "Normalized estimation error squared. Squared position and velocity error scaled by their joint uncertainty."},
      {"f1_pre_ok", "Pre-pointing accuracy check", "1 if the pre-pointing accuracy check passed, 0 if it failed. Empty if no test was made."},
      {"f1_lost", "Position-error loss", "Whether the evaluator had already judged this target lost because of position error when the job ended."},
      {"man0", "Maneuver 1", "Whether the target's acceleration met maneuver threshold 0. Empty without a sample or that threshold."},
      {"man1", "Maneuver 2", "Whether the target's acceleration met maneuver threshold 1. Empty without a sample or that threshold."},
      {"man2", "Maneuver 3", "Whether the target's acceleration met maneuver threshold 2. Empty without a sample or that threshold."},
      {"man3", "Maneuver 4", "Whether the target's acceleration met maneuver threshold 3. Empty without a sample or that threshold."},
      {"t_us", "Simulation time", "Time of the record (processing time)."},
      {"event", "Event", "Event name. Use this to look up the payload below."},
      {"qclass", "Processing class", "Processing order for queued events at the same time. Empty for events recorded outside the queue."},
      {"source", "Reported by", "Simulation component that reported the event."},
      {"reason", "Reason", "Event-specific outcome or rule, when supplied."},
      {"code", "Issue code", "Recorded diagnostic identifier. Empty for ordinary events."},
      {"tag", "Event detail", "Event-specific text, when supplied."},
      {"t_evt_us", "Event time", "Time the recorded event occurred."},
      {"cause", "Cause", "Failure cause, or — when this event records no failure."},
      {"sub", "Detailed reason", "Detailed decision reason. Empty when the decision has no additional reason."},
      {"sub_cov", "Coverage detail", "Detailed coverage reason. Empty unless the detailed reason is coverage."},
      {"axes", "Failed axes", "Axes on which the tracking accuracy test failed. Empty when no axis is reported."},
      {"dr_m", "Range error", "Actual range minus estimated range."},
      {"db_rad", "Bearing error", "Actual bearing minus estimated bearing, wrapped to (-pi, pi]."},
      {"de_rad", "Elevation error", "Actual elevation minus estimated elevation."},
      {"thb_rad", "Bearing beamwidth", "Bearing beamwidth used for this accuracy test."},
      {"the_rad", "Elevation beamwidth", "Elevation beamwidth used for this accuracy test."},
      {"dn", "Normalized error distance", "Distance from the estimate to the target on the evaluator's normalized error scale."},
      {"swap_to", "New target ID", "New target ID after a track assignment swap. Empty for other events."},
      {"p_e_m", "Position · east", "Position east."},
      {"p_n_m", "Position · north", "Position north."},
      {"p_u_m", "Position · up", "Position up."},
      {"a_e_mps2", "Acceleration · east", "Acceleration east."},
      {"a_n_mps2", "Acceleration · north", "Acceleration north."},
      {"a_u_mps2", "Acceleration · up", "Acceleration up."},
      {"in_cov", "In coverage", "1 if the target is inside the modeled radar coverage, otherwise 0."},
      {"rcs_mean_m2", "Mean RCS", "Radar cross section (m²). Gives the configured mean reflecting area."},
      {"j", "Interval number", "Index of this beam-occupancy interval."},
      {"occ_track_us", "Tracking time", "Recorded tracking time inside this beam-occupancy interval (µs)."},
      {"occ_init_us", "Track initiation time", "Recorded track initiation time inside this beam-occupancy interval (µs)."},
      {"occ_confirm_us", "Track confirmation time", "Recorded track confirmation time inside this beam-occupancy interval (µs)."},
      {"occ_search_us", "Search time", "Recorded search time inside this beam-occupancy interval (µs)."},
      {"occ_sw_us", "Switching time", "Recorded switching time inside this beam-occupancy interval (µs)."},
      {"occ_stop_decision_us", "Decision-hold time", "Recorded time spent in decision holds inside this beam-occupancy interval (µs)."},
      {"occ_reserved_us", "Reserved time", "Recorded reserved time inside this beam-occupancy interval (µs)."},
      {"occ_idle_us", "Idle time", "Recorded idle time inside this beam-occupancy interval (µs)."},
      {"job_id", "Job ID", "Identifies the job within this run."},
      {"task_kind", "Job kind", "Job: a request for beam time that the scheduler dispatches."},
      {"job_state", "Job state", "Recorded execution state of this job."},
      {"kind", "Job kind", "Job: a request for beam time that the scheduler dispatches."},
      {"track_id", "Track ID", "Identifies the track that this record concerns."},
      {"target_id", "Target ID", "Identifies the simulated target."},
      {"release_req_us", "Requested release", "Release time requested for the job, before any adjustment for minimum revisit spacing."},
      {"release_us", "Release", "Time from which the job may run, after any adjustment for minimum revisit spacing."},
      {"start_us", "Start", "Time the job started on the antenna (µs)."},
      {"end_us", "Finish", "Time recorded execution finished (µs)."},
      {"planned_end_us", "Planned finish", "The current schedule provides this end time while the recorded finish is pending (µs)."},
      {"deadline_us", "Deadline", "Absolute due time (µs)."},
      {"wait_us", "Wait", "Elapsed time from release until execution began (µs)."},
      {"lateness_us", "Lateness", "Signed finish time minus deadline (µs)."},
      {"k", "Dwells per look", "Dwell: one transmit-receive interval of a look."},
      {"dwell_us", "Dwell length", "Length of each dwell of this look."},
      {"truth_rcs_m2", "RCS", "Radar cross section (m²). Describes how strongly the simulated target reflects radar energy on this dwell."},
      {"truth_obs_snr_lin", "Target-cell return", "Observed score, including noise, in the simulated target’s cell (linear)."},
      {"snr_lin", "Detection score", "Observed signal-to-noise statistic of this detection, integrated across dwells when applicable (linear)."},
      {"pd_hat_used", "Estimated detection probability", "The tracker’s detection-probability estimate used for this look (probability)."},
      {"p_exist", "Existence probability", "Estimated probability that this track represents an actual target."},
      {"wf0", "First waveform", "Identifies the radar pulse pattern used for the first dwell, recorded when the job finishes."},
      {"clamped", "Release delayed", "The minimum revisit spacing delayed this release."},
      {"state", "State", "The recorded state of this job."},
      {"end_cause", "End cause", "The recorded reason the job terminated."},
      {"TRACK", "Track", "Beam time observing established tracks."},
      {"INIT", "Start tracks", "Beam time starting new tracks."},
      {"CONFIRM", "Confirm tracks", "Beam time of Confirm tracks jobs."},
      {"SEARCH", "Search", "Beam time of search jobs."},
      {"DEC", "Decision holds", "Beam time charged to a decision (µs)."},
      {"STOP", "Decision holds", "Time the antenna was held for a policy decision."},
      {"BLOCK", "Reserved", "Time reserved in the schedule."},
      {"SWITCH", "Switching", "Time charged for beam switching."},
      {"Idle", "Idle", "Elapsed time with no recorded antenna activity in this interval."},
      {"RSV", "Reserved", "Time reserved in the schedule (µs)."},
      {"t_sw", "Switching", "Time charged for beam switching (µs)."},
      {"i1", "Integer 1", "Event argument. Meaning and unit depend on the event type."},
      {"i2", "Integer 2", "Event argument. Meaning and unit depend on the event type."},
      {"f1", "Value 1", "Event argument. Meaning and unit depend on the event type."},
      {"f2", "Value 2", "Event argument. Meaning and unit depend on the event type."},
      {"f3", "Value 3", "Event argument. Meaning and unit depend on the event type."}};
  for (const auto& item : labels) if (item.key == key) return item;
  return {key, key, {}};
}

struct InspectedRecord {
  std::string title, outcome;
  std::string note;  // one sentence below the fields, empty for none
  Time inspected = 0;
  std::int64_t restamped_wall_us = -1;  // ViewModel::wall_us of the frame that last set inspected to the display time
  TrackId track = 0;
  std::optional<std::int64_t> aircraft;
  std::vector<InspectionField> fields;
  std::optional<std::pair<Time, Time>> interval;
  std::optional<std::pair<Ring, std::uint64_t>> record_row;
  bool analyst = false;
  std::size_t observation_fields_begin = std::string::npos;
  int slot = 0;
  std::optional<JobId> job;
  std::optional<Time> dwell_start;

  std::optional<Time> retained_from(const RecordStores& stores) const {
    if (!record_row) return {};
    const auto& [ring, sequence] = *record_row;
    const auto& store = stores[ring];
    if (store.size() && store.seq(0) > sequence) return store.first_time();
    return {};
  }
};

inline std::string inspected_subject(const InspectedRecord& record, const RunStatic* run = nullptr,
                                     std::string_view separator = " · ") {
  if (record.interval) return interval_heading(record.interval->first, record.interval->second);
  if (record.title == "Detection details") return record.outcome.empty() ? "Detection" : record.outcome;
  if (record.title == "Look details") {
    const std::string kind = "Look";
    const auto field = std::find_if(record.fields.begin(), record.fields.end(),
        [](const auto& f) { return f.name == "job_id"; });
    return field != record.fields.end() && !field->value.empty() ? kind + std::string(" ") + field->value : kind;
  }
  if (record.title == "Event details" && !record.outcome.empty()) {
    auto text = record.outcome;
    if (record.aircraft) {
      const auto target = target_label(run, *record.aircraft);
      if (text.find(target) == std::string::npos) text.append(separator).append(target);
    } else if (record.track) text.append(separator).append("Track ").append(std::to_string(record.track));
    return text;
  }
  if (record.job) return "Job " + std::to_string(*record.job);
  if (record.track) return "Track " + std::to_string(record.track);
  if (record.aircraft) return "Target " + target_label(run, *record.aircraft);
  return record.title.ends_with(" details") ? record.title.substr(0, record.title.size() - 8) : record.title;
}

struct RunInspection {
  std::optional<InspectedRecord> selected, nearby, pinned;
  std::optional<Selection> history_selection;
  std::optional<std::pair<Time, Time>> zoom_interval;
  int zoom_slot = -1;
  bool pinned_is_current = false;
  std::optional<std::string> detail_copy;
  std::string selected_field;
  bool copied_from_pin = false;
  bool copy_analyst = false;
  std::uint64_t follow_request = 0;
  std::uint64_t selection_revision = 0;
  std::string source;
  std::string recording;  // manifest hash of the recording that source holds
  std::uint64_t epoch = 0;

  // Recordings at different levels can have the same result hash.
  static std::string_view recording_id(const auto& folder) noexcept { return folder.manifest_hash; }

  // True when the pane has to start again: another source, another live run of the same source, or another recording in
  // the same folder. current_recording is empty for a live run and while a recording loads.
  bool outdated(std::string_view current_source, std::string_view current_recording, std::uint64_t live_epoch,
                bool live) const {
    if (source != current_source || (live && epoch != live_epoch)) return true;
    return !current_recording.empty() && !recording.empty() && recording != current_recording;
  }

  void select(InspectedRecord record) {
    ++selection_revision;
    detail_copy.reset();
    selected_field.clear();
    pinned_is_current = false;
    selected = std::move(record);
    nearby.reset();
    history_selection.reset();
  }
  void clear_selection() {
    ++selection_revision;
    selected.reset();
    nearby.reset();
    detail_copy.reset();
    selected_field.clear();
    history_selection.reset();
    pinned_is_current = false;
  }
  void restrict_viewpoint() {
    if (copy_analyst) detail_copy.reset();
    if (history_selection) {
      history_selection->targets.clear();
      if (history_selection->tracks.empty()) history_selection.reset();
    }
    auto restrict_record = [](std::optional<InspectedRecord>& record) {
      if (!record) return;
      if (record->analyst) record.reset();
      else {
        record->aircraft.reset();
        const auto analyst = [](const InspectionField& field) { return field.analyst; };
        if (record->observation_fields_begin != std::string::npos) {
          const auto end = record->fields.begin() + record->observation_fields_begin;
          record->observation_fields_begin -= std::count_if(record->fields.begin(), end, analyst);
        }
        std::erase_if(record->fields, analyst);
      }
    };
    restrict_record(selected);
    restrict_record(nearby);
    restrict_record(pinned);
  }
};

// Only the Run workspace attaches its investigation to an observation panel.
// Other instances, including either side of a comparison, stay independent.
class RunObservation : public Panel {
 public:
  RunInspection* investigation = nullptr;
  int run_slot = -1;
  std::function<void()> draw_map_viewpoint;
  std::function<void()> open_recorded_tracks;
  // The replay index identifies an event by its row in the recording's event store.
  virtual void refresh_track(PanelContext&, RunInspection&) {}
  virtual bool includes_event(const ViewModel&, std::size_t) const { return false; }
  virtual bool reveal_event(PanelContext&, std::uint64_t) { return false; }
  std::function<void(std::size_t)> seek_recorded_event;
  using SeparationPartner = std::function<std::optional<std::int64_t>(const ViewModel&, std::size_t)>;
  SeparationPartner separation_partner = nullptr;
};

}  // namespace sim::gui
