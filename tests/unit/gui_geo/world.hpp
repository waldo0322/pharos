// SPDX-License-Identifier: MIT
// A hand-built view model for the geographic screens: run constants, record stores with DWELL, LOOK, DET and TRUTH
// rows, state tables, the beam and the wedge list, so that scene, read-out and picking rules can be checked without
// an engine and without a window. The visual harness uses it to add what the fake run source does not publish.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/view_model.hpp"

namespace geo_test {

using sim::Time;
using sim::TrackId;
using sim::Vec;

// The string table of a record store, filled one token at a time (13.3b.6 increments with no gap).
sim::gui::Cell intern(sim::gui::RecordStores& stores, std::string_view s);

// Ring rows with every cell empty (13.1.4 markers by column format), then the columns the screens read.
std::vector<sim::gui::Cell> empty_row(sim::gui::Ring r);

struct World {
  World();

  sim::gui::RunStatic rs;
  sim::gui::RecordStores stores;
  sim::gui::DisplayState ds;
  std::vector<sim::gui::TrackRow> tracks;
  std::vector<sim::gui::EndedTrackRow> ended;
  std::vector<sim::gui::EvalTrackRow> eval;
  std::vector<sim::gui::TruthRow> truth;
  std::vector<sim::gui::JobRow> unstarted;
  sim::gui::BeamSnapshot beam;
  std::vector<sim::gui::Wedge> wedges;

  sim::gui::Cell token(std::string_view s) { return intern(stores, s); }

  void add_dwell(Time start, std::string_view kind, TrackId track, double r_hat_m, double b_hat_rad, double e_hat_rad,
                 double gate_half_m = 775.0, std::int64_t waveform = 8);
  void add_look(TrackId id, Time t_term, Time t_post, const Vec<3>& p, bool posterior = true);
  void add_det(Time start, double b_rad, double e_rad, double sigma_b_rad, double sigma_e_rad, std::string_view assoc,
               std::string_view kind, TrackId assoc_track, bool truth_false_alarm = false);
  void add_truth_record(Time t, std::int64_t target, const Vec<3>& p);
  sim::gui::TrackRow& add_track(TrackId id, sim::TrackStatus status, sim::gui::InitPhase phase, const Vec<3>& p,
                                const Vec<3>& v, Time t_post, std::int32_t misses = 0);
  sim::gui::TruthRow& add_truth(std::int64_t id, Time t, const Vec<3>& p, const Vec<3>& v);
  void set_running(sim::gui::JobKindCode kind, TrackId track, Time start, double r_hat_m, double b_hat_rad,
                   double e_hat_rad);

  // The view model at t_disp (spans into this world).
  sim::gui::ViewModel view(Time t_disp_us) const;

 private:
  std::uint64_t seq_[sim::gui::kRingCount] = {};
  void append(sim::gui::Ring r, const std::vector<sim::gui::Cell>& row);
};

// A two-way beamwidth table of 601 nodes (CH06 6.4.5 layout). With the radar unit: the BLAIR-PI table of TV-RAD-008;
// without it: theta(x) = theta_0 / (1 - |x|) capped, a stand-in with the same broadening shape.
std::array<double, 601> beamwidth_table();
bool beamwidth_is_blair() noexcept;

}  // namespace geo_test
