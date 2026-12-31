// SPDX-License-Identifier: MIT
#include "gui/display/policy_identity.hpp"
#include "gui/panels/compare/compare_report.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

#include "app/policy_comparison.hpp"
#include "core/records/log_schema.hpp"
#include "core/config/rules.hpp"
#include "core/registry/ids.hpp"
#include "core/serial/jcs.hpp"
#include "gui/display/number_text.hpp"
#include "gui/model/ring.hpp"
#include "gui/replay/csv_load.hpp"

namespace sim::gui::compare {

using serial::Value;
namespace rec = core::records;

namespace {

const Value* path_member(const Value& v, std::initializer_list<std::string_view> names) {
  const Value* m = &v;
  for (const std::string_view n : names) {
    m = m->find(n);
    if (m == nullptr) return nullptr;
  }
  return m;
}

std::string string_at(const Value& v, std::initializer_list<std::string_view> names) {
  const Value* m = path_member(v, names);
  return m != nullptr && m->is_string() ? m->as_string() : std::string();
}

std::optional<std::int64_t> recorded_integer(const Value* v) {
  if (!v) return {};
  if (v->is_int()) return v->as_int();
  if (!v->is_string()) return {};
  const auto& text = v->as_string();
  std::int64_t n{};
  auto result = std::from_chars(text.data(), text.data() + text.size(), n);
  if (result.ec == std::errc{} && result.ptr == text.data() + text.size()) return n;
  return {};
}

// A parsed table: column positions by name and the interned strings.
struct Parsed {
  replay::StringInterner strings;
  std::vector<Cell> cells;
  std::size_t columns = 0;
};

bool parse_table(std::string_view csv, core::FileId id, Parsed& out, std::string& error) {
  const rec::FileSchema& s = *rec::log_schema(id);
  out.columns = s.columns.size();
  const std::optional<replay::CsvError> e =
      replay::parse_csv(csv, s, out.strings, [&out](std::span<const Cell> row) { out.cells.insert(out.cells.end(), row.begin(), row.end()); });
  if (!e) return true;
  error = std::string(s.file) + ":" + std::to_string(e->line) + ": " + e->detail;
  return false;
}

std::size_t col(core::FileId id, std::string_view name) {
  return static_cast<std::size_t>(rec::find_column(*rec::log_schema(id), name)) - 1u;
}

std::string text_of(const Parsed& p, Cell c) {
  return c == kEmptyCell ? std::string() : std::string(p.strings.at(c));
}

Value opt_string(const std::optional<std::string>& s) { return s ? Value::string(*s) : Value::null(); }

std::string canonical(const Value* value) {
  std::string text;
  if (value) serial::write_jcs(*value, text);
  return text;
}

// A default dispatcher or admission role is known only when every recorded layer list is valid.
bool absent_role(const Value& manifest, std::string_view role) {
  const auto* plugins = manifest.find("plugins");
  if (!plugins || !plugins->is_array() || !path_member(manifest, {"config", "resolved"})) return false;
  for (const auto& plugin : plugins->as_array()) {
    const auto* layers = plugin.find("layers");
    if (!layers || !layers->is_array()) return false;
    for (const auto& value : layers->as_array())
      if (!value.is_string() || value.as_string() == role) return false;
  }
  return role != "L1";
}

// Checksum of the policy folder that supplies the owner of a role. Empty if its source is part of the PHAROS tree.
std::optional<std::string> policy_checksum(const Value& manifest, const Value& owner) {
  const auto* folders = path_member(manifest, {"tool", "policy_folders"});
  if (!folders || !folders->is_array()) return {};
  const auto id = string_at(owner, {"alg_id"});
  for (const auto& folder : folders->as_array()) {
    const auto* ids = folder.find("alg_ids");
    if (!ids || !ids->is_array()) continue;
    for (const auto& alg : ids->as_array())
      if (alg.is_string() && alg.as_string() == id) return string_at(folder, {"sha256"});
  }
  return {};
}

constexpr std::string_view kFolderChanged = "Policy folder changed";

std::string compare_owners(const Value& a, const Value& b, std::string_view role) {
  const auto left = app::campaign::role_owner(a, role), right = app::campaign::role_owner(b, role);
  if ((!left && !absent_role(a, role)) || (!right && !absent_role(b, role))) return "Ownership unavailable";
  if (!left || !right) return left.has_value() == right.has_value() ? "Same" : "Owner changed";
  std::string changes;
  const auto append = [&](std::string_view label) {
    if (!changes.empty()) changes += " · ";
    changes += label;
  };
  for (const auto& [field, label] : {std::pair{"alg_id", "Owner changed"}, {"variant", "Variant changed"},
         {"layers", "Owned roles changed"}, {"interface", "Interface changed"},
         {"events", "Subscriptions changed"}, {"params", "Parameters changed"},
         {"dwells", "Class dwell counts changed"}}) {
    if (canonical(left->find(field)) != canonical(right->find(field))) append(label);
  }
  if (string_at(*left, {"alg_id"}) == string_at(*right, {"alg_id"}) &&
      policy_checksum(a, *left) != policy_checksum(b, *right)) append(kFolderChanged);
  return changes.empty() ? "Same" : changes;
}

// EQ-08-025. Manifest int64 settings can be decimal strings.
std::optional<double> nominal_search(const Value& manifest) {
  const auto* c = path_member(manifest, {"config", "resolved"});
  if (!c) return {};
  const auto model = string_at(*c, {"models", "MDL-RRM-SEARCH-v1"});
  const auto setting = [&](const char* section, const char* key) {
    return recorded_integer(path_member(*c, {section, key})).value_or(-1);
  };
  if (model == "NONE") return 0.;
  if (model == "RESERVED") {
    const auto block = setting("search", "block_us"), period = setting("search", "block_period_us");
    if (block > 0 && period > 0) return static_cast<double>(block) / static_cast<double>(period);
  }
  if (model == "SCHEDULED") {
    const auto count = setting("search", "dwells_per_frame"), frame = setting("search", "frame_us");
    const auto dwell = setting("radar", "dwell_time_us"), sw = setting("radar", "beam_switch_us");
    if (count > 0 && frame > 0 && dwell > 0 && sw >= 0)
      return static_cast<double>(count) * (static_cast<double>(dwell) + static_cast<double>(sw)) /
             static_cast<double>(frame);
  }
  return {};
}

app::campaign::ComparisonValues comparison_values(const Value& m, std::span<const SummaryLine> summary, Side side) {
  const auto value = [&](std::string_view metric, std::string_view group = "ALL") -> std::optional<double> {
    const auto row = std::find_if(summary.begin(), summary.end(), [&](const auto& line) {
      return line.metric == metric && line.group == group;
    });
    if (row == summary.end()) return {};
    const auto& raw = side == Side::A ? row->a : row->b;
    if (!raw) return {};
    double x = 0.;
    const auto end = raw->data() + raw->size();
    const auto parsed = std::from_chars(raw->data(), end, x);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(x) || x < 0. ||
        (group == "ALL" ? x > 1. : x != std::floor(x))) return {};
    return x;
  };
  return {side == Side::A ? "Run A" : "Run B", nominal_search(m), value("OCC_SEARCH_FRAC"),
          value("OCC_RESERVED_FRAC"), value("DEADLINE_POSTPONED_FRAC"), value("CANCEL_BEFORE_DEADLINE_FRAC"),
          value("DEADLINE_NONIMPLICIT_FRAC"), value("FAIL_F3_FRAC"), value("N_JOBS_DISCARDED", "KIND_TRACK")};
}

}  // namespace

