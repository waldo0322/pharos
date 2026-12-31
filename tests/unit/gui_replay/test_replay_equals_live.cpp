// SPDX-License-Identifier: MIT
// REQ-GUI-019 / TST-GUI-013 (CH13 13.2.15): the replay view model equals the live view model of the same run in the
// fields of the 13.2.15 table, at every time where the table's condition holds; fields whose condition fails are
// excluded and counted. The run is the twin source (twin_run.hpp): it publishes live snapshots through ObserverCore
// and EngineSession on a real engine thread and writes its L3 run folder through the log unit's writers.
//
// TST-GUI-013 runs SCN-OVERLOAD-DEMO through the GUI script (DUMP_VIEW at 50 random times, then
// SEEK in replay). To switch this test to a real run, replace run_twin by the run assembler's run_one at L3 with the
// GuiObserver and tracker.assoc.opportunistic = OFF; the rest (live dumps from LiveViewBuilder, ReplayService, the
// comparison) stays as it is.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#include "gui/model/engine_session.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/replay/replay_service.hpp"
#include "gui/replay/view_dump.hpp"
#include "replay_test_util.hpp"
#include "twin_run.hpp"

using namespace sim::gui;
using namespace sim::gui::replay;
using namespace replay_test;
using sim::Time;

namespace {

// Advance to the next pacing deadline only after the live reader has taken the
// previous publication, so a busy machine cannot starve the comparison of samples.
class SampleClock final : public IWallClock {
 public:
  const TripleBuffer<Snapshot>* snapshots = nullptr;  // used only on the engine thread

  std::int64_t now_us() const override { return time_.load(); }
  void wait_pacing_until_us(std::condition_variable& cv, std::unique_lock<std::mutex>& lock,
                            std::int64_t until) override {
    if (snapshots->unread()) {
      cv.wait_for(lock, std::chrono::milliseconds(1));
    } else {
      time_.store(until);
    }
  }
  void wait_real_for_us(std::condition_variable& cv, std::unique_lock<std::mutex>& lock,
                        std::int64_t duration) override {
    cv.wait_for(lock, std::chrono::microseconds(duration));
  }

 private:
  std::atomic<std::int64_t> time_{0};
};

// Antenna times that a dump does not hold: of each waiting job, of each dwell on the maps, and of the running look with
// its end and the time until which the beam is busy.
struct LookTimes {
  std::vector<Time> waiting;
  std::vector<Time> dwells;
  Time running = 0, end = 0, busy_until = 0;
};

struct LiveSample {
  ViewDump dump;
  std::vector<InitPhase> phases;  // init_phase per track (not a dump member; checked as well)
  LookTimes times;
};

struct Tally {
  std::uint64_t compared = 0;
  std::uint64_t excluded = 0;
  std::uint64_t mismatched = 0;
  std::ostringstream log;
  void field(bool equal, const char* what, Time t, std::uint64_t id) {
    ++compared;
    if (!equal) {
      ++mismatched;
      if (mismatched <= 20) log << "t=" << t << " " << what << " id=" << id << "\n";
    }
  }
};

bool same_array(const auto& a, const auto& b) {
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (!same_real(a[i], b[i])) return false;
  }
  return true;
}

