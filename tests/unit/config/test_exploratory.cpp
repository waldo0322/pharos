// SPDX-License-Identifier: MIT
// tests/unit/config/test_exploratory.cpp: the exploratory mark of CH10 10.1.6 that S2 sets with no opt-in key:
// EXPERIMENTAL_VARIANT, REFERENCE_CHANGED and VALIDATION_VARIANT from the class of variants, enumeration values and
// keys and the layer of keys (CH00 0.6.3, 0.7), the causes the manifest takes as flags.experimental_marks (CH12
// 12.7.1), and TV-SCN-018 (the standard ladder files are not exploratory). Every case resolves through S2 on the
// embedded registry.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/config/exploratory.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::TomlValue;
using sim::serial::Value;
using R = cfg::ExploratoryReason;

void append(std::string& s, std::string_view text) { s.append(text); }

// The marks of a resolved edit of a standard file; the configuration must resolve (warnings allowed).
cfg::ExploratoryMarks marks(std::function<void(std::string&)> edit, std::string scenario = "scn_arc_single",
                            std::vector<std::string> sets = {}) {
  Case c;
  c.scenario = std::move(scenario);
  c.edit = std::move(edit);
  c.set_list = std::move(sets);
  const Run r = resolve(c);
  INFO(r.lines());
  REQUIRE(r.result.config);
  return r.result.config->exploratory;
}

std::vector<std::string> causes(const cfg::ExploratoryMarks& m, R reason) {
  std::vector<std::string> out;
  for (const cfg::ExploratoryCause& c : m.causes) {
    if (c.reason == reason) out.push_back(c.what);
  }
  return out;
}

void models(std::string& s, std::string_view lines) {
  replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\n" + std::string(lines));
}

using Strings = std::vector<std::string>;

}  // namespace

TEST_CASE("reason tokens in the order of CH10 10.1.6 and CH12 Algorithm 12.3", "[config][exploratory][TST-LOG-019]") {
  CHECK(cfg::reason_token(R::kExperimentalVariant) == "EXPERIMENTAL_VARIANT");
  CHECK(cfg::reason_token(R::kReferenceChanged) == "REFERENCE_CHANGED");
  CHECK(cfg::reason_token(R::kValidationVariant) == "VALIDATION_VARIANT");
  cfg::ExploratoryMarks m;
  CHECK_FALSE(m.exploratory());
  m.add_experimental_mark("SCN_BLAIRGEO");  // the S3 combination of CH10 10.3.2
  m.add_experimental_mark("SCN_BLAIRGEO");
  CHECK(m.exploratory());
  CHECK(m.reasons() == std::vector<R>{R::kExperimentalVariant});
  CHECK(m.experimental_marks == Strings{"SCN_BLAIRGEO"});
  CHECK(m.causes.size() == 1);
}

