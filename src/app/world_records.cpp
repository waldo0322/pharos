// SPDX-License-Identifier: MIT
// src/app/world_records.cpp (sim_app). See world_records.hpp.
#include "app/world_records.hpp"

#include <algorithm>
#include <optional>

#include <pharos/geo.hpp>

#include "core/errors.hpp"
#include "core/records/codes.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/log_columns.hpp"
#include "core/records/meas_records.hpp"
#include "core/records/row_builder.hpp"
#include "core/records/timeline_records.hpp"
#include "core/records/truth_records.hpp"
#include "world/radar/multitarget.hpp"
#include "world/radar/dwell.hpp"

namespace sim::app {

namespace {

namespace rec = core::records;
namespace fid = core::file_id;
namespace dw = rec::cols::dwells;
namespace dt = rec::cols::detections;
namespace tr = rec::cols::truth;
using rec::Event;
using rec::EventRow;

[[noreturn]] void internal(Time t, std::string_view what) {
  core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "run assembly: {}", what);
}

// CH12 12.2.1: a string cell holds only these characters.
bool csv_token(std::string_view s) noexcept {
  for (const char ch : s) {
    const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' ||
                    ch == '.' || ch == ':' || ch == '+' || ch == '-';
    if (!ok) return false;
  }
  return true;
}

// CH12 12.8.2 gate_reason of a coverage failure. The two code sets differ: mapped by name.
rec::GateReason gate_reason(geo::CoverageReason r) noexcept {
  switch (r) {
    case geo::CoverageReason::FovAngle: return rec::GateReason::FOV_ANGLE;
    case geo::CoverageReason::RangeWindow: return rec::GateReason::RANGE_WINDOW;
    case geo::CoverageReason::EarthBlock: return rec::GateReason::EARTH_BLOCK;
    case geo::CoverageReason::None: break;
  }
  return rec::GateReason::RANGE_GATE;
}

rec::TaskKind task_kind(plugin::JobKind k) noexcept {   // JobKind codes = CH12 task_kind (static_assert in services.hpp)
  return static_cast<rec::TaskKind>(static_cast<std::uint16_t>(k));
}

}  // namespace

WorldRecorder::WorldRecorder(core::IRecordSink& sink, const Setup& setup) : sink_(sink), setup_(setup) {}

template <class R>
void WorldRecorder::hash(const R& r) {
  const rec::EncodedRecord e = rec::encode_record(r, buf_);
  sink_.hash_record(e.stream, e.bytes);
}

// ---------------------------------------------------------------------------------------------------------------------
// Run start, truth items, CUE, SCENARIO_END

void WorldRecorder::run_start(std::string_view scenario_id, std::span<const core::config::Message> validation) {
  EventRow start(Event::RUN_START, 0);
  start.tag(scenario_id);
  sink_.row(fid::kEvents, start.view());
  for (const core::config::Message& m : validation) {
    if (m.error()) continue;
    EventRow w(Event::CFG_WARNING, 0);
    w.code(m.severity).reason(m.rule);
    if (m.path != "-" && csv_token(m.path)) w.tag(m.path);
    if (m.target_id >= 0) w.target(static_cast<std::uint32_t>(m.target_id));
    sink_.row(fid::kEvents, w.view());
  }
}

void WorldRecorder::truth_spawn(const world::TruthStateEnu& s, Time t) {
  const auto cls = static_cast<rec::TargetClass>(static_cast<std::uint16_t>(s.cls));   // CH05 codes = CH12 codes
  EventRow row(Event::TRUTH_SPAWN, t);
  row.target(s.target_id).tag(rec::token(cls)).f1(s.rcs_mean_m2);
  sink_.row(fid::kEvents, row.view());
  hash(rec::TruthSpawnRec{s.target_id, t, cls, s.rcs_mean_m2, s.p_enu_m, s.v_enu_mps});
}

