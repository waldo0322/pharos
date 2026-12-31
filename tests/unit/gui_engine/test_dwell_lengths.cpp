// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/test_dwell_lengths.cpp: the display of runs whose looks have dwells of different lengths
// (MDL-RAD-DWELL-v1, BY-RANGE), on the real engine: the antenna time of every waiting and running look in the live
// snapshots and in the replay of the run folder, looks that never start, the replay of a run that stops inside a look,
// the beam timeline and the queue of a run whose policy moves waiting jobs, the window of such a run that stopped early
// compared with its replay, and the run constants that the maps use.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "app/gui_observer.hpp"
#include "app/run.hpp"
#include "app/run_launcher.hpp"
#include "app/shared_data.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/gantt/gantt_frame.hpp"
#include "gui/panels/gantt/gantt_index.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/resources/resources_model.hpp"
#include "gui/replay/open_checks.hpp"
#include "gui/replay/replay_index.hpp"
#include "gui/replay/replay_service.hpp"
#include "unit/app/app_test_util.hpp"
#include "unit/gui_engine/engine_test_util.hpp"
#include "unit/gui_engine/run_static_compare.hpp"

extern const sim::plugin::detail::Registration sim_reg_edf;   // src/plugins/edf/edf.cpp

namespace {

namespace app = sim::app;
namespace fs = std::filesystem;
namespace gui = sim::gui;
namespace gantt = sim::gui::gantt;
namespace pl = sim::plugin;
using Catch::Matchers::WithinRel;
using sim::Time;

// Aircraft at about 95 km, 160 km and 243 km, whose looks need dwells of 1 ms, 1.5 ms and 2 ms. A look of a confirmed
// track has two dwells after a beam switch of 100 us: 2 100, 3 100 and 4 100 us. One such look every 0.5 s.
const std::map<std::string, Time> kLookTime{{"0", 2'100}, {"1", 3'100}, {"2", 4'100}};   // by truth_target_id
const std::set<Time> kLookTimes{2'100, 3'100, 4'100};

fs::path three_ranges(std::string_view tag, bool moving = false) {
  std::string text = R"([meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TEST-LENGTHS"
title = "Three aircraft whose looks need dwells of 1 ms, 1.5 ms and 2 ms"
purpose = "EXPERIMENT"

[run]
master_seed = 1101
end_us = 3_000_000

[logging]
level = "L3"

[radar]
beam_switch_us = 100

[search]
dwells_per_frame = 100
frame_us = 1_000_000

[track_class.aircraft]
dwells = 2

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [500_000]
k = [2]
)";
  struct Aircraft {
    const char *name, *rcs_m2, *x_m, *y_m;
  };
  std::vector<Aircraft> aircraft{{"a", "10.0", "-30_000.0", "90_000.0"}, {"b", "20.0", "0.0", "160_000.0"},
                                 {"c", "50.0", "60_000.0", "235_000.0"}};
  if (moving) {
    // For the policy MovingEdf. A fourth aircraft flies inward through 130.9 km, inside which the dwells of a look are
    // 1 ms long and outside which they are 1.5 ms long: the window of 1 ms, 135.9 km, less the range margin of 5 km.
    text += "\n[radar_control]\npolicy_may_change = [\"K\"]\n";
    text.insert(text.find("beam_switch_us"), "min_set_interval_us = 300_000\n");
    text.replace(text.find("3_000_000"), 9, "5_000_000");
    aircraft.push_back({"d", "15.0", "0.0", "131_320.0"});
  }
  for (const Aircraft& a : aircraft) {
    text += std::string("\n[[target]]\nname = \"") + a.name + "\"\nlabel = \"" + a.name +
            "\"\nkind = \"AIRCRAFT-SEGMENTS\"\nspawn_us = 0\nrcs_mean_m2 = " + a.rcs_m2 +
            "\ncue_range_rule = \"DECLARED\"\ncue_range_m = 300_000.0\nsegments.x0_m = " + a.x_m +
            "\nsegments.y0_m = " + a.y_m +
            "\nsegments.alt_m = 9000.0\nsegments.speed_mps = 300.0\nsegments.course_deg = 180.0\n";
  }
  const fs::path dir = apptest::out_root() / "scenarios" / fs::path(tag);
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const fs::path file = dir / "scenario.toml";
  std::ofstream(file, std::ios::binary) << text;
  return file;
}

// The antenna time of each look at one time: exec_us of every waiting job; exec_us, end_us and the end of the busy
// beam for the running one.
struct LookTimes {
  std::map<sim::JobId, Time> waiting;
  std::map<sim::JobId, std::array<Time, 3>> running;
  bool operator==(const LookTimes&) const = default;
};

LookTimes look_times(const std::vector<gui::JobRow>& unstarted, const gui::BeamSnapshot& beam) {
  LookTimes x;
  for (const gui::JobRow& j : unstarted) x.waiting.emplace(j.id, j.exec_us);
  if (beam.has_running) {
    const gui::JobRow& j = beam.running.job;
    x.running.emplace(j.id, std::array<Time, 3>{j.exec_us, j.end_us, beam.busy_until_us});
  }
  return x;
}

// What the beam timeline and the queue show at one time. The bars and the markers reach from 0.3 s before that time to
// 1 s after it, the beam times from 20 ms before it to the end of the running look.
struct Shown {
  std::vector<std::array<Time, 3>> bars;               // job, release and deadline of each release-deadline bar
  std::vector<std::array<Time, 2>> clamps;             // job and release of each clamp marker
  std::array<Time, gantt::kKindLanes.size()> beam{};   // by row
  // Of each waiting job: kind, track, state, request, requested release, release, deadline, clamp and dwell length.
  std::map<sim::JobId, std::array<Time, 9>> waiting;
  std::map<sim::JobId, std::array<Time, 2>> counts;    // the number of dwells and the antenna time of the same jobs
  std::set<sim::JobId> finals;                         // the jobs whose number of dwells is marked as the final one
};

Shown shown(const gantt::TimelineIndex& index, const gui::RunStatic& rs, const gui::RecordStores& stores,
            const std::vector<gui::JobRow>& unstarted, const gui::BeamSnapshot& beam, Time t) {
  const gui::GuiParams params;
  gui::Selection all;
  all.tracks = {1, 2, 3, 4, 5, 6, 7, 8};
  gui::ViewModel vm;
  vm.rs = &rs;
  vm.t_disp_us = t;
  vm.unstarted = unstarted;
  vm.beam = &beam;
  vm.stores = &stores;
  vm.selection = &all;
  vm.gui = &params;
  gantt::ViewState view;
  view.rows = gui::GanttRows::TRACK;
  gantt::Frame frame;
  gantt::FrameScratch scratch;
  const gantt::Window w{t - 300'000, t + 1'000'000};
  gantt::build_frame(index, vm, view, w, t, w.t_l, w.t_r, frame, scratch);
  const auto job_of = [&](std::uint32_t ref) {
    const gantt::ItemRef& r = frame.refs[ref];
    return static_cast<Time>(r.source == gantt::ItemRef::Source::LOOK    ? index.looks()[r.index].job
                             : r.source == gantt::ItemRef::Source::QUEUE ? unstarted[r.index].id
                                                                         : beam.running.job.id);
  };
  Shown x;
  for (const gantt::Lane& lane : frame.lanes) {
    for (const gantt::ThinBar& b : lane.thin) x.bars.push_back({job_of(b.ref), b.r, b.d});
    for (const gantt::MarkerItem& m : lane.markers)
      if (m.mark == gui::display::TimelineMark::CLAMP) x.clamps.push_back({job_of(m.ref), m.t});
  }
  std::sort(x.bars.begin(), x.bars.end());
  std::sort(x.clamps.begin(), x.clamps.end());
  x.beam = gantt::interval_totals(index, vm, {t - 20'000, beam.has_running ? std::max(t, beam.busy_until_us) : t}).lanes;
  for (const gui::JobRow& j : unstarted) {
    x.waiting.emplace(j.id, std::array<Time, 9>{static_cast<Time>(j.kind), static_cast<Time>(j.track),
                                                static_cast<Time>(j.state), j.request_us, j.release_req_us, j.release_us,
                                                j.deadline_us, j.clamped, gui::job_dwell_us(j, rs.t_sw_us)});
    x.counts.emplace(j.id, std::array<Time, 2>{j.k, j.exec_us});
    if (j.k_final) x.finals.insert(j.id);
  }
  return x;
}

// The GUI observer, read on the engine's own thread. The wall time of an instant decides how often it publishes: longer
// than the snapshot period, it publishes after every instant. With stop_after the user stops the run before the first
// instant after that time. With stop_in the user stops it within the instant stop_in, right after the look that ends
// there.
class Sampler final : public app::IRunObserver {
 public:
  Sampler(gui::EngineChannels& ch, gtest::JumpClock& clock, std::optional<Time> stop_after = {},
          std::int64_t instant_us = 1'000'000, std::optional<Time> stop_in = {})
      : ch_(ch), clock_(clock), stop_after_(stop_after), instant_us_(instant_us), stop_in_(stop_in) {
    stores_.reset(gui::GuiParams{}, false);
  }

  std::map<Time, LookTimes> times;   // by instant
  std::map<Time, Shown> views;       // the same
  std::optional<Shown> last;         // after the end of the run
  const gui::Snapshot* snapshot = nullptr;   // the last one, valid as long as the channels
  const gui::RecordStores& stores() const { return stores_; }

  void on_run_start(const app::RunStatic& rs) override {
    gui_.on_run_start(rs);
    take();
  }
  sim::core::Control before_instant(Time t, const sim::core::EngineReadView& v) override {
    if (stop_after_ && t > *stop_after_) ch_.commands.send(gui::Command{gui::CommandKind::STOP, 0, gui::StepFilter::ANY});
    return gui_.before_instant(t, v);
  }
  sim::core::Control at_step(sim::core::StepKind k, Time t, std::int64_t i,
                             const sim::core::EngineReadView& v) override {
    if (stop_in_ == t && k == sim::core::StepKind::QUEUE_ITEM &&
        v.last_queue_item_kind() == static_cast<std::uint16_t>(sim::core::EventKind::LOOK_END))
      ch_.commands.send(gui::Command{gui::CommandKind::STOP, 0, gui::StepFilter::ANY});
    return gui_.at_step(k, t, i, v);
  }
  void after_instant(Time t, Time next, const sim::core::EngineReadView& v) override {
    clock_.advance(instant_us_);
    gui_.after_instant(t, next, v);
    if (const gui::Snapshot* s = take()) {
      times.emplace(t, look_times(s->unstarted, s->beam));
      views.emplace(t, view_of(*s, t));
    }
  }
  void on_run_ending(sim::log::RunStatus status, const sim::core::EngineReadView& v) override {
    gui_.on_run_ending(status, v);
    if (const gui::Snapshot* s = take()) last = view_of(*s, s->head.stop ? s->head.t_us : s->head.run_static->t_end_us);
  }
  void on_run_end(const app::RunEnd& e) override { gui_.on_run_end(e); }
  sim::core::IRecordSink* tap() override { return gui_.tap(); }
  std::vector<std::pair<std::string, double>> perf() override { return gui_.perf(); }

 private:
  // A new snapshot, its rows and strings taken and acknowledged as the render thread does; nullptr without one.
  const gui::Snapshot* take() {
    bool fresh = false;
    const gui::Snapshot* s = ch_.snapshots.acquire_latest(&fresh);
    if (!fresh) return nullptr;
    stores_.strings.merge(s->strings);
    for (std::size_t q = 0; q < gui::kRingCount; ++q) {
      stores_.rings[q].merge(s->rings[q]);
      if (s->rings[q].n_rows > 0) ch_.ack[q].store(s->ring_head[q]);
    }
    if (!s->strings.entries.empty()) ch_.ack_str.store(s->strings.entries.back().index);
    snapshot = s;
    return s;
  }
  Shown view_of(const gui::Snapshot& s, Time t) {
    index_.update(stores_, s.head.run_static);
    return shown(index_, *s.head.run_static, stores_, s.unstarted, s.beam, t);
  }

  gui::EngineChannels& ch_;
  gtest::JumpClock& clock_;
  std::optional<Time> stop_after_;
  std::int64_t instant_us_;
  std::optional<Time> stop_in_;
  app::GuiObserver gui_{ch_, app::GuiObserverConfig{0, true}};
  gui::RecordStores stores_;
  gantt::TimelineIndex index_;
};

// ALG-EDF-v1 that also moves waiting jobs: at the end of a TRACK look the waiting job of every other track gets a new
// release, a new deadline and another number of dwells. One release in four is the present time, which the shortest
// interval between the looks of a track may clamp.
class MovingEdf : public pl::IPlugin, public pl::IRevisitPolicy {
 public:
  const pl::PluginMeta& meta() const override { return edf_->meta(); }
  void init(pl::InitContext& ctx, const pl::ParamSet& params) override { edf_->init(ctx, params); }
  pl::IRevisitPolicy* l1() override { return this; }
  void on_track_confirmed(pl::L1Context& ctx, const sim::TrackView& v) override { edf_->l1()->on_track_confirmed(ctx, v); }
  void on_job_discarded(pl::L1Context& ctx, const pl::JobView& job) override { edf_->l1()->on_job_discarded(ctx, job); }
  void on_track_deleted(pl::L1Context& ctx, sim::TrackId id, pl::EndReason reason) override {
    edf_->l1()->on_track_deleted(ctx, id, reason);
  }
  void on_look_complete(pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& job) override {
    edf_->l1()->on_look_complete(ctx, o, job);
    for (const sim::TrackId id : ctx.visible_tracks()) {
      const std::optional<pl::JobView> waiting = ctx.pending_job(id);
      if (id == o.track_id || !waiting) continue;
      const int turn = n_++ % 4;
      pl::PendingUpdate update;
      update.release_us = turn == 0 ? ctx.now() : waiting->release_us + (turn == 1 ? 260'000 : turn == 2 ? -90'000 : 40'000);
      update.deadline_us = *update.release_us + 500'000;
      update.k = static_cast<std::int8_t>(1 + n_ % 3);
      ctx.update_pending(id, update);
    }
  }

 private:
  std::unique_ptr<pl::IPlugin> edf_ = sim_reg_edf.factory();
  int n_ = 0;
};
std::unique_ptr<pl::IPlugin> moving_edf() { return std::make_unique<MovingEdf>(); }
const pl::detail::Registration kMovingEdf{"ALG-EDF-v1", sim_reg_edf.api, &moving_edf,
                                          sim_reg_edf.requires_may_change_of, sim_reg_edf.validate_of};
const pl::detail::Registration* const kMovingTable[] = {&kMovingEdf};

// The same policy with a defect: its completion hook fails at the first look that ends at fail_at_us or later.
Time fail_at_us = 0;
class FailingEdf final : public MovingEdf {
 public:
  void on_look_complete(pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& job) override {
    if (ctx.now() >= fail_at_us) throw std::runtime_error("no rule for this look");
    MovingEdf::on_look_complete(ctx, o, job);
  }
};
std::unique_ptr<pl::IPlugin> failing_edf() { return std::make_unique<FailingEdf>(); }
const pl::detail::Registration kFailingEdf{"ALG-EDF-v1", sim_reg_edf.api, &failing_edf,
                                           sim_reg_edf.requires_may_change_of, sim_reg_edf.validate_of};
const pl::detail::Registration* const kFailingTable[] = {&kFailingEdf};

// A run of the moving scenario that ends early, and what the window holds of it. A snapshot comes about every 80
// instants. The user stops the run before the first instant after stop_after or after the look that ends at stop_in,
// or the policy fails at the end of the first look that ends at fail_at or later. Without these times the run is whole.
struct EarlyRun {
  gtest::JumpClock clock;
  gui::EngineChannels ch{clock};
  Sampler live;
  sim::log::RunStatus status{};
  fs::path dir;

  EarlyRun(std::string_view tag, std::string_view level, std::optional<Time> stop_after, std::optional<Time> fail_at,
           std::optional<Time> stop_in = {})
      : live(ch, clock, stop_after, 200, stop_in) {
    ch.timer_res_us = 1000;
    fail_at_us = fail_at.value_or(0);
    app::SharedData shared(apptest::schema(), apptest::embedded_registry(),
                           fail_at ? std::span(kFailingTable) : std::span(kMovingTable), apptest::repo_root(), "1.0.0");
    shared.exe_sha256 = gtest::shared_data().exe_sha256;
    app::RunSpec spec{};
    spec.mode = app::RunMode::GUI;
    spec.scenario_file = three_ranges(tag, true);
    spec.set_list = {"logging.level=\"" + std::string(level) + "\""};
    spec.out_root = gtest::test_out_root() / fs::path(tag);
    std::error_code ec;
    fs::remove_all(spec.out_root, ec);
    const app::RunResult result = app::run_one(spec, shared, &live);
    status = result.status;
    dir = spec.out_root / fs::path(result.run_id);
  }
};

// The page Resources of a view: the shares of beam time (metrics 36 to 41), the finished looks, whether the requested
// utilization of the whole run is given, and the row and the notes on the waiting jobs.
struct ResourcesPage {
  std::array<double, 6> shares{};
  std::int64_t looks = 0;
  bool requested_utilization = false;
  std::string waiting_name, waiting;
  std::vector<std::string> notes;
  bool has_note(const std::string& text) const { return std::find(notes.begin(), notes.end(), text) != notes.end(); }
};
ResourcesPage resources_page(const gui::ViewModel& vm) {
  const gui::Strings en{};
  gui::resources::ResourcesModel model(gui::resources::MetricsWorker::Mode::INLINE);
  model.update(vm, en, nullptr);
  model.update(vm, en, nullptr);   // takes the calculation
  REQUIRE(model.last());
  ResourcesPage page;
  for (const sim::eval::RtMetric& m : model.last()->all.metrics) {
    if (m.e >= 36 && m.e <= 41) page.shares[m.e - 36] = m.y;
    if (m.e == 42) page.requested_utilization = m.defined;
    if (m.e == 43) CHECK(m.defined == page.requested_utilization);
  }
  for (const sim::eval::RtCount& c : model.last()->all.counts)
    if (c.name == "N_LOOKS") page.looks += c.value;
  const gui::resources::TextTable* counters = model.view().table("engine");
  REQUIRE(counters);
  for (const auto& row : counters->rows) {
    if (row.front().copy != "N_JOBS_UNSERVED") continue;
    page.waiting_name = row.front().text;
    page.waiting = row[1].text;
  }
  page.notes = model.view().notes;
  return page;
}

void open_folder(gui::replay::ReplayIndex& ix, const fs::path& dir) {
  const auto schema = gui::replay::embedded_manifest_schema();
  REQUIRE(schema);
  gui::replay::RunFolder folder;
  const gui::replay::OpenError e = gui::replay::check_run_folder(dir, *schema, folder);
  INFO(e.file << " " << e.detail);
  REQUIRE(e.ok());
  const bool built = ix.build(std::move(folder), nullptr, nullptr, app::replay_run_static(gtest::shared_data()));
  INFO(ix.error());
  REQUIRE(built);
  CHECK(ix.stores().strings.closed());
}

LookTimes replayed(const gui::replay::ReplayIndex& ix, Time t) {
  gui::replay::ReplayTables r;
  ix.tables_at(t, 16, 0, r);
  return look_times(r.unstarted, r.beam);
}

}  // namespace

TEST_CASE("A live session closes its string table at completion, even without an END snapshot", "[gui_engine][live]") {
  for (const bool policy_error : {false, true}) {
    CAPTURE(policy_error);
    fail_at_us = 1'500'000;
    app::SharedData shared(apptest::schema(), apptest::embedded_registry(),
                           policy_error ? std::span(kFailingTable) : std::span(kMovingTable), apptest::repo_root(), "1.0.0");
    shared.exe_sha256 = gtest::shared_data().exe_sha256;
    gtest::GuiRunCase c;
    c.tag = policy_error ? "names_error" : "names_ok";
    app::RunSpec spec{};
    spec.mode = app::RunMode::GUI;
    spec.scenario_file = three_ranges(c.tag, true);
    spec.out_root = gtest::test_out_root() / c.tag;
    c.run_fn = [&](gui::EngineChannels& ch) {
      ch.start_paused = true;
      app::GuiObserver observer(ch, app::GuiObserverConfig{0, true});
      gui::RunOutcome out;
      out.result = app::run_one(spec, shared, &observer);
      return out;
    };
    bool resumed = false;
    c.on_frame = [&](gui::EngineSession& session, const gui::Snapshot* snapshot) {
      if (!snapshot) return true;
      CHECK(snapshot->head.run_state == gui::RunState::PAUSED);
      CHECK_FALSE(session.stores().strings.closed());
      session.send(gui::Command{gui::CommandKind::RESUME, 0, gui::StepFilter::ANY});
      resumed = true;
      return false;
    };
    const auto run = gtest::run_gui(c);
    REQUIRE(resumed);
    REQUIRE(run.outcome.result.status == (policy_error ? sim::log::RunStatus::ABORT_PLUGIN : sim::log::RunStatus::OK));
    REQUIRE(run.last);
    CHECK((run.last->head.boundary == gui::Boundary::END) == !policy_error);
    CHECK(run.stores.strings.closed());
  }
}

TEST_CASE("Looks of three dwell lengths have their own time in the live view and in the replay",
          "[gui_engine][replay][dwell_lengths]") {
  gtest::JumpClock clock;
  gui::EngineChannels ch{clock};
  ch.timer_res_us = 1000;
  Sampler live(ch, clock);
  app::RunSpec spec{};
  spec.mode = app::RunMode::GUI;
  spec.scenario_file = three_ranges("dwell_lengths");
  spec.out_root = gtest::test_out_root() / "dwell_lengths";
  std::error_code ec;
  fs::remove_all(spec.out_root, ec);
  const app::RunResult result = app::run_one(spec, gtest::shared_data(), &live);
  REQUIRE(result.status == sim::log::RunStatus::OK);
  const fs::path dir = spec.out_root / fs::path(result.run_id);
  REQUIRE(live.times.size() > 100);

  // The live view: the time of each TRACK look is that of its target.
  std::map<sim::JobId, Time> expected;
  const apptest::Csv looks = apptest::read_csv(dir / "looks.csv");
  for (std::size_t i = 0; i < looks.rows.size(); ++i) {
    const std::string target(looks.at(i, "truth_target_id"));
    if (looks.at(i, "task_kind") != "TRACK" || target.empty()) continue;
    expected[static_cast<sim::JobId>(*apptest::csv_int(looks.at(i, "job_id")))] = kLookTime.at(target);
  }
  std::set<Time> waited, ran;
  for (const auto& [t, x] : live.times) {
    INFO("t = " << t);
    for (const auto& [job, exec_us] : x.waiting) {
      if (const auto it = expected.find(job); it != expected.end()) {
        CHECK(exec_us == it->second);
        waited.insert(exec_us);
      }
    }
    for (const auto& [job, now] : x.running) {
      CHECK(now[1] == now[2]);   // the beam is busy until the look ends
      if (const auto it = expected.find(job); it != expected.end()) {
        CHECK(now[0] == it->second);
        ran.insert(now[0]);
      }
    }
  }
  CHECK(waited == kLookTimes);
  CHECK(ran == kLookTimes);

  // The replay shows the same times at every instant.
  gui::replay::ReplayIndex ix;
  open_folder(ix, dir);
  std::size_t different = 0;
  std::string where;
  for (const auto& [t, x] : live.times) {
    if (replayed(ix, t) == x) continue;
    if (++different <= 10) where += " " + std::to_string(t);
  }
  INFO("different at" << where);
  CHECK(different == 0);
  // One look per track still waits at the end of the run; it never starts and keeps its own time.
  gui::replay::ReplayTables last;
  ix.tables_at(ix.t_end(), 16, 0, last);
  std::set<Time> unserved;
  for (const gui::JobRow& j : last.unstarted)
    if (j.kind == gui::JobKindCode::TRACK) unserved.insert(j.exec_us);
  CHECK(unserved == kLookTimes);

  // Run constants: the receive windows of dwells of 1 ms and 2 ms (EQ-04-037, a pulse of 93.6 us) and the start of
  // the farthest aircraft, 242.5 km over the ground.
  REQUIRE(ch.run_static != nullptr);
  const gui::RunStatic& rs = *ch.run_static;
  std::string differs;
  for (const std::string& d : gtest::run_static_differences(rs, ix.run_static())) differs += " " + d;
  CHECK(differs == "");
  CHECK(rs.t_d_us == 1000);
  CHECK_THAT(rs.radar.r_max_m, WithinRel(299792458.0 * (1000e-6 - 93.6e-6) / 2.0, 1e-12));
  CHECK_THAT(rs.radar.r_max_long_m, WithinRel(299792458.0 * (2000e-6 - 93.6e-6) / 2.0, 1e-12));
  CHECK(rs.target_range_max_m > 242'000.0);
  CHECK(rs.target_range_max_m < 243'500.0);
}

TEST_CASE("The replay of a run that stops inside a look of 2 ms dwells", "[gui_engine][replay][dwell_lengths]") {
  const fs::path file = three_ranges("dwell_stop");
  const apptest::RunOut whole = apptest::run(apptest::Case{.tag = "dwell_stop_whole", .scenario_file = file});
  REQUIRE(whole.result.status == sim::log::RunStatus::OK);
  const apptest::Csv looks = apptest::read_csv(whole.run_dir / "looks.csv");
  std::int64_t job = 0;
  Time start = 0;
  for (std::size_t i = 0; i < looks.rows.size() && job == 0; ++i) {
    if (looks.at(i, "task_kind") != "TRACK" || looks.at(i, "truth_target_id") != "2") continue;
    job = *apptest::csv_int(looks.at(i, "job_id"));
    start = *apptest::csv_int(looks.at(i, "start_us"));
  }
  REQUIRE(job > 0);

  for (const std::string level : {"L3", "L2"}) {
    INFO(level);
    const apptest::RunOut stopped = apptest::run(apptest::Case{
        .set_list = {"logging.level=\"" + level + "\""},
        .tag = "dwell_stop_" + level,
        .scenario_file = file,
        .before_instant = [start](Time t) {
          return t > start ? sim::core::Control::STOP_USER : sim::core::Control::CONTINUE;
        }});
    REQUIRE(stopped.result.status == sim::log::RunStatus::ABORT_USER);
    gui::replay::ReplayIndex ix;
    open_folder(ix, stopped.run_dir);
    const LookTimes x = replayed(ix, start);
    if (level == "L3") {
      const std::map<sim::JobId, std::array<Time, 3>> look{
          {static_cast<sim::JobId>(job), {4'100, start + 4'100, start + 4'100}}};
      CHECK(x.running == look);
      CHECK(replayed(ix, ix.t_end()).running == look);
    } else {
      CHECK(x.running.empty());   // LOOK_START, the only record of the look, is an L3 event
    }
  }
}

TEST_CASE("The replay shows the timeline and the queue of the live view at every instant",
          "[gui_engine][replay][dwell_lengths]") {
  const auto run = [](std::string_view tag, std::string_view level, std::optional<Time> stop_after) {
    struct Out {
      sim::log::RunStatus status;
      fs::path dir;
      std::map<Time, Shown> views;
      Shown last;
    };
    gtest::JumpClock clock;
    gui::EngineChannels ch{clock};
    ch.timer_res_us = 1000;
    Sampler live(ch, clock, stop_after);
    app::SharedData shared(apptest::schema(), apptest::embedded_registry(), kMovingTable, apptest::repo_root(), "1.0.0");
    shared.exe_sha256 = gtest::shared_data().exe_sha256;
    app::RunSpec spec{};
    spec.mode = app::RunMode::GUI;
    spec.scenario_file = three_ranges(tag, true);
    spec.set_list = {"logging.level=\"" + std::string(level) + "\""};
    spec.out_root = gtest::test_out_root() / fs::path(tag);
    std::error_code ec;
    fs::remove_all(spec.out_root, ec);
    const app::RunResult result = app::run_one(spec, shared, &live);
    REQUIRE(live.last);
    return Out{result.status, spec.out_root / fs::path(result.run_id), std::move(live.views), std::move(*live.last)};
  };
  // Every difference between the live view and the replay. The dwell counts are compared where the events give them:
  // a finished run shows the last count of a job from the start, and the event rows of a job do not hold its count
  // before the release.
  const auto difference = [](const Shown& live, const Shown& replay, const gui::replay::ReplayConditions& c) {
    std::string text;
    if (live.bars != replay.bars) text += " bars";
    if (live.clamps != replay.clamps) text += " clamps";
    if (live.beam != replay.beam) text += " beam";
    if (live.waiting != replay.waiting) text += " queue";
    for (const auto& [job, count] : live.counts) {
      if (std::find(c.job_unequal.begin(), c.job_unequal.end(), job) != c.job_unequal.end()) continue;
      const auto r = replay.counts.find(job);
      if (r == replay.counts.end() || r->second != count) text += " count of " + std::to_string(job);
    }
    return text;
  };
  const auto replayed_view = [](const gui::replay::ReplayIndex& ix, const gantt::TimelineIndex& index, Time t) {
    gui::replay::ReplayTables r;
    ix.tables_at(t, 16, 0, r);
    return shown(index, ix.run_static(), ix.stores(), r.unstarted, r.beam, t);
  };
  const auto compare = [&](const auto& out, const gui::replay::ReplayIndex& ix) {
    gantt::TimelineIndex index;
    index.update(ix.stores(), &ix.run_static());
    std::size_t different = 0;
    std::string where;
    for (const auto& [t, live] : out.views) {
      const std::string d = difference(live, replayed_view(ix, index, t), ix.conditions_at(t));
      if (!d.empty() && ++different <= 10) where += "\nt = " + std::to_string(t) + ":" + d;
    }
    INFO(different << " of " << out.views.size() << " instants differ:" << where);
    CHECK(different == 0);
    const Shown end = replayed_view(ix, index, ix.t_end());
    CHECK(difference(out.last, end, ix.conditions_at(ix.t_end())) == "");
    return end;
  };
  // A recording keeps the final number of dwells of a job, and below L3 only its final reservation. Every job that
  // shows a value of a later revision is marked. With the JOB_UPDATE rows of L3 no other job is.
  const auto final_values = [&](const auto& out, const gui::replay::ReplayIndex& ix, bool l3) {
    std::map<sim::JobId, Time> revised;   // the last JOB_UPDATE row of each job
    const apptest::Csv events = apptest::read_csv(out.dir / "events.csv");
    for (std::size_t i = 0; i < events.rows.size(); ++i)
      if (events.at(i, "event") == "JOB_UPDATE")
        revised[static_cast<sim::JobId>(*apptest::csv_int(events.at(i, "job_id")))] =
            *apptest::csv_int(events.at(i, "t_us"));
    CHECK(revised.empty() == !l3);
    gantt::TimelineIndex index;
    index.update(ix.stores(), &ix.run_static());
    std::size_t later = 0, unmarked = 0, wrong = 0;
    for (const auto& [t, live] : out.views) {
      const Shown replay = replayed_view(ix, index, t);
      for (const auto& [job, reservation] : replay.waiting) {
        const bool marked = replay.finals.contains(job);
        if (live.waiting.at(job) != reservation || live.counts.at(job) != replay.counts.at(job)) {
          ++later;
          unmarked += !marked;
        }
        const auto row = revised.find(job);
        if (l3 && marked != (row != revised.end() && row->second > t)) ++wrong;
      }
    }
    CHECK(later > 100);
    CHECK(unmarked == 0);
    CHECK(wrong == 0);
    CHECK(replayed_view(ix, index, ix.t_end()).finals.empty());
  };

  const auto whole = run("moving", "L3", {});
  REQUIRE(whole.status == sim::log::RunStatus::OK);
  REQUIRE(whole.views.size() > 500);
  // What the policy does while a job waits: it moves the release, changes the length of its dwells and their number,
  // and lets the shortest interval clamp the release.
  std::map<sim::JobId, std::set<Time>> releases, lengths, counts;
  std::set<Time> clamped;
  for (const auto& [t, x] : whole.views) {
    for (const auto& [job, j] : x.waiting) {
      if (j[1] == 0) continue;
      releases[job].insert(j[5]);
      lengths[job].insert(j[8]);
      counts[job].insert(x.counts.at(job)[0]);
    }
    for (const auto& c : x.clamps) clamped.insert(c[0]);
  }
  const auto changed = [](const auto& values) {
    return std::count_if(values.begin(), values.end(), [](const auto& v) { return v.second.size() > 1; });
  };
  CHECK(changed(releases) >= 5);
  CHECK(changed(lengths) >= 1);
  CHECK(changed(counts) >= 5);
  CHECK(clamped.size() >= 3);
  gui::replay::ReplayIndex ix;
  open_folder(ix, whole.dir);
  CHECK(ix.waiting_recorded());
  compare(whole, ix);
  final_values(whole, ix, true);

  // The same run stopped inside a TRACK look of two or more dwells, while jobs of other tracks wait.
  const apptest::Csv looks = apptest::read_csv(whole.dir / "looks.csv");
  Time stop = 0;
  std::int64_t running = 0;
  for (std::size_t i = 0; i < looks.rows.size() && stop == 0; ++i) {
    if (looks.at(i, "task_kind") != "TRACK" || looks.at(i, "job_state") != "DONE") continue;
    const Time start = *apptest::csv_int(looks.at(i, "start_us"));
    if (start < 3'000'000 || *apptest::csv_int(looks.at(i, "k")) < 2) continue;
    stop = start;
    running = *apptest::csv_int(looks.at(i, "job_id"));
  }
  REQUIRE(stop > 0);
  const auto stopped = run("moving_stop", "L3", stop);
  REQUIRE(stopped.status == sim::log::RunStatus::ABORT_USER);
  gui::replay::ReplayIndex cut;
  open_folder(cut, stopped.dir);
  CHECK(cut.waiting_recorded());
  const Shown end = compare(stopped, cut);
  CHECK(end.waiting.size() > 50);
  // The dwell count of a job is known at the stop when its last release came after its last request or update. A
  // search job always has one dwell.
  const apptest::Csv events = apptest::read_csv(stopped.dir / "events.csv");
  std::map<sim::JobId, Time> count;
  for (std::size_t i = 0; i < events.rows.size(); ++i) {
    const auto job = apptest::csv_int(events.at(i, "job_id"));
    const auto name = events.at(i, "event");
    if (!job) continue;
    if (name == "JOB_REQUEST" || name == "JOB_UPDATE") count[static_cast<sim::JobId>(*job)] = 0;
    if (name == "JOB_RELEASE") count[static_cast<sim::JobId>(*job)] = *apptest::csv_int(events.at(i, "i2"));
  }
  std::size_t known = 0, unknown = 0, tracks = 0;
  for (const auto& [job, c] : end.counts) {
    const auto& j = end.waiting.at(job);
    CHECK(c[0] == (j[0] == static_cast<Time>(gui::JobKindCode::SEARCH) ? 1 : count.at(job)));
    CHECK((c[1] > 0) == (c[0] > 0));   // without the count the antenna time is unknown
    (c[0] > 0 ? known : unknown) += 1;
    tracks += j[1] != 0;
  }
  CHECK(known + unknown == end.waiting.size());
  CHECK(unknown > 0);
  CHECK(tracks >= 2);
  gui::replay::ReplayTables at_stop;
  cut.tables_at(cut.t_end(), 16, 0, at_stop);
  REQUIRE(at_stop.beam.has_running);
  CHECK(at_stop.beam.running.job.id == static_cast<sim::JobId>(running));

  // Below L3 no event holds the waiting jobs of a stopped run. A finished run writes them at its end.
  const auto below = run("moving_stop_l2", "L2", stop);
  REQUIRE(below.status == sim::log::RunStatus::ABORT_USER);
  CHECK(below.last.waiting == stopped.last.waiting);
  gui::replay::ReplayIndex l2;
  open_folder(l2, below.dir);
  CHECK_FALSE(l2.waiting_recorded());
  const auto finished = run("moving_l2", "L2", {});
  gui::replay::ReplayIndex l2_whole;
  open_folder(l2_whole, finished.dir);
  CHECK(l2_whole.waiting_recorded());
  final_values(finished, l2_whole, false);
}

TEST_CASE("The window of a run that stopped early shows what its recording shows, and says what is not known",
          "[gui_engine][replay][dwell_lengths]") {
  // The same run in several ways: whole, stopped by its user within a TRACK look or in the instant in which it ends,
  // and stopped by an error of the policy in the hook after that look. The whole run gives the times of every job. Up
  // to a stop they are those of the other runs.
  struct Job {
    sim::JobId id = 0;
    std::string kind;
    Time requested = 0, start = -1, end = -1, left = 0;   // left: finished, discarded, canceled or the end of the run
    std::int64_t dwells = 0, dwell_us = 0;
  };
  std::vector<Job> jobs;
  {
    const EarlyRun whole("early_whole", "L3", {}, {});
    REQUIRE(whole.status == sim::log::RunStatus::OK);
    const apptest::Csv looks = apptest::read_csv(whole.dir / "looks.csv");
    const auto cell = [&looks](std::size_t i, std::string_view column) {
      return apptest::csv_int(looks.at(i, column)).value_or(-1);
    };
    for (std::size_t i = 0; i < looks.rows.size(); ++i)
      jobs.push_back({static_cast<sim::JobId>(cell(i, "job_id")), looks.at(i, "task_kind"), cell(i, "t_req_us"),
                      cell(i, "start_us"), cell(i, "end_us"), cell(i, "t_term_us"), cell(i, "k"), cell(i, "dwell_us")});
  }
  const auto found = std::find_if(jobs.begin(), jobs.end(), [](const Job& j) {
    return j.kind == "TRACK" && j.start >= 3'000'000 && j.dwells >= 2;
  });
  REQUIRE(found != jobs.end());
  const Job last_look = *found;
  const Time second_dwell = last_look.start + 100 + last_look.dwell_us;
  REQUIRE(last_look.end == last_look.start + 100 + last_look.dwells * last_look.dwell_us);

  // What the beam did up to t. A recording can lack one look: `missing`.
  const auto beam = [&jobs](Time t, sim::JobId missing = 0) {
    std::array<Time, 3> busy{};   // TRACK, INIT and CONFIRM, SEARCH
    std::int64_t finished = 0;
    for (const Job& j : jobs) {
      if (j.start < 0 || j.start >= t || j.id == missing) continue;
      busy[j.kind == "TRACK" ? 0 : j.kind == "SEARCH" ? 2 : 1] += std::min(j.end, t) - j.start;
      finished += j.end <= t;
    }
    const auto share = [t](Time x) { return static_cast<double>(x) / static_cast<double>(t); };
    const std::array<double, 6> shares{share(busy[0]), share(busy[1]), share(busy[2]), 0.0, 0.0,
                                       share(t - busy[0] - busy[1] - busy[2])};
    return std::pair{shares, finished};
  };
  // The jobs that waited after the instant t. A failing hook at t leaves those from before t: nothing is requested or
  // started after it.
  const auto waiting = [&jobs](Time t, bool hook_failed) {
    std::vector<sim::JobId> ids;
    const Time done = t - hook_failed;
    for (const Job& j : jobs)
      if (j.requested <= done && (j.start < 0 || j.start > done) && j.left > done) ids.push_back(j.id);
    std::sort(ids.begin(), ids.end());
    return ids;
  };
  const auto ids = [](std::span<const gui::JobRow> rows) {
    std::vector<sim::JobId> x;
    for (const gui::JobRow& j : rows) x.push_back(j.id);
    return x;
  };
  const auto total = [](const gantt::IntervalTotals& x) {
    Time sum = 0;
    for (const Time lane : x.lanes) sum += lane;
    return sum;
  };
  const auto queue_and_bars = [](const gantt::TimelineIndex& index, const gui::ViewModel& vm, Time t) {
    return shown(index, *vm.rs, *vm.stores, {vm.unstarted.begin(), vm.unstarted.end()}, *vm.beam, t);
  };

  for (const bool policy_error : {true, false}) {
    for (const std::string level : {"L2", "L3"}) {
      const std::string tag = std::string(policy_error ? "early_error_" : "early_user_") + level;
      INFO(tag);
      const EarlyRun run(tag, level, policy_error ? std::nullopt : std::optional(second_dwell),
                         policy_error ? std::optional(last_look.end) : std::nullopt);
      REQUIRE(run.status == (policy_error ? sim::log::RunStatus::ABORT_PLUGIN : sim::log::RunStatus::ABORT_USER));
      const Time stop = policy_error ? last_look.end : second_dwell;
      const std::vector<sim::JobId> waited = waiting(stop, policy_error);

      // The window after the run. An error of the policy leaves no snapshot of the end, only an earlier one.
      gui::LiveViewBuilder builder;
      const gui::DisplayState display;
      gui::ViewModel live;
      REQUIRE(run.live.snapshot);
      builder.build(live, run.live.snapshot, run.live.stores(), false, 1, display, gui::GuiState::ABORTED);
      gantt::TimelineIndex live_index;
      live_index.update(*live.stores, live.rs);
      const std::optional<Time> last_update = gui::last_update(live);
      CHECK(last_update.has_value() == policy_error);
      const Time seen = live.t_disp_us;
      if (policy_error) {
        CHECK(last_update == seen);
        CHECK(seen == run.live.snapshot->head.t_us);
        CHECK(seen < stop);
        CHECK(seen > stop - 500'000);
      } else {
        CHECK(seen == stop);
      }
      CHECK(ids(live.unstarted) == waiting(seen, false));
      CHECK((ids(live.unstarted) == waited) == !policy_error);

      // The recording, at the end.
      const gui::Strings en{};
      gui::replay::ReplayService replay(en, app::replay_run_static(gtest::shared_data()));
      const std::u8string folder = run.dir.u8string();
      REQUIRE(replay.open_run(std::string(folder.begin(), folder.end())));
      REQUIRE(replay.wait_ready());
      const auto at = [&replay](Time t) {
        gui::ViewModel vm;
        vm.state = gui::GuiState::REPLAY;
        replay.pause(1);
        replay.seek(t, 1);
        replay.fill(vm, 1);
        REQUIRE(vm.t_disp_us == t);
        return vm;
      };
      CHECK(replay.index()->t_end() == stop);
      gui::ViewModel end = at(stop);
      gantt::TimelineIndex index;
      index.update(*end.stores, end.rs);
      const bool l3 = level == "L3";
      CHECK(end.waiting_recorded == l3);
      if (l3) CHECK(ids(end.unstarted) == waited);

      // The look at the stop runs on for the user and is over for the policy. Below L3 nothing records it.
      REQUIRE(end.beam->has_running == (l3 && !policy_error));
      CHECK((end.beam->state == gui::BeamStateCode::LOOK) == (l3 && !policy_error));
      if (end.beam->has_running) CHECK(end.beam->running.job.id == last_look.id);
      if (!policy_error) {
        REQUIRE(live.beam->has_running);
        CHECK(live.beam->running.job.id == last_look.id);
        CHECK(live.beam->running.job.end_us == last_look.end);
      }
      const auto row = std::find_if(index.looks().begin(), index.looks().end(),
                                    [&](const gantt::LookRec& x) { return x.job == last_look.id; });
      REQUIRE((row != index.looks().end()) == (l3 && policy_error));
      if (row != index.looks().end()) {
        CHECK(row->executed());
        CHECK(row->start == last_look.start);
        CHECK(row->end == last_look.end);
      }

      // Beam time of an interval within that look, and of one before it.
      const gantt::Window in_look{last_look.start, stop};
      const gantt::Window before{last_look.start - 50'000, last_look.start - 40'000};
      const gantt::IntervalTotals recorded = gantt::interval_totals(index, end, in_look);
      CHECK(total(recorded) == (l3 ? stop - last_look.start : 0));
      CHECK(recorded.idle == (l3 ? std::optional<Time>(0) : std::nullopt));
      CHECK(recorded.beyond_record == !l3);
      const gantt::IntervalTotals earlier = gantt::interval_totals(index, end, before);
      REQUIRE(earlier.idle);
      CHECK(total(earlier) + *earlier.idle == 10'000);
      CHECK_FALSE(earlier.beyond_record);
      const gantt::IntervalTotals seen_live = gantt::interval_totals(live_index, live, in_look);
      CHECK(seen_live.idle == (policy_error ? std::nullopt : std::optional<Time>(0)));
      CHECK_FALSE(seen_live.beyond_record);
      if (!policy_error) {
        CHECK(total(seen_live) == stop - last_look.start);
        const gantt::IntervalTotals same = gantt::interval_totals(live_index, live, before);
        CHECK(same.lanes == earlier.lanes);
        CHECK(same.idle == earlier.idle);
      }

      // Resources: beam time up to the end, the look at the stop as far as it is known, and the finished looks.
      const ResourcesPage live_page = resources_page(live);
      const auto [live_shares, live_looks] = beam(seen);
      CHECK(live_page.shares == live_shares);
      CHECK(live_page.looks == live_looks);
      const ResourcesPage page = resources_page(end);
      const auto [shares, finished] = beam(stop, l3 ? 0 : last_look.id);
      CHECK(page.shares == shares);
      CHECK(page.looks == finished);
      if (l3 && !policy_error) CHECK(page.shares == live_page.shares);

      // The live page names the time of its number of waiting jobs, unless the run gave a snapshot of its end.
      const std::string time = gui::time_readout(seen);
      CHECK(live_page.waiting == std::to_string(live.unstarted.size()));
      CHECK(live_page.waiting_name == (policy_error ? "Jobs waiting at " + time : "Jobs waiting at end"));
      const std::string update_note =
          "The values here are those at " + time + ", the last update before the run ended.";
      CHECK(live_page.has_note(update_note) == policy_error);
      CHECK_FALSE(page.has_note(update_note));
      const std::string waiting_note =
          "Jobs that still waited or ran when the run stopped are not recorded at Recording level " + level +
          ". The values here leave them out, so the time of the last look counts as idle.";
      CHECK_FALSE(live_page.has_note(waiting_note));
      CHECK(page.has_note(waiting_note) == !l3);
      CHECK(page.waiting_name == "Jobs waiting at end");
      CHECK(page.waiting == (l3 ? std::to_string(waited.size()) : "Not recorded"));
      CHECK(live_page.requested_utilization);
      if (!l3) CHECK_FALSE(page.requested_utilization);

      // At the time of the last snapshot the replay shows what the window showed. Below L3 it lacks the jobs that
      // waited at the stop.
      const gui::ViewModel then = at(seen);
      const Shown window = queue_and_bars(live_index, live, seen);
      const Shown again = queue_and_bars(index, then, seen);
      if (l3) {
        CHECK(again.waiting == window.waiting);
        CHECK(again.bars == window.bars);
        CHECK(again.clamps == window.clamps);
        CHECK(again.beam == window.beam);
      } else {
        for (const auto& [job, reservation] : again.waiting) CHECK(window.waiting.contains(job));
        CHECK(again.waiting.size() < window.waiting.size());
        if (policy_error) CHECK(again.beam == window.beam);
      }
    }
  }

  // The user stops the run right after the end of that look, within the instant. The window shows the instant before
  // and has no row of the look. It does not call the time idle, like a recording below L3.
  for (const std::string level : {"L2", "L3"}) {
    INFO(level);
    const EarlyRun run("early_instant_" + level, level, {}, {}, last_look.end);
    REQUIRE(run.status == sim::log::RunStatus::ABORT_USER);
    gui::LiveViewBuilder builder;
    const gui::DisplayState display;
    gui::ViewModel live;
    REQUIRE(run.live.snapshot);
    builder.build(live, run.live.snapshot, run.live.stores(), false, 1, display, gui::GuiState::ABORTED);
    REQUIRE_FALSE(live.beam->has_running);
    gantt::TimelineIndex live_index;
    live_index.update(*live.stores, live.rs);
    const gantt::Window in_look{last_look.start, live.t_disp_us};
    REQUIRE(in_look.span() > 0);
    REQUIRE(in_look.t_r < last_look.end);
    const gantt::IntervalTotals seen = gantt::interval_totals(live_index, live, in_look);
    CHECK(total(seen) == 0);
    CHECK_FALSE(seen.idle);
    CHECK(seen.beyond_record);
    const gantt::Window before{last_look.start - 50'000, last_look.start - 40'000};
    CHECK(gantt::interval_totals(live_index, live, before).idle);

    const gui::Strings en{};
    gui::replay::ReplayService replay(en, app::replay_run_static(gtest::shared_data()));
    const std::u8string folder = run.dir.u8string();
    REQUIRE(replay.open_run(std::string(folder.begin(), folder.end())));
    REQUIRE(replay.wait_ready());
    CHECK(replay.index()->t_end() == last_look.end);
    gui::ViewModel end;
    end.state = gui::GuiState::REPLAY;
    replay.pause(1);
    replay.seek(last_look.end, 1);
    replay.fill(end, 1);
    gantt::TimelineIndex index;
    index.update(*end.stores, end.rs);
    const gantt::IntervalTotals recorded = gantt::interval_totals(index, end, in_look);
    CHECK(total(recorded) == (level == "L3" ? in_look.span() : 0));
    CHECK(recorded.idle == (level == "L3" ? std::optional<Time>(0) : std::nullopt));
  }
}
