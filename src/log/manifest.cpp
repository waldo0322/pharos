// SPDX-License-Identifier: MIT
// src/log/manifest.cpp (sim_log). Run manifest builder (CH12 12.7, CH02 Algorithm 2.8).
#include "log/manifest.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>

#include <pharos/plugin_api.hpp>

#include "core/hash/sha256.hpp"
#include "core/records/codes.hpp"
#include "core/records/log_schema.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"

namespace sim::log {

namespace {

using serial::Array;
using serial::Member;
using serial::Object;
using serial::Value;

Value str(std::string_view s) { return Value::string(std::string(s)); }
Value opt_str(const std::optional<std::string>& s) { return s ? str(*s) : Value::null(); }
Value dec(std::int64_t v) { return Value::string(std::to_string(v)); }

Value strings(std::span<const std::string> v) {
  Array a;
  a.reserve(v.size());
  for (const std::string& s : v) a.push_back(str(s));
  return Value::array(std::move(a));
}

void add(Object& o, std::string_view name, Value v) { o.push_back(Member{std::string(name), std::move(v)}); }

std::string hex_u32(std::uint32_t v, int digits) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "0x%0*x", digits, v);
  return buf;
}

std::string eta_hex(double eta) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "0x%016llx", static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(eta)));
  return buf;
}

std::string_view mode_token(RunMode m) noexcept {
  switch (m) {
    case RunMode::GUI: return "GUI";
    case RunMode::CAMPAIGN: return "CAMPAIGN";
    case RunMode::RUN: break;
  }
  return "RUN";
}

std::string_view status_text(RunStatus s) noexcept {
  return core::records::token(static_cast<core::records::RunStatus>(static_cast<std::uint16_t>(s)));
}

bool byte_less(const std::string& a, const std::string& b) noexcept { return std::string_view(a) < std::string_view(b); }

// --- members --------------------------------------------------------------------------------------------------------

Value run_object(const ManifestRequest& req) {
  const ManifestInputs& in = req.inputs;
  Object o;
  add(o, "status", str(status_text(req.status)));
  add(o, "mode", str(mode_token(in.run.mode)));
  add(o, "policy_name", str(in.resolved ? in.resolved->policy_name : std::string("NONE")));
  add(o, "scenario_id", str(in.run.scenario_id));
  add(o, "master_seed", dec(in.run.master_seed));
  add(o, "run_index", Value::integer(in.run.run_index));
  add(o, "run_id", str(in.run.run_id));
  if (in.run.campaign) {
    const CampaignRef& c = *in.run.campaign;
    Object co;
    add(co, "id", str(c.id));
    add(co, "cell", Value::integer(c.cell));
    add(co, "stage", Value::integer(c.stage));
    add(co, "arm", opt_str(c.arm));
    add(o, "campaign", Value::object(std::move(co)));
  } else {
    add(o, "campaign", Value::null());
  }
  if (req.stop != nullptr) {
    Object so;
    add(so, "t_us", dec(req.stop->t_us));
    add(so, "code", req.stop->code.empty() ? Value::null() : str(req.stop->code));   // ABORT_USER: null
    add(so, "rule", str(req.stop->rule));
    add(so, "message", str(req.stop->message.view()));
    add(o, "stop", Value::object(std::move(so)));
  } else {
    add(o, "stop", Value::null());
  }
  return Value::object(std::move(o));
}

// An ASCII-ordered list without duplicates (CH12 12.7.1 flags.experimental_marks, flags.reference_marks).
Value sorted_strings(std::vector<std::string> v) {
  std::sort(v.begin(), v.end(), byte_less);
  v.erase(std::unique(v.begin(), v.end()), v.end());
  return strings(v);
}

// CH12 12.7.5: a run without the resolved configuration writes both mark lists empty.
Value flags_object(const ManifestInputs& in) {
  const Flags& f = in.flags;
  const bool resolved = in.resolved.has_value();
  Object o;
  add(o, "exploratory", Value::boolean(false));   // Algorithm 12.3, apply_exploratory
  add(o, "exploratory_reasons", Value::array());
  add(o, "oracle", Value::boolean(f.oracle));
  add(o, "plugin_lenient", Value::boolean(f.plugin_lenient));
  add(o, "allow_unknown_keys", Value::boolean(f.allow_unknown_keys));
  add(o, "experimental_marks", resolved ? sorted_strings(f.experimental_marks) : Value::array());
  add(o, "reference_marks", resolved ? sorted_strings(f.reference_marks) : Value::array());
  return Value::object(std::move(o));
}

