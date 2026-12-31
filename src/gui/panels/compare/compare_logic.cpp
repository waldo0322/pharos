// SPDX-License-Identifier: MIT
#include "gui/panels/compare/compare_logic.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "core/serial/jcs.hpp"
#include "gui/display/number_text.hpp"

namespace sim::gui::compare {

using serial::Value;

namespace {

const Value* path_member(const Value& v, std::initializer_list<std::string_view> names) {
  const Value* m = &v;
  for (const std::string_view n : names) {
    m = m->find(n);
    if (m == nullptr) return nullptr;
  }
  return m;
}

std::string jcs_text(const Value& v) {
  std::string out;
  if (!serial::write_jcs(v, out).ok()) out.clear();  // the reader never makes a value the writer refuses
  return out;
}

std::optional<std::string> member_text(const Value& v, std::initializer_list<std::string_view> names) {
  const Value* m = path_member(v, names);
  if (m == nullptr) return std::nullopt;
  return jcs_text(*m);
}

// Seed and run number as written (run.master_seed is a decimal string, run.run_index an integer, CH12 12.7.1).
std::string scalar_text(const Value* v) {
  if (v == nullptr) return {};
  if (v->is_string()) return v->as_string();
  if (v->is_int()) return std::to_string(v->as_int());
  return jcs_text(*v);
}

void collect_leaves(const Value& v, std::string& path, std::vector<std::pair<std::string, std::string>>& out) {
  if (v.is_object() && !v.as_object().empty()) {
    for (const serial::Member& m : v.as_object()) {
      const std::size_t mark = path.size();
      if (!path.empty()) path.push_back('.');
      path.append(m.name);
      collect_leaves(m.value, path, out);
      path.resize(mark);
    }
    return;
  }
  out.emplace_back(path, jcs_text(v));
}

std::optional<double> number_of(std::string_view text) {
  if (text.empty()) return std::nullopt;
  double x = 0.0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), x);
  if (r.ec != std::errc{} || r.ptr != text.data() + text.size()) return std::nullopt;
  return x;
}

bool counted_state(std::string_view s) noexcept { return s == "FAILED" || s == "CENSORED"; }

bool recorded_variant(const Value& manifest, std::string_view item, std::string_view name) {
  const Value* models = manifest.find("models");
  if (!models || !models->is_array()) return false;
  for (const Value& model : models->as_array()) {
    const Value* id = model.find("id");
    if (!id || !id->is_string() || id->as_string() != item) continue;
    const Value* variant = model.find("variant");
    return variant && variant->is_string() && variant->as_string() == name;
  }
  return false;
}

}  // namespace

// ------------------------------------------------------------------------------------------------ open checks

std::vector<Refusal> pair_refusals(std::string_view status_a, const Value& manifest_a, std::string_view status_b,
                                   const Value& manifest_b) {
  std::vector<Refusal> out;
  if (status_a != "OK") {
    out.push_back(Refusal{RefusalKind::STATUS, Side::A, {}, std::string(status_a), std::string(status_b)});
  } else if (status_b != "OK") {
    out.push_back(Refusal{RefusalKind::STATUS, Side::B, {}, std::string(status_b), std::string(status_a)});
  }
  const std::string seed_a = scalar_text(path_member(manifest_a, {"run", "master_seed"}));
  const std::string seed_b = scalar_text(path_member(manifest_b, {"run", "master_seed"}));
  if (seed_a != seed_b) out.push_back(Refusal{RefusalKind::SEED, Side::A, {}, seed_a, seed_b});
  const std::string run_a = scalar_text(path_member(manifest_a, {"run", "run_index"}));
  const std::string run_b = scalar_text(path_member(manifest_b, {"run", "run_index"}));
  if (run_a != run_b) out.push_back(Refusal{RefusalKind::RUN_INDEX, Side::A, {}, run_a, run_b});
  return out;
}

// ------------------------------------------------------------------------------------------- key differences

