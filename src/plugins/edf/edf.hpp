// SPDX-License-Identifier: MIT
// src/plugins/edf/edf.hpp (sim_plugins: sim_plugin_edf). ALG-EDF-v1 static-period NP-EDF, plain EDF (CH09 9.2):
// L1 only; requests the first look EXPLICIT (EQ-09-001) and the next looks PERIODIC with the period and dwell count of
// the class / range band table (EQ-09-004); dispatch is the host NP-EDF unless an L2 plugin is listed.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::edf {

class EdfPlugin final : public plugin::IPlugin, public plugin::IRevisitPolicy {
 public:
  static constexpr plugin::ApiVersion kApiRequired{1, 0};   // request_look and the L1 hooks exist since 1.0
  // CH09 9.1.3: K if a band's k differs from the class's declared k (ParamSet::class_dwells).
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet& params);

  EdfPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IRevisitPolicy* l1() override { return this; }

  void on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) override;
  void on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& job) override;
  void on_job_discarded(plugin::L1Context& ctx, const plugin::JobView& job) override;
  void on_track_deleted(plugin::L1Context& ctx, TrackId id, EndReason reason) override;

  // EQ-09-004 band index of range R for the bands with lower edges `edges` (edges[0] = 0, strictly increasing).
  static std::size_t band_of(const std::vector<double>& edges, double range_m);

 private:
  struct ClassTable {
    std::vector<double> edges;
    std::vector<Time> period_us;
    std::vector<std::int8_t> k;
  };
  struct TrackState {
    std::string cls;
    std::int8_t k_decl = 1;       // TrackView.k_decl at confirmation
  };
  [[nodiscard]] const ClassTable& table_of(std::string_view cls) const;
  [[nodiscard]] static std::int8_t kq(std::int8_t k_band, std::int8_t k_decl) { return k_band == k_decl ? 0 : k_band; }
  void request_next(plugin::L1Context& ctx, TrackId id, double range_m);

  std::string variant_;
  std::map<std::string, ClassTable, std::less<>> classes_;
  std::map<TrackId, TrackState> tracks_;    // ordered map: deterministic iteration (REQ-ALG-002)
  plugin::PluginMeta meta_;
};

std::unique_ptr<EdfPlugin> make();

}  // namespace sim::plugins::edf
