// SPDX-License-Identifier: MIT
#include "gui/display/time_axis.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/panels/results/results_model.hpp"
#include <cctype>

#include "core/config/rules.hpp"
#include "gui/panels/results/model_card_doc.hpp"
#include "gui/replay/run_files.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <unordered_map>
#include <utility>

#include "gui/display/number_text.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/truth_filter.hpp"
#include "gui/panels/tables/table_common.hpp"

namespace sim::gui::results {

namespace {

using display::Quantity;

constexpr std::string_view kUs = "\xC2\xB5s";  // µs

constexpr std::array<ColumnDef, 9> kSummaryColumns{{
    {"e", Quantity::COUNT, "", false, TextRule::QUANTITY},
    {"metric", Quantity::TOKEN, "", false, TextRule::QUANTITY},
    {"group", Quantity::TOKEN, "", false, TextRule::QUANTITY},
    {"form", Quantity::TOKEN, "", false, TextRule::QUANTITY},
    {"a", Quantity::PLAIN},
    {"b", Quantity::PLAIN},
    {"y", Quantity::PLAIN},
    {"value", Quantity::PLAIN, "", false, TextRule::SUMMARY_VALUE},
    {"n", Quantity::COUNT, "", false, TextRule::QUANTITY},
}};

constexpr std::array<ColumnDef, 10> kTargetColumns{{
    {"target_id", Quantity::COUNT},
    {"class", Quantity::TOKEN},
    {"state", Quantity::TOKEN},
    {"cause", Quantity::TOKEN},
    {"sub", Quantity::TOKEN},
    {"t_evt_us", Quantity::TIME, kUs},
    {"primary_track_id", Quantity::COUNT},
    {"t_f1_us", Quantity::TIME, kUs},
    {"t_del_us", Quantity::TIME, kUs},
    {"del_reason", Quantity::TOKEN},
}};

// tracks.csv of CH12 12.6.1; rows 21 - 31 are filled by the evaluator (analyst view).
constexpr std::array<ColumnDef, 32> kTrackColumns{{
    {"run", Quantity::COUNT},
    {"track_id", Quantity::COUNT},
    {"init_cause", Quantity::TOKEN},
    {"t_create_us", Quantity::TIME, kUs},
    {"t_confirm_us", Quantity::TIME, kUs},
    {"t_end_us", Quantity::TIME, kUs},
    {"end_reason", Quantity::TOKEN},
    {"end_status", Quantity::TOKEN},
    {"n_looks", Quantity::COUNT},
    {"n_hits", Quantity::COUNT},
    {"n_misses", Quantity::COUNT},
    {"n_opp", Quantity::COUNT},
    {"n_cancelled", Quantity::COUNT},
    {"n_discarded", Quantity::COUNT},
    {"max_cons_miss", Quantity::COUNT},
    {"max_interval_us", Quantity::DURATION, kUs},
    {"mean_interval_us", Quantity::DURATION, kUs},
    {"beam_us", Quantity::DURATION, kUs},
    {"energy_j", Quantity::PLAIN, "J"},
    {"p_exist_end", Quantity::PROBABILITY},
    {"bind_target_id", Quantity::COUNT, "", true},
    {"track_role", Quantity::TOKEN, "", true},
    {"t_mis_us", Quantity::TIME, kUs, true},
    {"n_swap", Quantity::COUNT, "", true},
    {"target_state", Quantity::TOKEN, "", true},
    {"target_cause", Quantity::TOKEN, "", true},
    {"target_sub", Quantity::TOKEN, "", true},
    {"target_t_evt_us", Quantity::TIME, kUs, true},
    {"rmse_pos_m", Quantity::POSITION, "m", true},
    {"rmse_vel_mps", Quantity::SPEED, "m/s", true},
    {"n_err", Quantity::COUNT, "", true},
    {"class_id", Quantity::TOKEN},
}};

const serial::Value* at(const serial::Value* v, std::initializer_list<std::string_view> path) {
  for (const std::string_view name : path) {
    if (v == nullptr) return nullptr;
    v = v->find(name);
  }
  return v;
}

std::string text_at(const serial::Value* v, std::initializer_list<std::string_view> path) {
  const serial::Value* x = at(v, path);
  if (x == nullptr) return {};
  if (x->is_string()) return x->as_string();
  if (x->is_int()) return std::to_string(x->as_int());
  return {};
}

std::optional<bool> bool_at(const serial::Value* v, std::initializer_list<std::string_view> path) {
  const serial::Value* x = at(v, path);
  if (x == nullptr || !x->is_bool()) return std::nullopt;
  return x->as_bool();
}

// A Time written as a decimal string (TOML integers in config.resolved, CH12 12.7.1) or as a JSON integer.
std::optional<Time> time_at(const serial::Value* v, std::initializer_list<std::string_view> path) {
  const serial::Value* x = at(v, path);
  if (x == nullptr) return std::nullopt;
  if (x->is_int()) return x->as_int();
  if (x->is_string()) return cell_int(x->as_string());
  return std::nullopt;
}

std::optional<TimeSpan> clamp_span(Time a, Time b, Time t_end) {
  a = std::max<Time>(a, 0);
  b = std::min(b, t_end);
  if (b <= a) return std::nullopt;
  return TimeSpan{a, b};
}

}  // namespace

std::string recorded_target(const serial::Value* manifest, std::int64_t id) {
  using core::config::kTargetIdBlock;
  const auto* resolved = at(manifest, {"config", "resolved"});
  if (id >= kTargetIdBlock) {
    const auto* groups = at(resolved, {"target_group"});
    const auto index = static_cast<std::size_t>(id / kTargetIdBlock - 1);
    const auto member = id % kTargetIdBlock;
    if (groups && groups->is_array() && index < groups->as_array().size()) {
      const auto& group = groups->as_array()[index];
      const auto name = text_at(&group, {"name"});
      if (!name.empty() && member < time_at(&group, {"count"}).value_or(0))
        return target_label(id, name + "-" + std::to_string(member));
    }
  }
  if (const auto* targets = at(resolved, {"target"}); targets && targets->is_array())
    for (const auto& target : targets->as_array())
      if (time_at(&target, {"id"}) == id) return target_label(id, text_at(&target, {"name"}));
  return target_label(id);
}

std::span<const ColumnDef> summary_columns() noexcept { return kSummaryColumns; }
std::span<const ColumnDef> target_columns() noexcept { return kTargetColumns; }
std::span<const ColumnDef> track_columns() noexcept { return kTrackColumns; }

std::string cell_screen_text(std::string_view cell, const ColumnDef& col) {
  if (col.name == "state" || col.name == "target_state") {
    if (cell == "CENSORED") return outcome_labels[5];
    if (cell == "EXCLUDED") return outcome_labels[kExcludedFilter];
    if (cell == "FAILED") return "Failed";
  }
  if (col.name == "cause" || col.name == "target_cause") {
    for (std::size_t i = 0; i < kCauseBars.size(); ++i)
      if (cell == kCauseBars[i]) return outcome_labels[i];
  }
  if (cell == "NONE" && (col.name == "cause" || col.name == "target_cause" || col.name == "sub")) return "—";
  if (col.name == "end_reason" || col.name == "del_reason") {
    if (cell == "SHED" || cell == "REJECT") return outcome_cell(cell);
    if (cell == "EXISTENCE" || cell == "COUNT_K" || cell == "SCORE" || cell == "NO_UPDATE" ||
        cell == "COVARIANCE" || cell == "INIT_FAIL" || cell == "DELETED" || cell == "TRACK_DELETE") return "Deleted by the tracker";
  }
  if (col.name == "end_status" || col.name == "end_reason") {
    constexpr std::pair<std::string_view,std::string_view> labels[] = {
        {"INIT","Acquiring"}, {"CONFIRMED","Confirmed"}, {"DELETED","Ended"},
        {"COASTING","Predicting (no detection)"}, {"SCENARIO_END","Scenario ended"}, {"COVERAGE_EXIT","Left coverage"}};
    for (const auto& [token, label] : labels) if (cell == token) return std::string(label);
  }
  if (cell.empty() || col.quantity == Quantity::TOKEN) return std::string(cell);
  if (const std::optional<std::int64_t> i = cell_int(cell)) return display::quantity_text(*i, col.quantity);
  if (const std::optional<double> x = cell_real(cell)) return display::quantity_text(*x, col.quantity);
  return std::string(cell);
}

VariantText cell_meaning(std::string_view cell, const ColumnDef& col) {
  const bool outcome = col.name == "end_reason" || col.name == "del_reason" || col.name == "sub" || col.name == "target_sub";
  return outcome ? outcome_text(cell) : variant_text(cell);
}

std::string column_head_text(const ColumnDef& col) {
  static const std::pair<std::string_view, std::string_view> labels[]{
      {"e", "Recorded metric index"}, {"metric", "Metric"}, {"group", "Group"}, {"form", "Statistic"},
      {"value", "Value"}, {"n", "Sample count"}, {"a", "Numerator"}, {"b", "Denominator"},
      {"y", "Run value"}, {"target_id", "Target"}, {"class", "Class"},
      {"state", "Outcome"}, {"cause", "Cause"}, {"sub", "Detailed reason"}, {"t_evt_us", "Outcome decided at"},
      {"primary_track_id", Strings{}.tr("outcome.primary_track")}, {"t_f1_us", "Track loss"}, {"t_del_us", "Track deletion"},
      {"del_reason", "Deletion reason"}, {"run", "Run number"}, {"track_id", "Track ID"},
      {"init_cause", "Initiation reason"}, {"t_create_us", "Created"}, {"t_confirm_us", "Confirmed"},
      {"t_end_us", "Ended"}, {"end_reason", "End reason"}, {"end_status", Strings{}.tr("panel.results.track.last_state")},
      {"n_looks", "Looks"}, {"n_hits", "Looks with detection"}, {"n_misses", "Looks without detection"},
      {"n_opp", "Updating looks of other tracks"}, {"n_cancelled", "Canceled jobs"}, {"n_discarded", "Discarded jobs"},
      {"max_cons_miss", "Longest miss streak"}, {"max_interval_us", "Longest look interval"},
      {"mean_interval_us", "Mean look interval"}, {"beam_us", "Beam time"}, {"energy_j", "Energy"},
      {"p_exist_end", "Final existence probability"}, {"bind_target_id", "Linked target"},
      {"track_role", "Track role"}, {"t_mis_us", "Wrong association"}, {"n_swap", "Assignment swaps"},
      {"target_state", "Target outcome"}, {"target_cause", "Target failure cause"},
      {"target_sub", "Target outcome detail"}, {"target_t_evt_us", "Outcome decided at"},
      {"rmse_pos_m", "Position RMSE"}, {"rmse_vel_mps", "Velocity RMSE"},
      {"n_err", "Error samples"}, {"class_id", "Target class"}};
  std::string s(col.name);
  for (const auto& [name, label] : labels) if (col.name == name) s = label;
  if (col.rule == TextRule::SUMMARY_VALUE) return s;
  const std::string_view unit = display::display_unit(col.quantity, col.unit);
  if (!unit.empty()) {
    s += " (";
    s += unit;
    s += ')';
  }
  return s;
}

// ------------------------------------------------------------------------------------------------- TextTable

TextTable::TextTable(CsvText csv, std::span<const ColumnDef> shown, bool all_file_columns) : csv_(std::move(csv)) {
  auto def_of = [&](std::string_view name) -> const ColumnDef* {
    for (const ColumnDef& d : shown) {
      if (d.name == name) return &d;
    }
    return nullptr;
  };
  if (all_file_columns) {
    // A column the list does not know is shown as text under its file name. The name is copied: a view into a short
    // file's bytes would not survive a move of the table, while the strings of a vector reserved once stay in place.
    extra_names_.reserve(csv_.columns());
    for (std::size_t c = 0; c < csv_.columns(); ++c) {
      if (const ColumnDef* d = def_of(csv_.header(c))) {
        cols_.push_back(*d);
      } else {
        extra_names_.emplace_back(csv_.header(c));
        cols_.push_back(ColumnDef{extra_names_.back(), Quantity::TOKEN});
      }
      csv_col_.push_back(c);
    }
  } else {
    for (const ColumnDef& d : shown) {
      if (const std::optional<std::size_t> c = csv_.column(d.name)) {
        cols_.push_back(d);
        csv_col_.push_back(*c);
      }
    }
  }
  const std::optional<std::size_t> metric = csv_.column("metric");
  const std::optional<std::size_t> form = csv_.column("form");
  screen_.reserve(csv_.rows() * cols_.size());
  for (std::size_t r = 0; r < csv_.rows(); ++r) {
    for (std::size_t c = 0; c < cols_.size(); ++c) {
      const std::string_view cell = csv_.cell(r, csv_col_[c]);
      if (cols_[c].rule == TextRule::SUMMARY_VALUE) {
        const std::string_view m = metric ? csv_.cell(r, *metric) : std::string_view();
        std::string s = display::summary_value_text(m, form ? csv_.cell(r, *form) : std::string_view(), cell);
        const std::string_view unit = display::summary_unit(m);
        if (!s.empty() && !unit.empty()) {
          s += ' ';
          s += unit;
        }
        screen_.push_back(std::move(s));
      } else {
        screen_.push_back(cell_screen_text(cell, cols_[c]));
      }
    }
  }
}

std::optional<std::size_t> TextTable::find(std::string_view name) const noexcept {
  for (std::size_t c = 0; c < cols_.size(); ++c) {
    if (cols_[c].name == name) return c;
  }
  return std::nullopt;
}

std::vector<std::size_t> TextTable::sorted(std::size_t col, bool descending) const {
  std::vector<std::size_t> order(rows());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  if (col >= cols_.size()) return order;
  const bool numeric = cols_[col].quantity != Quantity::TOKEN;
  std::vector<std::optional<double>> num;
  if (numeric) {
    num.resize(order.size());
    for (std::size_t r = 0; r < order.size(); ++r) num[r] = cell_real(exact(r, col));
  }
  // Empty (or non-numeric) cells go last in both directions; ties keep the file order.
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    if (numeric) {
      const std::optional<double>& x = num[a];
      const std::optional<double>& y = num[b];
      if (!x || !y) return x.has_value() && !y.has_value();
      return descending ? *x > *y : *x < *y;
    }
    const std::string_view x = screen(a, col);
    const std::string_view y = screen(b, col);
    if (x.empty() || y.empty()) return !x.empty() && y.empty();
    return descending ? x > y : x < y;
  });
  return order;
}

