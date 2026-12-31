// SPDX-License-Identifier: MIT
// src/app/aggregate_read.cpp (sim_app). The run folder reads of CH12 Algorithm 12.5: DONE, manifest.json and the
// CSV files of 12.10.4, with the SHA-256 checks against DONE and manifest log.files. Paths go through
// std::filesystem::path, so run folders under non-ASCII names work (CH02 2.10.4).
#include "app/aggregate.hpp"
#include "app/policy_comparison.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>

#include "core/hash/sha256.hpp"
#include "core/records/codes.hpp"
#include "core/records/log_schema.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "log/run_folder.hpp"
#include "log/summary_rows.hpp"

namespace sim::app::campaign {

namespace {

namespace fs = std::filesystem;

std::optional<std::string> read_file(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return std::nullopt;
  std::ifstream is(p, std::ios::binary);
  if (!is) return std::nullopt;
  std::string bytes((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
  if (is.bad()) return std::nullopt;
  return bytes;
}

std::string sha256_hex(std::string_view bytes) { return hash::to_hex(hash::sha256(bytes)); }

int hex_value(char c) noexcept { return c <= '9' ? c - '0' : c - 'a' + 10; }

// --- CSV text (CH12 12.2.1: comma separator, LF after every row, no quotes) ------------------------------------------

struct CsvText {
  std::vector<std::string_view> header;
  std::vector<std::vector<std::string_view>> rows;
  int col(std::string_view name) const {
    for (std::size_t i = 0; i < header.size(); ++i)
      if (header[i] == name) return static_cast<int>(i);
    return -1;
  }
};

std::vector<std::string_view> split(std::string_view line) {
  std::vector<std::string_view> cells;
  std::size_t from = 0;
  while (true) {
    const std::size_t comma = line.find(',', from);
    cells.push_back(line.substr(from, comma == std::string_view::npos ? std::string_view::npos : comma - from));
    if (comma == std::string_view::npos) break;
    from = comma + 1;
  }
  return cells;
}

std::optional<CsvText> parse_csv(std::string_view text) {
  CsvText t;
  std::size_t from = 0;
  bool first = true;
  while (from < text.size()) {
    const std::size_t nl = text.find('\n', from);
    if (nl == std::string_view::npos) return std::nullopt;   // every row ends with LF
    const std::vector<std::string_view> cells = split(text.substr(from, nl - from));
    if (first) {
      t.header = cells;
      first = false;
    } else {
      if (cells.size() != t.header.size()) return std::nullopt;
      t.rows.push_back(cells);
    }
    from = nl + 1;
  }
  if (first) return std::nullopt;
  return t;
}

std::optional<std::int64_t> to_int(std::string_view s) {
  if (s.empty()) return std::nullopt;
  std::int64_t v = 0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || p != s.data() + s.size()) return std::nullopt;
  return v;
}

// A CH12 12.2.2 real: the shortest round-trip text of a finite binary64, read back to the same value. from_chars also
// reads "inf" and "nan"; no CH12 real has that text (12.2.1: a nonfinite value is never written).
std::optional<double> to_real(std::string_view s) {
  if (s.empty()) return std::nullopt;
  double v = 0.0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || p != s.data() + s.size() || !std::isfinite(v)) return std::nullopt;
  return v;
}

class Fields {
 public:
  Fields(const CsvText& t, const std::vector<std::string_view>& row) : t_(t), row_(row) {}
  std::string_view text(std::string_view name) const {
    const int i = t_.col(name);
    return i < 0 ? std::string_view() : row_[static_cast<std::size_t>(i)];
  }
  std::int64_t integer(std::string_view name, std::int64_t absent) const { return to_int(text(name)).value_or(absent); }
  double real(std::string_view name) const { return to_real(text(name)).value_or(0.0); }
  bool has(std::string_view name) const { return !text(name).empty(); }

