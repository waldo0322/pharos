// SPDX-License-Identifier: MIT
// src/log/model_card.cpp (sim_log). Run model card, CH12 Algorithm 12.4 and the LaTeX template of 12.9.1.
#include "log/model_card.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "core/serial/json.hpp"
#include "core/serial/number.hpp"

namespace sim::log {

namespace {

using serial::Value;

[[noreturn]] void fail(std::string_view what) { throw ModelCardError("model card input: " + std::string(what)); }

const Value& at(const Value& v, std::string_view name, std::string_view where) {
  const Value* m = v.is_object() ? v.find(name) : nullptr;
  if (m == nullptr) fail(std::string(where) + "/" + std::string(name) + " missing");
  return *m;
}

const std::string& text(const Value& v, std::string_view name, std::string_view where) {
  const Value& m = at(v, name, where);
  if (!m.is_string()) fail(std::string(where) + "/" + std::string(name) + " is not a string");
  return m.as_string();
}

bool truth(const Value& v, std::string_view name, std::string_view where) {
  const Value& m = at(v, name, where);
  if (!m.is_bool()) fail(std::string(where) + "/" + std::string(name) + " is not a boolean");
  return m.as_bool();
}

const serial::Array& list(const Value& v, std::string_view name, std::string_view where) {
  const Value& m = at(v, name, where);
  if (!m.is_array()) fail(std::string(where) + "/" + std::string(name) + " is not an array");
  return m.as_array();
}

std::string join(std::span<const std::string> parts, std::string_view sep) {
  std::string out;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i != 0) out += sep;
    out += parts[i];
  }
  return out;
}

std::vector<std::string> string_items(const serial::Array& a) {
  std::vector<std::string> out;
  for (const Value& v : a) {
    if (v.is_string()) out.push_back(v.as_string());
  }
  return out;
}

std::string first(std::string_view s, std::size_t n) { return std::string(s.substr(0, n)); }

std::string txt(double x) { return std::string(serial::format_txt(x).view()); }

// value_text of Algorithm 12.4: an object value is "{k=v, ...}" in member order (the writer sorted the members); null
// is the empty text (the "-" rule of Algorithm 12.4 then applies).
std::string value_text(const Value& v) {
  switch (v.kind()) {
    case serial::Kind::kBool: return v.as_bool() ? "true" : "false";
    case serial::Kind::kInt: return std::to_string(v.as_int());
    case serial::Kind::kFloat: return txt(v.as_float());
    case serial::Kind::kString: return v.as_string();
    case serial::Kind::kArray: {
      std::vector<std::string> parts;
      for (const Value& e : v.as_array()) parts.push_back(value_text(e));
      return "[" + join(parts, ", ") + "]";
    }
    case serial::Kind::kObject: {
      std::vector<std::string> parts;
      for (const serial::Member& m : v.as_object()) parts.push_back(m.name + "=" + value_text(m.value));
      return "{" + join(parts, ", ") + "}";
    }
    case serial::Kind::kNull: break;
  }
  return {};
}

// Area rank of Algorithm 12.4, from the ID prefix (MDL-<AREA>-, ALG-, INF-), not from a registry field.
constexpr std::array<std::string_view, 11> kAreaRank = {"INF", "GEO", "TGT", "RAD", "TRK", "RRM",
                                                        "PLN", "EVL", "SCN", "VV",  "ALG"};
constexpr std::array<std::string_view, 8> kAreaTail = {"DOC", "SYS", "ARC", "EXE", "LOG", "GUI", "EXP", "PUB"};

std::size_t area_rank(std::string_view id) {
  std::string_view area = id.substr(0, id.find('-'));
  if (area != "ALG" && area != "INF") {
    id.remove_prefix(std::min(id.size(), area.size() + 1));
    area = id.substr(0, id.find('-'));
  }
  for (std::size_t i = 0; i < kAreaRank.size(); ++i) {
    if (kAreaRank[i] == area) return i;
  }
  for (std::size_t i = 0; i < kAreaTail.size(); ++i) {
    if (kAreaTail[i] == area) return kAreaRank.size() + i;
  }
  return kAreaRank.size() + kAreaTail.size();
}

std::string dash_if_empty(std::string s) { return s.empty() ? std::string("-") : s; }

std::string md_cell(std::string_view c) {
  std::string out;
  for (char ch : c) {
    if (ch == '\\') {
      out += "\\\\";
    } else if (ch == '|') {
      out += "\\|";
    } else {
      out += ch;
    }
  }
  return out;
}

