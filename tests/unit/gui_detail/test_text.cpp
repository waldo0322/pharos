// SPDX-License-Identifier: MIT
// Text of TARGET-DETAIL: the exact read-out of the row under the mouse (13.4.4), the Ctrl+C copy and "copy data"
// equal to the CSV cell strings (REQ-GUI-045, the TARGET-DETAIL part of TST-GUI-010), no truth column in the operator
// view (REQ-GUI-022), the window headers in English, the history notices (REQ-GUI-027) and the refresh limit of
// numeric strings (13.3b.7, REQ-GUI-017).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <implot.h>
#include <implot_internal.h>

#include "detail_fixture.hpp"
#include "gui/display/cell_text.hpp"
#include "gui/panels/detail/detail_text.hpp"
#include "gui/panels/detail/target_detail_panel.hpp"
#include "unit/gui_tables/imgui_headless.hpp"

using namespace sim::gui;
using namespace sim::gui::detail;
using detail_fixture::DwellTruth;
using detail_fixture::kNaN;
using detail_fixture::Look;
using detail_fixture::Records;

namespace {

Look look(sim::TrackId track, std::uint64_t job, sim::Time term) {
  Look l;
  l.track = track;
  l.job = job;
  l.release = term - 250'000;
  l.deadline = term + 1'000;
  l.start = term - 2'050;
  l.end = term;
  l.term = term;
  l.k = 2;
  l.y = {21.25, kNaN, kNaN, kNaN, kNaN, kNaN};
  l.nis = 2.4000000000000004;  // shortest round trip has 17 digits
  l.nis_dim = 3;
  l.p_exist = 0.98;
  l.pd_hat = 0.875;
  l.cons_miss = 0;
  l.interval = 250'000;
  l.target = 7;
  l.nees3 = 1.5;
  l.truth_a = 0.25;
  return l;
}

struct Fixture {
  Records rec;
  HistoryIndex idx;
  Fixture() {
    rec.add(look_row(rec, look(3, 41, 2'000'000)));
    rec.add(look_row(rec, look(4, 42, 2'100'000)));
    rec.add(look_row(rec, look(3, 43, 2'250'000)));
    rec.add(look_row(rec, look(3, 44, 2'500'000)));
    rec.add(dwell_row(rec, DwellTruth{3, 41, 1'997'000, 0, 2, 7, true, 17.5, true}));
    idx.update(rec.stores);
  }
  TrackSeries series(sim::TrackId k, std::int64_t target = 0) {
    TrackSeries s(k, target);
    s.extend(rec.stores, *idx.track(k));
    return s;
  }
};

}  // namespace

TEST_CASE("read-out: every column of the row, exact; the operator view leaves out the truth columns", "[gui_detail]") {
  Fixture f;
  const Cell* row = row_by_seq(f.rec.stores[Ring::LOOK], 1);
  REQUIRE(row != nullptr);
  const auto op = readout_cells(Ring::LOOK, row, f.rec.stores.strings, false);
  const auto an = readout_cells(Ring::LOOK, row, f.rec.stores.strings, true);
  CHECK(op.size() == 98);
  CHECK(an.size() == 126);
  const auto value = [](const std::vector<ReadoutCell>& v, std::string_view name) {
    for (const ReadoutCell& c : v) {
      if (c.name == name) return c.text;
    }
    return std::string("<absent>");
  };
  CHECK(value(op, "job_id") == "41");
  CHECK(value(op, "task_kind") == "TRACK");
  CHECK(value(op, "job_state") == "DONE");
  CHECK(value(op, "t_term_us") == "2000000");
  CHECK(value(op, "y0_lin") == "21.25");
  CHECK(value(op, "y1_lin").empty());  // an empty cell is empty, never 0
  CHECK(value(op, "nis") == "2.4000000000000004");
  CHECK(value(op, "detected") == "1");
  CHECK(value(op, "combine") == "BLAIR-OR");
  CHECK(value(op, "truth_target_id") == "<absent>");
  CHECK(value(op, "nees3") == "<absent>");
  CHECK(value(op, "man0") == "<absent>");
  CHECK(value(an, "truth_target_id") == "7");
  CHECK(value(an, "nees3") == "1.5");
  // The read-out text is the decoder's exact text, column by column (REQ-GUI-045).
  const auto exact = display::row_exact_texts(Ring::LOOK, row, f.rec.stores.strings);
  for (std::size_t i = 0; i < an.size(); ++i) CHECK(an[i].text == exact[i].text);
  // A dwells.csv truth row has no operator read-out at all.
  const Cell* drow = row_by_seq(f.rec.stores[Ring::DWELL_TRUTH], 1);
  REQUIRE(drow != nullptr);
  CHECK(readout_cells(Ring::DWELL_TRUTH, drow, f.rec.stores.strings, false).empty());
  CHECK(readout_cells(Ring::DWELL_TRUTH, drow, f.rec.stores.strings, true).size() == 45);
}

