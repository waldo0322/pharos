// SPDX-License-Identifier: MIT
// "Export plot data" of CH13 13.2.12: the series of a plot written as CSV files (INF-SERIAL-v1, columns t_us and the
// series value) with a JSON sidecar of the same name (result_hash, config_hash, spec_version, view), under
//     <out_root>/gui_export/h<hash12>/<scenario_id>_s<M>-r<run>_<screen_id>_<series_token>.csv
// h<hash12> is the prefix of EQ-13-006 (the first 12 digits of H_cfg, manifest config.hash_cell), <run> has at least
// five digits (CH12 12.1.1), <screen_id> is the screen ID token and <series_token> a fixed English name in the record
// token form (00 0.6.1a). The files hold no user name and no path. An existing file of the same name is replaced only
// after the user confirmed it: plan_export() reports which exist, write_export() writes. Any screen can export its
// plots with these functions (RESULTS, RESOURCES, TARGET-DETAIL).
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/screen_id.hpp"

namespace sim::gui::results {

// The run identity the file names and the sidecar take (from the run's manifest and DONE).
struct ExportIdentity {
  std::string result_hash;    // 64 lower-case hex digits (DONE result_hash)
  // SPEC-GAP: the sidecar's config_hash is read as manifest config.hash (h_cfg of CH02 EQ-02-002, the member of the
  // same name); the folder prefix uses H_cfg (config.hash_cell) as EQ-13-006 says.
  std::string config_hash;    // manifest config.hash (64 hex)
  std::string h_cfg;          // manifest config.hash_cell = H_cfg of CH10 EQ-10-003 (64 hex), for h<hash12>
  std::string spec_version;   // manifest tool.spec_version
  std::string scenario_id;    // manifest run.scenario_id
  std::string master_seed;    // manifest run.master_seed (decimal text)
  std::uint32_t run_index = 0;
};

enum class ExportView : std::uint8_t { OPERATOR, ANALYST };  // truth display off / on (13.3.2)
std::string_view to_token(ExportView v) noexcept;

// One point of a series: an integer (counts, Time) or a binary64 value; monostate writes an empty cell.
using SeriesValue = std::variant<std::monostate, std::int64_t, double>;
struct SeriesPoint {
  Time t_us = 0;
  SeriesValue value;
};
struct Series {
  std::string token;                 // record-token form, e.g. COVERED_TARGETS
  std::vector<SeriesPoint> points;   // t ascending
};

// ^[A-Z][A-Z0-9]*(_[A-Z0-9]+)*$ (record token of 00 0.6.1a).
bool is_series_token(std::string_view s) noexcept;

// <out_root>/gui_export/h<hex12(H_cfg)>; nullopt for an empty root or an H_cfg that is not 64 lower-case hex digits.
std::optional<std::filesystem::path> export_folder(std::string_view out_root_utf8, std::string_view h_cfg);
// <scenario_id>_s<M>-r<run>_<screen_id>_<series_token> (no extension); nullopt when a part is outside its form.
std::optional<std::string> export_stem(const ExportIdentity& id, ScreenId screen, std::string_view series_token);

// The CSV bytes: header "t_us,value", one row per point, integers in decimal, reals by EQ-12-001, LF line ends.
// SPEC-GAP: 13.2.12 names the value column only as "series value column"; it is called "value".
// nullopt when a real value is NaN or infinite (INF-SERIAL-v1 writes finite values only).
std::optional<std::string> series_csv(const Series& s);
// The JSON sidecar of CH12 12.2.3: {"result_hash", "config_hash", "spec_version", "view"} in that order.
std::string sidecar_json(const ExportIdentity& id, ExportView view);

struct ExportFile {
  std::filesystem::path path;
  bool exists = false;   // a file of that name is there (the screen asks before replacing it)
};
struct ExportPlan {
  std::vector<ExportFile> files;   // per series: the .csv, then the .json
  std::string error;               // why nothing can be written ("" when the plan is complete)
  bool ok() const noexcept { return error.empty() && !files.empty(); }
  bool any_exists() const noexcept;
};
ExportPlan plan_export(std::string_view out_root_utf8, const ExportIdentity& id, ScreenId screen,
                       std::span<const Series> series);

std::string series_label(std::string_view token);

struct ListedSeries {
  std::string name;
  std::vector<std::filesystem::path> files;
  std::string state;
  bool attributed = false;
};
std::vector<ListedSeries> discover_exports(const std::filesystem::path& folder, const ExportIdentity& id,
                                           std::string& error);

struct ExportResult {
  // Verified against the destinations after rollback. Includes any surviving backups.
  bool originals_restored = false;
  std::string blocked_file;  // Sharing violation while replacing an existing file.
  std::string recovery;
  std::size_t written = 0;   // files
  std::string error;         // first failure (English, with the file name only)
  bool ok() const noexcept { return error.empty(); }
};
// Writes every file of the plan (each as <name>.part, then renamed over the old file: the CH12 12.2.7 rule for files
// outside a run folder). The plan must come from the same identity and series. A value that is absent is written as
// JSON null in the sidecar.
ExportResult write_export(const ExportPlan& plan, const ExportIdentity& id, ExportView view,
                          std::span<const Series> series);

}  // namespace sim::gui::results
