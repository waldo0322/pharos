// SPDX-License-Identifier: MIT
#include "gui/panels/compare/compare_folder.hpp"

#include <array>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

#include "core/records/log_schema.hpp"
#include "gui/replay/run_files.hpp"
#include "log/level.hpp"

namespace sim::gui::compare {

namespace fs = std::filesystem;
using replay::OpenError;
using replay::OpenFailure;
using serial::Value;

namespace {

OpenError fail(OpenFailure f, std::string file = {}, std::string detail = {}) {
  return OpenError{f, std::move(file), std::move(detail)};
}

const Value* member(const Value& v, std::string_view a, std::string_view b = {}) {
  const Value* m = v.find(a);
  if (m == nullptr || b.empty()) return m;
  return m->find(b);
}

const std::string* string_member(const Value* v, std::string_view name) {
  if (v == nullptr) return nullptr;
  const Value* m = v->find(name);
  return m != nullptr && m->is_string() ? &m->as_string() : nullptr;
}

// A log.files path that stays inside the run folder: relative, '/' separated, no empty, "." or ".." segment.
bool safe_relative(std::string_view p) noexcept {
  if (p.empty() || p.front() == '/' || p.find('\\') != std::string_view::npos || p.find(':') != std::string_view::npos) {
    return false;
  }
  std::size_t pos = 0;
  for (;;) {
    const std::size_t slash = p.find('/', pos);
    const std::string_view seg = p.substr(pos, slash == std::string_view::npos ? p.npos : slash - pos);
    if (seg.empty() || seg == "." || seg == "..") return false;
    if (slash == std::string_view::npos) return true;
    pos = slash + 1;
  }
}

// Resolve junctions and file links before accepting a file as evidence from this folder.
bool inside_folder(const fs::path& root, const fs::path& file) {
  std::error_code ec;
  auto child = fs::canonical(file, ec);
  if (ec || !fs::is_regular_file(child, ec)) return false;
  for (child = child.parent_path(); !child.empty();) {
    if (fs::equivalent(child, root, ec)) return true;
    const auto parent = child.parent_path();
    if (ec || parent == child) break;
    child = parent;
  }
  return false;
}

// The CSV log a log.files path names ("looks.csv"), or nothing for another file.
std::optional<core::FileId> csv_log_of(std::string_view path) { return core::records::find_log_file(path); }

// The replay requirement of the time axis (12.11.4: level rule, L2 file set and check (5)).
OpenError time_axis_check(const fs::path& dir, const std::string& level_token, const std::array<bool, core::file_id::kCount>& listed,
                          CompareFolder& out) {
  replay::RunFolder& f = out.folder;
  if (static_cast<int>(f.level) < static_cast<int>(log::LogLevel::L2)) {
    return fail(OpenFailure::LEVEL, "manifest.json", level_token);
  }
  for (const core::FileId id : replay::kRequiredL2Files) {
    if (!listed[id]) return fail(OpenFailure::FILE_SET, std::string(core::records::log_schema(id)->file));
  }
  for (const auto* name : {"config.resolved.toml", "scenario.resolved.toml"})
    if (!inside_folder(dir, dir / name)) return fail(OpenFailure::CONFIG_FILE, name);
  if (std::optional<OpenError> e = replay::resolved_files_check(dir, f.manifest, f)) return *e;
  return OpenError{};
}

}  // namespace

static OpenError read_marked_manifest(const fs::path& dir, const serial::JsonSchema& manifest_schema,
                                replay::RunFolder& f, std::string& digest, const char* marker) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return fail(OpenFailure::NOT_A_FOLDER);
  f.dir = dir;

  // (1) DONE
  if (!inside_folder(dir, dir / marker)) return fail(OpenFailure::NO_DONE, "DONE");
  const std::optional<std::string> done = replay::read_whole_file(dir / marker);
  if (!done) return fail(OpenFailure::NO_DONE, "DONE");
  const std::optional<replay::DoneLines> lines = replay::parse_done(*done);
  if (!lines) return fail(OpenFailure::DONE_FORMAT, "DONE", replay::damaged_done_detail(*done));
  f.done_status = lines->status;
  f.result_hash = lines->result_hash;
  if (f.done_status == "REJECTED") return fail(OpenFailure::REJECTED, "DONE", f.done_status);

