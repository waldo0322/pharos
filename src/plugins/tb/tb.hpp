// SPDX-License-Identifier: MIT
// src/plugins/tb/tb.hpp (sim_plugins: sim_plugin_tb). ALG-TB-v1, the classic time-balance selection rule (CH09 9.8):
// L2 SELECT only, stateful. Every track keeps a due time tau_due that advances by the revisit time d - r of each
// of its jobs that starts (EQ-09-054, deferred commit of 9.1.5); among the eligible jobs of the highest level the
// one with the largest time balance t - tau_due is chosen (EQ-09-053, EQ-09-055).
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::tb {

class TbPlugin final : public plugin::IPlugin, public plugin::IDispatchPolicy {
 public:
  // CH08 8.6.5: the lowest version with every hook used (select_next, the L2 on_track_deleted).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet&) { return 0; }   // CH09 9.1.3

  TbPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IDispatchPolicy* l2() override { return this; }

  std::optional<JobId> select_next(plugin::L2SelectContext& ctx, std::span<const plugin::JobView> eligible,
                                   Time now) override;
  void on_track_deleted(plugin::L2Context& ctx, TrackId id, EndReason reason) override;

  // tau_due of a track (EQ-09-054), nothing before its first job was seen; for tests and inspection.
  [[nodiscard]] std::optional<Time> due_of(TrackId id) const;

 private:
  [[nodiscard]] std::int64_t level_of(const plugin::JobView& j) const;

  std::int64_t level_host_ = 0;    // alg.tb.level_host
  std::int64_t level_track_ = 0;   // alg.tb.level_track
  std::int64_t level_search_ = 0;  // alg.tb.level_search
  std::map<TrackId, Time> tau_due_;      // ordered map: deterministic iteration (REQ-ALG-002)
  std::optional<JobId> last_;            // job chosen by the previous call, not yet committed
  TrackId last_track_ = 0;               // its track (0 for host and search jobs)
  std::string variant_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<TbPlugin> make();

}  // namespace sim::plugins::tb
