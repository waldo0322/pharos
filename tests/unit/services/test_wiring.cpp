// SPDX-License-Identifier: MIT
// Compile-level proof of the module interface package (CH02 2.4): every interface has a fake implementation
// (fakes.hpp) and one engine run goes through all of them in the order of CH02 Algorithm 2.3 (run_one), Algorithm
// 2.1 (look data flow) and the queue item table of 2.3.2a. The checks are on call order and call counts, the things
// an interface gap would break; the fakes compute nothing real. The run also goes through the row protocol of the
// multi-producer CSV files (who sends which columns under which key, and when the run assembler closes the row)
// against a bus that records every breach of it.
#include "fakes.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/failure.hpp"
#include "eval/rt_metrics.hpp"

using sim::Time;
using sim::core::EventKind;

namespace {

// Observer that reads every accessor of the read view at every call (CH13 REQ-GUI-004 style) and can stop.
class ReadingObserver final : public sim::core::IStepObserver {
 public:
  sim::core::Control before_instant(Time t_next, const sim::core::EngineReadView& v) override {
    read(v);
    ++n_before;
    if (first_next_time < 0) first_next_time = v.next_time();
    return (stop_before_us >= 0 && t_next >= stop_before_us) ? sim::core::Control::STOP_USER
                                                              : sim::core::Control::CONTINUE;
  }
  sim::core::Control at_step(sim::core::StepKind kind, Time t, std::int64_t step,
                             const sim::core::EngineReadView& v) override {
    read(v);
    ++n_steps;
    if (kind == sim::core::StepKind::QUEUE_ITEM) {
      if (v.last_queue_item_kind() == static_cast<std::uint16_t>(EventKind::DWELL_START))
        max_running_dwells = std::max(max_running_dwells, v.running_dwells().size());
    } else {
      if (v.last_queue_item_kind() != 0) ++nonzero_kind_outside_item_steps;
    }
    return (t == stop_at_us && step == stop_at_step) ? sim::core::Control::STOP_USER : sim::core::Control::CONTINUE;
  }
  void after_instant(Time, Time t_next, const sim::core::EngineReadView& v) override {
    read(v);
    ++n_after;
    if (t_next != v.next_time()) ++next_time_mismatches;
  }

  Time stop_before_us = -1;
  Time stop_at_us = -1;
  std::int64_t stop_at_step = -1;
  int n_before = 0, n_steps = 0, n_after = 0;
  Time first_next_time = -1;
  int next_time_mismatches = 0;
  int nonzero_kind_outside_item_steps = 0;
  std::size_t max_tracks = 0, max_jobs = 0, max_running_dwells = 0;
  bool saw_confirmed = false;
  bool saw_binding = false;
  std::int64_t last_n_looks = 0;
  double last_plugin_sum = 0.0;
  std::optional<sim::core::FinishedLook> last_look;

