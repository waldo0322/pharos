// SPDX-License-Identifier: MIT
// The CSV row parts and records that the resource manager and the plugin host owe (CH12 12.3 - 12.5, 12.8.3, 12.8.4),
// through the product adapter (rrm::RrmEventsAdapter) into a recording core::IRecordSink: the events.csv rows of a
// started look, a late job, a discarded job, a decision stop and the end of the run, the queue-event rows of the
// hook items, timers, frame boundaries and reserved blocks, the dispatcher's looks.csv columns 2 - 37 (and 38 - 97
// of the jobs without a LookOutcome) with the run assembler's row closes, and the timeline/1 JOB, STOP, RESERVED and
// COUNT records byte by byte. Every expected value is worked out by hand from the harness defaults of CH08 8.16.1.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include <pharos/geo.hpp>

#include "control/rrm/api_adapters.hpp"
#include "core/errors.hpp"
#include "core/records/row_builder.hpp"
#include "harness.hpp"

namespace {

using namespace rrmtest;
namespace core = sim::core;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using Texts = std::vector<std::string>;

std::string text(const core::Cell& c) {
  struct V {
    std::string operator()(std::monostate) const { return "-"; }
    std::string operator()(std::int64_t v) const { return std::to_string(v); }
    std::string operator()(std::uint64_t v) const { return std::to_string(v) + "u"; }
    std::string operator()(double v) const {
      char buf[32];
      const auto r = std::to_chars(buf, buf + sizeof buf, v);
      return std::string(buf, r.ptr);
    }
    std::string operator()(bool v) const { return v ? "true" : "false"; }
    std::string operator()(std::string_view v) const { return std::string(v); }
  };
  return std::visit(V{}, c);
}

// ---------------------------------------------------------------------------------------------- recording sink

class RecordingBus final : public core::IRecordSink {
 public:
  struct LookRow {
    JobId job = 0;
    TrackId track = 0;
    std::vector<std::string> col = std::vector<std::string>(127, "?");   // col[n] = looks.csv column n; "?" unset
    std::vector<double> real = std::vector<double>(127, 0.0);            // double cells
  };
  std::vector<std::string> log;                 // every call in order: "row E", "part J F", "close J", "hash R", "warn W"
  std::vector<Texts> events;                    // events.csv rows, 17 cells as text
  std::vector<std::vector<std::byte>> timeline; // timeline/1 records
  std::vector<LookRow> closed;                  // looks.csv rows in close order

  void hash_record(core::StreamId s, std::span<const std::byte> encoded) override {
    REQUIRE(s == core::StreamId::TIMELINE);
    REQUIRE(encoded.size() >= 2);
    timeline.emplace_back(encoded.begin(), encoded.end());
    log.push_back("hash " + std::to_string(static_cast<unsigned>(encoded[0])));
  }
  void row(core::FileId f, const core::RowView& r) override {
    REQUIRE(f == core::file_id::kEvents);
    REQUIRE(r.file == "events.csv");
    REQUIRE(r.cells.size() == 17);
    Texts t;
    for (const core::Cell& c : r.cells) t.push_back(text(c));
    log.push_back("row " + t[2]);
    events.push_back(std::move(t));
  }
  void row_part(core::FileId f, const core::RowKey& key, const core::RowPart& part) override {
    REQUIRE(f == core::file_id::kLooks);
    CHECK(key.dwell.start_us == 0);
    CHECK(key.dwell.idx == 0);
    CHECK(key.seq == 0);
    LookRow& row = open_[{key.job, key.track}];
    row.job = key.job;
    row.track = key.track;
    for (std::size_t i = 0; i < part.cells.size(); ++i) {
      const std::size_t no = part.first_col + i;
      REQUIRE(no <= 126);
      CHECK(row.col[no] == "?");   // no column twice
      row.col[no] = text(part.cells[i]);
      if (const double* d = std::get_if<double>(&part.cells[i])) row.real[no] = *d;
    }
    log.push_back("part " + std::to_string(key.job) + " " + std::to_string(part.first_col));
  }
  void row_close(core::FileId f, const core::RowKey& key) override {
    REQUIRE(f == core::file_id::kLooks);
    const auto it = open_.find({key.job, key.track});
    REQUIRE(it != open_.end());
    closed.push_back(it->second);
    open_.erase(it);
    log.push_back("close " + std::to_string(key.job));
  }
  void warn(std::string_view w_class, Time, const core::RowView&) override {
    log.push_back("warn " + std::string(w_class));
  }

  [[nodiscard]] Texts event_at(std::string_view name, Time t) const {
    for (const Texts& e : events)
      if (e[2] == name && e[1] == std::to_string(t)) return e;
    FAIL("no events.csv row " << name << " at " << t);
    return {};
  }
  [[nodiscard]] std::size_t open_rows() const noexcept { return open_.size(); }