TEST_CASE("The point tooltip counts the dwells of a look from 1", "[gui_detail]") {
  tt::HeadlessImGui ui(1600.0f, 2600.0f);
  struct PlotContext {
    PlotContext() { ImPlot::CreateContext(); }
    ~PlotContext() { ImPlot::DestroyContext(); }
  } plots;
  Records rec;
  rec.add(look_row(rec, look(3, 41, 2'000'000)));
  rec.add(dwell_row(rec, DwellTruth{3, 41, 1'997'950, 0, 2, 7, true, 10.0, true}));
  rec.add(dwell_row(rec, DwellTruth{3, 41, 1'998'950, 1, 2, 7, true, 100.0, true}));
  const RunStatic rs = detail_fixture::run_static({detail_fixture::SynthTrack{3, 7}}, 10'000'000);
  const std::vector<TrackRow> live{detail_fixture::track_row(3, sim::TrackStatus::CONFIRMED, "aircraft")};
  const std::vector<EvalTrackRow> eval{EvalTrackRow{3, 7, false, -1, false}};
  const GuiParams gui;
  Selection sel;
  sel.targets = {7};
  tt::RecordingActions act;
  const Strings str{};
  const auto panel = panels::make_target_detail_panel();
  std::int64_t wall = 0;
  const auto draw = [&] {
    ViewModel vm;
    vm.source = ViewSource::REPLAY;
    vm.state = GuiState::REPLAY;
    vm.rs = &rs;
    vm.t_disp_us = 2'000'000;
    vm.wall_us = wall += 400'000;  // every frame may refresh its strings
    vm.tracks = live;
    vm.eval_tracks = eval;
    vm.stores = &rec.stores;
    vm.selection = &sel;
    vm.truth_shown = true;
    vm.gui = &gui;
    std::string text;
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::TARGET_DETAIL, 1.0f, false};
      ImGui::LogToBuffer(0);
      panel->draw(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  };
  for (int i = 0; i < 4; ++i) draw();
  // The plot of the dwell records is the second from the top.
  std::vector<ImPlotPlot*> shown;
  auto& all = ImPlot::GetCurrentContext()->Plots;
  for (int i = 0; i < all.GetBufSize(); ++i)
    if (auto* p = all.GetByIndex(i); p != nullptr && p->PlotRect.GetWidth() > 0.0f) shown.push_back(p);
  REQUIRE(shown.size() == kPlotCount);
  std::sort(shown.begin(), shown.end(),
            [](const ImPlotPlot* a, const ImPlotPlot* b) { return a->PlotRect.Min.y < b->PlotRect.Min.y; });
  for (int idx = 0; idx < 2; ++idx) {
    CAPTURE(idx);
    // The dwells lie at 10 dB and 20 dB and one millisecond apart.
    ui.mouse_at(shown[1]->XAxis(0).PlotToPixels(1.99795 + 0.001 * idx),
                shown[1]->YAxis(0).PlotToPixels(10.0 + 10.0 * idx));
    draw();
    draw();
    const auto text = draw();
    INFO(text);
    const std::string number = std::to_string(idx + 1);
    CHECK(text.find("job 41 · dwell " + number + " · started at ") != text.npos);
    const auto cell = text.find("Dwell number");
    REQUIRE(cell != text.npos);
    const auto value = text.find_first_not_of(" |\t\r\n", cell + 12);   // the next cell of the table
    CHECK(text.substr(value, 1) == number);
  }
}

TEST_CASE("Ctrl+C on a point copies the CSV text of its cell (REQ-GUI-045)", "[gui_detail]") {
  Fixture f;
  const TrackSeries s = f.series(3);
  const auto copy = [&](SeriesId id, std::size_t i) { return point_copy_text(id, s.points(id)[i], f.rec.stores); };
  CHECK(copy(SeriesId::DWELL_STAT, 0) == "21.25");  // linear value, not the dB on screen (13.4.4)
  CHECK(copy(SeriesId::THRESHOLD, 0) == "13");
  CHECK(copy(SeriesId::NIS, 0) == "2.4000000000000004");
  CHECK(copy(SeriesId::P_EXIST, 1) == "0.98");
  CHECK(copy(SeriesId::PD_HAT, 0) == "0.875");
  CHECK(copy(SeriesId::CONS_MISS, 0) == "0");
  CHECK(copy(SeriesId::INTERVAL, 0) == "250000");  // integer us, not the ms on screen
  CHECK(copy(SeriesId::LATENESS, 0) == "-1000");
  CHECK(copy(SeriesId::REL_DEADLINE, 0) == "251000");
  CHECK(copy(SeriesId::K, 0) == "2");
  CHECK(copy(SeriesId::NEES3, 0) == "1.5");
  CHECK(copy(SeriesId::TRUTH_A, 0) == "0.25");
  // the derived look length is display-only: shortest text, TAB, its EQ ID
  CHECK(copy(SeriesId::LOOK_LEN, 0) == "2050\tEQ-08-001");
  const TrackSeries t = f.series(3, 7);
  CHECK(point_copy_text(SeriesId::OBS_DET, t.points(SeriesId::OBS_DET)[0], f.rec.stores) == "17.5");
  // a row the store no longer keeps cannot be copied
  Point gone = s.points(SeriesId::P_EXIST)[0];
  gone.seq = 99;
  CHECK(!point_copy_text(SeriesId::P_EXIST, gone, f.rec.stores));
}