void compare_dumps(const LiveSample& live, const ViewDump& rep, const std::vector<InitPhase>& rep_phases,
             const LookTimes& rep_times, const ReplayConditions& c, Tally& tl) {
  const ViewDump& l = live.dump;
  const Time t = l.t_disp_us;
  // tracks: the set and the status always; the posterior under its condition; p_exist, misses, P_D always
  tl.field(l.tracks.size() == rep.tracks.size(), "track count", t, l.tracks.size());
  for (std::size_t i = 0; i < std::min(l.tracks.size(), rep.tracks.size()); ++i) {
    const DumpTrack& a = l.tracks[i];
    const DumpTrack& b = rep.tracks[i];
    tl.field(a.id == b.id, "track id", t, a.id);
    tl.field(a.status == b.status, "track status", t, a.id);
    tl.field(live.phases[i] == rep_phases[i], "track init_phase", t, a.id);
    if (std::find(c.posterior_unequal.begin(), c.posterior_unequal.end(), a.id) == c.posterior_unequal.end()) {
      tl.field(same_array(a.x_upd, b.x_upd), "x_upd", t, a.id);
      tl.field(same_array(a.p_upd, b.p_upd), "p_upd", t, a.id);
    } else {
      tl.excluded += 2;
    }
    tl.field(same_real(a.p_exist, b.p_exist), "p_exist", t, a.id);
    tl.field(a.cons_miss == b.cons_miss, "cons_miss", t, a.id);
    tl.field(same_real(a.pd_hat, b.pd_hat), "pd_hat", t, a.id);
  }
  // jobs: the set always; r, d, k, state under the JOB_UPDATE condition
  tl.field(l.jobs.size() == rep.jobs.size(), "job count", t, l.jobs.size());
  for (std::size_t i = 0; i < std::min(l.jobs.size(), rep.jobs.size()); ++i) {
    const DumpJob& a = l.jobs[i];
    const DumpJob& b = rep.jobs[i];
    tl.field(a.id == b.id, "job id", t, a.id);
    if (std::find(c.job_unequal.begin(), c.job_unequal.end(), a.id) == c.job_unequal.end()) {
      tl.field(a.r_us == b.r_us && a.d_us == b.d_us && a.k == b.k && a.state == b.state, "job values", t, a.id);
      tl.field(live.times.waiting[i] == rep_times.waiting[i], "time of a waiting look", t, a.id);
    } else {
      ++tl.excluded;
    }
  }
  tl.field(l.beam.state == rep.beam.state, "beam state", t, 0);
  tl.field(l.beam.running_job_id == rep.beam.running_job_id, "beam running job", t, 0);
  tl.field(live.times.running == rep_times.running && live.times.end == rep_times.end &&
               live.times.busy_until == rep_times.busy_until,
           "time of the running look", t, 0);
  if (c.wedges_equal) {
    tl.field(l.wedges.size() == rep.wedges.size(), "wedge count", t, l.wedges.size());
    for (std::size_t i = 0; i < std::min(l.wedges.size(), rep.wedges.size()); ++i) {
      const DumpWedge& a = l.wedges[i];
      const DumpWedge& b = rep.wedges[i];
      tl.field(a.t_us == b.t_us && same_real(a.r_hat_m, b.r_hat_m) && same_real(a.b_hat_rad, b.b_hat_rad) &&
                   same_real(a.e_hat_rad, b.e_hat_rad),
               "wedge", t, static_cast<std::uint64_t>(a.t_us));
      tl.field(live.times.dwells[i] > 0 && live.times.dwells[i] == rep_times.dwells[i], "length of a dwell", t,
               static_cast<std::uint64_t>(a.t_us));
    }
  } else {
    tl.excluded += l.wedges.size();
  }
  if (c.truth_equal) {
    tl.field(l.truth.size() == rep.truth.size(), "truth count", t, l.truth.size());
    for (std::size_t i = 0; i < std::min(l.truth.size(), rep.truth.size()); ++i) {
      const DumpTruth& a = l.truth[i];
      const DumpTruth& b = rep.truth[i];
      tl.field(a.target_id == b.target_id && a.t_us == b.t_us && same_array(a.p, b.p), "truth", t,
               static_cast<std::uint64_t>(a.target_id));
    }
  } else {
    tl.excluded += l.truth.size();
  }
}

std::vector<InitPhase> phases_of(const ViewModel& vm) {
  std::vector<InitPhase> p;
  for (const TrackRow& r : vm.tracks) p.push_back(r.init_phase);
  return p;
}

LookTimes look_times_of(const ViewModel& vm) {
  LookTimes x;
  for (const JobRow& j : vm.unstarted) x.waiting.push_back(j.exec_us);
  for (const Wedge& w : vm.wedges) x.dwells.push_back(w.dwell_us);
  if (vm.beam != nullptr && vm.beam->has_running) {
    x.running = vm.beam->running.job.exec_us;
    x.end = vm.beam->running.job.end_us;
    x.busy_until = vm.beam->busy_until_us;
  }
  return x;
}

}  // namespace