Value registry_object(const RegistryInfo& r) {
  Object o;
  add(o, "hash", str(r.hash));
  add(o, "n_entries", Value::integer(r.n_entries));
  add(o, "deviations_doc", strings(r.deviations_doc));
  return Value::object(std::move(o));
}

Value schemas_object() {
  Object csv;
  for (const core::records::FileSchema& s : core::records::log_schemas()) add(csv, s.schema, str(s.version));
  serial::sort_members(csv);
  Object streams;
  for (std::size_t i = 0; i < core::kStreamCount; ++i) {
    add(streams, core::records::kStreamName[i], Value::integer(core::records::kStreamMajor[i]));
  }
  serial::sort_members(streams);
  Object o;
  add(o, "csv", Value::object(std::move(csv)));
  add(o, "streams", Value::object(std::move(streams)));
  return Value::object(std::move(o));
}

Value config_object(const ManifestInputs& in) {
  Object o;
  const ResolvedInputs* r = in.resolved ? &*in.resolved : nullptr;
  add(o, "hash", str(r ? r->hash : std::string(kEmptyObjectHash)));
  add(o, "hash_result_keys", str(r ? r->hash_result_keys : std::string(kEmptyObjectHash)));
  add(o, "hash_cell", str(r ? r->hash_cell : std::string(kEmptyObjectHash)));
  add(o, "hash_scenario", str(in.scenario ? in.scenario->hash_scenario : std::string(kEmptyObjectHash)));
  Value resolved = r ? r->config : Value::object();
  serial::sort_members_deep(resolved);
  add(o, "resolved", std::move(resolved));
  std::vector<FileDigest> files = in.config_files;
  std::stable_sort(files.begin(), files.end(), [](const FileDigest& a, const FileDigest& b) {
    return byte_less(a.path, b.path);
  });
  Array fa;
  for (const FileDigest& f : files) {
    Object fo;
    add(fo, "path", str(f.path));
    add(fo, "sha256", str(f.sha256));
    fa.push_back(Value::object(std::move(fo)));
  }
  add(o, "files", Value::array(std::move(fa)));
  return Value::object(std::move(o));
}

Value minmax(double lo, double hi) {
  Array a;
  a.push_back(Value::number(lo));
  a.push_back(Value::number(hi));
  return Value::array(std::move(a));
}

Value scenario_object(const ManifestInputs& in) {
  Object o;
  if (in.scenario && in.scenario->load) {
    const ScenarioLoad& l = *in.scenario->load;
    Object lo;
    add(lo, "max", Value::number(l.max));
    add(lo, "mean", Value::number(l.mean));
    add(lo, "t_max_us", dec(l.t_max_us));
    add(lo, "q10", Value::number(l.q10));
    add(lo, "q50", Value::number(l.q50));
    add(lo, "q90", Value::number(l.q90));
    Array n;
    for (const std::optional<std::int64_t>& c : l.n_cov) n.push_back(c ? Value::integer(*c) : Value::null());
    add(lo, "n_cov", Value::array(std::move(n)));
    add(o, "load", Value::object(std::move(lo)));
  } else {
    add(o, "load", Value::null());
  }
  Array groups;
  if (in.scenario) {
    for (const GroupStat& g : in.scenario->groups) {
      Object go;
      add(go, "name", str(g.name));
      add(go, "count", Value::integer(g.count));
      add(go, "attempts_mean", Value::number(g.attempts_mean));
      add(go, "reject_spawn", Value::integer(g.reject_spawn));
      add(go, "reject_minsep", Value::integer(g.reject_minsep));
      groups.push_back(Value::object(std::move(go)));
    }
  }
  add(o, "groups", Value::array(std::move(groups)));
  if (const std::optional<EnvelopeValue> e = in.envelope.value()) {
    Object eo;
    add(eo, "range_m", minmax(e->range_min_m, e->range_max_m));
    add(eo, "elev_rad", minmax(e->elev_min_rad, e->elev_max_rad));
    add(eo, "bearing_rad", minmax(e->bearing_min_rad, e->bearing_max_rad));
    Array out;
    for (std::string_view t : e->outside) out.push_back(str(t));
    add(eo, "outside", Value::array(std::move(out)));
    add(o, "truth_envelope", Value::object(std::move(eo)));
  } else {
    add(o, "truth_envelope", Value::null());
  }
  return Value::object(std::move(o));
}