 private:
  std::map<std::pair<JobId, TrackId>, LookRow> open_;
};

class RecordingTap final : public core::IEvalTap {
 public:
  struct Stop { core::StopKind kind; Time start, end; };
  std::vector<Stop> stops;
  std::vector<core::JobRecordView> jobs;
  int decisions = 0, clamps = 0;
  struct Pointing { TrackId track; Time t0; core::DwellAim aim; };
  std::vector<Pointing> pointings;
  void before_pointing(TrackId track, Time t0, const sim::PredictResult&, const core::DwellAim& aim) override {
    pointings.push_back({track, t0, aim});
  }
  void track_record(const core::TrackRecordView&) override {}
  void before_track_removed(TrackId, Time, core::TerminationReason) override {}
  void job_record(const core::JobRecordView& v) override { jobs.push_back(v); }
  void policy_action(TrackId, Time, core::PolicyAction) override {}
  void stop_record(core::StopKind k, Time s, Time e) override { stops.push_back({k, s, e}); }
  void reserved_block(std::uint64_t, Time, Time) override {}
  void clamp_record(JobId, Time, Time) override { ++clamps; }
  void decision_record(std::uint16_t, std::uint16_t, Time) override { ++decisions; }
};

// ---------------------------------------------------------------------------------------------- hand-made bytes

class Bytes {
 public:
  Bytes& u8(std::uint8_t v) { return put(v, 1); }
  Bytes& u16(std::uint16_t v) { return put(v, 2); }
  Bytes& u32(std::uint32_t v) { return put(v, 4); }
  Bytes& u64(std::uint64_t v) { return put(v, 8); }
  Bytes& i64(std::int64_t v) { return put(static_cast<std::uint64_t>(v), 8); }
  Bytes& f64(double v) { return put(std::bit_cast<std::uint64_t>(v), 8); }
  Bytes& str(std::string_view s) {
    u32(static_cast<std::uint32_t>(s.size()));
    for (char c : s) b_.push_back(static_cast<std::byte>(c));
    return *this;
  }
  [[nodiscard]] const std::vector<std::byte>& bytes() const noexcept { return b_; }

 private:
  Bytes& put(std::uint64_t v, int n) {   // little-endian (CH03 EQ-03-023)
    for (int i = 0; i < n; ++i) b_.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFFu));
    return *this;
  }
  std::vector<std::byte> b_;
};

Texts cols(const RecordingBus::LookRow& r, int first, int last) {
  return Texts(r.col.begin() + first, r.col.begin() + last + 1);
}

Texts repeat(const std::string& s, std::size_t n) { return Texts(n, s); }

Texts join(std::initializer_list<Texts> parts) {
  Texts out;
  for (const Texts& p : parts) out.insert(out.end(), p.begin(), p.end());
  return out;
}

const double kEta = -std::log(1e-6);   // eta of PER-TEST BLAIR-OR, every k (CH08 EQ-08-028)

std::string real_text(double v) { return text(core::Cell{v}); }

// Pointing of the stub track on the face normal at 50 km (bearing 0, elevation = tilt 15 deg) at every time.
void check_aim(const RecordingBus::LookRow& r) {
  CHECK_THAT(r.real[34], WithinRel(50000.0, 1e-12));
  CHECK_THAT(r.real[35], WithinAbs(0.0, 1e-12));
  CHECK_THAT(r.real[36], WithinRel(sim::geo::deg_to_rad(15.0), 1e-12));
}

}  // namespace

// ------------------------------------------------------------------------------------------------ the main run