const MetricCheck& CompareReport::check_for(std::int64_t metric) const {
  using app::campaign::ComparisonRule;
  switch (app::campaign::comparison_rule(metric)) {
    case ComparisonRule::Effective: return deadlines;
    case ComparisonRule::Requested: return requested_deadlines;
    case ComparisonRule::Success: return success;
    case ComparisonRule::Utilization: return utilization;
    default: return search;
  }
}

RunHead run_head(const replay::RunFolder& f) {
  RunHead h;
  const std::u8string leaf = f.dir.filename().u8string();
  h.folder.assign(leaf.begin(), leaf.end());
  const std::u8string path = f.dir.u8string();
  h.folder_path.assign(path.begin(), path.end());
  const Value& m = f.manifest;
  h.run_id = string_at(m, {"run", "run_id"});
  h.scenario_id = string_at(m, {"run", "scenario_id"});
  h.build = string_at(m, {"tool", "code", "commit"});
  if (h.build.find_first_not_of('0') == std::string::npos) h.build = "Build commit unavailable";
  for (int i = 0; i < 3; ++i) {
    const auto role = "L" + std::to_string(i + 1);
    const auto owner = app::campaign::role_owner(m, role);
    if (owner) {
      const auto id = string_at(*owner, {"alg_id"});
      std::string name;
      for (const auto& plugin : m.find("plugins")->as_array())
        if (string_at(plugin, {"alg_id"}) == id) name = string_at(plugin, {"short_name"});
      h.owners[i] = display::component_label(id, name.empty() ? "Recorded component" : name);
    } else if (absent_role(m, role))
      h.owners[i] = i == 1 ? display::component_label({}) : "No admission component";
    else h.owners[i] = "Ownership unavailable";
    if (i) h.layers += " · ";
    h.layers += h.owners[i] + " (" + role + ")";
  }
  const auto policy = display::recorded_policy(m);
  h.policy_name = display::policy_identity(m);
  if (const auto expanded = display::policy_layers(policy); !expanded.empty()) h.layers = expanded;
  h.dispatch = h.owners[1];
  h.master_seed = string_at(m, {"run", "master_seed"});
  if (const Value* r = path_member(m, {"run", "run_index"}); r != nullptr && r->is_int()) h.run_index = r->as_int();
  if (const auto* thresholds = path_member(m, {"config", "resolved", "evaluation", "acc", "maneuver_thr_mps2"});
      thresholds && thresholds->is_array()) {
    for (std::size_t i = 0; i < std::min(h.manoeuvre_thresholds.size(), thresholds->as_array().size()); ++i) {
      const auto& x = thresholds->as_array()[i];
      if (x.is_number()) h.manoeuvre_thresholds[i] = plain_number(x.as_double());
    }
  }
  if (const auto* q = path_member(m, {"config", "resolved", "evaluation", "rt", "quantiles"}); q && q->is_array()) {
    for (std::size_t i = 0; i < std::min(h.quantiles.size(), q->as_array().size()); ++i) {
      const auto& p = q->as_array()[i];
      if (p.is_number()) h.quantiles[i] = display::shortest_text(p.as_double());
      else if (p.is_string()) h.quantiles[i] = p.as_string();
    }
  }
  if (const auto* times = path_member(m, {"config","resolved","evaluation","survival","report_times_s"}); times && times->is_array()) {
    for (const auto& t : times->as_array())
      h.evaluation_seconds.push_back(t.is_number() ? display::shortest_text(t.as_double()) : t.is_string() ? t.as_string() : "");
  }
  h.level = string_at(m, {"log", "level"});
  h.status = f.done_status;
  h.identity = run_identity(h.scenario_id, h.policy_name, h.master_seed, std::to_string(h.run_index),
                            display::recorded_duration(m), h.level, h.status);
  h.saved = saved_time(h.folder_path);
  h.result_hash = result_hash(m).value_or(f.result_hash);
  return h;
}