// ------------------------------------------------------------------------------------------------- header

Qualifications run_qualifications(const serial::Value* record, const std::filesystem::path& folder) {
  Qualifications rows;
  if (!record || !record->is_object() || !record->find("flags")) {
    // A saved card can survive an unreadable or incomplete manifest.
    const auto card = replay::read_whole_file(folder / "model_card.md");
    if (card) for (const auto& block : parse_model_card(*card)) {
      if (block.kind != CardBlock::Kind::BULLET) continue;
      const auto colon = block.text.find(": ");
      if (colon == std::string::npos) continue;
      auto label = block.text.substr(0, colon);
      auto value = block.text.substr(colon + 2);
      if (value.empty() || value == "-") continue;
      if (label == "Standard options only") value = value == "yes" ? "Yes" : value == "no" ? "No" : value;
      else if (label == "Source target envelope") {
        if (value.starts_with("outside ")) {
          label = "Targets outside the validated range of the source model";
          std::string coordinates;
          for (auto [token, name] : {std::pair{"RANGE", "slant range"}, {"ELEV", "elevation"}, {"BEARING", "bearing"}}) {
            if (value.find(token) == value.npos) continue;
            if (!coordinates.empty()) coordinates += ", ";
            coordinates += name;
          }
          if (!coordinates.empty()) coordinates.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(coordinates.front())));
          value = coordinates.empty() ? "See the saved model card" : coordinates;
        } else label = "Recorded target envelope";
      }
      else if (label == "Class metadata read by") label = "Policy components with access to target class";
      else if (label == "Document-level premises") label = "Model limitations";
      else if (label == "Policy may change") label = "Policy permissions";
      else continue;
      rows.emplace_back(std::move(label), std::move(value));
    }
    if (!rows.empty()) return rows;
  }
  const auto standard = bool_at(record, {"flags", "exploratory"});
  rows.emplace_back("Standard options only", standard ? (*standard ? "No" : "Yes") : "Unavailable");
  auto list = [&](std::initializer_list<std::string_view> path, const char* label) {
    const auto* array = at(record, path);
    if (!array || !array->is_array()) return;
    std::string values;
    for (const auto& entry : array->as_array()) {
      if (!entry.is_string()) continue;
      const auto& code = entry.as_string();
      const auto variant = variant_text(code);
      const std::string_view value = code == "RANGE" ? (values.empty() ? "Slant range" : "slant range") : code == "ELEV" ? (values.empty() ? "Elevation" : "elevation") :
          code == "BEARING" ? (values.empty() ? "Bearing" : "bearing") : variant.recognized ? std::string_view(variant.name) : std::string_view(code);
      if (!values.empty()) values += ", ";
      values += value;
    }
    if (!values.empty()) rows.emplace_back(label, std::move(values));
  };
  list({"flags", "exploratory_reasons"}, "Limitations of this run");
  list({"scenario", "truth_envelope", "outside"}, "Targets outside the validated range of the source model");
  list({"registry", "deviations_doc"}, "Model limitations");
  list({"config", "resolved", "radar_control", "policy_may_change"}, "Policy permissions");
  for (auto [code, label] : {std::pair{"oracle","Policy access to simulated truth"}, {"plugin_lenient","Lenient plug-in checks"},
                             {"allow_unknown_keys","Allow unrecognized inputs"}}) {
    const auto flag = bool_at(record, {"flags", code});
    if (flag) rows.emplace_back(label, *flag ? "Enabled" : "Disabled");
  }
  if (const auto* plugins = at(record, {"plugins"}); plugins && plugins->is_array()) {
    std::string readers;
    for (const auto& plugin : plugins->as_array()) {
      if (!bool_at(&plugin, {"reads_class_meta"}).value_or(false)) continue;
      if (!readers.empty()) readers += " · ";
      readers += display::component_label(text_at(&plugin, {"alg_id"}), text_at(&plugin, {"short_name"}));
      if (const auto* roles = plugin.find("layers"); roles && roles->is_array()) {
        std::string layers;
        for (const auto& role : roles->as_array()) {
          if (!role.is_string()) continue;
          if (!layers.empty()) layers += " + ";
          layers += role.as_string();
        }
        if (!layers.empty()) readers += " (" + layers + ")";
      }
    }
    rows.emplace_back("Policy components with access to target class", readers.empty() ? "None" : readers);
  }
  const auto commit = text_at(record, {"tool", "code", "commit"});
  if (commit.empty() || commit.find_first_not_of('0') == commit.npos) rows.emplace_back("Build commit", "Unavailable");
  return rows;
}