 private:
  void read(const sim::core::EngineReadView& v) {
    (void)v.timeline().beam_state();
    max_jobs = std::max(max_jobs, v.host_jobs().size());
    max_tracks = std::max(max_tracks, v.tracks().size());
    for (const sim::TrackId id : v.tracks()) {
      const sim::TrackView* tv = v.track(id);
      if (tv != nullptr && tv->status == sim::TrackStatus::CONFIRMED) saw_confirmed = true;
      (void)v.init_phase(id);
      if (v.eval() != nullptr && v.eval()->bound_target(id).has_value()) {
        saw_binding = true;
        (void)v.eval()->track_eval(id);
        (void)v.eval()->target_eval(*v.eval()->bound_target(id));
      }
    }
    for (const sim::core::CounterValue& c : v.counters())
      if (c.name == "N_LOOKS") last_n_looks = c.value;
    for (const sim::core::PluginCounterValue& c : v.plugin_counters()) last_plugin_sum = c.sum;
    last_look = v.last_finished_look();
  }
};

struct RunOutcome {
  sim::log::FinalResult fin{};
  sim::core::EndState end = sim::core::EndState::SCENARIO_END;
  bool loop_ended = false;
};

// CH02 Algorithm 2.3 from "bus <- open the record bus" to FINAL, with the fakes. `inspect` runs while the run
// objects still exist (before rc is destroyed), after the finalisation.
template <class Inspect>
RunOutcome run_one(fk::Log& log, fk::FakeBus& bus, sim::core::IStepObserver* observer, sim::core::IRecordSink* tap,
                   fk::MiniRunContext::Faults faults, Inspect&& inspect) {
  RunOutcome out;
  std::optional<fk::MiniRunContext> rc;
  sim::log::RunStatus status = sim::log::RunStatus::OK;
  std::optional<sim::log::RunStop> stop;
  try {
    rc.emplace(bus, observer, log, faults);
    rc->wire();
    bus.manifest().policy_name = "FAKE";
    bus.begin_run(sim::log::ManifestView{"SCN-FAKE", "s1996-r00000", "FAKE", 1996, 0, sim::log::LogLevel::L3});
    if (tap != nullptr) bus.attach(tap);
    rc->enqueue_initial_items();
    rc->plugins().init_all(0);
    out.end = rc->engine().run();
    out.loop_ended = true;
    if (out.end == sim::core::EndState::STOPPED_BY_OBSERVER) {
      status = sim::log::RunStatus::ABORT_USER;
      const sim::core::StopPoint p = rc->engine().stop_point();
      stop = sim::core::stop_of_user(p.t_us, p.step_in_instant);
    } else {   // run-end stage, status OK only
      rc->plugins().finalize_all(fk::kEndUs);
      const sim::eval::RunEvalSummary summary = rc->evaluator().finish();
      rc->close_track_rows();
      bus.emit_run_metrics(summary.rows);
      rc->evaluator().emit_quant();
    }
  } catch (...) {
    stop = sim::core::stop_of_current_exception(rc ? rc->engine().now() : Time{-1});
    status = stop->status == "ABORT_NUMERIC" ? sim::log::RunStatus::ABORT_NUMERIC : sim::log::RunStatus::ABORT_RESOURCE;
  }
  const std::vector<std::pair<std::string, double>> perf = {{"gui.frames", 0.0}};
  out.fin = bus.finalize(status, stop ? &*stop : nullptr, perf);
  if (rc) inspect(*rc);
  rc.reset();
  return out;
}

// Index of the first "handle ..." line at or after `from`; calls.size() if none.
std::size_t next_handle(const fk::Log& log, std::size_t from) {
  for (std::size_t i = from; i < log.calls.size(); ++i)
    if (log.calls[i].starts_with("handle ")) return i;
  return log.calls.size();
}

// True if no line of the log between the handler line `handler` and the next "handle ..." line starts with one of
// the control prefixes (REQ-ARC-010: truth items and EVAL_TICK reach no control software function).
bool no_control_call_in(const fk::Log& log, std::string_view handler) {
  bool inside = false;
  for (const std::string& c : log.calls) {
    if (c.starts_with("handle ")) {
      inside = (c == handler);
      continue;
    }
    if (inside && (c.starts_with("tracks.") || c.starts_with("rrm.") || c.starts_with("plugins."))) return false;
  }
  return true;
}

}  // namespace

