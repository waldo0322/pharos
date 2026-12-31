// SPDX-License-Identifier: MIT
// EVENTS model (CH13 13.2.10): minimum levels, the live / replay row rule, the operator-view row and column rules
// (REQ-GUI-022, the EVENTS part of the TST-GUI-016 dump check), filters, text search, cell text and exact copy
// (REQ-GUI-045), and the incremental row list.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

#include "gui/model/strings.hpp"
#include "gui/panels/tables/event_table.hpp"
#include "gui/panels/tables/table_common.hpp"
#include "unit/gui_tables/table_fixtures.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;
using display::Quantity;

namespace {

// A run's worth of rows from every source, with the columns CH12 12.3.2 fills.
struct Log {
  tt::Fixture f;
  Log() {
    f.add_event({.t_us = 0, .event = "RUN_START", .source = "ENGINE", .tag = "SCN-TABLES-TEST"});
    f.add_event({.t_us = 0, .event = "CFG_WARNING", .source = "ENGINE", .target = 4, .reason = "CFG_TARGET_LATE_CUE",
                 .code = "W-UNCUED", .tag = "target[ac1].cue"});
    f.add_event({.t_us = 500'000, .event = "TRUTH_SPAWN", .source = "TARGET_SIM", .qclass = 1, .target = 1,
                 .tag = "aircraft", .f1 = 2.0});
    f.add_event({.t_us = 700'000, .event = "CUE", .source = "TARGET_SIM", .qclass = 5, .target = 1, .i1 = 1,
                 .f1 = 135'865.942, .f2 = 0.5235987755982988, .f3 = 0.0277});
    f.add_event({.t_us = 1'000'000, .event = "TRACK_INIT", .source = "TRACK_MGMT", .qclass = 5, .track = 1,
                 .reason = "CUE", .i1 = 1});
    f.add_event({.t_us = 1'200'000, .event = "WARNING", .source = "SENSOR", .job = 12, .code = "W-SAMEBIN",
                 .tag = "MDL-RAD-MULTITGT-v1", .i1 = 1'190'000, .i2 = 77});
    // Supply a target on purpose to check that the operator view hides it for sensor warnings.
    f.add_event({.t_us = 1'300'000, .event = "WARNING", .source = "SENSOR", .target = 1, .job = 13, .det = 5,
                 .code = "W-MONODOMAIN", .tag = "MDL-RAD-MONOPULSE-v1"});
    f.add_event({.t_us = 1'400'000, .event = "WARNING", .source = "EVALUATOR", .target = 1, .track = 1, .code = "W-NEESPD"});
    f.add_event({.t_us = 2'000'000, .event = "DEADLINE_MISS", .source = "DISPATCHER", .track = 1, .job = 14,
                 .i1 = 1500, .i2 = 12'000'000});
    f.add_event({.t_us = 2'100'000, .event = "STOP_START", .source = "DISPATCHER", .reason = "DECISION", .i1 = 2'150'000});
    f.add_event({.t_us = 2'200'000, .event = "LOOK_END", .source = "DISPATCHER", .track = 1, .job = 15, .i1 = 2'190'000,
                 .i2 = -250});
    f.add_event({.t_us = 3'000'000, .event = "TRACK_DELETE", .source = "TRACK_MGMT", .track = 1, .reason = "EXISTENCE",
                 .i1 = 3, .f1 = 0.99996, .f2 = 150.25, .f3 = 0.4});
    f.add_event({.t_us = 3'500'000, .event = "PLUGIN_ERROR", .source = "PLUGIN", .reason = "BAD_ARGUMENT",
                 .code = "E-PLG", .tag = "on_look_complete:request_look", .i1 = 0});
    f.add_event({.t_us = 4'000'000, .event = "TRUTH_END", .source = "TARGET_SIM", .qclass = 1, .target = 1,
                 .reason = "DECLARED_END"});
    f.add_event({.t_us = 5'000'000, .event = "SCENARIO_END", .source = "ENGINE", .qclass = 9, .i1 = 3, .i2 = 2});
  }
  const RecordStore& events() const { return f.stores[Ring::EVENT]; }
  const Cell* row(std::size_t i) const { return events().row(i); }
  const StringTable& s() const { return f.stores.strings; }
  std::vector<std::string> names(const EventView& v, const EventFilter& flt = {}) const {
    EventIndex ix;
    ix.update(events(), s(), v, flt);
    std::vector<std::string> out;
    for (std::size_t k = 0; k < ix.size(); ++k) {
      const Cell* r = events().row(*find_row(events(), ix.entry(k).seq));
      out.emplace_back(s().text(r[kEvEvent]));
    }
    return out;
  }
};

using V = std::vector<std::string>;

}  // namespace

TEST_CASE("minimum level of a row (CH12 12.3.2) and console_level", "[gui_tables][events]") {
  CHECK(event_min_level("RUN_START", "") == 1);
  CHECK(event_min_level("CUE", "") == 1);
  CHECK(event_min_level("DEADLINE_MISS", "") == 2);
  CHECK(event_min_level("STOP_START", "") == 2);
  CHECK(event_min_level("DECISION_REPORT", "") == 2);
  CHECK(event_min_level("LOOK_END", "") == 3);
  CHECK(event_min_level("TRACK_UPDATE", "") == 3);
  CHECK(event_min_level("PDEST_UPDATE", "") == 3);
  CHECK(event_min_level("WARNING", "W-HIGHLOAD") == 1);
  CHECK(event_min_level("WARNING", "W-SAMEBIN") == 3);
  CHECK(event_min_level("WARNING", "W-MONODOMAIN") == 3);
  CHECK(event_min_level("WARNING", "W-BACKPRED") == 3);
  CHECK(event_min_level("WARNING", "W-NUMBOUND") == 3);
  CHECK(event_min_level("NOT_AN_EVENT", "") == 1);
  CHECK(console_level_number(ConsoleLevel::L1) == 1);
  CHECK(console_level_number(ConsoleLevel::L2) == 2);
  CHECK(console_level_number(ConsoleLevel::L3) == 3);
}

TEST_CASE("live rows up to console_level; replay shows every row (13.2.10, 13.1.4)", "[gui_tables][events]") {
  Log g;
  const EventView l1{.truth_shown = true, .replay = false, .console_level = 1};
  const EventView l2{.truth_shown = true, .replay = false, .console_level = 2};
  const EventView l3{.truth_shown = true, .replay = false, .console_level = 3};
  const EventView rp{.truth_shown = true, .replay = true, .console_level = 1};
  CHECK(g.names(l1) == V{"RUN_START", "CFG_WARNING", "TRUTH_SPAWN", "CUE", "TRACK_INIT", "WARNING", "TRACK_DELETE",
                         "PLUGIN_ERROR", "TRUTH_END", "SCENARIO_END"});  // the EVALUATOR W-NEESPD warning is L1
  CHECK(g.names(l2) == V{"RUN_START", "CFG_WARNING", "TRUTH_SPAWN", "CUE", "TRACK_INIT", "WARNING", "DEADLINE_MISS",
                         "STOP_START", "TRACK_DELETE", "PLUGIN_ERROR", "TRUTH_END", "SCENARIO_END"});
  CHECK(g.names(l3).size() == 15);
  CHECK(g.names(rp).size() == 15);
  // view model: live level from the applied GuiParams values, replay from the source
  ViewModel vm = g.f.view(0, false);
  CHECK(event_view_of(vm).console_level == 2);
  CHECK_FALSE(event_view_of(vm).replay);
  g.f.gui.console_level = ConsoleLevel::L3;
  CHECK(event_view_of(g.f.view(0, true)).console_level == 3);
  CHECK(event_view_of(g.f.view(0, true, GuiState::REPLAY, 0, ViewSource::REPLAY)).replay);
}

TEST_CASE("operator view: the 13.2.10 row and column rules (REQ-GUI-022 EVENTS part)", "[gui_tables][events]") {
  Log g;
  const EventView op{.truth_shown = false, .replay = true, .console_level = 3};
  EventIndex ix;
  ix.update(g.events(), g.s(), op, {});
  // TRUTH_SPAWN, TRUTH_END, the EVALUATOR warning and W-SAMEBIN are gone; W-MONODOMAIN stays.
  CHECK(g.names(op) == V{"RUN_START", "CFG_WARNING", "CUE", "TRACK_INIT", "WARNING", "DEADLINE_MISS", "STOP_START",
                         "LOOK_END", "TRACK_DELETE", "PLUGIN_ERROR", "SCENARIO_END"});
  int target_filled = 0;
  for (std::size_t k = 0; k < ix.size(); ++k) {
    const Cell* r = g.events().row(*find_row(g.events(), ix.entry(k).seq));
    const EventRowView rv = ix.view_of(k);
    const std::string_view ev = g.s().text(r[kEvEvent]);
    const std::string_view src = g.s().text(r[kEvSource]);
    CHECK(src != "EVALUATOR");
    CHECK((src != "TARGET_SIM" || ev == "CUE"));
    if (!cell_empty(r[kEvCode])) CHECK(g.s().text(r[kEvCode]) != "W-SAMEBIN");
    const auto dump = event_dump_row(r, rv, g.s());
    REQUIRE(dump.size() == 17);
    CHECK(dump[kEvTarget].first == "target_id");
    if (src == "TARGET_SIM" || src == "SENSOR") CHECK(dump[kEvTarget].second.empty());
    if (!dump[kEvTarget].second.empty()) ++target_filled;
    if (ev == "CUE") {  // only the cue measurement: i1, f1 - f3
      CHECK(dump[kEvI1].second == "1");
      CHECK(dump[kEvF1].second == "135865.942");
      CHECK(dump[kEvF2].second == "0.5235987755982988");
      CHECK(dump[kEvF3].second == "0.0277");
      CHECK(dump[kEvQclass].second == "5");
      CHECK(rv.blanked(kEvTarget));
    }
    if (ev == "SCENARIO_END") {  // live target count blanked, live track count shown
      CHECK(dump[kEvI1].second.empty());
      CHECK(dump[kEvI2].second == "2");
    }
  }
  CHECK(target_filled == 1);  // the ENGINE CFG_WARNING of a target check (scenario input, CH12 12.3.1)
  // The analyst view shows every row and every column.
  const EventView an{.truth_shown = true, .replay = true, .console_level = 3};
  for (std::size_t i = 0; i < g.events().size(); ++i) {
    const EventRowView rv = event_row_view(g.row(i), g.s(), an);
    CHECK(rv.visible);
    CHECK(rv.blank == 0u);
  }
  // Filter choices come from the rows the view shows: no truth event names in the operator view.
  CHECK(std::find(ix.event_names().begin(), ix.event_names().end(), "TRUTH_SPAWN") == ix.event_names().end());
  CHECK(std::find(ix.codes().begin(), ix.codes().end(), "W-SAMEBIN") == ix.codes().end());
  CHECK(std::find(ix.codes().begin(), ix.codes().end(), "W-MONODOMAIN") != ix.codes().end());
}

TEST_CASE("operator view hides a row whose strings have not arrived (13.3b.6)", "[gui_tables][events]") {
  StringTable none;
  std::vector<Cell> row(17);
  for (std::size_t i = 0; i < row.size(); ++i) row[i] = empty_cell_for(kRingColumnTypes[ring_index(Ring::EVENT)][i]);
  row[kEvEvent] = cell_string(3);
  row[kEvSource] = cell_string(4);
  row[kEvTarget] = cell_int(9);
  CHECK_FALSE(event_row_view(row.data(), none, EventView{.truth_shown = false, .replay = true}).visible);
  CHECK(event_row_view(row.data(), none, EventView{.truth_shown = true, .replay = true}).visible);
}

TEST_CASE("filters: event, source, track, job, class, text search", "[gui_tables][events]") {
  Log g;
  const EventView all{.truth_shown = true, .replay = true, .console_level = 3};
  CHECK(g.names(all, {.event = "WARNING"}) == V{"WARNING", "WARNING", "WARNING"});
  CHECK(g.names(all, {.source = "DISPATCHER"}) == V{"DEADLINE_MISS", "STOP_START", "LOOK_END"});
  CHECK(g.names(all, {.track = 1}) == V{"TRACK_INIT", "WARNING", "DEADLINE_MISS", "LOOK_END", "TRACK_DELETE"});
  CHECK(g.names(all, {.job = 13}) == V{"WARNING"});
  CHECK(g.names(all, {.cls = EventFilter::Class::ANY_WARNING}) == V{"CFG_WARNING", "WARNING", "WARNING", "WARNING"});
  CHECK(g.names(all, {.cls = EventFilter::Class::ANY_ERROR}) == V{"PLUGIN_ERROR"});
  CHECK(g.names(all, {.cls = EventFilter::Class::ONE, .code = "W-SAMEBIN"}) == V{"WARNING"});
  CHECK(g.names(all, {.text = "existence"}) == V{"TRACK_DELETE"});        // reason, any case
  CHECK(g.names(all, {.text = "monopulse"}) == V{"WARNING"});             // tag
  CHECK(g.names(all, {.text = "dispatch"}) == V{"DEADLINE_MISS", "STOP_START", "LOOK_END"});  // source
  CHECK(g.names(all, {.text = "1500"}).empty());                         // numbers are not text
  CHECK(g.names(all, {.source = "DISPATCHER", .track = 1}) == V{"DEADLINE_MISS", "LOOK_END"});
  // Blanked columns never match: the CUE row's track/target are blank, the SAMEBIN row is gone.
  const EventView op{.truth_shown = false, .replay = true, .console_level = 3};
  CHECK(g.names(op, {.text = "multitgt"}).empty());
  CHECK(g.names(all, {.text = "multitgt"}) == V{"WARNING"});
  CHECK(EventFilter{}.empty());
  CHECK_FALSE(EventFilter{.text = "x"}.empty());
}

TEST_CASE("cell text by the event's argument units; exact copy is the CSV text (REQ-GUI-045)", "[gui_tables][events]") {
  Log g;
  const EventRowView all{};
  const auto text = [&](std::size_t i, int c) { return event_cell_text(g.row(i), c, all, g.s()); };
  const auto copy = [&](std::size_t i, int c) { return event_cell_copy(g.row(i), c, all, g.s()).text; };
  CHECK(text(3, kEvTime) == "0.700");
  CHECK(copy(3, kEvTime) == "700000");
  CHECK(text(3, kEvF1) == "135.866 km");
  CHECK(text(3, kEvF2) == "30.000 deg");
  CHECK(text(3, kEvF3) == "1.587 deg");
  CHECK(text(3, kEvI1) == "1");          // cue_id: a count, no unit
  CHECK(copy(3, kEvF1) == "135865.942");
  CHECK(text(8, kEvI1) == "1.500 ms");   // DEADLINE_MISS lateness
  CHECK(text(8, kEvI2) == "12.000 s"); // and deadline
  CHECK(copy(8, kEvI2) == "12000000");
  CHECK(text(10, kEvI2) == "-0.250 ms");  // LOOK_END lateness (early)
  CHECK(copy(11, kEvF1) == "0.99996");
  CHECK(text(11, kEvF1) == "> 0.9999");    // TRACK_DELETE existence probability
  CHECK(text(11, kEvF2) == "150.2 m");    // sigma_r: 150.25 is exactly half way and binary64 holds it exactly
  CHECK(text(11, kEvF3) == "0.400");      // normalised angle sigma, beamwidths, no unit
  CHECK(text(5, kEvI1) == "1.190 s");  // W-SAMEBIN dwell start
  CHECK(text(5, kEvI2) == "77");          // and bin
  CHECK(text(2, kEvF1) == "2 m\xC2\xB2"); // TRUTH_SPAWN mean RCS
  CHECK(text(0, kEvTag) == "SCN-TABLES-TEST");
  CHECK(text(0, kEvTarget).empty());      // empty cell: empty, never 0
  CHECK(copy(0, kEvTarget).empty());
  CHECK(text(6, kEvJob) == "13");
  CHECK(copy(6, kEvDet) == "5");
  CHECK(copy(5, kEvF1).empty());
  CHECK(event_arg_kind("CUE", "", kEvF2).quantity == Quantity::ANGLE);
  CHECK(event_arg_kind("JOB_REQUEST", "", kEvI2).quantity == Quantity::TIME);
  CHECK(event_arg_kind("JOB_REQUEST", "", kEvF3).quantity == Quantity::PLAIN);
  CHECK(event_arg_kind("DECISION_REPORT", "", kEvI2).quantity == Quantity::DURATION);
  CHECK(event_arg_kind("PDEST_UPDATE", "", kEvF2).quantity == Quantity::DECIBEL);
  CHECK(event_arg_kind("UNKNOWN", "", kEvI1).quantity == Quantity::COUNT);
  CHECK(event_arg_kind("UNKNOWN", "", kEvF1).quantity == Quantity::PLAIN);
  CHECK(event_column_head(kEvTime) == "Time (s)");
  CHECK(event_column_head(kEvEvent) == "Event");
  CHECK(event_column_head(kEvTag) == "Tag");
  CHECK(event_column_head(kEvF1) == "Value 1");
  CHECK(event_column_head(kEvI2, "JOB_REQUEST") == "Deadline");
  CHECK(event_column_head(kEvI2, "JOB_RELEASE") == "Dwells per look");
  CHECK(event_argument_unit(kEvI2, "JOB_REQUEST") == "µs");
  CHECK(event_argument_unit(kEvI2, "JOB_RELEASE") == "dwells");
  CHECK(event_argument_unit(kEvF1, "WARNING").empty());
  // A blanked cell shows and copies empty.
  const EventRowView op = event_row_view(g.row(3), g.s(), EventView{.truth_shown = false, .replay = true});
  CHECK(event_cell_text(g.row(3), kEvTarget, op, g.s()).empty());
  CHECK(event_cell_copy(g.row(3), kEvTarget, op, g.s()).text.empty());
}

TEST_CASE("The dwell length and the range of a job's events have names and units", "[gui_tables][events]") {
  tt::Fixture f;
  f.add_event({.t_us = 1'000, .event = "JOB_REQUEST", .track = 3, .job = 5, .tag = "TRACK", .i1 = 200'000,
               .i2 = 900'000, .f1 = 1500.0, .f2 = 160'020.25});
  f.add_event({.t_us = 2'000, .event = "JOB_UPDATE", .track = 3, .job = 5, .i1 = 300'000, .i2 = 900'000,
               .f1 = 2000.0, .f2 = 210'000.0});
  f.add_event({.t_us = 300'000, .event = "LOOK_START", .track = 3, .job = 5, .tag = "TRACK", .i1 = 2,
               .i2 = 300'100, .f1 = 2000.0});
  f.add_event({.t_us = 400'000, .event = "JOB_REQUEST", .track = 3, .job = 6, .tag = "TRACK", .i1 = 500'000,
               .i2 = 900'000});  // recorded without a dwell length
  const EventRowView all{};
  const auto text = [&](std::size_t i, int c) {
    return event_cell_text(f.stores[Ring::EVENT].row(i), c, all, f.stores.strings);
  };
  CHECK(text(0, kEvF1) == "1.500 ms");
  CHECK(text(0, kEvF2) == "160.020 km");
  CHECK(text(1, kEvF1) == "2.000 ms");
  CHECK(text(1, kEvF2) == "210.000 km");
  CHECK(text(2, kEvF1) == "2.000 ms");
  CHECK(text(3, kEvF1).empty());
  CHECK(text(3, kEvF2).empty());
  for (const char* event : {"JOB_REQUEST", "JOB_UPDATE", "LOOK_START"})
    CHECK(event_column_head(kEvF1, event) == "Dwell length");
  for (const char* event : {"JOB_REQUEST", "JOB_UPDATE"})
    CHECK(event_column_head(kEvF2, event) == "Predicted range");
}

TEST_CASE("pointing warnings by their CH12 12.3.2 meanings: W-POINTRMIN t_p, W-POINTFOV bearing and elevation",
          "[gui_tables][events]") {
  tt::Fixture f;
  f.add_event({.t_us = 600'000, .event = "WARNING", .source = "DISPATCHER", .track = 2, .job = 21,
               .code = "W-POINTRMIN", .tag = "MDL-RRM-POINTING-v1", .i1 = 500'000});
  f.add_event({.t_us = 700'000, .event = "WARNING", .source = "DISPATCHER", .track = 2, .job = 22,
               .code = "W-POINTFOV", .tag = "MDL-RRM-POINTING-v1", .f1 = 0.5235987755982988, .f2 = -0.0277});
  const RecordStore& ev = f.stores[Ring::EVENT];
  const StringTable& s = f.stores.strings;
  const EventRowView all{};
  CHECK(event_arg_kind("WARNING", "W-POINTRMIN", kEvI1).quantity == Quantity::TIME);
  CHECK(event_arg_kind("WARNING", "W-POINTFOV", kEvF1).quantity == Quantity::ANGLE);
  CHECK(event_arg_kind("WARNING", "W-POINTFOV", kEvF2).quantity == Quantity::ANGLE);
  CHECK(event_arg_kind("WARNING", "W-POINTFOV", kEvF3).quantity == Quantity::PLAIN);
  CHECK(event_arg_kind("WARNING", "W-PLG", kEvI1).quantity == Quantity::COUNT);   // plug-in index, a count
  // t_p = 500 000 us in seconds (EQ-13-020), 30 deg = pi / 6 rad and -0.0277 rad = -1.587 deg (3 decimals, 13.4.4).
  CHECK(event_cell_text(ev.row(0), kEvI1, all, s) == "0.500 s");
  CHECK(event_cell_text(ev.row(1), kEvF1, all, s) == "30.000 deg");
  CHECK(event_cell_text(ev.row(1), kEvF2, all, s) == "-1.587 deg");
  // The exact copy keeps the recorded values.
  CHECK(event_cell_copy(ev.row(0), kEvI1, all, s).text == "500000");
  CHECK(event_cell_copy(ev.row(1), kEvF1, all, s).text == "0.5235987755982988");
  CHECK(event_cell_copy(ev.row(1), kEvF2, all, s).text == "-0.0277");
}

TEST_CASE("row list: rows added as they arrive, rebuilt on a filter change, cap drops leave from the front", "[gui_tables][events]") {
  tt::Fixture f;
  f.stores[Ring::EVENT].reset(Ring::EVENT, 5);  // cap 5 rows
  const EventView v{.truth_shown = true, .replay = false, .console_level = 2};
  EventIndex ix;
  for (int i = 0; i < 3; ++i) f.add_event({.t_us = i * 1000, .event = "DEADLINE_MISS", .source = "DISPATCHER", .track = i});
  ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
  CHECK(ix.size() == 3);
  CHECK(ix.built_for(f.stores[Ring::EVENT], v, {}));
  CHECK_FALSE(ix.built_for(f.stores[Ring::EVENT], v, {.track = 1}));
  f.add_event({.t_us = 3000, .event = "LOOK_END", .source = "DISPATCHER", .track = 1});  // L3: hidden at L2
  f.add_event({.t_us = 4000, .event = "DEADLINE_MISS", .source = "DISPATCHER", .track = 1});
  ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
  CHECK(ix.size() == 4);
  f.add_event({.t_us = 5000, .event = "STOP_START", .source = "DISPATCHER"});
  f.add_event({.t_us = 6000, .event = "STOP_END", .source = "DISPATCHER"});  // the store drops rows 1 and 2
  ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
  CHECK(ix.size() == 4);  // rows 3, 5, 6, 7 (row 4 is L3)
  CHECK(ix.entry(0).seq == 3);
  CHECK(ix.first_at_or_after(f.stores[Ring::EVENT], 4500) == 2);
  CHECK(ix.first_at_or_after(f.stores[Ring::EVENT], 0) == 0);
  CHECK(ix.first_at_or_after(f.stores[Ring::EVENT], 99'000) == ix.size());
  CHECK(ix.position_of(5) == std::optional<std::size_t>(1));
  CHECK_FALSE(ix.position_of(4).has_value());
  ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {.track = 1});  // filter change: rebuilt
  CHECK(ix.size() == 1);
  CHECK(ix.entry(0).seq == 5);
  CHECK(ix.event_names() == std::vector<std::string>{"DEADLINE_MISS", "STOP_END", "STOP_START"});
  // A new run: the store starts again.
  f.stores[Ring::EVENT].reset(Ring::EVENT, 5);
  std::vector<Cell> row(17);
  for (std::size_t i = 0; i < row.size(); ++i) row[i] = empty_cell_for(kRingColumnTypes[ring_index(Ring::EVENT)][i]);
  row[kEvEvent] = f.str("RUN_START");
  row[kEvSource] = f.str("ENGINE");
  row[kEvTime] = cell_int(0);
  f.stores[Ring::EVENT].append(1, row.data());
  ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
  CHECK(ix.size() == 1);
  CHECK(ix.event_names() == std::vector<std::string>{"RUN_START"});
}

TEST_CASE("An event waits for its name until it arrives or the run ends", "[gui_tables][events]") {
  tt::Fixture f;
  const EventView v{.truth_shown = true, .replay = false, .console_level = 3};
  EventIndex ix;
  f.add_event({.t_us = 1000, .event = "DEADLINE_MISS", .source = "DISPATCHER", .track = 1});
  const Cell source = f.str("DISPATCHER");
  const Cell known = f.str("TRACK_INIT");
  const Cell late = known + 1;  // the index of the next new name
  const std::string_view types = kRingColumnTypes[ring_index(Ring::EVENT)];
  std::vector<Cell> row(types.size());
  for (std::size_t i = 0; i < row.size(); ++i) row[i] = empty_cell_for(types[i]);
  row[kEvRun] = cell_int(0);
  row[kEvSource] = cell_string(source);
  row[kEvEvent] = cell_string(late);  // the name of this event has not arrived
  row[kEvTime] = cell_int(2000);
  f.stores[Ring::EVENT].append(2, row.data());
  row[kEvEvent] = cell_string(known);
  row[kEvTime] = cell_int(3000);
  f.stores[Ring::EVENT].append(3, row.data());
  for (int repeat = 0; repeat < 2; ++repeat) {
    ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
    REQUIRE(ix.size() == 1);
    CHECK(ix.entry(0).seq == 1);
    CHECK(ix.event_names() == std::vector<std::string>{"DEADLINE_MISS"});
  }
  SECTION("The name arrives in the next publication") {
    REQUIRE(f.str("TRACK_DELETE") == late);
    ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
    REQUIRE(ix.size() == 3);
    CHECK(ix.event_names() == V{"DEADLINE_MISS", "TRACK_DELETE", "TRACK_INIT"});
  }
  SECTION("The last publication lacks the name") {
    f.stores.strings.close();
    ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
    REQUIRE(ix.size() == 3);
    const Cell* second = f.stores[Ring::EVENT].row(1);
    CHECK(event_shown_text(second, kEvEvent, {}, f.stores.strings, {}, 1) == "?");
    CHECK_FALSE(event_cell_copy(second, kEvEvent, {}, f.stores.strings).copyable);
    CHECK(ix.event_names() == V{"?", "DEADLINE_MISS", "TRACK_INIT"});
  }
  f.stores.strings.close();
  for (int repeat = 0; repeat < 2; ++repeat) {
    ix.update(f.stores[Ring::EVENT], f.stores.strings, v, {});
    REQUIRE(ix.size() == 3);
    CHECK(ix.entry(0).seq == 1);
    CHECK(ix.entry(1).seq == 2);
    CHECK(ix.entry(2).seq == 3);
  }
}

TEST_CASE("The list starts again for a run that is longer than the last one it saw", "[gui_tables][events]") {
  tt::Fixture first, second;
  for (const char* event : {"DEADLINE_MISS", "TRACK_DELETE", "TRACK_DELETE"})
    first.add_event({.t_us = 1000, .event = event, .source = "TRACK_MGMT", .track = 1});
  for (const char* event : {"DEADLINE_MISS", "DEADLINE_MISS", "DEADLINE_MISS", "STOP_START", "TRACK_DELETE"})
    second.add_event({.t_us = 2000, .event = event, .source = "TRACK_MGMT", .track = 2});
  const EventView v{.truth_shown = true, .replay = false, .console_level = 2};
  const EventFilter f{.event = "TRACK_DELETE"};
  EventIndex ix;
  ix.update(first.stores[Ring::EVENT], first.stores.strings, v, f);
  CHECK(ix.size() == 2);
  // The session fills the same stores with the next run while the list is hidden.
  first.stores = second.stores;
  CHECK_FALSE(ix.built_for(first.stores[Ring::EVENT], v, f));
  ix.update(first.stores[Ring::EVENT], first.stores.strings, v, f);
  REQUIRE(ix.size() == 1);
  CHECK(ix.entry(0).seq == 5);
  CHECK(ix.event_names() == std::vector<std::string>{"DEADLINE_MISS", "STOP_START", "TRACK_DELETE"});
}

TEST_CASE("The tip of an event tells who acted", "[gui_tables]") {
  const auto says = [](std::string_view token, std::string_view part) {
    return std::string_view(variant_text(token).tooltip).find(part) != std::string_view::npos;
  };
  // PHAROS refuses actions, admits a track after the time limit, creates every job and stops the run.
  for (const char* token : {"PLUGIN_ERROR", "W-PLG"}) {
    CAPTURE(token);
    CHECK(says(token, "PHAROS refused an action of a policy component"));
  }
  CHECK(variant_text("ABORT_PLUGIN").tooltip == std::string_view("PHAROS stopped the run after a policy error."));
  CHECK(variant_text("PLUGIN").name == std::string_view("Policy interface"));
  for (const char* token : {"W-PLG", "TRACK_ADMISSION"}) {
    CAPTURE(token);
    CHECK(says(token, "because the time for the decision had passed"));
  }
  CHECK(variant_text("JOB_REQUEST").tooltip == std::string_view("PHAROS created a job."));
  CHECK(says("TRACK_DELETE", "the tracker, the policy or the end of the run"));
  CHECK(says("PLUGIN_COUNT", "Final total"));
  CHECK(says("STOP", "decision"));   // the only stop is the time charged for a decision
  // A search block or the end of the run can split this time: a hold ends before the decision is paid.
  CHECK(variant_text("STOP_START").tooltip == std::string_view("The antenna began a hold for policy decision time."));
  CHECK(variant_text("STOP_END").tooltip == std::string_view("The antenna is no longer held for a policy decision."));
}

TEST_CASE("Event identity has readable names and original copy values", "[gui_tables]") {
  Log log;
  CHECK(event_display_name("TRACK_INIT") == "Track created");
  CHECK(event_display_name("LOOK_START") == "Look started");
  CHECK(event_display_name("LOOK_END") == "Look finished");
  // Policy refusals, automatic admissions and tracks open at the run end use these events too.
  CHECK(event_display_name("TRACK_DELETE") == "Track ended");
  CHECK(event_display_name("W-PLG") == "Policy action refused or overdue");
  CHECK(event_column_head(kEvTag, "TRUTH_SPAWN") == "Class");
  CHECK(event_column_head(kEvTag, "TRACK_CONFIRM") == "Confirmation");
  CHECK(event_display_name("TRACK_MGMT") == "Track management");
  CHECK(event_column_head(kEvI1, "TRACK_INIT") == "Cue sequence");
  CHECK(event_column_head(kEvI1, "STOP_START") == "Decision hold end");
  CHECK(event_column_head(kEvF2, "CUE") == "Measured bearing");
  CHECK(event_column_head(kEvI2, "WARNING", "W-SAMEBIN") == "Range bin");
  CHECK(event_column_head(kEventColumns) == "Event number");
  const EventView all{.truth_shown = true, .replay = true};
  CHECK(log.names(all, {.text = "Track created"}) == V{"TRACK_INIT"});
  CHECK(log.names(all, {.text = "TRACK_INIT"}) == V{"TRACK_INIT"});
  CHECK(log.names(all, {.text = "Track management"}) == V{"TRACK_INIT", "TRACK_DELETE"});
  CHECK(event_cell_copy(log.row(4), kEvEvent, {}, log.s()).text == "TRACK_INIT");
}

TEST_CASE("An outcome has one name in the event list, and its explanation says what happened", "[gui_tables][events]") {
  tt::Fixture f;
  const struct {
    const char *event, *source, *recorded, *shown, *explanation;
  } cases[]{
      {"TRACK_DELETE", "TRACK_MGMT", "REJECT", "Refused by the policy", "The policy refused to admit the track."},
      {"TRACK_ADMISSION", "PLUGIN", "REJECT", "Refused by the policy", "The policy refused to admit the track."},
      {"TRACK_DELETE", "TRACK_MGMT", "SHED", "Dropped by the policy", "The policy dropped a previously admitted track."},
      {"TRACK_ADMISSION", "PLUGIN", "ADMIT", "Admitted by the policy",
       "The policy admitted the track after postponing the decision."},
      {"TRACK_ADMISSION", "PLUGIN", "AUTO_ADMIT", "Admitted by PHAROS",
       "PHAROS admitted the track because the time for the decision had passed."},
      {"TRACK_ADMISSION", "PLUGIN", "DEFER", "Postponed by the policy", "The policy postponed the decision on the track."},
      {"JOB_CANCEL", "DISPATCHER", "PLUGIN", "Canceled by the policy", "The policy canceled the job before it started."},
      {"JOB_REQUEST", "DISPATCHER", "EXPLICIT", "Explicit", "The request gave the release time and the deadline."},
      {"JOB_REQUEST", "DISPATCHER", "PERIODIC", "Periodic",
       "PHAROS calculated the release time and the deadline from the requested period."}};
  for (const auto& c : cases) f.add_event({.event = c.event, .source = c.source, .track = 7, .reason = c.recorded});
  const EventRowView all{};
  for (std::size_t i = 0; i < std::size(cases); ++i) {
    CAPTURE(cases[i].event, cases[i].recorded);
    const Cell* row = f.stores[Ring::EVENT].row(i);
    CHECK(event_shown_text(row, kEvReason, all, f.stores.strings) == cases[i].shown);
    CHECK(event_explanation(row, kEvReason, all, f.stores.strings) == cases[i].explanation);
    CHECK(event_cell_copy(row, kEvReason, all, f.stores.strings).text == cases[i].recorded);
  }
  // The same codes are permissions in the settings.
  CHECK(variant_text("REJECT").name == std::string_view("Reject"));
  CHECK(variant_text("SHED").name == std::string_view("Drop"));
}

TEST_CASE("The text search finds what the list shows and what is recorded", "[gui_tables][events]") {
  tt::Fixture f;
  f.rs.targets.push_back({.target_id = 3, .cls = "aircraft", .label = "north"});
  f.rs.targets.push_back({.target_id = 7, .cls = "aircraft", .label = "south"});
  f.add_event({.t_us = 0, .event = "CFG_WARNING", .source = "ENGINE", .target = 3, .reason = "SCN_AIRLIM", .code = "W-AIRLIM"});
  f.add_event({.t_us = 0, .event = "CFG_WARNING", .source = "ENGINE", .target = 3, .reason = "SCN_MINSEP", .code = "W-MINSEP"});
  f.add_event({.t_us = 1'000'000, .event = "JOB_REQUEST", .source = "DISPATCHER", .track = 12, .job = 40,
               .reason = "PERIODIC", .tag = "INIT"});
  f.add_event({.t_us = 1'500'000, .event = "LOOK_END", .source = "DISPATCHER", .track = 12, .job = 40});
  f.add_event({.t_us = 2'000'000, .event = "DECISION_REPORT", .source = "PLUGIN", .reason = "HOLD-DECLARED",
               .tag = "VKB-REVISIT", .i1 = 0, .i2 = 4000});
  f.add_event({.t_us = 3'000'000, .event = "JOB_CANCEL", .source = "DISPATCHER", .track = 12, .job = 41, .reason = "PLUGIN"});
  f.add_event({.t_us = 4'000'000, .event = "TRACK_DELETE", .source = "TRACK_MGMT", .track = 12, .reason = "REJECT"});
  f.add_event({.t_us = 5'000'000, .event = "PLUGIN_COUNT", .source = "PLUGIN", .tag = "LOOK", .i1 = 0, .f1 = 3.0});
  f.add_event({.t_us = 5'000'000, .event = "PLUGIN_COUNT", .source = "PLUGIN", .tag = "INIT", .i1 = 0, .f1 = 1.0});
  f.add_event({.t_us = 5'000'000, .event = "TRACK_DELETE", .source = "TRACK_MGMT", .track = 13, .reason = "SCENARIO_END"});
  const RecordStore& events = f.stores[Ring::EVENT];
  const EventLabels labels{&f.rs, [](std::size_t) { return std::optional<std::int64_t>(7); }};
  using Rows = std::vector<std::size_t>;
  const auto found = [&](const char* text, std::uint32_t columns = 0) {   // places in the store
    EventIndex ix;
    ix.update(events, f.stores.strings, {.truth_shown = true, .replay = true, .columns = columns}, {.text = text}, labels);
    Rows rows;
    for (std::size_t k = 0; k < ix.size(); ++k) rows.push_back(*find_row(events, ix.entry(k).seq));
    return rows;
  };
  const auto shown = [&](std::size_t row, int c) { return event_shown_text(events.row(row), c, {}, f.stores.strings, labels, row); };

  // Names and titles on screen, and the recorded values behind them.
  CHECK(shown(0, kEvEvent) == "Input warning \xC2\xB7 a target exceeds its acceleration limit");
  CHECK(found("acceleration limit") == Rows{0});
  CHECK(shown(9, kEvReason) == "Scenario ended");
  CHECK(found("scenario ended") == Rows{9});
  CHECK(found("SCENARIO_END") == Rows{9});
  CHECK(found("refused by") == Rows{6});
  CHECK(found("reject") == Rows{6});
  CHECK(found("track management") == Rows{6, 9});
  CHECK(found("job request") == Rows{2});
  // The interface of the policy reports events. As the reason of a canceled job its token has another name.
  CHECK(found("policy interface") == Rows{4, 7, 8});
  CHECK(found("canceled by") == Rows{5});
  CHECK(found("plugin") == Rows{4, 5, 7, 8});

  // Names that a policy defines stay as recorded; the kind of a job has a name.
  CHECK(shown(4, kEvTag) == "VKB-REVISIT");
  CHECK(shown(7, kEvTag) == "LOOK");
  CHECK(shown(8, kEvTag) == "INIT");
  CHECK(shown(2, kEvTag) == "Start tracks");
  CHECK(found("vkb-revisit") == Rows{4});
  CHECK(found("look") == Rows{3, 7});
  CHECK(found("sample size").empty());
  CHECK(found("start tracks") == Rows{2});
  CHECK(found("init") == Rows{2, 8});

  // The names of targets: in a title always, in their column while it is on screen.
  const auto column = [](int c) { return 1u << c; };
  CHECK(shown(1, kEvEvent) == "Closer than the minimum separation: north (3) and south (7)");
  CHECK(shown(0, kEvTarget) == "north (3)");
  CHECK(found("south") == Rows{1});
  CHECK(found("north") == Rows{1});
  CHECK(found("north", column(kEvTarget)) == Rows{0, 1});

  // Numbers count while their column is on screen, as shown and as recorded.
  CHECK(shown(3, kEvTime) == "1.500");
  CHECK(found("1.500").empty());
  CHECK(found("1.500", column(kEvTime)) == Rows{3});
  CHECK(found("1500000", column(kEvTime)) == Rows{3});
  CHECK(found("12").empty());
  CHECK(found("12", column(kEvTrack)) == Rows{2, 3, 5, 6});
  CHECK(found("41", column(kEvTrack)).empty());
  CHECK(found("41", column(kEvJob)) == Rows{5});
  CHECK(found("10", column(kEventColumns)) == Rows{9});   // the event number
}

TEST_CASE("Admission events preserve recorded decisions in replay filters and exact copies", "[gui_tables][events]") {
  Log log;
  EventFilter only_admission;
  only_admission.event = "TRACK_ADMISSION";
  for (const auto* decision : {"DEFER", "ADMIT", "AUTO_ADMIT", "REJECT"}) {
    log.f.add_event({.t_us = 5'000'000, .event = "TRACK_ADMISSION", .source = "TRACK_MGMT",
                     .track = 7, .reason = decision});
    const auto* row = log.row(log.events().size() - 1);
    REQUIRE(event_passes(row, {}, log.s(), only_admission));
    CHECK(event_cell_copy(row, kEvEvent, {}, log.s()).text == "TRACK_ADMISSION");
    CHECK(event_cell_copy(row, kEvReason, {}, log.s()).text == decision);
    CHECK(event_cell_copy(row, kEvTrack, {}, log.s()).text == "7");
  }
  CHECK(event_display_name("TRACK_ADMISSION") == "Track admission");
  CHECK(log.names({.truth_shown = false, .replay = true, .console_level = 3}, only_admission).size() == 4);
}
