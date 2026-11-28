// SPDX-License-Identifier: MIT
// tests/unit/logs/test_row_assembler.cpp. Multi-producer rows of CH12 12.0.3 (CH02 2.4.4 RowKey): parts by
// RowKey, double and missing columns, dwells.csv truth rows, string copies.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "core/errors.hpp"
#include "core/records/row_builder.hpp"
#include "log/row_assembler.hpp"
#include "logs_test_util.hpp"

namespace rec = sim::core::records;
namespace cols = rec::cols;
namespace fid = sim::core::file_id;
using logs_test::OwnedCell;
using sim::log::RowAssembler;

namespace {

struct Collect {
  std::vector<std::vector<OwnedCell>> rows;
  RowAssembler::Emit fn() {
    return [this](std::span<const sim::core::Cell> c) { rows.push_back(logs_test::own(c)); };
  }
};

using logs_test::rule_of;

template <class T>
bool is(const OwnedCell& c, const T& v) {
  const T* p = std::get_if<T>(&c);
  return p != nullptr && *p == v;
}
bool empty(const OwnedCell& c) { return std::holds_alternative<std::monostate>(c); }

}  // namespace

TEST_CASE("assembler: tracks.csv from two producers, run column filled", "[logs][assembler]") {
  RowAssembler a(7);
  rec::RowCells<cols::Tracks> tm;   // track management: 2 - 20 and 32
  tm.set(cols::tracks::track_id, 1);
  tm.set(cols::tracks::init_cause, rec::InitCause::CUE);
  tm.set(cols::tracks::t_create_us, 1000000);
  tm.set(cols::tracks::t_confirm_us, 1001000);
  tm.set(cols::tracks::t_end_us, 4000000);
  tm.set(cols::tracks::end_reason, rec::TrackEndReason::SCENARIO_END);
  tm.set(cols::tracks::end_status, rec::TrackStatus::CONFIRMED);
  for (auto c : {cols::tracks::n_looks, cols::tracks::n_hits, cols::tracks::n_misses, cols::tracks::n_opp,
                 cols::tracks::n_cancelled, cols::tracks::n_discarded, cols::tracks::max_cons_miss}) {
    tm.set(c, 1);
  }
  tm.set(cols::tracks::max_interval_us, 1000000);
  tm.set(cols::tracks::mean_interval_us, 1e6);
  tm.set(cols::tracks::beam_us, 5000);
  tm.set(cols::tracks::energy_j, 468.0);
  tm.set(cols::tracks::p_exist_end, 0.9);
  std::string cls = "aircraft";
  tm.set(cols::tracks::class_id, cls);
  const auto key = rec::tracks_key(1);
  a.add(fid::kTracks, key, tm.part(cols::tracks::track_id, cols::tracks::p_exist_end), 0);
  a.add(fid::kTracks, key, tm.part(cols::tracks::class_id), 0);
  cls = "XXXXXXXX";   // the assembler keeps its own copy
  CHECK(a.open_rows() == 1);
  CHECK(rule_of([&] {
          Collect c;
          a.close(fid::kTracks, key, 5, c.fn());
        }).starts_with("INTERNAL:tracks.csv bind_target_id: column unset at row_close"));

  rec::RowCells<cols::Tracks> ev;   // evaluator: 21 - 31
  ev.set(cols::tracks::bind_target_id, 0);
  ev.set(cols::tracks::track_role, rec::TrackRole::PRIMARY);
  ev.set_missing(cols::tracks::t_mis_us);
  ev.set(cols::tracks::n_swap, 0);
  ev.set(cols::tracks::target_state, rec::EvalState::CENSORED);
  ev.set(cols::tracks::target_cause, rec::Cause::NONE);
  ev.set(cols::tracks::target_sub, "SCENARIO_END");
  ev.set(cols::tracks::target_t_evt_us, 4000000);
  ev.set(cols::tracks::rmse_pos_m, 0.75);
  ev.set(cols::tracks::rmse_vel_mps, 0.5);
  ev.set(cols::tracks::n_err, 2);
  a.add(fid::kTracks, key, ev.part(cols::tracks::bind_target_id, cols::tracks::n_err), 0);
  CHECK(rule_of([&] { a.add(fid::kTracks, key, ev.part(cols::tracks::n_err), 9); })
            .starts_with("INTERNAL:tracks.csv n_err: column sent twice"));
  Collect c;
  a.close(fid::kTracks, key, 0, c.fn());
  REQUIRE(c.rows.size() == 1);
  const auto& r = c.rows[0];
  REQUIRE(r.size() == 32);
  CHECK(is(r[0], std::int64_t{7}));
  CHECK(is(r[2], std::string("CUE")));
  CHECK(empty(r[22]));
  CHECK(is(r[31], std::string("aircraft")));
  CHECK(a.open_rows() == 0);
  CHECK(rule_of([&] { a.close(fid::kTracks, key, 0, c.fn()); }).starts_with("INTERNAL:tracks.csv row_close of a key"));
}

