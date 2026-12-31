// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_log_sink.cpp: the builder plugged into the logs unit's FINALIZE (CH12 Algorithm 12.1):
// manifest.json from ManifestInputs and the bus's own values, its model card, DONE, the envelope collected by the
// tap, the env end hook, and the REJECTED and MANIFEST_SCHEMA paths.
#include <array>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/records/log_codes.hpp"
#include "log/envelope.hpp"
#include "log/log_sink.hpp"
#include "log/manifest.hpp"
#include "log/model_card.hpp"
#include "log/run_folder.hpp"
#include "log/summary_rows.hpp"
#include "manifest_test_util.hpp"

namespace {

using sim::serial::Value;
namespace lg = sim::log;
namespace rec = sim::core::records;
using sim::core::Cell;

std::vector<rec::EvalMetricRec> evaluator_rows() {
  std::vector<rec::EvalMetricRec> rows;
  for (const rec::SummaryRowDef& d : lg::summary_row_set()) {
    if (d.metric == rec::kWarnCountMetric) break;
    rec::EvalMetricRec r{d.e, d.metric, d.group, d.form, true, std::nullopt, std::nullopt, std::nullopt, 0};
    switch (d.form) {
      case rec::Form::RATIO: r.a = 1.0; r.b = 2.0; r.n = 2; break;
      case rec::Form::RMS: r.a = 8.0; r.b = 2.0; r.n = 2; break;
      case rec::Form::MEAN: r.y = 0.5; r.n = 1; break;
      case rec::Form::QUANT: r.y = 3.0; r.n = 2; break;
      default: r.n = 1; break;
    }
    rows.push_back(r);
  }
  return rows;
}

std::array<Cell, 17> truth_row(std::int64_t t, double r, double b, double e) {
  std::array<Cell, 17> c{};
  c[1] = Cell{t};
  c[2] = Cell{std::int64_t{0}};
  for (std::size_t i = 3; i < 12; ++i) c[i] = Cell{0.0};
  c[12] = Cell{r};
  c[13] = Cell{b};
  c[14] = Cell{e};
  c[15] = Cell{true};
  c[16] = Cell{1.0};
  return c;
}

struct Run {
  mt::fs::path dir;
  std::unique_ptr<lg::ManifestInputs> inputs;
  std::unique_ptr<lg::LogSink> sink;
};

Run make_run(std::string_view name, std::unique_ptr<lg::ManifestInputs> inputs, lg::EnvEnd env_end = {}) {
  Run r;
  r.dir = mt::fresh_dir(name) / "SCN-BLAIR-T1" / "s20261023-r00007";
  REQUIRE(lg::open_work_folder(r.dir));
  r.inputs = std::move(inputs);
  lg::LogSinkSetup s;
  s.run_dir = r.dir;
  s.run = 7;
  s.level = lg::LogLevel::L1;
  s.t_end_us = 4'000'000;
  r.sink = std::make_unique<lg::LogSink>(s, *r.inputs, lg::make_manifest_writer(mt::manifest_schema(), std::move(env_end)),
                                         lg::make_model_card_writer(mt::example_hash("registry example")));
  return r;
}

}  // namespace

TEST_CASE("FINALIZE: manifest.json from the builder, model_card.md, DONE and the envelope tap", "[manifest][finalize]") {
  auto inputs = mt::tv006_inputs();
  inputs->envelope.clear();
  Run run = make_run("finalize_ok", std::move(inputs), [](lg::EnvInputs& e) {
    e.wall_end_utc = "2026-11-11T12:00:00Z";
    e.wall_s = 7.5;
  });
  lg::LogSink& sink = *run.sink;
  lg::EnvelopeTap tap(sink.manifest().envelope);
  sink.begin_run(lg::ManifestView{"SCN-BLAIR-T1", "SCN-BLAIR-T1/s20261023-r00007", "EDF", 20261023, 7, lg::LogLevel::L1});
  sink.attach(&tap);
  // truth.csv is not an L1 file, but the tap sees its rows before the file filter (CH12 12.0.3).
  const auto a = truth_row(0, 60000.0, 0.1, 0.05);
  const auto b = truth_row(50000, 60100.0, 0.2, 0.04);
  sink.row(sim::core::file_id::kTruth, sim::core::RowView{"truth.csv", a});
  sink.row(sim::core::file_id::kTruth, sim::core::RowView{"truth.csv", b});
  sink.emit_run_metrics(evaluator_rows());
  const lg::FinalResult fin = sink.finalize(lg::RunStatus::OK, nullptr, {});
  CHECK(fin.status == lg::RunStatus::OK);
  CHECK(fin.renamed);

  const std::string manifest = mt::read_file(run.dir / "manifest.json");
  const Value m = mt::parse(manifest);
  CHECK(mt::manifest_schema().validate(m).ok);
  CHECK(m.find("run")->find("status")->as_string() == "OK");
  CHECK(m.find("manifest_digest")->as_string() == lg::manifest_digest(m));
  // log.files: the L1 file set the bus wrote, in path order, with its stats.
  const auto& files = m.find("log")->find("files")->as_array();
  REQUIRE(files.size() == sink.files().size());
  for (const Value& f : files) CHECK(f.find("schema")->as_string() == "1.0");
  CHECK(files[0].find("path")->as_string() == "eval_events.csv");
  // results.result_hash is the bus's result hash (DONE).
  std::string h;
  for (std::uint8_t x : fin.result_hash) {
    static constexpr char kHex[] = "0123456789abcdef";
    h += kHex[x >> 4];
    h += kHex[x & 15u];
  }
  CHECK(m.find("results")->find("result_hash")->as_string() == h);
  // The envelope of the two truth rows.
  const Value& env = *m.find("scenario")->find("truth_envelope");
  REQUIRE(env.is_object());
  CHECK(env.find("range_m")->as_array()[0].as_double() == 60000.0);
  CHECK(env.find("range_m")->as_array()[1].as_double() == 60100.0);
  CHECK(env.find("elev_rad")->as_array()[0].as_double() == 0.04);
  // The env end hook ran at finalisation.
  CHECK(m.find("env")->find("wall_end_utc")->as_string() == "2026-11-11T12:00:00Z");
  CHECK(m.find("env")->find("wall_s")->as_double() == 7.5);
  // DONE names the manifest bytes; the card is Algorithm 12.4 of those bytes.
  const std::string done = mt::read_file(run.dir / "DONE");
  CHECK(done == lg::done_text("OK", h, mt::sha_hex(manifest)));
  CHECK(mt::read_file(run.dir / "model_card.md") == lg::make_run_card(manifest, mt::example_hash("registry example")).md);
}