ResultsHeader read_header(const RunFiles& f) {
  ResultsHeader h;
  const serial::Value* m = f.manifest ? &*f.manifest : nullptr;
  if (m != nullptr) {
    h.has_manifest = true;
    h.status = text_at(m, {"run", "status"});
    h.policy_name = display::policy_identity(*m);
    h.scenario_id = text_at(m, {"run", "scenario_id"});
    h.master_seed = text_at(m, {"run", "master_seed"});
    h.run_id = text_at(m, {"run", "run_id"});
    if (const serial::Value* ri = at(m, {"run", "run_index"}); ri != nullptr && ri->is_int() && ri->as_int() >= 0) {
      h.run_index = static_cast<std::uint32_t>(ri->as_int());
    }
    if (const serial::Value* s = at(m, {"run", "stop"}); s != nullptr && s->is_object()) {
      h.stop = StopFact{text_at(s, {"t_us"}), text_at(s, {"code"}), text_at(s, {"rule"}), text_at(s, {"message"})};
    }
    h.exploratory = bool_at(m, {"flags", "exploratory"});
    if (const serial::Value* r = at(m, {"flags", "exploratory_reasons"}); r != nullptr && r->is_array()) {
      for (const serial::Value& x : r->as_array()) {
        if (x.is_string()) h.reasons.push_back(x.as_string());
      }
    }
    for (FlagFact& fl : h.flags) fl.value = bool_at(m, {"flags", fl.name});
    h.commit = text_at(m, {"tool", "code", "commit"});
    h.dirty = bool_at(m, {"tool", "code", "dirty"});
    h.tag = text_at(m, {"tool", "code", "tag"});
    h.spec_version = text_at(m, {"tool", "spec_version"});
    h.config_hash = text_at(m, {"config", "hash"});
    h.h_cfg = text_at(m, {"config", "hash_cell"});
    h.log_level = text_at(m, {"log", "level"});
    h.result_hash = text_at(m, {"results", "result_hash"});
    if (const std::optional<Time> t = time_at(m, {"config", "resolved", "run", "end_us"})) h.t_end_us = *t;
  }
  if (m == nullptr && f.done.well_formed) {   // without a manifest, DONE is the only record of the outcome
    h.status = f.done.status;
    h.result_hash = f.done.result_hash;
  }
  return h;
}

