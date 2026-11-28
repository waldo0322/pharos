// SPDX-License-Identifier: MIT
// src/log/manifest_models.cpp (sim_log). models[], plugins[], registry constants, validation[] and the resolved
// configuration group of the run manifest (CH12 12.7.1, 12.7.2; appendix E Algorithm E.2).
#include "log/manifest_models.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "core/config/context.hpp"
#include "core/config/hash.hpp"
#include "core/config/writer.hpp"
#include "core/registry/embedded.hpp"
#include "core/registry/ids.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/toml_tree.hpp"
#include "log/manifest.hpp"

namespace sim::log {

namespace {

namespace reg = core::registry;
namespace cfg = core::config;
using serial::Value;

std::string_view role_token(reg::Role r) noexcept {
  switch (r) {
    case reg::Role::kWorld: return "WORLD";
    case reg::Role::kControl: return "CONTROL";
    case reg::Role::kPlan: return "PLAN";
    case reg::Role::kEval: return "EVAL";
    case reg::Role::kInf: break;
  }
  return "INF";
}

std::string_view impact_token(reg::ResultImpact r) noexcept {
  switch (r) {
    case reg::ResultImpact::kResult: return "RESULT";
    case reg::ResultImpact::kOracle: return "ORACLE";
    case reg::ResultImpact::kNone: break;
  }
  return "NONE";
}

std::string_view status_token(reg::Status s) noexcept {
  switch (s) {
    case reg::Status::kDeferred: return "DEFERRED";
    case reg::Status::kDeprecated: return "DEPRECATED";
    case reg::Status::kActive: break;
  }
  return "ACTIVE";
}

std::string_view basis_token(reg::Basis b) noexcept {
  switch (b) {
    case reg::Basis::kSource: return "SOURCE";
    case reg::Basis::kCorrected: return "CORRECTED";
    case reg::Basis::kDerived: return "DERIVED";
    case reg::Basis::kDesign: break;
  }
  return "DESIGN";
}


// The J value at a dotted path of an object (no array traversal).
const Value* json_path(const Value& root, std::string_view dotted) {
  const Value* v = &root;
  while (true) {
    const std::size_t dot = dotted.find('.');
    const std::string_view seg = dotted.substr(0, dot);
    v = v->is_object() ? v->find(seg) : nullptr;
    if (v == nullptr || dot == std::string_view::npos) return v;
    dotted.remove_prefix(dot + 1);
  }
}

bool array_has(const Value* arr, const Value& v) {
  if (arr == nullptr || !arr->is_array()) return false;
  for (const Value& e : arr->as_array()) {
    if (serial::json_equal(e, v)) return true;
  }
  return false;
}

std::vector<std::string> string_list(const Value* v) {
  std::vector<std::string> out;
  if (v == nullptr || !v->is_array()) return out;
  for (const Value& e : v->as_array()) {
    if (e.is_string()) out.push_back(e.as_string());
  }
  return out;
}

int prm_number(std::string_view id) {
  int n = 0;
  for (char c : id.substr(id.size() >= 4 ? 4 : id.size())) {
    if (c >= '0' && c <= '9') n = n * 10 + (c - '0');
  }
  return n;
}

// ACTIVE PRMs of the document in ascending numeric order.
std::vector<const Value*> active_prms(const Value& deviations) {
  std::vector<const Value*> out;
  const Value* prm = deviations.is_object() ? deviations.find("prm") : nullptr;
  if (prm == nullptr || !prm->is_array()) return out;
  for (const Value& p : prm->as_array()) {
    const Value* status = p.is_object() ? p.find("status") : nullptr;
    const Value* id = p.is_object() ? p.find("id") : nullptr;
    if (status != nullptr && status->is_string() && status->as_string() == "ACTIVE" && id != nullptr &&
        id->is_string()) {
      out.push_back(&p);
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const Value* a, const Value* b) {
    return prm_number(a->find("id")->as_string()) < prm_number(b->find("id")->as_string());
  });
  return out;
}

bool byte_less(const std::string& a, const std::string& b) noexcept { return std::string_view(a) < std::string_view(b); }

// The default the registry gives a concrete key in this run: class_values for a class key, else the first default_if
// whose condition holds, else default (CH10 10.1.6a, the rule fill applies). nullptr when there is none.
const serial::TomlValue* run_default(const cfg::SchemaMatch& m, const cfg::TreeContext& ctx) {
  if (m.element == nullptr) return nullptr;
  if (!m.cls.empty()) {
    const std::optional<serial::TomlValue>& d = m.element->class_default(m.cls);
    return d ? &*d : nullptr;
  }
  for (const cfg::ConditionalValue& cv : m.element->default_if) {
    if (ctx.evaluate(cv.when)) return &cv.value;
  }
  return m.element->default_value ? &*m.element->default_value : nullptr;
}

std::string replace_class(std::string_view key, std::string_view cls) {
  std::string out(key);
  const std::size_t p = out.find("<class>");
  if (p != std::string::npos) out.replace(p, 7, cls);
  return out;
}

// The enumeration values of one resolved value (a string, or the strings of an array).
std::vector<std::string_view> enum_values(const serial::TomlValue& v) {
  std::vector<std::string_view> out;
  if (v.is_string()) {
    out.push_back(v.as_string());
  } else if (v.is_array()) {
    for (const serial::TomlValue& e : v.as_array()) {
      if (e.is_string()) out.push_back(e.as_string());
    }
  }
  return out;
}

void sort_unique(std::vector<std::string>& v) {
  std::sort(v.begin(), v.end(), byte_less);
  v.erase(std::unique(v.begin(), v.end()), v.end());
}

}  // namespace

// --- appendix E ---------------------------------------------------------------------------------------------------------

std::vector<std::pair<std::string, std::vector<std::string>>> run_prm(
    const Value& deviations, std::span<const std::pair<std::string, std::string>> used, const Value& resolved) {
  std::map<std::string, std::vector<std::string>, std::less<>> out;
  for (const auto& u : used) out[u.first];
  for (const Value* p : active_prms(deviations)) {
    const std::vector<std::string> models = string_list(p->find("models"));
    if (models.empty()) continue;
    const std::string& pid = p->find("id")->as_string();
    const Value* applies = p->find("applies_when");
    for (const std::string& m : models) {
      const auto it = std::find_if(used.begin(), used.end(), [&](const auto& u) { return u.first == m; });
      if (it == used.end()) continue;
      if (applies == nullptr || !applies->is_array()) {
        out[m].push_back(pid);
        continue;
      }
      for (const Value& w : applies->as_array()) {
        const Value* wm = w.find("model");
        if (wm == nullptr || !wm->is_string() || wm->as_string() != m) continue;
        if (const Value* wv = w.find("variant"); wv != nullptr && !array_has(wv, Value::string(it->second))) continue;
        if (const Value* wk = w.find("key"); wk != nullptr && wk->is_string()) {
          const Value* v = json_path(resolved, wk->as_string());
          if (v == nullptr) continue;   // inactive key, or models.<id> of an item the run does not use
          if (const Value* in = w.find("in"); in != nullptr && !array_has(in, *v)) continue;
          if (const Value* not_in = w.find("not_in"); not_in != nullptr && array_has(not_in, *v)) continue;
        }
        out[m].push_back(pid);
        break;
      }
    }
  }
  std::vector<std::pair<std::string, std::vector<std::string>>> result;
  for (auto& [id, list] : out) {
    if (!list.empty()) result.emplace_back(id, std::move(list));
  }
  return result;
}

std::vector<std::string> document_prms(const Value& deviations) {
  std::vector<std::string> out;
  for (const Value* p : active_prms(deviations)) {
    const Value* models = p->find("models");
    if (models != nullptr && models->is_array() && models->as_array().empty()) out.push_back(p->find("id")->as_string());
  }
  return out;
}

const Value* deviations_document(const reg::Registry& r) {
  const reg::DataFile* d = r.find_data("registry/deviations.toml");
  return d != nullptr ? &d->content : nullptr;
}

RegistryInfo embedded_registry_info(const reg::Registry& r) {
  RegistryInfo info;
  info.hash = std::string(r.hash_hex());
  info.n_entries = static_cast<std::int64_t>(reg::embedded::registry_entry_count());
  if (const Value* d = deviations_document(r)) info.deviations_doc = document_prms(*d);
  return info;
}

// --- models[] ---------------------------------------------------------------------------------------------------------

std::vector<ModelRecord> build_models(const reg::Registry& r, const cfg::ResolvedConfig& rc, const cfg::Schema& schema,
                                      const Value& resolved_json) {
  cfg::VariantMap variants;
  for (const reg::Entry& e : r.entries()) {
    const std::string_view v = rc.variant_of(e.id);
    variants.emplace(e.id, v.empty() ? e.default_variant : std::string(v));
  }
  const cfg::TreeContext ctx(rc.tree, schema, variants);
  std::vector<std::pair<std::string, std::string>> used;
  for (const std::string& id : rc.used_items) used.emplace_back(id, std::string(rc.variant_of(id)));
  const Value* deviations = deviations_document(r);
  const auto prms = deviations != nullptr ? run_prm(*deviations, used, resolved_json)
                                          : std::vector<std::pair<std::string, std::vector<std::string>>>{};

  std::vector<ModelRecord> out;
  for (const auto& [id, variant] : used) {
    const reg::Entry* e = r.find(id);
    if (e == nullptr) continue;
    ModelRecord m;
    m.id = e->id;
    m.version = e->version;
    m.variant = variant;
    m.title = e->title;
    m.role = role_token(e->role);
    m.result_impact = impact_token(e->result_impact);
    m.status = status_token(e->status);
    m.basis = basis_token(e->basis);
    m.deviations = e->deviation;
    m.adr = e->adr;
    for (const auto& [pid, list] : prms) {
      if (pid == e->id) m.deviations_run = list;
    }
    m.citations = e->citations;
    m.equations = e->equations;
    m.tv = e->validation_tv;
    m.tst = e->validation_tst;
    m.approx = e->approx;
    const reg::Variant* run_variant = e->find_variant(variant);
    m.cls = std::string(reg::class_name(run_variant != nullptr ? run_variant->cls : reg::VariantClass::kStandard));
    // CH12 12.7.2: class placeholders expand over the classes of the run (ASCII order); keys C does not hold
    // (inactive, or optional and undeclared) are left out, and so are the element fields of [[target]] and
    // [[target_group]]; a key that several items read belongs to the item that defines it (item[0]).
    for (const reg::Param& p : e->params) {
      if (!p.item.empty() && p.item.front() != e->id) continue;
      if (p.scope == reg::Scope::kTarget || p.scope == reg::Scope::kGroup) continue;
      std::vector<std::string> keys;
      if (p.key.find("<class>") != std::string::npos) {
        for (const std::string& cls : rc.classes) keys.push_back(replace_class(p.key, cls));
      } else {
        keys.push_back(p.key);
      }
      for (const std::string& k : keys) {
        const serial::TomlValue* value = rc.find(k);
        if (value == nullptr) continue;
        m.params.set(k, serial::to_json(*value));
        // params_changed: not a key without default, and never run.master_seed or run.index (12.7.2).
        const serial::TomlValue* def = run_default(schema.match(k), ctx);
        const bool changed = def != nullptr && k != "run.master_seed" && k != "run.index" &&
                             !serial::json_equal(serial::to_json(*def), serial::to_json(*value));
        // experimental_values, validation_values: the enumeration values of the key by their registry class.
        bool class_value = false;
        for (std::string_view x : enum_values(*value)) {
          const reg::VariantClass c = p.class_of_value(x);
          if (c == reg::VariantClass::kStandard) continue;
          class_value = true;
          (c == reg::VariantClass::kExperimental ? m.experimental_values : m.validation_values)
              .push_back(k + "=" + std::string(x));
        }
        if (changed) {
          m.params_changed.push_back(k);
          // reference_changed: a REFERENCE key whose value is no validation or experimental value (12.7.2).
          if (p.layer == reg::Layer::kReference && !class_value) m.reference_changed.push_back(k);
        }
        if (p.card) m.card_params.push_back(k);
      }
    }
    std::sort(m.params_changed.begin(), m.params_changed.end(), byte_less);
    std::sort(m.card_params.begin(), m.card_params.end(), byte_less);
    sort_unique(m.experimental_values);
    sort_unique(m.validation_values);
    sort_unique(m.reference_changed);
    out.push_back(std::move(m));
  }
  std::stable_sort(out.begin(), out.end(), [](const ModelRecord& a, const ModelRecord& b) { return byte_less(a.id, b.id); });
  return out;
}

// --- plugins[] --------------------------------------------------------------------------------------------------------

PluginRecord plugin_record(std::int64_t index, const plugin::PluginMeta& meta, std::span<const std::string> wcet_source,
                           std::span<const std::string> wcet_basis) {
  PluginRecord p;
  p.index = index;
  p.alg_id = std::string(meta.alg_id);
  p.variant = std::string(meta.variant);
  p.short_name = std::string(meta.short_name);
  constexpr std::pair<plugin::Layer, std::string_view> kLayers[] = {
      {plugin::Layer::L1, "L1"}, {plugin::Layer::L2, "L2"}, {plugin::Layer::L3, "L3"}};
  for (const auto& [bit, name] : kLayers) {
    if ((meta.layers & static_cast<plugin::LayerMask>(bit)) != 0) p.layers.emplace_back(name);
  }
  p.api_required = std::to_string(meta.api_required.major) + "." + std::to_string(meta.api_required.minor);
  if ((meta.layers & static_cast<plugin::LayerMask>(plugin::Layer::L2)) != 0) {
    p.l2_mode = meta.l2_mode == plugin::L2Mode::SELECT ? "SELECT" : "KEY";
  }
  constexpr std::pair<plugin::MayChange, std::string_view> kMay[] = {{plugin::MayChange::K, "K"},
                                                                     {plugin::MayChange::SHED, "SHED"},
                                                                     {plugin::MayChange::REJECT, "REJECT"}};
  for (const auto& [bit, name] : kMay) {
    if ((meta.requires_may_change & static_cast<plugin::MayChangeMask>(bit)) != 0) {
      p.requires_may_change.emplace_back(name);
    }
  }
  for (std::size_t i = 0; i < meta.decision_kinds.size(); ++i) {
    const plugin::DecisionKindDecl& d = meta.decision_kinds[i];
    p.decision_kinds.push_back(DecisionKindRecord{std::string(d.name), d.wcet_us,
                                                  i < wcet_source.size() ? wcet_source[i] : std::string("MEASURED"),
                                                  i < wcet_basis.size() ? wcet_basis[i] : std::string()});
  }
  for (const plugin::CounterDecl& c : meta.counters) p.counters.push_back(CounterRecord{std::string(c.name), c.integer});
  p.uses_rng = meta.uses_rng;
  p.reads_class_meta = meta.reads_class_meta;
  if (!meta.admission_release_rule.empty()) p.admission_release_rule = std::string(meta.admission_release_rule);
  return p;
}

std::vector<std::string> wcet_strings(const cfg::ResolvedConfig& rc, std::string_view alg_id, std::string_view name) {
  std::vector<std::string> out;
  const serial::TomlValue* v = rc.find("alg." + reg::short_name(alg_id) + "." + std::string(name));
  if (v == nullptr || !v->is_array()) return out;
  for (const serial::TomlValue& e : v->as_array()) out.push_back(e.is_string() ? e.as_string() : std::string());
  return out;
}

// --- validation[], resolved group ---------------------------------------------------------------------------------------

std::vector<ValidationRecord> validation_records(std::span<const cfg::Message> messages) {
  std::vector<ValidationRecord> out;
  out.reserve(messages.size());
  for (const cfg::Message& m : messages) {
    ValidationRecord v;
    v.severity = m.error() ? "ERROR" : "WARNING";
    v.code = m.severity;
    v.rule = m.rule;
    if (!m.path.empty() && m.path != "-") v.key = m.path;
    v.message = m.line();
    out.push_back(std::move(v));
  }
  return out;
}

std::vector<std::string> tracker_modes_of(std::string_view imm_variant) {
  std::vector<std::string> out;
  while (!imm_variant.empty()) {
    const std::size_t dash = imm_variant.find('-');
    out.emplace_back(imm_variant.substr(0, dash));
    if (dash == std::string_view::npos) break;
    imm_variant.remove_prefix(dash + 1);
  }
  return out;
}

ResolvedInputs resolved_inputs(const cfg::ResolvedConfig& rc, const cfg::Schema& schema, const reg::Registry& r,
                               std::string_view spec_version) {
  ResolvedInputs g;
  g.config = serial::to_json(cfg::config_file_tree(rc.tree, spec_version));
  serial::sort_members_deep(g.config);
  g.hash = serial::jcs_sha256_hex(g.config);
  const std::vector<std::string> x = cfg::hash_exclusions(schema);
  g.hash_result_keys = result_keys_hash(g.config, result_key_exclusions(x));
  g.hash_cell = rc.config_hash;
  if (const serial::TomlValue* t = rc.find("run.end_us"); t != nullptr && t->is_int()) g.t_end_us = t->as_int();
  // logmeta.tracker_modes: the mode order of the MDL-TRK-IMM-v1 run variant name (CH12 12.7.1, e.g. CV-CT -> CV, CT;
  // the tracker's ModeSet builds the modes in that order).
  if (const std::string_view imm = rc.variant_of("MDL-TRK-IMM-v1"); !imm.empty()) g.tracker_modes = tracker_modes_of(imm);
  g.models = build_models(r, rc, schema, g.config);
  return g;
}

std::string key_path_of(std::string_view selector_path) {
  std::string out;
  out.reserve(selector_path.size());
  bool in_selector = false;
  for (std::size_t i = 0; i < selector_path.size(); ++i) {
    const char c = selector_path[i];
    if (!in_selector && c == '=') {   // "<path>=<VALUE>": the value is copied as it is
      out.append(selector_path.substr(i));
      return out;
    }
    if (c == '[') {
      in_selector = true;
    } else if (c == ']') {
      in_selector = false;
    } else if (!in_selector) {
      out.push_back(c);
    }
  }
  return out;
}

void set_config_flags(Flags& f, const cfg::ResolvedConfig& rc) {
  const serial::TomlValue* oracle = rc.find("oracle.enabled");
  f.oracle = oracle != nullptr && oracle->is_bool() && oracle->as_bool();
  const serial::TomlValue* mode = rc.find("plugins.error_mode");
  f.plugin_lenient = mode != nullptr && mode->is_string() && mode->as_string() == "LENIENT";
  // SPEC-GAP: CH12 12.7.1 writes an element field of flags.experimental_marks as "<field path>=<VALUE>" or "<field
  // path>" without saying which path; the resolver names the element (target[r1].kind=AIRCRAFT-RANDOM, CH10 10.5.3),
  // which the 12.7.6 pattern refuses. The marks are written as key paths (target.kind=AIRCRAFT-RANDOM), the form of the
  // pattern and of flags.reference_marks; several elements with the same field give one mark.
  f.experimental_marks.clear();
  for (const std::string& mark : rc.exploratory.experimental_marks) f.experimental_marks.push_back(key_path_of(mark));
  sort_unique(f.experimental_marks);
  // flags.reference_marks: the REFERENCE_CHANGED causes on element fields (the resolver writes them with the element
  // selector; models[].params holds no element field, so models[].reference_changed never shows them).
  f.reference_marks.clear();
  for (const cfg::ExploratoryCause& c : rc.exploratory.causes) {
    if (c.reason == cfg::ExploratoryReason::kReferenceChanged && c.what.find('[') != std::string::npos) {
      f.reference_marks.push_back(key_path_of(c.what));
    }
  }
  sort_unique(f.reference_marks);
}

}  // namespace sim::log
