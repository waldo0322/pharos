// SPDX-License-Identifier: MIT
// tests/unit/manifest/manifest_test_util.cpp: TV-LOG-006 inputs (CH12 12.7.7, tools/python/ch12/tv_log.py) and the
// shared fixtures of the manifest tests.
#include "manifest_test_util.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <stdexcept>

#include "core/records/stream_id.hpp"
#include "core/serial/jcs.hpp"
#include "log/manifest_models.hpp"

namespace mt {

namespace lg = sim::log;
using sim::serial::Value;

const sim::serial::JsonSchema& manifest_schema() {
  static const sim::serial::JsonSchema s = [] {
    std::string err;
    std::optional<sim::serial::JsonSchema> x = lg::load_embedded_schema(lg::kManifestSchemaPath, &err);
    if (!x) throw std::runtime_error(err);
    return *x;
  }();
  return s;
}

const sim::serial::JsonSchema& campaign_schema() {
  static const sim::serial::JsonSchema s = [] {
    std::string err;
    std::optional<sim::serial::JsonSchema> x = lg::load_embedded_schema(lg::kCampaignManifestSchemaPath, &err);
    if (!x) throw std::runtime_error(err);
    return *x;
  }();
  return s;
}

sim::hash::ResultSummary tv003_results() {
  sim::hash::RecordHasher h;
  for (const std::string& line : lines_of(read_data("tv_log_003_records.txt"))) {
    if (line.empty() || line[0] == '#') continue;
    const std::size_t a = line.find(' ');
    const std::size_t b = line.find(' ', a + 1);
    const std::string stream = line.substr(0, a);
    sim::core::StreamId s = sim::core::StreamId::TRUTH;
    if (stream == "timeline") s = sim::core::StreamId::TIMELINE;
    if (stream == "meas") s = sim::core::StreamId::MEAS;
    if (stream == "track") s = sim::core::StreamId::TRACK;
    if (stream == "eval") s = sim::core::StreamId::EVAL;
    h.add(s, unhex(line.substr(b + 1)));
  }
  return h.summary();
}

std::vector<lg::FileStats> tv004_l1_files() {
  std::vector<lg::FileStats> out;
  for (std::string_view f : {"eval_events.csv", "events.csv", "quant.csv", "summary.csv", "targets.csv", "tracks.csv"}) {
    const std::string bytes = read_data("tv_log_004/" + std::string(f));
    lg::FileStats s;
    s.path = std::string(f);
    s.rows = static_cast<std::uint64_t>(std::count(bytes.begin(), bytes.end(), '\n')) - 1u;
    s.bytes = bytes.size();
    s.sha256 = sim::hash::sha256(bytes);
    s.sha256_content = s.sha256;
    out.push_back(std::move(s));
  }
  return out;
}

namespace {

// The CH12 12.7.3 TV-LOG-002 input object (config.resolved of the TV-LOG-006 sample).
constexpr std::string_view kTv002Input =
    "{\"run\": {\"master_seed\": \"20261023\", \"index\": \"7\"},\n"
    " \"radar\": {\"dwell_time_us\": \"1000\", \"pfa\": 1e-06, \"pattern\": {\"angle_arg\": \"BE-SEPARABLE\"}},\n"
    " \"logging\": {\"level\": \"L1\", \"detail_runs_per_cell\": \"2\"},\n"
    " \"target\": [{\"rcs_mean_m2\": 1.0, \"cue_range_m\": 135000.0, \"name\": \"A\xc3\xa9\\\"x\"}],\n"
    " \"evaluation\": {\"lost\": {\"bw_source\": \"MODEL\"}, \"misassoc_count\": \"3\"},\n"
    " \"z_float_examples\": [1e21, 1e20, 1e-7, 0.000001, 100.0, -0.0, 5e-324, 0.1, 123456.789]}\n";

Value strings(std::initializer_list<std::string_view> v) {
  Value a = Value::array();
  for (std::string_view s : v) a.push_back(Value::string(std::string(s)));
  return a;
}

Value prm(std::string_view id, std::initializer_list<std::string_view> models, const Value& applies_when) {
  Value p = Value::object();
  p.set("id", Value::string(std::string(id)));
  p.set("status", Value::string("ACTIVE"));
  p.set("models", strings(models));
  if (!applies_when.is_null()) p.set("applies_when", applies_when);
  return p;
}

Value when_variant(std::string_view model, std::string_view variant) {
  Value w = Value::object();
  w.set("model", Value::string(std::string(model)));
  w.set("variant", strings({variant}));
  Value a = Value::array();
  a.push_back(std::move(w));
  return a;
}

double parse_double(std::string_view s) {
  double v = 0.0;
  std::from_chars(s.data(), s.data() + s.size(), v);
  return v;
}

}  // namespace

// PRM records of the sample (tv_log.py PRM_RECORDS) as the J form of a registry/deviations.toml.
Value tv006_deviations() {
  Value list = Value::array();
  list.push_back(prm("PRM-001", {}, Value::null()));
  list.push_back(prm("PRM-013", {}, Value::null()));
  list.push_back(prm("PRM-516", {"MDL-TGT-RCSFLUCT-v1", "MDL-RAD-LOOKCOMB-v1"}, Value::null()));
  list.push_back(prm("PRM-601", {"MDL-RAD-LINK-v1"}, when_variant("MDL-RAD-LINK-v1", "PUBLISHED")));
  list.push_back(prm("PRM-602", {"MDL-RAD-LINK-v1"}, when_variant("MDL-RAD-LINK-v1", "PUBLISHED")));
  list.push_back(prm("PRM-619", {"MDL-RRM-PFA-v1", "MDL-RAD-DETECT-v1"}, Value::null()));
  list.push_back(prm("PRM-622", {"MDL-RAD-LOOKCOMB-v1"}, when_variant("MDL-RAD-LOOKCOMB-v1", "NCI")));
  Value d = Value::object();
  d.set("prm", std::move(list));
  return d;
}

std::unique_ptr<lg::ManifestInputs> tv006_inputs() {
  auto in = std::make_unique<lg::ManifestInputs>();
  in->tool = {"PHAROS", "1.0.0", std::string("v1.0.0"), "0123456789abcdef0123456789abcdef01234567", false};
  in->build.config = "Release";
  in->build.msc_full_ver = "194435228";
  in->build.windows_sdk = "10.0.26100.0";
  in->build.crt_link = "STATIC";
  in->build.compile_options = "/std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus /O2 /Ob2 /MT";
  in->build.cmake_version = "3.31.6-msvc6";
  in->build.generator = "Ninja";
  in->build.exe_sha256 = example_hash("executable example");
  const Value deviations = tv006_deviations();
  in->registry.hash = example_hash("registry example");
  in->registry.n_entries = 102;
  in->registry.deviations_doc = lg::document_prms(deviations);
  in->run = {lg::RunMode::RUN, "SCN-BLAIR-T1", 20261023, 7, "SCN-BLAIR-T1/s20261023-r00007", std::nullopt};
  in->config_files = {{"scenarios/scn_blair_t1.toml", example_hash("scenario file example")},
                      {"config.resolved.toml", example_hash("config text example")},
                      {"scenario.resolved.toml", example_hash("scenario text example")}};

  lg::ResolvedInputs r;
  r.config = parse(kTv002Input);
  r.hash = sim::serial::jcs_sha256_hex(r.config);
  const std::vector<std::string> k0 = {"logging.*"};
  r.hash_result_keys = lg::result_keys_hash(r.config, k0);
  Value cell = r.config;
  cell.erase("run");
  cell.erase("logging");
  r.hash_cell = sim::serial::jcs_sha256_hex(cell);
  r.t_end_us = 4'000'000;
  r.policy_name = "EDF";
  r.tracker_modes = {"CV", "CT"};
  for (std::int64_t k = 1; k <= 5; ++k) {
    static constexpr std::uint64_t kEta[] = {0x402ba18a998fffa0ull, 0x4030b03c584ea13bull, 0x403321112a99bdcaull,
                                             0x403559b78c2be8c8ull, 0x40376e7851aeed6cull};
    r.eta_k.push_back({k, 1e-06, std::bit_cast<double>(kEta[k - 1])});
  }
  lg::ModelRecord edf;
  edf.id = "ALG-EDF-v1";
  edf.version = 1;
  edf.variant = "STATIC";
  edf.title = "Static periodic requests with NP-EDF dispatch";
  edf.role = "CONTROL";
  edf.result_impact = "RESULT";
  edf.status = "ACTIVE";
  edf.basis = "DESIGN";
  edf.adr = {"ADR-0011", "ADR-0092", "ADR-9010"};
  edf.citations = {"jeffay1991nonpreemptive"};
  edf.equations = {"EQ-09-001", "EQ-09-004"};
  edf.tv = {"TV-ALG-001"};
  edf.tst = {"TST-ALG-006"};
  edf.approx = "none";
  Value edges = Value::array();
  edges.push_back(Value::number(0.0));
  edf.params.set("alg.edf.aircraft.period_us", strings({"1000000"}));
  edf.params.set("alg.edf.aircraft.k", strings({"2"}));
  edf.params.set("alg.edf.aircraft.band_edges_m", std::move(edges));
  edf.cls = "STANDARD";

  lg::ModelRecord link;
  link.id = "MDL-RAD-LINK-v1";
  link.version = 1;
  link.variant = "PUBLISHED";
  link.title = "Radar equation and compressed-pulse SNR";
  link.role = "WORLD";
  link.result_impact = "RESULT";
  link.status = "ACTIVE";
  link.basis = "SOURCE";
  link.deviations = {"PRM-601", "PRM-602"};
  link.adr = {"ADR-0006"};
  link.citations = {"blair1996tr, eq. (2.1)-(2.8)", "blair1996tr, tab. 2.1"};
  for (int k = 1; k <= 9; ++k) link.equations.push_back("EQ-06-00" + std::to_string(k));
  link.tv = {"TV-RAD-001", "TV-RAD-002"};
  link.approx = "variants differ by 0.17 dB";
  link.params.set("radar.pt_w", Value::number(1e6));
  link.params.set("radar.omega0_db", Value::number(257.6));
  link.card_params = {"radar.omega0_db"};
  link.cls = "STANDARD";

  lg::ModelRecord comb;
  comb.id = "MDL-RAD-LOOKCOMB-v1";
  comb.version = 1;
  comb.variant = "BLAIR-OR";
  comb.title = "Combining of dwells within a look";
  comb.role = "WORLD";
  comb.result_impact = "RESULT";
  comb.status = "ACTIVE";
  comb.basis = "DESIGN";
  comb.deviations = {"PRM-516", "PRM-622"};
  comb.adr = {"ADR-0049", "ADR-9015"};
  comb.citations = {"blair1996tr, p. 2-1", "shnidman2002required, eq. (1)-(7)", "barton2005universal"};
  comb.equations = {"EQ-06-059", "EQ-06-060"};
  comb.tv = {"TV-RAD-017", "TV-RAD-025", "TV-RAD-026"};
  comb.approx = "exact chi-square Pd";
  comb.cls = "VALIDATION";   // BLAIR-OR is a validation variant (CH06 MDL-RAD-LOOKCOMB-v1)

  lg::ModelRecord pfa;
  pfa.id = "MDL-RRM-PFA-v1";
  pfa.version = 1;
  pfa.variant = "DECLARED";
  pfa.title = "False-alarm probability (common constant)";
  pfa.role = "CONTROL";
  pfa.result_impact = "RESULT";
  pfa.status = "ACTIVE";
  pfa.basis = "DESIGN";
  pfa.deviations = {"PRM-619"};
  pfa.adr = {"ADR-0042"};
  pfa.citations = {"blair1996tr, p. 2-7"};
  pfa.equations = {"EQ-08-028"};
  pfa.tv = {"TV-RAD-015"};
  pfa.tst = {"TST-RRM-016"};
  pfa.approx = "none";
  pfa.params.set("radar_control.pfa_lin", Value::number(1e-06));
  pfa.card_params = {"radar_control.pfa_lin"};
  pfa.cls = "STANDARD";

  // Unsorted on purpose: the builder orders models[] by ID bytes and params by UTF-16 key order.
  r.models = {std::move(pfa), std::move(edf), std::move(comb), std::move(link)};
  // deviations_run by appendix E Algorithm E.2 over the sample's PRM records.
  std::vector<std::pair<std::string, std::string>> used;
  for (const lg::ModelRecord& m : r.models) used.emplace_back(m.id, m.variant);
  for (const auto& [id, list] : lg::run_prm(deviations, used, r.config)) {
    for (lg::ModelRecord& m : r.models) {
      if (m.id == id) m.deviations_run = list;
    }
  }
  in->resolved = std::move(r);

  lg::ScenarioInputs s;
  s.hash_scenario = example_hash("scenario hash example");
  s.load = lg::ScenarioLoad{0.002, 0.002, 0, 0.002, 0.002, 0.002, {}};
  in->scenario = std::move(s);
  // scenario.truth_envelope from the two truth.csv rows of TV-LOG-004 (range_m, b_rad, e_rad = columns 13 - 15).
  for (const std::string& line : lines_of(read_data("tv_log_004/truth.csv"))) {
    if (line.empty() || line.rfind("run,", 0) == 0) continue;
    std::vector<std::string_view> cells;
    std::string_view rest = line;
    while (true) {
      const std::size_t c = rest.find(',');
      cells.push_back(rest.substr(0, c));
      if (c == std::string_view::npos) break;
      rest.remove_prefix(c + 1);
    }
    in->envelope.add(parse_double(cells[12]), parse_double(cells[13]), parse_double(cells[14]));
  }

  lg::PluginRecord edf_plugin;
  edf_plugin.index = 0;
  edf_plugin.alg_id = "ALG-EDF-v1";
  edf_plugin.variant = "STATIC";
  edf_plugin.short_name = "EDF";
  edf_plugin.layers = {"L1"};
  edf_plugin.api_required = "1.0";
  edf_plugin.reads_class_meta = true;
  in->plugins = {edf_plugin};
  in->rng_draws = {{9, "CUE", 1, 2}, {3, "RCS", 720, 1440}, {5, "PHASE", 3600, 3600}, {4, "RX-NOISE", 3600, 43200}};
  in->env = {"example CPU string", 0, 0x1f80, 0x1f80u, 1, "Windows 10.0.26100", "2026-10-23T00:00:00Z",
             "2026-10-23T00:00:02Z", 2.25, {}};   // env.perf of a RUN run: {} (CH12 12.7.1)
  return in;
}

std::unique_ptr<lg::ManifestInputs> minimal_inputs() {
  auto in = tv006_inputs();
  in->resolved.reset();
  in->scenario.reset();
  in->plugins.clear();
  in->rng_draws.clear();
  in->envelope.clear();
  in->config_files = {{"scenarios/scn_blair_t1.toml", example_hash("scenario file example")}};
  return in;
}

}  // namespace mt
