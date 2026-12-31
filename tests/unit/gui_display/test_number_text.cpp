// SPDX-License-Identifier: MIT
// TV-GUI-010 (13.4.4 number strings) and the 13.4.4 quantity, summary, hash, copy and truncation rules.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "gui/display/number_text.hpp"
#include "gui/display/summary_statistic.hpp"

using namespace sim::gui::display;

TEST_CASE("TV-GUI-010 txt_s, clock form and txt_ms (EQ-13-020)", "[gui_display][TV-GUI-010]") {
  constexpr std::int64_t kMax = (std::int64_t{1} << 62) - 1;
  CHECK(txt_s(0) == "0.000000");
  CHECK(txt_s(1) == "0.000001");
  CHECK(txt_s(999999) == "0.999999");
  CHECK(txt_s(1000000) == "1.000000");
  CHECK(txt_s(123456789) == "123.456789");
  CHECK(txt_s(180000000) == "180.000000");
  CHECK(txt_s(kMax) == "4611686018427.387903");
  CHECK(clock_text(123456789) == "0:02:03.456789");
  CHECK(clock_text(kMax) == "1281023894:00:27.387903");
  CHECK(txt_ms(0) == "0.000");
  CHECK(txt_ms(1) == "0.001");
  CHECK(txt_ms(-1) == "-0.001");
  CHECK(txt_ms(999) == "0.999");
  CHECK(txt_ms(-1500) == "-1.500");
  CHECK(txt_ms(250000) == "250.000");
  CHECK(txt_ms(-16667) == "-16.667");
  // The same strings as gui/model/display_text.hpp, including the int64 edge.
  CHECK(txt_s(-1) == "-0.000001");
  CHECK(txt_s(std::numeric_limits<std::int64_t>::min()) == "-9223372036854.775808");
  CHECK(clock_text(-1500000) == "-0:00:01.500000");  // sign in front of the clock form
  CHECK(clock_text(3600000000) == "1:00:00.000000");
}

TEST_CASE("TV-GUI-010 degree, kilometre and fixed strings", "[gui_display][TV-GUI-010]") {
  CHECK(quantity_text(0.5235987755982988, Quantity::ANGLE) == "30.000");
  CHECK(quantity_text(-1.0471975511965976, Quantity::ANGLE) == "-60.000");
  CHECK(quantity_text(0.0277, Quantity::ANGLE) == "1.587");
  CHECK(quantity_text(135865.942, Quantity::RANGE) == "135.866");
  CHECK(quantity_text(14030.287, Quantity::RANGE) == "14.030");
  CHECK(fixed_text(13.004999, 2) == "13.00");
  CHECK(fixed_text(13.005, 2) == "13.01");  // binary64 13.005 is 13.00500000000000078...
}

TEST_CASE("TV-GUI-010 probability strings (EQ-13-021)", "[gui_display][TV-GUI-010]") {
  CHECK(txt_p(0.0) == "0");
  CHECK(txt_p(1e-12) == "1.00e-12");
  CHECK(txt_p(5e-05) == "5.00e-05");
  CHECK(txt_p(0.0001) == "0.0001");
  CHECK(txt_p(0.1) == "0.1000");
  CHECK(txt_p(0.5) == "0.5000");
  CHECK(txt_p(0.95) == "0.9500");
  CHECK(txt_p(0.9999) == "0.9999");  // compared with p itself: 1.0 - 0.9999 < 1e-4 must not matter
  CHECK(txt_p(0.99996) == "1-4.00e-05");
  CHECK(txt_p(1.0 - 1e-12) == "1-1.00e-12");
  CHECK(txt_p(1.0) == "1");
  CHECK(quantity_text(0.95, Quantity::PROBABILITY) == "0.9500");
}

TEST_CASE("TV-GUI-010 negative zero and general precision 4", "[gui_display][TV-GUI-010]") {
  CHECK(fixed_text(-0.0004, 3) == "0.000");
  CHECK(fixed_text(-0.0006, 3) == "-0.001");
  CHECK(fixed_text(-0.0, 1) == "0.0");
  CHECK(general_text(0.000123456, 4) == "0.0001235");
  CHECK(general_text(12.3456, 4) == "12.35");
  CHECK(general_text(123456.0, 4) == "1.235e+05");
}