TEST_CASE("One run through every interface: status OK, every queue item kind handled through an interface",
          "[services][wiring]") {
  fk::Log log;
  fk::FakeBus bus(log);
  fk::FakeTap tap;
  ReadingObserver obs;
  std::size_t slots_in_use = 99;
  bool oracle_answer = false;
  std::uint64_t first_draw = 0, draws = 0;
  sim::JobId seen_job = 0;
  int tm_skips = -1, key_calls = 0, closed_cancelled = -1, closed_discarded = -1;
  std::size_t n_sidecar_det = 0, n_predictions = 0, n_update_dets = 0, n_truth_queries = 0;
  std::uint32_t cues = 0;
  std::vector<sim::core::TrackRecordKind> track_records;
  std::vector<sim::plugin::JobState> job_states;
  std::vector<sim::core::records::JobEndCause> job_causes;
  std::optional<sim::core::TerminationReason> termination;
  std::vector<sim::plugin::DeletedTrack> deleted;

  const RunOutcome out = run_one(log, bus, &obs, &tap, {}, [&](fk::MiniRunContext& rc) {
    slots_in_use = rc.plugins_fake().slots_in_use();
    oracle_answer = rc.plugins_fake().oracle_answer;
    first_draw = rc.plugins_fake().first_draw;
    draws = rc.rng_fake().slot.draws;
    seen_job = rc.plugins_fake().seen_job;
    key_calls = rc.plugins_fake().key_calls;
    deleted = rc.plugins_fake().deleted;
    tm_skips = rc.tracks_fake().tm_skips;
    closed_cancelled = rc.tracks_fake().closed_cancelled;
    closed_discarded = rc.tracks_fake().closed_discarded;
    n_sidecar_det = rc.evaluator_fake().n_sidecar_det;
    n_predictions = rc.evaluator_fake().n_predictions;
    n_update_dets = rc.evaluator_fake().n_update_dets;
    track_records = rc.evaluator_fake().track_records;
    job_states = rc.evaluator_fake().job_states;
    job_causes = rc.evaluator_fake().job_causes;
    termination = rc.evaluator_fake().termination;
    n_truth_queries = rc.targets_fake().n_queries;
    cues = rc.cue_count();
  });

  REQUIRE(out.loop_ended);
  CHECK(out.end == sim::core::EndState::SCENARIO_END);
  CHECK(out.fin.status == sim::log::RunStatus::OK);
  CHECK(bus.finalize_calls == 1);
  CHECK_FALSE(bus.final_stop.has_value());
  CHECK(bus.begun);
  CHECK(bus.run_id == "s1996-r00000");
  CHECK(bus.manifest().policy_name == "FAKE");
  CHECK(bus.n_metric_rows == 2);
  CHECK(bus.n_perf == 1);
  {
    INFO((bus.violations.empty() ? std::string("no violation") : bus.violations.front()));
    CHECK(bus.violations.empty());   // every part under its key, no column twice, none unset at a close
  }
  CHECK(bus.open_rows() == 0);       // no row left open at the end of an OK run

  SECTION("run_one order: wire, begin_run, initial items, init, loop, finalize_all, finish, metrics, quant, finalize") {
    const std::size_t i_begin = log.find("bus.begin_run");
    const std::size_t i_initial = log.find("rrm.enqueue_initial_items", i_begin);
    const std::size_t i_init = log.find("plugins.init_all", i_initial);
    const std::size_t i_first = log.find("handle TRUTH_SPAWN", i_init);
    const std::size_t i_end = log.find("handle SCENARIO_END", i_first);
    const std::size_t i_fin_all = log.find("plugins.finalize_all", i_end);
    const std::size_t i_finish = log.find("eval.finish", i_fin_all);
    const std::size_t i_metrics = log.find("bus.emit_run_metrics", i_finish);
    const std::size_t i_quant = log.find("eval.emit_quant", i_metrics);
    const std::size_t i_finalize = log.find("bus.finalize", i_quant);
    CHECK(i_begin == 0);
    CHECK(i_finalize == log.calls.size() - 1);   // every earlier find succeeded, in this order
  }

  SECTION("every queue item kind of the run was handled; hook slots all returned") {
    for (const char* kind : {"TRUTH_SPAWN", "TRUTH_END", "LOOK_END", "EVAL_TICK", "HOOK_LOOK_COMPLETE",
                             "HOOK_TRACK_DELETED", "HOOK_TRACK_CONFIRMED", "HOOK_JOB_DISCARDED", "CUE", "TRACK_INIT",
                             "TRACK_CONFIRM", "FRAME_BOUNDARY", "TM_TICK", "PLUGIN_TIMER", "JOB_RELEASE", "JOB_EXPIRE",
                             "DWELL_START", "SCENARIO_END"}) {
      INFO(kind);
      CHECK(log.count(std::string("handle ") + kind) >= 1);
    }
    CHECK(log.count("handle EVAL_TICK") == 21);    // 0, 50 ms, ..., T_end
    CHECK(log.count("handle TM_TICK") == 10);      // 100 ms, ..., T_end
    CHECK(log.count("handle LOOK_END") == 4);      // INIT, CONFIRM, TRACK, SEARCH
    CHECK(log.count("handle DWELL_START") == 3);   // the SEARCH look computes no dwell
    CHECK(log.count("handle JOB_EXPIRE") == 1);    // the second JOB_EXPIRE was stale: its job was DONE
    CHECK(log.count("handle JOB_RELEASE") == 4);   // the release of the cancelled job was stale
    CHECK(slots_in_use == 0);
    CHECK(cues == 1);
  }

  SECTION("look data flow of Algorithm 2.1") {
    // LOOK_END: host part (its JOB record goes to the evaluator and to track management), sensor, sidecar to the
    // evaluator, then track management (REQ-ARC-004), then the rows.
    const std::size_t i = log.find("handle LOOK_END");
    REQUIRE(i + 13 < log.calls.size());
    CHECK(log.calls[i + 1] == "rrm.on_look_end_host");
    CHECK(log.calls[i + 2] == "eval.on_job_record");
    CHECK(log.calls[i + 3] == "tracks.on_job_end");
    CHECK(log.calls[i + 4] == "sensor.finish_look");
    CHECK(log.calls[i + 5] == "eval.on_sidecar");
    CHECK(log.calls[i + 6] == "tracks.on_look_end");
    // The INIT look of the run: its detection row closes after track management, and its looks.csv row at the end
    // of the LOOK_END processing with the dispatcher's columns, then the evaluator's, then the close (CH12 12.5.1).
    const std::size_t d = log.find("bus.row_close detections.csv", i);
    REQUIRE(d + 3 < log.calls.size());
    CHECK(d < next_handle(log, i + 1));
    CHECK(log.calls[d + 1] == "rrm.fill_look_row");
    CHECK(log.calls[d + 2] == "eval.fill_look_row");
    CHECK(log.calls[d + 3] == "bus.row_close looks.csv");
    CHECK(log.count("eval.on_sidecar") == 3);
    CHECK(log.count("tracks.on_look_end") == 3);
    CHECK(log.count("rrm.search_next") == 1);
    CHECK(log.count("sensor.begin_look") == 3);
    CHECK(log.count("sensor.execute_dwell") == 3);
    CHECK(n_sidecar_det == 2);                // INIT and CONFIRM looks detect, the TRACK look misses
    CHECK(n_update_dets == 2);
    // Every look whose job has a track: INIT, CONFIRM and TRACK; not the SEARCH look.
    CHECK(log.count("eval.check_before_pointing") == 3);
    CHECK(bus.warnings == std::vector<std::string>{"W-MONODOMAIN", "W-MONODOMAIN"});
    CHECK(tap.n_warnings == 2);
    // The consumer sees the truth.csv rows of the EVAL_TICKs while the target is alive and every assembled row.
    CHECK(tap.n_rows == 18 + 6 + 2 + 1 + 1);
  }

  SECTION("row protocol of the multi-producer files (CH12 12.4.2, 12.5.1, 12.5.4, 12.6.1)") {
    namespace fid = sim::core::file_id;
    // looks.csv: one row per JOB record, in JOB-record order.
    const std::vector<sim::core::RowKey> looks = bus.closed_of(fid::kLooks);
    REQUIRE(looks.size() == 6);
    const sim::JobId jobs[6] = {2, 1, 3, 4, 5, 6};        // DISCARDED, DONE, DONE, DONE, CANCELLED, DONE
    const sim::TrackId tracks[6] = {1, 1, 1, 1, 1, 0};    // the SEARCH job has no track
    for (std::size_t k = 0; k < 6; ++k) {
      INFO("looks.csv row " << k);
      CHECK(looks[k].job == jobs[k]);
      CHECK(looks[k].track == tracks[k]);
      CHECK(looks[k].seq == 0);
    }
    CHECK(log.count("rrm.fill_look_row") == 6);
    CHECK(log.count("eval.fill_look_row") == 6);
    CHECK(log.count("bus.row_close looks.csv") == 6);
    CHECK(bus.rows[fid::kLooks] == 6);
    // The row of the TRACK look waits for its HOOK_LOOK_COMPLETE: nothing closes between its LOOK_END and the hook,
    // and after the hook's processing its row closes first, then the row of the job cancelled in that processing.
    const std::size_t i_hook = log.find("handle HOOK_LOOK_COMPLETE");
    REQUIRE(i_hook < log.calls.size());
    std::size_t i_end = i_hook;
    while (i_end > 0 && log.calls[i_end] != "handle LOOK_END") --i_end;
    for (std::size_t k = i_end; k < i_hook; ++k) CHECK(log.calls[k] != "bus.row_close looks.csv");
    const std::size_t i_next = log.find("handle HOOK_TRACK_DELETED", i_hook);
    REQUIRE(i_next < log.calls.size());
    REQUIRE(i_next >= 6);
    CHECK(log.calls[i_next - 6] == "rrm.fill_look_row");
    CHECK(log.calls[i_next - 5] == "eval.fill_look_row");
    CHECK(log.calls[i_next - 4] == "bus.row_close looks.csv");
    CHECK(log.calls[i_next - 3] == "rrm.fill_look_row");
    CHECK(log.calls[i_next - 2] == "eval.fill_look_row");
    CHECK(log.calls[i_next - 1] == "bus.row_close looks.csv");
    std::size_t closed_before_hook = 0;
    for (std::size_t k = 0; k < i_hook; ++k) closed_before_hook += log.calls[k] == "bus.row_close looks.csv" ? 1u : 0u;
    CHECK(closed_before_hook == 3);   // jobs 2, 1 and 3

    // detections.csv: one row per detection, keyed by its DetectionId.
    const std::vector<sim::core::RowKey> dets = bus.closed_of(fid::kDetections);
    REQUIRE(dets.size() == 2);
    CHECK(dets[0].seq == 1);
    CHECK(dets[1].seq == 2);
    // updates.csv: the least-squares fix of the INIT look has no row; the update of the CONFIRM look has one, with
    // the columns of track management and of the evaluator under one key (TrackId, first DetectionId).
    const std::vector<sim::core::RowKey> updates = bus.closed_of(fid::kUpdates);
    REQUIRE(updates.size() == 1);
    CHECK(updates[0].job == 0);
    CHECK(updates[0].track == 1);
    CHECK(updates[0].seq == 2);
    // tracks.csv: one row per track of the run, closed in the run-end stage between finish() and the metrics.
    const std::vector<sim::core::RowKey> track_rows = bus.closed_of(fid::kTracks);
    REQUIRE(track_rows.size() == 1);
    CHECK(track_rows[0].track == 1);
    const std::size_t i_finish = log.find("eval.finish");
    REQUIRE(i_finish + 2 < log.calls.size());
    CHECK(log.calls[i_finish + 1] == "bus.row_close tracks.csv");
    CHECK(log.calls[i_finish + 2] == "bus.emit_run_metrics");
    // The job records reach track management inside the tap call, so the cancellation of the termination is counted
    // when the track's columns are sent: one discarded job (the expired INIT job), one cancelled job.
    CHECK(closed_discarded == 1);
    CHECK(closed_cancelled == 1);
  }

  SECTION("CUE, TRACK_INIT, TRACK_CONFIRM and SCENARIO_END orders of 2.3.2a") {
    std::size_t i = log.find("handle CUE");
    CHECK(log.calls[i + 1] == "eval.on_cue");
    CHECK(log.calls[i + 2] == "tracks.on_cue");
    i = log.find("handle TRACK_INIT");
    CHECK(log.calls[i + 1] == "tracks.on_track_init");
    CHECK(log.calls[i + 2] == "eval.on_track_record");
    CHECK(log.calls[i + 3] == "rrm.on_track_init");
    i = log.find("handle TRACK_CONFIRM");
    CHECK(log.calls[i + 1] == "tracks.on_track_confirm");
    CHECK(log.calls[i + 2] == "handle HOOK_TRACK_CONFIRMED");   // class 4 before the remaining class-5 items
    i = log.find("handle SCENARIO_END");
    CHECK(log.calls[i + 1] == "eval.on_scenario_end");
    CHECK(log.calls[i + 2] == "tracks.on_scenario_end");
    CHECK(log.calls[i + 3] == "rrm.on_scenario_end");
    using K = sim::core::TrackRecordKind;
    CHECK(track_records == std::vector<K>{K::TRACK_INIT, K::TRACK_UPDATE, K::TRACK_CONFIRM, K::TRACK_UPDATE});
  }

  SECTION("termination order of CH02 2.3.2 for an L3 drop, and the job records") {
    const std::size_t i = log.find("tracks.terminate_by_policy");
    REQUIRE(i + 6 < log.calls.size());
    CHECK(log.calls[i + 1] == "eval.on_policy_action");        // (1)
    CHECK(log.calls[i + 2] == "eval.check_at_termination");    // (2)
    CHECK(log.calls[i + 3] == "rrm.cancel_jobs_of_track");     // (4)
    CHECK(log.calls[i + 4] == "eval.on_job_record");           //     one record per cancelled job,
    CHECK(log.calls[i + 5] == "tracks.on_job_end");            //     passed on to track management
    CHECK(next_handle(log, i) == log.find("handle HOOK_TRACK_DELETED", i));   // (5) the item enqueued by the host
    CHECK(termination == sim::core::TerminationReason::SHED);
    REQUIRE(deleted.size() == 1);
    CHECK(deleted[0].reason == sim::EndReason::SHED);
    using S = sim::plugin::JobState;
    using C = sim::core::records::JobEndCause;
    CHECK(job_states == std::vector<S>{S::DISCARDED, S::DONE, S::DONE, S::DONE, S::CANCELLED, S::DONE});
    CHECK(job_causes == std::vector<C>{C::EXPIRY, C::NONE, C::NONE, C::NONE, C::TRACK_END, C::NONE});
    CHECK(seen_job == 4);   // the JobView that the host added to the HOOK_LOOK_COMPLETE data
  }

  SECTION("services: plug-in RNG, oracle, prediction service, dispatch hook, idle hook, taps") {
    CHECK(first_draw != 0);
    CHECK(draws == 1);
    CHECK(oracle_answer);
    CHECK(n_predictions >= 1);
    CHECK(key_calls == 4);                         // one key per started job (L2 KEY)
    CHECK(log.count("plugins.on_beam_idle") >= 1);
    CHECK(tm_skips == 0);
    CHECK(n_truth_queries > 0);
    CHECK(log.count("eval.on_stop") == 1);
    CHECK(log.count("eval.on_reserved_block") == 1);
    CHECK(log.count("eval.on_clamp") == 1);
    CHECK(log.count("eval.on_decision") == 1);
    CHECK(log.count("eval.on_truth_end") == 1);
    CHECK(log.count("eval.on_truth_spawn") == 1);
    CHECK(bus.hash_records[sim::core::stream_index(sim::core::StreamId::EVAL)] == 2);   // TARGET and QUANT stand-ins
    for (std::size_t s = 0; s < sim::core::kStreamCount; ++s) CHECK(bus.hash_records[s] > 0);
  }

  SECTION("REQ-ARC-010: truth items and EVAL_TICK call no control software function") {
    CHECK(no_control_call_in(log, "handle TRUTH_SPAWN"));
    CHECK(no_control_call_in(log, "handle TRUTH_END"));
    CHECK(no_control_call_in(log, "handle EVAL_TICK"));
    CHECK_FALSE(no_control_call_in(log, "handle CUE"));   // the checker does see control calls
  }

  SECTION("the observer read the whole view at every call") {
    CHECK(obs.n_before > 0);
    CHECK(obs.n_before == obs.n_after + 1);        // no after_instant for the SCENARIO_END instant
    CHECK(obs.n_steps > obs.n_before);
    CHECK(obs.first_next_time == 0);               // before_instant of the first instant sees the queue
    CHECK(obs.next_time_mismatches == 0);
    CHECK(obs.nonzero_kind_outside_item_steps == 0);
    CHECK(obs.max_tracks == 1);
    CHECK(obs.max_jobs >= 2);
    CHECK(obs.max_running_dwells == 1);
    CHECK(obs.saw_confirmed);
    CHECK(obs.saw_binding);
    CHECK(obs.last_n_looks == 4);
    CHECK(obs.last_plugin_sum == 1.0);
    REQUIRE(obs.last_look.has_value());
    CHECK(obs.last_look->kind == sim::plugin::JobKind::SEARCH);
    CHECK(obs.last_look->track == 0);
  }
}

