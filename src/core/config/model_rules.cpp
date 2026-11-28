// SPDX-License-Identifier: MIT
// src/core/config/model_rules.cpp (sim_core). See model_rules.hpp.
#include "core/config/model_rules.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "core/config/values.hpp"
#include "core/registry/ids.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

constexpr std::int64_t kMaxDwellBins = std::int64_t{1} << 16;  // CH03 3.6.1, EQ-03-019

std::optional<double> num(const TomlValue* v) {
  if (v == nullptr) return std::nullopt;
  if (v->is_float()) return v->as_float();
  if (v->is_int()) return static_cast<double>(v->as_int());
  return std::nullopt;
}

std::optional<std::int64_t> integer(const TomlValue* v) {
  return (v != nullptr && v->is_int()) ? std::optional<std::int64_t>(v->as_int()) : std::nullopt;
}

std::string_view text(const TomlValue* v) {
  return (v != nullptr && v->is_string()) ? std::string_view(v->as_string()) : std::string_view();
}

std::span<const TomlValue> arr(const TomlValue* v) {
  if (v == nullptr || !v->is_array()) return {};
  return v->as_array();
}

std::string real_text(double x) { return value_text(TomlValue::real(x)); }

bool contains(std::span<const std::string> v, std::string_view x) {
  return std::find(v.begin(), v.end(), x) != v.end();
}

// Motion modes of an MDL-TRK-IMM-v1 variant (CH07 7.4.1): its name lists them, joined by '-'.
bool imm_has_mode(std::string_view variant, std::string_view mode) {
  std::size_t at = 0;
  while (at <= variant.size()) {
    const std::size_t dash = variant.find('-', at);
    const std::string_view part = variant.substr(at, dash == std::string_view::npos ? std::string_view::npos : dash - at);
    if (part == mode) return true;
    if (dash == std::string_view::npos) break;
    at = dash + 1;
  }
  return false;
}

class ModelRules {
 public:
  ModelRules(const ModelRuleInput& in, ValidationLog& log) : in_(in), c_(in.base.c), d_(in.base.d), log_(log) {}

  void run() {
    search();
    bin_count();
    qram_k();
    combinations();
  }

 private:
  // ---------------------------------------------------------------------------------------- access
  const TomlValue* at(std::string_view path) const { return c_.find_path(path); }
  std::string_view variant(std::string_view id) const {
    const TomlValue* m = c_.find("models");
    return text(m != nullptr ? m->find(id) : nullptr);
  }
  bool used(std::string_view id) const { return contains(in_.base.used, id); }

  // ---------------------------------------------------------------------------------------- messages
  void error(std::string_view rule, const std::string& key, const TomlValue* v, std::string msg) {
    log_.error(Stage::kS2, rule, d_.source_of(key), display_path(d_.tree, key), v ? value_text(*v) : "-",
               std::move(msg));
  }
  void warning(std::string_view rule, const std::string& key, const TomlValue* v, std::string msg) {
    log_.warning(Stage::kS2, rule, d_.source_of(key), display_path(d_.tree, key), v ? value_text(*v) : "-",
                 std::move(msg));
  }
  void combo(std::string_view item, std::string msg) {
    const std::string key = "models." + std::string(item);
    const TomlValue v = TomlValue::string(std::string(variant(item)));
    error("CFG_COMBINATION", key, &v, std::move(msg));
  }

