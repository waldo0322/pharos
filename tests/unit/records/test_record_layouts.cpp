// SPDX-License-Identifier: MIT
// CH12 12.8.3 field order and CH12 12.8.2 code table, complete. TV-LOG-003 alone does not pin the order of
// fields that hold equal values in its sample (most times, counters and codes of TARGET, EVENT, JOB, DET and
// TRUTH_ROW), so each record kind is encoded here once with a different value in every field: fields are
// numbered 1, 2, 3 ... in table order, reals are k + 0.5, strings "text<k>", flags are 1, the other booleans
// alternate. Expected bytes: an encoder written from the 12.8.3 tables alone (struct.pack per field, checked
// against TV-LOG-003 and TV-EXE-006), not the output of this code. The second test case pins the E-NUM index of
// the first and last real of every record kind; the third the hasher and encoder branches the other tests do not
// reach.
#include "core/records/eval_records.hpp"
#include "core/records/meas_records.hpp"
#include "core/records/timeline_records.hpp"
#include "core/records/track_records.hpp"
#include "core/records/truth_records.hpp"

#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/hash/record_hasher.hpp"
#include "core/hash/sha256.hpp"
#include "records_test_util.hpp"

using namespace sim::core::records;
using records_test::hex;

// --- 12.8.2: every token and code of the table --------------------------------------------------
static_assert(code(TaskKind::TRACK) == 1 && token(TaskKind::TRACK) == "TRACK");
static_assert(code(TaskKind::INIT) == 2 && token(TaskKind::INIT) == "INIT");
static_assert(code(TaskKind::CONFIRM) == 3 && token(TaskKind::CONFIRM) == "CONFIRM");
static_assert(code(TaskKind::SEARCH) == 4 && token(TaskKind::SEARCH) == "SEARCH");
static_assert(code(TaskKind::RESERVED) == 5 && token(TaskKind::RESERVED) == "RESERVED");
static_assert(code(TaskKind::OVERHEAD) == 6 && token(TaskKind::OVERHEAD) == "OVERHEAD");
static_assert(token(static_cast<TaskKind>(0)) == "" && token(static_cast<TaskKind>(7)).empty());
static_assert(code(Combine::BLAIR_OR) == 1 && token(Combine::BLAIR_OR) == "BLAIR-OR");
static_assert(code(Combine::NCI) == 2 && token(Combine::NCI) == "NCI");
static_assert(token(static_cast<Combine>(0)) == "" && token(static_cast<Combine>(3)).empty());
static_assert(code(JobState::DONE) == 1 && token(JobState::DONE) == "DONE");
static_assert(code(JobState::DISCARDED) == 2 && token(JobState::DISCARDED) == "DISCARDED");
static_assert(code(JobState::CANCELLED) == 3 && token(JobState::CANCELLED) == "CANCELLED");
static_assert(code(JobState::PENDING) == 4 && token(JobState::PENDING) == "PENDING");
static_assert(code(JobState::RELEASED) == 5 && token(JobState::RELEASED) == "RELEASED");
static_assert(code(JobState::RUNNING) == 6 && token(JobState::RUNNING) == "RUNNING");
static_assert(token(static_cast<JobState>(0)) == "" && token(static_cast<JobState>(7)).empty());
static_assert(code(JobEndCause::EXPIRY) == 1 && token(JobEndCause::EXPIRY) == "EXPIRY");
static_assert(code(JobEndCause::PLUGIN) == 2 && token(JobEndCause::PLUGIN) == "PLUGIN");
static_assert(code(JobEndCause::TRACK_END) == 3 && token(JobEndCause::TRACK_END) == "TRACK_END");
static_assert(code(JobEndCause::SCENARIO_END) == 4 && token(JobEndCause::SCENARIO_END) == "SCENARIO_END");
static_assert(token(static_cast<JobEndCause>(0)) == "" && token(static_cast<JobEndCause>(5)).empty());
static_assert(code(StopKind::DECISION) == 1 && token(StopKind::DECISION) == "DECISION");
static_assert(token(static_cast<StopKind>(0)) == "" && token(static_cast<StopKind>(2)).empty());   // 2 reserved
static_assert(code(AngleSrc::MONOPULSE) == 1 && token(AngleSrc::MONOPULSE) == "MONOPULSE");
static_assert(token(static_cast<AngleSrc>(0)) == "" && token(static_cast<AngleSrc>(2)).empty());   // 2 reserved
static_assert(code(InitCause::CUE) == 1 && token(InitCause::CUE) == "CUE");
static_assert(token(static_cast<InitCause>(0)) == "" && token(static_cast<InitCause>(2)).empty());   // 2 reserved
static_assert(code(TrackEndReason::EXISTENCE) == 1 && token(TrackEndReason::EXISTENCE) == "EXISTENCE");
static_assert(code(TrackEndReason::COUNT_K) == 2 && token(TrackEndReason::COUNT_K) == "COUNT_K");
static_assert(code(TrackEndReason::SCORE) == 3 && token(TrackEndReason::SCORE) == "SCORE");
static_assert(code(TrackEndReason::NO_UPDATE) == 4 && token(TrackEndReason::NO_UPDATE) == "NO_UPDATE");
static_assert(code(TrackEndReason::COVARIANCE) == 5 && token(TrackEndReason::COVARIANCE) == "COVARIANCE");
static_assert(code(TrackEndReason::COVERAGE_EXIT) == 6 && token(TrackEndReason::COVERAGE_EXIT) == "COVERAGE_EXIT");
static_assert(code(TrackEndReason::SHED) == 7 && token(TrackEndReason::SHED) == "SHED");
static_assert(code(TrackEndReason::REJECT) == 8 && token(TrackEndReason::REJECT) == "REJECT");
static_assert(code(TrackEndReason::INIT_FAIL) == 9 && token(TrackEndReason::INIT_FAIL) == "INIT_FAIL");
static_assert(code(TrackEndReason::SCENARIO_END) == 10 && token(TrackEndReason::SCENARIO_END) == "SCENARIO_END");
static_assert(token(static_cast<TrackEndReason>(0)) == "" && token(static_cast<TrackEndReason>(11)).empty());
static_assert(code(TrackStatus::INIT) == 1 && token(TrackStatus::INIT) == "INIT");
static_assert(code(TrackStatus::CONFIRMED) == 2 && token(TrackStatus::CONFIRMED) == "CONFIRMED");
static_assert(token(static_cast<TrackStatus>(0)) == "" && token(static_cast<TrackStatus>(3)).empty());
static_assert(code(TrackRole::PRIMARY) == 1 && token(TrackRole::PRIMARY) == "PRIMARY");
static_assert(code(TrackRole::REDUNDANT) == 2 && token(TrackRole::REDUNDANT) == "REDUNDANT");
static_assert(code(TrackRole::FALSE_TRACK) == 3 && token(TrackRole::FALSE_TRACK) == "FALSE_TRACK");
static_assert(code(TrackRole::UNCONFIRMED) == 4 && token(TrackRole::UNCONFIRMED) == "UNCONFIRMED");
static_assert(token(static_cast<TrackRole>(0)) == "" && token(static_cast<TrackRole>(5)).empty());
static_assert(code(TargetClass::AIRCRAFT) == 1 && token(TargetClass::AIRCRAFT) == "AIRCRAFT");
static_assert(token(static_cast<TargetClass>(2)).empty());   // 2 reserved
static_assert(token(static_cast<TargetClass>(0)) == "" && token(static_cast<TargetClass>(3)).empty());
static_assert(code(TruthEndReason::DECLARED_END) == 1 && token(TruthEndReason::DECLARED_END) == "DECLARED_END");
static_assert(token(static_cast<TruthEndReason>(2)).empty());   // 2 reserved
static_assert(code(TruthEndReason::SCENARIO_END) == 3 && token(TruthEndReason::SCENARIO_END) == "SCENARIO_END");
static_assert(token(static_cast<TruthEndReason>(0)) == "" && token(static_cast<TruthEndReason>(4)).empty());
static_assert(code(CovReason::FOV_ANGLE) == 1 && token(CovReason::FOV_ANGLE) == "FOV_ANGLE");
static_assert(code(CovReason::RANGE_WINDOW) == 2 && token(CovReason::RANGE_WINDOW) == "RANGE_WINDOW");
static_assert(code(CovReason::EARTH_BLOCK) == 3 && token(CovReason::EARTH_BLOCK) == "EARTH_BLOCK");
static_assert(token(static_cast<CovReason>(0)) == "" && token(static_cast<CovReason>(4)).empty());
static_assert(code(GateReason::NOT_ALIVE) == 1 && token(GateReason::NOT_ALIVE) == "NOT_ALIVE");
static_assert(code(GateReason::FOV_ANGLE) == 2 && token(GateReason::FOV_ANGLE) == "FOV_ANGLE");
static_assert(code(GateReason::EARTH_BLOCK) == 3 && token(GateReason::EARTH_BLOCK) == "EARTH_BLOCK");
static_assert(code(GateReason::RANGE_WINDOW) == 4 && token(GateReason::RANGE_WINDOW) == "RANGE_WINDOW");
static_assert(code(GateReason::RANGE_GATE) == 5 && token(GateReason::RANGE_GATE) == "RANGE_GATE");
static_assert(token(static_cast<GateReason>(0)) == "" && token(static_cast<GateReason>(6)).empty());
static_assert(code(OutReason::FOV_ANGLE) == 1 && token(OutReason::FOV_ANGLE) == "FOV_ANGLE");
static_assert(code(OutReason::RANGE_WINDOW) == 2 && token(OutReason::RANGE_WINDOW) == "RANGE_WINDOW");
static_assert(code(OutReason::EARTH_BLOCK) == 3 && token(OutReason::EARTH_BLOCK) == "EARTH_BLOCK");
static_assert(code(OutReason::TRUTH_END) == 4 && token(OutReason::TRUTH_END) == "TRUTH_END");
static_assert(token(static_cast<OutReason>(5)).empty());   // 5 reserved
static_assert(code(OutReason::SCENARIO_END) == 6 && token(OutReason::SCENARIO_END) == "SCENARIO_END");
static_assert(token(static_cast<OutReason>(0)) == "" && token(static_cast<OutReason>(7)).empty());
static_assert(code(EvalKind::EVAL_COV_ENTER) == 1 && token(EvalKind::EVAL_COV_ENTER) == "EVAL_COV_ENTER");
static_assert(code(EvalKind::EVAL_PRIMARY) == 2 && token(EvalKind::EVAL_PRIMARY) == "EVAL_PRIMARY");
static_assert(code(EvalKind::EVAL_MISASSOC) == 3 && token(EvalKind::EVAL_MISASSOC) == "EVAL_MISASSOC");
static_assert(code(EvalKind::EVAL_SWAP) == 4 && token(EvalKind::EVAL_SWAP) == "EVAL_SWAP");
static_assert(code(EvalKind::EVAL_FAIL) == 5 && token(EvalKind::EVAL_FAIL) == "EVAL_FAIL");
static_assert(code(EvalKind::EVAL_CENSOR) == 6 && token(EvalKind::EVAL_CENSOR) == "EVAL_CENSOR");
static_assert(code(EvalKind::EVAL_EXCLUDE) == 7 && token(EvalKind::EVAL_EXCLUDE) == "EVAL_EXCLUDE");
static_assert(token(static_cast<EvalKind>(0)) == "" && token(static_cast<EvalKind>(8)).empty());
static_assert(code(EvalState::FAILED) == 1 && token(EvalState::FAILED) == "FAILED");
static_assert(code(EvalState::CENSORED) == 2 && token(EvalState::CENSORED) == "CENSORED");
static_assert(code(EvalState::EXCLUDED) == 3 && token(EvalState::EXCLUDED) == "EXCLUDED");
static_assert(token(static_cast<EvalState>(0)) == "" && token(static_cast<EvalState>(4)).empty());
static_assert(code(Cause::NONE) == 0 && token(Cause::NONE) == "NONE");
static_assert(code(Cause::F0) == 1 && token(Cause::F0) == "F0");
static_assert(code(Cause::F1) == 2 && token(Cause::F1) == "F1");
static_assert(code(Cause::F2A) == 3 && token(Cause::F2A) == "F2A");
static_assert(code(Cause::F2B) == 4 && token(Cause::F2B) == "F2B");
static_assert(code(Cause::F3) == 5 && token(Cause::F3) == "F3");
static_assert(token(static_cast<Cause>(0)) == "NONE" && token(static_cast<Cause>(6)).empty());
static_assert(code(Sub::INIT_FAIL) == 1 && token(Sub::INIT_FAIL) == "INIT_FAIL");
static_assert(code(Sub::NOT_CONFIRMED) == 2 && token(Sub::NOT_CONFIRMED) == "NOT_CONFIRMED");
static_assert(code(Sub::GRID) == 3 && token(Sub::GRID) == "GRID");
static_assert(code(Sub::PREPOINT) == 4 && token(Sub::PREPOINT) == "PREPOINT");
static_assert(code(Sub::TERM) == 5 && token(Sub::TERM) == "TERM");
static_assert(code(Sub::END) == 6 && token(Sub::END) == "END");
static_assert(code(Sub::UPDATE) == 7 && token(Sub::UPDATE) == "UPDATE");
static_assert(code(Sub::MISASSOC) == 8 && token(Sub::MISASSOC) == "MISASSOC");
static_assert(code(Sub::SHED) == 9 && token(Sub::SHED) == "SHED");
static_assert(code(Sub::REJECT) == 10 && token(Sub::REJECT) == "REJECT");
static_assert(code(Sub::EXISTENCE) == 11 && token(Sub::EXISTENCE) == "EXISTENCE");
static_assert(code(Sub::COUNT_K) == 12 && token(Sub::COUNT_K) == "COUNT_K");
static_assert(code(Sub::SCORE) == 13 && token(Sub::SCORE) == "SCORE");
static_assert(code(Sub::NO_UPDATE) == 14 && token(Sub::NO_UPDATE) == "NO_UPDATE");
static_assert(code(Sub::COVARIANCE) == 15 && token(Sub::COVARIANCE) == "COVARIANCE");
static_assert(code(Sub::COVERAGE) == 16 && token(Sub::COVERAGE) == "COVERAGE");
static_assert(code(Sub::TRUTH_END) == 17 && token(Sub::TRUTH_END) == "TRUTH_END");
static_assert(token(static_cast<Sub>(18)).empty());   // 18 reserved
static_assert(code(Sub::SCENARIO_END) == 19 && token(Sub::SCENARIO_END) == "SCENARIO_END");
static_assert(code(Sub::COVEXIT_PRED) == 20 && token(Sub::COVEXIT_PRED) == "COVEXIT_PRED");
static_assert(code(Sub::NO_COVERAGE) == 21 && token(Sub::NO_COVERAGE) == "NO_COVERAGE");
static_assert(code(Sub::NO_CUE) == 22 && token(Sub::NO_CUE) == "NO_CUE");
static_assert(code(Sub::SHORT) == 23 && token(Sub::SHORT) == "SHORT");
static_assert(code(Sub::COVERAGE_EXIT) == 24 && token(Sub::COVERAGE_EXIT) == "COVERAGE_EXIT");
static_assert(code(Sub::PREUPDATE) == 25 && token(Sub::PREUPDATE) == "PREUPDATE");
static_assert(token(static_cast<Sub>(0)) == "" && token(static_cast<Sub>(26)).empty());
static_assert(code(Form::RATIO) == 1 && token(Form::RATIO) == "RATIO");
static_assert(code(Form::RMS) == 2 && token(Form::RMS) == "RMS");
static_assert(code(Form::MEAN) == 3 && token(Form::MEAN) == "MEAN");
static_assert(code(Form::QUANT) == 4 && token(Form::QUANT) == "QUANT");
static_assert(code(Form::COUNT) == 5 && token(Form::COUNT) == "COUNT");
static_assert(code(Form::KM) == 6 && token(Form::KM) == "KM");
static_assert(code(Form::AJ) == 7 && token(Form::AJ) == "AJ");
static_assert(token(static_cast<Form>(0)) == "" && token(static_cast<Form>(8)).empty());
static_assert(code(Assoc::OWN) == 1 && token(Assoc::OWN) == "OWN");
static_assert(code(Assoc::OPPORTUNISTIC) == 2 && token(Assoc::OPPORTUNISTIC) == "OPPORTUNISTIC");
static_assert(token(static_cast<Assoc>(3)).empty());   // 3 reserved
static_assert(code(Assoc::NO_ASSOC) == 4 && token(Assoc::NO_ASSOC) == "NONE");
static_assert(code(Assoc::CONSUMED) == 5 && token(Assoc::CONSUMED) == "CONSUMED");
static_assert(token(static_cast<Assoc>(0)) == "" && token(static_cast<Assoc>(6)).empty());
static_assert(code(RunStatus::OK) == 1 && token(RunStatus::OK) == "OK");
static_assert(code(RunStatus::REJECTED) == 2 && token(RunStatus::REJECTED) == "REJECTED");
static_assert(code(RunStatus::ABORT_PLUGIN) == 3 && token(RunStatus::ABORT_PLUGIN) == "ABORT_PLUGIN");
static_assert(code(RunStatus::ABORT_NUMERIC) == 4 && token(RunStatus::ABORT_NUMERIC) == "ABORT_NUMERIC");
static_assert(code(RunStatus::ABORT_RESOURCE) == 5 && token(RunStatus::ABORT_RESOURCE) == "ABORT_RESOURCE");
static_assert(code(RunStatus::ABORT_IO) == 6 && token(RunStatus::ABORT_IO) == "ABORT_IO");
static_assert(code(RunStatus::ABORT_USER) == 7 && token(RunStatus::ABORT_USER) == "ABORT_USER");
static_assert(token(static_cast<RunStatus>(0)) == "" && token(static_cast<RunStatus>(8)).empty());