TEST_CASE("TV-SCN-018: the standard ladder files resolve without an exploratory mark", "[config][exploratory][TV-SCN-018]") {
  // #1: every cell of the 10.7.12 ladder (n = 50 ... 500, nominal rho_s = 0, 0.3, 0.6), with the campaign values.
  const std::pair<std::string, std::int64_t> rho[] = {{"NONE", 300}, {"SCHEDULED", 300}, {"SCHEDULED", 600}};
  std::int64_t cell = 0;
  for (const auto& [search, dwells] : rho) {
    for (std::int64_t n = 50; n <= 500; n += 50) {
      INFO(search << " " << dwells << " n = " << n);
      Case c;
      c.scenario = "scn_load_base";
      c.cell = cfg::CampaignCell{
          cell++,
          {cfg::Assignment{"evaluation.cap.axis", TomlValue::string("target_group[ac].count")},
           cfg::Assignment{"models.MDL-RRM-DECOVH-v1", TomlValue::string("ZERO")},
           cfg::Assignment{"policy.plugins", TomlValue::array({TomlValue::string("ALG-EDF-v1")})},
           cfg::Assignment{"models.MDL-RRM-SEARCH-v1", TomlValue::string(search)},
           cfg::Assignment{"search.dwells_per_frame", TomlValue::integer(dwells)},
           cfg::Assignment{"target_group[ac].count", TomlValue::integer(n)}}};
      const Run r = resolve(c);
      INFO(r.lines());
      REQUIRE(r.result.config);
      CHECK_FALSE(r.result.config->exploratory.exploratory());
      CHECK(r.result.config->exploratory.experimental_marks.empty());
    }
  }
  // #2: SCN-LOAD-W2-n with the same n and rho_s (the two groups hold n / 2 each).
  for (const auto& [search, dwells] : rho) {
    for (std::int64_t n = 50; n <= 500; n += 50) {
      INFO("W2 " << search << " " << dwells << " n = " << n);
      const cfg::ExploratoryMarks m =
          marks({}, "scn_load_w2",
                {"models.MDL-RRM-SEARCH-v1=\"" + search + "\"", "search.dwells_per_frame=" + std::to_string(dwells),
                 "target_group[ac1].count=" + std::to_string(n / 2), "target_group[ac10].count=" + std::to_string(n / 2)});
      CHECK_FALSE(m.exploratory());
    }
  }
  // #3: SCN-OVERLOAD-DEMO.
  CHECK_FALSE(marks({}, "scn_overload_demo").exploratory());
  // The other standard files: SCN-ARC-SINGLE, and SCN-BLAIR-T1 - T6 with their validation variants in a VALIDATION
  // scenario (CH10 10.6.3).
  CHECK_FALSE(marks({}).exploratory());
  for (int t = 1; t <= 6; ++t) {
    INFO("scn_blair_t" << t);
    CHECK_FALSE(marks({}, "scn_blair_t" + std::to_string(t)).exploratory());
  }
}

TEST_CASE("VALIDATION_VARIANT: validation variants and values outside a VALIDATION or TEST scenario (CH10 10.1.6)",
          "[config][exploratory][TST-LOG-019]") {
  const cfg::ExploratoryMarks blair = marks([](std::string& s) {
    replace(s, "purpose = \"VALIDATION\"", "purpose = \"EXPERIMENT\"");
  }, "scn_blair_t1");
  CHECK(blair.reasons() == std::vector<R>{R::kValidationVariant});
  CHECK(causes(blair, R::kValidationVariant) ==
        Strings{"MDL-GEO-EARTH-v1:FLAT", "MDL-GEO-LOS-v1:NONE", "MDL-RAD-LOOKCOMB-v1:BLAIR-OR"});
  CHECK(blair.experimental_marks.empty());
  // A validation enumeration value: the key takes the value's reason, not REFERENCE_CHANGED (CH10 10.1.6).
  const cfg::ExploratoryMarks mixing = marks([](std::string& s) { append(s, "\n[tracker.imm]\nmixing = \"ZERO-FILL\"\n"); });
  CHECK(mixing.reasons() == std::vector<R>{R::kValidationVariant});
  CHECK(causes(mixing, R::kValidationVariant) == Strings{"tracker.imm.mixing=ZERO-FILL"});
  // TEST and VALIDATION scenarios use them without a mark.
  for (std::string_view purpose : {"TEST", "VALIDATION"}) {
    INFO(purpose);
    CHECK_FALSE(marks([purpose](std::string& s) {
                  replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"" + std::string(purpose) + "\"");
                  models(s, "MDL-RAD-LOOKCOMB-v1 = \"BLAIR-OR\"");
                }).exploratory());
  }
}

