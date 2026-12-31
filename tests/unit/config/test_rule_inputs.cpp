// SPDX-License-Identifier: MIT
// tests/unit/config/test_rule_inputs.cpp: one input per S2 rule of CH10 10.5.2 / 10.5.2a (REQ-SCN-004,
// TST-SCN-017), each an edit of SCN-ARC-SINGLE or of SCN-LOAD-BASE (10.7.9) that gives exactly that rule and no
// other E-CFG, with the boundary values of the rule rows; the group rows on the group of 10.7.9.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/config/hash.hpp"
#include "core/config/writer.hpp"
#include "core/registry/embedded.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;

void append(std::string& s, std::string_view text) { s.append(text); }

// This fixture marks each variant implemented for the group and plug-in inputs. It also marks the deferred
// ALG-QRAM-v1 entry ACTIVE so that X25 checks its keys.
const reg::Registry& all_implemented() {
  static const reg::Registry r = fixture_registry([](sim::serial::Value& files) {
    for (auto& f : files.as_object()) {
      sim::serial::Value* entries = f.value.find("entry");
      if (entries == nullptr || !entries->is_array()) continue;
      for (sim::serial::Value& e : entries->as_array()) {
        sim::serial::Value* vs = e.find("variant");
        if (vs == nullptr || !vs->is_array()) continue;
        for (sim::serial::Value& v : vs->as_array()) v.set("implemented", sim::serial::Value::boolean(true));
      }
    }
    sim::serial::Value* qram = find_entry(files, "ALG-QRAM-v1");
    REQUIRE(qram);
    qram->set("status", sim::serial::Value::string("ACTIVE"));
    qram->set("used_if", sim::serial::Value::string("plugin ALG-QRAM-v1"));
  });
  return r;
}

Run run_edit(std::function<void(std::string&)> edit, std::string scenario = "scn_arc_single",
             const reg::Registry* registry = nullptr, std::vector<std::string> sets = {}) {
  Case c;
  c.scenario = std::move(scenario);
  c.edit = std::move(edit);
  c.registry = registry;
  c.set_list = std::move(sets);
  return resolve(c);
}

// Scenario bytes resolved as <tree>/scenarios/<name>.toml (memory only); presets from the tree.
Run resolve_text(std::string bytes, const reg::Registry* registry = nullptr) {
  MemoryFiles files;
  const fs::path p = repo_root() / "scenarios" / "rule_input.toml";
  files.put(p, std::move(bytes));
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  return Run{cfg::resolve_config({p, std::nullopt}, o, schema(), registry != nullptr ? *registry : cfgtest::registry(), files)};
}

Run resolve_resolved(const std::string& bytes, const reg::Registry* registry) {
  MemoryFiles files;
  const fs::path p = repo_root() / "out" / "rule_input_run" / "config.resolved.toml";
  files.put(p, bytes);
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  return Run{cfg::resolve_config({p, std::nullopt}, o, schema(), *registry, files)};
}

std::size_t errors(const Run& r) {
  std::size_t n = 0;
  for (const cfg::Message& m : r.result.log.messages()) n += m.error() ? 1 : 0;
  return n;
}

std::size_t count_text(const Run& r, std::string_view rule, std::string_view part) {
  std::size_t n = 0;
  for (const cfg::Message& m : r.result.log.messages()) n += (m.rule == rule && m.text.find(part) != std::string::npos) ? 1 : 0;
  return n;
}

// The edit gives the X row and no other E-CFG.
void expect_x(std::string_view row, std::function<void(std::string&)> edit, const reg::Registry* registry = nullptr,
              std::string scenario = "scn_arc_single") {
  const Run r = run_edit(std::move(edit), std::move(scenario), registry);
  INFO(row << "\n" << r.lines());
  CHECK(count_text(r, "CFG_CROSS_KEY", std::string(row) + ":") >= 1);
  CHECK(errors(r) == count_text(r, "CFG_CROSS_KEY", std::string(row) + ":"));
}

void models(std::string& s, std::string_view lines) {
  replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\n" + std::string(lines));
}

std::string load_text() { return read_text(scenario_path("scn_load_base")); }

const std::string kRandomTarget = R"(
[[target]]
name = "r1"
kind = "AIRCRAFT-RANDOM"
rcs_mean_m2 = 1.0
cue_range_rule = "DECLARED"
cue_range_m = 150000.0
segments.x0_m = -29460.0
segments.y0_m = 72940.0
segments.alt_m = 1260.0
segments.speed_mps = 290.0
segments.course_deg = 153.35
)";

}  // namespace