TEST_CASE("Row parts of a started look, a late job, a discarded job, a stop and the run end (CH12 12.3 - 12.5, 12.8)",
          "[rrm][rows]") {
  // Harness defaults (8.16.1) with t_sw = 500, HOLD-DECLARED and one track on the face normal at 50 km, confirmed at
  // t = 0. The test L1 asks for four EXPLICIT looks:
  //   job 1 at confirmation: r 100 000, d 200 000, k 2 -> runs [100 000, 102 500), first dwell 100 500;
  //   job 2 in job 1's hook (with a decision report and count 2.5): r_req 150 000 -> clamped to s_prev + T_min =
  //     200 000, d 200 800 -> runs [200 000, 201 500), late by 700;
  //   job 3 in job 2's hook (with a timer for 300 000 and count 1.0): r 300 000, d 400 000, latest start 300 000
  //     -> x = 300 001; the timer reports a decision, so the beam holds a decision stop [300 000, 303 000) and
  //     job 3 expires at 300 001;
  //   job 4 in job 3's discard hook: r 1 200 000, d 1 300 000 -> still PENDING at T_end = 1 000 000.
  // The decision stop of job 1's hook is [102 500, 105 500).
  RecordingBus bus;
  RecordingTap tap;
  RunSpec s = default_spec(1000000);
  s.rrm.beam_switch_us = 500;
  s.rrm.decision_overhead = rrm::DecisionOverheadVariant::HOLD_DECLARED;
  s.tracks = {{.id = 1, .t_conf = 0}};
  s.script.l1_decisions = {{"replan", 3000}};
  s.script.l1_counters = {{"hits", false}};
  s.script.l1_confirmed = [](pl::L1Context& ctx, const sim::TrackView& v) {
    const pl::RequestResult r = ctx.request_look(
        {.track = v.id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = 100000, .deadline_us = 200000, .k = 2});
    REQUIRE(r.status == pl::ApiStatus::OK);
  };
  s.script.l1_complete = [](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    if (o.job_id == 1) {
      REQUIRE(ctx.report_decision(0) == pl::ApiStatus::OK);
      REQUIRE(ctx.request_look({.track = o.track_id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = 150000,
                                .deadline_us = 200800})
                  .status == pl::ApiStatus::OK);
      REQUIRE(ctx.count(0, 2.5) == pl::ApiStatus::OK);
    } else {
      REQUIRE(ctx.set_timer(98500, 42) == pl::ApiStatus::OK);
      REQUIRE(ctx.request_look({.track = o.track_id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = 300000,
                                .deadline_us = 400000, .latest_start_us = 300000})
                  .status == pl::ApiStatus::OK);
      REQUIRE(ctx.count(0, 1.0) == pl::ApiStatus::OK);
    }
  };
  s.script.l1_timer = [](pl::L1Context& ctx, std::uint64_t tag) {
    CHECK(tag == 42);
    REQUIRE(ctx.report_decision(0) == pl::ApiStatus::OK);
  };
  s.script.l1_discarded = [](pl::L1Context& ctx, const pl::JobView& j) {
    REQUIRE(ctx.request_look({.track = j.track, .mode = pl::ReleaseMode::EXPLICIT, .release_us = 1200000,
                              .deadline_us = 1300000})
                .status == pl::ApiStatus::OK);
  };
  s.bus = &bus;
  s.tap = &tap;
  Harness h(s);
  h.run();
  REQUIRE(h.rrm().jobs().size() == 4);
  CHECK(h.rrm().open_look_rows() == 0);
  CHECK(bus.open_rows() == 0);

  SECTION("order of rows, parts, closes and records (CH03 3.2.1, CH12 12.5.1, 12.8.4)") {
    CHECK(bus.log == Texts{
                         // t = 0: the hook item's row first, then the request of its hook
                         "row HOOK_TRACK_CONFIRMED", "row JOB_REQUEST",
                         // 100 000
                         "row JOB_RELEASE", "row LOOK_START",
                         // 102 500: LOOK_END, its JOB record; the row waits for the hook; then the decision stop
                         "row LOOK_END", "hash 2", "row HOOK_LOOK_COMPLETE", "row DECISION_REPORT",
                         "row CLAMP_MIN_REVISIT", "row JOB_REQUEST", "part 1 2", "part 1 126", "close 1",
                         "row STOP_START", "hash 3",
                         // 105 500
                         "row STOP_END",
                         // 200 000, 201 500
                         "row JOB_RELEASE", "row LOOK_START", "row LOOK_END", "hash 2", "row DEADLINE_MISS",
                         "row HOOK_LOOK_COMPLETE", "row JOB_REQUEST", "part 2 2", "part 2 126", "close 2",
                         // 300 000: timer, its decision report, the release, the stop
                         "row PLUGIN_TIMER", "row DECISION_REPORT", "row JOB_RELEASE", "row STOP_START", "hash 3",
                         // 300 001: the discard closes its row at the end of JOB_EXPIRE, before the hook item
                         "row JOB_DISCARD", "hash 2", "part 3 2", "part 3 38", "part 3 126", "close 3",
                         "row HOOK_JOB_DISCARDED", "row JOB_REQUEST",
                         // 303 000
                         "row STOP_END",
                         // T_end: the job left PENDING, then the counters after finalize
                         "row JOB_UNSERVED", "hash 2", "part 4 2", "part 4 38", "part 4 126", "close 4",
                         "row PLUGIN_COUNT", "hash 5"});
  }

  SECTION("events.csv cells (CH12 12.3.2, 12.3.3)") {
    // queue-event rows of the plugin host: class 4 and 6, source PLUGIN
    CHECK(bus.event_at("HOOK_TRACK_CONFIRMED", 0) == Texts{"-", "0", "HOOK_TRACK_CONFIRMED", "4", "PLUGIN", "-", "1",
                                                           "-", "-", "-", "-", "-", "-", "-", "-", "-", "-"});
    CHECK(bus.event_at("HOOK_LOOK_COMPLETE", 102500) == Texts{"-", "102500", "HOOK_LOOK_COMPLETE", "4", "PLUGIN", "-",
                                                              "1", "1u", "-", "-", "-", "-", "-", "-", "-", "-", "-"});
    CHECK(bus.event_at("HOOK_JOB_DISCARDED", 300001) == Texts{"-", "300001", "HOOK_JOB_DISCARDED", "4", "PLUGIN", "-",
                                                              "1", "3u", "-", "-", "-", "-", "-", "-", "-", "-", "-"});
    CHECK(bus.event_at("PLUGIN_TIMER", 300000) == Texts{"-", "300000", "PLUGIN_TIMER", "6", "PLUGIN", "-", "-", "-",
                                                        "-", "-", "-", "0", "42", "-", "-", "-", "-"});
    // the started look: k = 2, first dwell s + t_sw = 100 500; LOOK_END i1 = s, i2 = f - d = 102 500 - 200 000;
    // f1 of the request and of the start is the length of its dwells
    CHECK(bus.event_at("JOB_REQUEST", 0) == Texts{"-", "0", "JOB_REQUEST", "-", "DISPATCHER", "-", "1", "1u", "-",
                                                  "EXPLICIT", "-", "100000", "200000", real_text(1000.0), "-", "-",
                                                  "TRACK"});
    CHECK(bus.event_at("JOB_RELEASE", 100000) == Texts{"-", "100000", "JOB_RELEASE", "7", "DISPATCHER", "-", "1",
                                                       "1u", "-", "-", "-", "200000", "2", "-", "-", "-", "TRACK"});
    CHECK(bus.event_at("LOOK_START", 100000) == Texts{"-", "100000", "LOOK_START", "-", "DISPATCHER", "-", "1", "1u",
                                                      "-", "-", "-", "2", "100500", real_text(1000.0), "-", "-",
                                                      "TRACK"});
    CHECK(bus.event_at("LOOK_END", 102500) == Texts{"-", "102500", "LOOK_END", "2", "DISPATCHER", "-", "1", "1u", "-",
                                                    "-", "-", "100000", "-97500", "-", "-", "-", "-"});
    // the late job: clamped at its request, released at 200 000, L = 201 500 - 200 800 = 700
    CHECK(bus.event_at("CLAMP_MIN_REVISIT", 102500) == Texts{"-", "102500", "CLAMP_MIN_REVISIT", "-", "DISPATCHER",
                                                             "-", "1", "2u", "-", "-", "-", "150000", "200000", "-",
                                                             "-", "-", "-"});
    CHECK(bus.event_at("JOB_REQUEST", 102500) == Texts{"-", "102500", "JOB_REQUEST", "-", "DISPATCHER", "-", "1",
                                                       "2u", "-", "EXPLICIT", "-", "200000", "200800",
                                                       real_text(1000.0), "-", "-", "TRACK"});
    CHECK(bus.event_at("LOOK_END", 201500) == Texts{"-", "201500", "LOOK_END", "2", "DISPATCHER", "-", "1", "2u", "-",
                                                    "-", "-", "200000", "700", "-", "-", "-", "-"});
    CHECK(bus.event_at("DEADLINE_MISS", 201500) == Texts{"-", "201500", "DEADLINE_MISS", "-", "DISPATCHER", "-", "1",
                                                         "2u", "-", "-", "-", "700", "200800", "-", "-", "-", "-"});
    // the discarded job: at x = 300 001, i1 = d
    CHECK(bus.event_at("JOB_DISCARD", 300001) == Texts{"-", "300001", "JOB_DISCARD", "-", "DISPATCHER", "-", "1", "3u",
                                                       "-", "EXPIRY", "-", "400000", "-", "-", "-", "-", "-"});
    // the stop: declared WCET 3 000 of decision kind 0 ("replan")
    CHECK(bus.event_at("DECISION_REPORT", 102500) == Texts{"-", "102500", "DECISION_REPORT", "-", "PLUGIN", "-", "-",
                                                           "-", "-", "HOLD-DECLARED", "-", "0", "3000", "-", "-", "-",
                                                           "replan"});
    CHECK(bus.event_at("STOP_START", 102500) == Texts{"-", "102500", "STOP_START", "-", "DISPATCHER", "-", "-", "-",
                                                      "-", "DECISION", "-", "105500", "-", "-", "-", "-", "-"});
    CHECK(bus.event_at("STOP_END", 105500) == Texts{"-", "105500", "STOP_END", "-", "DISPATCHER", "-", "-", "-", "-",
                                                    "DECISION", "-", "-", "-", "-", "-", "-", "-"});
    CHECK(bus.event_at("STOP_START", 300000)[11] == "303000");
    // the run end: the PENDING job at T_end, the counter sum 2.5 + 1.0 after finalize
    CHECK(bus.event_at("JOB_UNSERVED", 1000000) == Texts{"-", "1000000", "JOB_UNSERVED", "-", "DISPATCHER", "-", "1",
                                                         "4u", "-", "PENDING", "-", "-", "-", "-", "-", "-", "-"});
    CHECK(bus.event_at("PLUGIN_COUNT", 1000000) == Texts{"-", "1000000", "PLUGIN_COUNT", "-", "PLUGIN", "-", "-", "-",
                                                         "-", "-", "-", "0", "-", "3.5", "-", "-", "hits"});
  }

  SECTION("looks.csv columns 2 - 37, 38 - 97 and 126 (CH12 12.5.2)") {
    REQUIRE(bus.closed.size() == 4);
    const auto& r1 = bus.closed[0];
    const auto& r2 = bus.closed[1];
    const auto& r3 = bus.closed[2];
    const auto& r4 = bus.closed[3];
    CHECK((r1.job == 1 && r2.job == 2 && r3.job == 3 && r4.job == 4));
    CHECK((r1.track == 1 && r4.track == 1));
    // job 1, DONE: requested at 0; s = 100 000, f = 102 500, lateness f - d = -97 500, no earlier look of the
    // track; next = job 2 of its hook (r 200 000 after the clamp, d 200 800, declared k 1, waveform 8); one
    // decision report in its hook; two dwells of waveform 8; aim time s + t_sw.
    CHECK(cols(r1, 2, 32) == Texts{"1u",     "TRACK",  "1",      "1",      "DONE",   "-",    "0",      "100000",
                                   "100000", "200000", "100000", "102500", "102500", "-97500", "0",    "-",
                                   "100000", "2",      "false",  "200000", "200800", "1",      "8",    "1",
                                   "8",      "8",      "-",      "-",      "-",      "-",      "BLAIR-OR"});
    CHECK(r1.col[33] == "100500");
    check_aim(r1);
    CHECK(r1.col[37] == real_text(kEta));
    CHECK(cols(r1, 38, 125) == repeat("?", 88));   // 38 - 97: track management's LookOutcome; 98 - 125: evaluator
    for (const auto& r : bus.closed) CHECK(r.col[126] == "1000");   // the length of a dwell, of every job
    // job 2, DONE and late: clamped (r_req 150 000 -> 200 000), lateness 700, interval 200 000 - 100 000 since the
    // track's previous look; next = job 3 of its hook; no decision report in its own terminal processing.
    CHECK(cols(r2, 2, 32) == Texts{"2u",     "TRACK",  "1",      "2",      "DONE",   "-",    "102500", "150000",
                                   "200000", "200800", "200000", "201500", "201500", "700",    "0",    "100000",
                                   "800",    "1",      "true",   "300000", "400000", "1",      "8",    "0",
                                   "8",      "-",      "-",      "-",      "-",      "-",      "BLAIR-OR"});
    CHECK(r2.col[33] == "200500");
    check_aim(r2);
    CHECK(r2.col[37] == real_text(kEta));
    CHECK(cols(r2, 38, 97) == repeat("?", 60));
    // job 3, DISCARDED at x = 300 001: never started, no next (the request is in the later hook item), no waveform,
    // no command; 38 - 97 all empty from the dispatcher.
    CHECK(cols(r3, 2, 37) == join({Texts{"3u", "TRACK", "1", "-", "DISCARDED", "EXPIRY", "201500", "300000", "300000",
                                         "400000", "-", "-", "300001", "-", "-", "-", "100000", "1", "false"},
                                   repeat("-", 4), Texts{"0"}, repeat("-", 6), Texts{"BLAIR-OR"}, repeat("-", 5)}));
    CHECK(cols(r3, 38, 97) == repeat("-", 60));
    // job 4, left PENDING at T_end: end_cause SCENARIO_END, t_term = T_end
    CHECK(cols(r4, 2, 37) == join({Texts{"4u", "TRACK", "1", "-", "PENDING", "SCENARIO_END", "300001", "1200000",
                                         "1200000", "1300000", "-", "-", "1000000", "-", "-", "-", "100000", "1",
                                         "false"},
                                   repeat("-", 4), Texts{"0"}, repeat("-", 6), Texts{"BLAIR-OR"}, repeat("-", 5)}));
    CHECK(cols(r4, 38, 97) == repeat("-", 60));
    // the same values through the internal seam, closed at the row times of 12.5.1
    REQUIRE(h.look_cols.size() == 4);
    CHECK(h.look_cols[0].t == 102500);
    CHECK(h.look_cols[1].t == 201500);
    CHECK(h.look_cols[2].t == 300001);
    CHECK(h.look_cols[3].t == 1000000);
    CHECK(h.look_cols[0].c.n_decisions == 1);
    CHECK(h.look_cols[0].c.outcome_columns);
    CHECK_FALSE(h.look_cols[2].c.outcome_columns);
    // the aim columns are the bits of the first dwell command
    REQUIRE(h.dwells.size() == 3);
    CHECK(r1.real[34] == h.dwells[0].r_hat_m);
    CHECK(r1.real[35] == h.dwells[0].b_hat_rad);
    CHECK(r1.real[36] == h.dwells[0].e_hat_rad);
    CHECK(r2.real[34] == h.dwells[2].r_hat_m);
  }

  SECTION("timeline/1 JOB, STOP and COUNT records byte by byte (CH12 12.8.3) and the tap") {
    REQUIRE(bus.timeline.size() == 7);   // JOB 1, STOP, JOB 2, STOP, JOB 3, JOB 4, COUNT
    // JOB of the late job 2: t f_J, job, TRACK 1, track 1, DONE 1, end cause 0, r, d, s, f, k 1, clamped 1
    CHECK(bus.timeline[2] == Bytes{}
                                 .u16(2).i64(201500).u64(2).u16(1).u32(1).u16(1).u16(0)
                                 .i64(200000).i64(200800).i64(200000).i64(201500).u8(1).u8(1)
                                 .bytes());
    // JOB of the discarded job 3: t x_J, DISCARDED 2, EXPIRY 1, start and end -1
    CHECK(bus.timeline[4] == Bytes{}
                                 .u16(2).i64(300001).u64(3).u16(1).u32(1).u16(2).u16(1)
                                 .i64(300000).i64(400000).i64(-1).i64(-1).u8(1).u8(0)
                                 .bytes());
    // JOB of the job left at T_end: t T_end, PENDING 4, SCENARIO_END 4
    CHECK(bus.timeline[5] == Bytes{}
                                 .u16(2).i64(1000000).u64(4).u16(1).u32(1).u16(4).u16(4)
                                 .i64(1200000).i64(1300000).i64(-1).i64(-1).u8(1).u8(0)
                                 .bytes());
    // STOP of the two decision stops: start, end, DECISION 1 (20 bytes)
    CHECK(bus.timeline[1] == Bytes{}.u16(3).i64(102500).i64(105500).u16(1).bytes());
    CHECK(bus.timeline[3] == Bytes{}.u16(3).i64(300000).i64(303000).u16(1).bytes());
    CHECK(bus.timeline[1].size() == 20);
    // COUNT: plugin 0, "hits", 3.5 (18 + 4 bytes)
    CHECK(bus.timeline[6] == Bytes{}.u16(5).u32(0).str("hits").f64(3.5).bytes());
    CHECK(bus.timeline[6].size() == 22);
    REQUIRE(tap.stops.size() == 2);
    CHECK((tap.stops[0].kind == core::StopKind::DECISION && tap.stops[0].start == 102500 && tap.stops[0].end == 105500));
    CHECK(tap.decisions == 2);
    CHECK(tap.clamps == 1);
    REQUIRE(tap.jobs.size() == 4);
    CHECK(tap.jobs[3].t_state_us == 1000000);
    for (const core::JobRecordView& v : tap.jobs) CHECK(v.dwell_us == 1000);
    // before_pointing: once per started look of the track, at its dispatch time, with the aim of dwell 0
    REQUIRE(tap.pointings.size() == 2);
    CHECK((tap.pointings[0].track == 1 && tap.pointings[0].t0 == 100000));
    CHECK((tap.pointings[1].track == 1 && tap.pointings[1].t0 == 200000));
    CHECK(tap.pointings[0].aim.dwell_us == 1000);
    CHECK_THAT(tap.pointings[0].aim.r_hat_m, WithinRel(50000.0, 1e-12));
    CHECK_THAT(tap.pointings[0].aim.e_hat_rad, WithinRel(sim::geo::deg_to_rad(15.0), 1e-12));
  }
}

