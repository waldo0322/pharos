// SPDX-License-Identifier: MIT
// Mouse read-out and exact copy (13.4.4): the nearest record row with all columns as their CSV text, truth columns
// only in the analyst view (13.2.6, REQ-GUI-022), display-only values with the display mark and EQ ID.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include <pharos/geo.hpp>

#include "gui/display/cell_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/geo/readout.hpp"
#include "gui/panels/geo/scene.hpp"
#include "unit/gui_geo/world.hpp"

using namespace sim::gui;
using namespace sim::gui::geoview;
using sim::TrackStatus;
using sim::Vec;

namespace {

bool has_line(const Readout& r, std::string_view name) {
  return std::any_of(r.lines.begin(), r.lines.end(), [&](const ReadoutLine& l) { return l.name == name; });
}

const ReadoutLine* line(const Readout& r, std::string_view name) {
  for (const ReadoutLine& l : r.lines) {
    if (l.name == name) return &l;
  }
  return nullptr;
}

GeoScene scene_of(const ViewModel& vm, GeoScreen s) {
  GeoScene out;
  build_scene(vm, SceneOptions{s, PpiRangeAxis::SLANT, LayerSet::defaults(s)}, display::BeamwidthTables{}, out);
  return out;
}

}  // namespace

TEST_CASE("Detection read-out: every DET column as its CSV text, truth_* only in the analyst view", "[gui_geo][readout]") {
  geo_test::World w;
  const double d = sim::geo::deg_to_rad(1.0);
  w.add_det(10'000'000, 11 * d, 5 * d, 0.2 * d, 0.3 * d, "OWN", "TRACK", 3, true);
  const Strings str{};
  const GeoScene s = scene_of(w.view(10'000'000), GeoScreen::C_SCOPE);
  REQUIRE(s.detections.size() == 1);
  const Readout op = make_readout(PickTarget{PickKind::DETECTION, 0, {}}, w.view(10'000'000), s, str);
  CHECK(op.title == "Detection 1");
  CHECK(!op.truth);
  CHECK(!has_line(op, "truth_false_alarm"));
  CHECK(!has_line(op, "truth_provenance"));
  CHECK(op.lines.size() == 25);  // 29 columns minus the four truth columns
  const Cell* row = w.stores[Ring::DET].row(0);
  const std::string exact = display::cell_exact_text(row[15], 'F', w.stores.strings).text;
  REQUIRE(line(op, "b_rad") != nullptr);
  CHECK(line(op, "b_rad")->value == exact);  // REQ-GUI-045: the CSV text, not the screen text
  CHECK(line(op, "assoc")->value == "OWN");
  CHECK(line(op, "assoc_track_id")->value == "3");
  CHECK(op.copy.find("b_rad\t" + exact + "\n") != std::string::npos);
  CHECK(op.copy.find("truth_") == std::string::npos);

  w.ds.truth_shown = true;
  const Readout an = make_readout(PickTarget{PickKind::DETECTION, 0, {}}, w.view(10'000'000), s, str);
  CHECK(an.truth);
  CHECK(an.lines.size() == 29);
  CHECK(line(an, "truth_false_alarm")->value == "1");
}