TEST_CASE("Resolver checks the seed and run index supplied by library callers", "[config][rules]") {
  const MemoryFiles files;
  const cfg::ScenarioInput in{scenario_path("scn_arc_single"), std::nullopt};
  cfg::ResolveOptions opt;
  opt.deploy_root = repo_root();
  opt.plugins = test_plugins();
  const auto check_range = [&](const char* path, std::int64_t value) {
    CAPTURE(path, value);
    const Run r{cfg::resolve_config(in, opt, schema(), registry(), files)};
    INFO(r.lines());
    CHECK_FALSE(r.result.config.has_value());
    REQUIRE(r.count("CFG_RANGE") == 1);
    CHECK(r.first("CFG_RANGE")->path == path);
    CHECK(r.first("CFG_RANGE")->value == std::to_string(value));
  };
  opt.master_seed = -1;
  check_range("run.master_seed", -1);
  opt.master_seed = 0;
  for (const auto index : {std::int64_t{-1}, std::int64_t{1} << 32}) {
    opt.run_index = index;
    check_range("run.index", index);
  }
}

TEST_CASE("10.5.2a: every global CFG_CROSS_KEY row fires on its own input", "[config][rules][cross]") {
  expect_x("X1", [](std::string& s) {
    replace(s, "dwells = 2 ", "dwells = 5 ");
    append(s, "\n[radar]\nmax_dwells_per_look = 4\n");
    replace(s, "k = [2]", "k = [4]");
    append(s, "\n[radar_control]\npolicy_may_change = [\"K\"]\n");
  });
  expect_x("X2", [](std::string& s) {
    replace(s, "k = [2]", "k = [5]");
    append(s, "\n[radar]\nmax_dwells_per_look = 4\n\n[radar_control]\npolicy_may_change = [\"K\"]\n");
  });
  expect_x("X3", [](std::string& s) { replace(s, "k = [2]", "k = [2, 2]"); });
  expect_x("X4", [](std::string& s) { replace(s, "dwells = 2 ", "v_min_mps = 500.0\ndwells = 2 "); });
  // X9: p_init in the open interval (tau_del, p_confirm): below, and both ends refused
  for (std::string_view p : {"0.05", "0.1", "0.95"}) {
    INFO("p_init = " << p);
    expect_x("X9", [p](std::string& s) {
      models(s, "MDL-TRK-CONFIRM-v1 = \"EXISTENCE\"");
      append(s, "\n[track_mgmt.confirm]\np_init = " + std::string(p) + "\n");
    });
  }
  expect_x("X18", [](std::string& s) { append(s, "\n[track_mgmt]\ninit_max_looks = 1\n"); });
  // X19 needs M-OF-N: track_mgmt.confirm.m and n are keys of that variant only (CH10 10.1.6a)
  expect_x("X19", [](std::string& s) {
    models(s, "MDL-TRK-CONFIRM-v1 = \"M-OF-N\"");
    append(s, "\n[track_mgmt.confirm]\nm = 4\n");
  });
  expect_x("X20", [](std::string& s) {
    models(s, "MDL-RAD-FA-v1 = \"ON\"");
    append(s, "\n[track_mgmt]\np0 = 1.0\n");
  });
  // Confirmation uses >= at the upper clamp. Deletion uses < at the lower clamp.
  for (const std::string value : {"confirm.p_confirm=0.999999999999", "confirm.p_confirm=0.9999999999990001",
                                  "confirm.p_confirm=0.9999999999999", "exist.tau_del=1e-12", "exist.tau_del=2e-12"}) {
    CAPTURE(value);
    Case c;
    c.set_list = {"models.MDL-TRK-CONFIRM-v1=\"EXISTENCE\"", "track_mgmt.confirm.p_init=0.5", "track_mgmt." + value};
    const Run r = resolve(c);
    INFO(r.lines());
    if (value == "confirm.p_confirm=0.999999999999" || value == "exist.tau_del=2e-12") {
      CHECK(r.result.config.has_value());
    } else {
      REQUIRE(errors(r) == 1);
      REQUIRE(r.first("CFG_CROSS_KEY"));
      CHECK(r.first("CFG_CROSS_KEY")->text ==
            (value.starts_with("exist.tau_del") ? "X20: must be above 1e-12, the lowest existence probability of a track"
                                                : "X20: must be at most 1 - 1e-12, the highest existence probability of a track"));
      CHECK(r.first("CFG_CROSS_KEY")->path == "track_mgmt." + value.substr(0, value.find('=')));
    }
  }
  expect_x("X22", [](std::string& s) { append(s, "\n[evaluation.assign]\ndiverge_thr = 0.5\n"); });
  expect_x("X23", [](std::string& s) { append(s, "\n[evaluation.stat]\nruns_stage1 = 1000\n"); });   // equality refused
  expect_x("X25", [](std::string& s) { replace(s, "band_edges_m = [0.0]", "band_edges_m = [10.0]"); });
  expect_x("X25", [](std::string& s) {
    replace(s, "band_edges_m = [0.0]", "band_edges_m = [0.0, 5.0e4, 5.0e4]");
    replace(s, "period_us = [1_000_000]", "period_us = [1_000_000, 1_000_000, 1_000_000]");
    replace(s, "k = [2]", "k = [2, 2, 2]");
  });
  expect_x("X25", [](std::string& s) { append(s, "\n[evaluation.survival]\nreport_times_s = [120.0, 60.0]\n"); });
  expect_x("X25", [](std::string& s) { append(s, "\n[evaluation.rt]\nquantiles = [0.99, 0.5]\n"); });
}

