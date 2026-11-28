// SPDX-License-Identifier: MIT
// src/control/trackmgmt/track_manager.hpp (sim_control, internal). The event procedures of CH07 7.1.3 (on_cue,
// on_track_init, on_look_end with GROUP_RETURNS, GNN_ASSIGN, APPLY_UPDATE, PDA_UPDATE, LOOK_BOOKKEEPING,
// INIT_CONFIRM_STEP, DELETION_CHECKS, EMIT_LOOK_OUTCOME, TERMINATE; on_track_confirm; on_tm_tick; scenario end; policy
// termination), the TrackView of 7.13.1 and the planning functions of 7.13.3.
// TrackManager is the unit's core; its outputs go through TrackManagerSink, the unit's internal output seam. The
// product implementation of that seam, and of the CH02 2.4.3 interfaces ITrackManager, ITracker and IPredictService,
// is TrackManagement (control/trackmgmt/track_management.hpp).
// Look processing reuses the scratch storage of this object, so that it does not allocate in steady state (CH02
// REQ-ARC-005); a track's creation still allocates.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/control_api.hpp"
#include "control/plan/plan_pd.hpp"
#include "control/tracker/association.hpp"
#include "control/tracker/gate.hpp"
#include "control/tracker/imm.hpp"
#include "control/tracker/measurement.hpp"
#include "control/tracker/tracker_config.hpp"
#include "control/trackmgmt/confirmation.hpp"
#include "control/trackmgmt/deletion.hpp"
#include "control/trackmgmt/existence.hpp"
#include "control/trackmgmt/initiation.hpp"
#include "control/trackmgmt/pd_estimator.hpp"
#include "core/errors.hpp"
#include "core/messages.hpp"
#include "core/records/codes.hpp"
#if defined(PHAROS_TEST_HOOKS)
#include "core/test_hooks.hpp"
#endif

