// SPDX-License-Identifier: MIT
#include "gui/panels/geo/scene.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <pharos/geo.hpp>

namespace sim::gui::geoview {

namespace {

using display::Vec2d;

Time row_time(const RecordStore& s, std::size_t i) noexcept {
  return cell_as_int(s.row(i)[kRingTimeColumn[ring_index(s.ring())]]);
}

std::optional<double> float_cell(const Cell* row, int c) noexcept {
  const Cell v = row[c];
  if (cell_empty(v)) return std::nullopt;
  return cell_as_float(v);
}

std::optional<std::int64_t> int_cell(const Cell* row, int c) noexcept {
  const Cell v = row[c];
  if (cell_empty(v)) return std::nullopt;
  return cell_as_int(v);
}

std::string_view token(const RecordStores* st, Cell c) noexcept {
  if (st == nullptr || cell_empty(c)) return {};
  return st->strings.text(c);
}

// One LOOK row of the trail window.
struct LookRef {
  TrackId id = 0;
  std::size_t row = 0;
  bool post = false;  // posterior columns filled and t_post inside the window
  Vec<3> p{};
};

// The posterior position (x_e_m, x_n_m, x_u_m) of a LOOK row; nullopt when the row has no posterior columns.
std::optional<Vec<3>> posterior_position(const RecordStore& looks, std::size_t row) noexcept {
  const Cell* r = looks.row(row);
  const std::optional<double> x = float_cell(r, col::kLookXe);
  const std::optional<double> y = float_cell(r, col::kLookXn);
  const std::optional<double> z = float_cell(r, col::kLookXu);
  if (!x || !y || !z) return std::nullopt;
  return Vec<3>{{*x, *y, *z}};
}

std::optional<display::Ellipse> screen_ellipse(GeoScreen s, PpiRangeAxis axis, double alpha_f,
                                               const display::DisplayPrediction& d, double gamma) noexcept {
  switch (s) {
    case GeoScreen::PPI: return display::ppi_ellipse(d, gamma, axis, alpha_f);
    case GeoScreen::B_SCOPE: return display::bscope_ellipse(d, gamma, alpha_f);
    case GeoScreen::C_SCOPE: return display::cscope_ellipse(d, gamma, alpha_f);
  }
  return std::nullopt;
}

std::optional<Vec2d> leader_end(GeoScreen s, PpiRangeAxis axis, double alpha_f, const display::DisplayPrediction& d,
                                double leader_s) noexcept {
  if (!(leader_s > 0.0)) return std::nullopt;
  if (s == GeoScreen::PPI) return display::ppi_leader_end(d, leader_s, axis, alpha_f);
  // Project p_d + v T for the velocity leader endpoint.
  const Vec<3> e{{d.p_d.v[0] + d.v.v[0] * leader_s, d.p_d.v[1] + d.v.v[1] * leader_s,
                  d.p_d.v[2] + d.v.v[2] * leader_s}};
  return project(s, axis, alpha_f, e);
}

void build_wedges(const ViewModel& vm, const display::BeamwidthTables& bw, const GuiParams& g,
                  PpiRangeAxis plot_axis, GeoScene& out) {
  const RunStatic& rs = *vm.rs;
  const RecordStore* dwells = vm.stores != nullptr ? &(*vm.stores)[Ring::DWELL] : nullptr;
  const std::size_t n = vm.wedges.size();
  for (std::size_t i = 0; i < n; ++i) {
    const Wedge& w = vm.wedges[i];
    if (w.t_us > out.t_disp_us) continue;  // replay: the wedge list is the replay service's, still bound it
    WedgeItem item;
    item.t_us = w.t_us;
    item.r_hat_m = w.r_hat_m;
    item.b_hat_rad = w.b_hat_rad;
    item.e_hat_rad = w.e_hat_rad;
    item.running = w.running;
    item.kind = w.kind;
    item.dwell_us = w.dwell_us;
    item.order = n - 1 - i;
    item.alpha = display::wedge_alpha(static_cast<std::int64_t>(item.order), g.ppi_wedge_count);
    item.gate_half_m = rs.radar.gate_half_m;
    if (w.running) {
      if (vm.beam != nullptr && vm.beam->has_running) {
        if (!item.kind && vm.source == ViewSource::LIVE) item.kind = vm.beam->running.job.kind;
        item.track = vm.beam->running.job.track;
      }
    } else if (dwells != nullptr) {
      // The dwell supplies the gate and any additional job identity at this start time.
      const std::size_t j = lower_bound_time(*dwells, w.t_us);
      if (j < dwells->size() && row_time(*dwells, j) == w.t_us) {
        const Cell* r = dwells->row(j);
        item.dwell_row = j;
        if (const std::optional<std::int64_t> end = int_cell(r, kDwellColEnd)) item.dwell_us = *end - w.t_us;
        if (const auto kind = kind_from_token(token(vm.stores, r[col::kDwellKind]))) item.kind = kind;
        if (const std::optional<double> gh = float_cell(r, col::kDwellGateHalf)) item.gate_half_m = *gh;
        if (const std::optional<std::int64_t> tr = int_cell(r, col::kDwellTrack)) {
          item.track = static_cast<TrackId>(*tr);
        }
      }
    }
    item.color = item.kind ? display::kind_color(*item.kind) : display::Color::GREY_60;
    item.has_width = bw.ok();
    item.geo = display::wedge_geometry(item.r_hat_m, item.b_hat_rad, item.e_hat_rad, item.gate_half_m, bw,
                                       rs.radar.alpha_f_rad, plot_axis);
    item.footprint = display::beam_footprint(item.b_hat_rad, item.e_hat_rad, rs.radar.e_b_rad, bw);
    out.wedges.push_back(item);
  }
}

void build_gate(const ViewModel& vm, const display::BeamwidthTables& bw, PpiRangeAxis plot_axis, GeoScene& out) {
  if (vm.beam == nullptr || !vm.beam->has_running || vm.beam->running.dwells.empty()) return;
  const RunStatic& rs = *vm.rs;
  const RunningLook& run = vm.beam->running;
  const DwellAim& d = run.dwells.back();
  WedgeItem g;
  g.t_us = d.start_us;
  g.r_hat_m = d.r_hat_m;
  g.b_hat_rad = d.b_hat_rad;
  g.e_hat_rad = d.e_hat_rad;
  g.gate_half_m = rs.radar.gate_half_m;
  g.running = true;
  g.alpha = display::WedgeAlpha{0.25, 1.0};
  g.kind = run.job.kind;
  g.color = display::kind_color(run.job.kind);
  g.track = run.job.track;
  g.has_width = bw.ok();
  g.geo = display::wedge_geometry(g.r_hat_m, g.b_hat_rad, g.e_hat_rad, g.gate_half_m, bw, rs.radar.alpha_f_rad,
                                  plot_axis);
  g.footprint = display::beam_footprint(g.b_hat_rad, g.e_hat_rad, rs.radar.e_b_rad, bw);
  out.gate = g;
}

// LOOK rows of the trail window [t - trail_us, t] (by t_term), grouped by track; each group keeps record order.
std::vector<LookRef> trail_rows(const ViewModel& vm, Time t, Time trail_us, bool want_trail) {
  std::vector<LookRef> refs;
  if (vm.stores == nullptr) return refs;
  const RecordStore& looks = (*vm.stores)[Ring::LOOK];
  const Time t0 = t - std::max<Time>(trail_us, 0);
  const std::size_t lo = lower_bound_time(looks, t0);
  const std::size_t hi = upper_bound_time(looks, t);
  refs.reserve(hi > lo ? hi - lo : 0);
  for (std::size_t i = lo; i < hi; ++i) {
    const Cell* r = looks.row(i);
    const std::optional<std::int64_t> id = int_cell(r, col::kLookTrack);
    if (!id || *id <= 0) continue;  // search looks have no track
    LookRef ref;
    ref.id = static_cast<TrackId>(*id);
    ref.row = i;
    if (want_trail) {
      const std::optional<std::int64_t> tp = int_cell(r, col::kLookPost);
      if (tp && *tp >= t0 && *tp <= t) {
        if (const std::optional<Vec<3>> p = posterior_position(looks, i)) {
          ref.post = true;
          ref.p = *p;
        }
      }
    }
    refs.push_back(ref);
  }
  std::stable_sort(refs.begin(), refs.end(), [](const LookRef& a, const LookRef& b) { return a.id < b.id; });
  return refs;
}

void attach_looks(TrackMark& m, const std::vector<LookRef>& refs, GeoScreen s, PpiRangeAxis axis, double alpha_f,
                  bool want_trail) {
  const auto lo = std::lower_bound(refs.begin(), refs.end(), m.id,
                                   [](const LookRef& r, TrackId id) { return r.id < id; });
  auto hi = lo;
  while (hi != refs.end() && hi->id == m.id) ++hi;
  if (lo == hi) return;
  m.look_row = (hi - 1)->row;
  if (!want_trail) return;
  for (auto it = lo; it != hi; ++it) {
    if (!it->post) continue;
    if (const std::optional<Vec2d> q = project(s, axis, alpha_f, it->p)) m.trail.push_back(*q);
  }
}

void build_truth(const ViewModel& vm, const SceneOptions& opt, const GuiParams& g, PpiRangeAxis plot_axis,
                 GeoScene& out) {
  const RunStatic& rs = *vm.rs;
  const double af = rs.radar.alpha_f_rad;
  const Time t = out.t_disp_us;
  std::unordered_set<std::int64_t> lost;  // targets with a track flagged F1-lost
  for (const EvalTrackRow& e : vm.eval_tracks) {
    if (e.f1_lost) lost.insert(e.target_id);
  }
  for (std::size_t i = 0; i < vm.truth.size(); ++i) {
    const TruthRow& r = vm.truth[i];
    const std::optional<std::int64_t> id = int_cell(r.cells.data(), col::kTruthTarget);
    if (!id) continue;
    const std::optional<Vec<3>> p = display::truth_display_position(r.cells.data(), t, g.truth_extrapolate);
    if (!p) continue;
    const std::optional<Vec2d> q = project(opt.screen, plot_axis, af, *p);
    if (!q) continue;
    TruthMark m;
    m.target_id = *id;
    m.p_enu = *p;
    m.pos = *q;
    m.label = target_label(vm.rs, *id);
    m.row = i;
    m.selected = vm.selection != nullptr && vm.selection->has_target(*id);
    // F1 mark: the evaluator's state of the target (Algorithm 11.5, cause F1) or a bound track flagged F1-lost.
    m.f1_lost = (r.state == TargetEvalState::FAILED && token(vm.stores, r.cause) == "F1") || lost.contains(*id);
    out.truth.push_back(std::move(m));
  }
  if (layer_drawn(opt.layers, Layer::TRAIL, opt.screen, vm.truth_shown) && vm.stores != nullptr && !out.truth.empty()) {
    const RecordStore& tr = (*vm.stores)[Ring::TRUTH];
    const std::size_t lo = lower_bound_time(tr, t - std::max<Time>(g.ppi_trail_us, 0));
    const std::size_t hi = upper_bound_time(tr, t);
    for (std::size_t i = lo; i < hi; ++i) {
      const Cell* c = tr.row(i);
      const std::optional<std::int64_t> id = int_cell(c, col::kTruthTarget);
      if (!id) continue;
      const auto it = std::lower_bound(out.truth.begin(), out.truth.end(), *id,
                                       [](const TruthMark& m, std::int64_t v) { return m.target_id < v; });
      if (it == out.truth.end() || it->target_id != *id) continue;
      const std::optional<double> x = float_cell(c, col::kTruthPe);
      const std::optional<double> y = float_cell(c, col::kTruthPe + 1);
      const std::optional<double> z = float_cell(c, col::kTruthPe + 2);
      if (!x || !y || !z) continue;
      if (const std::optional<Vec2d> q = project(opt.screen, plot_axis, af, Vec<3>{{*x, *y, *z}})) {
        it->trail.push_back(*q);
      }
    }
  }
  // Track-truth correspondence lines (13.2.5 truth layer) between live track marks and truth marks.
  std::unordered_map<TrackId, const TrackMark*> live;
  for (const TrackMark& m : out.tracks) {
    if (!m.ended) live.emplace(m.id, &m);
  }
  for (const EvalTrackRow& e : vm.eval_tracks) {
    if (!e.has_target()) continue;
    const auto mark = live.find(e.id);
    const TrackMark* tm = mark != live.end() ? mark->second : nullptr;
    const auto gm = std::lower_bound(out.truth.begin(), out.truth.end(), e.target_id,
                                     [](const TruthMark& m, std::int64_t v) { return m.target_id < v; });
    if (tm == nullptr || gm == out.truth.end() || gm->target_id != e.target_id) continue;
    if (tm->selected) gm->selected_track = true;
    if (opt.layers.on(Layer::TRACK_LINK)) out.links.push_back(LinkLine{e.id, e.target_id, tm->pos, gm->pos});
  }
  out.truth_drawn = !out.truth.empty();
}

void build_detections(const ViewModel& vm, GeoScene& out) {
  if (vm.stores == nullptr) return;
  const RecordStore& det = (*vm.stores)[Ring::DET];
  const Time t = out.t_disp_us;
  // Include dwell starts in [t_disp - 5 s, t_disp].
  const std::size_t lo = lower_bound_time(det, t - kDetectionWindowUs);
  const std::size_t hi = upper_bound_time(det, t);
  for (std::size_t i = lo; i < hi; ++i) {
    const Cell* r = det.row(i);
    const std::optional<double> b = float_cell(r, col::kDetB);
    const std::optional<double> e = float_cell(r, col::kDetE);
    if (!b || !e || !std::isfinite(*b) || !std::isfinite(*e)) continue;
    DetMark m;
    const double range = float_cell(r, col::kDetRange).value_or(0.0);
    m.pos = display::cscope_point(sim::geo::Rbe{range, *b, *e});  // EQ-13-016 C-scope axes of the measured (B, E)
    m.sigma_b_deg = sim::geo::rad_to_deg(float_cell(r, col::kDetSigmaB).value_or(0.0));
    m.sigma_e_deg = sim::geo::rad_to_deg(float_cell(r, col::kDetSigmaE).value_or(0.0));
    // 13.2.6: shape and colour from the control-software columns task_kind and assoc only (never truth_*).
    m.filled = detection_filled(token(vm.stores, r[col::kDetAssoc]));
    m.search = token(vm.stores, r[col::kDetKind]) == "SEARCH";
    if (const std::optional<std::int64_t> a = int_cell(r, col::kDetAssocTrack); a && *a > 0) {
      m.assoc_track = static_cast<TrackId>(*a);
    }
    m.row = i;
    out.detections.push_back(m);
  }
}

std::optional<std::int64_t> waveform_id(const ViewModel& vm) {
  // Read the waveform ID from the newest dwell, then the running job, then the first unstarted job.
  if (vm.stores != nullptr) {
    const RecordStore& d = (*vm.stores)[Ring::DWELL];
    if (d.size() > 0) {
      if (const std::optional<std::int64_t> w = int_cell(d.row(d.size() - 1), col::kDwellWaveform)) return w;
    }
  }
  if (vm.beam != nullptr && vm.beam->has_running && vm.beam->running.job.waveform > 0) {
    return vm.beam->running.job.waveform;
  }
  if (!vm.unstarted.empty() && vm.unstarted.front().waveform > 0) return vm.unstarted.front().waveform;
  return std::nullopt;
}

}  // namespace

std::optional<Vec2d> project(GeoScreen s, PpiRangeAxis axis, double alpha_f_rad, const Vec<3>& p_enu_m) noexcept {
  if (!std::isfinite(p_enu_m.v[0]) || !std::isfinite(p_enu_m.v[1]) || !std::isfinite(p_enu_m.v[2])) {
    return std::nullopt;
  }
  if (s == GeoScreen::PPI) return display::ppi_plane(p_enu_m, axis, alpha_f_rad);
  const std::optional<sim::geo::Rbe> rbe = display::rbe_of(p_enu_m, alpha_f_rad);
  if (!rbe) return std::nullopt;
  return s == GeoScreen::B_SCOPE ? display::bscope_point(*rbe) : display::cscope_point(*rbe);
}

std::size_t lower_bound_time(const RecordStore& s, Time t) noexcept {
  std::size_t lo = 0;
  std::size_t hi = s.size();
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    if (row_time(s, mid) < t) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

std::size_t upper_bound_time(const RecordStore& s, Time t) noexcept {
  std::size_t lo = 0;
  std::size_t hi = s.size();
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    if (row_time(s, mid) <= t) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

std::optional<std::size_t> newest_look_row(const RecordStore& looks, TrackId id, Time t, bool with_posterior,
                                           std::size_t max_scan) noexcept {
  std::size_t i = upper_bound_time(looks, t);
  for (std::size_t n = 0; i > 0 && n < max_scan; ++n) {
    --i;
    const Cell* r = looks.row(i);
    const std::optional<std::int64_t> tr = int_cell(r, col::kLookTrack);
    if (!tr || *tr != static_cast<std::int64_t>(id)) continue;
    if (with_posterior && !posterior_position(looks, i)) continue;
    return i;
  }
  return std::nullopt;
}

std::optional<JobKindCode> kind_from_token(std::string_view t) noexcept {
  if (t == "TRACK") return JobKindCode::TRACK;
  if (t == "INIT") return JobKindCode::INIT;
  if (t == "CONFIRM") return JobKindCode::CONFIRM;
  if (t == "SEARCH") return JobKindCode::SEARCH;
  return std::nullopt;
}

bool detection_filled(std::string_view assoc) noexcept {
  return assoc == "OWN" || assoc == "OPPORTUNISTIC";
}

void GeoScene::clear() {
  tracks_without_position = 0;
  t_disp_us = 0;
  gamma = 0.0;
  wedges.clear();
  gate.reset();
  tracks.clear();
  truth.clear();
  links.clear();
  detections.clear();
  waveform.reset();
  truth_drawn = false;
}

void build_scene(const ViewModel& vm, const SceneOptions& opt, const display::BeamwidthTables& bw, GeoScene& out) {
  out.clear();
  if (vm.rs == nullptr) return;
  const RunStatic& rs = *vm.rs;
  const GuiParams& g = vm.gui != nullptr ? *vm.gui : rs.gui;
  const double af = rs.radar.alpha_f_rad;
  const PpiRangeAxis plot_axis = opt.screen == GeoScreen::PPI ? opt.axis : PpiRangeAxis::SLANT;
  const auto drawn = [&](Layer l) { return layer_drawn(opt.layers, l, opt.screen, vm.truth_shown); };
  out.t_disp_us = std::max<Time>(vm.t_disp_us, 0);
  out.gamma = display::gamma_p(g.track_ellipse_prob);
  out.waveform = waveform_id(vm);
  const Time t = out.t_disp_us;

  if (drawn(Layer::WEDGES)) {
    build_wedges(vm, bw, g, plot_axis, out);
    if (!drawn(Layer::LATEST_LOOK) && !out.wedges.empty()) out.wedges.pop_back();
  }
  if (drawn(Layer::GATE)) build_gate(vm, bw, plot_axis, out);

  // Tracks: live rows at the display position (EQ-13-024), then the ended tracks of the fade window at their last
  // posterior position. A replay INIT track without posterior columns has NaN x_upd and is not drawn.
  const bool want_trail = drawn(Layer::TRAIL);
  const std::vector<LookRef> refs = trail_rows(vm, t, g.ppi_trail_us, want_trail);
  for (std::size_t i = 0; i < vm.tracks.size(); ++i) {
    const TrackRow& tr = vm.tracks[i];
    if (!std::isfinite(tr.x_upd[0])) {
      ++out.tracks_without_position;
      continue;
    }
    TrackMark m;
    m.id = tr.id;
    m.row = i;
    m.pred = display::predict_display(tr, t, g.track_predict);
    const std::optional<Vec2d> q = project(opt.screen, plot_axis, af, m.pred.p_d);
    if (!q) continue;
    m.pos = *q;
    m.glyph = display::track_glyph(tr.status, tr.init_phase, tr.consecutive_misses);
    m.label = display::track_label(tr.id, m.glyph, tr.consecutive_misses, {});
    m.selected = vm.selection != nullptr && vm.selection->has_track(tr.id);
    m.leader_end = leader_end(opt.screen, plot_axis, af, m.pred, g.ppi_vel_leader_s);
    m.ellipse = screen_ellipse(opt.screen, plot_axis, af, m.pred, out.gamma);
    attach_looks(m, refs, opt.screen, plot_axis, af, want_trail);
    out.tracks.push_back(std::move(m));
  }
  if (vm.stores != nullptr) {
    const RecordStore& looks = (*vm.stores)[Ring::LOOK];
    for (std::size_t i = 0; i < vm.ended.size(); ++i) {
      const EndedTrackRow& er = vm.ended[i];
      if (!drawn(Layer::TRACK_END) && !(vm.selection && vm.selection->has_track(er.id))) continue;
      if (er.t_us > t || t - er.t_us > g.track_ended_fade_us) continue;
      // The symbol sits at the row's last posterior position; the newest look row with posterior columns is the
      // read-out row (it may have left the capped store).
      if (!std::isfinite(er.p_last[0]) || !std::isfinite(er.p_last[1]) || !std::isfinite(er.p_last[2])) continue;
      const std::optional<Vec2d> q = project(opt.screen, plot_axis, af, Vec<3>{{er.p_last[0], er.p_last[1], er.p_last[2]}});
      if (!q) continue;
      TrackMark m;
      m.id = er.id;
      m.row = i;
      m.ended = true;
      m.scenario_end = token(vm.stores, er.reason) == "SCENARIO_END";
      m.pos = *q;
      m.glyph = display::TrackGlyph::ENDED;
      m.label = display::track_label(er.id, m.glyph, 0, token(vm.stores, er.reason));
      m.selected = vm.selection != nullptr && vm.selection->has_track(er.id);
      if (const std::optional<std::size_t> row = newest_look_row(looks, er.id, t, true)) m.look_row = *row;
      if (want_trail) {
        TrackMark trail_only;
        trail_only.id = er.id;
        attach_looks(trail_only, refs, opt.screen, plot_axis, af, true);
        m.trail = std::move(trail_only.trail);
      }
      out.tracks.push_back(std::move(m));
    }
    const auto first_ended =
        std::find_if(out.tracks.begin(), out.tracks.end(), [](const TrackMark& m) { return m.ended; });
    std::stable_sort(first_ended, out.tracks.end(), [](const TrackMark& a, const TrackMark& b) { return a.id < b.id; });
  }

  if (drawn(Layer::TRUTH)) build_truth(vm, opt, g, plot_axis, out);
  if (drawn(Layer::DETECTIONS)) build_detections(vm, out);
}

}  // namespace sim::gui::geoview