std::string_view note_key(NoteKind k) noexcept {
  switch (k) {
    case NoteKind::NO_DONE: return K("panel.results.note.no_done");
    case NoteKind::DONE_FORMAT: return K("panel.results.note.done_format");
    case NoteKind::NO_MANIFEST: return K("panel.results.note.no_manifest");
    case NoteKind::MANIFEST_JSON: return K("panel.results.note.manifest_json");
    case NoteKind::MANIFEST_HASH: return K("panel.results.note.manifest_hash");
    case NoteKind::DONE_MANIFEST: return K("panel.results.note.done_manifest");
    case NoteKind::NO_FILE: return K("panel.results.note.no_file");
    case NoteKind::FILE_UNREADABLE: return K("panel.results.note.unreadable");
    case NoteKind::CSV_FORMAT: return K("panel.results.note.csv_format");
  }
  return K("panel.results.note.no_file");
}

// ------------------------------------------------------------------------------------------------- targets

std::int64_t CauseCounts::max() const noexcept { return *std::max_element(n.begin(), n.end()); }

std::optional<std::size_t> cause_bar(std::string_view state, std::string_view cause) noexcept {
  if (state == "CENSORED") return kCauseBars.size() - 1;
  if (state != "FAILED") return std::nullopt;
  for (std::size_t i = 0; i + 1 < kCauseBars.size(); ++i) {
    if (kCauseBars[i] == cause) return i;
  }
  return std::nullopt;
}