// --- 12.8.3: stream, rec code and name of every record -----------------------------------------
static_assert(TruthSampleRec::kRec == 1 && TruthSampleRec::kStream == sim::core::StreamId::TRUTH &&
              std::string_view(TruthSampleRec::kName) == "truth/SAMPLE");
static_assert(TruthSpawnRec::kRec == 2 && TruthSpawnRec::kStream == sim::core::StreamId::TRUTH &&
              std::string_view(TruthSpawnRec::kName) == "truth/SPAWN");
static_assert(TruthEndRec::kRec == 4 && TruthEndRec::kStream == sim::core::StreamId::TRUTH &&
              std::string_view(TruthEndRec::kName) == "truth/END");
static_assert(TimelineDwellRec::kRec == 1 && TimelineDwellRec::kStream == sim::core::StreamId::TIMELINE &&
              std::string_view(TimelineDwellRec::kName) == "timeline/DWELL");
static_assert(TimelineJobRec::kRec == 2 && TimelineJobRec::kStream == sim::core::StreamId::TIMELINE &&
              std::string_view(TimelineJobRec::kName) == "timeline/JOB");
static_assert(TimelineStopRec::kRec == 3 && TimelineStopRec::kStream == sim::core::StreamId::TIMELINE &&
              std::string_view(TimelineStopRec::kName) == "timeline/STOP");