void WorldRecorder::truth_end(world::TargetId id, Time t, world::TruthEndReason why) {
  const auto reason = static_cast<rec::TruthEndReason>(static_cast<std::uint16_t>(why));
  EventRow row(Event::TRUTH_END, t);
  row.target(id).reason(rec::token(reason));
  sink_.row(fid::kEvents, row.view());
  hash(rec::TruthEndRec{id, t, reason});
}

void WorldRecorder::truth_sample(const world::TruthStateEnu& s, Time t) {
  hash(rec::TruthSampleRec{s.target_id, t, s.p_enu_m, s.v_enu_mps, s.a_enu_mps2});
  // truth.csv (CH12 12.6.3): the query_enu values bit for bit, their BE form and the coverage of CH11 EQ-11-001.
  rec::RowCells<rec::cols::Truth> c;
  c.set(tr::t_us, t);
  c.set(tr::target_id, s.target_id);
  c.set(tr::p_e_m, s.p_enu_m.v[0]);
  c.set(tr::p_n_m, s.p_enu_m.v[1]);
  c.set(tr::p_u_m, s.p_enu_m.v[2]);
  c.set(tr::v_e_mps, s.v_enu_mps.v[0]);
  c.set(tr::v_n_mps, s.v_enu_mps.v[1]);
  c.set(tr::v_u_mps, s.v_enu_mps.v[2]);
  c.set(tr::a_e_mps2, s.a_enu_mps2.v[0]);
  c.set(tr::a_n_mps2, s.a_enu_mps2.v[1]);
  c.set(tr::a_u_mps2, s.a_enu_mps2.v[2]);
  const Vec<3>& p = s.p_enu_m;
  // CH04 4.4.6: the BE conversion is defined from 1 m (GEO_R_MIN); nearer, the cells stay empty.
  if (p.v[0] * p.v[0] + p.v[1] * p.v[1] + p.v[2] * p.v[2] >= 1.0) {
    const geo::Rbe rbe = geo::enu_to_rbe(setup_.geo.site, p);
    c.set(tr::range_m, rbe.range_m);
    c.set(tr::b_rad, rbe.b_rad);
    c.set(tr::e_rad, rbe.e_rad);
  }
  c.set_missing_range(tr::range_m, tr::e_rad);
  c.set(tr::in_cov, geo::coverage(setup_.geo, p, setup_.tau_e_s, 0.0).inside);
  c.set(tr::rcs_mean_m2, s.rcs_mean_m2);
  sink_.row(fid::kTruth, c.view());
}

void WorldRecorder::cue(const world::CueEvent& ev) {
  EventRow row(Event::CUE, ev.t_us);
  row.target(ev.target).i1(ev.cue.cue_id).f1(ev.cue.range_m).f2(ev.cue.bearing_rad).f3(ev.cue.elevation_rad);
  sink_.row(fid::kEvents, row.view());
}

void WorldRecorder::scenario_end(Time t, std::int64_t live_targets, std::int64_t live_tracks) {
  EventRow row(Event::SCENARIO_END, t);
  row.i1(live_targets).i2(live_tracks);
  sink_.row(fid::kEvents, row.view());
}

// ---------------------------------------------------------------------------------------------------------------------
// One look

