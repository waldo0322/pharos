// SPDX-License-Identifier: MIT
// The state-table members of DUMP_VIEW (CH13 13.3b.9) that REQ-GUI-019 / TST-GUI-013 compare between a live view
// model and the replay view model of the same run: tracks, jobs, beam, wedges, truth. Built from a ViewModel only, so
// the same function serves both sources.
//   tracks  TrackId order: id, status, x_upd[6], p_upd[21], and p_exist, cons_miss, pd_hat from the track's last own
//           DONE look row with end_us <= t_disp in the LOOK store (13.2.15 row "p_exist, consecutive misses": the live
//           source is the last own look row, not TrackView)
//   jobs    JobId order: id, r_us, d_us, k, state
//   beam    state, running_job_id
//   wedges  dwell start order: t_us, r_hat_m, b_hat_rad, e_hat_rad
//   truth   TargetId order: target_id, t_us, p[3]; empty when the truth display is off
// SPEC-GAP: DUMP_VIEW belongs to the GUI script runner, which does not exist yet; its JSON writer can serialise this
// structure member for member.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "gui/model/snapshot.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui::replay {

struct DumpTrack {
  TrackId id = 0;
  TrackStatus status = TrackStatus::INIT;
  std::array<double, 6> x_upd{};
  std::array<double, 21> p_upd{};
  double p_exist = 0.0;                  // NaN: empty cell
  std::optional<std::int64_t> cons_miss;
  double pd_hat = 0.0;                   // NaN: empty cell
};
struct DumpJob {
  JobId id = 0;
  Time r_us = 0, d_us = 0;
  std::int32_t k = 0;
  JobStateCode state = JobStateCode::PENDING;
};
struct DumpBeam {
  BeamStateCode state = BeamStateCode::FREE;
  std::optional<JobId> running_job_id;
};
struct DumpWedge {
  Time t_us = 0;
  double r_hat_m = 0.0, b_hat_rad = 0.0, e_hat_rad = 0.0;
};
struct DumpTruth {
  std::int64_t target_id = 0;
  Time t_us = 0;
  std::array<double, 3> p{};
};

struct ViewDump {
  Time t_disp_us = -1;
  std::vector<DumpTrack> tracks;
  std::vector<DumpJob> jobs;
  DumpBeam beam;
  std::vector<DumpWedge> wedges;
  std::vector<DumpTruth> truth;
};

ViewDump dump_view(const ViewModel& vm);

// binary64 equality of the dump: the bits are equal, or both values are zero. CSV text writes -0.0 as 0 (EQ-12-001),
// so a live -0.0 comes back as +0.0 in replay.
bool same_real(double a, double b) noexcept;

}  // namespace sim::gui::replay