// ------------------------------------------------------------------------------------------------ host looks

TEST_CASE("looks.csv look_no, interval and next of host looks; HOOK_TRACK_DELETED (CH12 12.3.2, 12.5.2)",
          "[rrm][rows]") {
  // An INIT track at t = 0 with two host looks: INIT [0, 1 000) (r = t_c = 0, d = D_acq), then at its LOOK_END
  // track management asks for the CONFIRM look: r = s_n + T_min = 100 000, d = r + D_acq = 300 000, run
  // [100 000, 101 000). Confirmed at 101 000; a TM_TICK deletes the track at 150 000 (NO_UPDATE).
  RecordingBus bus;
  RunSpec s = default_spec(200000);
  s.tracks = {{.id = 3, .t_conf = 0, .init_track = true, .host_looks = 2}};
  s.tm_ticks = {{150000, {{3, sim::EndReason::NO_UPDATE}}}};
  s.bus = &bus;
  Harness h(s);
  h.run();
  REQUIRE(bus.closed.size() == 2);
  const auto& init = bus.closed[0];
  const auto& confirm = bus.closed[1];
  // INIT look: look_no 1, no earlier look, next = the CONFIRM job requested in its own LOOK_END processing
  CHECK(cols(init, 2, 32) == Texts{"1u",     "INIT", "3",      "1",     "DONE",   "-",      "0",      "0",
                                   "0",      "200000", "0",    "1000",  "1000",   "-199000", "0",      "-",
                                   "200000", "1",    "false",  "100000", "300000", "1",      "8",      "0",
                                   "8",      "-",    "-",      "-",     "-",      "-",       "BLAIR-OR"});
  CHECK(init.col[33] == "0");   // t_sw = 0
  check_aim(init);
  CHECK(init.col[37] == real_text(kEta));
  CHECK(cols(init, 38, 97) == repeat("?", 60));   // INIT and CONFIRM looks have a LookOutcome
  // CONFIRM look: look_no 2, interval 100 000, no next (TRACK_CONFIRM and its hook are other processings)
  CHECK(cols(confirm, 2, 32) == Texts{"2u",     "CONFIRM", "3",      "2",     "DONE",   "-",     "1000",  "100000",
                                      "100000", "300000",  "100000", "101000", "101000", "-199000", "0",   "100000",
                                      "200000", "1",       "false",  "-",     "-",      "-",     "-",     "0",
                                      "8",      "-",       "-",      "-",     "-",      "-",     "BLAIR-OR"});
  CHECK(cols(confirm, 38, 97) == repeat("?", 60));
  CHECK(bus.event_at("HOOK_TRACK_CONFIRMED", 101000)[6] == "3");
  // IEvalTap::before_pointing is called for every look whose job has a track, INIT and CONFIRM looks included
  // (CH12 12.5.2: the aim columns of every executed look with a track), with the aim of the first dwell command.
  REQUIRE(h.pointing_aims.size() == 2);
  REQUIRE(h.dwells.size() == 2);
  for (std::size_t i = 0; i < 2; ++i) {
    CHECK(std::bit_cast<std::uint64_t>(h.pointing_aims[i].r_hat_m) == std::bit_cast<std::uint64_t>(h.dwells[i].r_hat_m));
    CHECK(std::bit_cast<std::uint64_t>(h.pointing_aims[i].b_hat_rad) == std::bit_cast<std::uint64_t>(h.dwells[i].b_hat_rad));
    CHECK(std::bit_cast<std::uint64_t>(h.pointing_aims[i].e_hat_rad) == std::bit_cast<std::uint64_t>(h.dwells[i].e_hat_rad));
  }
  CHECK(bus.event_at("HOOK_TRACK_DELETED", 150000) == Texts{"-", "150000", "HOOK_TRACK_DELETED", "4", "PLUGIN", "-",
                                                            "3", "-", "-", "NO_UPDATE", "-", "-", "-", "-", "-", "-",
                                                            "-"});
  CHECK(h.rrm().open_look_rows() == 0);
}

