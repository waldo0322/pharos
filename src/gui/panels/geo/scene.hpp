// SPDX-License-Identifier: MIT
// What the geographic screens draw (CH13 13.2.5, 13.2.6), built from the view model alone and without a window: the
// beam wedges (or C-scope footprints) and the gate, track marks with leader, ellipse and trail,
// truth marks with their trails, track-truth links and F1 marks (analyst view), and the C-scope detections. Every
// position is in the data coordinates of its screen: the PPI plane in m (EQ-13-014), the B-scope in (B deg, slant
// range km) and the C-scope in (B deg, E deg) (EQ-13-016). The screens map them to pixels, the PPI by EQ-13-015 and
// the scopes through ImPlot's axis transform. Coordinates, prediction and ellipses come from gui/display, which calls
// src/core/geo (REQ-GUI-026). Truth elements are built only in the analyst view (13.3.2, REQ-GUI-022).
//
// Record stores keep rows in record order, in which the time column of each ring (kRingTimeColumn) never decreases;
// time windows are found by binary search. Replay stores hold the whole run, so every query is bounded by t_disp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/display/colors.hpp"
#include "gui/display/coords.hpp"
#include "gui/display/predict.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/display/symbol_style.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/geo/layers.hpp"

namespace sim::gui::geoview {

using display::Vec2d;

inline constexpr std::size_t kNoRow = static_cast<std::size_t>(-1);
inline constexpr Time kDetectionWindowUs = 5'000'000;  // 13.5.2: detections of the last 5 s of simulation time
// Rows a backward search for the newest LOOK row of one track reads at most (hover read-out, ended tracks).
inline constexpr std::size_t kMaxLookScan = 65536;

// Columns the screens read (CH12 schemas, by name).
namespace col {
inline constexpr int kDwellStart = display::column_index(Ring::DWELL, "start_us");
inline constexpr int kDwellKind = display::column_index(Ring::DWELL, "task_kind");
inline constexpr int kDwellTrack = display::column_index(Ring::DWELL, "track_id");
inline constexpr int kDwellWaveform = display::column_index(Ring::DWELL, "waveform");
inline constexpr int kDwellGateHalf = display::column_index(Ring::DWELL, "gate_half_m");
inline constexpr int kLookTrack = display::column_index(Ring::LOOK, "track_id");
inline constexpr int kLookPost = display::column_index(Ring::LOOK, "t_post_us");
inline constexpr int kLookXe = display::column_index(Ring::LOOK, "x_e_m");
inline constexpr int kLookXn = display::column_index(Ring::LOOK, "x_n_m");
inline constexpr int kLookXu = display::column_index(Ring::LOOK, "x_u_m");
inline constexpr int kDetId = display::column_index(Ring::DET, "det_id");
inline constexpr int kDetKind = display::column_index(Ring::DET, "task_kind");
inline constexpr int kDetRange = display::column_index(Ring::DET, "range_m");
inline constexpr int kDetE = display::column_index(Ring::DET, "e_rad");
inline constexpr int kDetB = display::column_index(Ring::DET, "b_rad");
inline constexpr int kDetSigmaE = display::column_index(Ring::DET, "sigma_e_rad");
inline constexpr int kDetSigmaB = display::column_index(Ring::DET, "sigma_b_rad");
inline constexpr int kDetAssoc = display::column_index(Ring::DET, "assoc");
inline constexpr int kDetAssocTrack = display::column_index(Ring::DET, "assoc_track_id");
inline constexpr int kTruthTime = display::column_index(Ring::TRUTH, "t_us");
inline constexpr int kTruthTarget = display::column_index(Ring::TRUTH, "target_id");
inline constexpr int kTruthPe = display::column_index(Ring::TRUTH, "p_e_m");
static_assert(kDwellStart >= 0 && kDwellKind >= 0 && kDwellTrack >= 0 && kDwellWaveform >= 0 && kDwellGateHalf >= 0);
static_assert(kLookTrack >= 0 && kLookPost >= 0 && kLookXe >= 0 && kLookXn == kLookXe + 1 && kLookXu == kLookXe + 2);
static_assert(kDetId >= 0 && kDetKind >= 0 && kDetRange >= 0 && kDetE >= 0 && kDetB >= 0 && kDetSigmaE >= 0 &&
              kDetSigmaB >= 0 && kDetAssoc >= 0 && kDetAssocTrack >= 0);
static_assert(kTruthTime >= 0 && kTruthTarget >= 0 && kTruthPe >= 0);
}  // namespace col

// EQ-13-014 (PPI) and EQ-13-016 (scopes): data coordinates of an ENU position on screen s, or nullopt when the point
// cannot be drawn (outside the domain of EQ-04-009, or not finite). axis matters on the PPI only.
std::optional<Vec2d> project(GeoScreen s, PpiRangeAxis axis, double alpha_f_rad, const Vec<3>& p_enu_m) noexcept;

// First row whose ring time column is >= t (lower) or > t (upper).
std::size_t lower_bound_time(const RecordStore& s, Time t) noexcept;
std::size_t upper_bound_time(const RecordStore& s, Time t) noexcept;

// Newest LOOK row of track id with t_term_us <= t; with_posterior: only a row with filled posterior columns.
// Reads at most max_scan rows backwards.
std::optional<std::size_t> newest_look_row(const RecordStore& looks, TrackId id, Time t, bool with_posterior,
                                           std::size_t max_scan = kMaxLookScan) noexcept;

// CH12 task_kind token -> job kind; nullopt for an unknown token (or "?" before the string arrived).
std::optional<JobKindCode> kind_from_token(std::string_view token) noexcept;
// 13.2.6: the detection symbol comes from the control-software columns only. A detection
// the tracker used (assoc OWN, OPPORTUNISTIC) is a filled dot, one it did not (NONE, CONSUMED) an outline.
bool detection_filled(std::string_view assoc) noexcept;

struct TrackMark {
  TrackId id = 0;
  display::TrackGlyph glyph = display::TrackGlyph::CONFIRMED;
  std::string label;                       // 13.4.2 label column
  Vec2d pos;                               // f(p_d) on this screen (live) or the last posterior position (ended)
  bool selected = false;
  bool ended = false;
  bool scenario_end = false;
  std::size_t row = kNoRow;                // index in vm.tracks (live) or vm.ended (ended)
  std::size_t look_row = kNoRow;           // newest LOOK row with t_term <= t_disp found in the trail window
  display::DisplayPrediction pred;         // EQ-13-024 (live tracks)
  std::optional<Vec2d> leader_end;         // f(p_d + v T), T = GuiParams::ppi_vel_leader_s
  std::optional<display::Ellipse> ellipse; // EQ-13-025 - 027, 030 on this screen
  std::vector<Vec2d> trail;                // posterior positions in the trail window, oldest first
};

struct TruthMark {
  std::int64_t target_id = 0;
  Vec<3> p_enu{};                          // EQ-13-028 display position
  Vec2d pos;
  std::string label;                       // TargetId
  bool f1_lost = false;
  bool selected = false;
  bool selected_track = false;
  std::size_t row = kNoRow;                // index in vm.truth
  std::vector<Vec2d> trail;                // TRUTH records in the trail window, oldest first
};

struct LinkLine {                          // track-truth correspondence (analyst view)
  TrackId track = 0;
  std::int64_t target = 0;
  Vec2d a;                                 // the track mark
  Vec2d b;                                 // the truth mark
};

struct WedgeItem {
  Time t_us = 0;                           // dwell start
  double r_hat_m = 0.0, b_hat_rad = 0.0, e_hat_rad = 0.0, gate_half_m = 0.0;
  bool running = false;                    // a started dwell of the running look
  std::size_t order = 0;                   // i of the 13.4.2 opacity rule, 0 = newest
  display::WedgeAlpha alpha;
  std::optional<JobKindCode> kind;         // nullopt when neither the record nor the running look names it
  display::Color color = display::Color::GREY_60;  // job-kind colour (GREY_60 for an unknown kind)
  bool has_width = false;                  // the beamwidth tables are present (else: aim line only)
  display::WedgeGeometry geo;              // EQ-13-017; PPI: plot axis of the screen, scopes: SLANT
  display::Footprint footprint;            // EQ-13-017 footprint (C-scope)
  std::size_t dwell_row = kNoRow;          // the DWELL record of this dwell
  Time dwell_us = 0;                       // length of the dwell; 0: unknown
  TrackId track = 0;                       // the dwell's track (0 for search)
  bool selected = false;
};

struct DetMark {
  Vec2d pos;                               // (B, E) deg of the measurement
  double sigma_b_deg = 0.0, sigma_e_deg = 0.0;
  bool filled = false;
  bool search = false;                     // task_kind SEARCH: letter S beside the dot
  std::size_t row = kNoRow;                // DET record
  TrackId assoc_track = 0;
  bool selected = false;
};

struct SceneOptions {
  GeoScreen screen = GeoScreen::PPI;
  PpiRangeAxis axis = PpiRangeAxis::SLANT;  // PPI range axis; the scopes always use slant range
  LayerSet layers = LayerSet::defaults(GeoScreen::PPI);
};

struct GeoScene {
  std::size_t tracks_without_position = 0;
  Time t_disp_us = 0;                      // max(0, vm.t_disp_us)
  double gamma = 0.0;                      // gamma_P of GuiParams::track_ellipse_prob
  std::vector<WedgeItem> wedges;           // oldest first (drawing order)
  std::optional<WedgeItem> gate;           // latest started dwell of the running look
  std::vector<TrackMark> tracks;           // live tracks by TrackId, then ended tracks by TrackId
  std::vector<TruthMark> truth;            // TargetId ascending; empty in the operator view
  std::vector<LinkLine> links;
  std::vector<DetMark> detections;         // record order
  std::optional<std::int64_t> waveform;    // radar.waveform.id for the receive-window labels
  bool truth_drawn = false;                // a truth element is in the scene (TRUTH badge, 13.3.2)
  void clear();
};

// Builds the scene of one screen for the frame. bw: the run's two-way beamwidth tables (BeamwidthTables::ok() false
// draws aim lines). The scene's vectors keep their capacity from frame to frame.
void build_scene(const ViewModel& vm, const SceneOptions& opt, const display::BeamwidthTables& bw, GeoScene& out);

}  // namespace sim::gui::geoview