TEST_CASE("REQ-GUI-019 / TST-GUI-013: replay equals live at 50 random times of one run (twin source, L3)",
          "[gui_replay][REQ-GUI-019]") {
  TwinConfig cfg;
  SECTION("one dwell length") {}
  SECTION("dwell lengths by range") { cfg.dwell_by_range = true; }
  cfg.folder = fresh_dir(cfg.dwell_by_range ? "twin_by_range" : "twin") / "SCN-TWIN" / "s20261111-r00003";
  GuiParams& g = cfg.gui;
  g.dwell_ring_size = g.dwell_truth_ring_size = g.look_ring_size = g.det_ring_size = 16384;
  g.event_ring_size = g.eval_ring_size = g.truth_ring_size = 16384;
  g.snapshot_period_us = 5'000;
  cfg.observer.speed_pm = 5'000;  // x5: one publication per 25 ms of simulation time

  SampleClock clock;
  EngineSession session(clock);
  session.start([&clock, cfg](EngineChannels& ch) {
    clock.snapshots = &ch.snapshots;
    return run_twin(ch, cfg);
  }, cfg.gui, true);
  DisplayState ds;
  ds.gui = cfg.gui;
  ds.truth_shown = true;
  LiveViewBuilder builder;
  ViewModel vm;
  std::vector<LiveSample> samples;
  std::optional<LiveSample> end_sample;
  std::uint64_t last_seq = 0;
  bool done = false;
  const std::int64_t w_begin = clock.now_us();
  for (std::int64_t frame = 0; frame < 2'000'000'000 && !done; ++frame) {
    std::vector<SystemEvent> ev;
    done = session.poll_snapshot(ev);
    const Snapshot* sn = session.snapshot();
    if (sn != nullptr && sn->head.seq != last_seq) {
      last_seq = sn->head.seq;
      builder.build(vm, sn, session.stores(), false, clock.now_us(), ds, GuiState::RUNNING);
      if (sn->head.boundary == Boundary::INSTANT && vm.t_disp_us >= 0) {
        samples.push_back({dump_view(vm), phases_of(vm), look_times_of(vm)});
      }
      if (sn->head.boundary == Boundary::END) end_sample = LiveSample{dump_view(vm), phases_of(vm), look_times_of(vm)};
    }
    if (done) {
      ev.clear();
      session.poll_done(GuiState::RUNNING, ev);
    } else {
      std::this_thread::yield();  // poll without sleeping: a sleep can last a scheduler tick on a loaded machine
    }
  }
  REQUIRE(done);
  REQUIRE(session.outcome() != nullptr);
  REQUIRE(session.outcome()->result.status == RunStatus::OK);
  REQUIRE(session.stores().missed_total() == 0);  // REQ-GUI-027: nothing lost, so the live LOOK store is complete
  REQUIRE(session.checksum_errors() == 0);
  INFO("snapshots taken: " << samples.size() << " INSTANT, last seq " << last_seq << ", consumed "
                             << session.consumed() << ", wall " << clock.now_us() - w_begin << " us");
  REQUIRE(samples.size() >= 50);
  REQUIRE(end_sample.has_value());

  // 50 random dump times (fixed seed), in time order.
  std::vector<LiveSample> chosen;
  std::sample(samples.begin(), samples.end(), std::back_inserter(chosen), 50, std::mt19937_64(20261111));
  REQUIRE(chosen.size() == 50);

  Strings strings{};
  ReplayService replay(strings);
  REQUIRE(replay.open_run(utf8(cfg.folder)));
  REQUIRE(replay.wait_ready());
  const ReplayIndex& ix = *replay.index();
  Tally tl;
  std::int64_t w = 1'000'000;
  std::uint64_t tracks_seen = 0, acquire_seen = 0, jobs_seen = 0, stop_seen = 0, block_seen = 0;
  for (const LiveSample& s : chosen) {
    replay.seek(s.dump.t_disp_us, ++w);  // the script command SEEK (13.3b.9)
    ViewModel rv;
    rv.state = GuiState::REPLAY;
    rv.gui = &ds.gui;
    rv.truth_shown = true;
    replay.fill(rv, w);
    REQUIRE(rv.t_disp_us == s.dump.t_disp_us);
    compare_dumps(s, dump_view(rv), phases_of(rv), look_times_of(rv), ix.conditions_at(rv.t_disp_us), tl);
    tracks_seen += s.dump.tracks.size();
    jobs_seen += s.dump.jobs.size();
    for (const InitPhase p : s.phases) acquire_seen += p == InitPhase::ACQUIRE ? 1 : 0;
    stop_seen += s.dump.beam.state == BeamStateCode::OVERHEAD ? 1 : 0;
    block_seen += s.dump.beam.state == BeamStateCode::RESERVED ? 1 : 0;
  }
  INFO(tl.log.str());
  CHECK(tl.mismatched == 0);
  CHECK(tl.compared > 1000);
  CHECK(tracks_seen > 50);
  CHECK(jobs_seen > 20);
  WARN("TST-GUI-013 on the twin run: " << tl.compared << " fields compared, " << tl.excluded
                                       << " excluded by the 13.2.15 conditions, " << tl.mismatched << " different; "
                                       << acquire_seen << " ACQUIRE tracks, " << stop_seen << " stop and " << block_seen
                                       << " block samples among the 50 times");

  // Beyond the 50 times of TST-GUI-013: every INSTANT snapshot the render thread took.
  Tally all;
  std::uint64_t all_acquire = 0, all_stop = 0, all_block = 0;
  std::set<Time> lengths;  // dwells of the waiting jobs
  for (const LiveSample& s : samples) {
    replay.seek(s.dump.t_disp_us, ++w);
    ViewModel rv;
    rv.state = GuiState::REPLAY;
    rv.gui = &ds.gui;
    rv.truth_shown = true;
    replay.fill(rv, w);
    compare_dumps(s, dump_view(rv), phases_of(rv), look_times_of(rv), ix.conditions_at(rv.t_disp_us), all);
    for (std::size_t i = 0; i < s.dump.jobs.size(); ++i) lengths.insert(s.times.waiting[i] / s.dump.jobs[i].k);
    for (const InitPhase p : s.phases) all_acquire += p == InitPhase::ACQUIRE ? 1 : 0;
    all_stop += s.dump.beam.state == BeamStateCode::OVERHEAD ? 1 : 0;
    all_block += s.dump.beam.state == BeamStateCode::RESERVED ? 1 : 0;
  }
  INFO(all.log.str());
  CHECK(all.mismatched == 0);
  CHECK(lengths == (cfg.dwell_by_range ? std::set<Time>{1000, 2000, 3000} : std::set<Time>{1000}));
  WARN("all " << samples.size() << " snapshots: " << all.compared << " fields compared, " << all.excluded << " excluded, "
              << all.mismatched << " different; " << all_acquire << " ACQUIRE tracks, " << all_stop << " stop and "
              << all_block << " block samples");

  // The END snapshot: its tables are the state after the SCENARIO_END handler (head t_us is the last instant before
  // T_end, see the report); the replay at T_end gives the same tables.
  replay.seek(ix.t_end(), ++w);
  ViewModel rv;
  rv.state = GuiState::REPLAY;
  rv.gui = &ds.gui;
  rv.truth_shown = true;
  replay.fill(rv, w);
  Tally te;
  LiveSample end = *end_sample;
  end.dump.t_disp_us = ix.t_end();
  compare_dumps(end, dump_view(rv), phases_of(rv), look_times_of(rv), ix.conditions_at(ix.t_end()), te);
  INFO(te.log.str());
  CHECK(te.mismatched == 0);
  CHECK(end.dump.tracks.empty());
  CHECK_FALSE(end.dump.truth.empty());
}