namespace sim::control {

// Gate record of 7.6.4. d2, nu, s, l and ln_det are the values on the combined prediction (EQ-07-032) under every gate
// form; d2_g, mode_g, ln_det_g and nbar are those of the decision (EQ-07-064).
struct GateRecord {
  DetectionId det_id = 0;
  Vec<3> z{};
  double d2 = 0.0;                   // d2_c
  Vec<3> nu{};                       // nu_c
  Mat<3, 3> s{};                     // S_c (CH12 12.5.4 innov_cov)
  Mat<3, 3> l{};                     // Cholesky factor of S_c
  double ln_det = 0.0;               // ln det S_c
  double d2_g = 0.0;                 // gate statistic of the run's form (= d2 under COMBINED and for one prediction)
  std::int8_t mode_g = -1;           // deciding mode j_g (index of the track's modes); -1: none
  double ln_det_g = 0.0;             // ln det S_g of the decision (EQ-07-034 MAHAL-LOGDET)
  double nbar = 0.0;                 // N-bar of EQ-07-044 when mode_g >= 0; not kept otherwise
  double b_hat_rad = 0.0;
  double e_hat_rad = 0.0;
  std::int64_t k_st = 1;
  double eta_st = 0.0;
  double n_t = 1.0;
  Vec<3> x_pre_pos{};                // combined prediction position of EQ-07-032 (d2_c; 7.13.4 x_pre_pos)
};

// What a TrackRecord is for (CH07 7.13.4, CH12 12.8.4).
enum class TrackRecordKind : std::uint8_t {
  INIT = 0,             // TRACK_INIT processing: events.csv row, track/1 INIT, IEvalTap::track_record(TRACK_INIT)
  CONFIRM = 1,          // TRACK_CONFIRM processing: track/1 CONFIRM and the events.csv row
  UPDATE = 2,           // one APPLY_UPDATE: TRACK_UPDATE rows, track/1 UPDATE (not for an ACQUIRE fix), the tap
  INIT_STATE = 3,       // IMM_INITIALISE inside LOOK_END: track/1 INIT_STATE
  CONFIRM_DECIDED = 4   // CONFIRM inside LOOK_END: IEvalTap::track_record(TRACK_CONFIRM) only (7.13.4)
};

// Contents of the CH07 7.13.4 track records and of the evaluator notification (TrackRecordView, CH02 2.4.4). The
// manager hands out one reused object; a sink that keeps a record copies it.
struct TrackRecord {
  TrackRecordKind kind = TrackRecordKind::INIT;
  TrackId track = 0;
  Time proc_us = 0;
  JobId job_id = 0;
  bool opportunistic = false;
  bool ls_fix = false;               // ACQUIRE least-squares fix (t_post empty in the TRACK_UPDATE row)
  Time t_post_us = 0;                // measurement time of the update (the fix time for an ACQUIRE fix)
  std::vector<DetectionId> det_ids;  // dwell order
  std::vector<double> det_d2;        // d2_c of each detection (EQ-07-032)
  std::vector<double> det_d2g;       // gate statistic d2_g of each detection (EQ-07-064)
  std::vector<ModeId> det_mode;      // deciding mode of each detection; NONE under COMBINED and for one prediction
  Vec<3> nu_first{};                 // UPDATE: nu_c and S_c (EQ-07-032) of the first detection
  Mat<3, 3> s_first{};               //   (CH12 12.5.4 innov_*, innov_cov_*)
  Vec<6> x_upd{};
  Mat<6, 6> p_upd{};
  double d2 = 0.0;
  std::int32_t m_dim = 0;
  Vec<3> x_pre_pos{};
  std::uint8_t n_modes = 0;          // UPDATE: mode probabilities after the update (track/1 UPDATE mu)
  double mu[3] = {};
  std::uint64_t source_id = 0;       // TRACK_INIT: cue_id
  bool has_p = false;                // UPDATE, CONFIRM: the track keeps an existence probability
  double p_exist = 0.0;              // value when the record is made
  ConfirmVariant confirm = ConfirmVariant::IMMEDIATE;
};

// TRACK_DELETE / COVERAGE_EXIT record (7.13.4).
struct TrackEndRecord {
  TrackId track = 0;
  Time t_us = 0;
  EndReason reason = EndReason::NONE;
  double p_exist = 0.0;              // NaN if none
  std::int32_t consecutive_misses = 0;
  double sigma_r_m = 0.0;            // NaN outside the CH04 Jacobian domain
  double sigma_ang = 0.0;            // NaN outside the CH04 Jacobian domain
  geo::CoverageReason cov_reason = geo::CoverageReason::None;
  double r_m = 0.0, b_rad = 0.0, e_rad = 0.0;   // predicted (COVERAGE_EXIT); NaN within 1 m of the radar
};

// What looks.csv columns 38 - 97 take from track management besides the LookOutcome (CH12 12.5.1, 12.5.2). The
// pointers are valid during the sink call.
struct LookFacts {
  std::int32_t n_det_assigned = 0;          // detections assigned to the look's track in this look
  const core::Detection* det = nullptr;     // the detection of the measurement columns (40, 47 - 60); nullptr if none
  const GateRecord* gate = nullptr;         // its gate record (7.6.4)
  bool has_post = false;                    // an own IMM update or the IMM initialisation in this look
};

struct Track;

// Outputs of the track management. Every function has an empty default so that a test records only what it checks.
class TrackManagerSink {
 public:
  virtual ~TrackManagerSink() = default;
  virtual void enqueue_track_init(TrackId, Time) {}                        // TRACK_INIT, class 5 rank 1
  virtual void enqueue_track_confirm(TrackId, Time) {}                     // TRACK_CONFIRM, class 5 rank 2
  virtual void enqueue_hook_look_complete(const LookOutcome&, Time) {}     // HOOK_LOOK_COMPLETE (TRACK looks)
  virtual void enqueue_hook_track_confirmed(const TrackView&, Time) {}     // HOOK_TRACK_CONFIRMED
  virtual void enqueue_hook_track_deleted(TrackId, EndReason, Time) {}     // termination step (5), CONFIRMED tracks
  virtual JobId request_host_look(TrackId, LookKind, Time) { return 0; }   // IHostJobSink
  virtual void cancel_jobs_of_track(TrackId, Time) {}                      // IHostJobSink, termination step (4)
  virtual void track_record(const TrackRecord&) {}                         // see TrackRecordKind
  virtual void before_track_removed(TrackId, Time, EndReason) {}           // termination step (2)
  virtual void policy_action(TrackId, Time, EndReason) {}                  // termination step (1), SHED or REJECT
  virtual void track_end(const TrackEndRecord&) {}                         // termination step (3)
  virtual void track_closed(const Track&, EndReason, Time) {}              // last output of a termination
  virtual void look_outcome(const LookOutcome&, const LookFacts&) {}       // LOOK_OUTCOME; own-look MISS
  virtual void look_of_ended_track(JobId, TrackId, Time) {}                // own look whose track ended while it ran
  virtual void detection_use(DetectionId, core::records::Assoc, TrackId, Time) {}   // every detection of a LOOK_END
  virtual void unassociated(DetectionId, JobId, Time) {}                   // UNASSOCIATED_DETECTION
  virtual void consumed(TrackId, DetectionId, Time) {}                     // RECORD_CONSUMED (no state change)
  virtual void pdest_update(TrackId, Time, std::int32_t, double, double, std::int64_t) {}  // PDEST_UPDATE
  virtual void warn(std::string_view, TrackId, Time) {}                    // W-BACKPRED, W-CUEDUP, W-PDEST, W-NUMBOUND
  virtual bool look_running(TrackId) const { return false; }              // TM_TICK skip rule
};

// One live track (7.1.2).
struct Track {
  TrackId id = 0;
  ClassParams cls{};
  ClassNoise noise{};
  ImmModel model{};
  TrackStatus status = TrackStatus::INIT;
  InitPhase phase = InitPhase::ACQUIRE;
  Time t_created_us = 0;
  Time t_confirmed_us = -1;
  std::vector<LsFix> fixes;
  LsSolution ls{};
  AcquireCounters acq{};
  bool imm_ready = false;
  ImmState imm{};
  double nis_last = 0.0;
  std::int32_t nis_dim = 0;
  std::optional<MeasLast> meas_last;
  bool has_p = false;
  double p_exist = 0.0;
  Time t_p_us = 0;
  double p_at_confirm = 0.0;         // existence probability when CONFIRM ran (TRACK_CONFIRM row and record)
  PdEstState pdest{};
  std::int32_t consecutive_misses = 0;
  std::int32_t n_looks = 0;
  std::int32_t n_hits = 0;
  std::int32_t n_opp = 0;
  double score_drop = 0.0;
  std::array<SnrSample, 20> snr_hist{};   // oldest first
  std::uint8_t n_snr_hist = 0;
  Time t_last_look_us = -1;
  std::int8_t waveform_decl = 8;
  std::int8_t k_decl = 1;
  MofNCounters confirm{};
  std::uint64_t source_id = 0;       // cue_id of the cue that opened the track
  TrackView view{};
  // Life totals of tracks.csv (CH12 12.6.1), over the executed own looks (INIT, CONFIRM, TRACK).
  std::int32_t max_cons_miss = 0;
  std::int32_t n_cancelled = 0;      // own jobs that ended CANCELLED or DISCARDED (TrackManager::on_job_end)
  std::int32_t n_discarded = 0;
  Time t_first_start_us = -1;        // s_J of the first and of the latest own look
  Time t_last_start_us = -1;
  Time max_interval_us = -1;         // largest s_J difference of consecutive own looks; -1 before the second look
  std::int64_t beam_us = 0;          // sum of f_J - s_J
  double energy_j = 0.0;             // sum of the dwell energies, look order then dwell order, from 0.0
};

class TrackManager {
 public:
  TrackManager(const TrackerConfig& cfg, const RadarInfo& radar, std::span<const ClassParams> classes);
  TrackManager(const TrackManager&) = delete;
  TrackManager& operator=(const TrackManager&) = delete;

