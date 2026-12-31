// SPDX-License-Identifier: MIT
#include "gui/panels/tables/track_table.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gui/display/coords.hpp"
#include "gui/display/number_text.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::tables {

namespace {

using display::Quantity;
using display::TrackGlyph;

constexpr std::array<TrackColumn, kTrackColCount> kColumns{{
    {TrackCol::ID, K("panel.tracks.col.id"), "", false, false, 1},
    {TrackCol::STATUS, K("panel.tracks.col.status"), "", false, false, 2},
    {TrackCol::CLASS, K("panel.tracks.col.class"), "", false, false, 3},
    {TrackCol::RANGE, K("panel.tracks.col.range"), "km", true, false, 4},
    {TrackCol::BEARING, K("panel.tracks.col.bearing"), "°", true, false, 5},
    {TrackCol::ELEVATION, K("panel.tracks.col.elevation"), "°", true, false, 5},
    {TrackCol::SPEED, K("panel.tracks.col.speed"), "m/s", true, false, 6},
    {TrackCol::P_EXIST, K("panel.tracks.col.p_exist"), "", false, false, 7},
    {TrackCol::PD_HAT, K("panel.tracks.col.pd_hat"), "", false, false, 8},
    {TrackCol::MISSES, K("panel.tracks.col.misses"), "", false, false, 9},
    {TrackCol::LOOKS_HITS, K("panel.tracks.col.looks_hits"), "", false, false, 10},
    {TrackCol::LAST_LOOK, K("panel.tracks.col.last_look"), "s", false, false, 11},
    {TrackCol::NEXT_DEADLINE, K("panel.tracks.col.next_deadline"), "s", false, false, 12},
    {TrackCol::SLACK, K("panel.tracks.col.slack"), "s", true, false, 12},
    {TrackCol::REL_DEADLINE, K("panel.tracks.col.rel_deadline"), "s", false, false, 13},
    {TrackCol::NIS, K("panel.tracks.col.nis"), "", false, false, 14},
    {TrackCol::TARGET, K("panel.tracks.col.target"), "", false, true, 15},
    {TrackCol::F1, K("panel.tracks.col.f1"), "", false, true, 16},
    {TrackCol::AIM_B, K("panel.tracks.col.aim_b"), "bw", false, true, 17},
    {TrackCol::AIM_E, K("panel.tracks.col.aim_e"), "bw", false, true, 17},
    {TrackCol::ACCEL, K("panel.tracks.col.accel"), "m/s\xC2\xB2", false, true, 18},
}};

bool float_empty(Cell c) noexcept { return std::isnan(cell_as_float(c)); }
double cell_value(Cell c) noexcept { return cell_as_float(c); }

std::optional<std::int64_t> int_cell(Cell c) noexcept {
  if (c == kEmptyCell) return std::nullopt;
  return cell_as_int(c);
}

std::string class_name(const ClassId& c) {
  return std::string(c.name, ::strnlen(c.name, sizeof c.name));
}

std::optional<geo::Rbe> display_rbe(double x, double y, double z, double alpha_f) noexcept {
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return std::nullopt;
  return display::rbe_of(Vec<3>{{x, y, z}}, alpha_f);
}

double display_speed(double vx, double vy, double vz) noexcept {
  if (!std::isfinite(vx) || !std::isfinite(vy) || !std::isfinite(vz)) return kNoValue;
  return std::hypot(vx, vy, vz);
}

// 13.2.8 status order: the status list of the table, then the ended rows.
int status_rank(TrackGlyph g) noexcept {
  switch (g) {
    case TrackGlyph::INIT_ACQUIRE: return 0;
    case TrackGlyph::INIT_CONFIRMING: return 1;
    case TrackGlyph::CONFIRMED: return 2;
    case TrackGlyph::COASTING: return 3;
    case TrackGlyph::ENDED: return 4;
  }
  return 4;
}

template <class T>
int cmp(const T& a, const T& b) noexcept {
  return a < b ? -1 : (b < a ? 1 : 0);
}

const EvalTrackRow* find_eval(std::span<const EvalTrackRow> rows, TrackId id) noexcept {
  const auto it = std::lower_bound(rows.begin(), rows.end(), id, [](const EvalTrackRow& r, TrackId v) { return r.id < v; });
  return (it != rows.end() && it->id == id) ? &*it : nullptr;
}

const TrackFinal* find_final(std::span<const TrackFinal> rows, TrackId id) noexcept {
  const auto it =
      std::lower_bound(rows.begin(), rows.end(), id, [](const TrackFinal& r, TrackId v) { return r.id < v; });
  return (it != rows.end() && it->id == id) ? &*it : nullptr;
}

bool is_live(std::span<const TrackRow> tracks, TrackId id) noexcept {
  const auto it = std::lower_bound(tracks.begin(), tracks.end(), id, [](const TrackRow& r, TrackId v) { return r.id < v; });
  return it != tracks.end() && it->id == id;
}

display::CellText plain(std::string s) { return display::CellText{std::move(s), true}; }

}  // namespace

