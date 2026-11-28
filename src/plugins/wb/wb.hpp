// SPDX-License-Identifier: MIT
// src/plugins/wb/wb.hpp (sim_plugins: sim_plugin_wb). ALG-WB-v1, the Watson-Blair IMM revisit rule (CH09 9.7): L1
// only. The next look is due when the trace of the predicted IMM position covariance reaches lambda_WB times the
// trace of the last measurement covariance (EQ-09-050, EQ-09-051), with lambda_WB lowered while the CV mode
// probability is small (EQ-09-052). The interval is the integer root of EQ-09-046; requests follow EQ-09-001 and
// EQ-09-002 with the declared dwell count.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::wb {

class WbPlugin final : public plugin::IPlugin, public plugin::IRevisitPolicy {
 public:
  // CH08 8.6.5: the lowest version with every hook and action used (request_look, report_decision, the L1 hooks).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet&) { return 0; }   // CH09 9.1.3

  WbPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IRevisitPolicy* l1() override { return this; }

  void on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) override;
  void on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& job) override;

  // Result of REVISIT (9.7.4): the interval, the threshold Tr[P_th] of EQ-09-050 and whether the interval is the
  // upper clamp of EQ-09-046 (int_bisect found no violation; inside a plug-in no W-NUMBOUND is recorded, CH03 3.10.8).
  struct Revisit {
    Time t_rev_us;
    double threshold_m2;
    bool upper_clamp;
  };
  // REVISIT of 9.7.4 for the track view v (mu, mode_names, meas_last) and the reference time s_ref. Reads only ctx.
  [[nodiscard]] Revisit revisit(const plugin::ReadContext& ctx, const TrackView& v, Time s_ref) const;

  // EQ-09-052: lambda_WB for the posterior mode probabilities of v.
  [[nodiscard]] double lambda_of(const TrackView& v) const;
  // EQ-09-050: lambda (sigma_R^2 + R^2 (sigma_B^2 + sigma_E^2)).
  [[nodiscard]] static double threshold(double lambda, const MeasLast& m);

 private:
  void decide_and_request(plugin::L1Context& ctx, const TrackView& v, Time s_ref, bool confirmation);

  double lambda0_ = 0.0;            // alg.wb.lambda
  bool cv_adjusted_ = false;        // alg.wb.lambda_rule = CV-ADJUSTED
  double lambda_adj_ = 0.0;         // alg.wb.lambda_adj
  double cv_prob_threshold_ = 0.0;  // alg.wb.cv_prob_threshold
  Time t_min_us_ = 0;               // alg.wb.t_min_us
  Time t_max_us_ = 0;               // alg.wb.t_max_us
  std::string variant_;
  std::array<plugin::DecisionKindDecl, 1> decisions_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<WbPlugin> make();

}  // namespace sim::plugins::wb