  void connect(TrackManagerSink& sink) noexcept { sink_ = &sink; }

  // ITrackManager (CH02 2.4.3).
  void on_cue(const core::Cue& cue, Time now);
  void on_track_init(TrackId id, Time now);
  // LOOK_END of a TRACK, INIT or CONFIRM look; a SEARCH look does not call it (7.1.3): E-RES INTERNAL.
  void on_look_end(const LookExec& exec, const core::LookReturn& ret, Time now);
  void on_track_confirm(TrackId id, Time now);
  void on_tm_tick(Time now);
  void on_scenario_end(Time t_end);
  void terminate_by_policy(TrackId id, EndReason action, Time now);   // SHED (L3 drop) or REJECT (L3 reject)
  [[nodiscard]] const TrackView* view(TrackId id) const;
  [[nodiscard]] std::span<const TrackId> live_tracks() const noexcept { return live_ids_; }
  [[nodiscard]] InitPhase init_phase(TrackId id) const;               // ACQUIRE for a track that is not INIT
  void set_k_decl(TrackId id, std::int8_t k);                         // CH08 sets the declared dwell count
  // A job of a live track entered a terminal state: CANCELLED and DISCARDED are counted for tracks.csv; other states
  // and unknown tracks are ignored.
  void on_job_end(TrackId id, plugin::JobState state);