TEST_CASE("10.5.2a: element rows X6, X10 - X15 on explicit targets", "[config][rules][cross]") {
  expect_x("X10", [](std::string& s) { replace(s, "arc.speed_mps = 280.0", "arc.speed_mps = 40.0"); });
  expect_x("X12", [](std::string& s) { replace(s, "arc.slant_range_m = 90_000.0", "arc.slant_range_m = 5000.0"); });   // = |alt - h_site|
  const std::string seg = "\n[[target]]\nname = \"s1\"\nkind = \"AIRCRAFT-SEGMENTS\"\nrcs_mean_m2 = 1.0\n"
                          "cue_range_rule = \"DECLARED\"\ncue_range_m = 150000.0\n"
                          "segments.x0_m = X0\nsegments.y0_m = 300000.0\nsegments.alt_m = 1260.0\nsegments.speed_mps = SPEED\n"
                          "segments.course_deg = 153.35\n";
  auto with_seg = [seg](std::string x0, std::string speed) {
    return [seg, x0, speed](std::string& s) {
      std::string t = seg;
      replace(t, "X0", x0);
      replace(t, "SPEED", speed);
      append(s, t);
    };
  };
  expect_x("X10", with_seg("0.0", "49.0"));
  expect_x("X11", with_seg("400000.1", "290.0"));
  CHECK(errors(run_edit(with_seg("-400000.0", "290.0"))) == 0);   // 500 km, the limit itself
  auto markov = [](std::string fields) {
    return [fields](std::string& s) { append(s, kRandomTarget + "aircraft.markov = { " + fields + " }\n"); };
  };
  CHECK(errors(run_edit(markov("mean_straight_s = 30.0, turn_min_s = 5.0, turn_max_s = 20.0, accel_min_mps2 = 9.80665, "
                               "accel_max_mps2 = 68.64655"),
                        "scn_arc_single", &all_implemented())) == 0);
  expect_x("X6", markov("mean_straight_s = 30.0, turn_min_s = 25.0, turn_max_s = 20.0, accel_min_mps2 = 9.80665, accel_max_mps2 = 68.64655"),
           &all_implemented());
  expect_x("X6", markov("mean_straight_s = 30.0, turn_min_s = 5.0, turn_max_s = 20.0, accel_min_mps2 = 70.0, accel_max_mps2 = 68.64655"),
           &all_implemented());
  expect_x("X13", markov("mean_straight_s = 30.0, turn_min_s = 5.0, turn_max_s = 20.0, accel_min_mps2 = 9.80665, accel_max_mps2 = 68.65"),
           &all_implemented());
  expect_x("X14", markov("mean_straight_s = 30.0, turn_min_s = 1.0, turn_max_s = 20.0, accel_min_mps2 = 9.80665, accel_max_mps2 = 68.64655"),
           &all_implemented());
  expect_x("X13", [](std::string& s) {
    models(s, "MDL-TGT-AIRRAND-v1 = \"SINGER-LAT\"");
    append(s, kRandomTarget + "aircraft.singer = { sigma_mps2 = 70.0, tau_s = 10.0 }\n");
  }, &all_implemented());
  expect_x("X15", [](std::string& s) {
    models(s, "MDL-TGT-AIRRAND-v1 = \"WEAVE\"");
    append(s, kRandomTarget + "aircraft.weave = { amp_radps = 0.05, freq_radps = 0.5, start_us = 5_000_000, end_us = 5_000_000 }\n");
  }, &all_implemented());
  expect_x("X15", [](std::string& s) {
    models(s, "MDL-TGT-AIRRAND-v1 = \"WEAVE\"");
    append(s, kRandomTarget + "aircraft.weave = { amp_radps = 1.0, freq_radps = 0.5, end_us = 50_000_000 }\n");
  }, &all_implemented());
}