TEST_CASE("The call sequence does not depend on the observer", "[services][wiring]") {
  fk::Log a, b;
  fk::FakeBus bus_a(a), bus_b(b);
  ReadingObserver obs;
  run_one(a, bus_a, nullptr, nullptr, {}, [](fk::MiniRunContext&) {});
  run_one(b, bus_b, &obs, nullptr, {}, [](fk::MiniRunContext&) {});
  CHECK(a.calls == b.calls);
  CHECK(bus_a.hash_records == bus_b.hash_records);
}

TEST_CASE("STOP_USER: run.stop of the 2.4b.3 table reaches finalize, no run-end stage", "[services][wiring]") {
  fk::Log log;
  fk::FakeBus bus(log);
  ReadingObserver obs;
  SECTION("stop in at_step") {
    obs.stop_at_us = 1000;
    obs.stop_at_step = 1;
    const RunOutcome out = run_one(log, bus, &obs, nullptr, {}, [](fk::MiniRunContext&) {});
    CHECK(out.end == sim::core::EndState::STOPPED_BY_OBSERVER);
    CHECK(out.fin.status == sim::log::RunStatus::ABORT_USER);
    REQUIRE(bus.final_stop.has_value());
    CHECK(bus.final_stop->status == "ABORT_USER");
    CHECK(bus.final_stop->t_us == 1000);
    CHECK(bus.final_stop->code.empty());   // JSON null
    CHECK(bus.final_stop->rule == "STOP_USER");
    CHECK(bus.final_stop->message.view() == "STOP_USER: step=1");
  }
  SECTION("stop in before_instant of the first instant") {
    obs.stop_before_us = 0;
    run_one(log, bus, &obs, nullptr, {}, [](fk::MiniRunContext&) {});
    REQUIRE(bus.final_stop.has_value());
    CHECK(bus.final_stop->t_us == -1);
    CHECK(bus.final_stop->message.view() == "STOP_USER: step=-1");
  }
  CHECK(log.count("plugins.finalize_all") == 0);
  CHECK(log.count("eval.finish") == 0);
  CHECK(log.count("bus.emit_run_metrics") == 0);
  CHECK(bus.finalize_calls == 1);
}