static_assert(TimelineReservedRec::kRec == 4 && TimelineReservedRec::kStream == sim::core::StreamId::TIMELINE &&
              std::string_view(TimelineReservedRec::kName) == "timeline/RESERVED");
static_assert(TimelineCountRec::kRec == 5 && TimelineCountRec::kStream == sim::core::StreamId::TIMELINE &&
              std::string_view(TimelineCountRec::kName) == "timeline/COUNT");
static_assert(MeasDetRec::kRec == 1 && MeasDetRec::kStream == sim::core::StreamId::MEAS &&
              std::string_view(MeasDetRec::kName) == "meas/DET");
static_assert(MeasTruthRowRec::kRec == 2 && MeasTruthRowRec::kStream == sim::core::StreamId::MEAS &&
              std::string_view(MeasTruthRowRec::kName) == "meas/TRUTH_ROW");
static_assert(TrackInitRec::kRec == 1 && TrackInitRec::kStream == sim::core::StreamId::TRACK &&
              std::string_view(TrackInitRec::kName) == "track/INIT");
static_assert(TrackUpdateRec::kRec == 2 && TrackUpdateRec::kStream == sim::core::StreamId::TRACK &&
              std::string_view(TrackUpdateRec::kName) == "track/UPDATE");
static_assert(TrackMissRec::kRec == 3 && TrackMissRec::kStream == sim::core::StreamId::TRACK &&
              std::string_view(TrackMissRec::kName) == "track/MISS");
static_assert(TrackConfirmRec::kRec == 4 && TrackConfirmRec::kStream == sim::core::StreamId::TRACK &&
              std::string_view(TrackConfirmRec::kName) == "track/CONFIRM");
static_assert(TrackEndRec::kRec == 5 && TrackEndRec::kStream == sim::core::StreamId::TRACK &&
              std::string_view(TrackEndRec::kName) == "track/END");
