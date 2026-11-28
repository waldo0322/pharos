// SPDX-License-Identifier: MIT
// tests/unit/logs/logs_test_util.hpp. Shared helpers of the logs unit tests: test data and output folders (UTF-8
// paths of the build tree), hex and SHA-256 text, a stand-in ManifestInputs, a fake manifest writer and a recording
// tap.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <functional>
#include <memory>

#include "core/errors.hpp"
#include "core/hash/sha256.hpp"
#include "core/records/row_view.hpp"
#include "core/services.hpp"
#include "log/log_sink.hpp"
#include "log/run_folder.hpp"
#include "log/summary_rows.hpp"

#ifndef PILOT_LOGS_DATA_DIR_U8
#error "PILOT_LOGS_DATA_DIR_U8 must name the copied test data folder (cmake/units/logs.cmake)"
#endif
#ifndef PILOT_LOGS_OUT_DIR_U8
#error "PILOT_LOGS_OUT_DIR_U8 must name the test output folder (cmake/units/logs.cmake)"
#endif

// The manifest builder unit defines the real struct (src/log/manifest_inputs.hpp); the bus only passes it on.
namespace sim::log {
struct ManifestInputs {
  int marker = 0;
};
}  // namespace sim::log

namespace logs_test {

namespace fs = std::filesystem;

inline fs::path data_path(std::string_view name) {
  return fs::path(PILOT_LOGS_DATA_DIR_U8) / fs::path(std::u8string(name.begin(), name.end()));
}

inline std::string read_file(const fs::path& p) {
  std::ifstream is(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(is), std::istreambuf_iterator<char>());
}

inline std::string read_data(std::string_view name) { return read_file(data_path(name)); }

inline void write_file(const fs::path& p, std::string_view bytes) {
  std::ofstream os(p, std::ios::binary | std::ios::trunc);
  os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// A fresh, empty folder under the test output root. The name may hold non-ASCII text (UTF-8).
inline fs::path fresh_dir(std::string_view name) {
  const fs::path p = fs::path(PILOT_LOGS_OUT_DIR_U8) / fs::path(std::u8string(name.begin(), name.end()));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p;
}

inline std::string sha_hex(std::string_view bytes) { return sim::hash::to_hex(sim::hash::sha256(bytes)); }

inline std::vector<std::byte> unhex(std::string_view hex) {
  std::vector<std::byte> out;
  auto nib = [](char c) -> int { return c <= '9' ? c - '0' : c - 'a' + 10; };
  for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<std::byte>(nib(hex[i]) * 16 + nib(hex[i + 1])));
  }
  return out;
}

inline std::string hex(std::span<const std::byte> b) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string s;
  for (std::byte x : b) {
    s.push_back(kHex[static_cast<unsigned>(x) >> 4]);
    s.push_back(kHex[static_cast<unsigned>(x) & 15u]);
  }
  return s;
}

inline std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t nl = text.find('\n', pos);
    out.emplace_back(text.substr(pos, nl - pos));
    if (nl == std::string_view::npos) break;
    pos = nl + 1;
  }
  return out;
}

// A copy of a row view (strings owned), for the recording tap and comparisons.
using OwnedCell = std::variant<std::monostate, std::int64_t, std::uint64_t, double, bool, std::string>;
inline std::vector<OwnedCell> own(std::span<const sim::core::Cell> cells) {
  std::vector<OwnedCell> out;
  for (const sim::core::Cell& c : cells) {
    std::visit(
        [&](const auto& v) {
          using V = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<V, std::string_view>) {
            out.emplace_back(std::string(v));
          } else {
            out.emplace_back(v);
          }
        },
        c);
  }
  return out;
}

struct TapRow {
  sim::core::FileId file;
  std::vector<OwnedCell> cells;
};
struct TapWarn {
  std::string w_class;
  sim::Time t_us;
  std::vector<OwnedCell> cells;
};

class RecordingTap final : public sim::core::IRecordSink {
 public:
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override { ++hash_records; }
  void row(sim::core::FileId f, const sim::core::RowView& v) override { rows.push_back({f, own(v.cells)}); }
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override { ++parts; }
  void row_close(sim::core::FileId, const sim::core::RowKey&) override { ++closes; }
  void warn(std::string_view w, sim::Time t, const sim::core::RowView& args) override {
    warns.push_back({std::string(w), t, own(args.cells)});
  }
  std::vector<TapRow> rows;
  std::vector<TapWarn> warns;
  int hash_records = 0, parts = 0, closes = 0;
};

// A manifest writer that returns fixed bytes and keeps what FINALIZE handed over.
struct FakeManifest {
  std::string bytes = "{}\n";
  bool schema_ok = true;
  bool throws = false;
  int calls = 0;
  sim::log::RunStatus status{};
  bool had_stop = false;
  std::string stop_rule;
  std::string stop_code;
  std::vector<sim::log::FileStats> files;
  std::string result_hex;
  std::uint64_t records[5] = {};

  sim::log::ManifestWriter writer() {
    return [this](const sim::log::ManifestRequest& r) {
      ++calls;
      status = r.status;
      had_stop = r.stop != nullptr;
      if (r.stop) {
        stop_rule = std::string(r.stop->rule);
        stop_code = std::string(r.stop->code);
      }
      files.assign(r.files.begin(), r.files.end());
      result_hex = r.results.result.hex();
      for (int i = 0; i < 5; ++i) records[i] = r.results.streams[static_cast<std::size_t>(i)].records;
      if (throws) throw std::runtime_error("manifest writer failed");
      return sim::log::ManifestResult{bytes, schema_ok};
    };
  }
};