TEST_CASE("A sim_base exception inside a handler ends the run through the failure channel", "[services][wiring]") {
  fk::Log log;
  fk::FakeBus bus(log);
  fk::MiniRunContext::Faults faults;
  faults.geo_error_at_eval_tick_us = 150'000;
  const RunOutcome out = run_one(log, bus, nullptr, nullptr, faults, [](fk::MiniRunContext&) {});
  CHECK_FALSE(out.loop_ended);
  CHECK(out.fin.status == sim::log::RunStatus::ABORT_NUMERIC);
  REQUIRE(bus.final_stop.has_value());
  CHECK(bus.final_stop->status == "ABORT_NUMERIC");
  CHECK(bus.final_stop->t_us == 150'000);
  CHECK(bus.final_stop->code == "E-NUM");
  CHECK(bus.final_stop->rule == "GEO_R_MIN");
  CHECK(log.count("eval.finish") == 0);
  CHECK(bus.finalize_calls == 1);
}

// rt_metrics and its helper are declarations only in this package; their signatures are those of CH02 2.4.4.
static_assert(std::is_same_v<decltype(&sim::eval::rt_metrics),
                             sim::eval::RtValues (*)(std::span<const sim::core::JobRecordView>,
                                                     std::span<const sim::eval::StopSpan>,
                                                     std::span<const sim::eval::BlockSpan>,
                                                     std::span<const sim::eval::ClampRec>,
                                                     std::span<const sim::eval::TrackSpan>,
                                                     const sim::eval::RtParams&, Time)>);
static_assert(std::is_same_v<decltype(&sim::eval::quantile_nearest_rank), double (*)(std::span<const double>, double)>);
static_assert(std::is_default_constructible_v<sim::eval::RtValues>);
// LookExec.kind and DwellCommand.kind are one type; LookExec.combine is the CH12 code of LookReturn.combine + 1.
static_assert(std::is_same_v<decltype(sim::control::LookExec::kind), decltype(sim::core::DwellCommand::kind)>);
static_assert(std::is_same_v<decltype(sim::control::LookExec::waveform[0]), decltype(sim::plugin::JobView::waveform)&>);
static_assert(static_cast<int>(sim::core::records::Combine::NCI) == static_cast<int>(sim::LookCombine::NCI) + 1);

// ---------------------------------------------------------------------------------------------------------------------
// The strict bus itself: each breach of the row protocol is recorded.

namespace {

sim::core::RowPart part(std::uint16_t first_col, std::span<const sim::core::Cell> cells) {
  return sim::core::RowPart{first_col, cells};
}

}  // namespace

TEST_CASE("FakeBus records every breach of the multi-producer row protocol", "[services][bus]") {
  namespace fid = sim::core::file_id;
  namespace rec = sim::core::records;
  fk::Log log;
  fk::FakeBus bus(log);
  const std::array<sim::core::Cell, 124> all{};   // looks.csv columns 2 - 125
  const std::array<sim::core::Cell, 36> head{};   // 2 - 37
  const std::array<sim::core::Cell, 60> mid{};    // 38 - 97
  const std::array<sim::core::Cell, 28> tail{};   // 98 - 125

  SECTION("a complete row in three ranges closes without a violation") {
    bus.row_part(fid::kLooks, rec::looks_key(7, 3), part(2, head));
    bus.row_part(fid::kLooks, rec::looks_key(7, 3), part(38, mid));
    bus.row_part(fid::kLooks, rec::looks_key(7, 3), part(98, tail));
    CHECK(bus.open_rows() == 1);
    bus.row_close(fid::kLooks, rec::looks_key(7, 3));
    CHECK(bus.violations.empty());
    CHECK(bus.open_rows() == 0);
    CHECK(bus.rows[fid::kLooks] == 1);
    bus.finalize(sim::log::RunStatus::OK, nullptr, {});
    CHECK(bus.violations.empty());
  }
  SECTION("a column sent twice for one key") {
    bus.row_part(fid::kLooks, rec::looks_key(7, 3), part(2, head));
    bus.row_part(fid::kLooks, rec::looks_key(7, 3), part(37, mid));   // column 37 again
    REQUIRE(bus.violations.size() == 1);
    CHECK(bus.violations[0] == "looks.csv: column 37 sent twice for one key");
  }
  SECTION("a column unset at row_close") {
    bus.row_part(fid::kLooks, rec::looks_key(7, 3), part(2, head));
    bus.row_part(fid::kLooks, rec::looks_key(7, 3), part(98, tail));
    bus.row_close(fid::kLooks, rec::looks_key(7, 3));
    REQUIRE(bus.violations.size() == 1);
    CHECK(bus.violations[0] == "looks.csv: column 38 unset at row_close");
  }
  SECTION("two producers with different keys for one row: neither key can close") {
    // updates.csv columns 2 - 50 under update_key(track, det) and 51 - 61 under a key that also carries the JobId.
    const std::array<sim::core::Cell, 49> tracker_cols{};
    const std::array<sim::core::Cell, 11> eval_cols{};
    bus.row_part(fid::kUpdates, rec::update_key(1, 5), part(2, tracker_cols));
    bus.row_part(fid::kUpdates, sim::core::RowKey{9, 1, {}, 5}, part(51, eval_cols));
    bus.row_close(fid::kUpdates, rec::update_key(1, 5));
    bus.emit_run_metrics({});
    REQUIRE(bus.violations.size() == 3);
    CHECK(bus.violations[0] == "updates.csv: key that the maker of core/records/row_builder.hpp does not build");
    CHECK(bus.violations[1] == "updates.csv: column 51 unset at row_close");
    CHECK(bus.violations[2] == "run end: 1 rows still open at emit_run_metrics");
  }
  SECTION("a row left open: at the end of an OK run it is a violation, in a stopped run it is dropped") {
    bus.row_part(fid::kTracks, rec::tracks_key(4), part(2, std::span<const sim::core::Cell>(all).first(19)));
    const sim::log::RunStop stop = sim::core::stop_of_user(10, 1);
    SECTION("stopped") {
      bus.finalize(sim::log::RunStatus::ABORT_USER, &stop, {});
      CHECK(bus.violations.empty());
    }
    SECTION("OK") {
      bus.finalize(sim::log::RunStatus::OK, nullptr, {});
      REQUIRE(bus.violations.size() == 1);
      CHECK(bus.violations[0] == "run end: 1 rows left open at finalize");
    }
  }
  SECTION("a close without parts, a part outside the columns, a file without multi-producer rows") {
    bus.row_close(fid::kDetections, rec::detection_key(3));
    bus.row_part(fid::kDetections, rec::detection_key(3), part(29, std::span<const sim::core::Cell>(all).first(2)));
    bus.row_part(fid::kDetections, rec::detection_key(3), part(1, std::span<const sim::core::Cell>(all).first(2)));
    bus.row_part(fid::kEvents, rec::detection_key(3), part(2, std::span<const sim::core::Cell>(all).first(2)));
    REQUIRE(bus.violations.size() == 4);
    CHECK(bus.violations[0] == "detections.csv: row_close of a key without parts");
    CHECK(bus.violations[1] == "detections.csv: column range of a part");
    CHECK(bus.violations[2] == "detections.csv: column range of a part");
    CHECK(bus.violations[3] == "other file: row_part on a file without multi-producer rows");
  }
}

TEST_CASE("fill_look_row for a job without a JOB record, or twice for one job, is E-RES INTERNAL", "[services][bus]") {
  // The contract of control::IResourceManager::fill_look_row, as the fake resource manager keeps it.
  fk::Log log;
  fk::FakeBus bus(log);
  bool second_call_refused = false, unknown_job_refused = false;
  run_one(log, bus, nullptr, nullptr, {}, [&](fk::MiniRunContext& rc) {
    sim::control::IResourceManager& rrm = rc.rrm();
    for (const sim::JobId job : {sim::JobId{1}, sim::JobId{99}}) {
      try {
        rrm.fill_look_row(job, fk::kEndUs);
      } catch (const sim::core::RunAbort& a) {
        const bool internal = a.error().cls == sim::core::ErrorClass::RES && a.error().rule == "INTERNAL";
        (job == 1 ? second_call_refused : unknown_job_refused) = internal;
      }
    }
  });
  CHECK(second_call_refused);
  CHECK(unknown_job_refused);
}