static_assert(TrackInitStateRec::kRec == 6 && TrackInitStateRec::kStream == sim::core::StreamId::TRACK &&
              std::string_view(TrackInitStateRec::kName) == "track/INIT_STATE");
static_assert(EvalEventRec::kRec == 1 && EvalEventRec::kStream == sim::core::StreamId::EVAL &&
              std::string_view(EvalEventRec::kName) == "eval/EVENT");
static_assert(EvalTargetRec::kRec == 2 && EvalTargetRec::kStream == sim::core::StreamId::EVAL &&
              std::string_view(EvalTargetRec::kName) == "eval/TARGET");
static_assert(EvalMetricRec::kRec == 3 && EvalMetricRec::kStream == sim::core::StreamId::EVAL &&
              std::string_view(EvalMetricRec::kName) == "eval/METRIC");
static_assert(EvalQuantRec::kRec == 4 && EvalQuantRec::kStream == sim::core::StreamId::EVAL &&
              std::string_view(EvalQuantRec::kName) == "eval/QUANT");

TEST_CASE("CH12 12.8.3 field order: a different value in every field", "[records][layout]") {
  RecordBuffer b;
  {  // truth/SAMPLE
    TruthSampleRec r{};
    r.target_id = 1;
    r.t_us = 2;
    r.p_enu_m = {{3.5, 4.5, 5.5}};
    r.v_enu_mps = {{6.5, 7.5, 8.5}};
    r.a_enu_mps2 = {{9.5, 10.5, 11.5}};
    CHECK(hex(encode(r, b)) ==
          "01000100000002000000000000000000000000000c40000000000000124000000000000016400000000000001a400000"
          "000000001e400000000000002140000000000000234000000000000025400000000000002740");
  }
  {  // truth/SPAWN
    TruthSpawnRec r{};
    r.target_id = 1;
    r.t_us = 2;
    r.cls = static_cast<decltype(r.cls)>(3);
    r.rcs_mean_m2 = 4.5;
    r.p_enu_m = {{5.5, 6.5, 7.5}};
    r.v_enu_mps = {{8.5, 9.5, 10.5}};
    CHECK(hex(encode(r, b)) ==
          "02000100000002000000000000000300000000000000124000000000000016400000000000001a400000000000001e40"
          "000000000000214000000000000023400000000000002540");
  }
  {  // truth/END
    TruthEndRec r{};
    r.target_id = 1;
    r.t_us = 2;
    r.reason = static_cast<decltype(r.reason)>(3);
    CHECK(hex(encode(r, b)) ==
          "04000100000002000000000000000300");
  }
  {  // timeline/DWELL
    TimelineDwellRec r{};
    r.start_us = 1;
    r.end_us = 2;
    r.task_kind = static_cast<decltype(r.task_kind)>(3);
    r.track_id = 4;
    r.job_id = 5;
    r.idx = 6;
    r.k = 7;
    r.waveform = 8;
    r.combine = static_cast<decltype(r.combine)>(9);
    r.b_hat_rad = 10.5;
    r.e_hat_rad = 11.5;
    r.r_hat_m = 12.5;
    r.gate_half_m = 13.5;
    r.threshold_lin = 14.5;
    CHECK(hex(encode(r, b)) ==
          "010001000000000000000200000000000000030004000000050000000000000006070809000000000000002540000000"
          "000000274000000000000029400000000000002b400000000000002d40");
  }
  {  // timeline/JOB
    TimelineJobRec r{};
    r.t_us = 1;
    r.job_id = 2;
    r.task_kind = static_cast<decltype(r.task_kind)>(3);
    r.track_id = 4;
    r.state = static_cast<decltype(r.state)>(5);
    r.end_cause = static_cast<decltype(r.end_cause)>(6);
    r.release_us = 7;
    r.deadline_us = 8;
    r.start_us = 9;
    r.end_us = 10;
    r.k = 11;
    r.clamped = true;
    CHECK(hex(encode(r, b)) ==
          "020001000000000000000200000000000000030004000000050006000700000000000000080000000000000009000000"
          "000000000a000000000000000b01");
  }
  {  // timeline/STOP
    TimelineStopRec r{};
    r.start_us = 1;
    r.end_us = 2;
    r.stop_kind = static_cast<decltype(r.stop_kind)>(3);
    CHECK(hex(encode(r, b)) ==
          "0300010000000000000002000000000000000300");
  }
  {  // timeline/RESERVED
    TimelineReservedRec r{};
    r.start_us = 1;
    r.end_us = 2;
    r.block_no = 3;
    CHECK(hex(encode(r, b)) ==
          "0400010000000000000002000000000000000300000000000000");
  }
  {  // timeline/COUNT
    TimelineCountRec r{};
    r.plugin_index = 1;
    r.counter = "text2";
    r.value = 3.5;
    CHECK(hex(encode(r, b)) ==
          "0500010000000500000074657874320000000000000c40");
  }
  {  // meas/DET
    MeasDetRec r{};
    r.det_id = 1;
    r.start_us = 2;
    r.idx = 3;
    r.k_int = 4;
    r.bin = 5;
    r.snr_lin = 6.5;
    r.range_m = 7.5;
    r.b_rad = 8.5;
    r.e_rad = 9.5;
    r.r_b_lin = 10.5;
    r.r_e_lin = 11.5;
    r.sigma_r_m = 12.5;
    r.sigma_b_rad = 13.5;
    r.sigma_e_rad = 14.5;
    r.rho_be = 15.5;
    r.t_meas_us = 16;
    r.angle_src = static_cast<decltype(r.angle_src)>(17);
    r.domain_warn = true;
    r.provenance = 18;
    r.merged = false;
    r.false_alarm = true;
    r.n_contrib = 19;
    CHECK(hex(encode(r, b)) ==
          "0100010000000000000002000000000000000304050000000000000000001a400000000000001e400000000000002140"
          "00000000000023400000000000002540000000000000274000000000000029400000000000002b400000000000002d40"
          "0000000000002f40100000000000000011000112000000000113");
  }
  {  // meas/TRUTH_ROW
    MeasTruthRowRec r{};
    r.start_us = 1;
    r.idx = 2;
    r.target_id = 3;
    r.t_truth_us = 4;
    r.range_m = 5.5;
    r.b_rad = 6.5;
    r.e_rad = 7.5;
    r.vr_mps = 8.5;
    r.bin = 9;
    r.rcs_m2 = 10.5;
    r.snr_mean_lin = 11.5;
    r.snr_inst_lin = 12.5;
    r.sigma_lin = 13.5;
    r.pointing_loss_db = 14.5;
    r.scan_gain_db = 15.5;
    r.doppler_loss_db = 16.5;
    r.illum = 17;
    r.has_obs = true;
    r.obs_snr_lin = 18.5;
    CHECK(hex(encode(r, b)) ==
          "020001000000000000000203000000040000000000000000000000000016400000000000001a400000000000001e4000"
          "00000000002140090000000000000000002540000000000000274000000000000029400000000000002b400000000000"
          "002d400000000000002f40000000000080304011000000010000000000803240");
  }
  {  // track/INIT
    TrackInitRec r{};
    r.track_id = 1;
    r.t_us = 2;
    r.cause = static_cast<decltype(r.cause)>(3);
    r.source_id = 4;
    CHECK(hex(encode(r, b)) ==
          "010001000000020000000000000003000400000000000000");
  }
  {  // track/UPDATE
    TrackUpdateRec r{};
    r.track_id = 1;
    r.t_post_us = 2;
    r.det_id = 3;
    r.opportunistic = true;
    r.x = {{4.5, 5.5, 6.5, 7.5, 8.5, 9.5}};
    r.p_ut = {{10.5, 11.5, 12.5, 13.5, 14.5, 15.5, 16.5, 17.5, 18.5, 19.5, 20.5, 21.5, 22.5, 23.5, 24.5, 25.5, 26.5, 27.5, 28.5, 29.5, 30.5}};
    const double a1[] = {31.5, 32.5, 33.5};
    r.mu = a1;
    r.has_p = true;
    r.p_exist = 34.5;
    r.nis = 35.5;
    CHECK(hex(encode(r, b)) ==
          "0200010000000200000000000000030000000000000001000000000000124000000000000016400000000000001a4000"
          "00000000001e400000000000002140000000000000234000000000000025400000000000002740000000000000294000"
          "00000000002b400000000000002d400000000000002f4000000000008030400000000000803140000000000080324000"
          "000000008033400000000000803440000000000080354000000000008036400000000000803740000000000080384000"
          "000000008039400000000000803a400000000000803b400000000000803c400000000000803d400000000000803e4003"
          "0000000000803f4000000000004040400000000000c040400100000000004041400000000000c04140");
  }
  {  // track/MISS
    TrackMissRec r{};
    r.track_id = 1;
    r.t_us = 2;
    r.job_id = 3;
    r.has_p = true;
    r.p_exist = 4.5;
    r.pd_hat_used = 5.5;
    r.cons_miss = 6;
    CHECK(hex(encode(r, b)) ==
          "03000100000002000000000000000300000000000000010000000000001240000000000000164006000000");
  }
  {  // track/CONFIRM
    TrackConfirmRec r{};
    r.track_id = 1;
    r.t_us = 2;
    r.p_exist = 3.5;
    CHECK(hex(encode(r, b)) ==
          "04000100000002000000000000000000000000000c40");
  }
  {  // track/END
    TrackEndRec r{};
    r.track_id = 1;
    r.t_us = 2;
    r.reason = static_cast<decltype(r.reason)>(3);
    CHECK(hex(encode(r, b)) ==
          "05000100000002000000000000000300");
  }
  {  // track/INIT_STATE
    TrackInitStateRec r{};
    r.track_id = 1;
    r.t_post_us = 2;
    r.x = {{3.5, 4.5, 5.5, 6.5, 7.5, 8.5}};
    r.p_ut = {{9.5, 10.5, 11.5, 12.5, 13.5, 14.5, 15.5, 16.5, 17.5, 18.5, 19.5, 20.5, 21.5, 22.5, 23.5, 24.5, 25.5, 26.5, 27.5, 28.5, 29.5}};
    CHECK(hex(encode(r, b)) ==
          "06000100000002000000000000000000000000000c40000000000000124000000000000016400000000000001a400000"
          "000000001e40000000000000214000000000000023400000000000002540000000000000274000000000000029400000"
          "000000002b400000000000002d400000000000002f400000000000803040000000000080314000000000008032400000"
          "000000803340000000000080344000000000008035400000000000803640000000000080374000000000008038400000"
          "0000008039400000000000803a400000000000803b400000000000803c400000000000803d40");
  }
  {  // eval/EVENT
    EvalEventRec r{};
    r.t_us = 1;
    r.t_evt_us = 2;
    r.kind = static_cast<decltype(r.kind)>(3);
    r.target_id = 4;
    r.track_id = 5;
    r.cause = static_cast<decltype(r.cause)>(6);
    r.sub = static_cast<decltype(r.sub)>(7);
    r.sub_cov = static_cast<decltype(r.sub_cov)>(8);
    r.axes = 9;
    r.has_err = true;
    r.dr_m = 10.5;
    r.db_rad = 11.5;
    r.de_rad = 12.5;
    r.thb_rad = 13.5;
    r.the_rad = 14.5;
    r.dn = 15.5;
    r.swap_to = 16;
    CHECK(hex(encode(r, b)) ==
          "010001000000000000000200000000000000030004000000050000000600070008000901000000000000254000000000"
          "0000274000000000000029400000000000002b400000000000002d400000000000002f4010000000");
  }
  {  // eval/TARGET
    EvalTargetRec r{};
    r.target_id = 1;
    r.cls = static_cast<decltype(r.cls)>(2);
    r.class_id = "text3";
    r.weight = 4.5;
    r.decl_waveform = 5;
    r.rcs_mean_m2 = 6.5;
    r.t_spawn_us = 7;
    r.t_end_us = 8;
    r.end_reason = static_cast<decltype(r.end_reason)>(9);
    r.t_cue_us = 10;
    r.t_in_us = 11;
    r.t_out_g_us = 12;
    r.out_reason = static_cast<decltype(r.out_reason)>(13);
    r.state = static_cast<decltype(r.state)>(14);
    r.cause = static_cast<decltype(r.cause)>(15);
    r.sub = static_cast<decltype(r.sub)>(16);
    r.sub_cov = static_cast<decltype(r.sub_cov)>(17);
    r.t_evt_us = 18;
    r.primary_track_id = 19;
    r.t_conf_us = 20;
    r.t_mis_us = 21;
    r.n_swap = 22;
    r.t_f1_us = 23;
    r.t_del_us = 24;
    r.del_reason = static_cast<decltype(r.del_reason)>(25);
    r.lambda_del_us = 26;
    r.lambda_vis_us = 27;
    r.waste_time_us = 28;
    r.waste_energy_j = 29.5;
    r.tc = 30.5;
    r.n_acc = 31;
    r.sse_pos_m2 = 32.5;
    r.sse_vel_m2ps2 = 33.5;
    const double a1[] = {34.5, 35.5};
    r.sse_pos_man_m2 = a1;
    const std::int64_t a2[] = {36, 37};
    r.n_acc_man = a2;
    r.n_pt = 38;
    r.sse_ptr_m2 = 39.5;
    r.sse_ptx_m2 = 40.5;
    r.sum_nu = 41.5;
    r.sum_ploss_db = 42.5;
    r.sum_nees3 = 43.5;
    r.sum_nees6 = 44.5;
    r.n_nees = 45;
    r.sum_nis = 46.5;
    r.n_nis = 47;
    r.n_looks = 48;
    r.energy_j = 49.5;
    r.radar_time_s = 50.5;
    r.has_cost = true;
    r.e_bar_jps = 51.5;
    r.t_bar = 52.5;
    r.c1 = 53.5;
    r.c2 = 54.5;
    r.t_samp_s = 55.5;
    r.n_dl_miss = 56;
    r.n_pl = 57;
    const double a3[] = {58.5, 59.5};
    r.sse_vel_man_m2ps2 = a3;
    r.t_ref_us = 60;
    r.covexit_residual_us = 62;
    r.tc_any = 63.5;
    r.n_grid_cov = 64;
    r.n_lowelev = 65;
    r.sse_acc_m2ps4 = 66.5;
    r.n_grid = 67;
    r.sse_pos_grid_m2 = 68.5;
    r.sse_vel_grid_m2ps2 = 69.5;
    r.sse_acc_grid_m2ps4 = 70.5;
    r.n_man_on = 71;
    r.n_man_undet = 72;
    r.sum_lambda_man_us = 73;
    r.n_norow = 74;
    CHECK(hex(encode(r, b)) ==
          "02000100000002000500000074657874330000000000001240050000000000001a400700000000000000080000000000"
          "000009000a000000000000000b000000000000000c000000000000000d000e000f001000110012000000000000001300"
          "000014000000000000001500000000000000160000001700000000000000180000000000000019001a00000000000000"
          "1b000000000000001c000000000000000000000000803d400000000000803e401f000000000000000000000000404040"
          "0000000000c040400200000000004041400000000000c041402400000000000000250000000000000026000000000000"
          "000000000000c0434000000000004044400000000000c0444000000000004045400000000000c0454000000000004046"
          "402d0000000000000000000000004047402f0000000000000030000000000000000000000000c0484000000000004049"
          "40010000000000c049400000000000404a400000000000c04a400000000000404b400000000000c04b40380000003900"
          "00000000000000404d400000000000c04d403c000000000000003e000000000000000000000000c0"
          "4f40400000000000000041000000000000000000000000a0504043000000000000000000000000205140000000000060"
          "51400000000000a05140470000004800000049000000000000004a000000");
  }
  {  // eval/METRIC, a RATIO row
    EvalMetricRec r{};
    r.e = 1;
    r.metric = "text2";
    r.group = "text3";
    r.defined = true;
    r.n = 8;
    r.form = Form::RATIO;
    r.a = 5.5;
    r.b = 6.5;
    r.y = std::nullopt;   // empty cell
    CHECK(hex(encode(r, b)) ==
          "03000100000005000000746578743205000000746578743301000100000000000016400000000000001a400000000000"
          "0000000800000000000000");
  }
  {  // eval/METRIC, a MEAN row
    EvalMetricRec r{};
    r.e = 1;
    r.metric = "text2";
    r.group = "text3";
    r.defined = true;
    r.n = 8;
    r.form = Form::MEAN;
    r.a = std::nullopt;   // empty cell
    r.b = std::nullopt;
    r.y = 7.5;
    CHECK(hex(encode(r, b)) ==
          "030001000000050000007465787432050000007465787433030001000000000000000000000000000000000000000000"
          "001e400800000000000000");
  }
  {  // eval/QUANT
    EvalQuantRec r{};
    r.e = 1;
    const QuantPair q1[] = {{2.5, 3}, {4.5, 5}, {6.5, 7}};
    r.pairs = q1;
    CHECK(hex(encode(r, b)) ==
          "040001000000030000000000000000000440030000000000000000000000000012400500000000000000000000000000"
          "1a400700000000000000");
  }
}