Value model_object(const ModelRecord& m) {
  Object o;
  add(o, "id", str(m.id));
  add(o, "version", Value::integer(m.version));
  add(o, "variant", str(m.variant));
  add(o, "title", str(m.title));
  add(o, "role", str(m.role));
  add(o, "result_impact", str(m.result_impact));
  add(o, "status", str(m.status));
  add(o, "basis", str(m.basis));
  add(o, "deviations", strings(m.deviations));
  add(o, "adr", strings(m.adr));
  add(o, "deviations_run", strings(m.deviations_run));
  add(o, "citations", strings(m.citations));
  add(o, "equations", strings(m.equations));
  Object val;
  add(val, "tv", strings(m.tv));
  add(val, "tst", strings(m.tst));
  add(o, "validation", Value::object(std::move(val)));
  add(o, "approx", str(m.approx));
  Value params = m.params;
  serial::sort_members_deep(params);
  add(o, "params", std::move(params));
  add(o, "params_changed", strings(m.params_changed));
  add(o, "card_params", strings(m.card_params));
  add(o, "class", str(m.cls));
  add(o, "experimental_values", strings(m.experimental_values));
  add(o, "validation_values", strings(m.validation_values));
  add(o, "reference_changed", strings(m.reference_changed));
  return Value::object(std::move(o));
}

Value plugin_object(const PluginRecord& p) {
  Object o;
  add(o, "index", Value::integer(p.index));
  add(o, "alg_id", str(p.alg_id));
  add(o, "variant", str(p.variant));
  add(o, "short_name", str(p.short_name));
  add(o, "layers", strings(p.layers));
  add(o, "api_required", str(p.api_required));
  add(o, "l2_mode", opt_str(p.l2_mode));
  add(o, "requires_may_change", strings(p.requires_may_change));
  Array dk;
  for (const DecisionKindRecord& d : p.decision_kinds) {
    Object d_o;
    add(d_o, "name", str(d.name));
    add(d_o, "wcet_us", dec(d.wcet_us));
    add(d_o, "source", str(d.source));
    add(d_o, "basis", str(d.basis));
    dk.push_back(Value::object(std::move(d_o)));
  }
  add(o, "decision_kinds", Value::array(std::move(dk)));
  Array counters;
  for (const CounterRecord& c : p.counters) {
    Object c_o;
    add(c_o, "name", str(c.name));
    add(c_o, "integer", Value::boolean(c.integer));
    counters.push_back(Value::object(std::move(c_o)));
  }
  add(o, "counters", Value::array(std::move(counters)));
  add(o, "uses_rng", Value::boolean(p.uses_rng));
  add(o, "reads_class_meta", Value::boolean(p.reads_class_meta));
  add(o, "admission_release_rule", opt_str(p.admission_release_rule));
  if (p.policy_interface) {
    add(o, "interface", str("POLICY"));
    add(o, "events", strings(p.events));
  }
  if (p.order) add(o, "order", Value::integer(*p.order));
  return Value::object(std::move(o));
}

Value models_array(const ManifestInputs& in) {
  Array a;
  if (in.resolved) {
    std::vector<const ModelRecord*> order;
    for (const ModelRecord& m : in.resolved->models) order.push_back(&m);
    std::stable_sort(order.begin(), order.end(),
                     [](const ModelRecord* x, const ModelRecord* y) { return byte_less(x->id, y->id); });
    for (const ModelRecord* m : order) a.push_back(model_object(*m));
  }
  return Value::array(std::move(a));
}

Value plugins_array(const ManifestInputs& in) {
  std::vector<const PluginRecord*> order;
  for (const PluginRecord& p : in.plugins) order.push_back(&p);
  std::stable_sort(order.begin(), order.end(),
                   [](const PluginRecord* x, const PluginRecord* y) { return x->index < y->index; });
  Array a;
  for (const PluginRecord* p : order) a.push_back(plugin_object(*p));
  return Value::array(std::move(a));
}

