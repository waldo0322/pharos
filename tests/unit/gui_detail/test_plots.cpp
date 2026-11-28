// SPDX-License-Identifier: MIT
// The plot table of 13.2.11 as data: operator / analyst split, the record columns of each plot, the operator view
// without truth columns (13.3.2, REQ-GUI-022), the chi-square 95 % interval lines (13.2.11 L686-687, tv_gui_misc.py),
// the dB and ms transforms (13.4.4), and the series colours against the colour rules of 13.4.3.
#include "gui/display/draw/symbols.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "gui/display/colors.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/detail/detail_plots.hpp"

using namespace sim::gui;
using namespace sim::gui::detail;

namespace {

std::vector<std::string_view> column_names(PlotId p) {
  std::vector<std::string_view> out;
  const auto cols = display::ring_columns(plot_def(p).ring);
  for (int c : plot_columns(p)) out.push_back(cols[static_cast<std::size_t>(c)].name);
  return out;
}

// Closed forms of the chi-square CDF for the degrees of freedom 13.2.11 uses (independent of scipy).
double chi2_cdf(int dof, double x) {
  const double h = x / 2.0;
  switch (dof) {
    case 1: return std::erf(std::sqrt(h));
    case 2: return 1.0 - std::exp(-h);
    case 3: return std::erf(std::sqrt(h)) - std::sqrt(2.0 * x / std::numbers::pi) * std::exp(-h);
    case 6: return 1.0 - std::exp(-h) * (1.0 + h + h * h / 2.0);
    default: return std::nan("");
  }
}

// |value - printed| within half a unit of the printed last digit.
bool at_printed(double value, double printed, int decimals) {
  return std::abs(value - printed) <= 0.5 * std::pow(10.0, -decimals) + 1e-15;
}

}  // namespace

TEST_CASE("13.2.11: eleven plots, six operator and five analyst, in table order", "[gui_detail]") {
  REQUIRE(all_plots().size() == 11);
  const std::vector<PlotId> table{PlotId::DET_STAT,  PlotId::TRUTH_OBS, PlotId::NIS,       PlotId::NEES,
                                  PlotId::EXISTENCE, PlotId::MISSES,    PlotId::REVISIT,   PlotId::RESOURCES,
                                  PlotId::AIM_ERROR, PlotId::EST_ERROR, PlotId::MANEUVER};
  const std::vector<bool> analyst{false, true, false, true, false, false, false, false, true, true, true};
  for (std::size_t i = 0; i < table.size(); ++i) {
    CHECK(all_plots()[i].id == table[i]);
    CHECK(plot_def(table[i]).analyst == analyst[i]);
  }
  const auto op = plots_for_view(false);
  REQUIRE(op.size() == 6);
  for (PlotId p : op) CHECK_FALSE(plot_def(p).analyst);
  const auto an = plots_for_view(true);
  REQUIRE(an.size() == 11);
  for (std::size_t i = 0; i < table.size(); ++i) CHECK(an[i] == table[i]);
}