TEST_CASE("E-NUM in every record kind: the first and the last real", "[records][layout]") {
  // The index is the position of the value among the reals of the record, in record order.
  RecordBuffer b;
  const double bad[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                        -std::numeric_limits<double>::infinity()};
  auto index_of = [&](const auto& rec, const char* where) -> long long {
    try {
      (void)encode(rec, b);
    } catch (const EncodeError& e) {
      return std::strcmp(e.where, where) == 0 && std::strcmp(e.rule, "NONFINITE") == 0 ? static_cast<long long>(e.index) : -2;
    }
    return -1;   // no E-NUM
  };
  for (double x : bad) {  // truth/SAMPLE: 9 reals
    TruthSampleRec r{};
    r.target_id = 1;
    r.t_us = 2;
    r.p_enu_m = {{3.5, 4.5, 5.5}};
    r.v_enu_mps = {{6.5, 7.5, 8.5}};
    r.a_enu_mps2 = {{9.5, 10.5, 11.5}};
    {
      auto t = r;
      t.p_enu_m.v[0] = x;
      CHECK(index_of(t, "truth/SAMPLE") == 0);   // p_enu_m[0]
    }
    {
      auto t = r;
      t.a_enu_mps2.v[2] = x;
      CHECK(index_of(t, "truth/SAMPLE") == 8);   // a_enu_mps2[2]
    }
  }
  for (double x : bad) {  // truth/SPAWN: 7 reals
    TruthSpawnRec r{};
    r.target_id = 1;
    r.t_us = 2;
    r.cls = static_cast<decltype(r.cls)>(3);
    r.rcs_mean_m2 = 4.5;
    r.p_enu_m = {{5.5, 6.5, 7.5}};
    r.v_enu_mps = {{8.5, 9.5, 10.5}};
    {
      auto t = r;
      t.rcs_mean_m2 = x;
      CHECK(index_of(t, "truth/SPAWN") == 0);   // rcs_mean_m2
    }
    {
      auto t = r;
      t.v_enu_mps.v[2] = x;
      CHECK(index_of(t, "truth/SPAWN") == 6);   // v_enu_mps[2]
    }
  }
  for (double x : bad) {  // timeline/DWELL: 5 reals
    TimelineDwellRec r{};
    r.start_us = 1;
    r.end_us = 2;
    r.task_kind = static_cast<decltype(r.task_kind)>(3);
    r.track_id = 4;
    r.job_id = 5;
    r.idx = 6;
    r.k = 7;
    r.waveform = 8;
    r.combine = static_cast<decltype(r.combine)>(9);
    r.b_hat_rad = 10.5;
    r.e_hat_rad = 11.5;
    r.r_hat_m = 12.5;
    r.gate_half_m = 13.5;
    r.threshold_lin = 14.5;
    {
      auto t = r;
      t.b_hat_rad = x;
      CHECK(index_of(t, "timeline/DWELL") == 0);   // b_hat_rad
    }
    {
      auto t = r;
      t.threshold_lin = x;
      CHECK(index_of(t, "timeline/DWELL") == 4);   // threshold_lin
    }
  }
  for (double x : bad) {  // timeline/COUNT: 1 reals
    TimelineCountRec r{};
    r.plugin_index = 1;
    r.counter = "text2";
    r.value = 3.5;
    {
      auto t = r;
      t.value = x;
      CHECK(index_of(t, "timeline/COUNT") == 0);   // value
    }
  }
  for (double x : bad) {  // meas/DET: 10 reals
    MeasDetRec r{};
    r.det_id = 1;
    r.start_us = 2;
    r.idx = 3;
    r.k_int = 4;
    r.bin = 5;
    r.snr_lin = 6.5;
    r.range_m = 7.5;
    r.b_rad = 8.5;
    r.e_rad = 9.5;
    r.r_b_lin = 10.5;
    r.r_e_lin = 11.5;
    r.sigma_r_m = 12.5;
    r.sigma_b_rad = 13.5;
    r.sigma_e_rad = 14.5;
    r.rho_be = 15.5;
    r.t_meas_us = 16;
    r.angle_src = static_cast<decltype(r.angle_src)>(17);
    r.domain_warn = true;
    r.provenance = 18;
    r.merged = false;
    r.false_alarm = true;
    r.n_contrib = 19;
    {
      auto t = r;
      t.snr_lin = x;
      CHECK(index_of(t, "meas/DET") == 0);   // snr_lin
    }
    {
      auto t = r;
      t.rho_be = x;
      CHECK(index_of(t, "meas/DET") == 9);   // rho_be
    }
  }
  for (double x : bad) {  // meas/TRUTH_ROW: 12 reals
    MeasTruthRowRec r{};
    r.start_us = 1;
    r.idx = 2;
    r.target_id = 3;
    r.t_truth_us = 4;
    r.range_m = 5.5;
    r.b_rad = 6.5;
    r.e_rad = 7.5;
    r.vr_mps = 8.5;
    r.bin = 9;
    r.rcs_m2 = 10.5;
    r.snr_mean_lin = 11.5;
    r.snr_inst_lin = 12.5;
    r.sigma_lin = 13.5;
    r.pointing_loss_db = 14.5;
    r.scan_gain_db = 15.5;
    r.doppler_loss_db = 16.5;
    r.illum = 17;
    r.has_obs = true;
    r.obs_snr_lin = 18.5;
    {
      auto t = r;
      t.range_m = x;
      CHECK(index_of(t, "meas/TRUTH_ROW") == 0);   // range_m
    }
    {
      auto t = r;
      t.obs_snr_lin = x;
      CHECK(index_of(t, "meas/TRUTH_ROW") == 11);   // obs_snr_lin
    }
  }
  for (double x : bad) {  // track/UPDATE: 32 reals
    TrackUpdateRec r{};
    r.track_id = 1;
    r.t_post_us = 2;
    r.det_id = 3;
    r.opportunistic = true;
    r.x = {{4.5, 5.5, 6.5, 7.5, 8.5, 9.5}};
    r.p_ut = {{10.5, 11.5, 12.5, 13.5, 14.5, 15.5, 16.5, 17.5, 18.5, 19.5, 20.5, 21.5, 22.5, 23.5, 24.5, 25.5, 26.5, 27.5, 28.5, 29.5, 30.5}};
    const double a1[] = {31.5, 32.5, 33.5};
    r.mu = a1;
    r.has_p = true;
    r.p_exist = 34.5;
    r.nis = 35.5;
    {
      auto t = r;
      t.x.v[0] = x;
      CHECK(index_of(t, "track/UPDATE") == 0);   // x[0]
    }
    {
      auto t = r;
      t.nis = x;
      CHECK(index_of(t, "track/UPDATE") == 31);   // nis
    }
  }
  for (double x : bad) {  // track/MISS: 2 reals
    TrackMissRec r{};
    r.track_id = 1;
    r.t_us = 2;
    r.job_id = 3;
    r.has_p = true;
    r.p_exist = 4.5;
    r.pd_hat_used = 5.5;
    r.cons_miss = 6;
    {
      auto t = r;
      t.p_exist = x;
      CHECK(index_of(t, "track/MISS") == 0);   // p_exist
    }
    {
      auto t = r;
      t.pd_hat_used = x;
      CHECK(index_of(t, "track/MISS") == 1);   // pd_hat_used
    }
  }
  for (double x : bad) {  // track/CONFIRM: 1 reals
    TrackConfirmRec r{};
    r.track_id = 1;
    r.t_us = 2;
    r.p_exist = 3.5;
    {
      auto t = r;
      t.p_exist = x;
      CHECK(index_of(t, "track/CONFIRM") == 0);   // p_exist
    }
  }
  for (double x : bad) {  // track/INIT_STATE: 27 reals
    TrackInitStateRec r{};
    r.track_id = 1;
    r.t_post_us = 2;
    r.x = {{3.5, 4.5, 5.5, 6.5, 7.5, 8.5}};
    r.p_ut = {{9.5, 10.5, 11.5, 12.5, 13.5, 14.5, 15.5, 16.5, 17.5, 18.5, 19.5, 20.5, 21.5, 22.5, 23.5, 24.5, 25.5, 26.5, 27.5, 28.5, 29.5}};
    {
      auto t = r;
      t.x.v[0] = x;
      CHECK(index_of(t, "track/INIT_STATE") == 0);   // x[0]
    }
    {
      auto t = r;
      t.p_ut[20] = x;
      CHECK(index_of(t, "track/INIT_STATE") == 26);   // P_ut[20]
    }
  }
  for (double x : bad) {  // eval/EVENT: 6 reals
    EvalEventRec r{};
    r.t_us = 1;
    r.t_evt_us = 2;
    r.kind = static_cast<decltype(r.kind)>(3);
    r.target_id = 4;
    r.track_id = 5;
    r.cause = static_cast<decltype(r.cause)>(6);
    r.sub = static_cast<decltype(r.sub)>(7);
    r.sub_cov = static_cast<decltype(r.sub_cov)>(8);
    r.axes = 9;
    r.has_err = true;
    r.dr_m = 10.5;
    r.db_rad = 11.5;
    r.de_rad = 12.5;
    r.thb_rad = 13.5;
    r.the_rad = 14.5;
    r.dn = 15.5;
    r.swap_to = 16;
    {
      auto t = r;
      t.dr_m = x;
      CHECK(index_of(t, "eval/EVENT") == 0);   // dr_m
    }
    {
      auto t = r;
      t.dn = x;
      CHECK(index_of(t, "eval/EVENT") == 5);   // dn
    }
  }
  for (double x : bad) {  // eval/TARGET: 29 reals
    EvalTargetRec r{};
    r.target_id = 1;
    r.cls = static_cast<decltype(r.cls)>(2);
    r.class_id = "text3";
    r.weight = 4.5;
    r.decl_waveform = 5;
    r.rcs_mean_m2 = 6.5;
    r.t_spawn_us = 7;
    r.t_end_us = 8;
    r.end_reason = static_cast<decltype(r.end_reason)>(9);
    r.t_cue_us = 10;
    r.t_in_us = 11;
    r.t_out_g_us = 12;
    r.out_reason = static_cast<decltype(r.out_reason)>(13);
    r.state = static_cast<decltype(r.state)>(14);
    r.cause = static_cast<decltype(r.cause)>(15);
    r.sub = static_cast<decltype(r.sub)>(16);
    r.sub_cov = static_cast<decltype(r.sub_cov)>(17);
    r.t_evt_us = 18;
    r.primary_track_id = 19;
    r.t_conf_us = 20;
    r.t_mis_us = 21;
    r.n_swap = 22;
    r.t_f1_us = 23;
    r.t_del_us = 24;
    r.del_reason = static_cast<decltype(r.del_reason)>(25);
    r.lambda_del_us = 26;
    r.lambda_vis_us = 27;
    r.waste_time_us = 28;
    r.waste_energy_j = 29.5;
    r.tc = 30.5;
    r.n_acc = 31;
    r.sse_pos_m2 = 32.5;
    r.sse_vel_m2ps2 = 33.5;
    const double a1[] = {34.5, 35.5};
    r.sse_pos_man_m2 = a1;
    const std::int64_t a2[] = {36, 37};
    r.n_acc_man = a2;
    r.n_pt = 38;
    r.sse_ptr_m2 = 39.5;
    r.sse_ptx_m2 = 40.5;
    r.sum_nu = 41.5;
    r.sum_ploss_db = 42.5;
    r.sum_nees3 = 43.5;
    r.sum_nees6 = 44.5;
    r.n_nees = 45;
    r.sum_nis = 46.5;
    r.n_nis = 47;
    r.n_looks = 48;
    r.energy_j = 49.5;
    r.radar_time_s = 50.5;
    r.has_cost = true;
    r.e_bar_jps = 51.5;
    r.t_bar = 52.5;
    r.c1 = 53.5;
    r.c2 = 54.5;
    r.t_samp_s = 55.5;
    r.n_dl_miss = 56;
    r.n_pl = 57;
    const double a3[] = {58.5, 59.5};
    r.sse_vel_man_m2ps2 = a3;
    r.t_ref_us = 60;
    r.covexit_residual_us = 62;
    r.tc_any = 63.5;
    r.n_grid_cov = 64;
    r.n_lowelev = 65;
    r.sse_acc_m2ps4 = 66.5;
    r.n_grid = 67;
    r.sse_pos_grid_m2 = 68.5;
    r.sse_vel_grid_m2ps2 = 69.5;
    r.sse_acc_grid_m2ps4 = 70.5;
    r.n_man_on = 71;
    r.n_man_undet = 72;
    r.sum_lambda_man_us = 73;
    r.n_norow = 74;
    {
      auto t = r;
      t.weight = x;
      CHECK(index_of(t, "eval/TARGET") == 0);   // weight
    }
    {
      auto t = r;
      t.sse_acc_grid_m2ps4 = x;
      CHECK(index_of(t, "eval/TARGET") == 28);   // sse_acc_grid_m2ps4
    }
  }
  for (double x : bad) {  // eval/METRIC, a RATIO row: 3 reals
    EvalMetricRec r{};
    r.e = 1;
    r.metric = "text2";
    r.group = "text3";
    r.defined = true;
    r.n = 8;
    r.form = Form::RATIO;
    r.a = 5.5;
    r.b = 6.5;
    r.y = std::nullopt;   // empty cell
    {
      auto t = r;
      t.a = x;
      CHECK(index_of(t, "eval/METRIC") == 0);   // a
    }
    {
      auto t = r;
      t.b = x;
      CHECK(index_of(t, "eval/METRIC") == 1);   // b
    }
  }
  for (double x : bad) {  // eval/METRIC, a MEAN row: 3 reals
    EvalMetricRec r{};
    r.e = 1;
    r.metric = "text2";
    r.group = "text3";
    r.defined = true;
    r.n = 8;
    r.form = Form::MEAN;
    r.a = std::nullopt;   // empty cell
    r.b = std::nullopt;
    r.y = 7.5;
    {
      auto t = r;
      t.y = x;
      CHECK(index_of(t, "eval/METRIC") == 2);   // y
    }
  }
  for (double x : bad) {  // eval/QUANT: 3 reals
    EvalQuantRec r{};
    r.e = 1;
    const QuantPair q1[] = {{2.5, 3}, {4.5, 5}, {6.5, 7}};
    r.pairs = q1;
    {
      auto t = r;
      QuantPair qq[] = {q1[0], q1[1], q1[2]};
      qq[0].value = x;
      t.pairs = qq;
      CHECK(index_of(t, "eval/QUANT") == 0);   // pairs[0]
    }
    {
      auto t = r;
      QuantPair qq[] = {q1[0], q1[1], q1[2]};
      qq[2].value = x;
      t.pairs = qq;
      CHECK(index_of(t, "eval/QUANT") == 2);   // pairs[2]
    }
  }
}

