// SPDX-License-Identifier: MIT
// Boundary messages of src/core/messages.hpp: field types of CH06 6.13.1 and CH05 5.9.2, the field name rule EQ-02-008
// with its vector TV-ARC-005, slot reuse (REQ-ARC-005) and the truth identifier check of CH02 Algorithm 2.2.
#include "core/messages.hpp"  // first: the header must be self-contained

#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace sim;
using namespace sim::core;

// ------------------------------------------------------------------------------------------------- field types
#define SIM_FIELD_TYPE(T, f, type) static_assert(std::is_same_v<decltype(T::f), type>, #T "." #f " has the wrong type")

// DwellCommand (CH06 6.13.1)
SIM_FIELD_TYPE(DwellCommand, key, DwellKey);
SIM_FIELD_TYPE(DwellCommand, look_start_us, Time);
SIM_FIELD_TYPE(DwellCommand, look_k, std::uint8_t);
SIM_FIELD_TYPE(DwellCommand, dwell_us, Time);
SIM_FIELD_TYPE(DwellCommand, kind, DwellKind);
SIM_FIELD_TYPE(DwellCommand, b_hat_rad, double);
SIM_FIELD_TYPE(DwellCommand, e_hat_rad, double);
SIM_FIELD_TYPE(DwellCommand, r_hat_m, double);
SIM_FIELD_TYPE(DwellCommand, gate_half_m, double);
SIM_FIELD_TYPE(DwellCommand, waveform, std::int8_t);
SIM_FIELD_TYPE(DwellCommand, threshold_lin, double);
SIM_FIELD_TYPE(DwellCommand, rdot_hat_mps, double);
SIM_FIELD_TYPE(DwellCommand, job_id, JobId);
SIM_FIELD_TYPE(DwellCommand, track_id, TrackId);
// Detection
SIM_FIELD_TYPE(Detection, id, DetectionId);
SIM_FIELD_TYPE(Detection, key, DwellKey);
SIM_FIELD_TYPE(Detection, k_int, std::uint8_t);
SIM_FIELD_TYPE(Detection, bin, std::int32_t);
SIM_FIELD_TYPE(Detection, range_m, double);
SIM_FIELD_TYPE(Detection, snr_lin, double);
SIM_FIELD_TYPE(Detection, r_e_lin, double);
SIM_FIELD_TYPE(Detection, r_b_lin, double);
SIM_FIELD_TYPE(Detection, e_rad, double);
SIM_FIELD_TYPE(Detection, b_rad, double);
SIM_FIELD_TYPE(Detection, sigma_e_rad, double);
SIM_FIELD_TYPE(Detection, sigma_b_rad, double);
SIM_FIELD_TYPE(Detection, rho_be, double);
SIM_FIELD_TYPE(Detection, sigma_r_m, double);
SIM_FIELD_TYPE(Detection, t_meas_us, Time);
SIM_FIELD_TYPE(Detection, angle_src, AngleSource);
SIM_FIELD_TYPE(Detection, domain_warn, bool);
// DwellReturn
SIM_FIELD_TYPE(DwellReturn, key, DwellKey);
SIM_FIELD_TYPE(DwellReturn, executed, bool);
SIM_FIELD_TYPE(DwellReturn, n_bins_gate, std::uint16_t);
SIM_FIELD_TYPE(DwellReturn, n_bins_computed, std::uint16_t);
SIM_FIELD_TYPE(DwellReturn, energy_j, double);
SIM_FIELD_TYPE(DwellReturn, det, std::vector<Detection>);
// LookReturn
SIM_FIELD_TYPE(LookReturn, look_start_us, Time);
SIM_FIELD_TYPE(LookReturn, k, std::uint8_t);
SIM_FIELD_TYPE(LookReturn, combine, Combine);
SIM_FIELD_TYPE(LookReturn, look_det, std::vector<Detection>);
// Cue (CH05 5.9.2)
SIM_FIELD_TYPE(Cue, cue_id, std::uint32_t);
SIM_FIELD_TYPE(Cue, t_us, Time);
SIM_FIELD_TYPE(Cue, range_m, double);
SIM_FIELD_TYPE(Cue, bearing_rad, double);
SIM_FIELD_TYPE(Cue, elevation_rad, double);
SIM_FIELD_TYPE(Cue, search_waveform, std::uint8_t);
SIM_FIELD_TYPE(Cue, class_id, ClassId);