TEST_CASE("13.4.4 sign rule, non-finite values and scientific digits", "[gui_display]") {
  CHECK(fixed_text(-1e-9, 2) == "0.00");
  CHECK(scientific_text(-0.0, 2) == "0.00e+00");
  CHECK(general_text(-0.0, 4) == "0");
  CHECK(scientific_text(-123.456, 2) == "-1.23e+02");
  CHECK(fixed_text(std::numeric_limits<double>::quiet_NaN(), 3).empty());
  CHECK(fixed_text(std::numeric_limits<double>::infinity(), 3).empty());
  CHECK(fixed_text(1.7976931348623157e308, 3).size() == 313);  // 309 integer digits, '.', 3 decimals
  CHECK(quantity_text(std::numeric_limits<double>::quiet_NaN(), Quantity::RANGE).empty());
}

TEST_CASE("EQ-13-022 dB strings", "[gui_display]") {
  CHECK(txt_db(1.0) == "0.00");
  CHECK(txt_db(100.0) == "20.00");
  CHECK(txt_db(0.5) == "-3.01");
  CHECK(txt_db(1e-10) == "<=-100.00");
  CHECK(txt_db(0.0) == "<=-100.00");
  CHECK(txt_db(-1.0) == "<=-100.00");
  CHECK(txt_db(1.0000000000000002e-10) == "-100.00");
  CHECK(txt_db(0.9999999) == "0.00");  // -4.3e-7 dB: no "-0.00"
  CHECK(quantity_text(1000.0, Quantity::DETSTAT) == "30.00");
}

TEST_CASE("13.4.4 quantity table", "[gui_display]") {
  CHECK(quantity_text(std::int64_t{123456789}, Quantity::TIME) == "123.456789");
  CHECK(quantity_text(std::int64_t{-16667}, Quantity::DURATION) == "-16.667");
  CHECK(quantity_text(1234.56, Quantity::POSITION) == "1234.6");
  CHECK(quantity_text(1.23456, Quantity::BEAMWIDTHS) == "1.235");
  CHECK(quantity_text(-290.04, Quantity::SPEED) == "-290.0");
  CHECK(quantity_text(68.64655, Quantity::ACCEL) == "68.65");
  CHECK(quantity_text(0.123456, Quantity::RATIO) == "0.1235");
  CHECK(quantity_text(400.0, Quantity::COVARIANCE) == "4.00e+02");
  CHECK(quantity_text(std::int64_t{1234567}, Quantity::COUNT) == "1234567");  // no grouping
  CHECK(quantity_text(100000.0, Quantity::COUNT) == "100000");
  CHECK(quantity_text(-1.5, Quantity::DECIBEL) == "-1.50");
  CHECK(quantity_text(std::int64_t{1}, Quantity::FLAG) == "1");
  CHECK(quantity_text(0.0, Quantity::FLAG) == "0");
  CHECK(quantity_text(3.14159, Quantity::PLAIN) == "3.142");
  CHECK(quantity_text(250000.0, Quantity::DURATION) == "250.000");  // integral real: EQ-13-020 ms form
  CHECK(quantity_text(1500.5, Quantity::DURATION) == "1.500");      // non-integral: fixed(x / 1000, 3)
  CHECK(display_unit(Quantity::TIME, "\xC2\xB5s") == "s");
  CHECK(display_unit(Quantity::DURATION, "\xC2\xB5s") == "ms");
  CHECK(display_unit(Quantity::RANGE, "m") == "km");
  CHECK(display_unit(Quantity::ANGLE, "rad") == "deg");
  CHECK(display_unit(Quantity::DETSTAT, "") == "dB");
  CHECK(display_unit(Quantity::PLAIN, "m\xC2\xB2") == "m\xC2\xB2");
  for (int q = 0; q <= static_cast<int>(Quantity::PLAIN); ++q) CHECK(!to_token(static_cast<Quantity>(q)).empty());
}