TEST_CASE("13.2.11: each plot reads the record columns of its source-columns cell", "[gui_detail]") {
  using V = std::vector<std::string_view>;
  CHECK(column_names(PlotId::DET_STAT) == V{"y0_lin", "y1_lin", "y2_lin", "y3_lin", "y4_lin", "y5_lin", "snr_lin",
                                           "threshold_lin", "combine", "detected"});
  CHECK(plot_def(PlotId::TRUTH_OBS).ring == Ring::DWELL_TRUTH);
  CHECK(column_names(PlotId::TRUTH_OBS) == V{"truth_obs_snr_lin", "truth_bin_det"});
  CHECK(column_names(PlotId::NIS) == V{"nis", "nis_dim"});
  CHECK(column_names(PlotId::NEES) == V{"nees3", "nees6"});
  CHECK(column_names(PlotId::EXISTENCE) == V{"p_exist", "pd_hat_used"});
  CHECK(column_names(PlotId::MISSES) == V{"cons_miss"});
  CHECK(column_names(PlotId::REVISIT) == V{"interval_us", "rel_deadline_us", "lateness_us"});
  CHECK(column_names(PlotId::RESOURCES) == V{"k", "start_us", "end_us"});
  CHECK(column_names(PlotId::AIM_ERROR) == V{"aim_err_b_bw", "aim_err_e_bw", "aim_err_r_m"});
  CHECK(column_names(PlotId::EST_ERROR) == V{"est_err_pos_m", "est_err_vel_mps"});
  CHECK(column_names(PlotId::MANEUVER) == V{"truth_a_mps2", "man0", "man1", "man2", "man3"});
  // Every value column of a series is one of its plot's columns.
  for (const PlotDef& p : all_plots()) {
    const auto pc = plot_columns(p.id);
    const std::set<int> allowed(pc.begin(), pc.end());
    for (const SeriesDef& s : plot_series(p.id)) {
      CHECK(s.plot == p.id);
      CHECK(s.ring == p.ring);
      for (int c : s.value_columns) {
        if (c >= 0) CHECK(allowed.contains(c));
      }
      if (s.copy_column >= 0) CHECK(allowed.contains(s.copy_column));
    }
  }
}

TEST_CASE("13.3.2: the operator view hides looks.csv 98-125 and every dwells.csv truth row", "[gui_detail]") {
  const auto look = display::ring_columns(Ring::LOOK);
  int hidden = 0;
  for (std::size_t c = 0; c < look.size(); ++c) {
    const bool vis = column_shown(Ring::LOOK, static_cast<int>(c), false);
    if (!vis) ++hidden;
    CHECK(vis == (c < 97));  // 0-based 97 = looks.csv column 98, truth_target_id
    CHECK(column_shown(Ring::LOOK, static_cast<int>(c), true));
  }
  CHECK(hidden == 28);
  CHECK(look[97].name == "truth_target_id");
  CHECK(look[96].name == "delete_reason");
  for (int c = 0; c < 45; ++c) {
    CHECK_FALSE(column_shown(Ring::DWELL_TRUTH, c, false));
    CHECK(column_shown(Ring::DWELL_TRUTH, c, true));
  }
  // REQ-GUI-022 by construction: no operator plot reads a column the operator view hides.
  for (PlotId p : plots_for_view(false)) {
    for (const SeriesDef& s : plot_series(p)) {
      for (int c : s.value_columns) {
        if (c >= 0) CHECK(column_shown(s.ring, c, false));
      }
    }
  }
  // ...and every analyst plot reads at least one truth column (it is a truth element, 13.3.2).
  for (const PlotDef& p : all_plots()) {
    if (!p.analyst) continue;
    bool truth = false;
    for (int c : plot_columns(p.id)) truth = truth || !column_shown(p.ring, c, false);
    CHECK(truth);
  }
}

TEST_CASE("13.2.11 chi-square lines: printed values, recomputed values and the 95 % definition", "[gui_detail]") {
  REQUIRE(chi2_intervals95().size() == 4);
  // 13.2.11 L686-687 as printed: 1 dof 0.0009821, 5.0239; 2 dof 0.05064, 7.3778; 3 dof 0.2158, 9.3484;
  // 6 dof 1.2373, 14.4494.
  const auto c1 = chi2_interval95(1);
  const auto c2 = chi2_interval95(2);
  const auto c3 = chi2_interval95(3);
  const auto c6 = chi2_interval95(6);
  REQUIRE(c1);
  REQUIRE(c2);
  REQUIRE(c3);
  REQUIRE(c6);
  CHECK(at_printed(c1->lo, 0.0009821, 7));
  CHECK(at_printed(c1->hi, 5.0239, 4));
  CHECK(at_printed(c2->lo, 0.05064, 5));
  CHECK(at_printed(c2->hi, 7.3778, 4));
  CHECK(at_printed(c3->lo, 0.2158, 4));
  CHECK(at_printed(c3->hi, 9.3484, 4));
  CHECK(at_printed(c6->lo, 1.2373, 4));
  CHECK(at_printed(c6->hi, 14.4494, 4));
  // scipy recomputation of the TV values, at the digits it prints.
  CHECK(at_printed(c1->lo, 0.00098207, 8));
  CHECK(at_printed(c1->hi, 5.023886, 6));
  CHECK(at_printed(c2->lo, 0.0506356, 7));
  CHECK(at_printed(c2->hi, 7.377759, 6));
  CHECK(at_printed(c3->lo, 0.2157953, 7));
  CHECK(at_printed(c3->hi, 9.348404, 6));
  CHECK(at_printed(c6->lo, 1.237344, 6));
  CHECK(at_printed(c6->hi, 14.44938, 5));
  // The values are the 0.025 and 0.975 quantiles: the closed-form CDF gives them back.
  for (const Chi2Interval& c : chi2_intervals95()) {
    INFO("dof " << c.dof);
    CHECK(std::abs(chi2_cdf(c.dof, c.lo) - 0.025) < 1e-12);
    CHECK(std::abs(chi2_cdf(c.dof, c.hi) - 0.975) < 1e-12);
  }
  // No line for a dimension the table does not list.
  CHECK_FALSE(chi2_interval95(4));
  CHECK_FALSE(chi2_interval95(0));
}