// ------------------------------------------------------------------------------------------------ search manager

TEST_CASE("Wall time in the L2 key leaves the encoded timeline unchanged", "[rrm][rows][TST-RRM-019]") {
  const auto run = [](bool delay) {
    RecordingBus bus;
    RunSpec s = default_spec(25000);
    s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2-v1"};
    s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 10000, .dwells_per_frame = 2};
    s.bus = &bus;
    int calls = 0;
    s.script.l2_key = [&](const pl::ReadContext&, const pl::JobView&, Time) {
      ++calls;
      if (delay) std::this_thread::sleep_for(std::chrono::milliseconds(2));
      return pl::DispatchKey{0.0, 0.0};
    };
    Harness h(s);
    h.run();
    CHECK(calls == 5);
    // Each of the two cells requests its next look before the run ends.
    int done = 0;
    for (const auto& row : bus.closed) {
      CHECK(row.col[3] == "SEARCH");
      if (row.col[6] == "DONE") {
        CHECK(row.col[12] == std::to_string(5000 * done));
        ++done;
      } else {
        CHECK(row.col[7] == "SCENARIO_END");
      }
    }
    CHECK(done == 5);
    REQUIRE_FALSE(bus.timeline.empty());
    return bus.timeline;
  };
  const auto baseline = run(false);
  const auto delayed = run(true);
  CHECK(delayed == baseline);
}

