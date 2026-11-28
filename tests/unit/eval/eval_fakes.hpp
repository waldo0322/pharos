// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// tests/unit/eval/eval_fakes.hpp: test doubles of the evaluator's inputs (ITargetSim, IPredictService) and a record
// bus that keeps every row, part, warning and hash record it receives.

#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <pharos/types.hpp>

#include "core/geo/geo_internal.hpp"
#include "core/services.hpp"
#include "eval/eval_config.hpp"
#include "world/target/target_api.hpp"

namespace evt {

using namespace sim;

inline double deg(double d) { return geo::deg_to_rad(d); }

// Site with alpha_f = 0 and e_b = 15 deg (CH11 11.13.1), flat earth, no line-of-sight test, receive window enforced.
inline geo::GeoConfig test_geo() {
  const geo::Site site = geo::make_site(geo::Lla{deg(37.0), deg(127.0), 0.0}, 0.0, deg(15.0));
  return geo::make_geo_config(site, geo::EarthVariant::Flat, geo::LosVariant::None, -39e-9, 1e-3);
}

inline Vec<3> be2enu(double r, double b_deg, double e_deg) {   // ENU of (r, B, E) with alpha_f = 0
  const double b = deg(b_deg), e = deg(e_deg);
  return Vec<3>{{r * std::cos(e) * std::sin(b), r * std::cos(e) * std::cos(b), r * std::sin(e)}};
}

// One target with an analytic ENU trajectory.
struct FakeTarget {
  world::TargetId id;
  world::Lifetime life;
  std::function<Vec<3>(Time)> p;
  std::function<Vec<3>(Time)> v = [](Time) { return Vec<3>{{0.0, 0.0, 0.0}}; };
  std::function<Vec<3>(Time)> a = [](Time) { return Vec<3>{{0.0, 0.0, 0.0}}; };
  world::TargetClass cls = world::TargetClass::AIRCRAFT;
};

class FakeTargets final : public world::ITargetSim {
 public:
  std::vector<FakeTarget> t;
  std::uint32_t target_count() const override { return static_cast<std::uint32_t>(t.size()); }
  world::TruthState query(world::TargetId i, Time tu) const override {
    const FakeTarget& f = find(i);
    world::TruthState s{};
    s.t_us = tu;
    s.target_id = i;
    s.cls = f.cls;
    s.alive = tu >= f.life.t_spawn_us && tu < f.life.t_stop_us;
    s.rcs_mean_m2 = 1.0;
    return s;
  }
  world::TruthStateEnu query_enu(world::TargetId i, Time tu) const override {
    const FakeTarget& f = find(i);
    const Time tq = tu < f.life.t_stop_us ? tu : f.life.t_stop_us;   // frozen state at and after t_stop
    return world::TruthStateEnu{tu, i, f.cls, tu >= f.life.t_spawn_us && tu < f.life.t_stop_us, f.p(tq), f.v(tq),
                                f.a(tq), 1.0};
  }
  world::Lifetime lifetime(world::TargetId i) const override { return find(i).life; }
  std::optional<world::CueEvent> cue(world::TargetId) const override { return std::nullopt; }
  std::span<const world::TargetId> target_ids() const {   // the member the world package adds
    ids_.clear();
    for (const FakeTarget& f : t) ids_.push_back(f.id);
    return ids_;
  }

 private:
  const FakeTarget& find(world::TargetId i) const {
    for (const FakeTarget& f : t)
      if (f.id == i) return f;
    return t.front();
  }
  mutable std::vector<world::TargetId> ids_;
};

class FakePredict final : public core::IPredictService {
 public:
  std::function<std::optional<Vec<6>>(TrackId, Time)> x;
  std::function<std::optional<Vec<3>>(TrackId, Time)> a = [](TrackId, Time) {
    return std::optional<Vec<3>>(Vec<3>{{0.0, 0.0, 0.0}});
  };
  mutable std::int64_t n_predict = 0;
  std::optional<PredictResult> predict(TrackId c, Time t) const override {
    ++n_predict;
    const std::optional<Vec<6>> v = x(c, t);
    if (!v) return std::nullopt;
    PredictResult r{};
    r.status = PlanStatus::OK;
    r.x_pred = *v;
    for (int i = 0; i < 6; ++i) r.p_pred.m[i][i] = 1.0;
    r.n_modes = 1;
    return r;
  }
  std::optional<Vec<3>> accel(TrackId c, Time t) const override { return a(c, t); }
};

using StoredCell = std::variant<std::monostate, std::int64_t, std::uint64_t, double, bool, std::string>;
using StoredRow = std::vector<StoredCell>;

inline StoredRow store(std::span<const core::Cell> cells) {
  StoredRow r;
  for (const core::Cell& c : cells) {
    std::visit(
        [&](const auto& v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, std::string_view>) r.emplace_back(std::string(v));
          else r.emplace_back(v);
        },
        c);
  }
  return r;
}

struct StoredPart {
  core::FileId file;
  core::RowKey key;
  std::uint16_t first_col;
  StoredRow cells;
};
struct StoredWarn {
  std::string w_class;
  Time t_us;
  StoredRow args;
};

class RecordingBus final : public core::IRecordSink {
 public:
  std::map<core::FileId, std::vector<StoredRow>> rows;
  std::vector<StoredPart> parts;
  std::vector<StoredWarn> warns;
  std::map<core::StreamId, std::int64_t> n_hash;
  void hash_record(core::StreamId s, std::span<const std::byte>) override { ++n_hash[s]; }
  void row(core::FileId f, const core::RowView& r) override { rows[f].push_back(store(r.cells)); }
  void row_part(core::FileId f, const core::RowKey& k, const core::RowPart& p) override {
    parts.push_back(StoredPart{f, k, p.first_col, store(p.cells)});
  }
  void row_close(core::FileId, const core::RowKey&) override {}
  void warn(std::string_view w, Time t, const core::RowView& args) override {
    warns.push_back(StoredWarn{std::string(w), t, store(args.cells)});
  }
  std::int64_t warn_count(std::string_view w) const {
    std::int64_t n = 0;
    for (const StoredWarn& x : warns)
      if (x.w_class == w) ++n;
    return n;
  }
};

inline bool missing(const StoredCell& c) { return std::holds_alternative<std::monostate>(c); }
inline std::int64_t i64(const StoredCell& c) { return std::get<std::int64_t>(c); }
inline double f64(const StoredCell& c) { return std::get<double>(c); }
inline std::string str(const StoredCell& c) {
  return std::holds_alternative<std::string>(c) ? std::get<std::string>(c) : std::string();
}

}  // namespace evt
