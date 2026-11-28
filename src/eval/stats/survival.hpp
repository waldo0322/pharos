// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/stats/survival.hpp (sim_eval). Cell-level survival estimates over the pooled evaluated targets of a cell
// (CH11 11.5.3, 11.10.9): Kaplan-Meier (EQ-11-017), Aalen-Johansen cumulative incidence by cause (EQ-11-018), and
// the Kaplan-Meier median of a delay (EQ-11-055, metrics 74 and 75). Times are integer microseconds, so ties are
// exact; a censoring at an event time stays in that time's risk set (T_i >= u_m).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sim::eval::stats {

inline constexpr std::size_t kCauseCount = 5;  // q' = 0 .. 4: F0, F1, F2A, F2B, F3 (11.10.9)

struct SurvivalSample {
  std::int64_t t_us = 0;   // T_i (or a delay), microseconds
  bool event = false;      // delta_i
  std::uint8_t cause = 0;  // J_i as q' (read only when event)
};

struct KmStep {
  std::int64_t u_us = 0;            // event time u_m
  std::int64_t n_at_risk = 0;       // n_m
  std::int64_t d = 0;               // d_m
  double s = 1.0;                   // S-hat(u_m)
  std::array<double, kCauseCount> cif{};  // CIF-hat_q(u_m)
};

// EQ-11-017 and EQ-11-018 at every distinct event time, ascending.
[[nodiscard]] std::vector<KmStep> kaplan_meier(std::span<const SurvivalSample> samples);

// S-hat(t) and CIF-hat_q(t) from the steps: the last step with u_m <= t (1 and 0 before the first event).
[[nodiscard]] double survival_at(std::span<const KmStep> steps, std::int64_t t_us) noexcept;
[[nodiscard]] double cif_at(std::span<const KmStep> steps, std::size_t cause, std::int64_t t_us) noexcept;

// EQ-11-055: min { u_m : S-hat(u_m) <= 0.5 }; nullopt when S-hat never reaches 0.5 (the value is left empty). The
// comparison with 0.5 is exact (a tie S-hat = 1/2 is a median); StatsError STAT_KM_DOMAIN above 2^32 - 1 samples.
[[nodiscard]] std::optional<std::int64_t> km_median(std::span<const SurvivalSample> samples);

}  // namespace sim::eval::stats
