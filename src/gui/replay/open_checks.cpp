// SPDX-License-Identifier: MIT
#include "gui/replay/open_checks.hpp"

#include <algorithm>
#include <charconv>
#include <system_error>
#include <vector>

#include "core/records/log_schema.hpp"
#include "core/registry/embedded.hpp"
#include "gui/model/strings.hpp"
#include "gui/replay/run_files.hpp"
#include "log/level.hpp"

namespace sim::gui::replay {

namespace fs = std::filesystem;
using core::records::FileSchema;
using serial::Value;

namespace {

struct FailureName {
  OpenFailure f;
  std::string_view token;
  std::string_view key;
};
constexpr FailureName kFailures[] = {
    {OpenFailure::NONE, "NONE", K("replay.error.none")},
    {OpenFailure::NOT_A_FOLDER, "NOT_A_FOLDER", K("replay.error.not_a_folder")},
    {OpenFailure::NO_DONE, "NO_DONE", K("replay.error.no_done")},
    {OpenFailure::DONE_FORMAT, "DONE_FORMAT", K("replay.error.done_format")},
    {OpenFailure::REJECTED, "REJECTED", K("replay.error.rejected")},
    {OpenFailure::NO_MANIFEST, "NO_MANIFEST", K("replay.error.no_manifest")},
    {OpenFailure::MANIFEST_HASH, "MANIFEST_HASH", K("replay.error.manifest_hash")},
    {OpenFailure::MANIFEST_JSON, "MANIFEST_JSON", K("replay.error.manifest_json")},
    {OpenFailure::MANIFEST_SCHEMA, "MANIFEST_SCHEMA", K("replay.error.manifest_schema")},
    {OpenFailure::DONE_MANIFEST, "DONE_MANIFEST", K("replay.error.done_manifest")},
    {OpenFailure::LEVEL, "LEVEL", K("replay.error.level")},
    {OpenFailure::FILE_SET, "FILE_SET", K("replay.error.file_set")},
    {OpenFailure::FILE_MISSING, "FILE_MISSING", K("replay.error.file_missing")},
    {OpenFailure::FILE_HASH, "FILE_HASH", K("replay.error.file_hash")},
    {OpenFailure::SCHEMA_MAJOR, "SCHEMA_MAJOR", K("replay.error.schema_major")},
    {OpenFailure::CONFIG_FILE, "CONFIG_FILE", K("replay.error.config_file")},
};

const FailureName& name_of(OpenFailure f) noexcept {
  for (const FailureName& n : kFailures) {
    if (n.f == f) return n;
  }
  return kFailures[0];
}

OpenError fail(OpenFailure f, std::string file = {}, std::string detail = {}) {
  return OpenError{f, std::move(file), std::move(detail)};
}

}  // namespace

// parse_done owns acceptance and returns no diagnostic. Describe the malformed
// marker only after that parser rejects it, without using its contents as UI text.
std::string damaged_done_detail(std::string_view bytes) {
  const auto lines = std::count(bytes.begin(), bytes.end(), '\n') + (!bytes.empty() && !bytes.ends_with('\n'));
  if (lines != 3) return "DONE is damaged (expected 3 lines, found " + std::to_string(lines) + ").";
  if (!bytes.ends_with('\n')) return "DONE is damaged (the last line is incomplete).";
  constexpr std::string_view keys[] = {"status=", "result_hash=", "manifest_sha256="};
  std::string_view values[3];
  for (int i = 0; i < 3; ++i) {
    const auto end = bytes.find('\n');
    const auto line = bytes.substr(0, end);
    if (!line.starts_with(keys[i]))
      return "DONE is damaged (line " + std::to_string(i + 1) + " has an unexpected field).";
    values[i] = line.substr(keys[i].size());
    bytes.remove_prefix(end + 1);
  }
  const auto hash = [](std::string_view s) {
    return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == s.npos;
  };
  if (values[0] == "REJECTED") {
    if (!values[1].empty()) return "DONE is damaged (a rejected run contains a result hash).";
  } else if (!hash(values[1])) return "DONE is damaged (the result hash is invalid).";
  if (!hash(values[2])) return "DONE is damaged (the manifest hash is invalid).";
  return "DONE is damaged (line 1 has an unrecognized run status).";
}

namespace {

const Value* member(const Value& v, std::string_view a, std::string_view b = {}) {
  const Value* m = v.find(a);
  if (m == nullptr || b.empty()) return m;
  return m->find(b);
}

const std::string* string_member(const Value& v, std::string_view name) {
  const Value* m = v.find(name);
  return m != nullptr && m->is_string() ? &m->as_string() : nullptr;
}

// A log.files path that stays inside the run folder: relative, '/' separated, no empty, "." or ".." segment.
bool safe_relative(std::string_view p) noexcept {
  if (p.empty() || p.front() == '/' || p.find('\0') != p.npos ||
      p.find('\\') != p.npos || p.find(':') != p.npos) {
    return false;
  }
  std::size_t pos = 0;
  while (pos <= p.size()) {
    const std::size_t slash = p.find('/', pos);
    const std::string_view seg = p.substr(pos, slash == std::string_view::npos ? p.npos : slash - pos);
    if (seg.empty() || seg == "." || seg == "..") return false;
    if (slash == std::string_view::npos) break;
    pos = slash + 1;
  }
  return true;
}

// Resolve links and directory junctions before reading an artifact from a recording.
std::optional<std::string> read_artifact(const fs::path& root, std::string_view name) {
  if (!safe_relative(name)) return {};
  std::error_code ec;
  const auto base = fs::canonical(root, ec);
  if (ec) return {};
  const auto file = fs::canonical(base / path_from_utf8(name), ec);
  if (ec) return {};
  const auto relative = file.lexically_relative(base);
  if (relative.empty() || relative.is_absolute() || *relative.begin() == "..") return {};
  return read_whole_file(file);
}

// The CSV log a log.files path names ("looks.csv"), or nothing for another file.
std::optional<core::FileId> csv_log_of(std::string_view path) { return core::records::find_log_file(path); }

}  // namespace

std::string_view to_token(OpenFailure f) noexcept { return name_of(f).token; }
std::string_view message_key(OpenFailure f) noexcept { return name_of(f).key; }

std::uint64_t RunFolder::csv_bytes() const noexcept {
  std::uint64_t n = 0;
  for (const std::optional<std::string>& c : csv) n += c ? c->size() : 0;
  return n;
}

std::optional<serial::JsonSchema> embedded_manifest_schema(std::string* error) {
  for (const core::registry::embedded::EmbeddedFile& f : core::registry::embedded::schema_files()) {
    if (f.path != "schemas/manifest.schema.json") continue;
    const std::string_view text(reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size());
    const serial::JsonParseResult doc = serial::parse_json(text);
    if (!doc.ok) {
      if (error != nullptr) *error = "embedded manifest schema is not JSON: " + doc.error.message;
      return std::nullopt;
    }
    serial::SchemaFailure sf;
    std::optional<serial::JsonSchema> s = serial::JsonSchema::compile(doc.value, &sf);
    if (!s && error != nullptr) *error = "embedded manifest schema does not compile: " + sf.detail;
    return s;
  }
  if (error != nullptr) *error = "schemas/manifest.schema.json is not embedded";
  return std::nullopt;
}

std::optional<std::uint32_t> version_major(std::string_view version) noexcept {
  const std::size_t dot = version.find('.');
  if (dot == std::string_view::npos || dot == 0 || dot + 1 >= version.size()) return std::nullopt;
  std::uint32_t major = 0;
  std::uint32_t minor = 0;
  const char* b = version.data();
  const auto r1 = std::from_chars(b, b + dot, major);
  const auto r2 = std::from_chars(b + dot + 1, b + version.size(), minor);
  if (r1.ec != std::errc{} || r1.ptr != b + dot || r2.ec != std::errc{} || r2.ptr != b + version.size()) {
    return std::nullopt;
  }
  return major;
}

OpenError check_run_folder(const fs::path& dir, const serial::JsonSchema& manifest_schema, RunFolder& out) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return fail(OpenFailure::NOT_A_FOLDER);
  out = RunFolder{};
  out.dir = fs::canonical(dir, ec);
  if (ec) return fail(OpenFailure::NOT_A_FOLDER);