// The live-builder defect the comparison above found (fixed in src/gui/model/view_model.cpp): 13.2.5 / 13.2.15, the
// wedge list is the last GuiParams::ppi_wedge_count dwells by start, including the started dwells of the running look. With
// two finished dwells in the store and one started dwell, N_w = 16 gives 3 wedges.
TEST_CASE("gui_shell LiveViewBuilder: the wedge list keeps the last N_w dwells while the store is short",
          "[gui_replay]") {
  RunStatic rs;
  rs.t_end_us = 1'000'000;
  Snapshot snap;
  snap.head.seq = 1;
  snap.head.boundary = Boundary::INSTANT;
  snap.head.t_us = 3'000;
  snap.head.speed_pm = 0;
  snap.head.run_static = &rs;
  snap.beam.has_running = true;
  snap.beam.running.dwells = {DwellAim{3'000, 70'000.0, 0.1, 0.02}};
  RecordStores stores;
  stores.reset(GuiParams{}, false);
  for (std::uint64_t i = 0; i < 2; ++i) {
    std::array<Cell, 22> row{};
    for (std::size_t c = 0; c < row.size(); ++c) row[c] = empty_cell_for(kRingColumnTypes[ring_index(Ring::DWELL)][c]);
    row[kDwellColStart] = cell_int(static_cast<std::int64_t>(i) * 1000);
    row[kDwellColBHat] = cell_float(0.0);
    row[kDwellColEHat] = cell_float(0.0);
    row[kDwellColRHat] = cell_float(60'000.0);
    stores[Ring::DWELL].append(i + 1, row.data());
  }
  DisplayState ds;
  ds.gui.ppi_wedge_count = 16;
  LiveViewBuilder b;
  ViewModel vm;
  b.build(vm, &snap, stores, false, 0, ds, GuiState::RUNNING);
  CHECK(vm.wedges.size() == 3);
}
