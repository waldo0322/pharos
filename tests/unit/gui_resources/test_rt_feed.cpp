// SPDX-License-Identifier: MIT
// The CH11 11.8 mapping table on the render side (RtRecordLog, make_request, assemble) and the worker's calculation:
// built from the record stores, the rt_metrics arguments equal what the evaluator receives through IEvalTap, so the
// values are the evaluator's bit for bit (REQ-GUI-015); per class by one call per class (13.2.9).
#include <bit>
#include <cstring>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "gui/panels/resources/metrics_worker.hpp"
#include "gui/panels/resources/rt_feed.hpp"
#include "unit/gui_resources/scene.hpp"

namespace {

using namespace sim::gui::resources;
using sim::Time;
namespace eval = sim::eval;

bool same(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

void check_same_values(const eval::RtValues& got, const eval::RtValues& want) {
  REQUIRE(got.metrics.size() == want.metrics.size());
  for (std::size_t i = 0; i < want.metrics.size(); ++i) {
    const eval::RtMetric& g = got.metrics[i];
    const eval::RtMetric& w = want.metrics[i];
    INFO("metric " << w.e);
    CHECK(g.e == w.e);
    CHECK(g.form == w.form);
    CHECK(same(g.a, w.a));
    CHECK(same(g.b, w.b));
    CHECK(same(g.y, w.y));
    CHECK(g.defined == w.defined);
    REQUIRE(g.samples.size() == w.samples.size());
    for (std::size_t k = 0; k < w.samples.size(); ++k) CHECK(same(g.samples[k], w.samples[k]));
  }
  REQUIRE(got.counts.size() == want.counts.size());
  for (std::size_t i = 0; i < want.counts.size(); ++i) {
    CHECK(got.counts[i].name == want.counts[i].name);
    CHECK(got.counts[i].value == want.counts[i].value);
  }
  REQUIRE(got.side.size() == want.side.size());
  for (std::size_t i = 0; i < want.side.size(); ++i) CHECK(got.side[i].value == want.side[i].value);
  REQUIRE(got.u_nom_steps.size() == want.u_nom_steps.size());
  for (std::size_t i = 0; i < want.u_nom_steps.size(); ++i) {
    CHECK(got.u_nom_steps[i].first == want.u_nom_steps[i].first);
    CHECK(same(got.u_nom_steps[i].second, want.u_nom_steps[i].second));
  }
}

bool same_job(const sim::core::JobRecordView& a, const sim::core::JobRecordView& b) {
  return a.job_id == b.job_id && a.kind == b.kind && a.track_id == b.track_id && a.request_us == b.request_us &&
         a.release_req_us == b.release_req_us && a.release_us == b.release_us &&
         a.deadline_req_us == b.deadline_req_us && a.deadline_us == b.deadline_us && a.start_us == b.start_us &&
         a.end_us == b.end_us && a.k == b.k && std::memcmp(a.waveform, b.waveform, sizeof a.waveform) == 0 &&
         a.state == b.state && a.end_cause == b.end_cause && a.t_state_us == b.t_state_us && a.clamped == b.clamped &&
         a.mode == b.mode;
}

res_test::DemoRun::Options with_l3(bool l3) {
  res_test::DemoRun::Options o;
  o.l3_events = l3;
  return o;
}

}  // namespace

TEST_CASE("recorded admission is reconstructed at the selected cutoff", "[rt_feed][replay_admission]") {
  res_test::Scene scene(1000, 100, 10);
  for (sim::TrackId id = 1; id <= 5; ++id) scene.event_row(100, "TRACK_CONFIRM", "", id);
  for (sim::TrackId id = 1; id <= 4; ++id) scene.event_row(100, "TRACK_ADMISSION", "DEFER", id);
  scene.event_row(100, "TRACK_DELETE", "REJECT", 5); // Older recordings have no admission rows.
  scene.event_row(200, "TRACK_ADMISSION", "ADMIT", 1);
  scene.event_row(200, "TRACK_ADMISSION", "AUTO_ADMIT", 2);
  scene.event_row(200, "TRACK_ADMISSION", "REJECT", 3);
  scene.event_row(200, "TRACK_DELETE", "REJECT", 3);
  scene.event_row(200, "COVERAGE_EXIT", "", 4);
  scene.event_row(300, "TRACK_CONFIRM", "", 6);
  scene.event_row(300, "TRACK_ADMISSION", "DEFER", 6);
  scene.event_row(300, "TRACK_ADMISSION", "ADMIT", 6);

  RtRecordLog log;
  REQUIRE(log.ingest(scene.stores));
  auto at = [&](Time cut) { return assemble(make_request(log, scene.rs, {}, cut, false, 1)); };
  const auto later = at(300);
  REQUIRE(later.tracks.size() == 6);
  CHECK_FALSE(later.tracks[0].l3_rejected);
  CHECK_FALSE(later.tracks[1].l3_rejected);
  CHECK(later.tracks[0].confirm_us == 100);
  CHECK(later.tracks[1].confirm_us == 100);
  CHECK(later.tracks[2].l3_rejected);
  CHECK(later.tracks[3].l3_rejected);
  CHECK(later.tracks[4].l3_rejected);
  CHECK_FALSE(later.tracks[5].l3_rejected);
  const auto earlier = at(199);
  REQUIRE(earlier.tracks.size() == 5);
  for (const auto& track : earlier.tracks) CHECK(track.l3_rejected);
}

TEST_CASE("CH11 11.8 mapping: the arrays built from the stores equal the evaluator's arrays", "[rt_feed]") {
  res_test::DemoRun run(with_l3(true));
  run.advance(run.opt.t_end_us);
  RtRecordLog log;
  REQUIRE(log.ingest(run.scene.stores));
  const RtRequest req = make_request(log, run.scene.rs, {}, run.opt.t_end_us, true, 1);
  const RtInputs in = assemble(req);
  REQUIRE(in.jobs.size() == run.eval_jobs.size());
  for (std::size_t i = 0; i < in.jobs.size(); ++i) {
    INFO("job " << run.eval_jobs[i].job_id);
    CHECK(same_job(in.jobs[i], run.eval_jobs[i]));
  }
  CHECK(in.n_requests_joined > 0);
  REQUIRE(in.stops.size() == run.eval_stops.size());
  for (std::size_t i = 0; i < in.stops.size(); ++i) {
    CHECK(in.stops[i].kind == run.eval_stops[i].kind);
    CHECK(in.stops[i].start_us == run.eval_stops[i].start_us);
    CHECK(in.stops[i].end_us == run.eval_stops[i].end_us);
  }
  REQUIRE(in.blocks.size() == run.eval_blocks.size());
  for (std::size_t i = 0; i < in.blocks.size(); ++i) {
    CHECK(in.blocks[i].block == run.eval_blocks[i].block);
    CHECK(in.blocks[i].start_us == run.eval_blocks[i].start_us);
    CHECK(in.blocks[i].end_us == run.eval_blocks[i].end_us);
  }
  REQUIRE(in.clamps.size() == run.eval_clamps.size());
  REQUIRE_FALSE(in.clamps.empty());
  for (std::size_t i = 0; i < in.clamps.size(); ++i) {
    CHECK(in.clamps[i].job == run.eval_clamps[i].job);
    CHECK(in.clamps[i].release_req_us == run.eval_clamps[i].release_req_us);
    CHECK(in.clamps[i].release_us == run.eval_clamps[i].release_us);
  }
  REQUIRE(in.tracks.size() == run.eval_tracks.size());
  for (std::size_t i = 0; i < in.tracks.size(); ++i) {
    const eval::TrackSpan& g = in.tracks[i];
    const eval::TrackSpan& w = run.eval_tracks[i];
    INFO("track " << w.track);
    CHECK(g.track == w.track);
    CHECK(g.confirm_us == w.confirm_us);
    CHECK(g.l3_rejected == w.l3_rejected);
    CHECK(g.end_us == w.end_us);
    REQUIRE(g.post_us.size() == w.post_us.size());
    for (std::size_t k = 0; k < w.post_us.size(); ++k) CHECK(g.post_us[k] == w.post_us[k]);
  }
}

TEST_CASE("REQ-GUI-015: the run-end calculation over the stores equals rt_metrics over the evaluator's records",
          "[rt_feed][REQ-GUI-015]") {
  res_test::DemoRun run(with_l3(true));
  run.advance(run.opt.t_end_us);
  RtRecordLog log;
  log.ingest(run.scene.stores);
  log.observe_classes(run.scene.tracks);
  const RtResult r = compute(make_request(log, run.scene.rs, {}, run.opt.t_end_us, true, 1));
  const eval::RtValues want = eval::rt_metrics(run.eval_jobs, run.eval_stops, run.eval_blocks, run.eval_clamps,
                                               run.eval_tracks, run.params(), run.opt.t_end_us);
  check_same_values(r.all, want);
  CHECK(r.final);
  CHECK(r.n_tracks == 3);
  // the run has deadline misses, a discard, cancels, clamps, stops and unserved jobs
  CHECK(want.metrics.front().a > 0.0);
  for (const eval::RtCount& c : want.counts) INFO(c.name << " " << c.value);
  CHECK(r.all.counts[4].value == 1);    // N_JOBS_DISCARDED KIND_TRACK
  CHECK(r.all.counts[8].value == 2);    // N_JOBS_CANCELLED KIND_TRACK (the two ended tracks)
  CHECK(r.all.counts[12].value >= 1);   // N_JOBS_UNSERVED KIND_TRACK
  CHECK(r.all.counts[16].value >= 1);   // N_CLAMP
  CHECK(r.all.counts[17].value >= 1);   // N_STOPS DECISION
}

TEST_CASE("13.2.9: per-class values come from one rt_metrics call per class", "[rt_feed]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  RtRecordLog log;
  for (Time t = 500'000; t <= run.opt.t_end_us; t += 500'000) {   // classes seen in the track tables on the way
    run.advance(t);
    log.ingest(run.scene.stores);
    log.observe_classes(run.scene.tracks);
  }
  const RtResult r = compute(make_request(log, run.scene.rs, {}, run.opt.t_end_us, true, 1));
  REQUIRE(r.classes.size() == 2);
  CHECK(r.classes[0].cls == "aircraft");
  CHECK(r.classes[0].n_tracks == 2);
  CHECK(r.classes[1].cls == "fighter");
  CHECK(r.classes[1].n_tracks == 1);
  CHECK(r.n_unclassified == 0);
  const char* cls_of[] = {"", "aircraft", "aircraft", "fighter"};
  double intervals = 0.0;
  for (const ClassValues& c : r.classes) {
    std::vector<sim::core::JobRecordView> jobs;
    for (const sim::core::JobRecordView& j : run.eval_jobs) {
      if (j.kind == sim::plugin::JobKind::TRACK && c.cls == cls_of[j.track_id]) jobs.push_back(j);
    }
    std::vector<eval::TrackSpan> spans;
    for (const eval::TrackSpan& s : run.eval_tracks) {
      if (c.cls == cls_of[s.track]) spans.push_back(s);
    }
    const eval::RtValues want = eval::rt_metrics(jobs, {}, {}, {}, spans, run.params(), run.opt.t_end_us);
    check_same_values(c.rt, want);
    for (const eval::RtMetric& m : c.rt.metrics) {
      if (m.e == 76) intervals += m.b;
    }
  }
  for (const eval::RtMetric& m : r.all.metrics) {
    if (m.e == 76) CHECK(m.b == intervals);   // the classes split the all-tracks intervals
  }
}

TEST_CASE("Without the L3 rows the other metrics still equal the evaluator's values", "[rt_feed]") {
  res_test::DemoRun run(with_l3(false));
  run.advance(run.opt.t_end_us);
  RtRecordLog log;
  log.ingest(run.scene.stores);
  CHECK(log.requests().size() == 0);
  const RtResult r = compute(make_request(log, run.scene.rs, {}, run.opt.t_end_us, true, 1));
  const eval::RtValues want = eval::rt_metrics(run.eval_jobs, run.eval_stops, run.eval_blocks, run.eval_clamps,
                                               run.eval_tracks, run.params(), run.opt.t_end_us);
  REQUIRE(r.all.metrics.size() == want.metrics.size());
  for (std::size_t i = 0; i < want.metrics.size(); ++i) {
    const std::uint32_t e = want.metrics[i].e;
    if (e == 79 || e == 83 || e == 84 || e == 86) continue;   // 13.2.9: inputs from L3 rows
    INFO("metric " << e);
    CHECK(same(r.all.metrics[i].a, want.metrics[i].a));
    CHECK(same(r.all.metrics[i].b, want.metrics[i].b));
    CHECK(same(r.all.metrics[i].y, want.metrics[i].y));
    CHECK(r.all.metrics[i].samples == want.metrics[i].samples);
  }
  // No posterior times without TRACK_UPDATE rows: each track's largest gap is its confirmation to its end.
  double gaps = 0.0;
  for (const eval::TrackSpan& s : run.eval_tracks) {
    const Time last = s.end_us && *s.end_us < run.opt.t_end_us ? *s.end_us : run.opt.t_end_us;
    gaps += static_cast<double>(last - s.confirm_us);
  }
  for (const eval::RtMetric& m : r.all.metrics) {
    if (m.e == 79) CHECK(m.a == gaps);
  }
}

TEST_CASE("Running calculation: records after t_cut are left out, unstarted jobs enter, rows win over them",
          "[rt_feed]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  run.advance(4'321'000);
  RtRecordLog log;
  log.ingest(run.scene.stores);
  REQUIRE_FALSE(run.scene.unstarted.empty());
  const Time t_cut = 4'321'000;
  const RtRequest req = make_request(log, run.scene.rs, run.scene.unstarted, t_cut, false, 1);
  const RtInputs in = assemble(req);
  for (const sim::core::JobRecordView& j : in.jobs) CHECK(j.request_us <= t_cut);
  for (std::size_t i = 1; i < in.jobs.size(); ++i) CHECK(in.jobs[i - 1].job_id < in.jobs[i].job_id);
  std::size_t from_snapshot = 0;
  for (const sim::core::JobRecordView& j : in.jobs) {
    if (j.state == sim::plugin::JobState::PENDING || j.state == sim::plugin::JobState::RELEASED) {
      ++from_snapshot;
      CHECK(j.t_state_us == t_cut);
    }
  }
  CHECK(from_snapshot == run.scene.unstarted.size());
  const RtResult r = compute(req);
  for (const auto& [t, u] : r.all.u_nom_steps) CHECK(t < t_cut);
  CHECK_FALSE(r.final);
  // The same request at an earlier t_cut (a replay seeking back) leaves the later records out.
  const RtInputs early = assemble(make_request(log, run.scene.rs, {}, 2'000'000, false, 1));
  for (const sim::core::JobRecordView& j : early.jobs) CHECK(j.t_state_us <= 2'000'000);
  CHECK(early.jobs.size() < in.jobs.size());
  // An unstarted entry whose looks.csv row is already in the stores (an END snapshot) is dropped.
  std::vector<sim::gui::JobRow> dup;
  sim::gui::JobRow d;
  d.id = in.jobs.front().job_id;
  d.state = sim::gui::JobStateCode::RELEASED;
  d.request_us = 0;
  dup.push_back(d);
  const RtInputs with_dup = assemble(make_request(log, run.scene.rs, dup, t_cut, false, 1));
  CHECK(with_dup.jobs.size() == in.jobs.size() - from_snapshot);
  CHECK(same_job(with_dup.jobs.front(), in.jobs.front()));
}

TEST_CASE("Incremental ingestion gives the same records as one pass; strings that have not arrived wait",
          "[rt_feed]") {
  res_test::DemoRun a(res_test::DemoRun::Options{});
  RtRecordLog step;
  for (Time t = 100'000; t <= a.opt.t_end_us; t += 137'000) {
    a.advance(t);
    step.ingest(a.scene.stores);
  }
  a.advance(a.opt.t_end_us);
  step.ingest(a.scene.stores);
  RtRecordLog once;
  once.ingest(a.scene.stores);
  CHECK(step.looks().size() == once.looks().size());
  CHECK(step.track_events().size() == once.track_events().size());
  check_same_values(compute(make_request(step, a.scene.rs, {}, a.opt.t_end_us, true, 1)).all,
                    compute(make_request(once, a.scene.rs, {}, a.opt.t_end_us, true, 1)).all);

  // 13.3b.6: a row whose string cell has not arrived stops its ring until the string comes.
  res_test::Scene s(1'000'000, 100'000);
  s.hold_strings(true);
  sim::core::JobRecordView j{};
  j.job_id = 5;
  j.kind = sim::plugin::JobKind::SEARCH;
  j.request_us = j.release_req_us = j.release_us = 0;
  j.deadline_us = j.deadline_req_us = 100'000;
  j.start_us = 0;
  j.end_us = 10'000;
  j.k = 1;
  j.state = sim::plugin::JobState::DONE;
  j.t_state_us = 10'000;
  s.look_row(j);
  RtRecordLog held;
  CHECK_FALSE(held.ingest(s.stores));
  CHECK(held.looks().size() == 0);
  s.flush_strings();
  CHECK(held.ingest(s.stores));
  REQUIRE(held.looks().size() == 1);
  CHECK(held.looks()[0].job.job_id == 5);
}

TEST_CASE("TrackSpan rules: updates before the confirmation, duplicates, REJECT at confirmation, SCENARIO_END",
          "[rt_feed]") {
  res_test::Scene s(10'000'000, 1'000'000);
  s.event_row(1000, "TRACK_UPDATE", "", 1, 0, 0, 900, "TRACKER");      // before TRACK_CONFIRM: not kept
  s.event_row(1000, "TRACK_CONFIRM", "", 1, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");
  s.event_row(2000, "TRACK_UPDATE", "", 1, 0, 0, 1900, "TRACKER");
  s.event_row(2000, "TRACK_UPDATE", "", 1, 0, 0, 1900, "TRACKER");     // a second detection of the same update
  s.event_row(3000, "TRACK_UPDATE", "", 1, 0, 0, INT64_MIN, "TRACKER");  // ACQUIRE fix: empty i2
  s.event_row(9'000'000, "TRACK_DELETE", "SCENARIO_END", 1, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");
  s.event_row(5000, "TRACK_CONFIRM", "", 2, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");
  s.event_row(5000, "TRACK_DELETE", "REJECT", 2, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");
  s.event_row(6000, "TRACK_CONFIRM", "", 3, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");
  s.event_row(7000, "COVERAGE_EXIT", "FOV_ANGLE", 3, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");
  s.event_row(8000, "TRACK_DELETE", "EXISTENCE", 3, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");
  s.event_row(9000, "TRACK_DELETE", "EXISTENCE", 4, 0, INT64_MIN, INT64_MIN, "TRACK_MGMT");  // never confirmed
  RtRecordLog log;
  log.ingest(s.stores);
  const RtInputs in = assemble(make_request(log, s.rs, {}, 10'000'000, true, 1));
  REQUIRE(in.tracks.size() == 3);
  CHECK(in.tracks[0].track == 1);
  CHECK(in.tracks[0].confirm_us == 1000);
  CHECK_FALSE(in.tracks[0].end_us);
  REQUIRE(in.tracks[0].post_us.size() == 1);
  CHECK(in.tracks[0].post_us[0] == 1900);
  CHECK(in.tracks[1].l3_rejected);
  CHECK(in.tracks[1].end_us == 5000);
  CHECK_FALSE(in.tracks[2].l3_rejected);
  CHECK(in.tracks[2].end_us == 7000);   // the first end
}

TEST_CASE("Metrics worker: one calculation in flight, the result once, the same values as compute()",
          "[rt_feed][worker]") {
  res_test::DemoRun run(with_l3(true));
  run.advance(run.opt.t_end_us);
  RtRecordLog log;
  log.ingest(run.scene.stores);
  const RtRequest req = make_request(log, run.scene.rs, {}, run.opt.t_end_us, true, 42);
  MetricsWorker w;
  CHECK(w.idle());
  CHECK_FALSE(w.take());
  REQUIRE(w.submit(req));
  CHECK_FALSE(w.submit(req));   // busy: the render thread waits for the result first
  w.wait();
  CHECK_FALSE(w.idle());        // a result waits to be taken
  CHECK_FALSE(w.submit(req));
  std::optional<RtResult> r = w.take();
  REQUIRE(r);
  CHECK(r->run_key == 42);
  CHECK_FALSE(r->failed);
  CHECK(w.idle());
  check_same_values(r->all, compute(req).all);
  // The request keeps its records while the log grows or starts again (prefixes share the chunks).
  RtRequest kept = make_request(log, run.scene.rs, {}, run.opt.t_end_us, true, 43);
  log.reset();
  REQUIRE(w.submit(std::move(kept)));
  w.wait();
  std::optional<RtResult> r2 = w.take();
  REQUIRE(r2);
  check_same_values(r2->all, r->all);
  MetricsWorker inl(MetricsWorker::Mode::INLINE);
  REQUIRE(inl.submit(req));
  REQUIRE(inl.take());
}

TEST_CASE("AppendLog prefixes stay valid while the log grows past chunk boundaries", "[rt_feed]") {
  AppendLog<int> log;
  for (int i = 0; i < 5000; ++i) log.push_back(i);
  const AppendLog<int>::Prefix p = log.prefix();
  for (int i = 5000; i < 13000; ++i) log.push_back(i);
  REQUIRE(p.size() == 5000);
  CHECK(p[0] == 0);
  CHECK(p[4095] == 4095);
  CHECK(p[4096] == 4096);
  CHECK(p[4999] == 4999);
  const AppendLog<int>::Prefix q = log.prefix();
  log.clear();
  REQUIRE(q.size() == 13000);
  CHECK(q[12999] == 12999);
}