  // ITracker / IPredictService (pure, host side: INIT tracks included, NO_TRACK only for deleted tracks).
  [[nodiscard]] PredictResult predict_state(TrackId id, Time t) const;
  [[nodiscard]] PosCovResult predict_pos_cov(TrackId id, Time t) const;
  [[nodiscard]] Vec<3> accel_estimate(TrackId id, Time t) const;
  [[nodiscard]] SnrPlan expected_snr_db(TrackId id, std::int8_t waveform, std::int8_t k, Time t) const;
  [[nodiscard]] double plan_pd(TrackId id, std::int8_t waveform, std::int8_t k, Time t, std::uint8_t basis) const;

  // The gate threshold gamma_3 of the run: the key value tracker.gate.gamma (7.6).
  [[nodiscard]] double gamma3() const noexcept { return gamma3_; }
  [[nodiscard]] const Track* track(TrackId id) const;

#if defined(PHAROS_TEST_HOOKS)
  // The run's test hooks (core/test_hooks.hpp), set by the test before the first event of the run.
  void set_test_hooks(const core::test_hooks::TrackerHooks& hooks) noexcept { hooks_ = hooks; }
#endif

 private:
  struct Entry {
    int dwell = 0;
    const core::Detection* det = nullptr;
    GateRecord gate{};
    TrackId track = 0;
  };
  struct LookScratch {           // per (track, look) flags of 7.6.5 and 7.6.7
    TrackId id = 0;
    bool range_used = false;
    bool fix_added = false;
    bool meas_set = false;
    bool has_first_gate = false;
    GateRecord first_gate{};
    double pda_dbar = 0.0;
    bool pda_done = false;
    std::vector<Entry> assigned;  // whole look, dwell order
    std::vector<Entry> group;     // current group
    bool rep_set = false;         // IPDA-PDA representative
    Entry rep{};
    bool opp_done = false;
    bool own_post = false;        // own IMM update or IMM initialisation in this look (looks.csv posterior columns)
    void reset(TrackId track) noexcept;   // flags to their start values; the entry lists keep their capacity
  };
  struct DetUse {                // how the look used one detection (detections.csv assoc, CH12 12.4.2)
    DetectionId id;
    core::records::Assoc assoc;
    TrackId track;
  };
  struct Group {                 // one group of GROUP_RETURNS (7.6.5): a dwell with detections, or the NCI look's
    Time t = 0;                  //   combined detections as the detections of one dwell (dwell 0)
    int dwell = 0;
  };
  struct Combined {
    Vec<6> x;
    Mat<6, 6> p;
    bool backward;
    std::uint8_t n_modes;
    double mu[3];
  };
  struct ModePred {              // the mode predictions of an IMM track for a mode-conditioned gate (EQ-07-064)
    int n = 0;                   // 0: none (COMBINED, or a track with one prediction)
    std::array<Vec<3>, kMaxModes> zhat{};     // h(x^-_j)
    std::array<Mat<3, 3>, kMaxModes> hp{};    // dh/dp at x^-_j
    std::array<Mat<6, 6>, kMaxModes> p{};     // [p; v] block of P^-_j
    std::array<double, kMaxModes> mu{};       // mu^-_j (EQ-07-023)
  };
  struct Row {                   // one candidate track of GNN_ASSIGN (or the scheduled track of PDA_GATE_SET)
    TrackId id;
    Combined pr;
    Vec<3> zhat;
    Mat<3, 3> hp;
    ModePred modes;
  };