TEST_CASE("10.5.2 combination rules 2, 4 - 6, 8, 16, 17, 24, 25 on their own inputs", "[config][rules][combo]") {
  auto one = [](std::string_view what, std::function<void(std::string&)> e, std::size_t want = 1,
                std::string_view hint = {}) {
    const Run r = run_edit(std::move(e));
    INFO(what << "\n" << r.lines());
    CHECK(r.count("CFG_COMBINATION") == want);
    CHECK(errors(r) == want);
    if (!hint.empty()) CHECK(r.lines().find(hint) != std::string::npos);
  };
  one("2: SW2 + OU-GRID", [](std::string& s) {
    models(s, "MDL-TGT-RCSFLUCT-v1 = \"SW2\"\nMDL-TGT-RCSCORR-v1 = \"OU-GRID\"");
    replace(s, "rcs_mean_m2 = 1.0", "rcs_mean_m2 = 1.0\nrcs.tau_c_s = 1.0");
  });
  one("2: SW4 + OU-GRID", [](std::string& s) {
    models(s, "MDL-TGT-RCSFLUCT-v1 = \"SW4\"\nMDL-TGT-RCSCORR-v1 = \"OU-GRID\"");
    replace(s, "rcs_mean_m2 = 1.0", "rcs_mean_m2 = 1.0\nrcs.tau_c_s = 1.0");
  });
  one("2 none: SW1 + OU-GRID", [](std::string& s) {
    models(s, "MDL-TGT-RCSFLUCT-v1 = \"SW1\"\nMDL-TGT-RCSCORR-v1 = \"OU-GRID\"");
    replace(s, "rcs_mean_m2 = 1.0", "rcs_mean_m2 = 1.0\nrcs.tau_c_s = 1.0");
  }, 0);
  one("4: FLAT + SPHERICAL", [](std::string& s) { models(s, "MDL-GEO-EARTH-v1 = \"FLAT\""); });
  one("4: CURVED-SPHERE + NONE", [](std::string& s) { models(s, "MDL-GEO-LOS-v1 = \"NONE\""); });
  one("5: IPDA-PDA + opportunistic ON", [](std::string& s) { models(s, "MDL-TRK-ASSOC-v1 = \"IPDA-PDA\"\nMDL-RAD-FA-v1 = \"ON\""); });
  one("5 none: IPDA-PDA + opportunistic OFF", [](std::string& s) {
    models(s, "MDL-TRK-ASSOC-v1 = \"IPDA-PDA\"\nMDL-RAD-FA-v1 = \"ON\"");
    append(s, "\n[tracker.assoc]\nopportunistic = \"OFF\"\n");
  }, 0);
  one("6: GAUSS + BLAIR-SIGNAL", [](std::string& s) {
    models(s, "MDL-RAD-PATTERN-v1 = \"GAUSS\"\nMDL-RAD-MONOPULSE-v1 = \"BLAIR-SIGNAL\"");
  }, 1, "Select models.MDL-RAD-MONOPULSE-v1 = \"GAUSS-249\"");
  one("6: GAUSS + BLAIR-CAL", [](std::string& s) {
    models(s, "MDL-RAD-PATTERN-v1 = \"GAUSS\"");
  }, 1, "Select models.MDL-RAD-MONOPULSE-v1 = \"GAUSS-249\"");
  one("6 none: GAUSS + GAUSS-249", [](std::string& s) {
    models(s, "MDL-RAD-PATTERN-v1 = \"GAUSS\"\nMDL-RAD-MONOPULSE-v1 = \"GAUSS-249\"");
  }, 0);
  one("6 none: BLAIR-PI + BLAIR-CAL", [](std::string& s) { models(s, "MDL-RAD-MONOPULSE-v1 = \"BLAIR-CAL\""); }, 0);
  one("6: changed element count with BLAIR-CAL", [](std::string& s) {
    append(s, "\n[radar]\nn_elem = 100\n");
  }, 1, "select models.MDL-RAD-MONOPULSE-v1 = \"BLAIR-SIGNAL\"");
  one("6: changed squint with BLAIR-CAL", [](std::string& s) {
    append(s, "\n[radar.pattern]\nsquint0_deg = 1.2\n");
  }, 1, "select models.MDL-RAD-MONOPULSE-v1 = \"BLAIR-SIGNAL\"");
  one("6 none: changed array with the linear conversion", [](std::string& s) {
    models(s, "MDL-RAD-MONOPULSE-v1 = \"BLAIR-SIGNAL\"");
    append(s, "\n[radar]\nn_elem = 53\n[radar.pattern]\nsquint0_deg = 1.2\n");
  }, 0);
  one("6 none: normalization with BLAIR-CAL", [](std::string& s) {
    append(s, "\n[radar.pattern]\nnorm = \"UNIT-BORESIGHT\"\nnorm_const_lin = 1e200\n");
  }, 0);
  one("8: oracle + DEMO", [](std::string& s) {
    replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"DEMO\"");
    append(s, "\n[oracle]\nenabled = true\n");
  });
  one("8 none: oracle + EXPERIMENT", [](std::string& s) { append(s, "\n[oracle]\nenabled = true\n"); }, 0);
  one("16: ALL-DWELLS + GATE-RELATIVE", [](std::string& s) { append(s, "\n[tracker.meas]\nrange_per_look = \"ALL-DWELLS\"\n"); });
  one("16 none: ALL-DWELLS + SNR-GAUSS", [](std::string& s) {
    models(s, "MDL-RAD-RANGE-v1 = \"SNR-GAUSS\"");
    append(s, "\n[tracker.meas]\nrange_per_look = \"ALL-DWELLS\"\n");
  }, 0);
  one("17: IPDA-PDA + BLAIR-OR + k = 2", [](std::string& s) {
    models(s, "MDL-TRK-ASSOC-v1 = \"IPDA-PDA\"\nMDL-RAD-FA-v1 = \"ON\"\nMDL-RAD-LOOKCOMB-v1 = \"BLAIR-OR\"");
    append(s, "\n[tracker.assoc]\nopportunistic = \"OFF\"\n");
  });
  one("24: IPDA-PDA + FA OFF", [](std::string& s) {
    models(s, "MDL-TRK-ASSOC-v1 = \"IPDA-PDA\"");
    append(s, "\n[tracker.assoc]\nopportunistic = \"OFF\"\n");
  });
  // 25: a BLAIR-PRESET target needs the array-face azimuth 0 (CH04 EQ-04-020, CH10 10.3.2).
  auto blair = [](std::string azimuth) {
    return run_edit([azimuth](std::string& s) { append(s, "\n[site]\nface_azimuth_deg = " + azimuth + "\n"); },
                    "scn_blair_t1");
  };
  {
    const Run r = blair("10.0");
    INFO(r.lines());
    REQUIRE(r.count("CFG_COMBINATION") == 1);
    CHECK(r.first("CFG_COMBINATION")->path == "site.face_azimuth_deg");
    CHECK(r.first("CFG_COMBINATION")->value == "10.0");
    CHECK(r.first("CFG_COMBINATION")->text == "BLAIR-PRESET targets need site.face_azimuth_deg = 0 (CH04 EQ-04-020)");
    CHECK(errors(r) == 1);
  }
  CHECK(blair("0.0").count("CFG_COMBINATION") == 0);
  one("25 none: no BLAIR-PRESET target", [](std::string& s) { append(s, "\n[site]\nface_azimuth_deg = 10.0\n"); }, 0);
}