Value logmeta_object(const ManifestInputs& in) {
  Object o;
  add(o, "tracker_modes", in.resolved ? strings(in.resolved->tracker_modes) : Value::array());
  add(o, "track_class_source", str("SCENARIO_PROVIDED_NO_CLASSIFIER"));
  return Value::object(std::move(o));
}

Value rng_object(const ManifestInputs& in) {
  std::vector<const RngDraw*> order;
  for (const RngDraw& d : in.rng_draws) order.push_back(&d);
  std::stable_sort(order.begin(), order.end(),
                   [](const RngDraw* x, const RngDraw* y) { return x->purpose < y->purpose; });
  Array a;
  for (const RngDraw* d : order) {
    Object o;
    add(o, "purpose", Value::integer(d->purpose));
    add(o, "name", str(d->name));
    add(o, "streams", Value::integer(d->streams));
    add(o, "draws", Value::integer(d->draws));
    a.push_back(Value::object(std::move(o)));
  }
  Object o;
  add(o, "draws", Value::array(std::move(a)));
  return Value::object(std::move(o));
}

Value tables_object(const ManifestInputs& in) {
  Array eta;
  if (in.resolved) {
    std::vector<EtaRow> rows = in.resolved->eta_k;
    std::stable_sort(rows.begin(), rows.end(), [](const EtaRow& a, const EtaRow& b) {
      return a.k != b.k ? a.k < b.k : a.pfa < b.pfa;
    });
    for (const EtaRow& r : rows) {
      Object o;
      add(o, "k", Value::integer(r.k));
      add(o, "pfa", Value::number(r.pfa));
      add(o, "eta_hex", str(eta_hex(r.eta)));
      eta.push_back(Value::object(std::move(o)));
    }
  }
  Object o;
  add(o, "eta_k", Value::array(std::move(eta)));
  return Value::object(std::move(o));
}

std::string_view schema_version_of(std::string_view path) {
  if (const std::optional<core::FileId> id = core::records::find_log_file(path)) {
    return core::records::log_schema(*id)->version;
  }
  return {};   // not a CSV log of CH12 12.2.5: the check fails at /log/files/<i>/schema
}

Value log_object(const ManifestRequest& req) {
  const ResolvedInputs* r = req.inputs.resolved ? &*req.inputs.resolved : nullptr;
  std::vector<const FileStats*> order;
  for (const FileStats& f : req.files) order.push_back(&f);
  std::stable_sort(order.begin(), order.end(),
                   [](const FileStats* a, const FileStats* b) { return byte_less(a->path, b->path); });
  Array files;
  for (const FileStats* f : order) {
    Object o;
    add(o, "path", str(f->path));
    add(o, "schema", str(schema_version_of(f->path)));
    add(o, "rows", Value::integer(static_cast<std::int64_t>(f->rows)));
    add(o, "bytes", Value::integer(static_cast<std::int64_t>(f->bytes)));
    add(o, "sha256", str(hash::to_hex(f->sha256)));
    add(o, "sha256_content", str(hash::to_hex(f->sha256_content)));
    files.push_back(Value::object(std::move(o)));
  }
  Object o;
  // CH12 12.7.5: a run without the resolved configuration writes L1, whatever level the bus was opened with.
  add(o, "level", str(level_token(r ? req.level : LogLevel::L1)));
  add(o, "files", Value::array(std::move(files)));
  return Value::object(std::move(o));
}

Value validation_array(const ManifestInputs& in) {
  Array a;
  for (const ValidationRecord& v : in.validation) {
    Object o;
    add(o, "severity", str(v.severity));
    add(o, "code", str(v.code));
    add(o, "rule", str(v.rule));
    add(o, "key", opt_str(v.key));
    add(o, "message", str(v.message));
    a.push_back(Value::object(std::move(o)));
  }
  return Value::array(std::move(a));
}

Value results_object(const hash::ResultSummary& r) {
  Object streams;
  for (const hash::StreamSummary& s : r.streams) {
    Object so;
    add(so, "major", Value::integer(s.major));
    add(so, "records", Value::integer(static_cast<std::int64_t>(s.records)));
    add(so, "digest", str(s.digest.hex()));
    add(streams, s.name, Value::object(std::move(so)));
  }
  Object o;
  add(o, "variant", str(hash::kVariantToken));
  add(o, "result_hash", str(r.result.hex()));
  add(o, "result_hash16", str(r.result.hex16()));
  add(o, "streams", Value::object(std::move(streams)));
  return Value::object(std::move(o));
}