TEST_CASE("copy data: the visible series as INF-SERIAL-v1 CSV with exact cells", "[gui_detail]") {
  Fixture f;
  const TrackSeries s3 = f.series(3);
  const TrackSeries s4 = f.series(4);
  const std::vector<ShownSeries> nis{{&s3, SeriesId::NIS}};
  CHECK(copy_data_csv(PlotId::NIS, nis, 0, 10'000'000, 10'000'000, f.rec.stores) ==
        "t_term_us,track_id,job_id,nis,nis_dim\n"
        "2000000,3,41,2.4000000000000004,3\n"
        "2250000,3,43,2.4000000000000004,3\n"
        "2500000,3,44,2.4000000000000004,3\n");
  // only the visible time range and nothing after the display time
  CHECK(copy_data_csv(PlotId::NIS, nis, 2'100'000, 10'000'000, 2'400'000, f.rec.stores) ==
        "t_term_us,track_id,job_id,nis,nis_dim\n"
        "2250000,3,43,2.4000000000000004,3\n");
  // two tracks of a target window: rows in store (time) order
  const std::vector<ShownSeries> two{{&s3, SeriesId::P_EXIST}, {&s4, SeriesId::P_EXIST}, {&s3, SeriesId::PD_HAT}};
  CHECK(copy_data_csv(PlotId::EXISTENCE, two, 0, 2'200'000, 10'000'000, f.rec.stores) ==
        "t_term_us,track_id,job_id,p_exist,pd_hat_used\n"
        "2000000,3,41,0.98,0.875\n"
        "2100000,4,42,0.98,0.875\n");
  // a series hidden in the legend takes its columns out
  const std::vector<ShownSeries> thr{{&s3, SeriesId::THRESHOLD}};
  CHECK(copy_data_csv(PlotId::DET_STAT, thr, 0, 2'000'000, 10'000'000, f.rec.stores) ==
        "t_term_us,track_id,job_id,threshold_lin\n"
        "2000000,3,41,13\n");
  const std::vector<ShownSeries> det{{&s3, SeriesId::DWELL_STAT}, {&s3, SeriesId::THRESHOLD}};
  CHECK(copy_data_csv(PlotId::DET_STAT, det, 0, 2'000'000, 10'000'000, f.rec.stores) ==
        "t_term_us,track_id,job_id,y0_lin,y1_lin,y2_lin,y3_lin,y4_lin,y5_lin,threshold_lin,combine\n"
        "2000000,3,41,21.25,,,,,,13,BLAIR-OR\n");
  // nothing shown: the header alone
  CHECK(copy_data_csv(PlotId::NIS, {}, 0, 10'000'000, 10'000'000, f.rec.stores) == "t_term_us,track_id,job_id\n");
  // dwells.csv plot
  const TrackSeries t = f.series(3, 7);
  const std::vector<ShownSeries> obs{{&t, SeriesId::OBS_DET}, {&t, SeriesId::OBS_NODET}};
  CHECK(copy_data_csv(PlotId::TRUTH_OBS, obs, 0, 10'000'000, 10'000'000, f.rec.stores) ==
        "start_us,track_id,job_id,idx,truth_obs_snr_lin,truth_bin_det\n"
        "1997000,3,41,0,17.5,1\n");
}