bool is_policy_key(std::string_view path) noexcept {
  if (path.starts_with("track_class.")) {
    const std::string_view rest = path.substr(12);
    const auto dot = rest.find('.');
    return dot != std::string_view::npos && dot > 0 && rest.substr(dot) == ".dwells";
  }
  return path.starts_with("policy.") || path.starts_with("alg.") || path.starts_with("models.ALG-") ||
         path == "models.MDL-RRM-DECOVH-v1";
}

bool is_static_table_key(std::string_view path) noexcept {
  if (!path.starts_with("alg.edf.")) return false;
  const std::string_view rest = path.substr(8);  // "<class>.<key>"
  const std::size_t dot = rest.find('.');
  return dot != std::string_view::npos && dot > 0 && dot + 1 < rest.size() &&
         rest.find('.', dot + 1) == std::string_view::npos;
}

std::vector<std::string> result_key_exclusions(std::span<const std::string> x) {
  std::vector<std::string> k0;
  for (const std::string& p : x) {
    if (p != "run.master_seed" && p != "run.index") k0.push_back(p);
  }
  return k0;
}

std::vector<std::pair<std::string, std::string>> leaves(const Value& v) {
  std::vector<std::pair<std::string, std::string>> out;
  if (!v.is_object()) return out;
  std::string path;
  for (const serial::Member& m : v.as_object()) {
    path = m.name;
    collect_leaves(m.value, path, out);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  return out;
}

bool inactive_in(const Value& manifest, std::string_view path) {
  const Value* val = manifest.find("validation");
  if (val == nullptr || !val->is_array()) return false;
  for (const Value& e : val->as_array()) {
    const Value* code = e.find("code");
    const Value* key = e.find("key");
    if (code == nullptr || !code->is_string() || code->as_string() != "W-CFGINACTIVE") continue;
    if (key == nullptr || !key->is_string()) continue;
    const std::string& k = key->as_string();
    if (k == path || (path.size() > k.size() && path.starts_with(k) && path[k.size()] == '.')) return true;
  }
  return false;
}

std::vector<KeyDiff> key_differences(const Value& manifest_a, const Value& manifest_b, std::span<const std::string> k0) {
  std::vector<std::string_view> patterns(k0.begin(), k0.end());
  const auto result_leaves = [&patterns](const Value& m) {
    const Value* r = path_member(m, {"config", "resolved"});
    Value v = r != nullptr ? *r : Value::object();
    serial::prune_paths(v, patterns);
    return leaves(v);
  };
  const auto la = result_leaves(manifest_a);
  const auto lb = result_leaves(manifest_b);

  std::vector<KeyDiff> out;
  std::size_t i = 0, j = 0;
  while (i < la.size() || j < lb.size()) {
    KeyDiff d;
    if (j == lb.size() || (i < la.size() && la[i].first < lb[j].first)) {
      d.path = la[i].first;
      d.a = la[i++].second;
    } else if (i == la.size() || lb[j].first < la[i].first) {
      d.path = lb[j].first;
      d.b = lb[j++].second;
    } else {
      if (la[i].second == lb[j].second) {
        ++i;
        ++j;
        continue;
      }
      d.path = la[i].first;
      d.a = la[i++].second;
      d.b = lb[j++].second;
    }
    if (d.one_side()) {
      const auto& value = d.a ? *d.a : *d.b;
      // Check omitted dwell and echo settings against the saved run's model list.
      if ((d.path == "models.MDL-RRM-OVERLOAD-v1" && value == R"("DEFER-MINREV")") ||
          (d.path == "models.MDL-RRM-RELOOK-v1" && value == R"("NOMINAL")") ||
          (d.path == "models.MDL-RAD-DWELL-v1" && value == R"("BLAIR")" &&
           recorded_variant(d.a ? manifest_b : manifest_a, "MDL-RAD-DWELL-v1", "BLAIR")) ||
          (d.path == "models.MDL-RAD-MULTITGT-v1" && value == R"("SUPERPOSE-ALL")" &&
           recorded_variant(d.a ? manifest_b : manifest_a, "MDL-RAD-MULTITGT-v1", "SUPERPOSE-ALL"))) continue;
    }
    if (is_policy_key(d.path)) {
      d.cls = KeyClass::POLICY;                                         // rule 1
    } else if (!d.one_side()) {
      d.cls = KeyClass::NON_POLICY;                                     // rule 2
    } else {
      const Value& other = d.a ? manifest_b : manifest_a;               // the run the key is missing from
      d.cls = inactive_in(other, d.path) ? KeyClass::NOT_COUNTED : KeyClass::NON_POLICY;  // rule 3
    }
    out.push_back(std::move(d));
  }
  return out;
}

// -------------------------------------------------------------------------------------------- different build

std::vector<FieldDiff> build_differences(const Value& manifest_a, const Value& manifest_b) {
  std::vector<FieldDiff> out;
  const auto field = [&out](std::string name, std::optional<std::string> a, std::optional<std::string> b) {
    if (a != b) out.push_back(FieldDiff{std::move(name), std::move(a), std::move(b)});
  };
  field("tool.code.commit", member_text(manifest_a, {"tool", "code", "commit"}),
        member_text(manifest_b, {"tool", "code", "commit"}));
  field("tool.spec_version", member_text(manifest_a, {"tool", "spec_version"}),
        member_text(manifest_b, {"tool", "spec_version"}));
  // build: every member, A's order first, then the members only B has.
  const Value* ba = manifest_a.find("build");
  const Value* bb = manifest_b.find("build");
  std::vector<std::string> names;
  for (const Value* b : {ba, bb}) {
    if (b == nullptr || !b->is_object()) continue;
    for (const serial::Member& m : b->as_object()) {
      if (std::find(names.begin(), names.end(), m.name) == names.end()) names.push_back(m.name);
    }
  }
  for (const std::string& n : names) {
    field("build." + n, ba != nullptr ? member_text(*ba, {n}) : std::nullopt,
          bb != nullptr ? member_text(*bb, {n}) : std::nullopt);
  }
  field("registry.hash", member_text(manifest_a, {"registry", "hash"}), member_text(manifest_b, {"registry", "hash"}));
  return out;
}

// ------------------------------------------------------------------------------------------------- verdicts

std::optional<std::string> truth_digest(const Value& manifest) {
  const Value* d = path_member(manifest, {"results", "streams", "truth", "digest"});
  if (d == nullptr || !d->is_string() || d->as_string().empty()) return std::nullopt;
  return d->as_string();
}

std::optional<std::string> result_hash(const Value& manifest) {
  const Value* h = path_member(manifest, {"results", "result_hash"});
  if (h == nullptr || !h->is_string()) return std::nullopt;
  return h->as_string();
}

bool declares_decision_kinds(const Value& manifest) {
  const Value* p = manifest.find("plugins");
  if (p == nullptr || !p->is_array()) return false;
  for (const Value& e : p->as_array()) {
    const Value* d = e.find("decision_kinds");
    if (d != nullptr && d->is_array() && !d->as_array().empty()) return true;
  }
  return false;
}

Verdict judge(const Value& manifest_a, const Value& manifest_b, std::span<const KeyDiff> keys,
              std::span<const FieldDiff> build) {
  Verdict v;
  v.truth_a = truth_digest(manifest_a);
  v.truth_b = truth_digest(manifest_b);
  // A common-random-number pair needs matching truth digests in both manifests.
  v.crn = v.truth_a.has_value() && v.truth_a == v.truth_b;
  const std::optional<std::string> ha = result_hash(manifest_a);
  v.bit_exact = keys.empty() && ha.has_value() && ha == result_hash(manifest_b);
  for (const KeyDiff& d : keys) {
    switch (d.cls) {
      case KeyClass::POLICY: ++v.n_policy; break;
      case KeyClass::NON_POLICY:
        ++v.n_non_policy;
        v.non_policy_keys.push_back(d.path);
        break;
      case KeyClass::NOT_COUNTED: ++v.n_not_counted; break;
    }
    if (d.path == "models.MDL-RRM-DECOVH-v1") v.decovh_differs = true;
    if (is_static_table_key(d.path) && !d.one_side()) v.static_table_differs = true;
  }
  v.decovh_differs = v.decovh_differs && declares_decision_kinds(manifest_a) && declares_decision_kinds(manifest_b);
  v.different_build = !build.empty();
  v.non_policy = v.n_non_policy > 0;
  v.policy_only = v.n_non_policy == 0 && v.n_policy > 0 && !v.different_build;
  return v;
}

// ------------------------------------------------------------------------------------------ summary difference

std::vector<SummaryLine> summary_lines(std::span<const SummaryRow> a, std::span<const SummaryRow> b) {
  std::unordered_map<std::string, std::size_t> in_b;
  const auto key = [](const SummaryRow& r) { return r.metric + '\x1f' + r.group; };
  for (std::size_t i = 0; i < b.size(); ++i) in_b.emplace(key(b[i]), i);
  std::vector<bool> used(b.size(), false);
  std::vector<SummaryLine> out;
  const auto line = [](const SummaryRow& r) {
    SummaryLine l;
    l.e = r.e;
    l.metric = r.metric;
    l.group = r.group;
    l.form = r.form;
    return l;
  };
  for (const SummaryRow& ra : a) {
    SummaryLine l = line(ra);
    l.a = ra.value;
    l.n_a = ra.n;
    if (const auto it = in_b.find(key(ra)); it != in_b.end() && !used[it->second]) {
      const SummaryRow& rb = b[it->second];
      used[it->second] = true;
      l.b = rb.value;
      l.n_b = rb.n;
      const std::optional<double> xa = number_of(ra.value);
      const std::optional<double> xb = number_of(rb.value);
      if (l.form == "COUNT") {
        const auto count = [](const std::string& value) -> std::optional<std::int64_t> {
          std::int64_t n{};
          const auto end = value.data() + value.size();
          const auto result = std::from_chars(value.data(), end, n);
          if (result.ec == std::errc{} && result.ptr == end && n >= 0) return n;
          return {};
        };
        const auto a_count = count(ra.value), b_count = count(rb.value);
        if (a_count && b_count) l.delta = std::to_string(*b_count - *a_count);
      }
      if (l.delta.empty() && xa && xb && std::isfinite(*xb - *xa))
        l.delta = display::shortest_text(*xb - *xa);
    }
    out.push_back(std::move(l));
  }
  for (std::size_t i = 0; i < b.size(); ++i) {
    if (used[i]) continue;
    SummaryLine l = line(b[i]);
    l.b = b[i].value;
    l.n_b = b[i].n;
    out.push_back(std::move(l));
  }
  return out;
}

// --------------------------------------------------------------------------------------- per-target pair table

TargetPairs target_pairs(std::span<const TargetRow> a, std::span<const TargetRow> b) {
  std::map<std::int64_t, TargetLine> by_id;
  for (const TargetRow& r : a) {
    TargetLine& l = by_id[r.target_id];
    l.target_id = r.target_id;
    l.a = r;
  }
  for (const TargetRow& r : b) {
    TargetLine& l = by_id[r.target_id];
    l.target_id = r.target_id;
    l.b = r;
  }
  TargetPairs out;
  for (auto& [id, l] : by_id) {
    l.counted = l.a && l.b && counted_state(l.a->state) && counted_state(l.b->state);
    if (!l.counted) {
      ++out.counts.not_counted;
    } else {
      const bool fa = l.a->state == "FAILED";
      const bool fb = l.b->state == "FAILED";
      if (fa && fb) ++out.counts.both_fail;
      else if (fa) ++out.counts.a_only_fail;
      else if (fb) ++out.counts.b_only_fail;
      else ++out.counts.both_success;
    }
    out.lines.push_back(std::move(l));
  }
  return out;
}

}  // namespace sim::gui::compare