TEST_CASE("10.5.2 rule 17: k_max,cfg of CH07 7.6.7", "[config][rules][combo]") {
  auto r17 = [](std::function<void(std::string&)> extra) {
    return run_edit([extra](std::string& s) {
      models(s, "MDL-TRK-ASSOC-v1 = \"IPDA-PDA\"\nMDL-RAD-FA-v1 = \"ON\"\nMDL-RAD-LOOKCOMB-v1 = \"BLAIR-OR\"");
      append(s, "\n[tracker.assoc]\nopportunistic = \"OFF\"\n");
      replace(s, "dwells = 2 ", "dwells = 1 ");
      replace(s, "k = [2]", "k = [1]");
      extra(s);
    });
  };
  CHECK(r17([](std::string& s) { append(s, "\n[radar]\nmax_dwells_per_look = 1\n"); }).result.config.has_value());
  const auto no_k = [](std::string& s) { append(s, "\n[radar_control]\npolicy_may_change = [\"SHED\", \"REJECT\"]\n"); };
  CHECK(r17(no_k).result.config.has_value());
  // init_dwells counts only when the confirmation variant is not IMMEDIATE (the default)
  CHECK(r17([&](std::string& s) {
          no_k(s);
          append(s, "\n[track_mgmt]\ninit_dwells = 2\n");
        }).count("CFG_COMBINATION") == 0);
  CHECK(r17([&](std::string& s) {
          no_k(s);
          models(s, "MDL-TRK-CONFIRM-v1 = \"M-OF-N\"");
          append(s, "\n[track_mgmt]\ninit_dwells = 2\n");
        }).count("CFG_COMBINATION") == 1);
  // K is allowed by default, so the bound is radar.max_dwells_per_look (5).
  const Run k = r17([](std::string&) {});
  REQUIRE(k.count("CFG_COMBINATION") == 1);
  CHECK(k.first("CFG_COMBINATION")->text == "IPDA-PDA cannot be combined with BLAIR-OR when the maximum dwell count "
                                           "for this check is at least two (here 5). Set radar.max_dwells_per_look = 1, "
                                           "or omit K from radar_control.policy_may_change and keep all dwell counts at one.");
}

