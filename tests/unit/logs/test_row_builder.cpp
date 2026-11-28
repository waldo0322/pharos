// SPDX-License-Identifier: MIT
// tests/unit/logs/test_row_builder.cpp. Typed row builders of core/records/row_builder.hpp: column and file safety,
// completeness, the events.csv table (CH12 12.3.2) and the row keys of the multi-producer files.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <optional>
#include <variant>

#include "core/records/row_builder.hpp"

namespace rec = sim::core::records;
namespace cols = rec::cols;
using sim::core::Cell;
using sim::core::Source;

namespace {

template <class T>
bool holds(const Cell& c, const T& v) {
  const T* p = std::get_if<T>(&c);
  return p != nullptr && *p == v;
}
bool empty(const Cell& c) { return std::holds_alternative<std::monostate>(c); }

}  // namespace

// A column handle of another file, or a value of another type, does not compile.
template <class Cells, class Column, class V>
concept CanSet = requires(Cells& c, Column col, V v) { c.set(col, v); };
template <class Cells, class Column>
concept CanSetMissing = requires(Cells& c, Column col) { c.set_missing(col); };
using LooksCells = rec::RowCells<cols::Looks>;
static_assert(CanSet<LooksCells, decltype(cols::looks::job_id), unsigned>);
static_assert(!CanSet<LooksCells, decltype(cols::dwells::job_id), unsigned>);         // another file's column
static_assert(!CanSet<LooksCells, decltype(cols::looks::aim_r_m), std::string_view>);   // a real column
static_assert(!CanSet<LooksCells, decltype(cols::looks::job_id), bool>);
static_assert(!CanSetMissing<LooksCells, decltype(cols::looks::job_id)>);              // not nullable
static_assert(CanSetMissing<LooksCells, decltype(cols::looks::track_id)>);
static_assert(CanSet<LooksCells, decltype(cols::looks::task_kind), rec::TaskKind>);
static_assert(!CanSet<LooksCells, decltype(cols::looks::task_kind), double>);

TEST_CASE("RowCells: typed cells, complete views and parts", "[logs][builder]") {
  rec::RowCells<cols::Tracks> c;
  c.set(cols::tracks::track_id, sim::TrackId{12});
  c.set(cols::tracks::init_cause, rec::InitCause::CUE);
  c.set(cols::tracks::t_create_us, sim::Time{1000});
  c.set_missing(cols::tracks::t_confirm_us);
  CHECK(holds(c.cell(2), std::int64_t{12}));
  CHECK(holds(c.cell(3), std::string_view("CUE")));
  CHECK(empty(c.cell(5)));
  const sim::core::RowPart p = c.part(cols::tracks::track_id, cols::tracks::t_confirm_us);
  CHECK(p.first_col == 2);
  CHECK(p.cells.size() == 4);
  CHECK_THROWS_AS(c.part(cols::tracks::track_id, cols::tracks::t_end_us), rec::RowBuildError);   // 6 unset
  CHECK_THROWS_AS(c.view(), rec::RowBuildError);
  c.fill_missing();   // the remaining nullable columns; t_end_us and more are not nullable
  CHECK_THROWS_AS(c.view(), rec::RowBuildError);

  rec::RowCells<cols::Quant> q;
  q.set(cols::quant::e, 28u);
  q.set(cols::quant::value, -998000.0);
  q.set(cols::quant::count, std::uint64_t{2});
  const sim::core::RowView v = q.view();
  CHECK(v.file == "quant.csv");
  REQUIRE(v.cells.size() == 4);
  CHECK(empty(v.cells[0]));   // run: written by the bus
  CHECK(holds(v.cells[1], std::int64_t{28}));
  CHECK(holds(v.cells[3], std::int64_t{2}));
}

