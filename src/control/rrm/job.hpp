// SPDX-License-Identifier: MIT
// src/control/rrm/job.hpp (sim_control, internal). MDL-RRM-JOB-v1: the JobRecord of CH08 8.2.1, its plugin view and
// the execution time EQ-08-001.
#pragma once

#include <cstdint>

#include <pharos/plugin_api.hpp>

#include "control/rrm/rrm_types.hpp"

namespace sim::control::rrm {

struct JobRecord {                       // CH08 8.2.1 field table
  JobId id = 0;
  JobKind kind = JobKind::TRACK;
  TrackId track = 0;                     // 0 for SEARCH
  JobState state = JobState::PENDING;
  ReleaseMode mode = ReleaseMode::EXPLICIT;
  Time request_us = kNoTime;
  Time release_req_us = kNoTime;         // r_req
  Time release_us = kNoTime;             // r (after the clamp EQ-08-002)
  Time deadline_us = kNoTime;            // d
  Time deadline_req_us = kNoTime;        // d set by the request; not changed by update_pending
  Time expiry_us = kNoTime;              // x; kNoTime if none
  Time latest_start_us = kNoTime;        // l (J7); kNoTime if none
  Time period_us = kNoTime;              // T of a PERIODIC request
  std::int8_t k = 1;                     // never 0 once stored
  std::int8_t waveform = 8;              // radar.waveform.id
  Time dwell_us = 0;                     // t_d,J, the length of each dwell of the look (EQ-06-092)
  Time exec_us = 0;                      // C_J (EQ-08-001)
  double weight = 1.0;
  std::int32_t search_cell = -1;         // cell task index c of a SEARCH job (8.1.1, 8.8.1)
  Aim aim_req{};                         // experimental REQUEST-TIME pointing (EQ-08-010)
  Time fixed_start_us = kNoTime;         // PLANNED (8.3.5; not offered in this version): kNoTime in v1
  // Only an L2 plug-in in KEY mode supplies this key, at the last dispatch where the job was eligible.
  plugin::DispatchKey priority_key{};
  Time start_us = kNoTime, end_us = kNoTime;
  bool clamped = false;
  std::uint32_t version = 0;
  EndCause end_reason = EndCause::NONE;
  // Host bookkeeping. JobView does not show these fields.
  std::uint64_t task_id = 0;             // second part of the TaskKey: TrackId, or the cell task c of a SEARCH job
  Time t_state_us = kNoTime;             // time of the last state transition (CH11 11.0.3 JOB t_state_us)
  bool request_time_aim = false;         // aim_req holds a REQUEST-TIME pointing
  // The started look, for its looks.csv row (CH12 12.5.2); set by Algorithm 8.5.
  std::int64_t look_no = 0;              // executed looks of the track up to this one (1, 2, ...); 0 for SEARCH
  Time prev_start_us = kNoTime;          // start of the track's previous executed look; kNoTime if none
  Time first_dwell_us = kNoTime;         // s_J + t_sw
  Aim aim0{};                            // pointing of the first dwell command (TRACK, INIT, CONFIRM)
  double threshold_lin = 0.0;            // eta or eta_k of the dwell commands (TRACK, INIT, CONFIRM)
};

[[nodiscard]] constexpr TaskKey task_of(const JobRecord& j) noexcept { return TaskKey{j.kind, j.task_id}; }

[[nodiscard]] constexpr bool is_unstarted(JobState s) noexcept {
  return s == JobState::PENDING || s == JobState::RELEASED;
}

// EQ-08-001: C_J = k_J t_d,J + t_sw.
[[nodiscard]] Time exec_time(int k, Time dwell_us, Time beam_switch_us);

// Read-only copy for plugins (CH08 8.6.4 JobView). mask_host_track: INIT and CONFIRM jobs show track 0 (8.6.4);
// the GUI path EngineReadView::host_jobs() passes false (8.15.4).
[[nodiscard]] plugin::JobView to_view(const JobRecord& j, bool mask_host_track);

}  // namespace sim::control::rrm