 private:
  const CsvText& t_;
  const std::vector<std::string_view>& row_;
};

stats::TargetRow target_row(const Fields& f) {
  stats::TargetRow t;
  t.target_id = static_cast<std::uint32_t>(f.integer("target_id", 0));
  t.class_id = std::string(f.text("class_id"));
  t.weight = f.real("weight");
  const std::string_view state = f.text("state");
  t.state = state == "FAILED" ? stats::TargetState::kFailed
            : state == "EXCLUDED" ? stats::TargetState::kExcluded
                                  : stats::TargetState::kCensored;
  const std::string_view cause = f.text("cause");
  t.cause = cause == "F0" ? stats::Cause::kF0
            : cause == "F1" ? stats::Cause::kF1
            : cause == "F2A" ? stats::Cause::kF2a
            : cause == "F2B" ? stats::Cause::kF2b
            : cause == "F3" ? stats::Cause::kF3
                            : stats::Cause::kNone;
  t.sub = std::string(f.text("sub"));
  t.t_in_us = f.integer("t_in_us", -1);
  t.t_out_g_us = f.integer("t_out_g_us", -1);
  t.t_ref_us = f.integer("t_ref_us", -1);
  t.t_end_us = f.integer("t_end_us", -1);
  t.t_evt_us = f.integer("t_evt_us", -1);
  t.primary_track_id = static_cast<std::uint32_t>(f.integer("primary_track_id", 0));
  t.t_conf_us = f.integer("t_conf_us", -1);
  t.t_mis_us = f.integer("t_mis_us", -1);
  t.t_f1_us = f.integer("t_f1_us", -1);
  t.t_del_us = f.integer("t_del_us", -1);
  t.lambda_del_us = f.integer("lambda_del_us", -1);
  t.covexit_residual_us = f.integer("covexit_residual_us", -1);
  t.tc = f.real("tc");
  t.tc_any = f.real("tc_any");
  t.n_grid_cov = f.integer("n_grid_cov", 0);
  t.n_lowelev = f.integer("n_lowelev", 0);
  t.n_acc = f.integer("n_acc", 0);
  t.sse_pos_m2 = f.real("sse_pos_m2");
  t.sse_vel_m2ps2 = f.real("sse_vel_m2ps2");
  t.sse_acc_m2ps4 = f.real("sse_acc_m2ps4");
  // Manoeuvre-threshold columns (CH12 12.10.4 array mapping): filled for the run's thresholds, empty after them.
  for (int k = 0; k < 4; ++k) {
    const std::string pos = "sse_pos_man" + std::to_string(k) + "_m2";
    if (!f.has(pos)) break;
    t.sse_pos_man_m2.push_back(f.real(pos));
    t.sse_vel_man_m2ps2.push_back(f.real("sse_vel_man" + std::to_string(k) + "_m2ps2"));
    t.n_acc_man.push_back(f.integer("n_acc_man" + std::to_string(k), 0));
  }
  t.n_grid = f.integer("n_grid", 0);
  t.sse_pos_grid_m2 = f.real("sse_pos_grid_m2");
  t.sse_vel_grid_m2ps2 = f.real("sse_vel_grid_m2ps2");
  t.sse_acc_grid_m2ps4 = f.real("sse_acc_grid_m2ps4");
  t.n_man_on = f.integer("n_man_on", 0);
  t.n_man_undet = f.integer("n_man_undet", 0);
  t.sum_lambda_man_us = f.integer("sum_lambda_man_us", 0);
  t.n_pt = f.integer("n_pt", 0);
  t.sse_ptr_m2 = f.real("sse_ptr_m2");
  t.sse_ptx_m2 = f.real("sse_ptx_m2");
  t.sum_nu = f.real("sum_nu");
  t.n_pl = f.integer("n_pl", 0);
  t.sum_ploss_db = f.real("sum_ploss_db");
  t.sum_nees3 = f.real("sum_nees3");
  t.sum_nees6 = f.real("sum_nees6");
  t.n_nees = f.integer("n_nees", 0);
  t.sum_nis = f.real("sum_nis");
  t.n_nis = f.integer("n_nis", 0);
  t.n_looks = f.integer("n_looks", 0);
  t.e_bar_jps = f.real("e_bar_jps");
  t.t_bar = f.real("t_bar");
  t.c1 = f.real("c1");
  t.c2 = f.real("c2");
  t.t_samp_s = f.real("t_samp_s");
  t.n_dl_miss = f.integer("n_dl_miss", 0);
  return t;
}

const serial::Value* path_of(const serial::Value& v, std::initializer_list<std::string_view> names) {
  const serial::Value* x = &v;
  for (const std::string_view n : names) {
    x = x->find(n);
    if (x == nullptr) return nullptr;
  }
  return x;
}

std::string string_at(const serial::Value& v, std::initializer_list<std::string_view> names) {
  const serial::Value* x = path_of(v, names);
  return x != nullptr && x->is_string() ? x->as_string() : std::string();
}

// The {path, ...} entry of log.files with this path; nullptr when absent.
const serial::Value* entry_of(const serial::Value* list, std::string_view name) {
  if (list == nullptr || !list->is_array()) return nullptr;
  for (const serial::Value& f : list->as_array()) {
    const serial::Value* p = f.find("path");
    if (p != nullptr && p->is_string() && p->as_string() == name) return &f;
  }
  return nullptr;
}

// True when the summary rows are the fixed row set of CH12 12.6.4 in its order (e, metric, group, form).
bool fixed_row_set(const std::vector<SummaryRow>& rows) {
  static const std::vector<core::records::SummaryRowDef> set = log::summary_row_set();
  if (rows.size() != set.size()) return false;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const core::records::SummaryRowDef& d = set[i];
    const std::optional<std::int64_t> e = d.e != 0 ? std::optional<std::int64_t>(d.e) : std::nullopt;
    if (rows[i].e != e || rows[i].metric != d.metric || rows[i].group != d.group ||
        rows[i].form != core::records::token(d.form)) {
      return false;
    }
  }
  return true;
}

// True when the first line of a summary.csv text is the header of its schema: the twelve column names of CH12 12.6.4
// in schema order (12.2.1). The rows are read by column name, so a missing or renamed column would read as empty cells.
bool summary_header(std::string_view text) {
  const core::records::FileSchema* s = core::records::log_schema(core::file_id::kSummary);
  const std::size_t nl = text.find('\n');
  return s != nullptr && nl != std::string_view::npos && text.substr(0, nl) == s->header;
}

// True when every row has the form of an ABORT_* run (CH12 12.6.4): a, b, y and value empty and n = 0. The rows are those
// read below, where an absent value is an empty cell and every other cell parsed as a number of its column.
bool abort_form(const std::vector<SummaryRow>& rows) {
  return std::all_of(rows.begin(), rows.end(), [](const SummaryRow& r) {
    return !r.a && !r.b && !r.y && !r.value && r.n == 0;
  });
}

}  // namespace

