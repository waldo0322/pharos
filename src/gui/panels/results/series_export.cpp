// SPDX-License-Identifier: MIT
#include "gui/panels/results/series_export.hpp"

#include <algorithm>
#include <array>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fstream>
#include <system_error>
#include <map>
#include <set>

#include "core/serial/csv.hpp"
#include "core/serial/json.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::results {

namespace fs = std::filesystem;

namespace {

bool is_hex64(std::string_view s) noexcept {
  if (s.size() != 64) return false;
  for (const char c : s) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

bool is_upper_or_digit(char c) noexcept { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

// Characters a scenario ID may bring into a file name (the SCN form of 00 0.6.1a uses only A-Z, 0-9 and '-').
bool is_name_part(std::string_view s) noexcept {
  if (s.empty()) return false;
  for (const char c : s) {
    if (!(is_upper_or_digit(c) || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.')) return false;
  }
  return s.front() != '.';
}

bool is_decimal(std::string_view s) noexcept {
  if (s.starts_with('-')) { s.remove_prefix(1); if (s == "0") return false; }
  if (s.empty() || (s.size() > 1 && s.front() == '0')) return false;
  for (const char c : s) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

bool write_stage(const fs::path& path, const std::string& bytes) {
  std::ofstream stream(path, std::ios::binary);
  stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  stream.close();
  return static_cast<bool>(stream);
}

}  // namespace

std::string_view to_token(ExportView v) noexcept { return v == ExportView::ANALYST ? "ANALYST" : "OPERATOR"; }

bool is_series_token(std::string_view s) noexcept {
  if (s.empty() || !(s.front() >= 'A' && s.front() <= 'Z')) return false;
  bool after_underscore = false;
  for (const char c : s) {
    if (c == '_') {
      if (after_underscore) return false;
      after_underscore = true;
    } else if (is_upper_or_digit(c)) {
      after_underscore = false;
    } else {
      return false;
    }
  }
  return !after_underscore;
}

std::optional<fs::path> export_folder(std::string_view out_root_utf8, std::string_view h_cfg) {
  if (out_root_utf8.empty() || !is_hex64(h_cfg)) return std::nullopt;
  return replay::path_from_utf8(out_root_utf8) / "gui_export" / ("h" + std::string(h_cfg.substr(0, 12)));
}

std::optional<std::string> export_stem(const ExportIdentity& id, ScreenId screen, std::string_view series_token) {
  if (!is_name_part(id.scenario_id) || !is_decimal(id.master_seed) || !is_series_token(series_token)) {
    return std::nullopt;
  }
  std::string run = std::to_string(id.run_index);
  if (run.size() < 5) run.insert(0, 5 - run.size(), '0');
  std::string s = id.scenario_id;
  s += "_s";
  s += id.master_seed;
  s += "-r";
  s += run;
  s += '_';
  s += screen_info(screen).token;
  s += '_';
  s += series_token;
  return s;
}

std::optional<std::string> series_csv(const Series& s) {
  const std::array<std::string_view, 2> names{"t_us", "value"};
  std::string out = serial::csv_header(names);
  serial::CsvRow row;
  for (const SeriesPoint& p : s.points) {
    row.clear();
    row.add_int(p.t_us);
    if (const auto* i = std::get_if<std::int64_t>(&p.value)) {
      row.add_int(*i);
    } else if (const auto* x = std::get_if<double>(&p.value)) {
      if (!row.add_float(*x)) return std::nullopt;
    } else {
      row.add_absent();
    }
    out += row.finish();
  }
  return out;
}

std::string sidecar_json(const ExportIdentity& id, ExportView view) {
  auto text_or_null = [](const std::string& s) { return s.empty() ? serial::Value::null() : serial::Value::string(s); };
  serial::Value o = serial::Value::object();
  o.set("result_hash", text_or_null(id.result_hash));
  o.set("config_hash", text_or_null(id.config_hash));
  o.set("spec_version", text_or_null(id.spec_version));
  o.set("view", serial::Value::string(std::string(to_token(view))));
  std::string out;
  serial::write_json(o, out);
  return out;
}

bool ExportPlan::any_exists() const noexcept {
  for (const ExportFile& f : files) {
    if (f.exists) return true;
  }
  return false;
}

ExportPlan plan_export(std::string_view out_root_utf8, const ExportIdentity& id, ScreenId screen,
                       std::span<const Series> series) {
  ExportPlan plan;
  if (series.empty()) {
    plan.error = "no series";
    return plan;
  }
  const std::optional<fs::path> folder = export_folder(out_root_utf8, id.h_cfg);
  if (!folder) {
    plan.error = out_root_utf8.empty() ? "no output root" : "no configuration hash";
    return plan;
  }
  for (const Series& s : series) {
    const std::optional<std::string> stem = export_stem(id, screen, s.token);
    if (!stem) {
      plan.error = "no file name for series " + s.token;
      plan.files.clear();
      return plan;
    }
    for (const char* ext : {".csv", ".json"}) {
      ExportFile f;
      f.path = *folder / replay::path_from_utf8(*stem + ext);
      std::error_code ec;
      f.exists = fs::exists(f.path, ec);
      plan.files.push_back(std::move(f));
    }
  }
  return plan;
}

ExportResult write_export(const ExportPlan& plan, const ExportIdentity& id, ExportView view,
                          std::span<const Series> series) {
  ExportResult r;
  if (!plan.ok() || plan.files.size() != 2 * series.size()) {
    r.error = plan.error.empty() ? "the plan does not match the series" : plan.error;
    return r;
  }
  std::error_code ec;
  fs::create_directories(plan.files.front().path.parent_path(), ec);
  if (ec) {
    r.error = "Cannot create the export folder · " + replay::path_to_utf8(plan.files.front().path.parent_path());
    r.recovery = "No destination files were changed.";
    return r;
  }
  const auto dir = plan.files.front().path.parent_path();
  // Directory creation is exclusive across writers on the same volume.
  const auto stage = dir / ".pharos-export-pending";
  if (!fs::create_directory(stage, ec)) {
    r.error = "Export staging directory in use or unavailable: " + replay::path_to_utf8(stage);
    r.recovery = "No destination files were changed.";
    return r;
  }
  struct Item {
    fs::path dest, staged, backup;
    bool backed_up = false, installed = false;
    std::string published_hash;
  };
  std::vector<Item> items;
  std::set<fs::path> destinations;
  // Capture the pre-publication bytes under the writer lock. A failed rename alone cannot
  // tell the reader which version is now present at each destination.
  std::vector<std::optional<std::string>> original_hashes;
  for (const auto& file : plan.files) {
    const auto bytes = file.exists ? replay::read_whole_file(file.path) : std::nullopt;
    original_hashes.push_back(bytes ? std::optional(replay::sha256_hex(*bytes)) : std::nullopt);
  }
  const auto sidecar = sidecar_json(id, view);
  for (std::size_t i = 0; i < plan.files.size(); ++i) {
    const auto& file = plan.files[i];
    if (!destinations.insert(file.path).second || file.path.parent_path() != dir ||
        (fs::exists(file.path, ec) && (!file.exists || !fs::is_regular_file(fs::symlink_status(file.path, ec))))) {
      r.error = "Export destination changed or is unavailable: " + replay::path_to_utf8(file.path);
      break;
    }
    items.push_back({file.path, stage / std::to_string(i), stage / ("original-" + std::to_string(i))});
    const auto bytes = i % 2 ? std::optional(sidecar) : series_csv(series[i / 2]);
    if (bytes) items.back().published_hash = replay::sha256_hex(*bytes);
    if (!bytes || !write_stage(items.back().staged, *bytes)) {
      r.error = "Could not stage " + replay::path_to_utf8(file.path);
      break;
    }
  }
  for (std::size_t i = 0; r.ok() && i < items.size(); ++i) {
    auto& item = items[i];
    if (plan.files[i].exists && fs::is_regular_file(fs::symlink_status(item.dest, ec))) {
      fs::rename(item.dest, item.backup, ec);
      if (ec) {
        if (ec.value() == ERROR_SHARING_VIOLATION || ec.value() == ERROR_LOCK_VIOLATION)
          r.blocked_file = replay::path_to_utf8(item.dest.filename());
        const auto reason = ec == std::errc::permission_denied || ec.value() == ERROR_SHARING_VIOLATION ?
            "the file is open or access was denied" : "system error " + std::to_string(ec.value());
        r.error = replay::path_to_utf8(item.dest.filename()) + " could not be replaced (" + reason + ").";
        break;
      }
      item.backed_up = true;
    }
    // An unconfirmed destination may appear while the preview is open. Never replace it.
    if (!MoveFileExW(item.staged.c_str(), item.dest.c_str(), MOVEFILE_WRITE_THROUGH)) {
      const auto code = GetLastError();
      r.error = replay::path_to_utf8(item.dest.filename()) + " could not be written (system error " + std::to_string(code) + ").";
      break;
    }
    item.installed = true;
  }
  const bool committed = r.ok();
  for (auto it = items.rbegin(); it != items.rend(); ++it) {
    auto& item = *it;
    auto remove = [&](const fs::path& path) {
      fs::remove(path, ec);
      if (ec) r.error += "\nRemaining file: " + replay::path_to_utf8(path);
    };
    if (!committed && item.installed) remove(item.dest);
    if (item.backed_up) {
      if (committed) remove(item.backup);
      else {
        if (!MoveFileExW(item.backup.c_str(), item.dest.c_str(), MOVEFILE_WRITE_THROUGH)) r.error += "\nOriginal retained at " + replay::path_to_utf8(item.backup);
      }
    }
    remove(item.staged);
  }
  fs::remove(stage, ec);
  if (r.ok()) {
    r.written = items.size();
  } else {
    bool restored = !committed;
    std::string details;
    for (std::size_t i = 0; i < plan.files.size(); ++i) {
      const auto& file = plan.files[i];
      const bool present = fs::exists(file.path, ec);
      const bool checked = !ec;
      const auto bytes = checked && present ? replay::read_whole_file(file.path) : std::nullopt;
      const auto hash = bytes ? replay::sha256_hex(*bytes) : std::string{};
      const bool original = bytes && original_hashes[i] && hash == *original_hashes[i];
      const bool published = bytes && i < items.size() && hash == items[i].published_hash;
      const bool expected = checked && (file.exists ? original : !present);
      const char* state = !checked ? "Status unavailable" : !present ? "Absent" : original ? "Original present" :
                          !bytes ? "Unreadable" : published ? "New export present" : "Present, version unverified";
      details += std::string(state) + " · " + replay::path_to_utf8(file.path) + "\n";
      restored &= expected;
      if (i < items.size()) {
        for (const auto& path : {items[i].backup, items[i].staged}) {
          if (fs::exists(path, ec) || ec) {
            restored = false;
            details += "Check recovery file · " + replay::path_to_utf8(path) + "\n";
          }
        }
      }
    }
    r.originals_restored = restored;
    r.recovery = restored && plan.any_exists() ? "Your earlier files are unchanged." :
                 restored ? "No export files were published." : std::move(details);
  }
  return r;
}

std::string series_label(std::string_view token) {
  if (token.starts_with("RESULTS_")) token.remove_prefix(8);
  if (token == "COVERED_TARGETS") return "Targets in coverage";
  if (token == "TRACKED_TARGETS") return "Tracked targets";
  return std::string(token);
}

std::vector<ListedSeries> discover_exports(const fs::path& folder, const ExportIdentity& id, std::string& error) {
  std::vector<ListedSeries> found;
  const auto sample = export_stem(id, ScreenId::RESULTS, "X");
  if (!sample || !is_hex64(id.config_hash) || !is_hex64(id.result_hash)) return found;
  const auto prefix = sample->substr(0, sample->size() - std::string_view("RESULTS_X").size());
  std::map<std::string, ListedSeries> groups;
  std::error_code ec;
  if (!fs::exists(folder, ec) && !ec) return found;
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const auto path = it->path();
    const auto stem = replay::path_to_utf8(path.stem());
    if (!stem.starts_with(prefix) || (path.extension() != ".json" && path.extension() != ".csv")) continue;
    groups[stem].files.push_back(path);
  }
  if (ec) error = "Could not read " + replay::path_to_utf8(folder);
  for (auto& [stem, item] : groups) {
    item.name = stem.substr(prefix.size());
    const auto bytes = replay::read_whole_file(folder / replay::path_from_utf8(stem + ".json"));
    auto doc = serial::parse_json(bytes.value_or(""));
    const auto* config = doc.value.find("config_hash");
    const auto* result = doc.value.find("result_hash");
    if (doc.ok && result && result->is_string() && config && config->is_string()) {
      if (config->as_string() != id.config_hash || result->as_string() != id.result_hash) continue;
      item.attributed = true;
      item.state = item.files.size() == 2 ? "Complete" : "Incomplete · CSV missing";
    } else item.state = "Ambiguous · identity sidecar missing or unreadable";
    std::sort(item.files.begin(), item.files.end());
    found.push_back(std::move(item));
  }
  return found;
}

}  // namespace sim::gui::results