TEST_CASE("assembler: protocol violations are E-RES INTERNAL", "[logs][assembler]") {
  RowAssembler a(1);
  rec::RowCells<cols::Quant> q;
  q.set(cols::quant::e, 1);
  CHECK(rule_of([&] { a.add(fid::kQuant, rec::looks_key(1, 1), q.part(cols::quant::e), 0); })
            .starts_with("INTERNAL:quant.csv row_part on a file without"));
  rec::RowCells<cols::Dwells> d;
  d.set(cols::dwells::n_rows, 3);   // assembler column: not a dwell producer column
  CHECK(rule_of([&] {
          a.add(fid::kDwells, rec::dwell_key(1, 1, {0, 0}), d.part(cols::dwells::n_rows), 0);
        }).starts_with("INTERNAL:dwells.csv dwell part outside"));
  d.set(cols::dwells::truth_target_id, 3);
  CHECK(rule_of([&] {
          a.add(fid::kDwells, rec::dwell_truth_key(1, 1, {0, 0}, 3), d.part(cols::dwells::truth_target_id), 0);
        }).starts_with("INTERNAL:dwells.csv truth-row part outside"));
  CHECK(rule_of([&] {
          Collect c;
          a.close(fid::kDwells, rec::dwell_truth_key(1, 1, {0, 0}, 3), 0, c.fn());
        }).starts_with("INTERNAL:dwells.csv row_close of a dwell needs seq 0"));
}

namespace {

void dwell_part(RowAssembler& a, const sim::core::RowKey& k, std::int64_t start) {
  rec::RowCells<cols::Dwells> d;
  d.set(cols::dwells::start_us, start);
  d.set(cols::dwells::end_us, start + 1000);
  d.set(cols::dwells::idx, 0);
  d.set(cols::dwells::k, 1);
  d.set(cols::dwells::look_start_us, start);
  d.set(cols::dwells::task_kind, rec::TaskKind::TRACK);
  d.set(cols::dwells::track_id, 1);
  d.set(cols::dwells::job_id, 2u);
  d.set(cols::dwells::waveform, 8);
  d.set(cols::dwells::combine, rec::Combine::NCI);
  for (auto c : {cols::dwells::b_hat_rad, cols::dwells::e_hat_rad, cols::dwells::r_hat_m, cols::dwells::gate_half_m,
                 cols::dwells::threshold_lin}) {
    d.set(c, 1.0);
  }
  a.add(fid::kDwells, k, d.part(cols::dwells::start_us, cols::dwells::threshold_lin), 0);   // dispatcher
  rec::RowCells<cols::Dwells> s;
  s.set(cols::dwells::energy_j, 93.6);
  s.set(cols::dwells::n_bins_gate, 19);
  s.set(cols::dwells::n_bins_computed, 1);
  s.set(cols::dwells::n_det, 0);
  a.add(fid::kDwells, k, s.part(cols::dwells::energy_j, cols::dwells::n_det), 0);   // sensor
}

void truth_parts(RowAssembler& a, const sim::core::RowKey& k, std::uint32_t target, bool bound) {
  const sim::core::RowKey tk = rec::dwell_truth_key(k.job, k.track, k.dwell, target);
  rec::RowCells<cols::Dwells> s;   // sensor: 25 - 45 (rule 1)
  s.set(cols::dwells::truth_in_gate, true);
  s.set_missing(cols::dwells::truth_gate_reason);
  s.set(cols::dwells::truth_t_us, k.dwell.start_us);
  s.set_missing_range(cols::dwells::truth_range_m, cols::dwells::truth_merged);
  a.add(fid::kDwells, tk, s.part(cols::dwells::truth_in_gate, cols::dwells::truth_merged), 0);
  rec::RowCells<cols::Dwells> rc;   // run assembler: 24
  rc.set(cols::dwells::truth_bound, bound);
  a.add(fid::kDwells, tk, rc.part(cols::dwells::truth_bound), 0);
}

}  // namespace