// A sink setup for a run folder under the test output root.
inline sim::log::LogSinkSetup setup_for(const fs::path& run_dir, sim::log::LogLevel level) {
  sim::log::LogSinkSetup s;
  s.run_dir = run_dir;
  s.run = 7;
  s.level = level;
  s.t_end_us = 4'000'000;
  return s;
}

inline sim::log::ManifestView view_for(sim::log::LogLevel level) {
  return sim::log::ManifestView{"SCN-BLAIR-T1", "run-7", "EDF", 20261023, 7, level};
}

// One run with its folder <test out>/<name>/SCN-BLAIR-T1/s20261023-r00007(.tmp), a fake manifest and a sink.
struct TestRun {
  fs::path dir;
  FakeManifest manifest;
  sim::log::ManifestInputs inputs;
  std::unique_ptr<sim::log::LogSink> sink;
};

inline std::unique_ptr<TestRun> make_run(std::string_view name, sim::log::LogLevel level,
                                         const std::function<void(sim::log::LogSinkSetup&)>& tweak = {},
                                         sim::log::ModelCardWriter card = {}) {
  auto r = std::make_unique<TestRun>();
  r->dir = fresh_dir(name) / "SCN-BLAIR-T1" / "s20261023-r00007";
  if (!sim::log::open_work_folder(r->dir)) throw std::runtime_error("open_work_folder failed");
  sim::log::LogSinkSetup s = setup_for(r->dir, level);
  if (tweak) tweak(s);
  r->sink = std::make_unique<sim::log::LogSink>(s, r->inputs, r->manifest.writer(), std::move(card));
  return r;
}

// Evaluator rows of the fixed set (WARN_COUNT excluded) with simple values: RATIO a = 1, b = 2; RMS a = 8, b = 2;
// MEAN y = 0.5; QUANT y = Q_p = -998000 with n = 2; COUNT n = 1.
inline std::vector<sim::core::records::EvalMetricRec> evaluator_rows() {
  namespace rec = sim::core::records;
  std::vector<rec::EvalMetricRec> rows;
  for (const rec::SummaryRowDef& d : sim::log::summary_row_set()) {
    if (d.metric == rec::kWarnCountMetric) break;
    rec::EvalMetricRec r{d.e, d.metric, d.group, d.form, true, std::nullopt, std::nullopt, std::nullopt, 0};
    switch (d.form) {
      case rec::Form::RATIO: r.a = 1.0; r.b = 2.0; r.n = 2; break;
      case rec::Form::RMS: r.a = 8.0; r.b = 2.0; r.n = 2; break;
      case rec::Form::MEAN: r.y = 0.5; r.n = 1; break;
      case rec::Form::QUANT: r.y = -998000.0; r.n = 2; break;
      default: r.n = 1; break;
    }
    rows.push_back(r);
  }
  return rows;
}

// A row of schema s whose cells all pass check_cells: 1 for integers, 1.5 for reals, true, "tok", the first enum
// token; column 1 (run) empty, as a producer leaves it.
inline std::vector<sim::core::Cell> valid_row(const sim::core::records::FileSchema& s) {
  namespace rec = sim::core::records;
  using sim::core::Cell;
  std::vector<Cell> c(s.columns.size());
  for (std::size_t i = 1; i < c.size(); ++i) {
    const rec::ColumnSpec& col = s.columns[i];
    switch (col.type) {
      case rec::ColType::INT64: c[i] = Cell{std::int64_t{1}}; break;
      case rec::ColType::UINT64: c[i] = Cell{std::uint64_t{1}}; break;
      case rec::ColType::FLOAT64: c[i] = Cell{1.5}; break;
      case rec::ColType::BOOL: c[i] = Cell{true}; break;
      case rec::ColType::STRING: c[i] = Cell{std::string_view("tok")}; break;
      case rec::ColType::ENUM: c[i] = Cell{col.tokens[0]}; break;
    }
  }
  return c;
}

// Columns first .. last (1-based) of a full row as a row part.
inline sim::core::RowPart part_of(const std::vector<sim::core::Cell>& row, std::uint16_t first, std::uint16_t last) {
  return sim::core::RowPart{first, std::span<const sim::core::Cell>(row).subspan(first - 1u, last - first + 1u)};
}

inline sim::core::RowView view_of(sim::core::FileId f, const std::vector<sim::core::Cell>& row) {
  return sim::core::RowView{sim::core::records::log_schema(f)->file, row};
}

inline std::vector<std::string> cells_of(const std::string& line) {
  std::vector<std::string> out;
  std::size_t p = 0;
  for (;;) {
    const std::size_t q = line.find(',', p);
    out.push_back(line.substr(p, q == std::string::npos ? std::string::npos : q - p));
    if (q == std::string::npos) return out;
    p = q + 1;
  }
}

inline std::string rule_of(const std::function<void()>& f) {
  try {
    f();
  } catch (const sim::core::RunAbort& e) {
    return std::string(e.error().rule) + ":" + std::string(e.error().message.view());
  }
  return "no error";
}

}  // namespace logs_test
