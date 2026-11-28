// SPDX-License-Identifier: MIT
#include "gui/panels/results/run_files.hpp"

#include <algorithm>
#include <system_error>
#include <utility>

#include "gui/replay/run_files.hpp"
#include "log/run_folder.hpp"

namespace sim::gui::results {

namespace fs = std::filesystem;

namespace {

FileText read_text(const fs::path& p) {
  FileText f;
  std::optional<std::string> bytes = replay::read_whole_file(p);
  if (!bytes) {
    std::error_code ec;
    f.unreadable = fs::exists(p, ec) || (ec && ec != std::errc::no_such_file_or_directory);
    return f;
  }
  f.present = true;
  f.bytes = std::move(*bytes);
  return f;
}

std::int64_t time_count(const fs::path& p, std::error_code& ec) {
  const fs::file_time_type t = fs::last_write_time(p, ec);
  return ec ? 0 : static_cast<std::int64_t>(t.time_since_epoch().count());
}

}  // namespace

DoneFile parse_done(std::string_view bytes) {
  DoneFile d;
  d.present = true;
  if (std::optional<replay::DoneLines> l = replay::parse_done(bytes)) {
    d.status = std::move(l->status);
    d.result_hash = std::move(l->result_hash);
    d.manifest_sha256 = std::move(l->manifest_sha256);
    d.well_formed = true;
  } else {
    const auto lines = std::count(bytes.begin(), bytes.end(), '\n') + (!bytes.empty() && bytes.back() != '\n');
    d.format_issue = lines == 3 ? "invalid status or checksum field" :
                                  "expected 3 lines, found " + std::to_string(lines);
  }
  return d;
}

std::string display_path(const fs::path& path) {
  std::error_code ec;
  const auto absolute = fs::absolute(path, ec);
  return replay::path_to_utf8(ec ? path : absolute.lexically_normal());
}

RunFiles load_run_files(const fs::path& dir) {
  RunFiles r;
  r.folder = replay::path_to_utf8(dir);
  if (std::optional<std::string> done = replay::read_whole_file(dir / "DONE")) r.done = parse_done(*done);
  r.manifest_json = read_text(dir / "manifest.json");
  if (r.manifest_json.present) {
    serial::JsonParseResult p = serial::parse_json(r.manifest_json.bytes);
    if (p.ok && p.value.is_object()) {
      r.manifest = std::move(p.value);
    } else if (p.ok) {
      r.manifest_error = "expected a run record object";
    } else {
      r.manifest_error = "line " + std::to_string(p.error.line) + ", column " + std::to_string(p.error.column) +
                         ": " + p.error.message;
    }
    if (r.done.well_formed) r.manifest_hash_differs = replay::sha256_hex(r.manifest_json.bytes) != r.done.manifest_sha256;
    if (r.done.well_formed && !r.manifest_hash_differs && r.manifest) {
      r.done_contradiction = log::done_contradiction(
          log::DoneLines{r.done.status, r.done.result_hash, r.done.manifest_sha256}, *r.manifest);
    }
  }
  r.summary = read_text(dir / "summary.csv");
  r.targets = read_text(dir / "targets.csv");
  r.tracks = read_text(dir / "tracks.csv");
  r.model_card_md = read_text(dir / "model_card.md");
  std::error_code ec;
  r.model_card_tex = fs::is_regular_file(dir / "model_card.tex", ec);
  return r;
}

FolderStamp folder_stamp(const fs::path& dir) {
  FolderStamp s;
  std::error_code ec;
  const fs::path done = dir / "DONE";
  const fs::path man = dir / "manifest.json";
  if (const std::uintmax_t n = fs::file_size(done, ec); !ec) {
    s.done_size = static_cast<std::int64_t>(n);
    s.done_time = time_count(done, ec);
  }
  ec.clear();
  if (const std::uintmax_t n = fs::file_size(man, ec); !ec) {
    s.manifest_size = static_cast<std::int64_t>(n);
    s.manifest_time = time_count(man, ec);
  }
  ec.clear();
  constexpr std::array names{"summary.csv", "targets.csv", "tracks.csv", "events.csv", "eval_events.csv", "config.resolved.toml"};
  for (std::size_t i = 0; i < names.size(); ++i) s.report_times[i] = time_count(dir / names[i], ec);
  s.directory_time = time_count(dir, ec);
  s.card_md = fs::is_regular_file(dir / "model_card.md", ec);
  ec.clear();
  s.card_tex = fs::is_regular_file(dir / "model_card.tex", ec);
  return s;
}

bool FolderWatch::due(const std::string& folder, std::int64_t wall_us) {
  if (folder != folder_) {
    folder_ = folder;
    stamp_ = folder_stamp(replay::path_from_utf8(folder));
    checked_us_ = wall_us;
    return true;
  }
  if (wall_us - checked_us_ < kCheckPeriodUs) return false;
  checked_us_ = wall_us;
  const FolderStamp now = folder_stamp(replay::path_from_utf8(folder));
  if (now == stamp_) return false;
  stamp_ = now;
  return true;
}

}  // namespace sim::gui::results
