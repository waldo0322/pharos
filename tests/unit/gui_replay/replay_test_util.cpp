// SPDX-License-Identifier: MIT
#include "replay_test_util.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

#include "core/hash/sha256.hpp"
#include "log/run_folder.hpp"

namespace replay_test {

namespace rec = sim::core::records;
using sim::serial::Value;

fs::path data_path(std::string_view name) {
  return fs::path(GUI_REPLAY_DATA_DIR_U8) / fs::path(std::u8string(name.begin(), name.end()));
}

std::string read_file(const fs::path& p) {
  std::ifstream is(p, std::ios::binary);
  if (!is) throw std::runtime_error("cannot read " + utf8(p));
  return std::string(std::istreambuf_iterator<char>(is), std::istreambuf_iterator<char>());
}

std::string read_data(std::string_view name) { return read_file(data_path(name)); }

void write_file(const fs::path& p, std::string_view bytes) {
  std::ofstream os(p, std::ios::binary | std::ios::trunc);
  os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!os) throw std::runtime_error("cannot write " + utf8(p));
}

fs::path fresh_dir(std::string_view name) {
  const fs::path p = fs::path(GUI_REPLAY_OUT_DIR_U8) / fs::path(std::u8string(name.begin(), name.end()));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p;
}

std::string utf8(const fs::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

// ------------------------------------------------------------------------------------------------- SchemaRow

SchemaRow::SchemaRow(FileId f) : schema_(rec::log_schema(f)) {
  for (const rec::ColumnSpec& c : schema_->columns) {
    if (c.nullable) {
      cells_.emplace_back(std::monostate{});
      continue;
    }
    switch (c.type) {
      case rec::ColType::INT64: cells_.emplace_back(std::int64_t{0}); break;
      case rec::ColType::UINT64: cells_.emplace_back(std::uint64_t{0}); break;
      case rec::ColType::FLOAT64: cells_.emplace_back(0.0); break;
      case rec::ColType::BOOL: cells_.emplace_back(false); break;
      case rec::ColType::ENUM: cells_.emplace_back(c.tokens.front()); break;
      case rec::ColType::STRING: cells_.emplace_back(std::string_view()); break;
    }
  }
}

SchemaRow& SchemaRow::set(std::string_view column, sim::core::Cell v) {
  const std::uint16_t no = rec::find_column(*schema_, column);
  if (no == 0) throw std::logic_error("no column " + std::string(column) + " in " + std::string(schema_->file));
  cells_[no - 1u] = v;
  return *this;
}

// ------------------------------------------------------------------------------------------------- FolderWriter

FolderWriter::FolderWriter(fs::path dir) : dir_(std::move(dir)) {
  writers_.resize(sim::core::file_id::kCount);
  fs::create_directories(dir_);
}

FolderWriter::~FolderWriter() = default;

sim::log::CsvFileWriter& FolderWriter::writer(FileId f) {
  if (!writers_[f]) {
    writers_[f] = std::make_unique<sim::log::CsvFileWriter>(dir_, *rec::log_schema(f));
    if (!writers_[f]->ok()) throw std::runtime_error("cannot create " + std::string(rec::log_schema(f)->file));
  }
  return *writers_[f];
}

void FolderWriter::row(FileId f, std::span<const sim::core::Cell> cells) {
  sim::log::check_cells(*rec::log_schema(f), 1, cells, 0);
  if (!writer(f).append(cells)) throw std::runtime_error("write failed");
}

void FolderWriter::touch(FileId f) { writer(f); }

void FolderWriter::raw(FileId f, std::string_view content) {
  const rec::FileSchema& s = *rec::log_schema(f);
  sim::log::FileStats st;
  st.path = std::string(s.file);
  write_file(dir_ / st.path, content);
  st.rows = static_cast<std::uint64_t>(std::count(content.begin(), content.end(), '\n')) - 1;
  st.bytes = content.size();
  st.sha256 = sim::hash::sha256(content);
  st.sha256_content = st.sha256;
  raw_stats_.push_back(st);
}

void FolderWriter::finish(const FinishSpec& spec) {
  std::vector<sim::log::FileStats> files = raw_stats_;
  for (std::unique_ptr<sim::log::CsvFileWriter>& w : writers_) {
    if (!w) continue;
    sim::log::FileStats st;
    if (!w->close(st)) throw std::runtime_error("close failed");
    files.push_back(st);
    w.reset();
  }
  std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
  write_file(dir_ / "config.resolved.toml", spec.config_toml);
  write_file(dir_ / "scenario.resolved.toml", spec.scenario_toml);

  sim::serial::JsonParseResult tpl = sim::serial::parse_json(read_data("tv_log_006_manifest.json"));
  if (!tpl.ok) throw std::runtime_error("TV-LOG-006 manifest does not parse");
  Value& m = tpl.value;
  Value& run = *m.find("run");
  run.set("status", Value::string(spec.status));
  run.set("scenario_id", Value::string(spec.scenario_id));
  run.set("master_seed", Value::string(std::to_string(spec.master_seed)));
  run.set("run_index", Value::integer(spec.run_index));
  run.set("run_id", Value::string(sim::log::single_run_folder(spec.scenario_id, spec.master_seed, spec.run_index)));
  Value& log = *m.find("log");
  log.set("level", Value::string(spec.level));
  Value list = Value::array();
  for (const sim::log::FileStats& f : files) {
    Value e = Value::object();
    e.set("path", Value::string(f.path));
    for (const rec::FileSchema& s : rec::log_schemas()) {
      if (s.file == f.path) e.set("schema", Value::string(std::string(s.version)));
    }
    e.set("rows", Value::integer(static_cast<std::int64_t>(f.rows)));
    e.set("bytes", Value::integer(static_cast<std::int64_t>(f.bytes)));
    e.set("sha256", Value::string(sim::hash::to_hex(f.sha256)));
    e.set("sha256_content", Value::string(sim::hash::to_hex(f.sha256_content)));
    list.push_back(std::move(e));
  }
  log.set("files", std::move(list));
  for (Value& e : m.find("config")->find("files")->as_array()) {
    const std::string& p = e.find("path")->as_string();
    if (p == "config.resolved.toml") e.set("sha256", Value::string(sim::hash::to_hex(sim::hash::sha256(spec.config_toml))));
    if (p == "scenario.resolved.toml") {
      e.set("sha256", Value::string(sim::hash::to_hex(sim::hash::sha256(spec.scenario_toml))));
    }
  }
  // CH12 12.7.5: results is null for REJECTED; otherwise its result hash is the one DONE records.
  const std::string result = spec.status == "REJECTED" ? std::string() : sim::hash::to_hex(sim::hash::sha256(utf8(dir_)));
  if (spec.status == "REJECTED") {
    m.set("results", Value::null());
  } else {
    m.find("results")->set("result_hash", Value::string(result));
    m.find("results")->set("result_hash16", Value::string(result.substr(0, 16)));
  }
  std::string bytes;
  if (!sim::serial::write_json(m, bytes).ok()) throw std::runtime_error("manifest does not serialise");
  write_file(dir_ / "manifest.json", bytes);
  write_file(dir_ / "DONE", sim::log::done_text(spec.status, result, sim::hash::to_hex(sim::hash::sha256(bytes))));
}

void edit_manifest(const fs::path& dir, const std::function<void(Value&)>& edit) {
  sim::serial::JsonParseResult m = sim::serial::parse_json(read_file(dir / "manifest.json"));
  if (!m.ok) throw std::runtime_error("manifest does not parse");
  edit(m.value);
  std::string bytes;
  if (!sim::serial::write_json(m.value, bytes).ok()) throw std::runtime_error("manifest does not serialise");
  write_file(dir / "manifest.json", bytes);
  const Value* status = m.value.find("run") != nullptr ? m.value.find("run")->find("status") : nullptr;
  const Value* results = m.value.find("results");
  const Value* hash = results != nullptr && results->is_object() ? results->find("result_hash") : nullptr;
  write_file(dir / "DONE", sim::log::done_text(status != nullptr && status->is_string() ? status->as_string() : "",
                                               hash != nullptr && hash->is_string() ? hash->as_string() : "",
                                               sim::hash::to_hex(sim::hash::sha256(bytes))));
}

void flip_byte(const fs::path& file, std::size_t offset) {
  std::string b = read_file(file);
  b.at(offset) = static_cast<char>(b.at(offset) + 1);
  write_file(file, b);
}

std::string minimal_config(std::int64_t t_end_us) {
  return "[radar]\ndwell_time_us = 1000\nbeam_switch_us = 0\n\n[run]\nend_us = " + std::to_string(t_end_us) +
         "\nindex = 7\nmaster_seed = 20261023\n\n[tracker.assoc]\nopportunistic = \"OFF\"\n";
}

std::string minimal_scenario() {
  return "[[target]]\nid = 0\nname = \"t\"\nspawn_us = 0\ntrack_class = \"aircraft\"\n";
}

void write_tv_log_004_folder(const fs::path& dir, const FinishSpec& spec) {
  FolderWriter w(dir);
  for (const rec::FileSchema& s : rec::log_schemas()) w.raw(s.id, read_data("tv_log_004/" + std::string(s.file)));
  w.finish(spec);
}

}  // namespace replay_test