std::string md_line(std::span<const std::string> cells) {
  std::string out = "| ";
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (i != 0) out += " | ";
    out += md_cell(cells[i]);
  }
  return out + " |";
}

std::string tex_cell(std::string_view c) {
  std::string out;
  for (char ch : c) {
    switch (ch) {
      case '\\': out += "\\textbackslash{}"; break;
      case '&': out += "\\&"; break;
      case '%': out += "\\%"; break;
      case '$': out += "\\$"; break;
      case '#': out += "\\#"; break;
      case '_': out += "\\_"; break;
      case '{': out += "\\{"; break;
      case '}': out += "\\}"; break;
      case '~': out += "\\textasciitilde{}"; break;
      case '^': out += "\\textasciicircum{}"; break;
      default: out += ch; break;
    }
  }
  return out;
}

std::string tex_line(std::span<const std::string> cells) {
  std::string out;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (i != 0) out += " & ";
    out += tex_cell(cells[i]);
  }
  return out + " \\\\";
}

const std::vector<std::string> kModelHeader = {"ID", "Description", "Role", "Variant", "Key parameters", "Equations",
                                               "Source", "Basis", "Deviations", "Evidence",
                                               "Approximation bound"};
const std::vector<std::string> kPluginHeader = {"Index", "ALG ID", "Variant", "Layers", "L2 mode",
                                                "Requires may change", "Declared WCET (us)", "Class metadata", "RNG"};

std::string separator(std::size_t columns) {
  std::string s = "|";
  for (std::size_t i = 0; i < columns; ++i) s += "---|";
  return s;
}

// The line above the model table of the Markdown card and below that of the LaTeX file; asterisk: the mark in the
// notation of the format.
std::string model_note(std::string_view asterisk) {
  return "A " + std::string(asterisk) + " after a value marks a change from the default. Deviations lists every "
         "deviation registered for the model, including those of variants that this run does not use.";
}

std::vector<std::string> model_row(const Value& e) {
  constexpr std::string_view w = "/models";
  const Value& params = at(e, "params", w);
  std::vector<std::string> changed = string_items(list(e, "params_changed", w));
  std::vector<std::string> keys = string_items(list(e, "card_params", w));
  keys.insert(keys.end(), changed.begin(), changed.end());
  std::sort(keys.begin(), keys.end());
  keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  std::vector<std::string> kp;
  for (const std::string& k : keys) {
    // Algorithm 12.4: (card_params union params_changed) intersected with keys(params).
    const Value* v = params.is_object() ? params.find(k) : nullptr;
    if (v == nullptr) continue;
    const bool star = std::find(changed.begin(), changed.end(), k) != changed.end();
    kp.push_back(k + "=" + value_text(*v) + (star ? "*" : ""));
  }
  const Value& validation = at(e, "validation", w);
  std::vector<std::string> evidence = string_items(list(validation, "tv", w));
  const std::vector<std::string> tst = string_items(list(validation, "tst", w));
  evidence.insert(evidence.end(), tst.begin(), tst.end());
  return {text(e, "id", w),
          text(e, "title", w),
          text(e, "role", w),
          text(e, "variant", w),
          join(kp, "; "),
          join(string_items(list(e, "equations", w)), ", "),
          join(string_items(list(e, "citations", w)), "; "),
          text(e, "basis", w),
          join(string_items(list(e, "deviations", w)), ", "),
          join(evidence, ", "),
          text(e, "approx", w)};
}

std::vector<std::string> plugin_row(const Value& p) {
  constexpr std::string_view w = "/plugins";
  const Value& index = at(p, "index", w);
  if (!index.is_int()) fail("/plugins/index is not an integer");
  std::vector<std::string> wcet;
  const serial::Array& kinds = list(p, "decision_kinds", w);
  for (std::size_t j = 0; j < kinds.size(); ++j) {
    const Value& d = kinds[j];
    const std::string& us = text(d, "wcet_us", w);
    std::string cell = text(d, "name", w) + "=" + us + " (" + text(d, "source", w) + ")";
    wcet.push_back(std::move(cell));
  }
  const Value& l2 = at(p, "l2_mode", w);
  return {std::to_string(index.as_int()),
          text(p, "alg_id", w),
          text(p, "variant", w),
          join(string_items(list(p, "layers", w)), ", "),
          l2.is_string() ? l2.as_string() : std::string(),
          join(string_items(list(p, "requires_may_change", w)), ", "),
          join(wcet, "; "),
          truth(p, "reads_class_meta", w) ? "yes" : "no",
          truth(p, "uses_rng", w) ? "yes" : "no"};
}