std::optional<std::vector<SummaryRow>> parse_summary(std::string_view csv, std::string& error) {
  using core::file_id::kSummary;
  Parsed p;
  if (!parse_table(csv, kSummary, p, error)) return std::nullopt;
  const std::size_t ce = col(kSummary, "e"), cm = col(kSummary, "metric"), cg = col(kSummary, "group"),
                    cf = col(kSummary, "form"), cv = col(kSummary, "value"), cn = col(kSummary, "n");
  std::vector<SummaryRow> out;
  for (std::size_t i = 0; i + p.columns <= p.cells.size(); i += p.columns) {
    const Cell* r = p.cells.data() + i;
    SummaryRow row;
    if (r[ce] != kEmptyCell) row.e = cell_as_int(r[ce]);
    row.metric = text_of(p, r[cm]);
    row.group = text_of(p, r[cg]);
    row.form = text_of(p, r[cf]);
    if (r[cv] != kEmptyFloatCell) row.value = display::shortest_text(cell_as_float(r[cv]));  // = the CSV text (EQ-12-001)
    row.n = cell_as_int(r[cn]);
    out.push_back(std::move(row));
  }
  return out;
}

std::optional<std::vector<TargetRow>> parse_targets(std::string_view csv, std::string& error) {
  using core::file_id::kTargets;
  Parsed p;
  if (!parse_table(csv, kTargets, p, error)) return std::nullopt;
  const std::size_t ci = col(kTargets, "target_id"), cs = col(kTargets, "state"), cc = col(kTargets, "cause");
  const auto reason = col(kTargets, "sub");
  const auto decision = col(kTargets, "t_evt_us"), track = col(kTargets, "primary_track_id");
  std::vector<TargetRow> out;
  for (std::size_t i = 0; i + p.columns <= p.cells.size(); i += p.columns) {
    const Cell* r = p.cells.data() + i;
    TargetRow row{cell_as_int(r[ci]), text_of(p, r[cs]), text_of(p, r[cc]), text_of(p, r[reason])};
    if (r[decision] != kEmptyCell) row.time = cell_as_int(r[decision]);
    if (r[track] != kEmptyCell) row.track = cell_as_int(r[track]);
    out.push_back(std::move(row));
  }
  return out;
}