TEST_CASE("assembler: dwells.csv truth rows in TargetId order, n_rows, row, truth_target_id", "[logs][assembler]") {
  RowAssembler a(3);
  const auto k = rec::dwell_key(2, 1, {2'000'000, 0});
  dwell_part(a, k, 2'000'000);
  truth_parts(a, k, 5, false);
  truth_parts(a, k, 0, true);
  CHECK(a.open_rows() == 1);
  Collect c;
  a.close(fid::kDwells, k, 0, c.fn());
  REQUIRE(c.rows.size() == 2);
  for (std::size_t i = 0; i < 2; ++i) {
    INFO("row " << i);
    CHECK(is(c.rows[i][0], std::int64_t{3}));
    CHECK(is(c.rows[i][1], std::int64_t{2'000'000}));
    CHECK(is(c.rows[i][20], std::int64_t{2}));                         // n_rows
    CHECK(is(c.rows[i][21], static_cast<std::int64_t>(i)));            // row
  }
  CHECK(is(c.rows[0][22], std::int64_t{0}));   // truth_target_id ascending
  CHECK(is(c.rows[1][22], std::int64_t{5}));
  CHECK(is(c.rows[0][23], true));
  CHECK(is(c.rows[1][23], false));
  CHECK(a.open_rows() == 0);

  // A dwell without truth rows: one row, n_rows = 0, row = 0, every truth column empty.
  const auto k2 = rec::dwell_key(3, 0, {3'000'000, 0});
  dwell_part(a, k2, 3'000'000);
  Collect c2;
  a.close(fid::kDwells, k2, 0, c2.fn());
  REQUIRE(c2.rows.size() == 1);
  CHECK(is(c2.rows[0][20], std::int64_t{0}));
  CHECK(is(c2.rows[0][21], std::int64_t{0}));
  for (std::size_t col = 22; col < 45; ++col) CHECK(empty(c2.rows[0][col]));

  // A truth row whose column 24 never came.
  const auto k3 = rec::dwell_key(4, 1, {4'000'000, 0});
  dwell_part(a, k3, 4'000'000);
  rec::RowCells<cols::Dwells> s;
  s.set(cols::dwells::truth_in_gate, true);
  a.add(fid::kDwells, rec::dwell_truth_key(4, 1, {4'000'000, 0}, 1), s.part(cols::dwells::truth_in_gate), 0);
  CHECK(rule_of([&] {
          Collect c3;
          a.close(fid::kDwells, k3, 0, c3.fn());
        }).starts_with("INTERNAL:dwells.csv truth_bound: column unset"));
  a.clear();
  CHECK(a.open_rows() == 0);
}

TEST_CASE("assembler: detections.csv and updates.csv keys", "[logs][assembler]") {
  RowAssembler a(1);
  rec::RowCells<cols::Detections> t;   // tracker: 24 - 25
  t.set(cols::detections::assoc, rec::Assoc::OWN);
  t.set(cols::detections::assoc_track_id, 1);
  a.add(fid::kDetections, rec::detection_key(2), t.part(cols::detections::assoc, cols::detections::assoc_track_id),
        0);
  a.add(fid::kDetections, rec::detection_key(3), t.part(cols::detections::assoc, cols::detections::assoc_track_id),
        0);
  CHECK(a.open_rows() == 2);
  rec::RowCells<cols::Updates> u;
  u.set(cols::updates::nees3, 0.0125);
  a.add(fid::kUpdates, rec::update_key(1, 2), u.part(cols::updates::nees3), 0);
  a.add(fid::kUpdates, rec::update_key(4, 2), u.part(cols::updates::nees3), 0);   // other track, same detection
  CHECK(a.open_rows() == 4);
}
