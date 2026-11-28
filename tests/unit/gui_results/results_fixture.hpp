// SPDX-License-Identifier: MIT
// A sample run folder for the RESULTS, MANIFEST and MODEL-CARD tests and the visual check: the TV-LOG-006 manifest
// (CH12 12.7.7) with the fields the screens read (config.resolved run.end_us, two validation messages), its DONE, a
// summary.csv with metric, count and WARN_COUNT rows, a targets.csv with every final state
// and cause, a tracks.csv with primary, redundant and false tracks, and the model card of the manifest (sim_log
// make_run_card). Headers are the CH12 schema headers; every cell is the INF-SERIAL-v1 text.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

namespace grt {

std::filesystem::path data_dir();
// A fresh empty folder <build>/gui_results_test_out/<name>.
std::filesystem::path fresh_dir(std::string_view name);
std::string read_file(const std::filesystem::path& p);
void write_file(const std::filesystem::path& p, std::string_view bytes);
std::string to_utf8(const std::filesystem::path& p);

struct SampleOptions {
  int n_targets = 14;
  sim::Time t_end = 120'000'000;
  bool card_md = true;
  bool card_tex = false;
  bool tracks = true;          // tracks.csv (L1 and above)
  std::string status = "OK";
};

struct SampleRun {
  std::filesystem::path dir;
  std::string manifest;        // manifest.json bytes
  std::string summary, targets, tracks;   // CSV bytes as written
  std::string result_hash;
};

SampleRun write_sample_run(const std::filesystem::path& dir, const SampleOptions& o = {});

// A CSV log of one CH12 schema: the schema's header row and one row per entry, each entry naming the cells it fills.
using CsvCells = std::vector<std::pair<std::string_view, std::string>>;
std::string schema_csv(std::uint16_t file_id, const std::vector<CsvCells>& rows);

}  // namespace grt
