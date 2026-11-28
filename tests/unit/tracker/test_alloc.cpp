// SPDX-License-Identifier: MIT
// CH02 REQ-ARC-005 for the tracker's look processing: after a warm-up of more than 100 looks, on_look_end of a hit
// look, a miss look, a look with an opportunistic update and a BLAIR-OR k = 3 look with three updates, on_tm_tick
// and the planning queries make no heap allocation; through TrackManager with the default sink and through
// TrackManagement with interface doubles that keep nothing, under each gate form of MDL-TRK-GATE-v1 and each
// acquisition setting (the default 8 fixes within 12 looks of CH07 7.7.4, and 2 within 4). The global operator new of
// this program counts.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "control/trackmgmt/track_management.hpp"
#include "control/trackmgmt/track_manager.hpp"
#include "tracker_test_util.hpp"

namespace {
long g_allocs = 0;
bool g_count = false;
}  // namespace

void* operator new(std::size_t n) {
  if (g_count) ++g_allocs;
  void* p = std::malloc(n == 0 ? 1 : n);
  if (p == nullptr) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace sim;
using namespace sim::control;

namespace {

template <class F>
long allocations(F&& f) {
  g_allocs = 0;
  g_count = true;
  f();
  g_count = false;
  return g_allocs;
}

ClassId aircraft() {
  ClassId c{};
  std::memcpy(c.name, "aircraft", 9);
  return c;
}

Vec<3> pos_a(Time t) { return Vec<3>{{250.0 * to_seconds(t), 80000.0, 5000.0}}; }
Vec<3> pos_b(Time t) { return Vec<3>{{40000.0 - 150.0 * to_seconds(t), 60000.0 + 100.0 * to_seconds(t), 4000.0}}; }

core::Detection make_det(const geo::Site& site, const Vec<3>& p, Time t, DetectionId id, int bin) {
  const geo::Rbe z = geo::enu_to_rbe(site, p);
  core::Detection d{};
  d.id = id;
  d.bin = bin;
  d.k_int = 1;
  d.range_m = z.range_m;
  d.snr_lin = 50.0;
  d.b_rad = z.b_rad;
  d.e_rad = z.e_rad;
  d.sigma_b_rad = 1.5e-3;
  d.sigma_e_rad = 1.5e-3;
  d.sigma_r_m = 90.0 / std::sqrt(12.0);
  d.t_meas_us = t;
  d.angle_src = core::AngleSource::MONOPULSE;
  return d;
}

core::Cue make_cue(const geo::Site& site, const Vec<3>& p, Time t, std::uint32_t id) {
  const geo::Rbe z = geo::enu_to_rbe(site, p);
  core::Cue q{};
  q.cue_id = id;
  q.t_us = t;
  q.range_m = z.range_m;
  q.bearing_rad = z.b_rad;
  q.elevation_rad = z.e_rad;
  q.search_waveform = 8;
  q.class_id = aircraft();
  return q;
}

// The look kinds of the cycle; every one of them runs many times in the warm-up.
enum class Kind { HIT, MISS, OPPORTUNISTIC, THREE_DWELLS };

// Drives two tracks with looks of every kind, reusing one LookReturn as the look slot does (CH02 2.2.2), and returns
// the allocations of the measured calls after the warm-up. M is TrackManager or ITrackManager + ITracker. The two
// tracks take INIT looks in turn, each a hit, until each has n_init fixes (the configured TrackerConfig::n_init); the
// last of them confirms the track (IMMEDIATE), and its TRACK_CONFIRM item follows in the same microsecond.
template <class Manager, class Tracker>
void run_cycle(Manager& tm, const Tracker& tr, const geo::Site& site, std::int64_t n_init, long& worst_look,
               long& worst_tick, long& worst_query) {
  tm.on_cue(make_cue(site, pos_a(1000000), 1000000, 0), 1000000);
  tm.on_cue(make_cue(site, pos_b(1000000), 1000000, 1), 1000000);
  const TrackId a = tm.live_tracks()[0];
  const TrackId b = tm.live_tracks()[1];
  tm.on_track_init(a, 1000000);
  tm.on_track_init(b, 1000000);
  core::LookReturn ret{};
  DetectionId next = 1;
  JobId job = 100;
  const Kind cycle[4] = {Kind::HIT, Kind::OPPORTUNISTIC, Kind::THREE_DWELLS, Kind::MISS};
  const int init_looks = static_cast<int>(2 * n_init);
  worst_look = 0;
  worst_tick = 0;
  worst_query = 0;
  for (int n = 0; n < 200; ++n) {
    const bool init = n < init_looks;
    const TrackId own = (init && n % 2 == 1) ? b : a;
    const Kind kind = init ? Kind::HIT : cycle[n % 4];
    LookExec L{};
    L.job = job++;
    L.kind = init ? plugin::JobKind::INIT : plugin::JobKind::TRACK;
    L.track = own;
    L.t0_us = 1000000 + 250000 * static_cast<Time>(n);
    L.ts_us = L.t0_us + 300;
    L.k = static_cast<std::uint8_t>(kind == Kind::THREE_DWELLS ? 3 : 1);
    L.threshold_lin = -std::log(1e-6);
    L.combine = 1;
    const PosCovResult pc = tr.predict_pos_cov(own, L.ts_us);
    for (int i = 0; i < 5; ++i) {
      L.waveform[i] = static_cast<std::int8_t>(i < L.k ? 8 : 0);
      L.r_hat_m[i] = pc.r_m;
      L.b_hat_rad[i] = pc.b_rad;
      L.e_hat_rad[i] = pc.e_rad;
    }
    ret.clear();
    ret.look_start_us = L.ts_us;
    ret.k = L.k;
    for (int i = 0; i < L.k; ++i) ret.dwells[static_cast<std::size_t>(i)].executed = true;
    if (kind != Kind::MISS) {
      for (int i = 0; i < L.k; ++i) {   // every dwell has its own measurement time: one update per dwell (7.6.5)
        const Time t = L.ts_us + 1000 * static_cast<Time>(i);
        ret.dwells[static_cast<std::size_t>(i)].det.push_back(make_det(site, own == a ? pos_a(t) : pos_b(t), t, next++, 10));
      }
    }
    if (kind == Kind::OPPORTUNISTIC)
      ret.dwells[0].det.push_back(make_det(site, pos_b(L.ts_us), L.ts_us, next++, 30));
    const long nl = allocations([&] { tm.on_look_end(L, ret, L.ts_us + 1000 * L.k); });
    if (n >= 120) worst_look = std::max(worst_look, nl);
    if (init) {
      // The n_init-th fix of the track, and no earlier one, confirms it.
      const bool last_init_look = n >= init_looks - 2;
      REQUIRE(tm.view(own) != nullptr);
      REQUIRE((tm.view(own)->status == TrackStatus::CONFIRMED) == last_init_look);
      if (last_init_look) tm.on_track_confirm(own, L.ts_us + 1000 * L.k);
    }
    if (n >= 120) {
      worst_tick = std::max(worst_tick, allocations([&] { tm.on_tm_tick(L.ts_us + 2000); }));
      worst_query = std::max(worst_query, allocations([&] {
                               (void)tr.predict_state(a, L.ts_us + 100000);
                               (void)tr.predict_pos_cov(a, L.ts_us + 100000);
                               (void)tr.plan_pd(a, 8, 3, L.ts_us + 100000, 1);
                               (void)tr.expected_snr_db(a, 8, 1, L.ts_us + 100000);
                             }));
    }
  }
  REQUIRE(tm.live_tracks().size() == 2);
}

// Interface doubles that keep nothing.
struct NullEvents final : core::IEventSink {
  void enqueue(const core::QueueItem&) override {}
};
struct NullTap final : core::IEvalTap {
  void before_pointing(TrackId, Time, const PredictResult&, const core::DwellAim&) override {}
  void track_record(const core::TrackRecordView&) override {}
  void before_track_removed(TrackId, Time, core::TerminationReason) override {}
  void job_record(const core::JobRecordView&) override {}
  void policy_action(TrackId, Time, core::PolicyAction) override {}
  void stop_record(core::StopKind, Time, Time) override {}
  void reserved_block(std::uint64_t, Time, Time) override {}
  void clamp_record(JobId, Time, Time) override {}
  void decision_record(std::uint16_t, std::uint16_t, Time) override {}
};
struct NullBus final : core::IRecordSink {
  void hash_record(core::StreamId, std::span<const std::byte>) override {}
  void row(core::FileId, const core::RowView&) override {}
  void row_part(core::FileId, const core::RowKey&, const core::RowPart&) override {}
  void row_close(core::FileId, const core::RowKey&) override {}
  void warn(std::string_view, Time, const core::RowView&) override {}
};
struct NullJobs final : IHostJobSink {
  JobId request_host_look(TrackId, plugin::JobKind, Time) override { return 1; }
  void cancel_jobs_of_track(TrackId, Time) override {}
  TrackId running_look_track() const override { return 0; }
};
struct NullHooks final : IHookSink {
  void hook_look_complete(const LookOutcome&, Time) override {}
  void hook_track_deleted(TrackId, EndReason, Time) override {}
  void hook_track_confirmed(const TrackView&, Time) override {}
  void hook_job_discarded(const plugin::JobView&, Time) override {}
};

}  // namespace

// Every form of MDL-TRK-GATE-v1 (the default MODE-UNION first).
constexpr GateForm kForms[3] = {GateForm::MODE_UNION, GateForm::COMBINED, GateForm::COMMON_MAX};

// The acquisition settings: the defaults of TrackerConfig, 8 fixes within 12 looks (CH07 7.7.4), and 2 within 4.
const TrackerConfig kAcquisitions[2] = {TrackerConfig{}, tt::two_look_init()};

TEST_CASE("REQ-ARC-005 no allocation in look processing after the warm-up: TrackManager", "[tracker][alloc]") {
  REQUIRE(kAcquisitions[0].n_init == 8);
  REQUIRE(kAcquisitions[0].init_max_looks == 12);
  for (const TrackerConfig& acq : kAcquisitions) {
    for (const GateForm form : kForms) {
      INFO("acquisition " << acq.n_init << " fixes within " << acq.init_max_looks << " looks, gate form "
                          << static_cast<int>(form));
      const tt::FakeRadar radar;
      TrackerConfig cfg = acq;
      cfg.gate_form = form;
      ClassParams c{};
      c.id = aircraft();
      const std::vector<ClassParams> classes{c};
      TrackManager tm(cfg, radar, classes);   // default sink: records nothing
      long look = -1, tick = -1, query = -1;
      run_cycle(tm, tm, radar.geo().site, cfg.n_init, look, tick, query);
      CHECK(look == 0);
      CHECK(tick == 0);
      CHECK(query == 0);
    }
  }
}

TEST_CASE("REQ-ARC-005 no allocation in look processing after the warm-up: TrackManagement", "[tracker][alloc]") {
  REQUIRE(kAcquisitions[0].n_init == 8);
  REQUIRE(kAcquisitions[0].init_max_looks == 12);
  for (const TrackerConfig& acq : kAcquisitions) {
    for (const GateForm form : kForms) {
      INFO("acquisition " << acq.n_init << " fixes within " << acq.init_max_looks << " looks, gate form "
                          << static_cast<int>(form));
      const tt::FakeRadarView radar;
      TrackerConfig cfg = acq;
      cfg.gate_form = form;
      ClassParams c{};
      c.id = aircraft();
      const std::vector<ClassParams> classes{c};
      NullEvents events;
      NullTap tap;
      NullBus bus;
      NullJobs jobs;
      NullHooks hooks;
      TrackManagement impl(cfg, radar, classes, events, tap, bus);
      impl.connect(jobs, hooks);
      ITrackManager& tm = impl;
      const ITracker& tr = impl;
      long look = -1, tick = -1, query = -1;
      run_cycle(tm, tr, radar.geo().site, cfg.n_init, look, tick, query);
      CHECK(look == 0);
      CHECK(tick == 0);
      CHECK(query == 0);
    }
  }
}