TEST_CASE("13.4.4 summary.csv metric values by token suffix", "[gui_display]") {
  CHECK(summary_value_text("RMSE_POS_M", "RMS", "123.456") == "123.46");
  CHECK(summary_value_text("RMSE_VEL_MPS", "RMS", "7.0049") == "7.00");
  CHECK(summary_value_text("ACQ_DELAY_MEAN_US", "RATIO", "250000") == "250.000");     // integer: EQ-13-020 ms form
  CHECK(summary_value_text("ACQ_DELAY_MEAN_US", "RATIO", "1500.5") == "1.500");       // fixed(value / 1000, 3)
  CHECK(summary_value_text("ACQ_DELAY_MEAN_US", "RATIO", "1e+05") == "100.000");
  CHECK(summary_value_text("SNR_MEAN_DB", "MEAN", "13.005") == "13.01");
  CHECK(summary_value_text("FAIL_FRAC", "RATIO", "0.123456") == "0.1235");
  CHECK(summary_value_text("SAMPLE_PERIOD_MEAN_S", "RATIO", "0.0503") == "0.050");
  CHECK(summary_value_text("E_BAR_JPS", "RATIO", "123456") == "1.235e+05");
  CHECK(summary_value_text("T_BAR", "RATIO", "0.000123456") == "0.0001235");
  CHECK(summary_value_text("W_SUCCESS_SUM", "MEAN", "12.3456") == "12.35");
  CHECK(summary_value_text("ACC_MAX_MPS2", "MEAN", "68.64655") == "68.65");  // 13.4.4: _MPS2 has 2 decimals
  CHECK(summary_value_text("N_TRACKS", "COUNT", "1e+05") == "100000");
  CHECK(summary_value_text("FAIL_FRAC", "RATIO", "").empty());
  CHECK(summary_unit("ACQ_DELAY_MEAN_US") == "ms");
  CHECK(summary_unit("RMSE_POS_M") == "m");
  CHECK(summary_unit("RMSE_VEL_MPS") == "m/s");
  CHECK(summary_unit("FAIL_FRAC").empty());
  CHECK(summary_unit("T_BAR").empty());
}

TEST_CASE("13.4.4 hash, shortest text and display-value copy", "[gui_display]") {
  const std::string_view h = "d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e";
  CHECK(hash_text(h) == "d7b8592f5c02e474");
  CHECK(shortest_text(0.1) == "0.1");
  CHECK(shortest_text(-0.0) == "0");
  CHECK(shortest_text(1e5) == "1e+05");
  CHECK(shortest_text(49875.190098955914) == "49875.190098955914");
  CHECK(display_copy_text(49850.0, "EQ-13-024") == "49850\tEQ-13-024");
  CHECK(display_copy_text(std::numeric_limits<double>::quiet_NaN(), "EQ-13-024").empty());
}

TEST_CASE("13.4.4 truncation with an ellipsis at a code point boundary", "[gui_display]") {
  // One unit per byte, so the arithmetic is easy to follow; the ellipsis is 3 bytes.
  auto bytes = [](std::string_view s) { return static_cast<float>(s.size()); };
  FittedText f = fit_text("123.456789", 20.0f, bytes);
  CHECK(!f.truncated);
  CHECK(f.text == "123.456789");
  f = fit_text("123.456789", 8.0f, bytes);
  CHECK(f.truncated);
  CHECK(f.text == std::string("123.4") + std::string(kEllipsis));  // 5 bytes + 3 bytes = 8
  // A Hangul syllable is 3 bytes: the cut never splits it.
  f = fit_text("\xEA\xB0\x80\xEA\xB0\x80\xEA\xB0\x80", 7.0f, bytes);
  CHECK(f.truncated);
  CHECK(f.text == std::string("\xEA\xB0\x80") + std::string(kEllipsis));
  f = fit_text("abcdef", 1.0f, bytes);
  CHECK(f.truncated);
  CHECK(f.text == std::string(kEllipsis));
}