  Track* find(TrackId id);
  const Track* find(TrackId id) const;
  const ClassParams& class_of(const ClassId& id) const;
  Track& create_track(const ClassParams& cls, Time now);
  [[nodiscard]] bool keeps_p(const Track& c) const noexcept;
  [[nodiscard]] Combined predict_combined(const Track& c, Time t) const;
  [[nodiscard]] Combined predict_own(const Track& c, Time t, Time now);   // tracker's own prediction (W-BACKPRED)
  // The gating prediction of a track at t_meas (W-BACKPRED like predict_own): one IMM_PREDICT gives the combined
  // prediction and, for a mode-conditioned form and an IMM track of two or more modes, the mode predictions.
  [[nodiscard]] Row gate_row(const Track& c, Time t_meas, Time now);
  // False when no detection of the dwell (largest R_rr, range span) can pass the track's gate (EQ-07-033, REQ-TRK-013).
  [[nodiscard]] bool gate_range_ok(const Row& r, double max_r_rr, double r_min, double r_max) const;
  // Ends the run when a gate statistic failed: E-NUM NONFINITE for a value that is not finite, the status rule else.
  void require_gate(const GateEval& g, core::Source src, std::string_view where, Time now) const;
  // EQ-07-032 and EQ-07-064 of one pair. A Cholesky pivot <= 0 of S_c or S_j is E-NUM, and so is a covariance, factor
  // or statistic that is not finite (the gate statistic of the form and N-bar included).
  void pair_gate(const Row& r, const Meas3& m, PairGate& g, std::string_view where, Time now) const;
  void fill_gate_record(GateRecord& gr, const PairGate& g, const Meas3& m, const Row& r, const LookExec& L,
                        int dwell) const;
  // N_z of EQ-07-044 (GNN): N(nu_c; 0, S_c) from the record under COMBINED and for one prediction, N-bar otherwise.
  [[nodiscard]] static double gnn_density(const GateRecord& g) noexcept;
  [[nodiscard]] Vec<6> posterior_x(const Track& c, Mat<6, 6>& p) const;
  [[noreturn]] void abort_num(core::Source src, std::string_view rule, Time now) const;
  TrackRecord& new_record(TrackRecordKind kind, TrackId track, Time proc);
  LookScratch& scratch_for(TrackId id);
  void check_detections(const LookExec& L, const core::LookReturn& ret, LookCombine comb, Time now) const;
  void process_look(const LookExec& L, const core::LookReturn& ret, Time now);   // on_look_end without the assoc
  void note_use(const core::Detection& d, core::records::Assoc assoc, TrackId track);
  void own_look_totals(Track& c, const LookExec& L, const core::LookReturn& ret, Time now);

