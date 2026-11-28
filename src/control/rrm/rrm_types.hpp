// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/control/rrm/rrm_types.hpp (sim_control, internal). Small types shared by the resource manager (CH08 8.2 - 8.15)
// and the plugin host: model variants, the task identifier of CH08 8.1.1, job end causes, the record row of the
// CH08 8.5.2 tokens, the dispatcher's looks.csv columns and the pointing triple of MDL-RRM-POINTING-v1.
#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <optional>
#include <string_view>

#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

namespace sim::control::rrm {

using plugin::BeamState;
using plugin::JobKind;
using plugin::JobState;
using plugin::kNoTime;
using plugin::ReleaseMode;
using plugin::StopKind;

// Model variants (codes = the RadarView getters of CH08 8.6.4; MDL-RRM-POINTING-v1 has no getter).
// PLANNED (8.3.5): its code stays, and the registry does not offer it in this version.
enum class TimelineVariant : std::uint8_t { WORK_CONSERVING = 0, PLANNED = 1 };            // MDL-RRM-TIMELINE-v1
enum class OverloadVariant : std::uint8_t { DEFER_MINREV = 0, SKIP = 1, CATCHUP = 2 };      // MDL-RRM-OVERLOAD-v1
enum class DecisionOverheadVariant : std::uint8_t { ZERO = 0, HOLD_DECLARED = 1, RESERVE_ONLY = 2 };  // DECOVH
enum class RelookVariant : std::uint8_t { NOMINAL = 0, FAST = 1 };                         // MDL-RRM-RELOOK-v1
enum class PointingVariant : std::uint8_t { LOOK_START = 0, REQUEST_TIME = 1 };            // MDL-RRM-POINTING-v1
enum class SearchVariant : std::uint8_t { NONE = 0, SCHEDULED = 1, RESERVED = 2 };         // MDL-RRM-SEARCH-v1

// Task identifier of CH08 8.1.1: (TRACK | INIT | CONFIRM, TrackId) or (SEARCH, c).
struct TaskKey {
  JobKind kind = JobKind::TRACK;
  std::uint64_t id = 0;
  friend constexpr auto operator<=>(const TaskKey&, const TaskKey&) = default;
};

// End cause of a job (JobRecord.end_reason, CH08 8.2.1; CH12 end_cause). SCENARIO_END is only written to the
// JOB record of JOB_UNSERVED (the job itself keeps its state, 8.2.4).
enum class EndCause : std::uint8_t { NONE = 0, EXPIRY = 1, PLUGIN = 2, TRACK_END = 3, SCENARIO_END = 4 };

// Pointing of a look: gate centre, beam bearing and elevation (BE), predicted radial velocity (EQ-08-008).
struct Aim {
  double r_hat_m = 0.0;
  double b_hat_rad = 0.0;
  double e_hat_rad = 0.0;
  double rdot_hat_mps = 0.0;
};

// One record of the CH08 8.5.2 table (and the warnings W-POINTFOV, W-POINTRMIN, W-PLG): the token, its time and
// its fields. The members are named after the events.csv columns of CH12 12.3.3 (job_id, track_id, i1, i2, f1,
// reason, tag); which ones a token fills is the CH12 12.3.2 row of that token (api_adapters.cpp maps a record to
// that row). Text members are valid during the IRrmEvents::record call only (copy them).
struct RrmRecord {
  std::string_view token;
  Time t_us = 0;
  JobId job_id = 0;
  TrackId track_id = 0;
  std::int64_t i1 = 0;
  std::int64_t i2 = 0;
  double f1 = 0.0;
  double f2 = 0.0;                              // W-POINTFOV only: f1, f2 = predicted b, e (CH12 12.3.2)
  std::string_view reason;
  std::string_view tag;
};

// The job the run requested first for the same track during another job's terminal processing (looks.csv next_*).
struct NextJobColumns {
  Time release_us = kNoTime;
  Time deadline_us = kNoTime;
  std::int64_t k = 0;
  std::int64_t waveform = 0;                    // waveform of its first dwell
};

// The dispatcher's columns of one looks.csv row (CH12 12.5.2, columns 2 - 37), handed to the record side at the end
// of the job's terminal processing (ResourceManager::fill_look_row). An empty optional is an empty cell.
// outcome_columns says who sends columns 38 - 97: track management, from the LookOutcome of a DONE look of a track
// (CH07 7.13.2), or the dispatcher, all empty, together with these columns (every other job).
struct LookColumns {
  JobId job_id = 0;
  JobKind kind = JobKind::TRACK;
  TrackId track_id = 0;                         // 0: empty cell (SEARCH)
  std::optional<std::int64_t> look_no;
  JobState state = JobState::DONE;
  EndCause end_cause = EndCause::NONE;          // NONE: empty cell (DONE)
  Time t_req_us = 0;
  Time release_req_us = 0;
  Time release_us = 0;
  Time deadline_us = 0;
  std::optional<Time> start_us, end_us;
  Time t_term_us = 0;
  std::optional<Time> lateness_us, start_delay_us, interval_us;
  Time rel_deadline_us = 0;
  std::int64_t k = 0;
  bool clamped = false;
  std::optional<NextJobColumns> next;
  std::int64_t n_decisions = 0;
  std::array<std::optional<std::int64_t>, 6> waveform{};   // wf0 .. wf5 (CH12 12.5.2); wf5 stays empty (k <= 5)
  LookCombine combine = LookCombine::BLAIR_OR;
  // aim_t_us .. threshold_lin (columns 33 - 37): from the first dwell command; nullopt without one (a SEARCH look
  // makes none, CH08 8.5.2)
  struct Aim0 {
    Time t_us;
    double r_m, b_rad, e_rad, threshold_lin;
  };
  std::optional<Aim0> aim;
  bool outcome_columns = false;
};

constexpr std::string_view kind_token(JobKind k) noexcept {
  switch (k) {
    case JobKind::TRACK: return "TRACK";
    case JobKind::INIT: return "INIT";
    case JobKind::CONFIRM: return "CONFIRM";
    case JobKind::SEARCH: return "SEARCH";
  }
  return "";
}

constexpr std::string_view state_token(JobState s) noexcept {
  switch (s) {
    case JobState::DONE: return "DONE";
    case JobState::DISCARDED: return "DISCARDED";
    case JobState::CANCELLED: return "CANCELLED";
    case JobState::PENDING: return "PENDING";
    case JobState::RELEASED: return "RELEASED";
    case JobState::RUNNING: return "RUNNING";
  }
  return "";
}

constexpr std::string_view mode_token(ReleaseMode m) noexcept {
  return m == ReleaseMode::EXPLICIT ? std::string_view("EXPLICIT") : std::string_view("PERIODIC");
}

constexpr std::string_view end_cause_token(EndCause c) noexcept {
  switch (c) {
    case EndCause::NONE: return "";
    case EndCause::EXPIRY: return "EXPIRY";
    case EndCause::PLUGIN: return "PLUGIN";
    case EndCause::TRACK_END: return "TRACK_END";
    case EndCause::SCENARIO_END: return "SCENARIO_END";
  }
  return "";
}

constexpr std::string_view stop_token(StopKind k) noexcept {   // DECISION is the one stop kind (CH08 8.13)
  return k == StopKind::DECISION ? std::string_view("DECISION") : std::string_view("");
}

constexpr std::string_view decovh_token(DecisionOverheadVariant v) noexcept {
  switch (v) {
    case DecisionOverheadVariant::ZERO: return "ZERO";
    case DecisionOverheadVariant::HOLD_DECLARED: return "HOLD-DECLARED";
    case DecisionOverheadVariant::RESERVE_ONLY: return "RESERVE-ONLY";
  }
  return "";
}

}  // namespace sim::control::rrm
