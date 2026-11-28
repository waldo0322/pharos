// SPDX-License-Identifier: MIT
#include "gui/panels/detail/detail_plots.hpp"

#include <cmath>

#include "gui/model/strings.hpp"

namespace sim::gui::detail {

namespace {

using display::Color;
namespace lc = look_col;
namespace dc = dwell_col;

constexpr int kNone = -1;
constexpr std::array<int, kMaxValueColumns> cols(int a, int b = kNone, int c = kNone, int d = kNone, int e = kNone,
                                                 int f = kNone, int g = kNone) {
  return {a, b, c, d, e, f, g};
}

// Indexed by SeriesId. Labels are string-table keys (K marks them for the build-time key check).
constexpr std::array<SeriesDef, kSeriesCount> kSeries{{
    {SeriesId::DWELL_STAT, PlotId::DET_STAT, "dwell_stat_db", K("detail.series.dwell_stat"), Ring::LOOK, lc::kY0,
     cols(lc::kY0, lc::kY0 + 1, lc::kY0 + 2, lc::kY0 + 3, lc::kY0 + 4, lc::kY0 + 5, lc::kCombine), Transform::DB,
     YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::CIRCLE, 0},
    {SeriesId::NCI_STAT, PlotId::DET_STAT, "nci_stat_db", K("detail.series.nci_stat"), Ring::LOOK, lc::kSnr,
     cols(lc::kSnr, lc::kCombine), Transform::DB, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::SQUARE, 1},
    {SeriesId::THRESHOLD, PlotId::DET_STAT, "threshold_db", K("detail.series.threshold"), Ring::LOOK, lc::kThreshold,
     cols(lc::kThreshold), Transform::DB, YAxis::Y1, SeriesStyle::STAIRS, MarkerShape::CIRCLE, kNone},
    {SeriesId::MISS, PlotId::DET_STAT, "miss", K("detail.series.miss"), Ring::LOOK, lc::kThreshold,
     cols(lc::kThreshold, lc::kDetected), Transform::DB, YAxis::Y1, SeriesStyle::MISS_MARK, MarkerShape::CROSS, kNone},
    {SeriesId::OBS_DET, PlotId::TRUTH_OBS, "obs_det_db", K("detail.series.obs_det"), Ring::DWELL_TRUTH, dc::kObsSnr,
     cols(dc::kObsSnr, dc::kBinDet), Transform::DB, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::CIRCLE, 0},
    {SeriesId::OBS_NODET, PlotId::TRUTH_OBS, "obs_nodet_db", K("detail.series.obs_nodet"), Ring::DWELL_TRUTH,
     dc::kObsSnr, cols(dc::kObsSnr, dc::kBinDet), Transform::DB, YAxis::Y1, SeriesStyle::SCATTER_HOLLOW,
     MarkerShape::CIRCLE, 1},
    {SeriesId::NIS, PlotId::NIS, "nis", K("detail.series.nis"), Ring::LOOK, lc::kNis, cols(lc::kNis, lc::kNisDim),
     Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::CIRCLE, 0},
    {SeriesId::NEES3, PlotId::NEES, "nees3", K("detail.series.nees3"), Ring::LOOK, lc::kNees3, cols(lc::kNees3),
     Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::CIRCLE, 0},
    {SeriesId::NEES6, PlotId::NEES, "nees6", K("detail.series.nees6"), Ring::LOOK, lc::kNees6, cols(lc::kNees6),
     Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::SQUARE, 1},
    {SeriesId::P_EXIST, PlotId::EXISTENCE, "p_exist", K("detail.series.p_exist"), Ring::LOOK, lc::kPExist,
     cols(lc::kPExist), Transform::NONE, YAxis::Y1, SeriesStyle::LINE, MarkerShape::CIRCLE, 0},
    {SeriesId::PD_HAT, PlotId::EXISTENCE, "pd_hat", K("detail.series.pd_hat"), Ring::LOOK, lc::kPdHat,
     cols(lc::kPdHat), Transform::NONE, YAxis::Y1, SeriesStyle::LINE, MarkerShape::SQUARE, 1},
    {SeriesId::CONS_MISS, PlotId::MISSES, "cons_miss", K("detail.series.cons_miss"), Ring::LOOK, lc::kConsMiss,
     cols(lc::kConsMiss), Transform::NONE, YAxis::Y1, SeriesStyle::STAIRS, MarkerShape::CIRCLE, 0},
    {SeriesId::INTERVAL, PlotId::REVISIT, "interval_ms", K("detail.series.interval"), Ring::LOOK, lc::kInterval,
     cols(lc::kInterval), Transform::MS, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::CIRCLE, 0},
    {SeriesId::REL_DEADLINE, PlotId::REVISIT, "rel_deadline_ms", K("detail.series.rel_deadline"), Ring::LOOK,
     lc::kRelDeadline, cols(lc::kRelDeadline), Transform::MS, YAxis::Y1, SeriesStyle::STAIRS, MarkerShape::CIRCLE, 1},
    {SeriesId::LATENESS, PlotId::REVISIT, "lateness_ms", K("detail.series.lateness"), Ring::LOOK, lc::kLateness,
     cols(lc::kLateness), Transform::MS, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::DIAMOND, 2},
    {SeriesId::K, PlotId::RESOURCES, "k", K("detail.series.k"), Ring::LOOK, lc::kK, cols(lc::kK), Transform::NONE,
     YAxis::Y1, SeriesStyle::STAIRS, MarkerShape::CIRCLE, 0},
    {SeriesId::LOOK_LEN, PlotId::RESOURCES, "look_len_ms", K("detail.series.look_len"), Ring::LOOK, kNone,
     cols(lc::kStart, lc::kEnd), Transform::MS, YAxis::Y2, SeriesStyle::SCATTER, MarkerShape::SQUARE, 1},
    {SeriesId::AIM_B, PlotId::AIM_ERROR, "aim_b_bw", K("detail.series.aim_b"), Ring::LOOK, lc::kAimErrBbw,
     cols(lc::kAimErrBbw), Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::CIRCLE, 0},
    {SeriesId::AIM_E, PlotId::AIM_ERROR, "aim_e_bw", K("detail.series.aim_e"), Ring::LOOK, lc::kAimErrEbw,
     cols(lc::kAimErrEbw), Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER, MarkerShape::SQUARE, 1},
    {SeriesId::AIM_R, PlotId::AIM_ERROR, "aim_r_m", K("detail.series.aim_r"), Ring::LOOK, lc::kAimErrR,
     cols(lc::kAimErrR), Transform::NONE, YAxis::Y2, SeriesStyle::SCATTER, MarkerShape::DIAMOND, 2},
    {SeriesId::EST_POS, PlotId::EST_ERROR, "est_pos_m", K("detail.series.est_pos"), Ring::LOOK, lc::kEstPos,
     cols(lc::kEstPos), Transform::NONE, YAxis::Y1, SeriesStyle::LINE, MarkerShape::CIRCLE, 0},
    {SeriesId::EST_VEL, PlotId::EST_ERROR, "est_vel_mps", K("detail.series.est_vel"), Ring::LOOK, lc::kEstVel,
     cols(lc::kEstVel), Transform::NONE, YAxis::Y2, SeriesStyle::LINE, MarkerShape::SQUARE, 1},
    {SeriesId::TRUTH_A, PlotId::MANEUVER, "truth_a_mps2", K("detail.series.truth_a"), Ring::LOOK, lc::kTruthA,
     cols(lc::kTruthA), Transform::NONE, YAxis::Y1, SeriesStyle::LINE, MarkerShape::CIRCLE, 0},
    {SeriesId::MAN0, PlotId::MANEUVER, "man0", K("detail.series.man0"), Ring::LOOK, lc::kMan0, cols(lc::kMan0),
     Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER_HOLLOW, MarkerShape::UP, 1},
    {SeriesId::MAN1, PlotId::MANEUVER, "man1", K("detail.series.man1"), Ring::LOOK, lc::kMan0 + 1,
     cols(lc::kMan0 + 1), Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER_HOLLOW, MarkerShape::DOWN, 2},
    {SeriesId::MAN2, PlotId::MANEUVER, "man2", K("detail.series.man2"), Ring::LOOK, lc::kMan0 + 2,
     cols(lc::kMan0 + 2), Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER_HOLLOW, MarkerShape::DIAMOND, 3},
    {SeriesId::MAN3, PlotId::MANEUVER, "man3", K("detail.series.man3"), Ring::LOOK, lc::kMan0 + 3,
     cols(lc::kMan0 + 3), Transform::NONE, YAxis::Y1, SeriesStyle::SCATTER_HOLLOW, MarkerShape::SQUARE, 4},
}};

constexpr std::array<PlotDef, kPlotCount> kPlots{{
    {PlotId::DET_STAT, "det_stat", K("detail.plot.det_stat"), false, Ring::LOOK, "dB", "", ""},
    {PlotId::TRUTH_OBS, "truth_obs", K("detail.plot.truth_obs"), true, Ring::DWELL_TRUTH, "dB", "", ""},
    {PlotId::NIS, "nis", K("detail.plot.nis"), false, Ring::LOOK, "", K("detail.axis.nis"), ""},
    {PlotId::NEES, "nees", K("detail.plot.nees"), true, Ring::LOOK, "", K("detail.axis.nees"), ""},
    {PlotId::EXISTENCE, "existence", K("detail.plot.existence"), false, Ring::LOOK, "", K("detail.axis.probability"),
     ""},
    {PlotId::MISSES, "misses", K("detail.plot.misses"), false, Ring::LOOK, "", K("detail.axis.count"), ""},
    {PlotId::REVISIT, "revisit", K("detail.plot.revisit"), false, Ring::LOOK, "ms", "", ""},
    {PlotId::RESOURCES, "resources", K("detail.plot.resources"), false, Ring::LOOK, "", K("detail.axis.dwells"), "ms"},
    {PlotId::AIM_ERROR, "aim_error", K("detail.plot.aim_error"), true, Ring::LOOK, "", K("detail.axis.beamwidths"),
     "m"},
    {PlotId::EST_ERROR, "est_error", K("detail.plot.est_error"), true, Ring::LOOK, "m", "", "m/s"},
    {PlotId::MANEUVER, "maneuver", K("detail.plot.maneuver"), true, Ring::LOOK, "m/s²", "", ""},
}};

// First series of each plot in kSeries and the number of series (series of a plot are consecutive).
struct SeriesRange {
  std::size_t first;
  std::size_t count;
};
constexpr std::array<SeriesRange, kPlotCount> kPlotSeries{{
    {0, 4}, {4, 2}, {6, 1}, {7, 2}, {9, 2}, {11, 1}, {12, 3}, {15, 2}, {17, 3}, {20, 2}, {22, 5}}};

// 13.2.11 "Source columns" column, in the order of the table.
constexpr std::array<int, 10> kColDet{lc::kY0,     lc::kY0 + 1, lc::kY0 + 2,  lc::kY0 + 3,   lc::kY0 + 4,
                                      lc::kY0 + 5, lc::kSnr,    lc::kThreshold, lc::kCombine, lc::kDetected};
constexpr std::array<int, 2> kColObs{dc::kObsSnr, dc::kBinDet};
constexpr std::array<int, 2> kColNis{lc::kNis, lc::kNisDim};
constexpr std::array<int, 2> kColNees{lc::kNees3, lc::kNees6};
constexpr std::array<int, 2> kColExist{lc::kPExist, lc::kPdHat};
constexpr std::array<int, 1> kColMiss{lc::kConsMiss};
constexpr std::array<int, 3> kColRevisit{lc::kInterval, lc::kRelDeadline, lc::kLateness};
constexpr std::array<int, 3> kColRes{lc::kK, lc::kStart, lc::kEnd};
constexpr std::array<int, 3> kColAim{lc::kAimErrBbw, lc::kAimErrEbw, lc::kAimErrR};
constexpr std::array<int, 2> kColEst{lc::kEstPos, lc::kEstVel};
constexpr std::array<int, 5> kColMan{lc::kTruthA, lc::kMan0, lc::kMan0 + 1, lc::kMan0 + 2, lc::kMan0 + 3};

constexpr std::array<PlotId, 6> kOperatorPlots{PlotId::DET_STAT, PlotId::NIS,     PlotId::EXISTENCE,
                                               PlotId::MISSES,   PlotId::REVISIT, PlotId::RESOURCES};
constexpr std::array<PlotId, kPlotCount> kAnalystPlots{
    PlotId::DET_STAT, PlotId::TRUTH_OBS, PlotId::NIS,       PlotId::NEES,      PlotId::EXISTENCE, PlotId::MISSES,
    PlotId::REVISIT,  PlotId::RESOURCES, PlotId::AIM_ERROR, PlotId::EST_ERROR, PlotId::MANEUVER};

// scipy.stats.chi2.ppf(0.025, dof), chi2.ppf(0.975, dof) (tv_gui_misc.py), shortest round-trip binary64 text.
constexpr std::array<Chi2Interval, 4> kChi2{{
    {1, 0.0009820691171752555, 5.023886187314888},
    {2, 0.05063561596857975, 7.377758908227871},
    {3, 0.21579528262389785, 9.348403604496148},
    {6, 1.2373442457912027, 14.44937533544792},
}};

constexpr std::array<Color, 6> kDarkPalette{Color::SKY_BLUE,       Color::ORANGE, Color::BLUISH_GREEN,
                                            Color::REDDISH_PURPLE, Color::YELLOW, Color::WHITE};
constexpr std::array<Color, 4> kLightPalette{Color::BLUE, Color::ORANGE, Color::BLUISH_GREEN, Color::GREY_40};

constexpr bool tables_consistent() {
  for (std::size_t i = 0; i < kSeriesCount; ++i) {
    if (static_cast<std::size_t>(kSeries[i].id) != i) return false;
  }
  for (std::size_t p = 0; p < kPlotCount; ++p) {
    if (static_cast<std::size_t>(kPlots[p].id) != p) return false;
    for (std::size_t j = 0; j < kPlotSeries[p].count; ++j) {
      const SeriesDef& s = kSeries[kPlotSeries[p].first + j];
      if (static_cast<std::size_t>(s.plot) != p || s.ring != kPlots[p].ring) return false;
    }
  }
  return kPlotSeries[kPlotCount - 1].first + kPlotSeries[kPlotCount - 1].count == kSeriesCount;
}
static_assert(tables_consistent(), "series and plot tables of 13.2.11 are out of order");

}  // namespace

const PlotDef& plot_def(PlotId p) noexcept { return kPlots[static_cast<std::size_t>(p)]; }
const SeriesDef& series_def(SeriesId s) noexcept { return kSeries[static_cast<std::size_t>(s)]; }

std::span<const SeriesDef> plot_series(PlotId p) noexcept {
  const SeriesRange r = kPlotSeries[static_cast<std::size_t>(p)];
  return std::span<const SeriesDef>(kSeries.data() + r.first, r.count);
}

std::span<const PlotDef> all_plots() noexcept { return kPlots; }

std::span<const PlotId> plots_for_view(bool truth_shown) noexcept {
  if (truth_shown) return kAnalystPlots;
  return kOperatorPlots;
}

std::span<const int> plot_columns(PlotId p) noexcept {
  switch (p) {
    case PlotId::DET_STAT: return kColDet;
    case PlotId::TRUTH_OBS: return kColObs;
    case PlotId::NIS: return kColNis;
    case PlotId::NEES: return kColNees;
    case PlotId::EXISTENCE: return kColExist;
    case PlotId::MISSES: return kColMiss;
    case PlotId::REVISIT: return kColRevisit;
    case PlotId::RESOURCES: return kColRes;
    case PlotId::AIM_ERROR: return kColAim;
    case PlotId::EST_ERROR: return kColEst;
    case PlotId::MANEUVER: return kColMan;
  }
  return {};
}

std::optional<Chi2Interval> chi2_interval95(int dof) noexcept {
  for (const Chi2Interval& c : kChi2) {
    if (c.dof == dof) return c;
  }
  return std::nullopt;
}

std::span<const Chi2Interval> chi2_intervals95() noexcept { return kChi2; }

double transformed(double x, Transform t) noexcept {
  switch (t) {
    case Transform::NONE: return x;
    case Transform::DB: return x > 1e-10 ? 10.0 * std::log10(x) : -100.0;
    case Transform::MS: return x / 1000.0;
  }
  return x;
}

display::Color series_color(int slot, Theme t) noexcept {
  const std::size_t n = palette_size(t);
  const std::size_t i = static_cast<std::size_t>(slot < 0 ? 0 : slot) % n;
  return t == Theme::DARK ? kDarkPalette[i] : kLightPalette[i];
}

std::size_t palette_size(Theme t) noexcept { return t == Theme::DARK ? kDarkPalette.size() : kLightPalette.size(); }

display::Color reference_color(Theme t) noexcept { return t == Theme::DARK ? Color::GREY_60 : Color::GREY_40; }

static_assert(look_col::kY0 + 5 == display::column_index(Ring::LOOK, "y5_lin"));
static_assert(look_col::kMan0 + 3 == display::column_index(Ring::LOOK, "man3"));
static_assert(look_col::kFirstTruth == 97 && look_col::kTerm == kRingTimeColumn[ring_index(Ring::LOOK)]);
static_assert(dwell_col::kStart == kRingTimeColumn[ring_index(Ring::DWELL_TRUTH)]);
static_assert(dwell_col::kObsSnr == 40 && dwell_col::kBinDet == 41 && dwell_col::kTruthBound == 23);

}  // namespace sim::gui::detail