TEST_CASE("window headers in English; history notices", "[gui_detail]") {
  Fixture f;
  RunStatic rs = detail_fixture::run_static({detail_fixture::SynthTrack{3, 7}}, 60'000'000);
  const std::vector<TrackRow> tracks{detail_fixture::track_row(3, sim::TrackStatus::CONFIRMED, "aircraft"),
                                     detail_fixture::track_row(5, sim::TrackStatus::INIT, "")};
  ViewModel vm;
  vm.rs = &rs;
  vm.tracks = tracks;
  vm.stores = &f.rec.stores;
  vm.t_disp_us = 10'000'000;
  const Strings en{};
  CHECK(window_header(WindowKey{false, 3, {3}}, vm, en, f.idx) == "Track 3 · Confirmed · Aircraft · 3 jobs ended");
  vm.t_disp_us = 2'250'000;  // replay before the last row: rows after the display time are not counted
  CHECK(window_header(WindowKey{false, 3, {3}}, vm, en, f.idx) == "Track 3 · Confirmed · Aircraft · 2 jobs ended");
  vm.t_disp_us = 2'000'000;
  CHECK(window_header(WindowKey{false, 3, {3}}, vm, en, f.idx) == "Track 3 · Confirmed · Aircraft · 1 job ended");
  vm.t_disp_us = 1'999'999;  // the first job is still running
  CHECK(window_header(WindowKey{false, 3, {3}}, vm, en, f.idx) == "Track 3 · Confirmed · Aircraft · 0 jobs ended");
  vm.t_disp_us = 10'000'000;
  CHECK(window_header(WindowKey{false, 5, {5}}, vm, en, f.idx) == "Track 5 · Confirming · 0 jobs ended");
  CHECK(window_header(WindowKey{false, 8, {8}}, vm, en, f.idx) == "Track 8 · Outside current track list · 0 jobs ended");
  // The end of a track has the words of the other views, not the names of the permissions.
  const Cell deleted = f.rec.token("TRACK_DELETE");
  const std::vector<EndedTrackRow> ended{{8, 9'000'000, deleted, f.rec.token("REJECT")},
                                         {9, 9'100'000, deleted, f.rec.token("SHED")},
                                         {10, 9'200'000, deleted, f.rec.token("SCENARIO_END")}};
  vm.ended = ended;
  CHECK(window_header(WindowKey{false, 8, {8}}, vm, en, f.idx) == "Track 8 · Ended (Refused by the policy) · 0 jobs ended");
  CHECK(window_header(WindowKey{false, 9, {9}}, vm, en, f.idx) == "Track 9 · Ended (Dropped by the policy) · 0 jobs ended");
  CHECK(window_header(WindowKey{false, 10, {10}}, vm, en, f.idx) == "Track 10 · Ended (Scenario ended) · 0 jobs ended");
  CHECK(window_header(WindowKey{true, 7, {3, 4}}, vm, en, f.idx) == "Target T7 (7) · Aircraft · tracks 3, 4");
  CHECK(window_header(WindowKey{true, 7, {}}, vm, en, f.idx) == "Target T7 (7) · Aircraft · tracks none yet");
  RunStatic unlabelled = *vm.rs;  // a [[target]] without a label shows its class alone
  unlabelled.targets.push_back(TargetStatic{12, "aircraft", "", 0, 1'000'000});
  ViewModel v2 = vm;
  v2.rs = &unlabelled;
  CHECK(window_header(WindowKey{true, 12, {}}, v2, en, f.idx) == "Target 12 · Aircraft · tracks none yet");

  CHECK(history_notice(f.rec.stores, true, en).empty());
  Records capped(2, 0);
  capped.add(look_row(capped, look(3, 1, 1'000'000)));
  capped.skip(Ring::LOOK, 2);  // two rows lost to ring overflow
  capped.add(look_row(capped, look(3, 4, 1'750'000)));
  capped.add(look_row(capped, look(3, 5, 2'000'000)));
  CHECK(history_notice(capped.stores, false, en) ==
        "looks.csv · history from 1.750000 s   looks.csv · 2 records missed");
}

TEST_CASE("13.3b.7: numeric strings change at most text_refresh_hz times per second", "[gui_detail]") {
  CHECK(refresh_period_us(4.0) == 250'000);
  CHECK(refresh_period_us(60.0) == 16'667);
  CHECK(refresh_period_us(1.0) == 1'000'000);
  CHECK(refresh_period_us(0.0) == 1);
  RefreshGate g;
  CHECK(g.due(1'000'000, 4.0));  // first string at once
  CHECK_FALSE(g.due(1'100'000, 4.0));
  CHECK_FALSE(g.due(1'249'999, 4.0));
  CHECK(g.due(1'250'000, 4.0));
  CHECK_FALSE(g.due(1'260'000, 4.0));
  CHECK(g.due(1'600'000, 4.0));
  g.reset();
  CHECK(g.due(1'600'001, 4.0));
  // a wall clock that goes back (new session clock) is not held for a whole period
  CHECK(g.due(10, 4.0));
  // an interval of strings over 1000 frames at 60 Hz: every change is at least 250 ms after the previous one
  RefreshGate h;
  std::int64_t last = -1'000'000;
  int changes = 0;
  for (int frame = 0; frame < 1000; ++frame) {
    const std::int64_t w = frame * 16'667;
    if (h.due(w, 4.0)) {
      CHECK(w - last >= 250'000);
      last = w;
      ++changes;
    }
  }
  CHECK(changes >= 66);
  CHECK(changes <= 67);
}
