// SPDX-License-Identifier: MIT
// tests/unit/logs/test_level.cpp. INF-LOGLEVEL-v1 (CH12 12.1a): effective level, file sets, events and warning
// filters, the logging.level tokens.
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "core/records/log_schema.hpp"
#include "log/level.hpp"

using sim::log::LogLevel;
namespace rec = sim::core::records;

TEST_CASE("effective level of CH12 12.1a.2 (TST-LOG-004 campaign case)", "[logs][level][TST-LOG-004]") {
  sim::log::LoggingConfig cfg;   // defaults: L1, n_dr = 2; detail runs take the internal constant L3
  CHECK(sim::log::effective_level(cfg, std::nullopt) == LogLevel::L1);
  for (std::uint32_t r = 0; r < 5; ++r) {
    INFO("run " << r);
    const LogLevel l = sim::log::effective_level(cfg, sim::log::CampaignRunPos{false, r, 0});
    CHECK(l == (r < 2 ? LogLevel::L3 : LogLevel::L1));
  }
  for (std::uint32_t r = 100; r < 105; ++r) {   // run_index_base = 100
    const LogLevel l = sim::log::effective_level(cfg, sim::log::CampaignRunPos{false, r, 100});
    CHECK(l == (r < 102 ? LogLevel::L3 : LogLevel::L1));
  }
  CHECK(sim::log::effective_level(cfg, sim::log::CampaignRunPos{true, 0, 0}) == LogLevel::L1);   // stage 2
  CHECK(sim::log::kDetailLevel == LogLevel::L3);   // logging.detail_level, CH12 12.1a internal constants
  cfg.level = LogLevel::L2;
  CHECK(sim::log::effective_level(cfg, sim::log::CampaignRunPos{false, 0, 0}) == LogLevel::L3);
  cfg.level = LogLevel::L3;
  CHECK(sim::log::effective_level(cfg, sim::log::CampaignRunPos{false, 0, 0}) == LogLevel::L3);
  cfg.detail_runs_per_cell = 0;
  cfg.level = LogLevel::L0;
  CHECK(sim::log::effective_level(cfg, sim::log::CampaignRunPos{false, 0, 0}) == LogLevel::L0);
}

TEST_CASE("file sets of CH12 12.1a.1 per level", "[logs][level][TST-LOG-004]") {
  auto files = [](LogLevel l, bool gospa) {
    sim::log::FileSetSwitches sw;
    sw.gospa_enable = gospa;
    std::set<std::string> s;
    for (const rec::FileSchema& f : rec::log_schemas()) {
      if (sim::log::file_in_level(f.id, l, sw)) s.insert(std::string(f.file));
    }
    return s;
  };
  const std::set<std::string> l0 = {"summary.csv", "quant.csv", "targets.csv"};
  std::set<std::string> l1 = l0;
  l1.insert({"tracks.csv", "events.csv", "eval_events.csv"});
  std::set<std::string> l2 = l1;
  l2.insert({"looks.csv", "truth.csv", "grid_err.csv"});
  std::set<std::string> l3 = l2;
  l3.insert({"dwells.csv", "detections.csv", "updates.csv"});
  CHECK(files(LogLevel::L0, false) == l0);
  CHECK(files(LogLevel::L1, false) == l1);
  CHECK(files(LogLevel::L2, false) == l2);
  CHECK(files(LogLevel::L3, false) == l3);
  std::set<std::string> l2g = l2;
  l2g.insert("gospa.csv");
  CHECK(files(LogLevel::L2, true) == l2g);
  CHECK(files(LogLevel::L1, true) == l1);   // gospa.csv is an L2 file
  CHECK(rec::log_schemas().size() == 13);   // CH12 12.2.5: the thirteen CSV logs
}

TEST_CASE("events.csv and warning filters of CH12 12.3.2", "[logs][level]") {
  CHECK(sim::log::event_min_level("RUN_START") == LogLevel::L1);
  CHECK(sim::log::event_min_level("TRACK_DELETE") == LogLevel::L1);
  CHECK(sim::log::event_min_level("JOB_DISCARD") == LogLevel::L2);
  CHECK(sim::log::event_min_level("RELOOK_CREATE") == LogLevel::L2);
  CHECK(sim::log::event_min_level("LOOK_END") == LogLevel::L3);
  CHECK(sim::log::event_min_level("PDEST_UPDATE") == LogLevel::L3);
  CHECK_FALSE(sim::log::event_min_level("EVAL_TICK").has_value());
  for (const char* hf : {"W-NUMBOUND", "W-SAMEBIN", "W-MONODOMAIN", "W-BACKPRED"}) {
    CHECK(sim::log::warn_min_level(hf) == LogLevel::L3);
  }
  for (const char* w : {"W-CUEDUP", "W-PDEST", "W-POINTFOV", "W-POINTRMIN", "W-PLG", "W-UNCUED", "W-CUEOUTCOV",
                        "W-EVLBWCLAMP", "W-EVLRMIN", "W-NEESPD"}) {
    CHECK(sim::log::warn_min_level(w) == LogLevel::L1);
  }
  CHECK_FALSE(sim::log::warn_min_level("W-CFGINACTIVE").has_value());   // validation class: CFG_WARNING rows only
}

TEST_CASE("the logging.level tokens", "[logs][level]") {
  CHECK(sim::log::parse_level("L2") == LogLevel::L2);
  CHECK_FALSE(sim::log::parse_level("L4").has_value());
  CHECK(sim::log::level_token(LogLevel::L0) == "L0");
}