Value env_object(const ManifestRequest& req) {
  const EnvInputs& e = req.inputs.env;
  // CH12 12.2.3 writes env.perf in UTF-16 key order; non-finite values are dropped (CH02 2.8.7).
  // Keep the first finite value per name, visiting the run's performance values before extra_perf.
  Object perf;
  const auto put = [&perf](const std::string& name, double v) {
    if (!std::isfinite(v)) return;
    for (const Member& m : perf) {
      if (m.name == name) return;
    }
    add(perf, name, Value::number(v));
  };
  for (const auto& [name, v] : e.perf) put(name, v);
  for (const auto& [name, v] : req.extra_perf) put(name, v);
  serial::sort_members(perf);
  Object o;
  add(o, "cpu_model", str(e.cpu_model));
  add(o, "fma3_enable_ret", Value::integer(e.fma3_enable_ret));
  add(o, "mxcsr_start", str(hex_u32(e.mxcsr_start, 4)));
  add(o, "mxcsr_end", e.mxcsr_end ? str(hex_u32(*e.mxcsr_end, 4)) : Value::null());
  add(o, "threads", Value::integer(e.threads));
  add(o, "os", str(e.os));
  add(o, "wall_start_utc", str(e.wall_start_utc));
  add(o, "wall_end_utc", str(e.wall_end_utc));
  add(o, "wall_s", Value::number(e.wall_s));
  add(o, "perf", Value::object(std::move(perf)));
  return Value::object(std::move(o));
}

// --- checks ---------------------------------------------------------------------------------------------------------

const Value* member(const Value& v, std::string_view name) { return v.is_object() ? v.find(name) : nullptr; }

bool flag(const Value& m, std::string_view group, std::string_view name) {
  const Value* g = member(m, group);
  const Value* f = g ? member(*g, name) : nullptr;
  return f != nullptr && f->is_bool() && f->as_bool();
}

bool has_string(const Value* v, std::string_view s) {
  return v != nullptr && v->is_string() && v->as_string() == s;
}

bool empty_array(const Value* v) { return v != nullptr && v->is_array() && v->as_array().empty(); }
bool non_empty_array(const Value* v) { return v != nullptr && v->is_array() && !v->as_array().empty(); }

// A scalar or a member name as the CH12 12.2.3 writer judges it (JCS applies the same rules).
bool writable(const Value& scalar) {
  std::string scratch;
  return serial::write_json(scalar, scratch).ok();
}

// clear_unwritable below path; first receives the pointer of the first refusal.
void clear_unwritable_at(Value& v, std::string& path, std::optional<std::string>& first) {
  const std::size_t base = path.size();
  if (v.is_array()) {
    Array& a = v.as_array();
    for (std::size_t i = 0; i < a.size(); ++i) {
      path += '/';
      path += std::to_string(i);
      clear_unwritable_at(a[i], path, first);
      path.resize(base);
    }
  } else if (v.is_object()) {
    Object& o = v.as_object();
    Object kept;
    kept.reserve(o.size());
    for (Member& m : o) {
      const bool utf8_name = writable(Value::string(m.name));
      const bool duplicate = utf8_name && std::any_of(kept.begin(), kept.end(), [&m](const Member& k) {
                               return k.name == m.name;
                             });
      if (!utf8_name || duplicate) {
        if (!first) {
          first = path;
          if (duplicate) {
            first->push_back('/');
            serial::append_pointer_token(*first, m.name);
          }
        }
        continue;
      }
      path += '/';
      serial::append_pointer_token(path, m.name);
      clear_unwritable_at(m.value, path, first);
      path.resize(base);
      kept.push_back(std::move(m));
    }
    o = std::move(kept);
  } else if (!writable(v)) {
    if (!first) first = path;
    v = Value::null();
  }
}

