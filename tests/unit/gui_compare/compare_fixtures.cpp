// SPDX-License-Identifier: MIT
#include "compare_fixtures.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>

#include "core/hash/sha256.hpp"
#include "core/records/log_schema.hpp"
#include "gui/panels/compare/compare_service.hpp"

namespace ct {

namespace rec = sim::core::records;
using replay_test::read_data;

namespace {

std::string hex_of(std::string_view text) { return sim::hash::to_hex(sim::hash::sha256(text)); }

std::string_view policy_name(Policy p) {
  switch (p) {
    case Policy::EDF:
    case Policy::EDF_OTHER_TABLE: return "EDF";
    case Policy::VKB: return "VKB";
    case Policy::WB: return "WB";
    case Policy::QRAM: return "QRAM";
  }
  return "EDF";
}

std::string_view usual_decovh(Policy p) {
  switch (p) {
    case Policy::EDF:
    case Policy::EDF_OTHER_TABLE: return "ZERO";
    case Policy::VKB:
    case Policy::QRAM: return "RESERVE-ONLY";
    case Policy::WB: return "HOLD-DECLARED";
  }
  return "ZERO";
}

std::string policy_part(Policy p) {
  switch (p) {
    case Policy::EDF:
    case Policy::EDF_OTHER_TABLE: {
      const std::string period = p == Policy::EDF ? R"(["2000000","1000000"])" : R"(["2000000","500000"])";
      return R"("policy":{"plugins":["ALG-EDF-v1"]},"alg":{"edf":{"aircraft":{"band_edges_m":[0,60000],"period_us":)" +
             period + R"(,"k":["2","2"]},"band_eval":"PREDICTED"}})";
    }
    case Policy::VKB: return R"("policy":{"plugins":["ALG-VKB-v1"]},"alg":{"vkb":{"snr_control":"K-SELECT","v0":0.25}})";
    case Policy::WB: return R"("policy":{"plugins":["ALG-WB-v1"]},"alg":{"wb":{"lambda_rule":"CONSTANT","lambda":2.0}})";
    case Policy::QRAM: return R"("policy":{"plugins":["ALG-QRAM-v1"]},"alg":{"qram":{"k_set":["1","2","3"],"eps":0.01}})";
  }
  return {};
}

std::string_view alg_id(Policy p) {
  switch (p) {
    case Policy::EDF:
    case Policy::EDF_OTHER_TABLE: return "ALG-EDF-v1";
    case Policy::VKB: return "ALG-VKB-v1";
    case Policy::WB: return "ALG-WB-v1";
    case Policy::QRAM: return "ALG-QRAM-v1";
  }
  return "ALG-EDF-v1";
}

Value plugin_of(Policy p) {
  Value e = json(R"({"index":0,"alg_id":"","variant":"","short_name":"","layers":["L1"],"api_required":"1.0",
                    "l2_mode":null,"requires_may_change":[],"decision_kinds":[],"counters":[],"uses_rng":false,
                    "reads_class_meta":true,"admission_release_rule":null})");
  e.set("alg_id", Value::string(std::string(alg_id(p))));
  e.set("short_name", Value::string(std::string(policy_name(p))));
  switch (p) {
    case Policy::EDF:
    case Policy::EDF_OTHER_TABLE: e.set("variant", Value::string("STATIC")); break;
    case Policy::VKB:
      e.set("variant", Value::string("K-SELECT"));
      e.set("decision_kinds", json(R"([{"name":"VKB-SELECT","wcet_us":"40","source":"MEASURED","basis":""}])"));
      break;
    case Policy::WB:
      e.set("variant", Value::string("HOLD"));
      e.set("decision_kinds", json(R"([{"name":"WB-PLAN","wcet_us":"120","source":"MEASURED","basis":""}])"));
      break;
    case Policy::QRAM:
      e.set("variant", Value::string("DEFAULT"));
      e.set("layers", json(R"(["L1","L3"])"));
      e.set("decision_kinds", json(R"([{"name":"QRAM-ADMIT","wcet_us":"300","source":"MEASURED","basis":""}])"));
      e.set("admission_release_rule", Value::string("immediate at on_track_deleted"));
      break;
  }
  return e;
}

}  // namespace

Value json(std::string_view text) {
  sim::serial::JsonParseResult r = sim::serial::parse_json(text);
  if (!r.ok) throw std::runtime_error("fixture JSON: " + r.error.message);
  return std::move(r.value);
}

Value resolved_config(const RunSpec& r) {
  const std::string decovh = r.decovh.empty() ? std::string(usual_decovh(r.policy)) : r.decovh;
  std::string variant = "STATIC";
  if (r.policy == Policy::VKB) variant = "K-SELECT";
  if (r.policy == Policy::WB) variant = "HOLD";
  if (r.policy == Policy::QRAM) variant = "DEFAULT";
  std::string text = "{" + policy_part(r.policy) +
                     R"(,"run":{"master_seed":"20261023","index":"7"},"radar":{"dwell_time_us":"1000","pfa":1e-06},)"
                     R"("radar_control":{"policy_may_change":["K"]},"tracker":{"assoc":{"opportunistic":"OFF"}},)"
                     R"("logging":{"level":")" + r.level + R"("},)"
                     R"("target":[{"label":"ac1","rcs_mean_m2":1.0}],"models":{")" + std::string(alg_id(r.policy)) +
                     R"(":")" + variant + R"(","MDL-RRM-DECOVH-v1":")" + decovh + R"(","MDL-RRM-OVERLOAD-v1":")" +
                     r.overload + R"(","MDL-RRM-RELOOK-v1":"OFF"})";
  if (r.extra_group) text += R"(,"target_group":[{"label":"g1","count":"3"}])";
  text += "}";
  return json(text);
}