TEST_CASE("FRAME_BOUNDARY rows and the looks.csv row of a SEARCH job (CH12 12.3.2, 12.5.2)", "[rrm][rows]") {
  // SCHEDULED search: T_f 100 000, n_s 4, phi_s 7; a search look makes no dwell command. Cell 0's first job: r = 7,
  // d = 7 + T_f, runs [7, 1 007).
  RecordingBus bus;
  RunSpec s = default_spec(250000);
  s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 100000, .dwells_per_frame = 4, .phase_us = 7};
  s.bus = &bus;
  Harness h(s);
  h.run();
  for (const std::int64_t m : {0, 1, 2}) {
    const Time t = 7 + 100000 * m;
    CHECK(bus.event_at("FRAME_BOUNDARY", t) == Texts{"-", std::to_string(t), "FRAME_BOUNDARY", "6", "SEARCH_MGR", "-",
                                                     "-", "-", "-", "-", "-", std::to_string(m), "-", "-", "-", "-",
                                                     "-"});
  }
  REQUIRE(bus.log.size() >= 2);
  CHECK(bus.log[0] == "row FRAME_BOUNDARY");   // before the search jobs it makes (CH03 3.2.1)
  CHECK(bus.log[1] == "row JOB_REQUEST");
  REQUIRE_FALSE(bus.closed.empty());
  const auto& r = bus.closed[0];
  CHECK(r.job == 1);
  CHECK(r.track == 0);
  // no track: track_id, look_no, interval and next_ empty; one dwell of waveform 8; no dwell command, no aim
  CHECK(cols(r, 2, 37) == join({Texts{"1u", "SEARCH", "-", "-", "DONE", "-", "7", "7", "7", "100007", "7", "1007",
                                      "1007", "-99000", "0", "-", "100000", "1", "false"},
                                repeat("-", 4), Texts{"0", "8"}, repeat("-", 5), Texts{"BLAIR-OR"}, repeat("-", 5)}));
  CHECK(cols(r, 38, 97) == repeat("-", 60));   // no LookOutcome for a search look
  CHECK(h.pointing_aims.empty());              // before_pointing is never called for a SEARCH look
  CHECK(h.rrm().open_look_rows() == 0);
}