std::string run_index_text(const Value& run) {
  const Value& r = at(run, "run_index", "/run");
  if (!r.is_int()) fail("/run/run_index is not an integer");
  std::string s = std::to_string(r.as_int());
  if (s.size() < 5) s.insert(0, 5 - s.size(), '0');
  return s;
}

std::string envelope_text(const Value& scenario) {
  const Value& env = at(scenario, "truth_envelope", "/scenario");
  if (env.is_null()) return "-";
  const std::vector<std::string> outside = string_items(list(env, "outside", "/scenario/truth_envelope"));
  if (outside.empty()) return "inside";
  std::vector<std::string> parts;
  // CH01 REQ-SYS-090: RANGE, ELEV and BEARING all map to PRM-402.
  for (const std::string& axis : outside) parts.push_back(axis + " (PRM-402)");
  return "outside " + join(parts, ", ");
}

}  // namespace

RunCard make_run_card(std::string_view manifest_bytes, std::string_view executable_registry_hash,
                      const serial::JsonSchema* schema) {
  const serial::JsonParseResult parsed = serial::parse_json(manifest_bytes);
  if (!parsed.ok) fail("not JSON: " + parsed.error.message);
  const Value& m = parsed.value;
  if (schema != nullptr) {
    const serial::SchemaResult r = schema->validate(m);
    if (!r.ok) fail("schema check failed at " + r.failure.instance_path);
  }
  const Value& run = at(m, "run", "");
  if (text(run, "status", "/run") == "REJECTED") fail("/run/status is REJECTED");
  const Value& tool = at(m, "tool", "");
  const Value& code = at(tool, "code", "/tool");
  const Value& tag = at(code, "tag", "/tool/code");
  const Value& flags = at(m, "flags", "");
  const Value& registry = at(m, "registry", "");
  const Value& config = at(m, "config", "");
  const Value& results = at(m, "results", "");

  std::vector<std::string> may_change;
  const Value& resolved = at(config, "resolved", "/config");
  if (const Value* rc = resolved.is_object() ? resolved.find("radar_control") : nullptr; rc != nullptr) {
    if (const Value* pm = rc->is_object() ? rc->find("policy_may_change") : nullptr; pm != nullptr && pm->is_array()) {
      may_change = string_items(pm->as_array());
    }
  }
  // Plug-ins in plug-in index order: the header line and the plug-in table (Algorithm 12.4).
  std::vector<const Value*> plugin_order;
  for (const Value& p : list(m, "plugins", "")) plugin_order.push_back(&p);
  const auto index_of = [](const Value* p) {
    const Value* i = p->is_object() ? p->find("index") : nullptr;
    return i != nullptr && i->is_int() ? i->as_int() : std::numeric_limits<std::int64_t>::max();
  };
  std::stable_sort(plugin_order.begin(), plugin_order.end(),
                   [&index_of](const Value* a, const Value* b) { return index_of(a) < index_of(b); });
  std::vector<std::string> class_meta;
  for (const Value* p : plugin_order) {
    if (truth(*p, "reads_class_meta", "/plugins")) class_meta.push_back(text(*p, "short_name", "/plugins"));
  }
  const std::vector<std::string> reasons = string_items(list(flags, "exploratory_reasons", "/flags"));
  const std::vector<std::string> premises = string_items(list(registry, "deviations_doc", "/registry"));

  RunCard card;
  card.w_registry = text(registry, "hash", "/registry") != executable_registry_hash;
  std::vector<std::string> lines;
  lines.push_back("# Model card: " + text(run, "scenario_id", "/run") + " s" + text(run, "master_seed", "/run") +
                  "-r" + run_index_text(run));
  lines.emplace_back();
  lines.push_back("- Tool: " + text(tool, "name", "/tool") + ", specification " + text(tool, "spec_version", "/tool") +
                  ", code " + (tag.is_string() ? tag.as_string() : std::string("untagged")) + " (commit " +
                  first(text(code, "commit", "/tool/code"), 12) + ", " +
                  (truth(code, "dirty", "/tool/code") ? "dirty" : "clean") + ")");
  if (tool.find("policy_folders")) {
    for (const Value& folder : list(tool, "policy_folders", "/tool")) {
      constexpr auto path = "/tool/policy_folders";
      lines.push_back("- Policy folder: " + text(folder, "name", path) + ", " +
                      join(string_items(list(folder, "alg_ids", path)), ", ") + ", " +
                      first(text(folder, "sha256", path), 16));
    }
  }
  lines.push_back("- Policy: " + text(run, "policy_name", "/run"));
  lines.push_back("- Registry hash: " + first(text(registry, "hash", "/registry"), 16) +
                  "; configuration hash (result keys): " + first(text(config, "hash_result_keys", "/config"), 16));
  lines.push_back("- Result hash: " +
                  (results.is_object() ? text(results, "result_hash16", "/results") : std::string("-")) +
                  "; status: " + text(run, "status", "/run"));
  lines.push_back(truth(flags, "exploratory", "/flags") ? "- Standard options only: no (" + join(reasons, ", ") + ")"
                                                        : std::string("- Standard options only: yes"));
  lines.push_back(std::string("- Flags: oracle=") + (truth(flags, "oracle", "/flags") ? "1" : "0") +
                  ", plugin_lenient=" + (truth(flags, "plugin_lenient", "/flags") ? "1" : "0"));
  lines.push_back("- Policy may change: " + (may_change.empty() ? std::string("-") : join(may_change, ", ")));
  lines.push_back("- Source target envelope: " + envelope_text(at(m, "scenario", "")));
  if (!premises.empty()) lines.push_back("- Document-level premises: " + join(premises, ", "));
  lines.push_back("- Class metadata read by: " + (class_meta.empty() ? std::string("-") : join(class_meta, ", ")));
  if (card.w_registry) lines.emplace_back("- Warning: W-REGISTRY (registry of this executable differs from the manifest)");
  lines.emplace_back();

  // Model rows by (area rank, ID in ASCII order).
  std::vector<const Value*> models;
  for (const Value& e : list(m, "models", "")) models.push_back(&e);
  const auto id_of = [](const Value* e) -> std::string_view {
    const Value* id = e->is_object() ? e->find("id") : nullptr;
    return id != nullptr && id->is_string() ? std::string_view(id->as_string()) : std::string_view();
  };
  std::stable_sort(models.begin(), models.end(), [&id_of](const Value* a, const Value* b) {
    const std::string_view ia = id_of(a), ib = id_of(b);
    const std::size_t ra = area_rank(ia), rb = area_rank(ib);
    return ra != rb ? ra < rb : ia < ib;
  });
  std::vector<std::vector<std::string>> mrows;
  for (const Value* e : models) {
    std::vector<std::string> row = model_row(*e);
    for (std::string& c : row) c = dash_if_empty(std::move(c));
    mrows.push_back(std::move(row));
  }
  std::vector<std::vector<std::string>> prows;
  for (const Value* p : plugin_order) {
    std::vector<std::string> row = plugin_row(*p);
    for (std::string& c : row) c = dash_if_empty(std::move(c));
    prows.push_back(std::move(row));
  }

  lines.push_back(model_note("`*`"));
  lines.emplace_back();
  lines.push_back(md_line(kModelHeader));
  lines.push_back(separator(kModelHeader.size()));
  for (const auto& r : mrows) lines.push_back(md_line(r));
  lines.emplace_back();
  lines.push_back(md_line(kPluginHeader));
  lines.push_back(separator(kPluginHeader.size()));
  for (const auto& r : prows) lines.push_back(md_line(r));
  for (const std::string& l : lines) card.md += l + "\n";

  std::vector<std::string> tex = {
      "\\begin{longtable}{@{}p{2.6cm}p{3.0cm}lp{1.6cm}p{2.8cm}p{1.8cm}p{2.6cm}lp{1.4cm}p{1.8cm}p{2.2cm}@{}}",
      "\\toprule", join(kModelHeader, " & ") + " \\\\", "\\midrule", "\\endhead"};
  for (const auto& r : mrows) tex.push_back(tex_line(r));
  tex.emplace_back("\\bottomrule");
  tex.emplace_back("\\end{longtable}");
  tex.push_back(model_note("\\texttt{*}"));
  tex.emplace_back("\\begin{longtable}{@{}rp{2.4cm}lllp{2.4cm}p{3.0cm}ll@{}}");
  tex.emplace_back("\\toprule");
  tex.push_back(join(kPluginHeader, " & ") + " \\\\");
  tex.emplace_back("\\midrule");
  tex.emplace_back("\\endhead");
  for (const auto& r : prows) tex.push_back(tex_line(r));
  tex.emplace_back("\\bottomrule");
  tex.emplace_back("\\end{longtable}");
  for (const std::string& l : tex) card.tex += l + "\n";
  return card;
}

ModelCardWriter make_model_card_writer(std::string executable_registry_hash) {
  return [h = std::move(executable_registry_hash)](std::string_view manifest_bytes) {
    return make_run_card(manifest_bytes, h).md;
  };
}

}  // namespace sim::log
