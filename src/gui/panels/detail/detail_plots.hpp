// SPDX-License-Identifier: MIT
// The eleven time plots of the TARGET-DETAIL screen (CH13 13.2.11) as data: which record columns feed each plot and
// series, the operator / analyst split, the single-sample 95 % chi-square interval lines, the series colours and the
// rule that keeps truth columns of looks.csv out of the operator view (13.3.2, REQ-GUI-022). Headless: no Dear ImGui.
//
// Sources: looks.csv (LOOK ring, CH12 12.5.2) for ten plots and dwells.csv truth rows (DWELL_TRUTH ring, CH12 12.4.1)
// for the target-bin observed statistic. Every plot shares one time axis in seconds of simulation time.
// SPEC-GAP: 13.2.11 says only that the axis is simulation time. A looks.csv value is drawn at its row time t_term_us
// (DONE: = end_us = f_j, the moment the look's values exist); a dwells.csv value at its dwell start start_us. These are
// the time columns of the two rings (kRingTimeColumn), so the points of one row line up across the plots.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "gui/display/colors.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/truth_filter.hpp"

namespace sim::gui::detail {

// The rows of the 13.2.11 table, in table order.
enum class PlotId : std::uint8_t {
  DET_STAT,   // look detection statistic (operator)
  TRUTH_OBS,  // target-bin observed statistic, detections and misses (analyst)
  NIS,        // filter consistency (operator)
  NEES,       // NEES (analyst)
  EXISTENCE,  // existence probability and P_D estimate (operator)
  MISSES,     // consecutive misses (operator)
  REVISIT,    // revisit: interval, relative deadline, lateness (operator)
  RESOURCES,  // k per look and look length (operator)
  AIM_ERROR,  // pointing error (analyst)
  EST_ERROR,  // estimation error (analyst)
  MANEUVER    // truth manoeuvre (analyst)
};
inline constexpr std::size_t kPlotCount = 11;

enum class SeriesId : std::uint8_t {
  DWELL_STAT, NCI_STAT, THRESHOLD, MISS,  // DET_STAT
  OBS_DET, OBS_NODET,                     // TRUTH_OBS
  NIS,                                    // NIS
  NEES3, NEES6,                           // NEES
  P_EXIST, PD_HAT,                        // EXISTENCE
  CONS_MISS,                              // MISSES
  INTERVAL, REL_DEADLINE, LATENESS,       // REVISIT
  K, LOOK_LEN,                            // RESOURCES
  AIM_B, AIM_E, AIM_R,                    // AIM_ERROR
  EST_POS, EST_VEL,                       // EST_ERROR
  TRUTH_A, MAN0, MAN1, MAN2, MAN3         // MANEUVER
};
inline constexpr std::size_t kSeriesCount = 27;

enum class YAxis : std::uint8_t { Y1, Y2 };

enum class SeriesStyle : std::uint8_t {
  SCATTER,         // filled markers
  SCATTER_HOLLOW,  // outline markers (no fill)
  LINE,            // line with small markers
  STAIRS,          // step line: the value holds until the next row
  MISS_MARK        // VERMILLION cross on the threshold line
};

enum class Transform : std::uint8_t {
  NONE,
  DB,  // 10 log10 of a linear power ratio (13.4.4 detection statistic), floor -100 dB as EQ-13-022
  MS   // integer us shown in ms (13.4.4 durations)
};

enum class MarkerShape : std::uint8_t { CIRCLE, SQUARE, DIAMOND, UP, DOWN, CROSS };

inline constexpr std::size_t kMaxValueColumns = 7;

struct SeriesDef {
  SeriesId id;
  PlotId plot;
  std::string_view token;      // fixed English series name (record-token style), used in item IDs
  std::string_view label_key;  // legend text (string table)
  Ring ring;                   // LOOK or DWELL_TRUTH
  int copy_column;             // the cell Ctrl+C copies for a point; -1: derived value (look length)
  std::array<int, kMaxValueColumns> value_columns;  // record columns behind the series ("copy data"), -1 terminated
  Transform transform;
  YAxis axis;
  SeriesStyle style;
  MarkerShape marker;
  int color_slot;              // palette slot in a single-track window; -1: reference colour
};

struct PlotDef {
  PlotId id;
  std::string_view token;      // fixed English plot name, used in IDs
  std::string_view title_key;  // plot title (string table)
  bool analyst;                // 13.2.11 "View" column: true = analyst view only (truth display on)
  Ring ring;
  std::string_view y1_unit;    // unit symbols are never translated (13.5.3)
  std::string_view y1_key;     // or a translated axis word for a dimensionless quantity ("" = none)
  std::string_view y2_unit;    // "" = no second axis
};

const PlotDef& plot_def(PlotId p) noexcept;
const SeriesDef& series_def(SeriesId s) noexcept;
std::span<const SeriesDef> plot_series(PlotId p) noexcept;  // the series of one plot, in drawing order
std::span<const PlotDef> all_plots() noexcept;              // the eleven plots in table order

// The plots a window shows: the six operator plots, or all eleven in the analyst view (13.2.11 "View").
std::span<const PlotId> plots_for_view(bool truth_shown) noexcept;

// Record columns of the plot in the order of the 13.2.11 "Source columns" column (looks.csv or dwells.csv names).
std::span<const int> plot_columns(PlotId p) noexcept;

// ---- record columns (0-based cell indices of the ring elements) ------------------------------------------------
namespace look_col {
using display::column_index;
inline constexpr int kJob = column_index(Ring::LOOK, "job_id");
inline constexpr int kTrack = column_index(Ring::LOOK, "track_id");
inline constexpr int kState = column_index(Ring::LOOK, "job_state");
inline constexpr int kStart = column_index(Ring::LOOK, "start_us");
inline constexpr int kEnd = column_index(Ring::LOOK, "end_us");
inline constexpr int kTerm = column_index(Ring::LOOK, "t_term_us");
inline constexpr int kLateness = column_index(Ring::LOOK, "lateness_us");
inline constexpr int kInterval = column_index(Ring::LOOK, "interval_us");
inline constexpr int kRelDeadline = column_index(Ring::LOOK, "rel_deadline_us");
inline constexpr int kK = column_index(Ring::LOOK, "k");
inline constexpr int kCombine = column_index(Ring::LOOK, "combine");
inline constexpr int kThreshold = column_index(Ring::LOOK, "threshold_lin");
inline constexpr int kDetected = column_index(Ring::LOOK, "detected");
inline constexpr int kY0 = column_index(Ring::LOOK, "y0_lin");  // y0_lin .. y5_lin are consecutive
inline constexpr int kSnr = column_index(Ring::LOOK, "snr_lin");
inline constexpr int kNis = column_index(Ring::LOOK, "nis");
inline constexpr int kNisDim = column_index(Ring::LOOK, "nis_dim");
inline constexpr int kPExist = column_index(Ring::LOOK, "p_exist");
inline constexpr int kPdHat = column_index(Ring::LOOK, "pd_hat_used");
inline constexpr int kConsMiss = column_index(Ring::LOOK, "cons_miss");
inline constexpr int kTruthTarget = column_index(Ring::LOOK, "truth_target_id");
inline constexpr int kAimErrR = column_index(Ring::LOOK, "aim_err_r_m");
inline constexpr int kAimErrBbw = column_index(Ring::LOOK, "aim_err_b_bw");
inline constexpr int kAimErrEbw = column_index(Ring::LOOK, "aim_err_e_bw");
inline constexpr int kTruthA = column_index(Ring::LOOK, "truth_a_mps2");
inline constexpr int kEstPos = column_index(Ring::LOOK, "est_err_pos_m");
inline constexpr int kEstVel = column_index(Ring::LOOK, "est_err_vel_mps");
inline constexpr int kNees3 = column_index(Ring::LOOK, "nees3");
inline constexpr int kNees6 = column_index(Ring::LOOK, "nees6");
inline constexpr int kMan0 = column_index(Ring::LOOK, "man0");  // man0 .. man3 are consecutive
// looks.csv 98-125 (truth_target_id .. man3): binding, truth, pointing and estimation errors, NEES, F1 and manoeuvre
// marks. They come from the truth and the evaluator, so the operator view never shows them (13.3.2).
inline constexpr int kFirstTruth = kTruthTarget;
}  // namespace look_col

namespace dwell_col {
using display::column_index;
inline constexpr int kStart = column_index(Ring::DWELL_TRUTH, "start_us");
inline constexpr int kIdx = column_index(Ring::DWELL_TRUTH, "idx");
inline constexpr int kTrack = column_index(Ring::DWELL_TRUTH, "track_id");
inline constexpr int kJob = column_index(Ring::DWELL_TRUTH, "job_id");
inline constexpr int kTruthTarget = column_index(Ring::DWELL_TRUTH, "truth_target_id");
inline constexpr int kTruthBound = column_index(Ring::DWELL_TRUTH, "truth_bound");
inline constexpr int kObsSnr = column_index(Ring::DWELL_TRUTH, "truth_obs_snr_lin");
inline constexpr int kBinDet = column_index(Ring::DWELL_TRUTH, "truth_bin_det");
}  // namespace dwell_col

// Which cells the operator view may show: column_shown() of gui/model/truth_filter.hpp (every DWELL_TRUTH cell, the
// looks.csv columns from truth_target_id on, every truth_* column).

// ---- chi-square interval lines ----------------------------------------------------------------------------------
// Single-sample 95 % interval [Q(0.025), Q(0.975)] of the chi-square distribution with dof degrees of freedom
// (13.2.11: NIS of dimension nis_dim, NEES of dimension 3 and 6). The values are scipy.stats.chi2.ppf as
// tv_gui_misc.py computes them, kept at full binary64 precision.
struct Chi2Interval {
  int dof;
  double lo;
  double hi;
};
// The degrees of freedom 13.2.11 lists: 1, 2, 3 (NIS) and 3, 6 (NEES). Any other dof has no line.
// SPEC-GAP: a measurement dimension outside 1-3 has no interval in the table; such NIS points get no lines.
std::optional<Chi2Interval> chi2_interval95(int dof) noexcept;
std::span<const Chi2Interval> chi2_intervals95() noexcept;

// ---- values -----------------------------------------------------------------------------------------------------
// The plotted value of a record value under a transform. DB: 10 log10 y for y > 1e-10, else -100 (the floor of
// EQ-13-022); MS: x / 1000.
double transformed(double x, Transform t) noexcept;

// ---- colours (13.4.3) -----------------------------------------------------------------------------------------------
// Series colours by palette slot (cycled). DARK: the symbol colours that also allow text, most distinct first; LIGHT:
// the line colours of rule 2 except VERMILLION, which marks misses.
display::Color series_color(int slot, Theme t) noexcept;
std::size_t palette_size(Theme t) noexcept;
// Reference lines (threshold, chi-square interval, tau_del, manoeuvre thresholds).
display::Color reference_color(Theme t) noexcept;
inline constexpr display::Color kMissColor = display::Color::VERMILLION;

}  // namespace sim::gui::detail