void WorldRecorder::dwell_start(const control::LookExec& exec, const core::DwellCommand& cmd) {
  const Time end_us = core::time_add_or_abort(cmd.key.start_us, cmd.dwell_us, cmd.key.start_us);
  const auto combine = static_cast<rec::Combine>(exec.combine);   // LookExec.combine is the CH12 code
  rec::TimelineDwellRec x{};
  x.start_us = cmd.key.start_us;
  x.end_us = end_us;
  x.task_kind = task_kind(cmd.kind);
  x.track_id = cmd.track_id;
  x.job_id = cmd.job_id;
  x.idx = cmd.key.idx;
  x.k = cmd.look_k;
  x.waveform = static_cast<std::uint8_t>(cmd.waveform);
  x.combine = combine;
  x.b_hat_rad = cmd.b_hat_rad;
  x.e_hat_rad = cmd.e_hat_rad;
  x.r_hat_m = cmd.r_hat_m;
  x.gate_half_m = cmd.gate_half_m;
  x.threshold_lin = cmd.threshold_lin;
  hash(x);

  // dwells.csv columns 2 - 16 (CH12 12.4.1): the DwellCommand as it goes to the sensor.
  // The run assembler records the command at DWELL_START together with the timeline DWELL record (CH12 12.8.4).
  rec::RowCells<rec::cols::Dwells> c;
  c.set(dw::start_us, cmd.key.start_us);
  c.set(dw::end_us, end_us);
  c.set(dw::idx, cmd.key.idx);
  c.set(dw::k, cmd.look_k);
  c.set(dw::look_start_us, cmd.look_start_us);
  c.set(dw::task_kind, task_kind(cmd.kind));
  c.set_if(dw::track_id, cmd.track_id != 0, cmd.track_id);
  c.set(dw::job_id, cmd.job_id);
  c.set(dw::waveform, cmd.waveform);
  c.set(dw::combine, combine);
  c.set(dw::b_hat_rad, cmd.b_hat_rad);
  c.set(dw::e_hat_rad, cmd.e_hat_rad);
  c.set(dw::r_hat_m, cmd.r_hat_m);
  c.set(dw::gate_half_m, cmd.gate_half_m);
  c.set(dw::threshold_lin, cmd.threshold_lin);
  sink_.row_part(fid::kDwells, rec::dwell_key(cmd.job_id, cmd.track_id, cmd.key),
                 c.part(dw::start_us, dw::threshold_lin));
}

void WorldRecorder::collect_detections(const core::LookReturn& ret) {
  dets_.clear();
  for (const core::DwellReturn& d : ret.used_dwells())
    for (const core::Detection& x : d.det) dets_.push_back(&x);
  for (const core::Detection& x : ret.look_det) dets_.push_back(&x);
  std::sort(dets_.begin(), dets_.end(),
            [](const core::Detection* a, const core::Detection* b) { return a->id < b->id; });
}