TEST_CASE("Track read-out: the newest LOOK record and the display position with mark and EQ ID", "[gui_geo][readout]") {
  geo_test::World w;
  w.add_track(3, TrackStatus::CONFIRMED, InitPhase::NONE, Vec<3>{{50000, 80000, 3000}}, Vec<3>{{-200, 150, 0}},
              10'000'000);
  w.add_track(4, TrackStatus::INIT, InitPhase::ACQUIRE, Vec<3>{{1000, 90000, 3000}}, Vec<3>{{0, 0, 0}}, 10'000'000);
  w.add_look(3, 9'000'000, 9'000'000, Vec<3>{{49000, 79000, 3000}});
  w.add_look(3, 10'000'000, 10'000'000, Vec<3>{{50000, 80000, 3000}});
  w.add_look(3, 11'000'000, 11'000'000, Vec<3>{{51000, 81000, 3000}});  // after t_disp (replay)
  const Strings str{};
  const ViewModel vm = w.view(10'750'000);
  const GeoScene s = scene_of(vm, GeoScreen::PPI);
  REQUIRE(s.tracks.size() == 2);
  const Readout r = make_readout(PickTarget{PickKind::TRACK, 0, {}}, vm, s, str);
  CHECK(r.title == "Track 3 · Confirmed");
  CHECK(r.note == "GUI-estimated position East 49.850 km · North 80.112 km · Up 3.000 km");
  REQUIRE(line(r, "t_term_us") != nullptr);
  CHECK(line(r, "t_term_us")->value == "10000000");  // not the row after t_disp
  CHECK(line(r, "x_e_m")->value == "50000");
  CHECK(!has_line(r, "truth_target_id"));
  CHECK(r.lines.size() == 98);  // looks.csv columns 1-97 and 126; the evaluator block 98-125 is analyst-only (CH12 12.5.2)
  for (const char* name : {"aim_err_r_m", "est_err_pos_m", "nees3", "f1_lost", "man0", "truth_p_e_m"}) {
    CHECK(!has_line(r, name));
  }
  CHECK(!r.truth);
  CHECK(truth_column(Ring::DET, display::column_index(Ring::DET, "truth_false_alarm")));
  CHECK(!truth_column(Ring::DET, display::column_index(Ring::DET, "assoc")));
  CHECK(truth_column(Ring::LOOK, display::column_index(Ring::LOOK, "man3")));
  CHECK(!truth_column(Ring::LOOK, display::column_index(Ring::LOOK, "delete_reason")));
  w.ds.truth_shown = true;  // analyst view: all 126 columns, and the read-out counts as a truth element
  const Readout a = make_readout(PickTarget{PickKind::TRACK, 0, {}}, w.view(10'750'000), s, str);
  CHECK(a.lines.size() == 126);
  CHECK(a.truth);
  CHECK(line(a, "truth_target_id")->value == "103");
  w.ds.truth_shown = false;
  CHECK(r.copy.find("t_term_us\t10000000\n") != std::string::npos);
  // A track without a LOOK record copies its display position: shortest text, TAB, EQ ID (13.4.4).
  const Readout n = make_readout(PickTarget{PickKind::TRACK, 1, {}}, vm, s, str);
  CHECK(n.title == "Track 4 · Acquiring");
  CHECK(n.lines.empty());
  CHECK(n.copy == "p_e_m\t1000\tEQ-13-024\np_n_m\t90000\tEQ-13-024\np_u_m\t3000\tEQ-13-024\n");
}