// ------------------------------------------------------------------------------------------------ reserved blocks

TEST_CASE("BLOCK_START, BLOCK_END rows and the timeline/1 RESERVED record (CH12 12.3.2, 12.8.3)", "[rrm][rows]") {
  // RESERVED search: B_s 2 000, P_s 100 000, phi_s 5 000, T_end 150 000 -> blocks [5 000, 7 000) and
  // [105 000, 107 000).
  RecordingBus bus;
  RunSpec s = default_spec(150000);
  s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 5000, .block_us = 2000,
                  .block_period_us = 100000};
  s.bus = &bus;
  Harness h(s);
  h.run();
  CHECK(bus.log == Texts{"row BLOCK_START", "hash 4", "row BLOCK_END", "row BLOCK_START", "hash 4", "row BLOCK_END"});
  CHECK(bus.events[0] == Texts{"-", "5000", "BLOCK_START", "-", "SEARCH_MGR", "-", "-", "-", "-", "-", "-", "0",
                               "7000", "-", "-", "-", "-"});
  CHECK(bus.events[1] == Texts{"-", "7000", "BLOCK_END", "-", "SEARCH_MGR", "-", "-", "-", "-", "-", "-", "0", "-",
                               "-", "-", "-", "-"});
  CHECK(bus.events[2][11] == "1");
  REQUIRE(bus.timeline.size() == 2);
  CHECK(bus.timeline[0] == Bytes{}.u16(4).i64(5000).i64(7000).u64(0).bytes());
  CHECK(bus.timeline[1] == Bytes{}.u16(4).i64(105000).i64(107000).u64(1).bytes());
  CHECK(bus.timeline[0].size() == 26);
}

