// SPDX-License-Identifier: MIT
// src/plugins/hpedf/hpedf.hpp (sim_plugins: sim_plugin_hpedf). ALG-HPEDF-v1 HiPrEDF composite-rank selection rule
// (CH09 9.9a): L2 only, l2_mode SELECT. At every dispatch it ranks the eligible set R(t) by NP-EDF order and by
// working-mode priority (EQ-09-061, EQ-09-062) and starts the job with the largest composite priority (EQ-09-063).
// State: the started TRACK looks per track (EQ-09-064), committed one call late (deferred commit, 9.1.5).
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::hpedf {

struct HpedfParams {                   // alg.hpedf.* (CH09 9.9a.5); the values are the registry defaults
  std::int64_t chi = 800;              // k_permille, chi^H
  std::int64_t prio_confirm = 4;       // p^H_conf (INIT, CONFIRM jobs)
  std::int64_t prio_miss = 3;          // p^H_miss
  std::int64_t prio_track = 2;         // p^H_trk
  std::int64_t prio_search = 1;        // p^H_srch
  std::int64_t miss_stable_looks = 3;  // N^H_st
};

struct RankEntry {                     // one eligible job in the ranking of EQ-09-062, EQ-09-063
  JobId id = 0;
  Time deadline_us = 0;                // d_J
  Time release_us = 0;                 // r_J
  std::int64_t p = 0;                  // p^H(J), EQ-09-061 (input)
  std::int64_t m = 0;                  // m^H(J): position in NP-EDF order, latest deadline = 1 (output)
  std::int64_t n = 0;                  // n^H(J): position in (p^H ascending, NP-EDF position descending) (output)
  std::int64_t pi = 0;                 // pi^H(J) = chi m + (1000 - chi) n (output)
};

class HpedfPlugin final : public plugin::IPlugin, public plugin::IDispatchPolicy {
 public:
  // CH08 8.6.5: the lowest version with every hook used (select_next, the L2 on_track_deleted).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  // CH09 9.1.3: ALG-HPEDF-v1 uses no host-checked action.
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet& /*params*/) { return 0; }

  // alg.hpedf.* of a parameter set; an absent key takes its registry default.
  [[nodiscard]] static HpedfParams params_of(const plugin::ParamSet& params);
  // EQ-09-061. started_looks = N^H_i of the job's track (TRACK jobs only).
  [[nodiscard]] static std::int64_t type_priority(plugin::JobKind kind, std::int32_t consecutive_misses,
                                                  std::int64_t started_looks, const HpedfParams& prm) noexcept;
  // EQ-09-062 and EQ-09-063 over entries whose id, deadline_us, release_us and p are set: fills m, n and pi and
  // returns the index of J* (largest pi; ties: the earliest in NP-EDF order). Integer arithmetic only (9.9a.3).
  // order is a work buffer. entries must not be empty.
  static std::size_t rank(std::span<RankEntry> entries, std::int64_t chi, std::vector<std::size_t>& order);

  HpedfPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IDispatchPolicy* l2() override { return this; }

  std::optional<JobId> select_next(plugin::L2SelectContext& ctx, std::span<const plugin::JobView> eligible,
                                   Time now) override;
  void on_track_deleted(plugin::L2Context& ctx, TrackId id, EndReason reason) override;

  [[nodiscard]] const HpedfParams& run_params() const noexcept { return prm_; }
  // N^H_i of EQ-09-064 as the last select_next ranked with it; nullopt before the track's first TRACK job was
  // eligible and after the track ended.
  [[nodiscard]] std::optional<std::int64_t> started_looks(TrackId id) const;

 private:
  struct Last { JobId id; TrackId track; };   // J* of the previous call, committed by the next call

  [[nodiscard]] std::int64_t priority_of(const plugin::ReadContext& ctx, const plugin::JobView& job) const;

  std::string variant_;
  HpedfParams prm_;
  std::map<TrackId, std::int64_t> ntrk_;      // N^H_i; ordered map (no unordered iteration, REQ-ALG-002)
  std::optional<Last> last_;
  std::vector<RankEntry> entries_;            // per-call buffers, reused (O(n log n) per dispatch, 9.1.6)
  std::vector<std::size_t> order_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<HpedfPlugin> make();

}  // namespace sim::plugins::hpedf