TEST_CASE("13.4.4 transforms: detection statistic in dB with the EQ-13-022 floor, durations in ms", "[gui_detail]") {
  CHECK(transformed(10.0, Transform::DB) == 10.0);
  CHECK(transformed(100.0, Transform::DB) == 20.0);
  CHECK(transformed(13.0, Transform::DB) == 10.0 * std::log10(13.0));
  CHECK(transformed(1e-10, Transform::DB) == -100.0);
  CHECK(transformed(0.0, Transform::DB) == -100.0);
  CHECK(transformed(2050.0, Transform::MS) == 2.05);
  CHECK(transformed(-950000.0, Transform::MS) == -950.0);
  CHECK(transformed(0.123, Transform::NONE) == 0.123);
}

TEST_CASE("13.4.3: series and reference colours follow the colour rules of their theme", "[gui_detail]") {
  for (Theme t : {Theme::DARK, Theme::LIGHT}) {
    INFO("theme " << (t == Theme::DARK ? "DARK" : "LIGHT"));
    REQUIRE(palette_size(t) >= 4);
    std::set<display::Color> seen;
    for (std::size_t i = 0; i < palette_size(t); ++i) {
      const display::Color c = series_color(static_cast<int>(i), t);
      if (t == Theme::LIGHT) {
        const auto pixel = display::series_color(c, t);
        const auto channel = [&](int shift) { return static_cast<std::uint8_t>((pixel >> shift) & 255); };
        const auto foreground = display::luminance(display::Rgb8{channel(IM_COL32_R_SHIFT), channel(IM_COL32_G_SHIFT), channel(IM_COL32_B_SHIFT)});
        CHECK(display::contrast_ratio(foreground, display::luminance(display::plot_background(t))) >= 3.0);
      } else CHECK(display::line_allowed(c, t));
      CHECK(display::symbol_allowed(c, t));
      CHECK(c != kMissColor);  // VERMILLION marks misses only
      seen.insert(c);
    }
    CHECK(seen.size() == palette_size(t));
    CHECK(series_color(static_cast<int>(palette_size(t)), t) == series_color(0, t));  // the palette cycles
    CHECK(display::line_allowed(reference_color(t), t));
    CHECK(display::symbol_allowed(kMissColor, t));
  }
}

TEST_CASE("13.5.3: every plot, axis and series key exists in English", "[gui_detail]") {
  const Strings en{};
  std::vector<std::string_view> keys;
  for (const PlotDef& p : all_plots()) {
    keys.push_back(p.title_key);
    if (!p.y1_key.empty()) keys.push_back(p.y1_key);
    for (const SeriesDef& s : plot_series(p.id)) keys.push_back(s.label_key);
  }
  for (std::string_view k : keys) {
    INFO(std::string(k));
    CHECK(std::string_view(en.tr(k)) != k);
    CHECK(!std::string_view(en.tr(k)).empty());
  }
}