CauseCounts count_causes(const CsvText& targets) {
  CauseCounts c;
  const std::optional<std::size_t> state = targets.column("state");
  const std::optional<std::size_t> cause = targets.column("cause");
  if (!state) return c;
  for (std::size_t r = 0; r < targets.rows(); ++r) {
    const std::string_view st = targets.cell(r, *state);
    if (st == "FAILED") ++c.failed;
    if (st == "EXCLUDED") {
      ++c.excluded;
    } else if (const std::optional<std::size_t> b = cause_bar(st, cause ? targets.cell(r, *cause) : std::string_view())) {
      ++c.n[*b];
    }
  }
  return c;
}

float bar_length(std::int64_t n, std::int64_t max_n, float width_px) noexcept {
  if (n <= 0 || max_n <= 0 || width_px <= 0.0f) return 0.0f;
  return width_px * static_cast<float>(static_cast<double>(n) / static_cast<double>(max_n));
}

// ------------------------------------------------------------------------------------------------- bands

std::vector<LifetimeBand> build_bands(const CsvText& targets, const CsvText* tracks, Time t_end) {
  std::unordered_map<std::int64_t, std::size_t> track_row;
  std::unordered_map<std::int64_t, std::vector<std::size_t>> bound;   // target -> tracks.csv rows
  if (tracks != nullptr) {
    const std::optional<std::size_t> id = tracks->column("track_id");
    const std::optional<std::size_t> bind = tracks->column("bind_target_id");
    for (std::size_t r = 0; id && r < tracks->rows(); ++r) {
      if (const std::optional<std::int64_t> k = cell_int(tracks->cell(r, *id))) track_row.emplace(*k, r);
      if (bind) {
        if (const std::optional<std::int64_t> g = cell_int(tracks->cell(r, *bind))) bound[*g].push_back(r);
      }
    }
  }
  auto track_span = [&](std::size_t r) {
    const std::optional<Time> a = cell_int(tracks->at(r, "t_create_us"));
    const std::optional<Time> b = cell_int(tracks->at(r, "t_end_us"));
    return a ? clamp_span(*a, b.value_or(t_end), t_end) : std::nullopt;
  };
  std::vector<LifetimeBand> out;
  out.reserve(targets.rows());
  for (std::size_t r = 0; r < targets.rows(); ++r) {
    LifetimeBand b;
    b.row = r;
    b.target_id = cell_int(targets.at(r, "target_id")).value_or(0);
    const std::string_view state = targets.at(r, "state");
    b.excluded = state == "EXCLUDED";
    if (const std::optional<Time> t_in = cell_int(targets.at(r, "t_in_us"))) {
      b.coverage = clamp_span(*t_in, cell_int(targets.at(r, "t_out_g_us")).value_or(t_end), t_end);
    }
    if (const std::optional<std::int64_t> p = cell_int(targets.at(r, "primary_track_id"))) {
      b.primary_id = *p;
      const auto it = track_row.find(*p);
      if (it != track_row.end()) {
        b.primary = track_span(it->second);
      } else if (const std::optional<Time> a = cell_int(targets.at(r, "t_conf_us"))) {
        b.primary = clamp_span(*a, cell_int(targets.at(r, "t_del_us")).value_or(t_end), t_end);
      }
    }
    if (const auto it = bound.find(b.target_id); it != bound.end()) {
      for (const std::size_t k : it->second) {
        if (cell_int(tracks->at(k, "track_id")) == std::optional<std::int64_t>(b.primary_id)) continue;
        if (const std::optional<TimeSpan> s = track_span(k)) b.others.push_back(*s);
      }
    }
    b.f1 = cell_int(targets.at(r, "t_f1_us"));
    const std::string_view del_reason = targets.at(r, "del_reason");
    if (!del_reason.empty() && del_reason != "SCENARIO_END") b.del = cell_int(targets.at(r, "t_del_us"));
    if (state == "CENSORED") b.censor = cell_int(targets.at(r, "t_evt_us"));
    out.push_back(std::move(b));
  }
  return out;
}

