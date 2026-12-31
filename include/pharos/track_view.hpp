// SPDX-License-Identifier: MIT
// include/pharos/track_view.hpp (sim_api, public; normative declarations of CH07 7.13.5).
// The declarations are those of CH07 7.13.5 unchanged, except that the spec's #include "pharos/types.hpp" is
// written <pharos/types.hpp>, the include form of this tree. Includes types.hpp and standard headers only;
// plugin_api.hpp (CH08 8.6.4) includes this header. All types are in namespace sim (ADR-0046).
#pragma once

#include <cstdint>
#include <optional>

#include <pharos/types.hpp>  // Time, TrackId, JobId, ClassId, Vec<N>, Mat<R,C>   (CH02 2.4a)

namespace sim {

enum class TrackStatus : std::uint8_t { INIT = 0, CONFIRMED = 1 };
enum class ModeId : std::uint8_t { NONE = 0, CV = 1, CT = 2, CA = 3 };
enum class LookCombine : std::uint8_t { BLAIR_OR = 0, NCI = 1 };      // = RadarView::look_combine(); LookExec.combine - 1
enum class LookKind : std::uint8_t { TRACK = 1, INIT = 2, CONFIRM = 3 };   // same codes as plugin::JobKind (= CH12 task_kind)
enum class EndReason : std::uint8_t {                                   // tokens of 7.10.3; codes = CH12 12.8.2
  NONE = 0, EXISTENCE = 1, COUNT_K = 2, SCORE = 3, NO_UPDATE = 4,       //   track_end_reason; NONE = not ended
  COVARIANCE = 5, COVERAGE_EXIT = 6, SHED = 7, REJECT = 8, INIT_FAIL = 9, SCENARIO_END = 10 };
enum class PlanStatus : std::uint8_t { OK = 0, NO_TRACK = 1, NO_ESTIMATE = 2, BAD_ARGUMENT = 3 };   // BAD_ARGUMENT: argument outside the domain of CH08 8.6.4

struct SnrSample {                      // one own look of a track (7.13.1 snr_hist)
  Time t_start_us;                      // first dwell start t_s
  std::int8_t k;
  std::int8_t waveform;
  LookCombine comb;
  double y[6];                          // per dwell statistic; NaN: no assigned detection or unused; NCI: y[0] = Z
};
struct ClassView {
  ClassId id;
  double weight, a_lat_max_mps2, a_lon_max_mps2, v_min_mps, v_max_mps;
};
struct PendingInfo {                    // unstarted TRACK job of the track (CH08 J2)
  Time release_us, deadline_us;
  std::int8_t k;
  bool started;                         // always false; kept for compatibility
};
struct MeasLast {                       // last 3-D measurement used by an own look (7.13.1)
  Time t_meas_us;
  double range_m, sigma_r_m, sigma_b_rad, sigma_e_rad;
};

struct TrackView {
  TrackId id;
  TrackStatus status;
  Time t_created_us, t_confirmed_us;    // t_confirmed_us = -1 while INIT
  double p_exist;                       // NaN if the track keeps no existence probability
  double pd_hat;                        // Estimate at the last event that changed the track. NaN unless the track is
                                        // confirmed, its predicted range is at least 1 m and the selected estimator
                                        // gives a value. CMLE-LB needs a valid fit, MEDIAN5 at least one look sample,
                                        // DESIGN neither.
  std::int32_t consecutive_misses, n_looks, n_hits, n_opp;
  Time t_last_look_us;                  // First dwell start after the beam switch for the last own look, or -1 before any own look.
  Time t_last_update_us;                // t_post
  Vec<6> x_upd;
  Mat<6,6> p_upd;
  std::uint8_t n_modes;
  ModeId mode_names[3];                 // unused entries NONE
  double mu[3];                         // unused entries NaN
  Vec<10> mode_x[3];                    // union state (EQ-07-018); absent components and unused entries NaN
  Mat<10,10> mode_p[3];
  double nis_last;                      // Gate statistic over range, bearing and elevation. NaN before the first IMM update.
  std::int32_t nis_dim;                 // Dimension of nis_last: 0 before the first IMM update, then 3 even for partial updates.
  double range_upd_m, b_upd_rad, e_upd_rad, b_bs_upd_rad, e_bs_upd_rad;
  std::uint8_t n_snr_hist;              // number of valid entries, 0..20
  SnrSample snr_hist[20];               // oldest first; entries [n_snr_hist, 20) are unused
  std::int8_t waveform_decl, k_decl;    // same type as RadarView::waveform_id(), plan_pd() arguments, LookRequest::k
  std::optional<PendingInfo> pending;
  std::optional<MeasLast> meas_last;
  ClassView cls;
};

struct LookOutcome {
  JobId job_id;
  TrackId track_id;
  LookKind kind;
  Time t_start_us, t_first_dwell_us, t_end_us;   // s_J (LookExec.t0_us), t_s (LookExec.ts_us), LOOK_END
  std::int8_t k;
  std::int8_t waveform[6];              // unused entries 0
  LookCombine comb;
  double eta;
  double aim_range_m, aim_b_rad, aim_e_rad;
  bool detected;
  double y_dwell[6];                    // NaN: no value (7.13.2)
  double nis, pd_hat_used, p_exist_after;   // NaN: no value (7.13.2)
  std::int32_t consecutive_misses_after;
  bool deleted;
  EndReason delete_reason;              // NONE unless deleted
  std::int32_t n_opp_updates;
  TrackView view_after;
};

struct PredictResult { PlanStatus status; Vec<6> x_pred; Mat<6,6> p_pred; std::uint8_t n_modes; double mu_pred[3]; };
struct PosCovResult  { PlanStatus status; Vec<3> p_enu_m; Mat<3,3> p_cov_m2; double r_m, b_rad, e_rad; Mat<3,3> s_rbe; };
struct SnrPlan       { PlanStatus status; double snr1_db; double snrk_db; };

}  // namespace sim