// ------------------------------------------------------------------------------------------------ misuse

namespace {

void check_internal(rrm::ResourceManager& rm, JobId job, Time now) {
  try {
    rm.fill_look_row(job, now);
    FAIL("no RunAbort");
  } catch (const sim::core::RunAbort& e) {
    CHECK(e.error().cls == sim::core::ErrorClass::RES);
    CHECK(e.error().rule == "INTERNAL");
  }
}

}  // namespace

TEST_CASE("fill_look_row outside a terminal processing is E-RES INTERNAL", "[rrm][rows]") {
  SECTION("a row written already") {
    RunSpec s = default_spec(300000);
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000}};
    Harness h(s);
    h.run();
    CHECK(h.rrm().open_look_rows() == 0);
    check_internal(h.rrm(), 1, 300000);   // job 1 is DONE and its row was written at 251 000
  }
  SECTION("a row of an earlier microsecond is dropped; next_ and n_decisions see only their microsecond") {
    // Driven by hand, with nobody writing the rows: job 1 (INIT, track 1) requested at 0 and cancelled at 10, job 2
    // (INIT, track 1) requested at 20 and cancelled at 30.
    RunSpec s = default_spec(300000);
    s.tracks = {{.id = 1, .t_conf = 0}};
    Harness h(s);
    rrm::ResourceManager& rm = h.rrm();
    CHECK(rm.request_host_look(1, pl::JobKind::INIT, 0) == 1);
    rm.cancel_jobs_of_track(1, 10);
    CHECK(rm.open_look_rows() == 1);
    CHECK(rm.request_host_look(1, pl::JobKind::INIT, 20) == 2);   // same track, a later microsecond: not job 1's next
    rm.cancel_jobs_of_track(1, 30);
    CHECK(rm.open_look_rows() == 1);   // job 1's row left at 10 is gone
    check_internal(rm, 1, 30);
    rm.fill_look_row(2, 30);
    REQUIRE(h.look_cols.size() == 1);
    const rrm::LookColumns& c = h.look_cols[0].c;
    CHECK(c.job_id == 2);
    CHECK(c.kind == pl::JobKind::INIT);
    CHECK(c.state == pl::JobState::CANCELLED);
    CHECK(c.end_cause == rrm::EndCause::TRACK_END);
    CHECK(c.t_term_us == 30);
    CHECK_FALSE(c.next.has_value());
    CHECK_FALSE(c.outcome_columns);
    CHECK(rm.open_look_rows() == 0);
  }
}