std::vector<SeriesPoint> count_series(std::vector<TimeSpan> spans) {
  std::vector<std::pair<Time, int>> ev;
  ev.reserve(2 * spans.size());
  for (const TimeSpan& s : spans) {
    if (s.b <= s.a) continue;
    ev.emplace_back(s.a, +1);
    ev.emplace_back(s.b, -1);
  }
  std::sort(ev.begin(), ev.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
  std::vector<SeriesPoint> out;
  std::int64_t n = 0;
  std::size_t i = 0;
  while (i < ev.size() && ev[i].first <= 0) n += ev[i++].second;
  out.push_back(SeriesPoint{0, n});
  while (i < ev.size()) {
    const Time t = ev[i].first;
    while (i < ev.size() && ev[i].first == t) n += ev[i++].second;
    if (std::get<std::int64_t>(out.back().value) != n) out.push_back(SeriesPoint{t, n});
  }
  return out;
}

std::vector<Series> band_series(std::span<const LifetimeBand> bands, std::span<const std::size_t> shown) {
  std::vector<TimeSpan> cov;
  std::vector<TimeSpan> trk;
  for (const std::size_t i : shown) {
    if (i >= bands.size()) continue;
    if (bands[i].coverage) cov.push_back(*bands[i].coverage);
    if (bands[i].primary) trk.push_back(*bands[i].primary);
  }
  std::vector<Series> out;
  out.push_back(Series{std::string(kSeriesCoveredTargets), count_series(std::move(cov))});
  out.push_back(Series{std::string(kSeriesTrackedTargets), count_series(std::move(trk))});
  return out;
}

float TimeAxis::x(Time t) const noexcept {
  if (t_end <= 0) return x0;
  t = std::clamp<Time>(t, 0, t_end);
  return x0 + width * static_cast<float>(static_cast<double>(t) / static_cast<double>(t_end));
}

Time TimeAxis::t_at(float px) const noexcept {
  if (t_end <= 0 || width <= 0.0f) return 0;
  const double f = std::clamp(static_cast<double>(px - x0) / static_cast<double>(width), 0.0, 1.0);
  return static_cast<Time>(std::llround(f * static_cast<double>(t_end)));
}

std::vector<Time> time_ticks(Time t_end, float width_px, float min_gap_px) {
  std::vector<Time> out;
  if (t_end <= 0 || width_px <= 0.0f) return out;
  const auto ticks = display::axis_ticks(0, t_end, static_cast<int>(width_px), min_gap_px);
  for (int i = 0; i < ticks.count; ++i) out.push_back(ticks.first + i * ticks.step);
  return out;
}

std::string tick_text(Time t) {
  std::string s = display::txt_s(t);
  while (!s.empty() && s.back() == '0') s.pop_back();
  if (!s.empty() && s.back() == '.') s.pop_back();
  return s;
}

// ------------------------------------------------------------------------------------------------- model

void ResultsModel::clear() {
  loaded_ = false;
  files_ = RunFiles{};
  header_ = ResultsHeader{};
  notes_.clear();
  summary_.reset();
  targets_.reset();
  tracks_.reset();
  summary_hidden_.clear();
  causes_ = CauseCounts{};
  bands_.clear();
  t_end_ = 0;
}

std::optional<TextTable> ResultsModel::table(FileText& f, std::string_view file, std::span<const ColumnDef> cols,
                                             bool all) {
  if (!f.present) {
    notes_.push_back(Note{f.unreadable ? NoteKind::FILE_UNREADABLE : NoteKind::NO_FILE, std::string(file), {}});
    return std::nullopt;
  }
  std::string error;
  std::optional<CsvText> csv = CsvText::parse(std::move(f.bytes), &error);
  f.bytes.clear();
  if (!csv) {
    notes_.push_back(Note{NoteKind::CSV_FORMAT, std::string(file), error});
    return std::nullopt;
  }
  const auto required = file == "targets.csv" ? "target_id" : file == "tracks.csv" ? "track_id" : "metric";
  if (!csv->column(required) || (file == "targets.csv" && !csv->column("state"))) {
    notes_.push_back(Note{NoteKind::CSV_FORMAT, std::string(file), "missing report columns"});
    return std::nullopt;
  }
  return TextTable(std::move(*csv), cols, all);
}

void ResultsModel::load(RunFiles files, Time t_end_hint) {
  clear();
  files_ = std::move(files);
  loaded_ = true;
  header_ = read_header(files_);
  if (!files_.done.present) {
    notes_.push_back(Note{NoteKind::NO_DONE, "DONE", {}});
  } else if (!files_.done.well_formed) {
    notes_.push_back(Note{NoteKind::DONE_FORMAT, "DONE", files_.done.format_issue});
  }
  if (!files_.manifest_json.present) {
    notes_.push_back(Note{files_.manifest_json.unreadable ? NoteKind::FILE_UNREADABLE : NoteKind::NO_MANIFEST, "manifest.json", {}});
  } else if (!files_.manifest) {
    notes_.push_back(Note{NoteKind::MANIFEST_JSON, "manifest.json", files_.manifest_error});
  }
  if (files_.manifest && files_.manifest_hash_differs) notes_.push_back(Note{NoteKind::MANIFEST_HASH, "manifest.json", {}});
  if (files_.done_contradiction) notes_.push_back(Note{NoteKind::DONE_MANIFEST, "DONE", *files_.done_contradiction});
  summary_ = table(files_.summary, "summary.csv", kSummaryColumns, false);
  targets_ = table(files_.targets, "targets.csv", kTargetColumns, false);
  tracks_ = table(files_.tracks, "tracks.csv", kTrackColumns, true);

  if (summary_) {
    const CsvText& s = summary_->csv();
    summary_hidden_.resize(s.rows());
    for (std::size_t r = 0; r < s.rows(); ++r) {
      const std::optional<std::int64_t> e = cell_int(s.at(r, "e"));
      const std::string_view metric = s.at(r, "metric");
      bool hidden = false;
      if (e) {
        hidden = !operator_view_shows_metric(static_cast<int>(*e));
      } else if (metric == "WARN_COUNT") {
        hidden = operator_view_hides_warning_class(s.at(r, "group"));
      } else {
        hidden = operator_view_hides_count(metric);
      }
      summary_hidden_[r] = hidden ? 1 : 0;
    }
  }

  t_end_ = header_.t_end_us >= 0 ? header_.t_end_us : t_end_hint;
  if (t_end_ < 0) {  // neither: the latest end in the files
    t_end_ = 0;
    for (const TextTable* t : {targets(), tracks()}) {
      for (std::size_t r = 0; t != nullptr && r < t->rows(); ++r) {
        t_end_ = std::max(t_end_, cell_int(t->csv().at(r, "t_end_us")).value_or(0));
      }
    }
  }
  if (targets_) {
    causes_ = count_causes(targets_->csv());
    bands_ = build_bands(targets_->csv(), tracks_ ? &tracks_->csv() : nullptr, t_end_);
  }
}

std::vector<std::size_t> summary_rows(const ResultsModel& m, std::span<const std::size_t> order, bool truth_shown,
                                      std::string_view text) {
  std::vector<std::size_t> out;
  const TextTable* s = m.summary();
  if (s == nullptr) return out;
  for (const std::size_t r : order) {
    if (!truth_shown && m.summary_hidden(r)) continue;
    if (!text.empty() && !tables::contains_ascii_nocase(s->csv().at(r, "metric"), text) &&
        !tables::contains_ascii_nocase(s->csv().at(r, "group"), text)) {
      continue;
    }
    out.push_back(r);
  }
  return out;
}

std::vector<std::size_t> target_rows(const TextTable& targets, std::span<const std::size_t> order,
                                     std::optional<std::size_t> bar) {
  std::vector<std::size_t> out;
  for (const std::size_t r : order) {
    const auto state = targets.csv().at(r, "state");
    if (bar == kExcludedFilter && state != "EXCLUDED") continue;
    if (bar == kFailuresFilter && state != "FAILED") continue;
    if (bar == kEvaluatedFilter && state != "FAILED" && state != "CENSORED") continue;
    if (bar && *bar < kCauseBars.size() && cause_bar(state, targets.csv().at(r, "cause")) != bar) continue;
    out.push_back(r);
  }
  return out;
}

std::size_t ResultsModel::summary_hidden_count() const noexcept {
  return static_cast<std::size_t>(std::count(summary_hidden_.begin(), summary_hidden_.end(), std::uint8_t{1}));
}

ExportIdentity ResultsModel::export_identity() const {
  ExportIdentity id;
  id.result_hash = header_.result_hash;
  id.config_hash = header_.config_hash;
  id.h_cfg = header_.h_cfg;
  id.spec_version = header_.spec_version;
  id.scenario_id = header_.scenario_id;
  id.master_seed = header_.master_seed;
  id.run_index = header_.run_index;
  return id;
}

}  // namespace sim::gui::results