TEST_CASE("EXPERIMENTAL_VARIANT: experimental variants, values and keys; flags.experimental_marks",
          "[config][exploratory][TST-LOG-019]") {
  // An experimental variant of an item in U: models[].class shows it, so no mark.
  const cfg::ExploratoryMarks fa = marks([](std::string& s) { models(s, "MDL-RAD-FA-v1 = \"ON\""); });
  CHECK(fa.reasons() == std::vector<R>{R::kExperimentalVariant});
  CHECK(causes(fa, R::kExperimentalVariant) == Strings{"MDL-RAD-FA-v1:ON"});
  CHECK(fa.experimental_marks.empty());  // track_mgmt.p0 holds its default 1 - epsilon_p
  // The calibrated monopulse conversion (ADR-9029), in the scenario's [models] table and through --set.
  const cfg::ExploratoryMarks cal = marks([](std::string& s) { models(s, "MDL-RAD-MONOPULSE-v1 = \"BLAIR-CAL\""); });
  CHECK_FALSE(cal.exploratory());
  CHECK(cal.experimental_marks.empty());
  const cfg::ExploratoryMarks cal_set = marks({}, "scn_arc_single", {"models.MDL-RAD-MONOPULSE-v1=\"BLAIR-CAL\""});
  CHECK_FALSE(cal_set.exploratory());
  CHECK_FALSE(marks([](std::string& s) { models(s, "MDL-RAD-MONOPULSE-v1 = \"BLAIR-SIGNAL\""); }).exploratory());
  // An experimental enumeration value of a key: models[].experimental_values shows it.
  const cfg::ExploratoryMarks lenient = marks([](std::string& s) { append(s, "\n[plugins]\nerror_mode = \"LENIENT\"\n"); });
  CHECK(causes(lenient, R::kExperimentalVariant) == Strings{"plugins.error_mode=LENIENT"});
  CHECK(lenient.experimental_marks.empty());
  // An experimental key away from its default: a mark; at its default: nothing.
  const cfg::ExploratoryMarks oracle = marks([](std::string& s) { append(s, "\n[oracle]\nenabled = true\n"); });
  CHECK(oracle.reasons() == std::vector<R>{R::kExperimentalVariant});
  CHECK(oracle.experimental_marks == Strings{"oracle.enabled"});
  CHECK_FALSE(marks([](std::string& s) { append(s, "\n[oracle]\nenabled = false\n"); }).exploratory());
  // A REFERENCE key of experimental class away from its default: both reasons.
  const cfg::ExploratoryMarks hold = marks([](std::string& s) { append(s, "\n[evaluation.acc]\nmaneuver_hold_us = 5\n"); });
  CHECK(hold.reasons() == std::vector<R>{R::kExperimentalVariant, R::kReferenceChanged});
  CHECK(hold.experimental_marks == Strings{"evaluation.acc.maneuver_hold_us"});
  // An experimental value of a target field: a mark of the field path and value.
  const cfg::ExploratoryMarks random = marks([](std::string& s) {
    append(s, "\n[[target]]\nname = \"r1\"\nkind = \"AIRCRAFT-RANDOM\"\nrcs_mean_m2 = 1.0\ncue_range_rule = \"DECLARED\"\n"
              "cue_range_m = 150000.0\nsegments.x0_m = -29460.0\nsegments.y0_m = 72940.0\nsegments.alt_m = 1260.0\n"
              "segments.speed_mps = 290.0\nsegments.course_deg = 153.35\n");
  });
  CHECK(random.reasons() == std::vector<R>{R::kExperimentalVariant});
  CHECK(random.experimental_marks == Strings{"target[r1].kind=AIRCRAFT-RANDOM"});
}