// CH02 2.8.1, CH12 12.7.6: only an extension entry (ID prefix ALG-EXT-) may hold a decision label EXT:<label> in
// models[].adr; the schema judges the form of each element only. The pointer of the first label that another entry
// holds, nullopt when there is none.
std::optional<std::string> label_of_built_in_entry(const Value& m) {
  const Value* models = member(m, "models");
  if (models == nullptr || !models->is_array()) return std::nullopt;
  const Array& entries = models->as_array();
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const Value* id = member(entries[i], "id");
    if (id != nullptr && id->is_string() && id->as_string().starts_with("ALG-EXT-")) continue;
    const Value* adr = member(entries[i], "adr");
    if (adr == nullptr || !adr->is_array()) continue;
    const Array& refs = adr->as_array();
    for (std::size_t j = 0; j < refs.size(); ++j) {
      if (refs[j].is_string() && refs[j].as_string().starts_with("EXT:"))
        return "/models/" + std::to_string(i) + "/adr/" + std::to_string(j);
    }
  }
  return std::nullopt;
}

// CH12 12.7 domain, CH02 Algorithm 2.8: ABORT_IO, run.stop = {t_us, E-IO, MANIFEST_SCHEMA, <first path>}.
void switch_to_schema_failure(Value& m, std::string_view pointer, Time t_end_us, const hash::ResultSummary& results) {
  Value* run = m.find("run");
  if (run == nullptr || !run->is_object()) {
    m.set("run", Value::object());
    run = m.find("run");
  }
  // CH02 2.8.7: an earlier run.stop.t_us is kept; else T_end when the loop reached SCENARIO_END (OK).
  std::string t_us = "-1";
  const Value* stop = run->find("stop");
  const Value* status = run->find("status");
  if (stop != nullptr && stop->is_object() && stop->find("t_us") != nullptr && stop->find("t_us")->is_string()) {
    t_us = stop->find("t_us")->as_string();
  } else if (has_string(status, "OK")) {
    t_us = std::to_string(t_end_us);
  }
  Object so;
  add(so, "t_us", Value::string(std::move(t_us)));
  add(so, "code", str("E-IO"));
  add(so, "rule", str("MANIFEST_SCHEMA"));
  add(so, "message", str(pointer));
  run->set("status", str("ABORT_IO"));
  run->set("stop", Value::object(std::move(so)));
  if (const Value* r = m.find("results"); r != nullptr && r->is_null()) m.set("results", results_object(results));
  m.set("manifest_digest", Value::string(manifest_digest(m)));
}

}  // namespace

// --- public functions -------------------------------------------------------------------------------------------------

ToolInfo executable_tool() {
  ToolInfo tool;
#ifdef PHAROS_POLICY_FOLDERS
  static const Value folders = serial::parse_json(
#include "generated/policy_folders.inc"
  ).value;
  tool.policy_folders = folders;
#endif
  return tool;
}

Value tool_json(const ToolInfo& t) {
  Object code;
  add(code, "tag", opt_str(t.tag));
  add(code, "commit", str(t.commit));
  add(code, "dirty", Value::boolean(t.dirty));
  Object o;
  add(o, "name", str(t.name));
  add(o, "spec_version", str(t.spec_version));
  add(o, "code", Value::object(std::move(code)));
  if (!t.policy_folders.is_null()) add(o, "policy_folders", t.policy_folders);
  return Value::object(std::move(o));
}

Value build_json(const BuildInfo& b) {
  Object o;
  add(o, "config", str(b.config));
  add(o, "msc_full_ver", str(b.msc_full_ver));
  add(o, "windows_sdk", str(b.windows_sdk));
  add(o, "crt_link", str(b.crt_link));
  add(o, "compile_options", str(b.compile_options));
  add(o, "cmake_version", str(b.cmake_version));
  add(o, "generator", str(b.generator));
  add(o, "exe_sha256", str(b.exe_sha256));
  return Value::object(std::move(o));
}

namespace {

// meta.purpose of config.resolved (CH12 Algorithm 12.3, last condition); empty when absent.
std::string_view purpose_of(const Value& m) {
  const Value* config = member(m, "config");
  const Value* resolved = config ? member(*config, "resolved") : nullptr;
  const Value* meta = resolved ? member(*resolved, "meta") : nullptr;
  const Value* purpose = meta ? member(*meta, "purpose") : nullptr;
  return purpose != nullptr && purpose->is_string() ? std::string_view(purpose->as_string()) : std::string_view();
}

}  // namespace