TEST_CASE("FINALIZE: a REJECTED run gets the REJECTED manifest and no model card", "[manifest][finalize]") {
  Run run = make_run("finalize_rejected", mt::minimal_inputs());
  const lg::FinalResult fin = run.sink->finalize(lg::RunStatus::REJECTED, nullptr, {});
  CHECK(fin.status == lg::RunStatus::REJECTED);
  REQUIRE(fin.renamed);
  const std::string manifest = mt::read_file(run.dir / "manifest.json");
  const Value m = mt::parse(manifest);
  CHECK(mt::manifest_schema().validate(m).ok);
  CHECK(m.find("results")->is_null());
  REQUIRE(m.find("log")->find("files")->as_array().size() == 1);
  CHECK(m.find("log")->find("files")->as_array()[0].find("path")->as_string() == "summary.csv");
  CHECK_FALSE(mt::fs::exists(run.dir / "model_card.md"));
  CHECK(mt::read_file(run.dir / "DONE") == lg::done_text("REJECTED", "", mt::sha_hex(manifest)));
}

TEST_CASE("FINALIZE: a rejected run with a schema failure has matching results in DONE and the manifest",
          "[manifest][finalize]") {
  auto inputs = mt::minimal_inputs();
  inputs->build.exe_sha256.clear();
  Run run = make_run("finalize_rejected_schema", std::move(inputs));
  const auto fin = run.sink->finalize(lg::RunStatus::REJECTED, nullptr, {});
  REQUIRE(fin.renamed);
  REQUIRE(fin.status == lg::RunStatus::ABORT_IO);
  const auto done = lg::parse_done(mt::read_file(run.dir / "DONE"));
  REQUIRE(done);
  CHECK(done->status == "ABORT_IO");
  CHECK(done->result_hash == sim::hash::RecordHasher{}.summary().result.hex());
  const std::string manifest = mt::read_file(run.dir / "manifest.json");
  CHECK(done->manifest_sha256 == mt::sha_hex(manifest));
  const Value m = mt::parse(manifest);
  CHECK_FALSE(lg::done_contradiction(*done, m));
  CHECK(m.find("manifest_digest")->as_string() == lg::manifest_digest(m));
  REQUIRE(run.sink->final_stop() != nullptr);
  CHECK(run.sink->final_stop()->message.view() == "MANIFEST_SCHEMA: /build/exe_sha256");
}

TEST_CASE("FINALIZE: a manifest that fails the schema check makes the run ABORT_IO without a model card",
          "[manifest][finalize]") {
  auto inputs = mt::tv006_inputs();
  inputs->registry.hash = "not a hash";
  Run run = make_run("finalize_schema", std::move(inputs));
  run.sink->begin_run(
      lg::ManifestView{"SCN-BLAIR-T1", "SCN-BLAIR-T1/s20261023-r00007", "EDF", 20261023, 7, lg::LogLevel::L1});
  run.sink->emit_run_metrics(evaluator_rows());
  const lg::FinalResult fin = run.sink->finalize(lg::RunStatus::OK, nullptr, {});
  CHECK(fin.status == lg::RunStatus::ABORT_IO);
  const mt::fs::path dir = fin.renamed ? run.dir : lg::work_folder(run.dir);
  const Value m = mt::parse(mt::read_file(dir / "manifest.json"));
  CHECK(m.find("run")->find("status")->as_string() == "ABORT_IO");
  CHECK(m.find("run")->find("stop")->find("rule")->as_string() == "MANIFEST_SCHEMA");
  CHECK(m.find("run")->find("stop")->find("message")->as_string() == "/registry/hash");
  CHECK(m.find("run")->find("stop")->find("t_us")->as_string() == "4000000");
  CHECK_FALSE(mt::fs::exists(dir / "model_card.md"));
  CHECK(mt::read_file(dir / "DONE").rfind("status=ABORT_IO", 0) == 0);
}