CompareReport make_report(const CompareFolder& a, const CompareFolder& b, std::span<const std::string> k0) {
  CompareReport r;
  const Value& ma = a.folder.manifest;
  const Value& mb = b.folder.manifest;
  r.runs = {run_head(a.folder), run_head(b.folder)};
  r.runs[0].manifest_hash = a.manifest_hash;
  r.runs[1].manifest_hash = b.manifest_hash;
  r.runs[0].replay_available = a.time_axis;
  r.runs[1].replay_available = b.time_axis;
  // Two runs of one configuration differ only above the run folder (another output root, 13.3a.2): each head shows
  // its path from the first component where the two paths part.
  const std::filesystem::path pa = a.folder.dir.lexically_normal();
  const std::filesystem::path pb = b.folder.dir.lexically_normal();
  std::error_code folder_error;
  r.same_folder = std::filesystem::equivalent(pa, pb, folder_error);
  auto ia = pa.begin();
  auto ib = pb.begin();
  while (ia != pa.end() && ib != pb.end() && *ia == *ib) {
    ++ia;
    ++ib;
  }
  const auto tail = [](std::filesystem::path::iterator it, const std::filesystem::path& p) {
    std::filesystem::path t;
    for (; it != p.end(); ++it) t /= *it;
    const std::u8string s = t.u8string();
    return std::string(s.begin(), s.end());
  };
  if (ia != pa.end() && ib != pb.end()) {
    r.runs[0].folder = tail(ia, pa);
    r.runs[1].folder = tail(ib, pb);
  }
  r.keys = key_differences(ma, mb, k0);
  r.build = build_differences(ma, mb);
  r.verdict = judge(ma, mb, r.keys, r.build);

  std::array<std::vector<SummaryRow>, 2> sums;
  std::array<std::vector<TargetRow>, 2> tgts;
  const std::array<const CompareFolder*, 2> both{&a, &b};
  const auto record_error = [](std::string& dest, std::size_t side, const std::string& error) {
    if (!dest.empty()) dest += '\n';
    dest += side == 0 ? "Baseline A: " : "Candidate B: ";
    dest += error;
  };
  for (std::size_t i = 0; i < 2; ++i) {
    const replay::RunFolder& f = both[i]->folder;
    std::string err;
    const std::optional<std::string>& s = f.csv[core::file_id::kSummary];
    const std::optional<std::string>& t = f.csv[core::file_id::kTargets];
    if (auto rows = s ? parse_summary(*s, err) : std::nullopt) sums[i] = std::move(*rows);
    else record_error(r.summary_error, i, err.empty() ? "summary.csv missing" : err);
    err.clear();
    if (auto rows = t ? parse_targets(*t, err) : std::nullopt) {
      tgts[i] = std::move(*rows);
      const auto* groups = path_member(f.manifest, {"config", "resolved", "target_group"});
      const auto* individuals = path_member(f.manifest, {"config", "resolved", "target"});
      auto& names = r.runs[i].target_names;
      if (individuals && individuals->is_array()) for (const auto& target : individuals->as_array()) {
        const auto* id = target.find("id");
        if (id && id->is_int()) names[id->as_int()] = string_at(target, {"name"});
      }
      for (const auto& target : tgts[i]) {
        constexpr auto block = core::config::kTargetIdBlock;
        if (!groups || !groups->is_array() || target.target_id < block) continue;
        const auto index = static_cast<std::size_t>(target.target_id / block - 1);
        if (index >= groups->as_array().size()) continue;
        const auto& group = groups->as_array()[index];
        const auto name = string_at(group, {"name"});
        const auto count = recorded_integer(group.find("count"));
        if (!name.empty() && count && target.target_id % block < *count)
          names[target.target_id] = name + "-" + std::to_string(target.target_id % block);
      }
    }
    else {
      r.runs[i].outcomes_error = err.empty() ? "targets.csv missing" : err;
      record_error(r.target_error, i, r.runs[i].outcomes_error);
    }
  }
  r.table_error = r.summary_error + (r.summary_error.empty() || r.target_error.empty() ? "" : "\n") + r.target_error;
  if (r.summary_error.empty()) r.summary = summary_lines(sums[0], sums[1]);
  for (int i = 0; i < 3; ++i) r.role_changes[i] = compare_owners(ma, mb, "L" + std::to_string(i + 1));
  const auto left = comparison_values(ma, r.summary, Side::A), right = comparison_values(mb, r.summary, Side::B);
  const auto owner = [](const Value& m) {
    const auto request = app::campaign::role_owner(m, "L1");
    return request ? canonical(&*request) : std::string();
  };
  const auto owner_a = owner(ma), owner_b = owner(mb);
  const auto check = [&](app::campaign::ComparisonRule rule) {
    using app::campaign::ComparisonRule;
    auto result = app::campaign::check_comparison(left, right, owner_a, owner_b, rule);
    if (rule != ComparisonRule::Search && rule != ComparisonRule::Utilization &&
        r.role_changes[0] == kFolderChanged && (result.unknown || result.reason.empty()))
      return MetricCheck{"Unknown", "The L1 policy comes from a policy folder that changed between the runs, "
                                    "so its rule can differ. Use one build for both runs."};
    for (const auto* v : {&left, &right}) {
      if (result.reason.empty() && v->nominal && *v->nominal > 0 && (!v->search || !v->reserved))
        return MetricCheck{"Unknown", v->label + " lacks a valid search or reserved occupancy."};
    }
    return MetricCheck{result.unknown ? "Unknown" : result.reason.empty() ? "Comparable" : "Not comparable",
                       std::move(result.reason)};
  };
  r.search = check(app::campaign::ComparisonRule::Search);
  r.utilization = check(app::campaign::ComparisonRule::Utilization);
  r.success = check(app::campaign::ComparisonRule::Success);
  r.deadlines = check(app::campaign::ComparisonRule::Effective);
  r.requested_deadlines = check(app::campaign::ComparisonRule::Requested);
  if (r.verdict.crn && r.target_error.empty()) r.targets = target_pairs(tgts[0], tgts[1]);

  r.time_axis = a.time_axis && b.time_axis;
  if (!a.time_axis) {
    r.time_axis_side = Side::A;
    r.time_axis_block = a.time_axis_block;
  } else if (!b.time_axis) {
    r.time_axis_side = Side::B;
    r.time_axis_block = b.time_axis_block;
  }
  return r;
}