const std::array<TrackColumn, kTrackColCount>& track_columns() noexcept { return kColumns; }
const TrackColumn& track_column(TrackCol c) noexcept { return kColumns[static_cast<std::size_t>(c)]; }

std::string_view status_token(TrackGlyph g) noexcept {
  switch (g) {
    case TrackGlyph::INIT_ACQUIRE: return "INIT-ACQUIRE";
    case TrackGlyph::INIT_CONFIRMING: return "INIT-CONFIRMING";
    case TrackGlyph::CONFIRMED: return "CONFIRMED";
    case TrackGlyph::COASTING: return "COAST";
    case TrackGlyph::ENDED: return "";
  }
  return "";
}

std::vector<TrackId> tracks_with_late_jobs(const ViewModel& vm) {
  std::vector<TrackId> out;
  const Time t = vm.t_disp_us;
  const auto late = [t](const JobRow& j) { return j.track != 0 && j.deadline_us >= 0 && j.deadline_us < t; };
  for (const JobRow& j : vm.unstarted) {
    if (late(j)) out.push_back(j.track);
  }
  if (vm.beam != nullptr && vm.beam->has_running && late(vm.beam->running.job)) out.push_back(vm.beam->running.job.track);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

std::vector<TrackTableRow> build_track_rows(const TrackBuildInput& in) {
  const ViewModel& vm = in.vm;
  std::vector<TrackTableRow> rows;
  rows.reserve(vm.tracks.size() + vm.ended.size());
  const RecordStore* looks = vm.stores != nullptr ? &(*vm.stores)[Ring::LOOK] : nullptr;
  const double alpha_f = vm.rs != nullptr ? vm.rs->radar.alpha_f_rad : 0.0;
  const Time t = vm.t_disp_us;
  const bool analyst = vm.truth_shown;
  const std::vector<TrackId> late = tracks_with_late_jobs(vm);
  const auto last_look = [&](TrackId id) -> const Cell* {
    return looks != nullptr ? in.looks.last_done(*looks, id, t) : nullptr;
  };
  std::vector<const JobRow*> waiting;  // the waiting jobs of tracks, by track
  for (const JobRow& j : vm.unstarted) {
    if (j.track != 0) waiting.push_back(&j);
  }
  const auto track_of = [](const JobRow* j) { return j->track; };
  std::ranges::stable_sort(waiting, {}, track_of);

  for (const TrackRow& k : vm.tracks) {
    TrackTableRow r;
    r.id = k.id;
    r.glyph = display::track_glyph(k.status, k.init_phase, k.consecutive_misses);
    r.status = status_token(r.glyph);
    r.cls = class_name(k.cls);
    r.rbe = display_rbe(k.x_upd[0], k.x_upd[1], k.x_upd[2], alpha_f);
    r.speed_mps = display_speed(k.x_upd[3], k.x_upd[4], k.x_upd[5]);
    r.misses = k.consecutive_misses;
    r.n_looks = k.n_looks;
    r.n_hits = k.n_hits;
    if (k.t_last_look_us >= 0) r.last_look_us = k.t_last_look_us;
    // The pending reservation and the job on the beam may belong to the same track.
    // Use the deadline and cost of the same observation in both columns.
    const JobRow* running = vm.beam && vm.beam->has_running && vm.beam->running.job.track == k.id
                                ? &vm.beam->running.job : nullptr;
    std::optional<Time> remaining;
    if (k.has_pending && k.pending.deadline_us >= 0) {
      r.next_deadline_us = k.pending.deadline_us;
      for (const JobRow* j : std::ranges::equal_range(waiting, k.id, {}, track_of)) {
        if (j->release_us != k.pending.release_us || j->deadline_us != k.pending.deadline_us) continue;
        if (j->exec_us > 0) remaining = j->exec_us;
        break;
      }
    } else if (running && running->deadline_us >= 0) {
      r.next_deadline_us = running->deadline_us;
      if (running->end_us >= 0) remaining = std::max<Time>(0, running->end_us - t);
      else if (running->start_us >= 0 && running->exec_us > 0)
        remaining = std::max<Time>(0, running->exec_us - std::max<Time>(0, t - running->start_us));
    }
    if (r.next_deadline_us && remaining && t >= 0)
      r.slack_us = *r.next_deadline_us - t - *remaining;
    if (k.nis_dim > 0 && std::isfinite(k.nis_last)) r.nis = cell_float(k.nis_last);
    if (const Cell* lr = last_look(k.id)) {
      r.p_exist = lr[look_col::kPExist];
      r.pd_hat = lr[look_col::kPdHat];
      r.rel_deadline = lr[look_col::kRelDeadline];
      if (analyst) {
        r.aim_b_bw = lr[look_col::kAimErrBBw];
        r.aim_e_bw = lr[look_col::kAimErrEBw];
        r.accel = lr[look_col::kTruthAccel];
      }
    }
    if (analyst) {
      if (const EvalTrackRow* e = find_eval(vm.eval_tracks, k.id)) {
        if (e->has_target()) r.target_id = e->target_id;
        r.f1 = e->f1_lost ? F1State::LOST : F1State::OK;
        if (e->f1_lost && e->t_f1_us >= 0) r.t_f1_us = e->t_f1_us;
      }
    }
    r.late = std::binary_search(late.begin(), late.end(), k.id);
    rows.push_back(std::move(r));
  }

  for (const EndedTrackRow& e : vm.ended) {
    if (is_live(vm.tracks, e.id)) continue;
    TrackTableRow r;
    r.id = e.id;
    r.ended = true;
    r.glyph = TrackGlyph::ENDED;
    // The end reason token of CH07 7.10.3: TRACK_DELETE carries it in `reason`; a COVERAGE_EXIT row is that reason
    // itself (its `reason` column holds FOV_ANGLE, RANGE_WINDOW or EARTH_BLOCK, CH12 12.3.2).
    if (vm.stores != nullptr) {
      const StringTable& s = vm.stores->strings;
      const std::string_view ev = cell_empty(e.event) ? std::string_view() : s.text(e.event);
      if (!cell_empty(e.reason)) r.end_reason = s.text(e.reason);
      r.status = ev == "COVERAGE_EXIT" || r.end_reason.empty() ? std::string(ev) : r.end_reason;
    }
    if (e.id < in.known_classes.size()) r.cls = in.known_classes[e.id];
    // Replay (13.2.8 replay sources): the final tracks.csv counts and binding of the ended track, and the F1 state the
    // evaluator had left it in at its end (ended_eval).
    const TrackFinal* fin = find_final(vm.track_finals, e.id);
    if (fin != nullptr) {
      r.n_looks = fin->n_looks;
      r.n_hits = fin->n_hits;
      if (r.cls.empty()) r.cls = fin->cls;
    }
    if (const Cell* lr = last_look(e.id)) {
      r.rbe = display_rbe(cell_value(lr[look_col::kXe]), cell_value(lr[look_col::kXn]), cell_value(lr[look_col::kXu]), alpha_f);
      r.speed_mps = display_speed(cell_value(lr[look_col::kVe]), cell_value(lr[look_col::kVn]), cell_value(lr[look_col::kVu]));
      r.p_exist = lr[look_col::kPExist];
      r.pd_hat = lr[look_col::kPdHat];
      r.misses = int_cell(lr[look_col::kConsMiss]);
      if (const std::optional<std::int64_t> s = int_cell(lr[look_col::kStart])) r.last_look_us = *s;
      r.rel_deadline = lr[look_col::kRelDeadline];
      r.nis = lr[look_col::kNis];
      if (analyst) {
        if (const std::optional<std::int64_t> g = int_cell(lr[look_col::kTruthTarget]); g && *g >= 0) r.target_id = *g;
        const Cell f1 = lr[look_col::kF1Lost];
        if (f1 != kEmptyCell) r.f1 = f1 != 0 ? F1State::LOST : F1State::OK;
        r.aim_b_bw = lr[look_col::kAimErrBBw];
        r.aim_e_bw = lr[look_col::kAimErrEBw];
        r.accel = lr[look_col::kTruthAccel];
      }
    }
    if (analyst && fin != nullptr && fin->bind_target_id >= 0) r.target_id = fin->bind_target_id;
    if (const EvalTrackRow* ev = analyst ? find_eval(vm.ended_eval, e.id) : nullptr) {
      r.f1 = ev->f1_lost ? F1State::LOST : F1State::OK;
      if (ev->f1_lost && ev->t_f1_us >= 0) r.t_f1_us = ev->t_f1_us;
    }
    rows.push_back(std::move(r));
  }
  return rows;
}

bool track_passes(const TrackTableRow& r, const TrackFilter& f) noexcept {
  if (!f.cls.empty() && r.cls != f.cls) return false;
  switch (f.status) {
    case StatusFilter::ALL: break;
    case StatusFilter::INIT_ACQUIRE: if (r.glyph != TrackGlyph::INIT_ACQUIRE) return false; break;
    case StatusFilter::INIT_CONFIRMING: if (r.glyph != TrackGlyph::INIT_CONFIRMING) return false; break;
    case StatusFilter::CONFIRMED: if (r.glyph != TrackGlyph::CONFIRMED) return false; break;
    case StatusFilter::COAST: if (r.glyph != TrackGlyph::COASTING) return false; break;
    case StatusFilter::ENDED: if (!r.ended) return false; break;
  }
  if (f.late_only && !r.late) return false;
  if (f.coast_only && r.glyph != TrackGlyph::COASTING) return false;
  return true;
}

bool track_cell_empty(const TrackTableRow& r, TrackCol c) noexcept {
  switch (c) {
    case TrackCol::ID: return false;
    case TrackCol::STATUS: return r.status.empty();
    case TrackCol::CLASS: return r.cls.empty();
    case TrackCol::RANGE:
    case TrackCol::BEARING:
    case TrackCol::ELEVATION: return !r.rbe.has_value();
    case TrackCol::SPEED: return !std::isfinite(r.speed_mps);
    case TrackCol::P_EXIST: return float_empty(r.p_exist);
    case TrackCol::PD_HAT: return float_empty(r.pd_hat);
    case TrackCol::MISSES: return !r.misses.has_value();
    case TrackCol::LOOKS_HITS: return !r.n_looks.has_value() || !r.n_hits.has_value();
    case TrackCol::LAST_LOOK: return !r.last_look_us.has_value();
    case TrackCol::NEXT_DEADLINE: return !r.next_deadline_us.has_value();
    case TrackCol::SLACK: return !r.slack_us.has_value();
    case TrackCol::REL_DEADLINE: return r.rel_deadline == kEmptyCell;
    case TrackCol::NIS: return float_empty(r.nis);
    case TrackCol::TARGET: return !r.target_id.has_value();
    case TrackCol::F1: return r.f1 == F1State::NONE;
    case TrackCol::AIM_B: return float_empty(r.aim_b_bw);
    case TrackCol::AIM_E: return float_empty(r.aim_e_bw);
    case TrackCol::ACCEL: return float_empty(r.accel);
  }
  return true;
}

int compare_values(const TrackTableRow& a, const TrackTableRow& b, TrackCol c) noexcept {
  switch (c) {
    case TrackCol::ID: return cmp(a.id, b.id);
    case TrackCol::STATUS: {
      const int k = cmp(status_rank(a.glyph), status_rank(b.glyph));
      return k != 0 ? k : cmp(a.status, b.status);
    }
    case TrackCol::CLASS: return cmp(a.cls, b.cls);
    case TrackCol::RANGE: return cmp(a.rbe->range_m, b.rbe->range_m);
    case TrackCol::BEARING: return cmp(a.rbe->b_rad, b.rbe->b_rad);
    case TrackCol::ELEVATION: return cmp(a.rbe->e_rad, b.rbe->e_rad);
    case TrackCol::SPEED: return cmp(a.speed_mps, b.speed_mps);
    case TrackCol::P_EXIST: return cmp(cell_value(a.p_exist), cell_value(b.p_exist));
    case TrackCol::PD_HAT: return cmp(cell_value(a.pd_hat), cell_value(b.pd_hat));
    case TrackCol::MISSES: return cmp(*a.misses, *b.misses);
    case TrackCol::LOOKS_HITS: {
      const int k = cmp(*a.n_looks, *b.n_looks);
      return k != 0 ? k : cmp(*a.n_hits, *b.n_hits);
    }
    case TrackCol::LAST_LOOK: return cmp(*a.last_look_us, *b.last_look_us);
    case TrackCol::NEXT_DEADLINE: return cmp(*a.next_deadline_us, *b.next_deadline_us);
    case TrackCol::SLACK: return cmp(*a.slack_us, *b.slack_us);
    case TrackCol::REL_DEADLINE: return cmp(cell_as_int(a.rel_deadline), cell_as_int(b.rel_deadline));
    case TrackCol::NIS: return cmp(cell_value(a.nis), cell_value(b.nis));
    case TrackCol::TARGET: return cmp(*a.target_id, *b.target_id);
    case TrackCol::F1: {
      const int k = cmp(static_cast<int>(a.f1), static_cast<int>(b.f1));
      if (k != 0) return k;
      const Time ta = a.t_f1_us.value_or(std::numeric_limits<Time>::max());
      const Time tb = b.t_f1_us.value_or(std::numeric_limits<Time>::max());
      return cmp(ta, tb);
    }
    case TrackCol::AIM_B: return cmp(cell_value(a.aim_b_bw), cell_value(b.aim_b_bw));
    case TrackCol::AIM_E: return cmp(cell_value(a.aim_e_bw), cell_value(b.aim_e_bw));
    case TrackCol::ACCEL: return cmp(cell_value(a.accel), cell_value(b.accel));
  }
  return 0;
}

void sort_track_order(std::vector<std::size_t>& order, std::span<const TrackTableRow> rows, TrackCol c, bool descending) {
  std::sort(order.begin(), order.end(), [&](std::size_t i, std::size_t j) {
    const TrackTableRow& a = rows[i];
    const TrackTableRow& b = rows[j];
    const bool ea = track_cell_empty(a, c);
    const bool eb = track_cell_empty(b, c);
    if (ea != eb) return eb;  // values first, empty cells last
    if (!ea) {
      const int k = compare_values(a, b, c);
      if (k != 0) return descending ? k > 0 : k < 0;
    }
    if (a.id != b.id) return a.id < b.id;  // ties: TrackId ascending
    if (a.ended != b.ended) return !a.ended;
    return i < j;
  });
}

std::string track_cell_text(const TrackTableRow& r, TrackCol c) {
  if (track_cell_empty(r, c)) return {};
  switch (c) {
    case TrackCol::ID: return std::to_string(r.id);
    case TrackCol::STATUS: return r.status;
    case TrackCol::CLASS: return variant_cell(r.cls);
    case TrackCol::RANGE: return display::quantity_text(r.rbe->range_m, Quantity::RANGE);
    case TrackCol::BEARING: return display::quantity_text(r.rbe->b_rad, Quantity::ANGLE);
    case TrackCol::ELEVATION: return display::quantity_text(r.rbe->e_rad, Quantity::ANGLE);
    case TrackCol::SPEED: return display::quantity_text(r.speed_mps, Quantity::SPEED);
    case TrackCol::P_EXIST: return probability_text(cell_value(r.p_exist));
    case TrackCol::PD_HAT: return probability_text(cell_value(r.pd_hat));
    case TrackCol::MISSES: return std::to_string(*r.misses);
    case TrackCol::LOOKS_HITS: return grouped_integer(*r.n_hits) + " of " + grouped_integer(*r.n_looks);
    case TrackCol::LAST_LOOK:
    case TrackCol::NEXT_DEADLINE: {
      const auto time = time_readout(c == TrackCol::LAST_LOOK ? *r.last_look_us : *r.next_deadline_us);
      return time.substr(0, time.size() - 2);
    }
    case TrackCol::SLACK: return slack_seconds(*r.slack_us);
    case TrackCol::REL_DEADLINE: {
      const auto time = duration_readout(cell_as_int(r.rel_deadline));
      return time.substr(0, time.size() - 2);
    }
    case TrackCol::NIS: return display::fixed_text(cell_value(r.nis), 2);
    case TrackCol::TARGET: return std::to_string(*r.target_id);
    case TrackCol::F1:
      if (r.f1 == F1State::OK) return "OK";
      return r.t_f1_us ? "LOST " + display::txt_s(*r.t_f1_us) + " s" : std::string("LOST");
    case TrackCol::AIM_B: return display::quantity_text(cell_value(r.aim_b_bw), Quantity::BEAMWIDTHS);
    case TrackCol::AIM_E: return display::quantity_text(cell_value(r.aim_e_bw), Quantity::BEAMWIDTHS);
    case TrackCol::ACCEL: return display::quantity_text(cell_value(r.accel), Quantity::ACCEL);
  }
  return {};
}

display::CellText track_cell_copy(const TrackTableRow& r, TrackCol c, const StringTable& strings) {
  if (track_cell_empty(r, c)) return {};
  switch (c) {
    case TrackCol::ID: return plain(std::to_string(r.id));
    case TrackCol::STATUS: return plain(r.status);
    case TrackCol::CLASS: return plain(r.cls);
    case TrackCol::RANGE: return plain(display::display_copy_text(r.rbe->range_m, kRbeEqId));
    case TrackCol::BEARING: return plain(display::display_copy_text(r.rbe->b_rad, kRbeEqId));
    case TrackCol::ELEVATION: return plain(display::display_copy_text(r.rbe->e_rad, kRbeEqId));
    case TrackCol::SPEED: return plain(display::display_copy_text(r.speed_mps, kTracksSectionId));
    case TrackCol::P_EXIST: return display::cell_exact_text(r.p_exist, 'F', strings);
    case TrackCol::PD_HAT: return display::cell_exact_text(r.pd_hat, 'F', strings);
    case TrackCol::MISSES: return plain(std::to_string(*r.misses));
    case TrackCol::LOOKS_HITS: return plain(std::to_string(*r.n_looks) + "/" + std::to_string(*r.n_hits));
    case TrackCol::LAST_LOOK: return plain(std::to_string(*r.last_look_us));
    case TrackCol::NEXT_DEADLINE: return plain(std::to_string(*r.next_deadline_us));
    // 13.4.4 durations (lateness, interval, slack): the exact copy is the integer µs; a display-only value carries its ID.
    case TrackCol::SLACK: return plain(std::to_string(*r.slack_us) + '\t' + std::string(kTracksSectionId));
    case TrackCol::REL_DEADLINE: return display::cell_exact_text(r.rel_deadline, 'I', strings);
    case TrackCol::NIS: return display::cell_exact_text(r.nis, 'F', strings);
    case TrackCol::TARGET: return plain(std::to_string(*r.target_id));
    case TrackCol::F1:
      if (r.f1 == F1State::OK) return plain("OK");
      return plain(r.t_f1_us ? "LOST " + std::to_string(*r.t_f1_us) : std::string("LOST"));
    case TrackCol::AIM_B: return display::cell_exact_text(r.aim_b_bw, 'F', strings);
    case TrackCol::AIM_E: return display::cell_exact_text(r.aim_e_bw, 'F', strings);
    case TrackCol::ACCEL: return display::cell_exact_text(r.accel, 'F', strings);
  }
  return {};
}

bool TrackTableModel::refresh(const ViewModel& vm, bool force) {
  const std::uint64_t generation = vm.stores != nullptr ? (*vm.stores)[Ring::LOOK].generation() : 0;
  if (vm.rs != rs_ || vm.source != source_ || generation != generation_) {  // another run or view source: start again
    looks_.clear();
    known_classes_.clear();
    clock_.reset();
    rs_ = vm.rs;
    source_ = vm.source;
    generation_ = generation;
  }
  if (vm.truth_shown != truth_) {  // analyst columns appear or go (13.3.2)
    truth_ = vm.truth_shown;
    force = true;
  }
  const double hz = vm.gui != nullptr ? vm.gui->text_refresh_hz : 0.0;
  const bool new_observation = snapshot_seq_ != vm.seq || display_time_ != vm.t_disp_us;
  if (!force && !new_observation && !clock_.due(vm.wall_us, hz)) return false;
  snapshot_seq_ = vm.seq;
  display_time_ = vm.t_disp_us;
  clock_.mark(vm.wall_us);
  if (vm.stores != nullptr) looks_.update((*vm.stores)[Ring::LOOK], vm.stores->strings);
  for (const TrackRow& k : vm.tracks) {
    if (known_classes_.size() <= k.id) known_classes_.resize(static_cast<std::size_t>(k.id) + 1);
    known_classes_[k.id] = class_name(k.cls);
  }
  rows_ = build_track_rows(TrackBuildInput{vm, looks_, known_classes_});
  live_ = static_cast<std::size_t>(std::count_if(rows_.begin(), rows_.end(), [](const TrackTableRow& r) { return !r.ended; }));
  class_names_.clear();
  if (vm.rs != nullptr) {
    for (const ClassStatic& c : vm.rs->classes) class_names_.push_back(c.name);
  }
  for (const TrackTableRow& r : rows_) {
    if (!r.cls.empty()) class_names_.push_back(r.cls);
  }
  std::sort(class_names_.begin(), class_names_.end());
  class_names_.erase(std::unique(class_names_.begin(), class_names_.end()), class_names_.end());
  reorder();
  return true;
}

void TrackTableModel::set_sort(TrackCol c, bool descending) {
  if (c == sort_col_ && descending == sort_desc_) return;
  sort_col_ = c;
  sort_desc_ = descending;
  reorder();
}

void TrackTableModel::set_filter(const TrackFilter& f) {
  if (f == filter_) return;
  filter_ = f;
  reorder();
}

std::optional<std::size_t> TrackTableModel::visible_position(TrackId id) const noexcept {
  for (std::size_t k = 0; k < order_.size(); ++k) {
    if (rows_[order_[k]].id == id) return k;
  }
  return std::nullopt;
}

void TrackTableModel::reorder() {
  order_.clear();
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    if (track_passes(rows_[i], filter_)) order_.push_back(i);
  }
  sort_track_order(order_, rows_, sort_col_, sort_desc_);
}

}  // namespace sim::gui::tables