  // ---------------------------------------------------------------------------------------- CFG_SEARCH_GRID
  // CH08 8.16.3 with n_s = search.dwells_per_frame (EQ-08-024, EQ-08-025).
  void search() {
    const std::string_view sv = variant("MDL-RRM-SEARCH-v1");
    const auto t_d = integer(at("radar.dwell_time_us"));
    const auto t_sw = integer(at("radar.beam_switch_us"));
    if (!t_d || !t_sw || *t_d <= 0) return;
    if (sv == "RESERVED") {
      const TomlValue* b = at("search.block_us");
      const TomlValue* p = at("search.block_period_us");
      const auto bs = integer(b), ps = integer(p);
      if (bs && *bs % *t_d != 0) {
        error("CFG_SEARCH_GRID", "search.block_us", b,
              "RESERVED: B_s is not a multiple of t_d = " + std::to_string(*t_d) + " us (CH08 8.3.2)");
      } else if (bs && ps && *bs >= *ps) {
        error("CFG_SEARCH_GRID", "search.block_us", b, "RESERVED: B_s is not shorter than P_s (CH08 8.3.2)");
      }
      if (ps && *ps % *t_d != 0) {
        error("CFG_SEARCH_GRID", "search.block_period_us", p,
              "RESERVED: P_s is not a multiple of t_d = " + std::to_string(*t_d) + " us (CH08 8.3.2)");
      }
      return;
    }
    if (sv != "SCHEDULED") return;
    const auto n_s = integer(at("search.dwells_per_frame"));
    const TomlValue* f = at("search.frame_us");
    const auto t_f = integer(f);
    if (!n_s || !t_f || *n_s <= 0) return;
    const std::int64_t c_s = *t_d + *t_sw;  // EQ-08-024
    if (*t_f % *n_s != 0) {
      error("CFG_SEARCH_GRID", "search.frame_us", f,
            "T_f / n_s is not an integer (n_s = " + std::to_string(*n_s) + ", CH08 8.8.1)");
    } else if (*t_f / *n_s <= c_s) {
      error("CFG_SEARCH_GRID", "search.frame_us", f,
            "T_s = T_f / n_s = " + std::to_string(*t_f / *n_s) + " us is not longer than C_s = t_d + t_sw = " +
                std::to_string(c_s) + " us (CH08 8.8.1)");
    } else if (*n_s * c_s >= *t_f) {
      error("CFG_SEARCH_GRID", "search.frame_us", f, "search occupancy rho_s is not below 1 (CH08 EQ-08-025)");
    }
  }

  // ---------------------------------------------------------------------------------------- CFG_BIN_COUNT
  // The track gate radar.range.track_gate_half_m (CH10 10.5.2): the gate of a track look.
  void bin_count() {
    const auto w = integer(at("radar.waveform.id"));
    const auto dr_all = arr(at("radar.waveform.dr_m"));
    if (!w || *w < 1 || static_cast<std::size_t>(*w) > dr_all.size()) return;
    const auto dr = num(&dr_all[static_cast<std::size_t>(*w - 1)]);
    if (!dr || !(*dr > 0.0)) return;
    const std::string key = "radar.range.track_gate_half_m";
    const auto h = num(at(key));
    if (!h) return;
    const std::int64_t n = gate_bin_count(variant("MDL-RAD-RANGE-v1"), *h, *dr, std::nullopt);
    if (n < kMaxDwellBins) return;
    error("CFG_BIN_COUNT", key, at(key),
          "a track dwell gate has " + (n == std::numeric_limits<std::int64_t>::max() ? "too many" : std::to_string(n)) +
              " range bins with dr = " + real_text(*dr) + " m of waveform " + std::to_string(*w) +
              "; a dwell holds fewer than 65536 (CH03 3.6.1)");
  }

  // ---------------------------------------------------------------------------------------- W-QRAMK
  // Planned work: ALG-QRAM-v1 is DEFERRED, so it is never in U in this version.
  void qram_k() {
    if (!used("ALG-QRAM-v1")) return;
    const TomlValue* k = at("alg.qram.k_set");
    if (arr(k).size() < 2) return;
    warning("CFG_QRAMK", "alg.qram.k_set", k,
            "k_set holds more than one value; the source SNR form hardly reacts to the choice of k (CH09 9.5.3)");
  }

  // ---------------------------------------------------------------------------------------- CFG_COMBINATION
  void combinations() {
    // 12, planned work: MDL-RRM-TIMELINE-v1:PLANNED has no implementation in this version
    // (CFG_MODEL_ID), so these rows do not fire.
    if (variant("MDL-RRM-TIMELINE-v1") == "PLANNED") {
      if (variant("MDL-RRM-DECOVH-v1") == "HOLD-DECLARED") {
        combo("MDL-RRM-TIMELINE-v1", "PLANNED cannot be combined with MDL-RRM-DECOVH-v1:HOLD-DECLARED");
      }
      planned_l2();
    }
    // 19: the IMM mode set is the run's MDL-TRK-IMM-v1 variant (CH07 7.4.1).
    const std::string_view imm = variant("MDL-TRK-IMM-v1");
    if (used("ALG-MWMR-v1")) {
      const TomlValue* mode = at("alg.mwmr.maneuver_mode");
      const std::string_view m = text(mode);
      if ((m == "CT" && !imm_has_mode(imm, "CT")) || (m == "NON-CV" && !imm_has_mode(imm, "CV"))) {
        error("CFG_COMBINATION", "alg.mwmr.maneuver_mode", mode,
              "maneuver_mode " + std::string(m) + " needs a " + (m == "CT" ? "CT" : "CV") +
                  " mode in MDL-TRK-IMM-v1:" + std::string(imm) + " (CH09 9.9)");
      }
    }
  }