TEST_CASE("10.5.2 SCN_SPAWN_TIME and CFG_LAMBDA at their boundaries", "[config][rules]") {
  CHECK(run_edit([](std::string& s) { replace(s, "spawn_us = 0", "spawn_us = 180_000_000"); }).count("SCN_SPAWN_TIME") == 1);
  CHECK(run_edit([](std::string& s) { replace(s, "spawn_us = 0", "spawn_us = 179_999_999"); }).count("SCN_SPAWN_TIME") == 0);
  auto lam = [](std::string end) { return run_edit([end](std::string& s) { replace(s, "end_us = 180_000_000", "end_us = " + end); }); };
  CHECK(lam("216_000_000").count("CFG_LAMBDA") == 0);   // 1.2 - 1 = 0.19999999999999996
  CHECK(lam("216_000_001").count("CFG_LAMBDA") == 1);
  CHECK(lam("144_000_000").count("CFG_LAMBDA") == 0);
  CHECK(lam("143_999_999").count("CFG_LAMBDA") == 1);
  // The condition is the run length alone (CH07 7.8.3): a declared lambda warns too, with the bound of the length,
  // lambda (T_end / 1e6) tau_del / (1 - tau_del) = 5e-4 x 300 x 0.1 / 0.9 for 300 s (CH10 10.6.5).
  const Run declared = run_edit([](std::string& s) {
    replace(s, "end_us = 180_000_000", "end_us = 300_000_000");
    append(s, "\n[track_mgmt.exist]\nlambda_per_s = 5e-4\n");
  });
  REQUIRE(declared.count("CFG_LAMBDA") == 1);
  const cfg::Message* m = declared.first("CFG_LAMBDA");
  CHECK(m->severity == "W-LAMBDA");
  CHECK(m->path == "track_mgmt.exist.lambda_per_s");
  CHECK(m->source.where == "scenarios/scn_arc_single.toml");
  CHECK(m->text.find("bound lambda (T_end / 1e6) tau_del / (1 - tau_del) of this length is 0.0166666666666") !=
        std::string::npos);
}

TEST_CASE("10.3.6 SCN_TARGET_ID: explicit ids at the block boundary", "[config][rules][ids]") {
  auto with_id = [](std::string id, bool group) {
    return run_edit([id, group](std::string& s) {
      replace(s, "name = \"t1\"", "name = \"t1\"\nid = " + id);
      if (group) {
        append(s, "\n[[target_group]]\nname = \"g\"\nkind = \"AIRCRAFT\"\ncount = 0\nspawn_us = [0, 1000]\n"
                  "slant_range_m = [50000.0, 60000.0]\nbearing_max_deg = 10.0\ncourse_spread_deg = 10.0\n"
                  "\n[scenario]\nmin_elev_deg = 0.5\n");
      }
    }, "scn_arc_single", &all_implemented());
  };
  const Run in_block = with_id("65535", true);
  INFO(in_block.lines());
  CHECK(in_block.count("SCN_TARGET_ID") == 0);
  CHECK(with_id("65536", true).count("SCN_TARGET_ID") == 1);
  CHECK(with_id("4294967295", false).count("SCN_TARGET_ID") == 0);
}

