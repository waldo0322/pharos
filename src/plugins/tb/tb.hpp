// SPDX-License-Identifier: MIT
// src/plugins/tb/tb.hpp (sim_plugins: sim_plugin_tb). ALG-TB-v1, the classic time-balance selection rule (CH09 9.8):
// L2 SELECT only, stateful. Every track keeps a due time tau_due. Each look that starts moves it on by the interval
// until the next look (EQ-09-054, deferred commit of 9.1.5); among the eligible jobs of the highest level the one with
// the largest time balance t - tau_due is chosen (EQ-09-053, EQ-09-055). Relative deadlines d - r_req stand for the
// intervals: that of the look that started before a PERIODIC job, which is released at the end of it, and that of the job
// itself if it is EXPLICIT, because an adaptive policy chooses the interval after the look. The effective release r does
// not enter: the minimum revisit spacing can move it past d.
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

  // tau_due of a track as of the last call (EQ-09-054), nothing before its first job was seen; for tests and inspection.
  [[nodiscard]] std::optional<Time> due_of(TrackId id) const;

 private:
  struct Due {
    Time tau = 0;                  // due time of the track's present job
    Time base = 0;                 // due time of its look that started last
    std::optional<Time> interval;  // d - r_req of that look, none before the first one
  };
  [[nodiscard]] std::int64_t level_of(const plugin::JobView& j) const;

  std::int64_t level_host_ = 0;    // alg.tb.level_host
  std::int64_t level_track_ = 0;   // alg.tb.level_track
  std::int64_t level_search_ = 0;  // alg.tb.level_search
  std::map<TrackId, Due> due_;           // ordered map: deterministic iteration (REQ-ALG-002)
  std::optional<JobId> last_;            // job chosen by the previous call, not yet committed
  TrackId last_track_ = 0;               // its track (0 for host and search jobs)
  std::string variant_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<TbPlugin> make();

}  // namespace sim::plugins::tb