std::string_view to_token(KeyClass c) noexcept {
  switch (c) {
    case KeyClass::POLICY: return "POLICY";
    case KeyClass::NON_POLICY: return "NON_POLICY";
    case KeyClass::NOT_COUNTED: return "NOT_COUNTED";
  }
  return "NON_POLICY";
}

Value compare_dump(const CompareReport& r) {
  const Verdict& v = r.verdict;
  Value o = Value::object();
  Value roles = Value::object();
  for (int i = 0; i < 3; ++i) {
    Value entry = Value::object();
    entry.set("a", Value::string(r.runs[0].owners[i]));
    entry.set("b", Value::string(r.runs[1].owners[i]));
    entry.set("change", Value::string(r.role_changes[i]));
    roles.set("L" + std::to_string(i + 1), std::move(entry));
  }
  o.set("role_owners", std::move(roles));
  const auto qualification = [&](const char* key, const MetricCheck& check) {
    o.set(key, Value::string(check.status));
    o.set(std::string(key) + "_reason", Value::string(check.reason));
  };
  qualification("search_share", r.search);
  qualification("requested_utilization", r.utilization);
  qualification("deadline_success", r.success);
  qualification("deadlines", r.deadlines);
  qualification("requested_deadlines", r.requested_deadlines);
  o.set("crn", Value::boolean(v.crn));
  o.set("bit_exact", Value::boolean(v.bit_exact));
  o.set("policy_only", Value::boolean(v.policy_only));
  o.set("non_policy", Value::boolean(v.non_policy));
  o.set("decovh_differs", Value::boolean(v.decovh_differs));
  o.set("static_table_differs", Value::boolean(v.static_table_differs));
  o.set("different_build", Value::boolean(v.different_build));
  Value np = Value::array();
  for (const std::string& k : v.non_policy_keys) np.push_back(Value::string(k));
  o.set("non_policy_keys", std::move(np));
  Value keys = Value::array();
  for (const KeyDiff& d : r.keys) {
    Value e = Value::object();
    e.set("path", Value::string(d.path));
    e.set("class", Value::string(std::string(to_token(d.cls))));
    e.set("a", opt_string(d.a));
    e.set("b", opt_string(d.b));
    keys.push_back(std::move(e));
  }
  o.set("keys", std::move(keys));
  Value build = Value::array();
  for (const FieldDiff& d : r.build) {
    Value e = Value::object();
    e.set("field", Value::string(d.field));
    e.set("a", opt_string(d.a));
    e.set("b", opt_string(d.b));
    build.push_back(std::move(e));
  }
  o.set("build_fields", std::move(build));
  if (v.crn && r.target_error.empty()) {
    const PairCounts& c = r.targets.counts;
    Value pc = Value::object();
    pc.set("both_success", Value::integer(static_cast<std::int64_t>(c.both_success)));
    pc.set("a_only_fail", Value::integer(static_cast<std::int64_t>(c.a_only_fail)));
    pc.set("b_only_fail", Value::integer(static_cast<std::int64_t>(c.b_only_fail)));
    pc.set("both_fail", Value::integer(static_cast<std::int64_t>(c.both_fail)));
    pc.set("not_counted", Value::integer(static_cast<std::int64_t>(c.not_counted)));
    o.set("pairs", std::move(pc));
  } else {
    o.set("pairs", Value::null());
  }
  o.set("time_axis", Value::boolean(r.time_axis));
  return o;
}

}  // namespace sim::gui::compare