TEST_CASE("SCN-LOAD-BASE (10.7.9) resolves and re-reads to the same bytes", "[config][rules][groups]") {
  const Run r = resolve_text(load_text(), &all_implemented());
  INFO(r.lines());
  CHECK(errors(r) == 0);
  REQUIRE(r.result.config);
  const std::string text = cfg::write_canonical(cfg::config_file_tree(r.result.config->tree, kVersion), kVersion);
  const Run again = resolve_resolved(text, &all_implemented());
  INFO(again.lines());
  REQUIRE(again.result.config);
  CHECK(again.result.config->config_hash == r.result.config->config_hash);
  CHECK(cfg::write_canonical(cfg::config_file_tree(again.result.config->tree, kVersion), kVersion) == text);
}

TEST_CASE("two aircraft groups (SCN-LOAD-W2-BASE) re-read with both names in file order and the same H_cfg",
          "[config][rules][groups]") {
  // The second group of scn_load_w2 is renamed and made smaller, so that file order ("ac1", "ab10") is not byte order
  // and the two elements differ in name, count and class. 10.1.8 rule 3 writes [[target_group]] elements in file
  // order; the expected elements below are those of the input text.
  std::string s = read_text(scenario_path("scn_load_w2"));
  replace(s, "name = \"ac10\"\nkind = \"AIRCRAFT\"\ncount = 50", "name = \"ab10\"\nkind = \"AIRCRAFT\"\ncount = 30");
  const Run r = resolve_text(s, &all_implemented());
  INFO(r.lines());
  CHECK(errors(r) == 0);
  REQUIRE(r.result.config);
  struct Group {
    std::string name;
    std::int64_t count;
    std::string track_class;
    bool operator==(const Group&) const = default;
  };
  const auto groups = [](const sim::serial::TomlValue& tree) {
    std::vector<Group> out;
    const sim::serial::TomlValue* a = tree.find("target_group");
    REQUIRE(a != nullptr);
    REQUIRE(a->is_array());
    for (const sim::serial::TomlValue& g : a->as_array()) {
      out.push_back(Group{g.find("name")->as_string(), g.find("count")->as_int(), g.find("track_class")->as_string()});
    }
    return out;
  };
  const std::vector<Group> expect = {{"ac1", 50, "aircraft"}, {"ab10", 30, "aircraft_w10"}};
  CHECK(groups(r.result.config->tree) == expect);
  const std::string text = cfg::write_canonical(cfg::config_file_tree(r.result.config->tree, kVersion), kVersion);
  const Run again = resolve_resolved(text, &all_implemented());
  INFO(again.lines());
  CHECK(errors(again) == 0);
  REQUIRE(again.result.config);
  CHECK(groups(again.result.config->tree) == expect);
  CHECK(again.result.config->config_hash == r.result.config->config_hash);
  CHECK(cfg::write_canonical(cfg::config_file_tree(again.result.config->tree, kVersion), kVersion) == text);
}

TEST_CASE("10.5.2 rules on group elements: X6, X13, X14, SCN_SPAWN_TIME", "[config][rules][groups]") {
  auto load = [](std::function<void(std::string&)> e) {
    std::string s = load_text();
    e(s);
    return resolve_text(s, &all_implemented());
  };
  auto x = [&](std::string_view row, std::function<void(std::string&)> e) {
    const Run r = load(std::move(e));
    INFO(row << "\n" << r.lines());
    CHECK(count_text(r, "CFG_CROSS_KEY", std::string(row) + ":") == 1);
    CHECK(errors(r) == 1);
  };
  // The aircraft group writes no aircraft.markov.* (registry values, CH10 10.6.5): one field is added, the others
  // are the registry defaults the members get (10.3.7).
  auto markov = [](std::string field) {
    return [field](std::string& s) { replace(s, "maneuver = \"RANDOM\"\n", "maneuver = \"RANDOM\"\naircraft.markov." + field + "\n"); };
  };
  x("X6", markov("turn_min_s = 25.0"));     // > turn_max_s 20.0
  x("X6", markov("accel_min_mps2 = 70.0"));  // > accel_max_mps2 68.64655
  x("X13", markov("accel_max_mps2 = 70.0"));
  x("X14", markov("turn_min_s = 1.0"));     // < tau_r 1.9 s
  CHECK(load([](std::string& s) { replace(s, "spawn_us = [0, 10_000_000]", "spawn_us = [0, 180_000_000]"); }).count("SCN_SPAWN_TIME") == 1);
}