std::optional<DoneFile> parse_done(std::string_view text) {
  // The rule of every DONE reader (CH12 12.1.3, sim::log::parse_done).
  std::optional<log::DoneLines> lines = log::parse_done(text);
  if (!lines) return std::nullopt;
  const auto status = parse_status(lines->status);
  if (!status) return std::nullopt;
  return DoneFile{*status, std::move(lines->result_hash), std::move(lines->manifest_sha256)};
}

std::optional<DoneFile> read_done(const fs::path& run_dir) {
  const auto bytes = read_file(run_dir / "DONE");
  if (!bytes) return std::nullopt;
  return parse_done(*bytes);
}

std::optional<std::string> done_manifest_mismatch(const DoneFile& done, const serial::Value& manifest) {
  const std::string token(status_token(done.status));
  const std::optional<std::string> at =
      log::done_contradiction(log::DoneLines{token, done.result_hash, done.manifest_sha256}, manifest);
  if (!at) return std::nullopt;
  if (*at == "/run/status") return "DONE status " + token + " differs from manifest run.status";
  if (done.status == log::RunStatus::REJECTED) {
    return std::string("a REJECTED DONE needs an empty result_hash and manifest results null");
  }
  return std::string("DONE result_hash differs from manifest results.result_hash");
}

std::optional<TargetCounts> scenario_target_counts(std::string_view toml_text) {
  const serial::TomlParseResult parsed = serial::parse_toml(toml_text);
  if (!parsed.ok()) return std::nullopt;
  TargetCounts c;
  const serial::TomlValue* targets = parsed.root.find("target");
  if (targets == nullptr) return c;
  if (!targets->is_array()) return std::nullopt;
  for (const serial::TomlValue& t : targets->as_array()) {
    ++c.all;
    // Fall back to the default target class, aircraft (CH10 10.3).
    const serial::TomlValue* cls = t.find("track_class");
    ++c.by_class[cls != nullptr && cls->is_string() ? cls->as_string() : std::string("aircraft")];
  }
  return c;
}

