// SPDX-License-Identifier: MIT
#include "gui/panels/compare/compare_text.hpp"

#include "gui/display/number_text.hpp"
#include "gui/model/display_text.hpp"
#include <charconv>
#include <cmath>
#include <cstdio>
#include <utility>

namespace sim::gui::compare {

namespace {

std::string count(std::size_t n) { return std::to_string(n); }

}  // namespace

std::string input_value_text(const std::optional<std::string>& raw, Side) {
  if (!raw) return "Not set";
  const auto parsed = serial::parse_json(*raw);
  if (!parsed.ok) return *raw;
  const auto& v = parsed.value;
  if (v.is_null() || (v.is_string() && v.as_string().empty())) return "Unavailable";
  if (v.is_string()) {
    const auto value = variant_text(v.as_string());
    return value.recognized ? value.name : v.as_string();
  }
  if (!v.is_array() && !v.is_object()) return *raw;
  const auto size = v.is_array() ? v.as_array().size() : v.as_object().size();
  return std::to_string(size) + (v.is_array() ? (size == 1 ? " entry" : " entries") : (size == 1 ? " field" : " fields"));
}

std::string with_setting_unit(std::string_view path, std::string shown) {
  constexpr std::pair<std::string_view, std::string_view> units[]{
      {"_rad2ps2", "rad²/s²"}, {"_m2ps4", "m²/s⁴"}, {"_mps2", "m/s²"}, {"_mps", "m/s"}, {"_radps", "rad/s"},
      {"_perm", "m⁻¹"}, {"_prad", "rad⁻¹"}, {"_us", "µs"}, {"_deg", "°"}, {"_rad", "rad"}, {"_hz", "Hz"},
      {"_db", "dB"}, {"_m2", "m²"}, {"_km", "km"}, {"_m", "m"}, {"_s", "s"}, {"_w", "W"}, {".t0_k", "K"}};
  double number = 0.0;
  const auto [end, error] = std::from_chars(shown.data(), shown.data() + shown.size(), number);
  // lambda_per_s is the unitless probability of disappearance in one second.
  if (error != std::errc{} || end != shown.data() + shown.size() || path.ends_with("_per_s")) return shown;
  for (const auto& [suffix, unit] : units) {
    if (!path.ends_with(suffix)) continue;
    if (unit != "°") shown += ' ';
    return shown.append(unit);
  }
  return shown;
}

std::string metric_key(std::string_view prefix, const SummaryLine& row) {
  std::string key(prefix);
  if (row.e && *row.e >= 100 && *row.e <= 109 && row.metric.starts_with("KM_")) key += "survival";
  else if (row.e && *row.e >= 200 && *row.e <= 249 && row.metric.starts_with("AJ_")) key += "incidence";
  else {
    for (const char ch : row.metric) key += ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
  }
  return key;
}

std::string metric_meaning(const Strings& str, const SummaryLine& row) {
  const auto key = metric_key("compare.metric.", row);
  const auto* label = str.tr(key);
  return key == label ? "Recorded metric" : std::string(label);
}

std::string metric_unit(const Strings& str, const SummaryLine& row) {
  const auto key = metric_key("compare.metric_unit.", row);
  const auto* unit = str.tr(key);
  return key == unit ? std::string(display::summary_unit(row.metric)) : std::string(unit);
}

std::string metric_tooltip(const Strings& str, const SummaryLine& row) {
  const auto key = metric_key("compare.metric_tip.", row);
  const auto* tip = str.tr(key);
  return key == tip ? "Read this measurement from the recorded summary." : std::string(tip);
}

std::string_view outcome_label(const Strings& str, std::string_view token) {
  static constexpr std::pair<std::string_view, const char*> labels[]{
      {"CENSORED", "compare.outcome.censored"}, {"FAILED", "compare.outcome.failed"},
      {"EXCLUDED", "compare.outcome.excluded"}, {"NONE", "compare.outcome.none"},
      {"F0", "compare.metric.fail_f0_frac"}, {"F1", "compare.metric.fail_f1_frac"},
      {"F2A", "compare.metric.fail_f2a_frac"}, {"F2B", "compare.metric.fail_f2b_frac"},
      {"F3", "compare.metric.fail_f3_frac"}};
  for (const auto& [code, key] : labels) if (code == token) return str.tr(key);
  const auto value = variant_text(token);
  return value.recognized ? value.name : "Unavailable";
}

const char* side_label(const Strings& s, Side side) {
  return side == Side::A ? s.tr("compare.side.a") : s.tr("compare.side.b");
}

std::string folder_error_text(const Strings& s, const replay::OpenError& e) {
  if (e.reason == replay::OpenFailure::DONE_FORMAT && !e.detail.empty())
    return e.detail + " PHAROS cannot confirm that this run folder is complete.";
  return s.fmt(replay::message_key(e.reason), {{"file", e.file}, {"detail", e.detail}});
}

std::string refusal_text(const Strings& s, const Refusal& r) {
  switch (r.kind) {
    case RefusalKind::FOLDER:
      return s.fmt("compare.refuse.folder", {{"side", side_label(s, r.side)}, {"reason", folder_error_text(s, r.folder)}});
    case RefusalKind::STATUS:
      return s.fmt("compare.refuse.status", {{"a", variant_text(r.side == Side::A ? r.a : r.b).name}, {"b", variant_text(r.side == Side::B ? r.a : r.b).name}});
    case RefusalKind::SEED:
    case RefusalKind::RUN_INDEX:
      return s.fmt("compare.refuse.identity", {{"fields", r.kind == RefusalKind::SEED ? "seed" : "run number"},
                                               {"a", r.a}, {"b", r.b}});
  }
  return {};
}

std::string refusals_text(const Strings& s, std::span<const Refusal> r) {
  std::string out = s.tr("compare.refuse.title");
  for (const Refusal& x : r) {
    out += '\n';
    out += refusal_text(s, x);
  }
  return out;
}

std::vector<Banner> banners(const Strings& s, const CompareReport& r) {
  const Verdict& v = r.verdict;
  std::vector<Banner> out;
  if (v.different_build) {
    Banner b{BannerKind::WARNING, "DIFFERENT_BUILD", s.tr("scene.build_title"), {s.tr("scene.different_builds")}};
    for (const FieldDiff& f : r.build) {
      b.lines.push_back(s.fmt("compare.banner.field_line",
                              {{"field", f.field}, {"a", input_value_text(f.a, Side::A)}, {"b", input_value_text(f.b, Side::B)}}));
    }
    out.push_back(std::move(b));
  }
  if (v.non_policy) {
    Banner b{BannerKind::WARNING, "NON_POLICY", s.tr("scene.keys_title"), {s.tr("scene.outside")}};
    for (const auto& d : r.keys) {
      if (d.cls == KeyClass::NON_POLICY) b.lines.push_back(s.fmt("compare.banner.field_line",
          {{"field", d.path}, {"a", input_value_text(d.a, Side::A)}, {"b", input_value_text(d.b, Side::B)}}));
    }
    out.push_back(std::move(b));
  }
  out.push_back(v.crn ? Banner{BannerKind::MARK, "CRN", s.tr("compare.banner.crn"), {}}
                      : Banner{BannerKind::MARK, "NOT_CRN", s.tr(v.truth_a && v.truth_b ? "compare.check.different" : "compare.check.unknown"), {}});
  if (v.bit_exact) out.push_back(Banner{BannerKind::MARK, "BIT_EXACT", s.tr("compare.banner.bit_exact"), {}});
  if (v.policy_only) out.push_back(Banner{BannerKind::MARK, "POLICY_ONLY", s.tr(v.crn ? "compare.banner.paired_policy" : "compare.banner.policy_only"), {}});
  if (v.decovh_differs) out.push_back(Banner{BannerKind::MARK, "DECOVH", s.tr("compare.banner.decovh"), {}});
  if (v.static_table_differs) {
    out.push_back(Banner{BannerKind::MARK, "STATIC_TABLE", s.tr("compare.banner.static_table"), {}});
  }
  return out;
}

std::string class_text(const Strings& s, KeyClass c) {
  switch (c) {
    case KeyClass::POLICY: return s.tr("compare.class.policy");
    case KeyClass::NON_POLICY: return s.tr("compare.class.non_policy");
    case KeyClass::NOT_COUNTED: return s.tr("compare.class.not_counted");
  }
  return {};
}

std::string absent_text(const Strings& s) { return s.tr("compare.keys.absent"); }

std::string key_count_text(const Strings& s, const Verdict& v, std::size_t n_keys) {
  if (n_keys == 0) return s.tr("compare.keys.none");
  return s.fmt("compare.keys.count", {{"n", count(n_keys)},
                                      {"p", count(v.n_policy)},
                                      {"q", count(v.n_non_policy)},
                                      {"r", count(v.n_not_counted)}});
}

std::string pair_counts_text(const Strings& s, const PairCounts& c) {
  return s.fmt("compare.targets.counts", {{"ss", count(c.both_success)},
                                          {"fa", count(c.a_only_fail)},
                                          {"fb", count(c.b_only_fail)},
                                          {"ff", count(c.both_fail)},
                                          {"nc", count(c.not_counted)}});
}

std::string pairs_blocked_text(const Strings&, const Verdict& v) {
  return v.truth_a && v.truth_b ? "Target pairing unavailable: A and B simulated different worlds."
                                : "World fingerprint unavailable. Target pairing requires recorded world fingerprints on both sides.";
}

std::string time_axis_text(const Strings& s, const CompareReport& r, AxisPhase phase, Side error_side,
                           const std::string& error) {
  switch (phase) {
    case AxisPhase::UNAVAILABLE: {
      const auto& a = r.runs[0].level;
      const auto& b = r.runs[1].level;
      if (a == "L0" || a == "L1" || b == "L0" || b == "L1") {
        const auto levels = a == b ? "Recording level " + a + " on both sides." :
            "Baseline A: Recording level " + a + ". Candidate B: Recording level " + b + ".";
        const bool low_a = a == "L0" || a == "L1", low_b = b == "L0" || b == "L1";
        return levels + " Run " + (low_a && low_b ? "A and B" : low_a ? "A" : "B") +
               " again with Recording level L2 or L3 (Setup > Recording) to use Linked playback.";
      }
      return s.fmt("compare.time.unavailable",
                   {{"side", side_label(s, r.time_axis_side)}, {"reason", folder_error_text(s, r.time_axis_block)}});
    }
    case AxisPhase::INDEXING: return s.tr("compare.time.indexing");
    case AxisPhase::FAILED: return s.fmt("compare.time.failed", {{"side", side_label(s, error_side)}, {"detail", error}});
    case AxisPhase::READY: return {};
  }
  return {};
}

}  // namespace sim::gui::compare