  void gnn_assign_dwell(std::span<const TrackId> cands, std::span<const core::Detection* const> dets, int dwell,
                        Time t_meas, const LookExec& L, Time now);
  void pda_gate_set(const Track& c, std::span<const core::Detection* const> dets, int dwell, Time t_meas,
                    const LookExec& L, Time now);
#if defined(PHAROS_TEST_HOOKS)
  // TrackerHooks::gate_bypass under GNN: pairs_ gets the own track's entry for the detection of dets with the smallest
  // d2_g (none for an empty dets).
  void bypass_own(const Track& c, std::span<const core::Detection* const> dets, int dwell, Time t_meas,
                  const LookExec& L, Time now);
  // TrackerHooks::candidate_check: the exhaustive problem of the dwell over check_rows_ (every candidate of the
  // GNN_ASSIGN that just ran) compared with its reduced result in rows_ and pairs_.
  void check_candidates(std::span<const core::Detection* const> dets, Time now);
#endif
  void unassigned(const LookExec& L, const core::Detection& det, Time now);
  void apply_update(Track& c, const LookExec& L, LookScratch& sc, Time t_meas, Time now, bool own);
  void pda_update(Track& c, const LookExec& L, LookScratch& sc, Time t_meas, Time now);
  void opportunistic_bookkeeping(Track& c, const LookExec& L, LookScratch& sc, Time t_meas, Time now);
  void look_bookkeeping(Track& c, const LookExec& L, LookScratch& sc, bool hit, Time now, double& pd_used);
  [[nodiscard]] EndReason init_confirm_step(Track& c, const LookExec& L, LookScratch& sc, bool hit, Time now);
  [[nodiscard]] EndReason deletion_reason(const Track& c, DecisionTime when, Time t) const;
  [[nodiscard]] EndReason coverage_check(const Track& c, Time t) const;
  [[nodiscard]] CovGuard guard_of(const Vec<3>& p, const Mat<6, 6>& pc) const;
  [[nodiscard]] bool covguard_true(const Track& c, Time t) const;
  void confirm(Track& c, const LookExec& L, Time now);
  void terminate(TrackId id, EndReason reason, Time now);
  void refresh_view(Track& c, Time now);
  [[nodiscard]] PdHat pdhat_checked(const Track& c, double g, int k, double eta, LookCombine comb, Time now) const;
  [[nodiscard]] double fa_rho(const GateRecord& g, const LookExec& L, int dwell) const;
  void record_pdest(const Track& c, const PdEstFit& f, Time now);
  [[nodiscard]] double p0_value() const noexcept;

  const TrackerConfig& cfg_;
  const RadarInfo& radar_;
  std::vector<ClassParams> classes_;
  TrackManagerSink default_sink_;
  TrackManagerSink* sink_ = &default_sink_;
  PlanPd plan_;
  PdEstimator pdest_;
  ExistParams ep_{};
  double gamma3_ = 0.0;
  std::map<TrackId, Track> tracks_;
  std::vector<TrackId> live_ids_;
  TrackId next_id_ = 1;

  // Scratch storage of the look processing (reused; see the header comment).
  std::vector<LookScratch> scratch_;
  std::size_t n_scratch_ = 0;              // slots in use for the look being processed
  std::vector<TrackId> touched_;
  std::vector<TrackId> cands_;
  std::vector<const core::Detection*> dets_;
  std::vector<const core::Detection*> rest_;
  std::vector<Entry> pairs_;               // association result of one dwell
  std::vector<Meas3> meas_;
  std::vector<Row> rows_;
  std::vector<PairGate> ev_;
  std::vector<Mat<3, 3>> lr_;
  GateMatrix gm_;
  GnnWork gnn_;
  GnnResult gnn_res_;
  std::vector<double> rho_;
  std::vector<PdaHypIn> hyp_;
  PdaWork pda_work_;
  PdaModeOut pda_out_;
  TrackRecord rec_;
  std::vector<DetUse> uses_;               // detections the look assigned or used, in processing order
#if defined(PHAROS_TEST_HOOKS)
  core::test_hooks::TrackerHooks hooks_{};
  std::vector<Row> check_rows_;            // every candidate row of the dwell (TrackerHooks::candidate_check)
#endif
};

}  // namespace sim::control