  // (1) DONE
  const std::optional<std::string> done = read_artifact(out.dir, "DONE");
  if (!done) return fail(OpenFailure::NO_DONE, "DONE");
  const std::optional<DoneLines> lines = parse_done(*done);
  if (!lines) return fail(OpenFailure::DONE_FORMAT, "DONE", damaged_done_detail(*done));
  out.done_status = lines->status;
  out.result_hash = lines->result_hash;
  if (out.done_status == "REJECTED") return fail(OpenFailure::REJECTED, "DONE", out.done_status);

  // (2) manifest.json: identity with DONE, JSON, schema, and the status and result hash DONE records
  const std::optional<std::string> mbytes = read_artifact(out.dir, "manifest.json");
  if (!mbytes) return fail(OpenFailure::NO_MANIFEST, "manifest.json");
  if (sha256_hex(*mbytes) != lines->manifest_sha256) return fail(OpenFailure::MANIFEST_HASH, "manifest.json");
  out.manifest_hash = lines->manifest_sha256;
  serial::JsonParseResult parsed = serial::parse_json(*mbytes);
  if (!parsed.ok) return fail(OpenFailure::MANIFEST_JSON, "manifest.json", parsed.error.message);
  const serial::SchemaResult sr = manifest_schema.validate(parsed.value);
  if (!sr.ok) return fail(OpenFailure::MANIFEST_SCHEMA, "manifest.json", sr.failure.instance_path);
  if (std::optional<std::string> at = log::done_contradiction(*lines, parsed.value)) {
    return fail(OpenFailure::DONE_MANIFEST, "DONE", std::move(*at));
  }
  out.manifest = std::move(parsed.value);
  const Value& m = out.manifest;