TEST_CASE("10.5.2a X7, X25 (deferred Q-RAM) and X26 with plug-ins", "[config][rules][cross]") {
  auto wb = [](std::string keys) {
    Case c;
    c.registry = &all_implemented();
    c.edit = [keys](std::string& s) { append(s, "\n[policy]\nplugins = [\"ALG-WB-v1\"]\n\n[alg.wb]\n" + keys); };
    return resolve(c);
  };
  CHECK(errors(wb("lambda = 1.0\n")) == 0);
  CHECK(count_text(wb("t_min_us = 5_000_000\n"), "CFG_CROSS_KEY", "X7:") == 1);
  CHECK(count_text(wb("wcet_basis = [\"just words\"]\n"), "CFG_CROSS_KEY", "X26:") == 1);
  CHECK(count_text(wb("wcet_basis = [\"CH09 design value\"]\nwcet_source = [\"DESIGN\"]\n"), "CFG_CROSS_KEY", "X26:") == 0);
  CHECK(count_text(wb("wcet_basis = [\"smith2020, table 3\"]\nwcet_source = [\"PUBLISHED\"]\n"), "CFG_CROSS_KEY", "X26:") == 0);
  CHECK(count_text(wb("wcet_basis = [\"CH9 design value\"]\nwcet_source = [\"DESIGN\"]\n"), "CFG_CROSS_KEY", "X26:") == 1);
  auto qram = [](std::string keys) {
    Case c;
    c.registry = &all_implemented();
    c.edit = [keys](std::string& s) {
      append(s, "\n[policy]\nplugins = [\"ALG-QRAM-v1\"]\n\n[radar_control]\npolicy_may_change = [\"K\", \"SHED\", \"REJECT\"]\n"
                "\n[alg.qram.aircraft]\ngamma = 1.0\nkt_s = 1.0\nkr_m = 0.0\n\n[alg.qram]\n" + keys);
    };
    return resolve(c);
  };
  CHECK(count_text(qram("periods_us = [100000, 300000, 400000]\n"), "CFG_CROSS_KEY", "X25:") == 1);
  CHECK(count_text(qram("periods_us = [100000, 100000]\n"), "CFG_CROSS_KEY", "X25:") == 1);
}

TEST_CASE("10.5.2a X26 checks a basis without a source as DESIGN and names the source it used", "[config][rules][cross]") {
  // The schema of an added policy need not fix the length of the two lists.
  std::string text;
  for (const auto& f : reg::embedded::schema_files())
    if (f.path == "schemas/config.schema.toml") text.assign(reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size());
  for (const std::string key : {"alg.wb.wcet_basis", "alg.wb.wcet_source"}) {
    const auto at = text.find("path = \"" + key + "\"");
    REQUIRE(at != text.npos);
    const auto next = text.find("[[element]]", at), len = text.find("len = \"1-1\"", at);
    REQUIRE(len < next);
    text.replace(len, 11, "len = \"0-3\"");
  }
  const auto free_length = cfg::Schema::parse(text);
  REQUIRE(free_length);
  using Found = std::vector<std::string>;
  const auto found = [&](const std::string& keys) {
    Case c;
    c.registry = &all_implemented();
    c.schema = &*free_length;
    c.edit = [keys](std::string& s) { append(s, "\n[policy]\nplugins = [\"ALG-WB-v1\"]\n\n[alg.wb]\n" + keys); };
    const Run r = resolve(c);
    INFO(r.lines());
    Found out;
    for (const cfg::Message& m : r.result.log.messages()) {
      if (m.rule != "CFG_CROSS_KEY") continue;
      CHECK(m.path == "alg.wb.wcet_basis");
      out.push_back(m.text);
    }
    return out;
  };
  CHECK(found("wcet_source = []\nwcet_basis = [\"CH09 design value\"]\n") == Found{});
  CHECK(found("wcet_source = []\nwcet_basis = [\"smith2020, table 3\"]\n") ==
        Found{"X26: element 0 does not have the form that source DESIGN requires (wcet_source has no entry for this element)"});
  // The source list ends before the basis list.
  CHECK(found("wcet_source = [\"PUBLISHED\"]\nwcet_basis = [\"smith2020, table 3\", \"\", \"just words\"]\n") ==
        Found{"X26: element 2 does not have the form that source DESIGN requires (wcet_source has no entry for this element)"});
  CHECK(found("wcet_source = [\"MEASURED\"]\nwcet_basis = [\"CH09 design value\"]\n") ==
        Found{"X26: element 0 does not have the form that source MEASURED requires"});
}