std::vector<std::string> exploratory_reasons(const Value& m) {
  std::vector<std::string> reasons;
  bool undocumented = false, deferred = false;
  bool experimental = false, reference = false, validation = false;
  if (const Value* models = member(m, "models"); models != nullptr && models->is_array()) {
    for (const Value& e : models->as_array()) {
      const Value* basis = member(e, "basis");
      if (basis != nullptr && !has_string(basis, "SOURCE") && empty_array(member(e, "deviations")) &&
          empty_array(member(e, "adr"))) {
        undocumented = true;
      }
      if (has_string(member(e, "status"), "DEFERRED")) deferred = true;
      if (has_string(member(e, "class"), "EXPERIMENTAL") || non_empty_array(member(e, "experimental_values"))) {
        experimental = true;
      }
      if (non_empty_array(member(e, "reference_changed"))) reference = true;
      if (has_string(member(e, "class"), "VALIDATION") || non_empty_array(member(e, "validation_values"))) {
        validation = true;
      }
    }
  }
  const Value* flags = member(m, "flags");
  if (flags != nullptr && non_empty_array(member(*flags, "experimental_marks"))) experimental = true;
  if (flags != nullptr && non_empty_array(member(*flags, "reference_marks"))) reference = true;
  const std::string_view purpose = purpose_of(m);
  if (purpose == "VALIDATION" || purpose == "TEST") validation = false;
  if (undocumented) reasons.emplace_back("UNDOCUMENTED_BASIS");
  if (deferred) reasons.emplace_back("DEFERRED_ITEM");
  if (flag(m, "flags", "allow_unknown_keys")) reasons.emplace_back("UNKNOWN_KEYS_ALLOWED");
  if (flag(m, "flags", "oracle")) reasons.emplace_back("ORACLE");
  if (flag(m, "flags", "plugin_lenient")) reasons.emplace_back("PLUGIN_LENIENT");
  if (experimental) reasons.emplace_back("EXPERIMENTAL_VARIANT");
  if (reference) reasons.emplace_back("REFERENCE_CHANGED");
  if (validation) reasons.emplace_back("VALIDATION_VARIANT");
  return reasons;
}

void apply_exploratory(Value& m) {
  const std::vector<std::string> reasons = exploratory_reasons(m);
  Value* flags = m.find("flags");
  if (flags == nullptr || !flags->is_object()) return;
  flags->set("exploratory", Value::boolean(!reasons.empty()));
  flags->set("exploratory_reasons", strings(reasons));
}

std::string manifest_digest(const Value& m) {
  Value d = m;
  if (d.is_object()) {
    d.erase("env");
    d.erase("manifest_digest");
  }
  return serial::jcs_sha256_hex(d);
}

Value build_manifest(const ManifestRequest& req) {
  const ManifestInputs& in = req.inputs;
  Object o;
  add(o, "$schema", str(kManifestSchemaUrn));
  add(o, "tool", tool_json(in.tool));
  add(o, "build", build_json(in.build));
  add(o, "run", run_object(req));
  add(o, "flags", flags_object(in));
  add(o, "registry", registry_object(in.registry));
  add(o, "plugin_api", str(std::to_string(SIM_PLUGIN_API_MAJOR) + "." + std::to_string(SIM_PLUGIN_API_MINOR)));
  add(o, "schemas", schemas_object());
  add(o, "config", config_object(in));
  add(o, "scenario", scenario_object(in));
  add(o, "models", models_array(in));
  add(o, "plugins", plugins_array(in));
  if (in.admission) {
    Object counts;
    add(counts, "deferred", Value::integer(in.admission->deferred));
    add(counts, "admitted", Value::integer(in.admission->admitted));
    add(counts, "auto_admitted", Value::integer(in.admission->auto_admitted));
    add(counts, "rejected", Value::integer(in.admission->rejected));
    add(counts, "ended", Value::integer(in.admission->ended));
    add(o, "admission", Value::object(std::move(counts)));
  }
  add(o, "logmeta", logmeta_object(in));
  add(o, "rng", rng_object(in));
  add(o, "tables", tables_object(in));
  add(o, "log", log_object(req));
  add(o, "validation", validation_array(in));
  add(o, "results", req.status == RunStatus::REJECTED ? Value::null() : results_object(req.results));
  add(o, "env", env_object(req));
  add(o, "manifest_digest", Value::string(std::string()));
  Value m = Value::object(std::move(o));
  apply_exploratory(m);
  m.set("manifest_digest", Value::string(manifest_digest(m)));
  return m;
}