  // Rule 12, PLANNED: an L2 plug-in must submit the plan (CH08 8.3.5).
  void planned_l2() {
    bool l2 = false;
    for (const TomlValue& x : arr(at("policy.plugins"))) {
      if (!x.is_string()) continue;
      const registry::Entry* e = in_.reg.find(x.as_string());
      if (e != nullptr && contains(e->layers, "L2")) l2 = true;
    }
    if (!l2) combo("MDL-RRM-TIMELINE-v1", "PLANNED needs an L2 plugin in policy.plugins to submit the plan");
  }

  const ModelRuleInput& in_;
  const TomlValue& c_;
  const Merged& d_;
  ValidationLog& log_;
};

}  // namespace

std::int64_t gate_bin_count(std::string_view range_variant, double h_g_m, double dr_m, std::optional<double> r_hat_m) {
  constexpr double kHuge = 1e15;  // far above 2^16; avoids integer overflow for degenerate inputs
  constexpr std::int64_t kSaturated = std::numeric_limits<std::int64_t>::max();
  if (range_variant == "ABS-GRID") {
    if (!r_hat_m) {
      const double w = (2.0 * h_g_m) / dr_m;
      return w >= kHuge ? kSaturated : static_cast<std::int64_t>(std::floor(w)) + 1;
    }
    const double hi = std::floor((*r_hat_m + h_g_m) / dr_m), lo = std::ceil((*r_hat_m - h_g_m) / dr_m);
    if (std::abs(hi) >= kHuge || std::abs(lo) >= kHuge) return kSaturated;
    return static_cast<std::int64_t>(hi) - static_cast<std::int64_t>(lo) + 1;
  }
  const double x = h_g_m / dr_m;  // EQ-06-038 J = rd[h_g / dr], rd = llround (EQ-06-036)
  if (x >= kHuge) return kSaturated;
  return 2 * std::llround(x) + 1;
}

void check_model_rules(const ModelRuleInput& in, ValidationLog& log) { ModelRules(in, log).run(); }

void apply_test_section(TomlValue& c, const Merged& d, ValidationLog& log) {
  const TomlValue* test = d.tree.find("test");
  if (test == nullptr) return;
  if (text(c.find_path("meta.purpose")) == "TEST") {
    // Empty tables carry no value and no canonical file can write them (10.1.8 rule 2), so the section is copied
    // into C without them. SPEC-GAP: 10.1.9 keeps a table that is empty in C itself, which a re-read resolved file
    // cannot give back; C therefore never holds an empty test. table.
    const auto pruned = [](const auto& self, const TomlValue& v) -> std::optional<TomlValue> {
      if (!v.is_table()) return v;
      TomlValue t;
      for (const serial::TomlMember& m : v.as_table()) {
        if (auto x = self(self, m.value)) t.set(m.key, std::move(*x));
      }
      if (t.as_table().empty()) return std::nullopt;
      return t;
    };
    if (auto kept = pruned(pruned, *test)) c.set("test", std::move(*kept));
    return;
  }
  const auto leaves = [&](const auto& self, const TomlValue& v, const std::string& key) -> void {
    if (v.is_table() && !v.as_table().empty()) {
      for (const serial::TomlMember& m : v.as_table()) self(self, m.value, join_key(key, m.key));
      return;
    }
    log.error(Stage::kS2, "CFG_COMBINATION", d.source_of(key), key, value_text(v),
              "test. keys need meta.purpose = TEST (CH11 11.3)");
  };
  leaves(leaves, *test, "test");
}

}  // namespace sim::core::config
