// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_campaign.cpp. Bindings of the test vectors that the campaign unit answers: CH10
// TV-SCN-005 (cells of EQ-10-020 and run IDs of EQ-10-021 of a campaign file) and CH12 TV-LOG-009 (H_camp records,
// batch_runs.csv and batch_cells.csv of Algorithm 12.5) and TV-LOG-011 (the class rows of CH12 12.10.4). The runs of
// the two aggregation vectors are held in memory (app::campaign::in_memory). Keys: the docstrings of
// tools/python/ch10/tv_emit.py and tools/python/ch12/tv_emit.py.
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "app/aggregate.hpp"
#include "app/campaign_file.hpp"
#include "bindings/bindings.hpp"
#include "bindings/scn_common.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/toml_tree.hpp"
#include "eval/stats/target_terms.hpp"
#include "log/log_api.hpp"
#include "log/manifest_campaign.hpp"

namespace sim::test::tv {

namespace {

namespace cfg = sim::core::config;
namespace cp = sim::app::campaign;
namespace fs = std::filesystem;
namespace lg = sim::log;
namespace st = sim::eval::stats;

void scn_005(const CaseContext& cx, Actuals& out) {
  const std::string& op = cx.in.str("op");
  if (op == "run_id") {
    out.str("run_id", cp::run_id(cx.in.str("campaign_id"), static_cast<std::uint64_t>(cx.in.i64("cell")),
                                 static_cast<std::uint64_t>(cx.in.i64("run"))));
    return;
  }
  if (op != "cells") throw TvError("unknown op " + op);
  const fs::path root = cx.tv.repo_root;
  const fs::path file = root / "campaigns" / fs::path(cx.in.str("campaign_file") + ".toml");
  OverlayFiles files;
  files.put(file, cx.in.str("campaign"));
  const cp::CampaignFileResult r = cp::read_campaign_file(file, embedded_schema(), files, root);
  if (!r.file) {
    std::string lines;
    for (const cfg::Message& m : r.log.messages()) lines += m.line() + "; ";
    throw TvError("the campaign file was refused: " + lines);
  }
  const cp::CampaignFile& f = *r.file;
  std::vector<std::string> arms;
  serial::TomlArray values;
  const std::optional<std::int64_t> n_cells = cp::cell_count(f);
  if (!n_cells) throw TvError("the campaign has more cells than the limit");
  for (const std::int64_t c : cx.in.i64s("cells")) {
    if (c < 0 || c >= *n_cells) throw TvError("cell " + std::to_string(c) + " is outside the campaign");
    const cp::CellPos p = cp::cell_pos(f, c);
    arms.push_back(p.arm ? f.arms[*p.arm].name : std::string());
    serial::TomlArray cell;
    for (std::size_t l = 0; l < f.axes.size(); ++l) {
      const std::vector<serial::TomlValue>& row = f.axes[l].values[p.index[l]];
      cell.push_back(f.axes[l].zipped ? serial::TomlValue::array(serial::TomlArray(row.begin(), row.end()))
                                      : row.at(0));
    }
    values.push_back(serial::TomlValue::array(std::move(cell)));
  }
  out.i64("n_cells", *n_cells);
  out.strs("arms", arms);
  out.set("axis_values", serial::TomlValue::array(std::move(values)));
  out.str("run_id", cp::run_id(f.id, static_cast<std::uint64_t>(cx.in.i64("run_cell")),
                               static_cast<std::uint64_t>(cx.in.i64("run"))));
}

std::string hex(std::span<const std::uint8_t> b) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string s;
  for (const std::uint8_t x : b) {
    s += kHex[x >> 4];
    s += kHex[x & 15];
  }
  return s;
}

std::array<std::uint8_t, 32> hash_bytes(const std::string& h) {
  std::array<std::uint8_t, 32> b{};
  if (h.size() != 64) throw TvError("result hash " + h + " is not 64 hexadecimal digits");
  const auto nibble = [&h](std::size_t i) {
    const char c = h[i];
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    throw TvError("result hash " + h + " is not lower-case hexadecimal");
  };
  for (std::size_t i = 0; i < 32; ++i) b[i] = static_cast<std::uint8_t>(nibble(2 * i) * 16 + nibble(2 * i + 1));
  return b;
}

// A typed CSV cell of a vector ({} = absent).
std::optional<double> real_cell(const serial::TomlValue& v) {
  if (v.is_table()) return std::nullopt;
  if (!v.is_float()) throw TvError("a summary cell is not a real or {}");
  return v.as_float();
}

// One summary.csv row from its cells e, metric, group, form, a, b, y, value, n (CH12 12.6.4).
cp::SummaryRow summary_row(const serial::TomlValue& cells) {
  const serial::TomlArray& c = cells.as_array();
  if (c.size() != 9) throw TvError("a summary row has " + std::to_string(c.size()) + " cells, not 9");
  cp::SummaryRow r;
  if (!c[0].is_table()) r.e = c[0].as_int();
  r.metric = c[1].as_string();
  r.group = c[2].as_string();
  r.form = c[3].as_string();
  r.a = real_cell(c[4]);
  r.b = real_cell(c[5]);
  r.y = real_cell(c[6]);
  r.value = real_cell(c[7]);
  r.n = c[8].as_int();
  return r;
}

// The fixed row set of a cell (its summary rows without values), from the first run of the cell.
std::vector<cp::SummaryRow> fixed_rows(const std::vector<cp::RunData>& runs, std::int64_t cell) {
  for (const cp::RunData& d : runs) {
    if (d.cell != cell) continue;
    std::vector<cp::SummaryRow> rows;
    for (const cp::SummaryRow& s : d.summary) {
      cp::SummaryRow f;
      f.e = s.e;
      f.metric = s.metric;
      f.group = s.group;
      f.form = s.form;
      rows.push_back(std::move(f));
    }
    return rows;
  }
  throw TvError("cell " + std::to_string(cell) + " has no run");
}

cp::AggregateInput aggregate_input(const CaseContext& cx, std::vector<std::string> arms) {
  cp::AggregateInput in;
  const std::string& kind = cx.in.str("cell_kind");
  if (kind != "LOOK" && kind != "DECISION") throw TvError("cell_kind " + kind);
  in.arms = std::move(arms);
  in.decision = kind == "DECISION";
  in.intervals = cx.in.boolean("intervals");
  in.stage1_runs = cx.in.i64("runs_per_cell");
  return in;
}

void log_009(const CaseContext& cx, Actuals& out) {
  cp::AggregateInput in = aggregate_input(cx, cx.in.strs("arms"));
  const serial::TomlArray& planned = cx.in.raw("runs").as_array();
  const serial::TomlArray& summaries = cx.in.raw("summaries").as_array();
  if (planned.size() != summaries.size()) throw TvError("runs and summaries differ in length");
  std::vector<cp::RunData> runs;
  for (std::size_t i = 0; i < planned.size(); ++i) {
    const serial::TomlArray& p = planned[i].as_array();
    if (p.size() != 6) throw TvError("a run has " + std::to_string(p.size()) + " fields, not 6");
    cp::RunData d;
    d.cell = p[0].as_int();
    d.run = static_cast<std::uint32_t>(p[1].as_int());
    d.stage = static_cast<std::uint8_t>(p[2].as_int());
    const std::optional<lg::RunStatus> status = cp::parse_status(p[3].as_string());
    if (!status) throw TvError("status " + p[3].as_string());
    d.status = *status;
    d.exploratory = p[4].as_bool();
    d.result_hash_hex = p[5].as_string();
    d.result_hash = hash_bytes(d.result_hash_hex);
    for (const serial::TomlValue& row : summaries[i].as_array()) d.summary.push_back(summary_row(row));
    runs.push_back(std::move(d));
  }
  for (std::size_t c = 0; c < in.arms.size(); ++c) {
    cp::CellSetup s;
    s.cell = static_cast<std::int64_t>(c);
    s.arm = in.arms[c];
    s.fixed_rows = fixed_rows(runs, s.cell);
    in.cells.push_back(std::move(s));
  }
  in.load = cp::in_memory(std::move(runs));
  const cp::AggregateResult r = cp::aggregate(in);
  const lg::CampaignRun* first = nullptr;
  for (const lg::CampaignRun& h : r.hash_runs)
    if (h.cell == 0 && h.run == 0) first = &h;
  if (first == nullptr) throw TvError("no H_camp record of cell 0, run 0");
  out.str("rho_0_0", hex(lg::campaign_record(*first)));
  out.str("campaign_hash", hex(lg::campaign_hash(r.hash_runs)));
  out.str("batch_runs_csv", r.runs_csv.text);
  out.str("batch_cells_csv", cp::batch_cells_csv(r.cells).text);
}

st::TargetState state_of(const std::string& s) {
  if (s == "FAILED") return st::TargetState::kFailed;
  if (s == "CENSORED") return st::TargetState::kCensored;
  if (s == "EXCLUDED") return st::TargetState::kExcluded;
  throw TvError("target state " + s);
}

st::AccSampleSet sample_set_of(const std::string& s) {
  if (s == "MAINTAINED") return st::AccSampleSet::kMaintained;
  if (s == "PRE-FAILURE") return st::AccSampleSet::kPreFailure;
  throw TvError("sample set " + s);
}

// The targets.csv rows of one cell's OK runs; the ALL rows of each run's summary are the run sums of the per-target
// terms of stats::target_term over all its rows (stats::class_run_metric with no class), as the evaluator writes them.
void log_011(const CaseContext& cx, Actuals& out) {
  const std::string arm = cx.in.str("arm");
  cp::AggregateInput in = aggregate_input(cx, {arm});
  cp::CellSetup cell;
  cell.cell = 0;
  cell.arm = arm;
  cell.acc = sample_set_of(cx.in.str("sample_set"));
  struct Metric {
    std::int64_t e;
    std::string token, form;
  };
  std::vector<Metric> metrics;
  for (const serial::TomlValue& m : cx.in.raw("metrics").as_array()) {
    const serial::TomlArray& a = m.as_array();
    metrics.push_back(Metric{a.at(0).as_int(), a.at(1).as_string(), a.at(2).as_string()});
    cp::SummaryRow f;
    f.e = metrics.back().e;
    f.metric = metrics.back().token;
    f.group = "ALL";
    f.form = metrics.back().form;
    cell.fixed_rows.push_back(std::move(f));
  }
  std::set<std::int64_t> run_numbers;
  std::vector<std::pair<std::int64_t, st::TargetRow>> rows;
  for (const serial::TomlValue& t : cx.in.raw("targets").as_array()) {
    const serial::TomlArray& a = t.as_array();
    if (a.size() != 7) throw TvError("a target row has " + std::to_string(a.size()) + " cells, not 7");
    st::TargetRow row;
    row.target_id = static_cast<std::uint32_t>(a[1].as_int());
    row.class_id = a[2].as_string();
    row.weight = a[3].as_float();
    row.state = state_of(a[4].as_string());
    row.n_acc = a[5].as_int();
    row.sse_pos_m2 = a[6].as_float();
    run_numbers.insert(a[0].as_int());
    rows.emplace_back(a[0].as_int(), std::move(row));
  }
  std::vector<cp::RunData> runs;
  for (const std::int64_t run : run_numbers) {
    cp::RunData d;
    d.cell = 0;
    d.run = static_cast<std::uint32_t>(run);
    for (const auto& [r, row] : rows)
      if (r == run) d.targets.push_back(row);
    for (const Metric& m : metrics) {
      const st::RunMetric rm = st::class_run_metric(m.e, run, d.targets, "", cell.acc, cell.cost);
      cp::SummaryRow s;
      s.e = m.e;
      s.metric = m.token;
      s.group = "ALL";
      s.form = m.form;
      if (m.form == "MEAN") {
        if (rm.has_y) s.y = rm.y;
      } else {
        s.a = rm.a;
        s.b = rm.b;
      }
      s.n = rm.n;
      d.summary.push_back(std::move(s));
    }
    runs.push_back(std::move(d));
  }
  in.cells.push_back(std::move(cell));
  in.load = cp::in_memory(std::move(runs));
  const std::string text = cp::batch_cells_csv(cp::aggregate(in).cells).text;
  out.str("batch_cells_csv", text);
  out.str("sha256", sim::hash::to_hex(sim::hash::sha256(text)));
}

constexpr std::array<Binding, 3> kCampaign = {{
    {"TV-SCN-005", Runner::kEngine, scn_005},
    {"TV-LOG-009", Runner::kEngine, log_009},
    {"TV-LOG-011", Runner::kEngine, log_011},
}};

}  // namespace

std::span<const Binding> campaign_bindings() { return kCampaign; }

}  // namespace sim::test::tv