static_assert(static_cast<int>(DwellKind::SEARCH) == 4, "codes of CH08 JobKind / CH12 task_kind");
static_assert(static_cast<int>(AngleSource::MONOPULSE) == 1, "codes of CH12 angle_src");
static_assert(static_cast<int>(Combine::NCI) == 1, "codes of CH07 LookCombine");
// One type per code set: the message enums are the public types, not copies of them.
static_assert(std::is_same_v<DwellKind, sim::plugin::JobKind>, "DwellCommand.kind is plugin::JobKind");
static_assert(std::is_same_v<Combine, sim::LookCombine>, "LookReturn.combine is sim::LookCombine");

// ------------------------------------------------------------------------------------------------- EQ-02-008
namespace {

enum class Cat { TIME, REAL, OTHER };

// Unit token -> suffix (CH02 2.2a.1 table).
std::string_view sfx(std::string_view u) {
  struct P {
    std::string_view u, s;
  };
  static constexpr P kTable[] = {{"us", "_us"},       {"s", "_s"},     {"m", "_m"},     {"mps", "_mps"},
                                 {"mps2", "_mps2"},   {"rad", "_rad"}, {"radps", "_radps"}, {"db", "_db"},
                                 {"dbsm", "_dbsm"},   {"m2", "_m2"},   {"m3ps2", "_m3ps2"}, {"hz", "_hz"},
                                 {"j", "_j"},         {"w", "_w"},     {"kgpm2", "_kgpm2"}};
  for (const P& p : kTable)
    if (p.u == u) return p.s;
  return {};
}

// suf(n): the longest of the sfx values and "_lin" that ends n with at least one character before it.
std::string_view suf(std::string_view n) {
  static constexpr std::string_view kCand[] = {"_us", "_s",  "_m",  "_mps", "_mps2", "_rad", "_radps", "_db",
                                               "_dbsm", "_m2", "_m3ps2", "_hz", "_j",  "_w",   "_kgpm2", "_lin"};
  std::string_view best;
  for (std::string_view c : kCand)
    if (n.size() > c.size() && n.ends_with(c) && c.size() > best.size()) best = c;
  return best;
}

// re(n): ^[a-z][a-z0-9]*(_[a-z0-9]+)*$
bool re(std::string_view n) {
  if (n.empty() || !(n[0] >= 'a' && n[0] <= 'z')) return false;
  bool after_underscore = false;
  for (std::size_t i = 1; i < n.size(); ++i) {
    const char c = n[i];
    if (c == '_') {
      if (after_underscore) return false;
      after_underscore = true;
    } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      after_underscore = false;
    } else {
      return false;
    }
  }
  return !after_underscore;
}

bool ok(std::string_view n, Cat tau, std::string_view u) {
  if (!re(n) || u == "deg" || u == "km") return false;
  const std::string_view s = suf(n);
  switch (tau) {
    case Cat::TIME: return s == "_us" && u == "us";
    case Cat::REAL:
      if (u != "-") return !sfx(u).empty() && s == sfx(u);
      return s.empty() || s == "_lin";
    case Cat::OTHER: return s.empty() && u == "-";
  }
  return false;
}

template <class M>
constexpr Cat cat_of() {
  if constexpr (std::is_same_v<M, double>) return Cat::REAL;
  // Every int64 field of these types is a Time (Time is an alias of std::int64_t, CH02 2.4a).
  else if constexpr (std::is_same_v<M, std::int64_t>) return Cat::TIME;
  else return Cat::OTHER;
}

struct Field {
  std::string_view type_name;
  std::string_view name;
  Cat cat;
  std::string_view unit;
};

#define SIM_FIELD(T, f, unit) Field{#T, #f, cat_of<decltype(T::f)>(), unit}

}  // namespace