std::optional<std::string> clear_unwritable(Value& m) {
  std::string path;
  std::optional<std::string> first;
  clear_unwritable_at(m, path, first);
  return first;
}

ManifestResult finish_manifest(Value m, const serial::JsonSchema& schema, Time t_end_us,
                               const hash::ResultSummary& results) {
  ManifestResult out;
  // CH02 2.8.7: a non-finite number fails at its pointer and is written null, before the schema check and the digest.
  // Any value the JSON writer rejects triggers the diagnostic manifest (CH12 12.7).
  if (const std::optional<std::string> refused = clear_unwritable(m)) {
    out.schema_ok = false;
    out.failure_path = *refused;
  } else {
    m.set("manifest_digest", Value::string(manifest_digest(m)));
    const serial::SchemaResult check = schema.validate(m);
    if (!check.ok) {
      out.schema_ok = false;
      out.failure_path = check.failure.instance_path;
    } else if (const std::optional<std::string> label = label_of_built_in_entry(m)) {
      out.schema_ok = false;
      out.failure_path = *label;
    }
  }
  if (!out.schema_ok) switch_to_schema_failure(m, out.failure_path, t_end_us, results);
  // CH12 12.2.3 text. It cannot be refused: clear_unwritable left no refused value, and the switch adds only ASCII
  // tokens, the earlier t_us text, a pointer made of member names the writer accepted and, for a rejected run, the
  // hashes and counts of its results.
  serial::write_json(m, out.bytes);
  return out;
}

ManifestResult write_manifest(const ManifestRequest& req, const serial::JsonSchema& schema) {
  const Time t_end = req.inputs.resolved ? req.inputs.resolved->t_end_us : Time{-1};
  return finish_manifest(build_manifest(req), schema, t_end, req.results);
}

ManifestWriter make_manifest_writer(serial::JsonSchema schema, EnvEnd env_end) {
  return [schema = std::move(schema), env_end = std::move(env_end)](const ManifestRequest& req) {
    if (env_end) env_end(req.inputs.env);
    return write_manifest(req, schema);
  };
}

std::optional<serial::JsonSchema> load_embedded_schema(std::string_view path, std::string* error) {
  // Compiled schemas by path. Only successes are kept: the embedded files are fixed, so a failure repeats anyway.
  static std::mutex compiled_mutex;
  static std::map<std::string, serial::JsonSchema, std::less<>> compiled;
  const std::lock_guard<std::mutex> lock(compiled_mutex);
  if (const auto it = compiled.find(path); it != compiled.end()) return it->second;
  for (const core::registry::embedded::EmbeddedFile& f : core::registry::embedded::schema_files()) {
    if (f.path != path) continue;
    const std::string_view text(reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size());
    const serial::JsonParseResult doc = serial::parse_json(text);
    if (!doc.ok) {
      if (error != nullptr) *error = std::string(path) + ": " + doc.error.message;
      return std::nullopt;
    }
    serial::SchemaFailure fail;
    std::optional<serial::JsonSchema> s = serial::JsonSchema::compile(doc.value, &fail);
    if (!s) {
      if (error != nullptr) *error = std::string(path) + " " + fail.schema_path + ": " + fail.detail;
      return std::nullopt;
    }
    compiled.emplace(std::string(path), *s);
    return s;
  }
  if (error != nullptr) *error = std::string(path) + ": not embedded";
  return std::nullopt;
}

std::vector<std::string> result_key_exclusions(std::span<const std::string> x) {
  std::vector<std::string> k0;
  for (const std::string& p : x) {
    if (p != "run.master_seed" && p != "run.index") k0.push_back(p);
  }
  return k0;
}

std::string result_keys_hash(const Value& resolved, std::span<const std::string> k0) {
  std::vector<std::string_view> patterns(k0.begin(), k0.end());
  Value v = resolved;
  serial::prune_paths(v, patterns);
  return serial::jcs_sha256_hex(v);
}

}  // namespace sim::log