TEST_CASE("branches the other record tests do not reach", "[records][layout]") {
  using sim::core::StreamId;
  using sim::hash::RecordHasher;
  using sim::hash::StreamHasher;
  RecordBuffer b;
  // RecordHasher::stream names the stream it returns.
  RecordHasher h;
  const std::byte one[] = {std::byte{7}};
  h.add(StreamId::MEAS, one);
  CHECK(h.stream(StreamId::MEAS).records() == 1);
  CHECK(h.stream(StreamId::TRUTH).records() == 0);
  CHECK(h.stream(StreamId::MEAS).digest() == h.summary().streams[2].digest);
  CHECK(h.stream(StreamId::EVAL).digest() == h.summary().streams[4].digest);
  CHECK_THROWS_AS(h.stream(static_cast<StreamId>(5)), std::out_of_range);
  // A zero-length record is a frame of four zero bytes.
  const std::uint8_t expect[] = {6, 0, 0, 0, 'm', 'e', 'a', 's', '/', '1', 1, 0, 0, 0, 7, 0, 0, 0, 0};
  h.add(StreamId::MEAS, {});
  CHECK(h.stream(StreamId::MEAS).bytes() == sizeof expect);
  CHECK(h.stream(StreamId::MEAS).digest().hex() == sim::hash::to_hex(sim::hash::sha256(expect)));
  // Head record limits.
  CHECK_THROWS_AS(StreamHasher(std::string(59, 'x'), 1), std::length_error);
  CHECK(StreamHasher(std::string(58, 'x'), 65535).bytes() == 4 + 58 + 1 + 5);
  // Count fields at their u8 limit.
  const std::vector<double> d255(255, 1.0), d256(256, 1.0);
  const std::vector<std::int64_t> i255(255, 1), i256(256, 1);
  EvalTargetRec t{};
  t.sse_pos_man_m2 = d255;
  t.n_acc_man = i255;
  t.sse_vel_man_m2ps2 = d255;
  CHECK(encode(t, b).size() == 449 + 24 * 255);
  t.sse_pos_man_m2 = d256;
  t.n_acc_man = i256;
  t.sse_vel_man_m2ps2 = d256;
  CHECK_THROWS_AS(encode(t, b), std::length_error);
  TrackUpdateRec u{};
  u.mu = d255;
  CHECK(encode(u, b).size() == 257 + 8 * 255);
  // QUANT: -0.0 and +0.0 are the same value; a string keeps its UTF-8 bytes (3 + 2 + 4 bytes here).
  const QuantPair zeros[] = {{-0.0, 1}, {0.0, 1}};
  CHECK_THROWS_AS(encode(EvalQuantRec{1, zeros}, b), std::invalid_argument);
  CHECK(hex(encode(TimelineCountRec{1, "\xED\x91\x9C\xC3\xA9\xF0\x9D\x9B\x91", 2.5}, b)) ==
        "0500" "01000000" "09000000" "ed919cc3a9f09d9b91" "0000000000000440");
}