TEST_CASE("A finished dwell shows its own length, with and without its dwells.csv row", "[gui_geo][readout]") {
  // A dwell of 1.5 ms in a run whose shortest dwell is 1 ms.
  const Strings str{};
  geo_test::World l3;
  l3.rs.t_d_us = 1'500;   // the length of the row that add_dwell writes
  l3.add_dwell(9'000'000, "TRACK", 3, 60000, 0.1, 0.05);
  l3.rs.t_d_us = 1'000;
  l3.wedges = {Wedge{9'000'000, 60000, 0.1, 0.05, false}};
  ViewModel vm = l3.view(10'000'000);
  GeoScene s = scene_of(vm, GeoScreen::PPI);
  REQUIRE(s.wedges.size() == 1);
  CHECK(s.wedges[0].dwell_us == 1'500);
  const Readout row = make_readout(PickTarget{PickKind::WEDGE, 0, {}}, vm, s, str);
  CHECK(row.title == "Dwell started 9.000 s · Track job");
  REQUIRE(line(row, "dwell_us") != nullptr);
  CHECK(line(row, "dwell_us")->value == "1500");
  CHECK(line(row, "dwell_us")->unit == "µs");
  CHECK((line(row, "dwell_us") - 1)->name == "end_us");
  CHECK(row.copy.find("dwell_us") == std::string::npos);   // the copied text is that of the record

  // A recording below L3 has no dwells.csv: the map shows the finished look with the length of its looks.csv row.
  geo_test::World l2;
  l2.rs.t_d_us = 1'000;
  l2.wedges = {Wedge{9'000'000, 60000, 0.1, 0.05, false, JobKindCode::TRACK, 1'500},
               Wedge{9'500'000, 60000, 0.1, 0.05, false, JobKindCode::TRACK}};
  vm = l2.view(10'000'000);
  s = scene_of(vm, GeoScreen::PPI);
  REQUIRE(s.wedges.size() == 2);
  const Readout look = make_readout(PickTarget{PickKind::WEDGE, 0, {}}, vm, s, str);
  CHECK(look.title == "Dwell started 9.000 s · Track job");
  REQUIRE(line(look, "dwell_us") != nullptr);
  CHECK(line(look, "dwell_us")->value == "1500");
  CHECK(!has_line(make_readout(PickTarget{PickKind::WEDGE, 1, {}}, vm, s, str), "dwell_us"));   // unknown length
}

TEST_CASE("Truth and wedge read-outs; a string that has not arrived is shown as ? and not copied", "[gui_geo][readout]") {
  geo_test::World w;
  w.add_truth(101, 10'000'000, Vec<3>{{50000, 80000, 3000}}, Vec<3>{{100, 0, 0}});
  w.add_dwell(9'000'000, "TRACK", 3, 60000, 0.1, 0.05);
  w.wedges = {Wedge{9'000'000, 60000, 0.1, 0.05, false}};
  w.set_running(JobKindCode::SEARCH, 0, 9'500'000, 75000, -0.2, 0.03);
  w.beam.running.job.start_us = 9'490'000; // Beam switching precedes the first dwell.
  w.beam.running.first_dwell_us = 9'500'000;
  w.beam.running.job.k = 2;
  w.beam.running.job.exec_us = 4'100;
  w.rs.t_sw_us = 100;
  w.ds.truth_shown = true;
  const Strings str{};
  const ViewModel vm = w.view(10'000'000);
  const GeoScene s = scene_of(vm, GeoScreen::PPI);
  REQUIRE(s.truth.size() == 1);
  const Readout t = make_readout(PickTarget{PickKind::TRUTH, 0, {}}, vm, s, str);
  CHECK(t.truth);
  CHECK(t.title == "Target 101");
  CHECK(line(t, "p_e_m")->value == "50000");
  CHECK(t.note.starts_with("GUI-estimated position East "));
  CHECK(t.note.find("East ") != std::string::npos);
  CHECK(t.note.find("North ") != std::string::npos);
  CHECK(t.note.find("Up ") != std::string::npos);
  CHECK(t.note.ends_with(" km"));
  REQUIRE(s.wedges.size() == 2);
  const Readout d = make_readout(PickTarget{PickKind::WEDGE, 0, {}}, vm, s, str);
  CHECK(d.title == "Dwell started 9.000 s · Track job");
  CHECK(d.lines.size() == 23);  // the 22 columns of the dwell and its length
  CHECK(line(d, "r_hat_m")->value == "60000");
  const Readout rd = make_readout(PickTarget{PickKind::WEDGE, 1, {}}, vm, s, str);
  CHECK(rd.title == "Look started 9.500 s · Search job");
  REQUIRE(line(rd, "look_start_us"));
  CHECK(line(rd, "look_start_us")->value == "9500000");
  CHECK(line(rd, "b_hat_rad")->value == "-0.2");
  REQUIRE(line(rd, "dwell_us"));
  CHECK(line(rd, "dwell_us")->value == "2000");  // two dwells after the switch, not the run's shortest length
  CHECK(line(rd, "dwell_us")->unit == "µs");
  // A string index that has not arrived (13.3b.6).
  Readout q;
  std::vector<Cell> row = geo_test::empty_row(Ring::DWELL);
  row[6] = cell_string(9999);
  append_record(Ring::DWELL, row.data(), w.stores.strings, false, q);
  CHECK(line(q, "task_kind")->value == "?");
  CHECK(!line(q, "task_kind")->copyable);
  CHECK(q.copy.find("task_kind") == std::string::npos);
  CHECK(q.copy.find("start_us\t\n") != std::string::npos);  // an empty cell copies as the empty string
  // In the operator view the truth read-out is not built at all.
  w.ds.truth_shown = false;
  CHECK(make_readout(PickTarget{PickKind::TRUTH, 0, {}}, w.view(10'000'000), s, str).empty());
}