  // (2) manifest.json: identity with DONE, JSON, schema, and the status and result hash DONE records
  if (!inside_folder(dir, dir / "manifest.json")) return fail(OpenFailure::NO_MANIFEST, "manifest.json");
  const std::optional<std::string> mbytes = replay::read_whole_file(dir / "manifest.json");
  if (!mbytes) return fail(OpenFailure::NO_MANIFEST, "manifest.json");
  if (replay::sha256_hex(*mbytes) != lines->manifest_sha256) return fail(OpenFailure::MANIFEST_HASH, "manifest.json");
  serial::JsonParseResult parsed = serial::parse_json(*mbytes);
  if (!parsed.ok) return fail(OpenFailure::MANIFEST_JSON, "manifest.json", parsed.error.message);
  const serial::SchemaResult sr = manifest_schema.validate(parsed.value);
  if (!sr.ok) return fail(OpenFailure::MANIFEST_SCHEMA, "manifest.json", sr.failure.instance_path);
  if (std::optional<std::string> at = log::done_contradiction(*lines, parsed.value)) {
    return fail(OpenFailure::DONE_MANIFEST, "DONE", std::move(*at));
  }
  f.manifest = std::move(parsed.value);
  digest = lines->manifest_sha256;
  return {};
}

OpenError read_compare_manifest(const fs::path& dir, const serial::JsonSchema& schema,
                                replay::RunFolder& folder, std::string& digest) {
  return read_marked_manifest(dir, schema, folder, digest, "DONE");
}

static OpenError check_folder_records(const fs::path& dir, const serial::JsonSchema& manifest_schema,
                                      CompareFolder& out, const char* marker) {
  out = {};
  auto& f = out.folder;
  if (auto err = read_marked_manifest(dir, manifest_schema, f, out.manifest_hash, marker); !err.ok()) return err;
  const Value* log_obj = member(f.manifest, "log");
  const std::string* level = string_member(log_obj, "level");
  const std::optional<log::LogLevel> lv = level != nullptr ? log::parse_level(*level) : std::nullopt;
  if (!lv) return fail(OpenFailure::MANIFEST_SCHEMA, "manifest.json", "/log/level");
  f.level = *lv;
  const Value& files = *member(f.manifest, "log", "files");
  std::array<bool, core::file_id::kCount> listed{};
  for (const Value& e : files.as_array()) {
    if (const std::optional<core::FileId> id = csv_log_of(e.find("path")->as_string())) listed[*id] = true;
  }
  // The two files of the summary comparison and the per-target table (written at every level, CH12 12.1a.2).
  for (const core::FileId id : {core::file_id::kSummary, core::file_id::kTargets}) {
    if (!listed[id]) return fail(OpenFailure::FILE_SET, std::string(core::records::log_schema(id)->file));
  }

  // (3) every file of log.files, content hash
  for (const Value& e : files.as_array()) {
    const std::string& path = e.find("path")->as_string();
    if (!safe_relative(path) || !inside_folder(dir, dir / replay::path_from_utf8(path))) return fail(OpenFailure::FILE_MISSING, path);
    std::optional<std::string> bytes = replay::read_whole_file(dir / replay::path_from_utf8(path));
    if (!bytes) return fail(OpenFailure::FILE_MISSING, path);
    if (replay::sha256_hex(*bytes) != e.find("sha256_content")->as_string()) return fail(OpenFailure::FILE_HASH, path);
    if (const std::optional<core::FileId> id = csv_log_of(path)) f.csv[*id] = std::move(bytes);
  }

  // (4) schema MAJOR of every CSV log the folder holds
  const Value* csv_versions = member(f.manifest, "schemas", "csv");
  for (const Value& e : files.as_array()) {
    const std::string& path = e.find("path")->as_string();
    const std::optional<core::FileId> id = csv_log_of(path);
    if (!id) continue;
    const core::records::FileSchema& s = *core::records::log_schema(*id);
    const std::optional<std::uint32_t> mine = replay::version_major(s.version);
    const std::string* in_schemas = string_member(csv_versions, s.schema);
    const std::string* in_entry = string_member(&e, "schema");
    for (const std::string* v : {in_schemas, in_entry}) {
      if (v == nullptr || replay::version_major(*v) != mine) {
        return fail(OpenFailure::SCHEMA_MAJOR, path, v != nullptr ? *v : std::string());
      }
    }
  }

  out.time_axis_block = time_axis_check(dir, *level, listed, out);
  out.time_axis = out.time_axis_block.ok();
  return OpenError{};
}

OpenError check_compare_folder(const fs::path& dir, const serial::JsonSchema& schema, CompareFolder& out) {
  return check_folder_records(dir, schema, out, "DONE");
}

OpenError check_staging_folder(const fs::path& dir, const serial::JsonSchema& schema, CompareFolder& out) {
  std::error_code ec;
  const auto* marker = fs::is_regular_file(dir / "DONE", ec) ? "DONE" : "DONE.part";
  return check_folder_records(dir, schema, out, marker);
}

}  // namespace sim::gui::compare
