// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/findings.hpp (sim_world). Validation findings of the target models: the E-CFG errors and W-*
// warnings that CH05 5.10 assigns to scenario interpretation (stage S3) or to configuration validation (stage S2).
// The model builders append to this plain list; the resolver copies it into core::ValidationLog (CH02 2.4.5). Rule
// tokens are the CH10 10.5.2 tokens.
// SPEC-GAP: CH10 10.5.3 gives the frame "<path>: ..." but not the model-specific sentences; the texts are this tree's.

#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <vector>

#include <pharos/types.hpp>

#include "world/ids.hpp"

namespace sim::world::target {

enum class Severity : std::uint8_t { Error = 0, Warning = 1 };

// Rule tokens used by this unit (CH10 10.5.2 table).
inline constexpr const char* kRuleScnMacro = "SCN_MACRO";                // E-CFG, breakpoint and macro rules
inline constexpr const char* kRuleScnAltNeg = "SCN_ALT_NEG";             // E-CFG, altitude < 0
inline constexpr const char* kRuleScnAircraftDomain = "SCN_AIRCRAFT_DOMAIN";  // E-CFG, v < v_min or |gamma| > 80 deg
inline constexpr const char* kRuleScnAirlim = "SCN_AIRLIM";              // W-AIRLIM
inline constexpr const char* kRuleScnGenParam = "SCN_GEN_PARAM";         // E-CFG, generator conditions
inline constexpr const char* kRuleCfgCombination = "CFG_COMBINATION";    // E-CFG, variant combination
inline constexpr const char* kRuleCfgRange = "CFG_RANGE";                // E-CFG, value outside its range
inline constexpr const char* kRuleCfgRequired = "CFG_REQUIRED";          // E-CFG, required key missing
inline constexpr const char* kRuleCfgCrossKey = "CFG_CROSS_KEY";         // E-CFG, CH10 10.5.2a rows X6, X13 - X15

// The end of a message on a time that leaves the range of EQ-03-002.
inline constexpr std::string_view kOutsideTimeRange = " is outside the time range [0, 2^62) us (CH03 3.1.1)";

struct Finding {
  const char* rule;     // CH10 10.5.2 rule token (string literal)
  Severity severity;
  TargetId target;      // kNoTarget when the finding is not about one target
  Time t_us;            // -1 when the finding is not about one time
  std::string message;  // English, values in the shortest round-trip notation (std::to_chars)
};

using Findings = std::vector<Finding>;

inline bool has_error(const Findings& f) {
  for (const Finding& x : f)
    if (x.severity == Severity::Error) return true;
  return false;
}

inline std::size_t count_rule(const Findings& f, std::string_view rule) {
  std::size_t n = 0;
  for (const Finding& x : f)
    if (rule == x.rule) ++n;
  return n;
}

// Small message builder: strings verbatim, integers in decimal, doubles by std::to_chars (shortest round trip,
// no locale; CH03 3.7.1 #9).
class Msg {
 public:
  Msg& operator<<(std::string_view s) {
    text_.append(s);
    return *this;
  }
  Msg& operator<<(const char* s) { return *this << std::string_view(s); }
  template <class T, std::enable_if_t<std::is_arithmetic_v<T> && !std::is_same_v<T, bool> && !std::is_same_v<T, char>, int> = 0>
  Msg& operator<<(T v) {
    char buf[64];
    const std::to_chars_result r = std::to_chars(buf, buf + sizeof buf, v);
    if (r.ec == std::errc()) text_.append(buf, static_cast<std::size_t>(r.ptr - buf));
    return *this;
  }
  std::string str() const { return text_; }

 private:
  std::string text_;
};

inline void add_finding(Findings& out, const char* rule, Severity sev, TargetId tid, Time t_us, const Msg& m) {
  out.push_back(Finding{rule, sev, tid, t_us, m.str()});
}

}  // namespace sim::world::target
