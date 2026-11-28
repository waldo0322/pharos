// SPDX-License-Identifier: MIT
// src/plugins/vkb/vkb.hpp (sim_plugins: sim_plugin_vkb). ALG-VKB-v1, the van Keuk-Blackman revisit rule with SNR
// control (CH09 9.6): L1 only. The next look is due when the predicted angular error ellipse, normalised by the
// beamwidth, reaches V_0 (variant COVARIANCE, the default, EQ-09-045, EQ-09-046), or after the analytic interval of
// the source (variant ANALYTIC, experimental, EQ-09-047, EQ-09-048). With snr_control = K-SELECT (experimental value)
// the dwell count is chosen so that the expected SNR reaches a target (EQ-09-049); the default OFF requests the
// declared dwell count. Requests follow EQ-09-001 and EQ-09-002; dispatch is the host NP-EDF unless an L2 plugin is
// listed.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::vkb {

class VkbPlugin final : public plugin::IPlugin, public plugin::IRevisitPolicy {
 public:
  // CH08 8.6.5: the lowest version with every hook and action used (request_look, report_decision, the L1 hooks).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  // CH09 9.1.3: K iff alg.vkb.snr_control = K-SELECT.
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet& params);

  VkbPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IRevisitPolicy* l1() override { return this; }

  void on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) override;
  void on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& job) override;

  // Result of REVISIT (9.6.5) for one track: the interval, the dwell count k* (= k_decl unless K-SELECT) and whether
  // the interval is the upper clamp of EQ-09-046 (int_bisect found no violation; inside a plug-in no W-NUMBOUND is
  // recorded, CH03 3.10.8).
  struct Revisit {
    Time t_rev_us;
    std::int8_t k;
    bool upper_clamp;
  };
  // REVISIT of 9.6.5 for the track view v and the reference time s_ref (look start s_q, or s_ref of EQ-09-001).
  // Reads only ctx; reports no decision and requests nothing.
  [[nodiscard]] Revisit revisit(const plugin::ReadContext& ctx, const TrackView& v, Time s_ref) const;

  // EQ-09-045: zeta of a prediction with the one-way beamwidth law of the radar view; NaN if a beamwidth is not a
  // positive number.
  [[nodiscard]] static double zeta(const plugin::RadarView& radar, const PosCovResult& p);

  // EQ-09-047, EQ-09-048 in the written operation order.
  struct Analytic {
    double snrt;       // SNRT-hat
    double sigma_rad;  // sigma
    double u;          // U
    double t_a_s;      // T_A before the clamp
  };
  [[nodiscard]] static Analytic analytic(double range_m, double sigma_mps2, double theta_s, double b_rad,
                                         double sn0_lin, double pfa, double v0);

  // EQ-09-049: the smallest k in [1, k_max] with snr1_db + 10 log10 k >= target_db, k_max if there is none.
  [[nodiscard]] static std::int8_t k_select(double snr1_db, double target_db, int k_max);

 private:
  void decide_and_request(plugin::L1Context& ctx, const TrackView& v, Time s_ref, bool confirmation);
  [[nodiscard]] Time covariance_interval(const plugin::ReadContext& ctx, TrackId id, Time s_ref,
                                         bool& upper_clamp) const;
  [[nodiscard]] Time analytic_interval(const plugin::ReadContext& ctx, const TrackView& v, Time s_ref) const;

  std::string variant_;
  bool analytic_ = false;     // variant ANALYTIC (experimental)
  double v0_ = 0.0;           // alg.vkb.v0
  Time t_min_us_ = 0;         // alg.vkb.t_min_us
  Time t_max_us_ = 0;         // alg.vkb.t_max_us
  bool k_select_ = false;     // alg.vkb.snr_control = K-SELECT (experimental value)
  double sn0_db_ = 0.0;       // alg.vkb.sn0_db (experimental key: K-SELECT target, ANALYTIC fallback)
  double sigma_mps2_ = 0.0;   // alg.vkb.analytic.sigma_mps2 (ANALYTIC)
  double theta_s_ = 0.0;      // alg.vkb.analytic.theta_s (ANALYTIC)
  std::array<plugin::DecisionKindDecl, 1> decisions_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<VkbPlugin> make();

}  // namespace sim::plugins::vkb