RunRead read_run_folder(const fs::path& run_dir, std::int64_t cell, std::uint32_t run, std::uint8_t stage,
                        bool read_files, bool read_scenario) {
  RunRead out;
  RunData& d = out.data;
  d.cell = cell;
  d.run = run;
  d.stage = stage;
  const std::optional<DoneFile> done = read_done(run_dir);
  if (!done) {
    out.kind = RunRead::Kind::kNoDone;
    out.detail = "no valid DONE";
    return out;
  }
  d.status = done->status;
  out.stop.status = done->status;
  d.result_hash_hex = done->result_hash;
  if (done->result_hash.size() == 64) {
    for (std::size_t i = 0; i < 32; ++i)
      d.result_hash[i] = static_cast<std::uint8_t>(hex_value(done->result_hash[2 * i]) * 16 + hex_value(done->result_hash[2 * i + 1]));
  }
  auto mismatch = [&](std::string what) {
    out.kind = RunRead::Kind::kMismatch;
    out.detail = std::move(what);
    return out;
  };
  const auto manifest_bytes = read_file(run_dir / "manifest.json");
  if (!manifest_bytes || sha256_hex(*manifest_bytes) != done->manifest_sha256) {
    return mismatch("manifest.json differs from DONE manifest_sha256");
  }
  const serial::JsonParseResult m = serial::parse_json(*manifest_bytes);
  if (!m.ok) return mismatch("manifest.json is not JSON");
  if (std::optional<std::string> why = done_manifest_mismatch(*done, m.value)) return mismatch(std::move(*why));
  if (const serial::Value* ex = path_of(m.value, {"flags", "exploratory"}); ex != nullptr && ex->is_bool()) {
    d.exploratory = ex->as_bool();
  }
  if (const serial::Value* rs = path_of(m.value, {"flags", "exploratory_reasons"}); rs != nullptr && rs->is_array()) {
    for (const serial::Value& r : rs->as_array())
      if (r.is_string()) d.exploratory_reasons.push_back(r.as_string());
  }
  out.stop.rule = string_at(m.value, {"run", "stop", "rule"});
  out.stop.t_us = string_at(m.value, {"run", "stop", "t_us"});
  if (d.status == log::RunStatus::REJECTED) {
    if (const serial::Value* v = m.value.find("validation"); v != nullptr && v->is_array()) {
      const auto& found = v->as_array();
      const auto error = std::find_if(found.begin(), found.end(),
                                      [](const serial::Value& e) { return string_at(e, {"severity"}) == "ERROR"; });
      if (error != found.end()) out.reason = string_at(*error, {"message"});
    }
  } else if (d.status != log::RunStatus::OK) {
    const std::string code = string_at(m.value, {"run", "stop", "code"});   // null for a stop without an error class
    const std::string message = string_at(m.value, {"run", "stop", "message"});
    out.reason = (code.empty() ? "-" : code) + " t_us=" + out.stop.t_us + " ";
    // The message of a manifest that fails its schema is the path alone (CH12 12.7.6).
    if (!message.starts_with(out.stop.rule)) out.reason += out.stop.rule + ": ";
    out.reason += message;
  }
  {
    serial::Value id = serial::Value::object();
    id.set("commit", serial::Value::string(string_at(m.value, {"tool", "code", "commit"})));
    id.set("spec_version", serial::Value::string(string_at(m.value, {"tool", "spec_version"})));
    if (const serial::Value* b = m.value.find("build")) id.set("build", *b);
    id.set("registry_hash", serial::Value::string(string_at(m.value, {"registry", "hash"})));
    std::string text;
    if (serial::write_jcs(id, text).ok()) d.build_identity = std::move(text);
  }
  if (!read_files) return out;

  // The CSV files the aggregation reads, each checked against sha256_content of log.files (12.10.4). An OK run has
  // summary.csv, quant.csv and targets.csv at every level and grid_err.csv at an effective level (log.level) of L2 or
  // L3 (12.1.2); a deterministically stopped run has its summary.csv in the ABORT form (12.6.4), which batch_runs.csv
  // takes over.
  const serial::Value* log_files = path_of(m.value, {"log", "files"});
  auto listed = [&](std::string_view name) { return entry_of(log_files, name); };
  const bool ok_run = d.status == log::RunStatus::OK;
  if (ok_run) {
    const auto owner = role_owner(m.value, "L1");
    if (owner && !serial::write_jcs(*owner, d.l1_identity).ok()) d.l1_identity.clear();
  }
  const bool stopped_run = !ok_run && d.status != log::RunStatus::REJECTED;
  const std::string level = string_at(m.value, {"log", "level"});
  const bool grid_level = level == "L2" || level == "L3";
  std::string why;
  auto content = [&](std::string_view name) -> std::optional<std::string> {
    const serial::Value* f = listed(name);
    if (f == nullptr) return std::nullopt;
    const std::string path = f->find("path")->as_string();
    const auto bytes = read_file(run_dir / fs::path(path));
    if (!bytes) {
      why = path + " is missing";
      return std::nullopt;
    }
    const serial::Value* want = f->find("sha256_content");
    if (want == nullptr || !want->is_string() || sha256_hex(*bytes) != want->as_string()) {
      why = path + " differs from manifest log.files sha256_content";
      return std::nullopt;
    }
    return bytes;
  };
  for (const std::string_view name : {"summary.csv", "quant.csv", "targets.csv", "grid_err.csv"}) {
    if (listed(name) == nullptr) {
      const bool required = name == "grid_err.csv" ? ok_run && grid_level
                                                   : ok_run || (stopped_run && name == "summary.csv");
      if (required) return mismatch(std::string(name) + " is not listed in manifest log.files");
      continue;
    }
    const std::optional<std::string> text = content(name);
    if (!text) return mismatch(why);
    if (name == "summary.csv" && !summary_header(*text))
      return mismatch("summary.csv does not have the header of CH12 12.6.4");
    const std::optional<CsvText> csv = parse_csv(*text);
    if (!csv) return mismatch(std::string(name) + " is not a CSV log file");
    for (const auto& row : csv->rows) {
      const Fields f(*csv, row);
      if (name == "summary.csv") {
        // 12.6.4: e, a, b, y and value are empty or a number of their column (a finite real for a, b, y and value),
        // n is always an int64. A cell that is neither is a mismatch, not a default.
        SummaryRow s;
        std::string_view bad;
        const auto nullable = [&](std::string_view col, auto parse) {
          const std::string_view cell = f.text(col);
          const auto v = parse(cell);
          if (!cell.empty() && !v && bad.empty()) bad = col;
          return v;
        };
        s.e = nullable("e", to_int);
        s.metric = std::string(f.text("metric"));
        s.group = std::string(f.text("group"));
        s.form = std::string(f.text("form"));
        s.a = nullable("a", to_real);
        s.b = nullable("b", to_real);
        s.y = nullable("y", to_real);
        s.value = nullable("value", to_real);
        const std::optional<std::int64_t> n = to_int(f.text("n"));
        if (!n && bad.empty()) bad = "n";
        if (!bad.empty()) {
          return mismatch("summary.csv row " + std::to_string(d.summary.size() + 1) + ": " + std::string(bad) +
                          " is not a number");
        }
        s.n = *n;
        d.summary.push_back(std::move(s));
      } else if (name == "quant.csv") {
        const std::int64_t e = f.integer("e", 0);
        auto it = std::find_if(d.quant.begin(), d.quant.end(), [e](const QuantSamples& q) { return q.e == e; });
        if (it == d.quant.end()) it = d.quant.insert(d.quant.end(), QuantSamples{e, {}});
        const double v = f.real("value");
        it->values.insert(it->values.end(), static_cast<std::size_t>(std::max<std::int64_t>(0, f.integer("count", 1))), v);
      } else if (name == "targets.csv") {
        d.targets.push_back(target_row(f));
      } else if (name == "grid_err.csv") {
        if (!d.grid_err) d.grid_err.emplace();
        d.grid_err->push_back(GridErrRow{f.integer("target_id", 0), f.integer("t_rel_us", 0), f.real("e2_pos_m2"),
                                         f.real("e2_vel_m2ps2"), f.real("e2_acc_m2ps4")});
      }
    }
    if (name == "grid_err.csv" && !d.grid_err) d.grid_err.emplace();
  }
  if ((ok_run || stopped_run) && !fixed_row_set(d.summary)) {
    return mismatch("summary.csv does not hold the fixed row set of CH12 12.6.4");
  }
  if (stopped_run && !abort_form(d.summary)) {
    return mismatch("summary.csv of a stopped run is not in the ABORT form of CH12 12.6.4");
  }
  for (QuantSamples& q : d.quant) std::sort(q.values.begin(), q.values.end());
  std::sort(d.targets.begin(), d.targets.end(),
            [](const stats::TargetRow& a, const stats::TargetRow& b) { return a.target_id < b.target_id; });

  if (read_scenario) {
    // The scenario target count of a stopped run, from the file whose SHA-256 the manifest recorded (config.files).
    const serial::Value* entry = nullptr;
    if (const auto* files = path_of(m.value, {"config", "files"}); files && files->is_array()) {
      // The run's own file follows any input with the same name.
      for (const auto& f : files->as_array()) {
        const auto* path = f.find("path");
        if (path && path->is_string() && path->as_string() == "scenario.resolved.toml") entry = &f;
      }
    }
    const serial::Value* want = entry != nullptr ? entry->find("sha256") : nullptr;
    if (want == nullptr || !want->is_string()) return mismatch("scenario.resolved.toml has no manifest config.files entry");
    const auto text = read_file(run_dir / "scenario.resolved.toml");
    if (!text || sha256_hex(*text) != want->as_string()) {
      return mismatch("scenario.resolved.toml differs from manifest config.files sha256");
    }
    const std::optional<TargetCounts> counts = scenario_target_counts(*text);
    if (!counts) return mismatch("scenario.resolved.toml cannot be read");
    d.n_max = counts->all;
    d.n_max_class = counts->by_class;
  }
  return out;
}

}  // namespace sim::app::campaign