  // Effective level (12.11.4: L1 or lower is refused) and the minimum file set.
  const std::string* level = string_member(*member(m, "log"), "level");
  const std::optional<log::LogLevel> lv = level != nullptr ? log::parse_level(*level) : std::nullopt;
  if (!lv) return fail(OpenFailure::MANIFEST_SCHEMA, "manifest.json", "/log/level");
  out.level = *lv;
  if (static_cast<int>(out.level) < static_cast<int>(log::LogLevel::L2)) {
    return fail(OpenFailure::LEVEL, "manifest.json", std::string(*level));
  }
  const Value& files = *member(m, "log", "files");
  std::array<bool, core::file_id::kCount> listed{};
  for (const Value& f : files.as_array()) {
    if (const std::optional<core::FileId> id = csv_log_of(f.find("path")->as_string())) listed[*id] = true;
  }
  for (const core::FileId id : kRequiredL2Files) {
    if (!listed[id]) return fail(OpenFailure::FILE_SET, std::string(core::records::log_schema(id)->file));
  }

  // (3) every file of log.files, content hash
  for (const Value& f : files.as_array()) {
    const std::string& path = f.find("path")->as_string();
    std::optional<std::string> bytes = read_artifact(out.dir, path);
    if (!bytes) return fail(OpenFailure::FILE_MISSING, path);
    if (sha256_hex(*bytes) != f.find("sha256_content")->as_string()) return fail(OpenFailure::FILE_HASH, path);
    if (const std::optional<core::FileId> id = csv_log_of(path)) out.csv[*id] = std::move(bytes);
  }

  // (4) schema MAJOR of every CSV log the folder holds
  if (std::optional<OpenError> e = csv_versions_check(m, out)) return *e;

  // (5) the resolved configuration and scenario exist and match their config.files SHA-256 values.
  if (std::optional<OpenError> e = resolved_files_check(out.dir, m, out)) return *e;
  return OpenError{};
}

std::optional<OpenError> csv_versions_check(const Value& manifest, RunFolder& out) {
  const Value* csv_versions = member(manifest, "schemas", "csv");
  for (const Value& f : member(manifest, "log", "files")->as_array()) {
    const std::string& path = f.find("path")->as_string();
    const std::optional<core::FileId> id = csv_log_of(path);
    if (!id) continue;
    const FileSchema& s = *core::records::log_schema(*id);
    const std::optional<std::uint32_t> mine = version_major(s.version);
    const std::string* in_schemas = csv_versions != nullptr ? string_member(*csv_versions, s.schema) : nullptr;
    const std::string* in_entry = string_member(f, "schema");
    for (const std::string* v : {in_schemas, in_entry}) {
      if (v == nullptr || version_major(*v) != mine) {
        return fail(OpenFailure::SCHEMA_MAJOR, path, v != nullptr ? *v : std::string());
      }
    }
    if (*id == core::file_id::kLooks) out.looks_1_0 = *in_schemas == "1.0" && *in_entry == "1.0";
  }
  return std::nullopt;
}

std::optional<OpenError> resolved_files_check(const fs::path& dir, const Value& manifest, RunFolder& out) {
  const Value* cf = member(manifest, "config", "files");
  for (const std::string_view name : {std::string_view("config.resolved.toml"), std::string_view("scenario.resolved.toml")}) {
    std::optional<std::string> bytes = read_artifact(dir, name);
    if (!bytes) return fail(OpenFailure::CONFIG_FILE, std::string(name));
    const std::string* listed = nullptr;   // the sha256 of the config.files entry of this file
    if (cf != nullptr && cf->is_array()) {
      for (const Value& e : cf->as_array()) {
        const std::string* p = string_member(e, "path");
        if (p != nullptr && *p == name) listed = string_member(e, "sha256");
      }
    }
    if (listed == nullptr || *listed != sha256_hex(*bytes)) return fail(OpenFailure::CONFIG_FILE, std::string(name));
    (name == "config.resolved.toml" ? out.config_toml : out.scenario_toml) = std::move(*bytes);
  }
  return std::nullopt;
}

}  // namespace sim::gui::replay