TEST_CASE("TV-ARC-005 field name rule EQ-02-008, 21 inputs", "[kernel][messages][TV-ARC-005]") {
  struct Row {
    const char* n;
    Cat tau;
    const char* u;
    bool expected;
  };
  const Row rows[] = {
      {"range_m", Cat::REAL, "m", true},        {"range", Cat::REAL, "m", false},
      {"t_meas_us", Cat::TIME, "us", true},     {"t_meas", Cat::TIME, "us", false},
      {"snr_lin", Cat::REAL, "-", true},        {"rho_be", Cat::REAL, "-", true},
      {"b_hat_rad", Cat::REAL, "rad", true},    {"b_hat", Cat::REAL, "rad", false},
      {"b_deg", Cat::REAL, "deg", false},       {"pointing_loss_db", Cat::REAL, "db", true},
      {"snr_db", Cat::REAL, "-", false},        {"vr_mps", Cat::REAL, "mps", true},
      {"p_ecef_m", Cat::REAL, "m", true},       {"a_ecef_mps2", Cat::REAL, "mps2", true},
      {"energy_j", Cat::REAL, "j", true},       {"n_bins_gate", Cat::OTHER, "-", true},
      {"look_k", Cat::OTHER, "-", true},        {"gate_half_m", Cat::REAL, "m", true},
      {"tau_e_s", Cat::REAL, "s", true},        {"Range_m", Cat::REAL, "m", false},
      {"rate_per_s", Cat::REAL, "-", false},
  };
  REQUIRE(std::size(rows) == 21);
  for (const Row& r : rows) {
    INFO(r.n);
    CHECK(ok(r.n, r.tau, r.u) == r.expected);
  }
}

TEST_CASE("Every field of messages.hpp satisfies EQ-02-008 (units of CH06 6.13.1, CH05 5.9.2)", "[kernel][messages]") {
  const Field fields[] = {
      SIM_FIELD(DwellKey, start_us, "us"),           SIM_FIELD(DwellKey, idx, "-"),
      SIM_FIELD(DwellCommand, key, "-"),             SIM_FIELD(DwellCommand, look_start_us, "us"),
      SIM_FIELD(DwellCommand, look_k, "-"),          SIM_FIELD(DwellCommand, dwell_us, "us"),
      SIM_FIELD(DwellCommand, kind, "-"),
      SIM_FIELD(DwellCommand, b_hat_rad, "rad"),     SIM_FIELD(DwellCommand, e_hat_rad, "rad"),
      SIM_FIELD(DwellCommand, r_hat_m, "m"),         SIM_FIELD(DwellCommand, gate_half_m, "m"),
      SIM_FIELD(DwellCommand, waveform, "-"),        SIM_FIELD(DwellCommand, threshold_lin, "-"),
      SIM_FIELD(DwellCommand, rdot_hat_mps, "mps"),  SIM_FIELD(DwellCommand, job_id, "-"),
      SIM_FIELD(DwellCommand, track_id, "-"),
      SIM_FIELD(Detection, id, "-"),                 SIM_FIELD(Detection, key, "-"),
      SIM_FIELD(Detection, k_int, "-"),              SIM_FIELD(Detection, bin, "-"),
      SIM_FIELD(Detection, range_m, "m"),            SIM_FIELD(Detection, snr_lin, "-"),
      SIM_FIELD(Detection, r_e_lin, "-"),            SIM_FIELD(Detection, r_b_lin, "-"),
      SIM_FIELD(Detection, e_rad, "rad"),            SIM_FIELD(Detection, b_rad, "rad"),
      SIM_FIELD(Detection, sigma_e_rad, "rad"),      SIM_FIELD(Detection, sigma_b_rad, "rad"),
      SIM_FIELD(Detection, rho_be, "-"),             SIM_FIELD(Detection, sigma_r_m, "m"),
      SIM_FIELD(Detection, t_meas_us, "us"),         SIM_FIELD(Detection, angle_src, "-"),
      SIM_FIELD(Detection, domain_warn, "-"),
      SIM_FIELD(DwellReturn, key, "-"),              SIM_FIELD(DwellReturn, executed, "-"),
      SIM_FIELD(DwellReturn, n_bins_gate, "-"),      SIM_FIELD(DwellReturn, n_bins_computed, "-"),
      SIM_FIELD(DwellReturn, energy_j, "j"),         SIM_FIELD(DwellReturn, det, "-"),
      SIM_FIELD(LookReturn, look_start_us, "us"),    SIM_FIELD(LookReturn, k, "-"),
      SIM_FIELD(LookReturn, combine, "-"),           SIM_FIELD(LookReturn, dwells, "-"),
      SIM_FIELD(LookReturn, look_det, "-"),
      SIM_FIELD(Cue, cue_id, "-"),                   SIM_FIELD(Cue, t_us, "us"),
      SIM_FIELD(Cue, range_m, "m"),                  SIM_FIELD(Cue, bearing_rad, "rad"),
      SIM_FIELD(Cue, elevation_rad, "rad"),          SIM_FIELD(Cue, search_waveform, "-"),
      SIM_FIELD(Cue, class_id, "-"),
  };
  for (const Field& f : fields) {
    INFO(f.type_name << "." << f.name);
    CHECK(ok(f.name, f.cat, f.unit));
  }
}