TEST_CASE("Workspace quantities retain the units and precision of their use", "[gui_display]") {
  using namespace sim::gui;
  CHECK(time_readout(12'750'000) == "12.750 s");
  CHECK(time_readout(-999'500) == "−1.000 s");
  CHECK(time_readout(-1) == "0.000 s");
  CHECK(setting_duration(180'000'000) == "180.000 s");
  CHECK(setting_duration(2'000) == "0.002 s");
  CHECK(setting_duration(1'500) == "0.0015 s");
  CHECK(setting_duration(500) == "0.0005 s");
  CHECK(interval_heading(63'588'412, 63'713'586) == "Interval 63.588412 – 63.713586 s · 125.174 ms");
  CHECK(interval_duration(999'999, 999'999) == "999.999 ms");
  CHECK(interval_duration(1'000'000, 1'000'000) == "1.000 s");
  CHECK(share_text(.4514) == "45.14 %");
  CHECK(plain_number(180.0) == "180");
  CHECK(plain_number(.00000001) == "0.00000001");
  CHECK(grouped_integer(-13561) == "−13,561");
  CHECK(exact_time(1945888) == "1945888 µs");
  CHECK(exact_value("0.4514000000000010") == "0.4514000000000010");
  CHECK(run_identity("SCN-LOAD-BASE","Static+EDF","20270202","0",180000000,"L1","OK") ==
        "Completed · SCN-LOAD-BASE · Static+EDF · Seed 20270202 · Run number 0 · 180 s · Recording level L1");
}

TEST_CASE("A duration shorter than a millisecond shows its microseconds, a point in time does not", "[gui_display]") {
  using namespace sim::gui;
  // By hand: 1 us = 0.000001 s.
  CHECK(duration_readout(400) == "0.0004 s");
  CHECK(duration_readout(-400) == "−0.0004 s");
  CHECK(duration_readout(1) == "0.000001 s");
  CHECK(duration_readout(999) == "0.000999 s");
  CHECK(duration_readout(-999) == "−0.000999 s");
  CHECK(duration_readout(0) == "0.000 s");
  // From one millisecond on the text is that of a time.
  for (const std::int64_t us : {1'000, -1'000, 1'499, 4'800, 700'000, -999'500, 12'750'000})
    CHECK(duration_readout(us) == time_readout(us));
  CHECK(duration_readout(1'000) == "0.001 s");
  CHECK(duration_readout(4'800) == "0.005 s");
  CHECK(time_readout(400) == "0.000 s");
  // The slack and the times of an interval of one second or more follow the same rule.
  CHECK(slack_seconds(400) == "0.0004");
  CHECK(slack_seconds(-400) == "−0.0004");
  CHECK(slack_seconds(0) == "0.000");
  CHECK(slack_seconds(4'800) == "0.005");
  CHECK(interval_duration(100, 1'000'000) == "0.0001 s");
  CHECK(interval_duration(100, 999'999) == "0.100 ms");
  CHECK(interval_duration(0, 1'000'000) == "0.000 s");
}

TEST_CASE("A rule whose record states the condition gets its reason in plain words", "[gui_display]") {
  using namespace sim::gui;
  CHECK(plain_reason("CFG_CROSS_KEY", "X25: values are in ascending order") ==
        "the values must be in ascending order. Equal values are allowed.");
  CHECK(plain_reason("CFG_CROSS_KEY", "X25: band_edges_m starts at 0.0 and increases") ==
        "The first range band must start at zero. The other lower edges must increase.");
  CHECK(plain_reason("CFG_CROSS_KEY", "X20: must be above 1e-12, the lowest existence probability of a track") ==
        "must be above 1e-12, the lowest existence probability of a track");
}

TEST_CASE("A turn beyond the receiving range shows as many decimals as the two lengths need to differ", "[gui_display]") {
  using namespace sim::gui;
  CHECK(target_finding("SCN_TEMPLATE", "t1 (0)",
                       "the AWAY turn takes the slant range to 135866.01987382857 m, beyond the receive window upper "
                       "limit 135865.9419656 m (CH10 10.3.4)") ==
        "Target t1 (0): a turn away from the radar takes it to a slant range of 135,866.0 m, beyond the maximum "
        "receiving range of 135,865.9 m.");
  CHECK(target_finding("SCN_TEMPLATE", "t1 (0)",
                       "the AWAY turn takes the slant range to 140000.4 m, beyond the receive window upper limit "
                       "135865.9419656 m (CH10 10.3.4)") ==
        "Target t1 (0): a turn away from the radar takes it to a slant range of 140,000 m, beyond the maximum "
        "receiving range of 135,866 m.");
}

TEST_CASE("Resource stops name the cause and show the recorded detail without the rule", "[gui_display]") {
  using namespace sim::gui;
  const std::string diagnosis = "ALG-EDF-v1: the factory returned no object";
  CHECK(stop_reason("ABORT_RESOURCE", "PLUGIN_META: " + diagnosis, "PLUGIN_META") ==
        "The scheduling policy could not be created.\n" + diagnosis);
  for (const std::string detail : {"time_add(0, 4611686018427387904)", "time_add(0, -1)"})
    CHECK(stop_reason("ABORT_RESOURCE", "TIME_OVERFLOW: " + detail, "TIME_OVERFLOW") ==
          "A time of this run is outside the range that PHAROS supports.\n" + detail);
  CHECK(stop_reason("ABORT_RESOURCE", "QUEUE_LIMIT: engine.event_queue_max = 1000", "QUEUE_LIMIT") ==
        "A required simulation resource was unavailable.\nengine.event_queue_max = 1000");
  CHECK(stop_reason("ABORT_RESOURCE", "", "QUEUE_LIMIT") == "A required simulation resource was unavailable.");
  CHECK(stop_reason("ABORT_PLUGIN", "PLUGIN_META: ALG-EDF-v1: metadata after init: variant is not the selected one",
                    "PLUGIN_META") ==
        "PHAROS stopped the run after a policy error.\nALG-EDF-v1: metadata after init: variant is not the selected one");
}

TEST_CASE("The finding about an unused setting names the setting and the choice by their screen names", "[gui_display]") {
  using namespace sim::gui;
  CHECK(unused_setting("Longest dwell", "radar.dwell_max_us",
                       "radar.dwell_max_us = 2123: key is not used by variant BLAIR of MDL-RAD-DWELL-v1") ==
        "Longest dwell is not used with one length for all dwells.");
  const auto other = unused_setting("Reserved block duration", "search.block_us",
                                    "search.block_us = 20000: key is not used by variant SCHEDULED of MDL-RRM-SEARCH-v1");
  CHECK(other.starts_with("Reserved block duration is not used by "));
  CHECK(other.ends_with("."));
  CHECK(other.find("SCHEDULED") == other.npos);
  CHECK(other.find("MDL-") == other.npos);
  CHECK(unused_setting("Longest dwell", "radar.dwell_max_us", "radar.dwell_max_us = 9: value out of range").empty());
}

TEST_CASE("Shared evidence formatting preserves equal, subprecision and recorded values", "[gui_display]") {
  using namespace sim::gui;
  CHECK(copy_confirmation("Slant range", "81930.06529889662\tEQ-13-012", "m") ==
        "Copied exact value of Slant range: 81930.06529889662 m");
  CHECK(copy_confirmation("Start", "120 µs", "µs") == "Copied exact value of Start: 120 µs");
  CHECK(missing_readout("The job never ran.").value == "—");
  CHECK(missing_readout("The job never ran.").hint == "The job never ran.");
  CHECK(missing_readout({}, "L1").hint == "Not recorded at Recording level L1.");
  CHECK(missing_readout({}, "L1").value == "Unavailable");
  CHECK(probability_text(.9999) == "0.9999");
  CHECK(probability_text(1.) == "> 0.9999");
  CHECK(probability_text(-.01) == "Unavailable");
  CHECK(summary_statistic("U_NOM_END_FRAC", "MEAN", "Final requested utilization") == "At end");
  CHECK(summary_statistic("LATENESS_MAX_US", "QUANT", "Maximum tracking lateness") == "Maximum");
  CHECK(summary_statistic("OCC_TRACK_FRAC", "MEAN", "Tracking occupancy") == "Share");
  CHECK(summary_statistic("LATENESS_Q0_US", "QUANT", "Tracking lateness P50", "P50") == "P50");
  CHECK(summary_statistic("LATENESS_MAX_Q95_US", "QUANT", "Run-max lateness P95") == "P95");
  const auto shares = summary_comparison("UTIL", "MEAN", ".4514", ".451401", "+.000001", "%", true);
  CHECK(shares[0] == "45.1400");
  CHECK(shares[1] == "45.1401");
  CHECK(shares[2] == "+0.0001 pp");
  const auto lengths = summary_comparison("RMSE_POS_M", "MEAN", "2456.633", "2452.153", "-4.480", "m", false);
  CHECK(lengths[0] == "2,456.63");
  CHECK(lengths[2] == "−4.48 m");
  CHECK(summary_comparison("N", "COUNT", "1001", "1000", "-1", "onsets", false)[2] == "−1 onsets");
  CHECK(summary_comparison("N", "COUNT", "5", "1006", "1001", "jobs", false)[2] == "+1,001 jobs");
  CHECK(summary_comparison("U_FRAC", "MEAN", ".25", ".25", "0", "%", true)[2] == "0.00 pp");
  CHECK(summary_comparison("T_US", "MEAN", "1100", "1101", "1", "ms", false)[0] == "1.100");
  CHECK(summary_comparison("T_US", "MEAN", "1100", "1101", "1", "ms", false)[2] == "+0.001 ms");
  CHECK(summary_comparison("V_MPS", "RMS", "9", "8", "-1", "m/s", false)[2] == "−1.00 m/s");
  CHECK(summary_comparison("A_MPS2", "RMS", "1", "2", "1", "m/s²", false)[2] == "+1.00 m/s²");
  CHECK(summary_comparison("R_FRAC", "MEAN", ".5", ".4", "-.1", "", false)[2] == "−0.1000");
  CHECK(summary_comparison("T_S", "MEAN", "1", "2", "1", "s", false)[2] == "+1.000 s");
  CHECK(summary_comparison("P_DB", "MEAN", "1", "2", "1", "dB", false)[2] == "+1.00 dB");
  CHECK(summary_comparison("E_JPS", "MEAN", "1", "2", "1", "J/s", false)[2] == "+1.000 J/s");
  CHECK(summary_comparison("ANGLE", "MEAN", "1", "1.0001", ".0001", "beamwidths", false)[2] == "+0.0001 beamwidths");
  CHECK(summary_comparison("NIS_MEAN", "MEAN", "1.01", "1.02", ".01", "1", false)[2] == "+0.010 1");
  CHECK(summary_comparison("W_SUCCESS_SUM", "SUM", "5", "6", "1", "weighted count", false)[2] == "+1.000 weighted count");
  CHECK(slack_seconds(1'614'000) == "1.614");
  CHECK(count_text(1, "error", "errors") == "1 error");
  CHECK(target_label(65543, "ac-7") == "ac-7 (65543)");
  const auto rail = rail_identity("Completed · SCN · Static+EDF · Seed 23 · Run number 0 · 180 s · Recording level L1");
  CHECK(rail[0] == "SCN");
  CHECK(rail[1] == "Static+EDF · Seed 23");
  CHECK(rail[2] == "Run number 0 · 180 s");
  CHECK(rail[3] == "Recording level L1");
  const auto partial = rail_identity("SCN · Seed 23 · Recording level L1");
  CHECK(partial[0] == "SCN");
  CHECK(partial[1] == "Seed 23");
  CHECK(partial[3] == "Recording level L1");
  CHECK(numeric_list("target_group[ac].alt_m", {790, 4570}, "m") == "790 – 4,570 m");
  CHECK(numeric_list("target_group[ac].spawn_us", {0, 10000000}, "µs") == "0 – 10 s");
  CHECK(numeric_list("track_class[ac].period_us", {1000000, 2000000}, "µs") == "1, 2 s");
}