TEST_CASE("REFERENCE_CHANGED: reference keys, class values and group class values (CH10 10.1.6, 10.2.5, 10.3.7)",
          "[config][exploratory][TST-LOG-019]") {
  const cfg::ExploratoryMarks pfa = marks([](std::string& s) { append(s, "\n[radar_control]\npfa_lin = 1e-5\n"); });
  CHECK(pfa.reasons() == std::vector<R>{R::kReferenceChanged});
  CHECK(causes(pfa, R::kReferenceChanged) == Strings{"radar_control.pfa_lin"});
  CHECK(pfa.experimental_marks.empty());
  // A declared default is no change.
  CHECK_FALSE(marks([](std::string& s) { append(s, "\n[radar_control]\npfa_lin = 1.0e-6\n"); }).exploratory());
  // A standard class value.
  const cfg::ExploratoryMarks vmax = marks([](std::string& s) { replace(s, "dwells = 2 ", "v_max_mps = 400.0\ndwells = 2 "); });
  CHECK(causes(vmax, R::kReferenceChanged) == Strings{"track_class.aircraft.v_max_mps"});
  // A class that inherits a standard class and changes only EXPERIMENT keys is not exploratory (aircraft_w10).
  const auto fast = [](std::string extra) {
    return [extra](std::string& s) {
      replace(s, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"fast\"");
      replace(s, "[alg.edf.aircraft]", "[track_class.fast]\ninherit = \"aircraft\"\nweight = 10.0\ndwells = 2\n" + extra +
                                          "\n[alg.edf.fast]");
    };
  };
  CHECK_FALSE(marks(fast("")).exploratory());
  const cfg::ExploratoryMarks fast_vmax = marks(fast("v_max_mps = 400.0\n"));
  CHECK(causes(fast_vmax, R::kReferenceChanged) == Strings{"track_class.fast.v_max_mps"});
  CHECK(causes(marks(fast("a_lat_max_mps2 = 50.0\n")), R::kReferenceChanged) == Strings{"track_class.fast.a_lat_max_mps2"});
  // A class without inherit compares with the same aircraft values.
  const auto fighter = [](std::string& s) {
    replace(s, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"fighter\"");
    replace(s, "[alg.edf.aircraft]",
            "[track_class.fighter]\ndwells = 2\na_lat_max_mps2 = 68.64655\na_lon_max_mps2 = 19.6133\nv_min_mps = 251.0\n"
            "v_max_mps = 457.0\ncv_sigma_frac = 0.02\nman_sigma_frac = 0.5\nomega_tau_s = 2.0\n\n[alg.edf.fighter]");
  };
  CHECK_FALSE(marks(fighter).exploratory());
  CHECK(causes(marks(fighter, "scn_arc_single", {"track_class.fighter.a_lon_max_mps2=20.0"}), R::kReferenceChanged) ==
        Strings{"track_class.fighter.a_lon_max_mps2"});
  CHECK(causes(marks({}, "scn_arc_single", {"scenario.min_elev_deg=1.0"}), R::kReferenceChanged) ==
        Strings{"scenario.min_elev_deg"});
  CHECK(causes(marks({}, "scn_arc_single", {"scenario.minsep.range_bins=3"}), R::kReferenceChanged) ==
        Strings{"scenario.minsep.range_bins"});
  CHECK(causes(marks({}, "scn_arc_single", {"scenario.minsep.mode=\"OFF\""}), R::kExperimentalVariant) ==
        Strings{"scenario.minsep.mode=OFF"});
  // Group class values and the fields a group passes, against the registry values of its kind.
  const cfg::ExploratoryMarks alt = marks([](std::string& s) {
    replace(s, "maneuver = \"RANDOM\"\n", "maneuver = \"RANDOM\"\nalt_m = [1000.0, 4570.0]\n");
  }, "scn_load_base");
  CHECK(causes(alt, R::kReferenceChanged) == Strings{"target_group[ac].alt_m"});
  CHECK_FALSE(marks([](std::string& s) {
                replace(s, "maneuver = \"RANDOM\"\n", "maneuver = \"RANDOM\"\nalt_m = [790.0, 4570.0]\n");
              }, "scn_load_base").exploratory());
  const cfg::ExploratoryMarks cue = marks([](std::string& s) { replace(s, "cue_pd = 0.9", "cue_pd = 0.8"); }, "scn_load_base");
  CHECK(causes(cue, R::kReferenceChanged) == Strings{"target_group[ac].cue_pd"});
  const cfg::ExploratoryMarks markov = marks([](std::string& s) {
    replace(s, "maneuver = \"RANDOM\"\n", "maneuver = \"RANDOM\"\naircraft.markov.accel_min_mps2 = 9.80665\n");
  }, "scn_load_base");
  CHECK(causes(markov, R::kReferenceChanged) == Strings{"target_group[ac].aircraft.markov.accel_min_mps2"});
}
