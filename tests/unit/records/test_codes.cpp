// SPDX-License-Identifier: MIT
// CH12 12.8.1 streams and MAJOR numbers, the 12.8.2 code table, the 12.8.3 "no value" encodings,
// EQ-12-005, StreamId (CH02 2.4.4) and RowView (CH12 12.11.1).
#include "core/records/codes.hpp"  // first: the header must be self-contained

#include <variant>

#include <catch2/catch_test_macros.hpp>

#include "core/records/row_view.hpp"
#include "core/records/stream_id.hpp"
#include "core/records/track_records.hpp"

using namespace sim::core::records;
using sim::core::StreamId;

TEST_CASE("CH12 12.8.1 streams, order and MAJOR", "[records][codes]") {
  CHECK(sim::core::stream_index(StreamId::TRUTH) == 0);
  CHECK(sim::core::stream_index(StreamId::EVAL) == 4);
  CHECK(stream_name(StreamId::TRUTH) == "truth");
  CHECK(stream_name(StreamId::TIMELINE) == "timeline");
  CHECK(stream_name(StreamId::MEAS) == "meas");
  CHECK(stream_name(StreamId::TRACK) == "track");
  CHECK(stream_name(StreamId::EVAL) == "eval");
  for (std::uint16_t m : kStreamMajor) CHECK(m == 1);
  // An id outside the five streams has no name and no MAJOR (no read past the tables).
  static_assert(stream_name(static_cast<StreamId>(5)).empty() && stream_major(static_cast<StreamId>(5)) == 0);
  CHECK(stream_name(static_cast<StreamId>(255)).empty());
  CHECK(stream_major(static_cast<StreamId>(255)) == 0);
}

TEST_CASE("CH12 12.8.2 codes", "[records][codes]") {
  CHECK(code(TaskKind::TRACK) == 1);
  CHECK(code(TaskKind::OVERHEAD) == 6);
  CHECK(code(Combine::BLAIR_OR) == 1);
  CHECK(code(Combine::NCI) == 2);
  CHECK(code(JobState::DONE) == 1);
  CHECK(code(JobState::RELEASED) == 5);
  CHECK(code(JobState::RUNNING) == 6);
  CHECK(code(JobEndCause::SCENARIO_END) == 4);
  // Reserved codes (CH12 12.8.2): stop_kind 2, angle_src 2, init_cause 2, target_class 2, truth_end_reason 2,
  // out_reason 5, sub 18 and assoc 3 have no token and are not reused.
  CHECK(code(StopKind::DECISION) == 1);
  CHECK(token(static_cast<StopKind>(2)).empty());
  CHECK(code(AngleSrc::MONOPULSE) == 1);
  CHECK(token(static_cast<AngleSrc>(2)).empty());
  CHECK(code(InitCause::CUE) == 1);
  CHECK(token(static_cast<InitCause>(2)).empty());
  CHECK(token(static_cast<Assoc>(3)).empty());
  CHECK(code(TrackEndReason::INIT_FAIL) == 9);
  CHECK(code(TrackEndReason::SCENARIO_END) == 10);
  CHECK(code(TrackStatus::CONFIRMED) == 2);
  CHECK(code(TrackRole::UNCONFIRMED) == 4);
  CHECK(code(TargetClass::AIRCRAFT) == 1);
  CHECK(token(static_cast<TargetClass>(2)).empty());
  CHECK(code(TruthEndReason::SCENARIO_END) == 3);
  CHECK(token(static_cast<TruthEndReason>(2)).empty());
  CHECK(token(static_cast<OutReason>(5)).empty());
  CHECK(token(static_cast<Sub>(18)).empty());
  CHECK(code(CovReason::EARTH_BLOCK) == 3);
  CHECK(code(GateReason::RANGE_GATE) == 5);
  CHECK(code(OutReason::SCENARIO_END) == 6);
  CHECK(code(EvalKind::EVAL_EXCLUDE) == 7);
  CHECK(code(EvalState::EXCLUDED) == 3);
  CHECK(code(Cause::NONE) == 0);
  CHECK(code(Cause::F3) == 5);
  CHECK(code(Sub::SCENARIO_END) == 19);
  CHECK(code(Sub::PREUPDATE) == 25);
  CHECK(code(Form::AJ) == 7);
  CHECK(code(Assoc::NO_ASSOC) == 4);
  CHECK(code(Assoc::CONSUMED) == 5);
  CHECK(code(RunStatus::ABORT_USER) == 7);
  CHECK(kAxisB == 1);
  CHECK(kAxisE == 2);
  CHECK(kAxisR == 4);
  CHECK(kAxisA == 8);
}

TEST_CASE("CH12 12.8.2 tokens", "[records][codes]") {
  CHECK(token(Combine::BLAIR_OR) == "BLAIR-OR");
  CHECK(token(TaskKind::NONE).empty());
  CHECK(token(Cause::NONE) == "NONE");
  CHECK(token(Cause::F2A) == "F2A");
  CHECK(token(Assoc::NO_ASSOC) == "NONE");
  CHECK(token(Sub::COVEXIT_PRED) == "COVEXIT_PRED");
  CHECK(token(Sub::PREUPDATE) == "PREUPDATE");
  CHECK(token(TrackEndReason::COVERAGE_EXIT) == "COVERAGE_EXIT");
  CHECK(token(OutReason::TRUTH_END) == "TRUTH_END");
  CHECK(token(EvalKind::EVAL_SWAP) == "EVAL_SWAP");
  CHECK(token(JobState::CANCELLED) == "CANCELLED");
  CHECK(token(RunStatus::ABORT_NUMERIC) == "ABORT_NUMERIC");
  CHECK(token(static_cast<Sub>(26)).empty());   // outside the table
  CHECK(axes_text(0).empty());
  CHECK(axes_text(kAxisB | kAxisA) == "BA");
  CHECK(axes_text(kAxisA | kAxisR | kAxisE | kAxisB) == "BERA");
}

TEST_CASE("CH12 12.8.3 no-value encodings", "[records][codes]") {
  CHECK(kNoTrack == 0);
  CHECK(kNoTarget == 0xFFFFFFFFu);
  CHECK(kNoDetection == 0);
  CHECK(kNoJob == 0);
  CHECK(kNoTimeUs == -1);
}

TEST_CASE("EQ-12-005 upper-triangle index", "[records][codes]") {
  CHECK(ut_index(0, 0) == 0);
  CHECK(ut_index(0, 5) == 5);
  CHECK(ut_index(1, 1) == 6);
  CHECK(ut_index(5, 5) == 20);
  int expect = 0;
  for (int i = 0; i < 6; ++i)
    for (int j = i; j < 6; ++j) CHECK(ut_index(i, j) == expect++);   // row-major over i <= j
}

TEST_CASE("RowView of CH12 12.11.1", "[records][codes]") {
  const sim::core::Cell cells[] = {sim::core::Cell{}, std::int64_t{7}, std::uint64_t{8}, 1.5, true,
                                   std::string_view("OK")};
  const sim::core::RowView row{"summary.csv", cells};
  CHECK(row.cells.size() == 6);
  CHECK(std::holds_alternative<std::monostate>(row.cells[0]));
  CHECK(std::get<std::string_view>(row.cells[5]) == "OK");
}