TEST_CASE("LookReturn::clear keeps the slot capacities (CH02 2.2.2, REQ-ARC-005)", "[kernel][messages]") {
  LookReturn r;
  r.look_start_us = 1000;
  r.k = 3;
  r.combine = Combine::NCI;
  for (int i = 0; i < 3; ++i) {
    r.dwells[static_cast<std::size_t>(i)].executed = true;
    r.dwells[static_cast<std::size_t>(i)].det.resize(5);
  }
  r.look_det.resize(7);
  const std::size_t cap0 = r.dwells[0].det.capacity();
  const std::size_t capn = r.look_det.capacity();
  CHECK(r.used_dwells().size() == 3);
  r.clear();
  CHECK(r.k == 0);
  CHECK(r.used_dwells().empty());
  CHECK(r.combine == Combine::BLAIR_OR);
  CHECK(r.dwells[0].det.empty());
  CHECK_FALSE(r.dwells[0].executed);
  CHECK(r.dwells[0].det.capacity() == cap0);
  CHECK(r.look_det.empty());
  CHECK(r.look_det.capacity() == capn);
  r.k = 200;  // a corrupt k never reads past the array
  CHECK(r.used_dwells().size() == kMaxLookDwells);
}

TEST_CASE("Value-initialised messages hold zero values and no indeterminate bytes in fields", "[kernel][messages]") {
  const DwellCommand c{};
  CHECK(c.key.start_us == 0);
  CHECK(c.kind == DwellKind{});
  CHECK(c.track_id == 0);
  const Cue q{};
  CHECK(q.class_id.name[0] == '\0');
  CHECK(q.class_id.name[32] == '\0');
}

namespace {

// Comments, string literals and character literals removed (CH02 Algorithm 2.2).
std::string strip(const std::string& s) {
  std::string out;
  std::size_t i = 0;
  while (i < s.size()) {
    if (s.compare(i, 2, "//") == 0) {
      while (i < s.size() && s[i] != '\n') ++i;
    } else if (s.compare(i, 2, "/*") == 0) {
      const std::size_t e = s.find("*/", i + 2);
      i = e == std::string::npos ? s.size() : e + 2;
    } else if (s[i] == '"' || s[i] == '\'') {
      const char q = s[i++];
      while (i < s.size() && s[i] != q) i += (s[i] == '\\') ? 2 : 1;
      ++i;
      out += ' ';
    } else {
      out += s[i++];
    }
  }
  return out;
}

// Whole identifiers of the stripped text that Algorithm 2.2 forbids.
std::vector<std::string> truth_hits(const std::string& text) {
  const std::string code = strip(text);
  const std::set<std::string> forbidden = {"TargetId", "TruthState", "TruthSidecar", "rcs_m2", "provenance",
                                           "master_seed"};
  std::vector<std::string> hits;
  std::string id;
  auto flush = [&]() {
    if (!id.empty() && (forbidden.count(id) != 0 || id.starts_with("truth_"))) hits.push_back(id);
    id.clear();
  };
  for (char ch : code) {
    if (std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_') {
      id += ch;
    } else {
      flush();
    }
  }
  flush();
  return hits;
}

}  // namespace

TEST_CASE("The identifier scanner finds forbidden identifiers in code only", "[kernel][messages]") {
  CHECK(truth_hits("int TargetId; // TargetId\n").size() == 1);
  CHECK(truth_hits("double truth_range_m; /* TruthState */ const char* s = \"provenance\";").size() == 1);
  CHECK(truth_hits("int my_truth_x; int TargetIds; char c = 'p';").empty());
  CHECK(truth_hits("std::uint32_t provenance;\n").size() == 1);
}

TEST_CASE("TST-ARC-003 style identifier check of messages.hpp (CH02 Algorithm 2.2)", "[kernel][messages][REQ-RAD-014]") {
  namespace fs = std::filesystem;
  // __FILE__ is the absolute path of this source as Ninja passes it; /utf-8 makes it UTF-8.
  const fs::path here(reinterpret_cast<const char8_t*>(__FILE__));
  const fs::path header = here.parent_path() / ".." / ".." / ".." / "src" / "core" / "messages.hpp";
  std::ifstream in(header, std::ios::binary);
  if (!in) SKIP("source tree not reachable from __FILE__");
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  REQUIRE(text.find("struct DwellCommand") != std::string::npos);
  CHECK(truth_hits(text).empty());
}