void apply(Value& m, const RunSpec& r) {
  m.find("config")->set("resolved", resolved_config(r));
  m.find("run")->set("policy_name", Value::string(std::string(policy_name(r.policy))));
  Value plugins = Value::array();
  plugins.push_back(plugin_of(r.policy));
  m.set("plugins", std::move(plugins));
  Value validation = Value::array();
  if (r.inactive_group) {
    validation.push_back(json(R"({"severity":"WARNING","code":"W-CFGINACTIVE","rule":"CFG_INACTIVE_KEY",)"
                              R"("key":"target_group","message":"W-CFGINACTIVE CFG_INACTIVE_KEY target_group"})"));
  }
  m.set("validation", std::move(validation));
  Value& results = *m.find("results");
  // Runs with the same specification get the same result hash (a rerun reproduces it).
  const std::string hash = !r.result_hash.empty() ? r.result_hash
                                                  : hex_of(std::string(policy_name(r.policy)) +
                                                           (r.policy == Policy::EDF_OTHER_TABLE ? "/T/" : "/") +
                                                           r.overload + "/" + r.decovh);
  results.set("result_hash", Value::string(hash));
  results.set("result_hash16", Value::string(hash.substr(0, 16)));
  results.find("streams")->find("truth")->set("digest", Value::string(r.truth_digest));
  Value& build = *m.find("build");
  build.set("config", Value::string(r.build_config));
  if (r.build_config != "Release") build.set("exe_sha256", Value::string(hex_of("pharos.exe " + r.build_config)));
}

Value manifest_of(const RunSpec& r) {
  Value m = json(read_data("tv_log_006_manifest.json"));
  apply(m, r);
  return m;
}

const std::vector<std::string>& k0() {
  static const std::vector<std::string> k = [] {
    std::string err;
    std::optional<std::vector<std::string>> v = sim::gui::compare::embedded_result_key_exclusions(&err);
    if (!v) throw std::runtime_error("embedded configuration schema: " + err);
    return *v;
  }();
  return k;
}

fs::path run_folder(std::string_view name, const RunSpec& r, replay_test::FinishSpec spec) {
  const fs::path dir = replay_test::fresh_dir(name);
  if (spec.config_toml.empty()) spec.config_toml = replay_test::minimal_config(4'000'000);
  if (spec.scenario_toml.empty()) spec.scenario_toml = replay_test::minimal_scenario();
  replay_test::write_tv_log_004_folder(dir, spec);
  replay_test::edit_manifest(dir, [&r](Value& m) { apply(m, r); });
  return dir;
}

void replace_log_file(const fs::path& dir, std::string_view file, std::string_view content) {
  replay_test::write_file(dir / fs::path(std::u8string(file.begin(), file.end())), content);
  replay_test::edit_manifest(dir, [&](Value& m) {
    for (Value& e : m.find("log")->find("files")->as_array()) {
      if (e.find("path")->as_string() != file) continue;
      const auto rows = static_cast<std::int64_t>(std::count(content.begin(), content.end(), '\n')) - 1;
      e.set("rows", Value::integer(rows));
      e.set("bytes", Value::integer(static_cast<std::int64_t>(content.size())));
      e.set("sha256", Value::string(hex_of(content)));
      e.set("sha256_content", Value::string(hex_of(content)));
    }
  });
}

namespace {

std::vector<std::string> split(std::string_view line) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  for (;;) {
    const std::size_t c = line.find(',', pos);
    out.emplace_back(line.substr(pos, c == std::string_view::npos ? line.npos : c - pos));
    if (c == std::string_view::npos) return out;
    pos = c + 1;
  }
}

std::string join(const std::vector<std::string>& cells) {
  std::string out;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (i > 0) out += ',';
    out += cells[i];
  }
  return out;
}

std::vector<std::string> lines_of(const std::string& text) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t lf = text.find('\n', pos);
    out.push_back(text.substr(pos, lf - pos));
    pos = lf + 1;
  }
  return out;
}

std::size_t column(sim::core::FileId f, std::string_view name) {
  return static_cast<std::size_t>(rec::find_column(*rec::log_schema(f), name)) - 1u;
}

}  // namespace

std::string targets_csv(std::span<const sim::gui::compare::TargetRow> rows) {
  const std::vector<std::string> lines = lines_of(read_data("tv_log_004/targets.csv"));
  std::string out = lines.at(0) + "\n";
  const std::vector<std::string> tpl = split(lines.at(1));
  using sim::core::file_id::kTargets;
  for (const sim::gui::compare::TargetRow& r : rows) {
    std::vector<std::string> c = tpl;
    c.at(column(kTargets, "target_id")) = std::to_string(r.target_id);
    c.at(column(kTargets, "state")) = r.state;
    c.at(column(kTargets, "cause")) = r.cause;
    if (!r.reason.empty()) c.at(column(kTargets, "sub")) = r.reason;
    out += join(c) + "\n";
  }
  return out;
}

std::string summary_csv(std::span<const std::string> values) {
  const std::vector<std::string> lines = lines_of(read_data("tv_log_004/summary.csv"));
  std::string out = lines.at(0) + "\n";
  for (std::size_t i = 1; i < lines.size(); ++i) {
    std::vector<std::string> c = split(lines[i]);
    if (i - 1 < values.size() && !values[i - 1].empty()) c.at(column(sim::core::file_id::kSummary, "value")) = values[i - 1];
    out += join(c) + "\n";
  }
  return out;
}

}  // namespace ct