TEST_CASE("RowCells: range checks, optional values, NaN as no value", "[logs][builder]") {
  rec::RowCells<cols::Looks> c;
  CHECK_THROWS_AS(c.set(cols::looks::job_id, -1), rec::RowBuildError);   // negative into uint64
  CHECK_THROWS_AS(c.set(cols::looks::look_no, std::numeric_limits<std::uint64_t>::max()), rec::RowBuildError);
  CHECK_THROWS_AS(c.set(cols::looks::run, 1), rec::RowBuildError);       // column 1 belongs to the bus
  c.set(cols::looks::look_no, std::optional<std::int64_t>{});
  CHECK(empty(c.cell(5)));
  c.set(cols::looks::look_no, std::optional<std::int64_t>{3});
  CHECK(holds(c.cell(5), std::int64_t{3}));
  c.set_nan_missing(cols::looks::y0_lin, std::numeric_limits<double>::quiet_NaN());
  CHECK((c.is_set(41) && empty(c.cell(41))));
  c.set_nan_missing(cols::looks::y1_lin, 2.5);
  CHECK(holds(c.cell(42), 2.5));
  c.set_if(cols::looks::next_k, false, 2);
  CHECK(empty(c.cell(23)));
  c.set_missing_range(cols::looks::detected, cols::looks::delete_reason);   // 38 - 97 are nullable
  CHECK(c.is_set(97));
  CHECK_THROWS_AS(c.set_missing_range(cols::looks::job_id, cols::looks::task_kind), rec::RowBuildError);
}

TEST_CASE("EventRow: queue class and source from the CH12 12.3.2 table", "[logs][builder]") {
  rec::EventRow r(rec::Event::TRACK_INIT, 1'000'000);
  r.track(1).reason(rec::token(rec::InitCause::CUE)).i1(0);
  const sim::core::RowView v = r.view();
  REQUIRE(v.cells.size() == 17);
  CHECK(holds(v.cells[1], std::int64_t{1'000'000}));
  CHECK(holds(v.cells[2], std::string_view("TRACK_INIT")));
  CHECK(holds(v.cells[3], std::int64_t{5}));            // qclass of TRACK_INIT
  CHECK(holds(v.cells[4], std::string_view("TRACK_MGMT")));
  CHECK(empty(v.cells[5]));
  CHECK(holds(v.cells[6], std::int64_t{1}));
  CHECK(holds(v.cells[9], std::string_view("CUE")));
  CHECK(holds(v.cells[11], std::int64_t{0}));

  rec::EventRow d(rec::Event::TRACK_DELETE, 5);
  d.f1_nan_missing(std::nan(""));
  CHECK(empty(d.view().cells[3]));                       // record event: qclass empty
  CHECK(empty(d.view().cells[13]));

  CHECK_THROWS_AS(rec::EventRow(rec::Event::CUE, 0, Source::TRACKER), rec::RowBuildError);   // CUE is TARGET_SIM
  CHECK_THROWS_AS(rec::EventRow(rec::Event::RUN_ERROR, 0), rec::RowBuildError);               // needs its source
  CHECK_NOTHROW(rec::EventRow(rec::Event::RUN_ERROR, 0, Source::SENSOR));
  CHECK(rec::find_event("PDEST_UPDATE") == rec::Event::PDEST_UPDATE);
  CHECK(rec::token(rec::Event::RUN_ERROR) == "ERROR");
  CHECK_FALSE(rec::find_event("TM_TICK").has_value());   // queue events written under other names (12.3.1)
}

TEST_CASE("WarnArgs: source and ID cells; the bus fills the rest", "[logs][builder]") {
  rec::WarnArgs w(Source::SENSOR);
  w.job(9).i1(2'000'000).i2(7).tag("MDL-RAD-MULTITGT-v1");
  const sim::core::RowView v = w.view();
  REQUIRE(v.cells.size() == 17);
  CHECK(holds(v.cells[4], std::string_view("SENSOR")));
  CHECK(holds(v.cells[7], std::uint64_t{9}));
  CHECK(holds(v.cells[16], std::string_view("MDL-RAD-MULTITGT-v1")));
  CHECK(empty(v.cells[5]));
  CHECK(empty(v.cells[10]));
}

TEST_CASE("row keys of the multi-producer files", "[logs][builder]") {
  constexpr sim::DwellKey d{2'000'000, 1};
  constexpr sim::core::RowKey a = rec::looks_key(2, 1);
  static_assert(a.job == 2 && a.track == 1 && a.dwell.start_us == 0 && a.seq == 0);
  constexpr sim::core::RowKey t = rec::dwell_truth_key(2, 1, d, 0);
  static_assert(t.seq == 1 && t.dwell.idx == 1);
  static_assert(rec::dwell_truth_key(2, 1, d, 0xFFFFFFFFu).seq == 0x100000000ull);
  static_assert(rec::detection_key(42).seq == 42 && rec::detection_key(42).job == 0);
  static_assert(rec::update_key(3, 42).track == 3 && rec::update_key(3, 42).seq == 42);
  static_assert(rec::tracks_key(5).track == 5 && rec::tracks_key(5).job == 0);
}