void WorldRecorder::look_returned(const control::StartedLook& look, const core::LookReturn& ret,
                                  const world::TruthSidecar& side, Time now) {
  const control::LookExec& exec = look.exec;
  collect_detections(ret);
  truth_dets_.clear();
  for (const world::TruthDet& t : side.det) truth_dets_.emplace_back(t.id, &t);
  std::sort(truth_dets_.begin(), truth_dets_.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  if (truth_dets_.size() != dets_.size()) internal(now, "LookReturn and TruthSidecar differ in their detections");

  // meas/1 DET in DetectionId order, with the truth columns of the same detection (CH06 6.13.1 det[]), and the
  // detections.csv columns of the sensor and of the truth (CH12 12.4.2).
  for (std::size_t n = 0; n < dets_.size(); ++n) {
    const core::Detection& d = *dets_[n];
    if (truth_dets_[n].first != d.id) internal(now, "detection without its TruthSidecar entry");
    const world::TruthDet& t = *truth_dets_[n].second;
    const auto angle_src = static_cast<rec::AngleSrc>(static_cast<std::uint16_t>(d.angle_src));
    rec::MeasDetRec x{};
    x.det_id = d.id;
    x.start_us = d.key.start_us;
    x.idx = d.key.idx;
    x.k_int = d.k_int;
    x.bin = d.bin;
    x.snr_lin = d.snr_lin;
    x.range_m = d.range_m;
    x.b_rad = d.b_rad;
    x.e_rad = d.e_rad;
    x.r_b_lin = d.r_b_lin;
    x.r_e_lin = d.r_e_lin;
    x.sigma_r_m = d.sigma_r_m;
    x.sigma_b_rad = d.sigma_b_rad;
    x.sigma_e_rad = d.sigma_e_rad;
    x.rho_be = d.rho_be;
    x.t_meas_us = d.t_meas_us;
    x.angle_src = angle_src;
    x.domain_warn = d.domain_warn;
    x.provenance = t.provenance;
    x.merged = t.merged;
    x.false_alarm = t.false_alarm;
    x.n_contrib = t.n_contrib;
    hash(x);

    rec::RowCells<rec::cols::Detections> c;
    c.set(dt::det_id, d.id);
    c.set(dt::start_us, d.key.start_us);
    c.set(dt::idx, d.key.idx);
    c.set(dt::look_start_us, ret.look_start_us);
    c.set(dt::job_id, exec.job);
    c.set(dt::task_kind, task_kind(exec.kind));
    c.set_if(dt::track_id, exec.track != 0, exec.track);
    c.set(dt::k_int, d.k_int);
    c.set(dt::bin, d.bin);
    c.set(dt::range_m, d.range_m);
    c.set(dt::snr_lin, d.snr_lin);
    c.set(dt::r_e_lin, d.r_e_lin);
    c.set(dt::r_b_lin, d.r_b_lin);
    c.set(dt::e_rad, d.e_rad);
    c.set(dt::b_rad, d.b_rad);
    c.set(dt::sigma_e_rad, d.sigma_e_rad);
    c.set(dt::sigma_b_rad, d.sigma_b_rad);
    c.set(dt::rho_be, d.rho_be);
    c.set(dt::sigma_r_m, d.sigma_r_m);
    c.set(dt::t_meas_us, d.t_meas_us);
    c.set(dt::angle_src, angle_src);
    c.set(dt::domain_warn, d.domain_warn);
    c.set_if(dt::truth_provenance, !t.false_alarm && t.provenance != world::kNoTarget, t.provenance);
    c.set(dt::truth_merged, t.merged);
    c.set(dt::truth_false_alarm, t.false_alarm);
    c.set(dt::truth_n_contrib, t.n_contrib);
    const core::RowKey key = rec::detection_key(d.id);
    sink_.row_part(fid::kDetections, key, c.part(dt::det_id, dt::domain_warn));
    sink_.row_part(fid::kDetections, key, c.part(dt::truth_provenance, dt::truth_n_contrib));
  }

  // meas/1 TRUTH_ROW in (dwell, TargetId) order: the order the sensor produces (CH06 6.13.3), checked here because
  // the meas stream hash depends on it.
  for (std::size_t i = 0; i < side.rows.size(); ++i) {
    const world::TruthRow& r = side.rows[i];
    if (i > 0) {
      const world::TruthRow& p = side.rows[i - 1];
      if (std::pair(p.key.idx, p.target) >= std::pair(r.key.idx, r.target)) internal(now, "TruthSidecar rows out of order");
    }
    rec::MeasTruthRowRec x{};
    x.start_us = r.key.start_us;
    x.idx = r.key.idx;
    x.target_id = r.target;
    x.t_truth_us = r.t_truth_us;
    x.range_m = r.range_m;
    x.b_rad = r.b_rad;
    x.e_rad = r.e_rad;
    x.vr_mps = r.vr_mps;
    x.bin = r.bin;
    x.rcs_m2 = r.rcs_m2;
    x.snr_mean_lin = r.snr_mean_lin;
    x.snr_inst_lin = r.snr_inst_lin;
    x.sigma_lin = r.sigma_lin;
    x.pointing_loss_db = r.pointing_loss_db;
    x.scan_gain_db = r.scan_gain_db;
    x.doppler_loss_db = r.doppler_loss_db;
    x.illum = r.illum_count;
    x.has_obs = r.has_obs();
    x.obs_snr_lin = r.obs_snr_lin;
    hash(x);
  }

  // dwells.csv: the DwellReturn columns (17 - 20) of every dwell and the TruthSidecar columns (25 - 45) of every
  // truth row (CH12 12.4.1).
  const bool nci = ret.combine == core::Combine::NCI;
  for (std::size_t i = 0; i < look.cmd.size() && i < ret.used_dwells().size(); ++i) {
    const core::DwellCommand& cmd = look.cmd[i];
    const core::DwellReturn& dr = ret.dwells[i];
    std::int64_t n_det = 0;
    for (const core::Detection* d : dets_)
      if (d->key.idx == cmd.key.idx && d->key.start_us == cmd.key.start_us) ++n_det;
    rec::RowCells<rec::cols::Dwells> c;
    c.set(dw::energy_j, dr.energy_j);
    c.set(dw::n_bins_gate, dr.n_bins_gate);
    c.set(dw::n_bins_computed, dr.n_bins_computed);
    c.set(dw::n_det, n_det);
    sink_.row_part(fid::kDwells, rec::dwell_key(cmd.job_id, cmd.track_id, cmd.key), c.part(dw::energy_j, dw::n_det));

    // The detections whose bin decides truth_bin_det: the dwell's (BLAIR-OR, search) or the look's (NCI).
    const std::span<const core::Detection> bin_dets =
        nci ? std::span<const core::Detection>(ret.look_det) : std::span<const core::Detection>(dr.det);
    for (const world::TruthRow& r : side.rows) {
      if (r.key.idx != cmd.key.idx) continue;
      const core::Detection* hit = nullptr;
      for (const core::Detection& d : bin_dets) {
        if (d.bin == r.bin) {
          hit = &d;
          break;
        }
      }
      const world::TruthDet* hit_truth = nullptr;
      if (hit != nullptr) {
        const auto it = std::lower_bound(truth_dets_.begin(), truth_dets_.end(), hit->id,
                                         [](const auto& a, DetectionId id) { return a.first < id; });
        if (it != truth_dets_.end() && it->first == hit->id) hit_truth = it->second;
      }
      rec::RowCells<rec::cols::Dwells> tc;
      tc.set(dw::truth_in_gate, true);
      tc.set_missing(dw::truth_gate_reason);
      tc.set(dw::truth_t_us, r.t_truth_us);
      tc.set(dw::truth_range_m, r.range_m);
      tc.set(dw::truth_b_rad, r.b_rad);
      tc.set(dw::truth_e_rad, r.e_rad);
      tc.set(dw::truth_vr_mps, r.vr_mps);
      tc.set(dw::truth_bin, r.bin);
      tc.set(dw::truth_rcs_m2, r.rcs_m2);
      tc.set(dw::truth_snr_mean_lin, r.snr_mean_lin);
      tc.set(dw::truth_snr_inst_lin, r.snr_inst_lin);
      tc.set(dw::truth_sigma_lin, r.sigma_lin);
      tc.set(dw::truth_pointing_loss_db, r.pointing_loss_db);
      tc.set(dw::truth_scan_gain_db, r.scan_gain_db);
      tc.set(dw::truth_doppler_loss_db, r.doppler_loss_db);
      tc.set(dw::truth_illum, r.illum_count);
      tc.set_nan_missing(dw::truth_obs_snr_lin, r.obs_snr_lin);
      tc.set(dw::truth_bin_det, hit != nullptr);
      tc.set_if(dw::truth_det_id, hit != nullptr, hit != nullptr ? hit->id : DetectionId{0});
      tc.set_if(dw::truth_n_contrib, hit_truth != nullptr, hit_truth != nullptr ? hit_truth->n_contrib : std::uint8_t{0});
      tc.set_if(dw::truth_merged, hit_truth != nullptr, hit_truth != nullptr && hit_truth->merged);
      sink_.row_part(fid::kDwells, rec::dwell_truth_key(cmd.job_id, cmd.track_id, cmd.key, r.target),
                     tc.part(dw::truth_in_gate, dw::truth_merged));
    }
  }
}

void WorldRecorder::look_closed(const control::StartedLook& look, const world::TruthSidecar& side,
                                const eval::IEvalReadView& eval, const world::ITargetSim& targets) {
  const control::LookExec& exec = look.exec;
  // The evaluator keeps the binding even when this look ends the track (CH11 EQ-11-003, CH12 12.4.1).
  std::optional<world::TargetId> bound;
  if (exec.track != 0) {
    const world::TargetId target = eval.track_eval(exec.track).target;
    if (target != world::kNoTarget) bound = target;
  }
  for (std::size_t i = 0; i < look.cmd.size(); ++i) {
    const core::DwellCommand& cmd = look.cmd[i];
    bool bound_has_row = false;
    for (const world::TruthRow& r : side.rows) {
      if (r.key.idx != cmd.key.idx) continue;
      const bool is_bound = bound && *bound == r.target;
      bound_has_row = bound_has_row || is_bound;
      rec::RowCells<rec::cols::Dwells> c;
      c.set(dw::truth_bound, is_bound);
      sink_.row_part(fid::kDwells, rec::dwell_truth_key(cmd.job_id, cmd.track_id, cmd.key, r.target),
                     c.part(dw::truth_bound));
    }
    if (bound && !bound_has_row) {
      // Added row: the sensor omitted the bound target. Report the first failed condition in CH12 12.4.1
      // order (alive, coverage, gate).
      const Time t_truth = world::radar::dwell_start_us(exec.ts_us, static_cast<int>(cmd.key.idx), exec.dwell_us);
      const world::TruthStateEnu s = targets.query_enu(*bound, t_truth);
      rec::RowCells<rec::cols::Dwells> c;
      c.set(dw::truth_bound, true);
      c.set(dw::truth_in_gate, false);
      c.set(dw::truth_t_us, t_truth);
      if (!s.alive) {
        c.set(dw::truth_gate_reason, rec::GateReason::NOT_ALIVE);
      } else {
        geo::GeoConfig look_geo = setup_.geo;
        look_geo.td_s = to_seconds(exec.dwell_us);   // the receive window of this look, as in the sensor
        const geo::Coverage cov = world::radar::sensor_target_coverage(look_geo, s.p_enu_m, setup_.waveform_id);
        c.set(dw::truth_gate_reason, cov.inside ? rec::GateReason::RANGE_GATE : gate_reason(cov.reason));
        const Vec<3>& p = s.p_enu_m;
        // CH04 4.4.6: the BE conversion is defined from 1 m (GEO_R_MIN); nearer, the cells stay empty.
        if (p.v[0] * p.v[0] + p.v[1] * p.v[1] + p.v[2] * p.v[2] >= 1.0) {
          const geo::Rbe rbe = geo::enu_to_rbe(setup_.geo.site, p);
          c.set(dw::truth_range_m, rbe.range_m);
          c.set(dw::truth_b_rad, rbe.b_rad);
          c.set(dw::truth_e_rad, rbe.e_rad);
          c.set(dw::truth_vr_mps, geo::range_rate(p, s.v_enu_mps));
        }
      }
      c.set_missing_range(dw::truth_range_m, dw::truth_merged);
      sink_.row_part(fid::kDwells, rec::dwell_truth_key(cmd.job_id, cmd.track_id, cmd.key, *bound),
                     c.part(dw::truth_bound, dw::truth_merged));
    }
    sink_.row_close(fid::kDwells, rec::dwell_key(cmd.job_id, cmd.track_id, cmd.key));
  }
  // detections.csv rows close in DetectionId order after the tracker has added its columns (CH12 12.4.2).
  for (const core::Detection* d : dets_) sink_.row_close(fid::kDetections, rec::detection_key(d->id));
  dets_.clear();
  truth_dets_.clear();
}

}  // namespace sim::app
