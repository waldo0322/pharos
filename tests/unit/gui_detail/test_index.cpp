// SPDX-License-Identifier: MIT
// The per-track history index (rows indexed once, when they arrive; references pruned when the store drops rows at
// its cap, 13.3b.6) and the series decoding of 13.2.11 (which row feeds which plot, the operator / analyst filters).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "detail_fixture.hpp"
#include "gui/panels/detail/history_index.hpp"
#include "gui/panels/detail/track_series.hpp"

using namespace sim::gui;
using namespace sim::gui::detail;
using detail_fixture::DwellTruth;
using detail_fixture::kNaN;
using detail_fixture::Look;
using detail_fixture::Records;

namespace {

Look done_look(sim::TrackId track, std::uint64_t job, sim::Time term) {
  Look l;
  l.track = track;
  l.job = job;
  l.release = term - 250'000;
  l.deadline = term + 1'000;
  l.start = term - 2'050;
  l.end = term;
  l.term = term;
  l.k = 2;
  l.p_exist = 0.9;
  return l;
}

std::vector<std::uint64_t> seqs(const std::deque<Point>& p) {
  std::vector<std::uint64_t> out;
  for (const Point& q : p) out.push_back(q.seq);
  return out;
}

}  // namespace

TEST_CASE("index: LOOK rows by track, search rows skipped, bound targets", "[gui_detail]") {
  Records rec;
  Look search = done_look(0, 1, 1'000'000);
  search.kind = "SEARCH";
  rec.add(look_row(rec, search));                     // seq 1: no track
  rec.add(look_row(rec, done_look(1, 2, 1'100'000)));  // seq 2: track 1, no binding yet
  Look b = done_look(2, 3, 1'200'000);
  b.target = 7;
  rec.add(look_row(rec, b));  // seq 3: track 2 bound to target 7
  Look c = done_look(1, 4, 1'300'000);
  c.target = 7;
  rec.add(look_row(rec, c));  // seq 4: track 1 now bound to 7
  rec.add(dwell_row(rec, DwellTruth{1, 2, 1'098'000, 0, 2, 7, true, 30.0, true}));
  rec.add(dwell_row(rec, DwellTruth{0, 1, 998'000, 0, 1, 0, false, 30.0, false}));  // search dwell

  HistoryIndex idx;
  idx.update(rec.stores);
  const TrackHistory* t1 = idx.track(1);
  REQUIRE(t1 != nullptr);
  REQUIRE(t1->looks.size() == 2);
  CHECK(t1->looks[0].seq == 2);
  CHECK(t1->looks[0].t_us == 1'100'000);  // t_term_us
  CHECK(t1->looks[1].seq == 4);
  CHECK(t1->bound_target == 7);
  REQUIRE(t1->dwells.size() == 1);
  CHECK(t1->dwells[0].t_us == 1'098'000);  // start_us
  CHECK(idx.track(2)->bound_target == 7);
  CHECK(idx.track(3) == nullptr);
  const auto tt = idx.tracks_of_target(7);
  CHECK(std::vector<sim::TrackId>(tt.begin(), tt.end()) == std::vector<sim::TrackId>{1, 2});
  CHECK(idx.tracks_of_target(8).empty());
  CHECK(idx.rows_indexed(Ring::LOOK) == 4);
  CHECK(idx.rows_indexed(Ring::DWELL_TRUTH) == 2);
}

TEST_CASE("index: each row is indexed once; a later update reads only the new rows", "[gui_detail]") {
  Records rec;
  for (int i = 0; i < 5; ++i) rec.add(look_row(rec, done_look(1 + i % 2, 10 + static_cast<std::uint64_t>(i), 1'000'000 + i * 100'000)));
  HistoryIndex inc;
  inc.update(rec.stores);
  inc.update(rec.stores);  // nothing new
  CHECK(inc.rows_indexed(Ring::LOOK) == 5);
  for (int i = 5; i < 8; ++i) rec.add(look_row(rec, done_look(1 + i % 2, 10 + static_cast<std::uint64_t>(i), 1'000'000 + i * 100'000)));
  inc.update(rec.stores);
  CHECK(inc.rows_indexed(Ring::LOOK) == 8);  // 5 + 3, never 5 + 8
  HistoryIndex once;
  once.update(rec.stores);
  for (sim::TrackId k : {1u, 2u}) {
    REQUIRE(inc.track(k)->looks.size() == once.track(k)->looks.size());
    for (std::size_t i = 0; i < once.track(k)->looks.size(); ++i) {
      CHECK(inc.track(k)->looks[i].seq == once.track(k)->looks[i].seq);
    }
  }
  CHECK(inc.epoch() == once.epoch());
}

TEST_CASE("index and series: rows the store drops at its cap leave the plots (13.3b.6)", "[gui_detail]") {
  Records rec(4, 0);  // GuiParams::history_max_looks = 4
  HistoryIndex idx;
  TrackSeries ts(1, 0);
  for (int i = 0; i < 3; ++i) rec.add(look_row(rec, done_look(1, static_cast<std::uint64_t>(i + 1), 1'000'000 + i * 250'000)));
  idx.update(rec.stores);
  ts.extend(rec.stores, *idx.track(1));
  CHECK(seqs(ts.points(SeriesId::P_EXIST)) == std::vector<std::uint64_t>{1, 2, 3});
  for (int i = 3; i < 7; ++i) rec.add(look_row(rec, done_look(1, static_cast<std::uint64_t>(i + 1), 1'000'000 + i * 250'000)));
  REQUIRE(rec.stores[Ring::LOOK].size() == 4);
  REQUIRE(rec.stores[Ring::LOOK].dropped() == 3);
  idx.update(rec.stores);
  const TrackHistory* h = idx.track(1);
  REQUIRE(h->looks.size() == 4);  // seq 4 .. 7
  CHECK(h->looks.front().seq == 4);
  CHECK(h->looks_pruned == 3);
  ts.extend(rec.stores, *h);
  CHECK(seqs(ts.points(SeriesId::P_EXIST)) == std::vector<std::uint64_t>{4, 5, 6, 7});
  CHECK(seqs(ts.points(SeriesId::LOOK_LEN)) == std::vector<std::uint64_t>{4, 5, 6, 7});
  // Rows dropped before the index ever saw them are simply absent.
  Records late(4, 0);
  for (int i = 0; i < 7; ++i) late.add(look_row(late, done_look(1, static_cast<std::uint64_t>(i + 1), 1'000'000 + i * 250'000)));
  HistoryIndex fresh;
  fresh.update(late.stores);
  CHECK(fresh.track(1)->looks.size() == 4);
  CHECK(fresh.track(1)->looks_pruned == 0);
  TrackSeries ts2(1, 0);
  ts2.extend(late.stores, *fresh.track(1));
  CHECK(seqs(ts2.points(SeriesId::P_EXIST)) == std::vector<std::uint64_t>{4, 5, 6, 7});
}

TEST_CASE("index: the rows of a new run start the index again", "[gui_detail]") {
  Records rec;
  for (int i = 0; i < 4; ++i) rec.add(look_row(rec, done_look(1, static_cast<std::uint64_t>(i + 1), 1'000'000 + i * 250'000)));
  HistoryIndex idx;
  idx.update(rec.stores);
  const std::uint64_t e0 = idx.epoch();
  Records next;  // a new run: the session reset its stores
  next.add(look_row(next, done_look(2, 1, 900'000)));
  idx.update(next.stores);
  CHECK(idx.epoch() == e0 + 1);
  CHECK(idx.track(1) == nullptr);
  REQUIRE(idx.track(2) != nullptr);
  CHECK(idx.track(2)->looks.size() == 1);
  // The session fills the same stores with a run that is already longer when the details show it.
  Records longer;
  for (int i = 0; i < 3; ++i)
    longer.add(look_row(longer, done_look(3, static_cast<std::uint64_t>(i + 1), 1'000'000 + i * 250'000)));
  next.stores = longer.stores;
  idx.update(next.stores);
  CHECK(idx.epoch() == e0 + 2);
  CHECK(idx.track(2) == nullptr);
  REQUIRE(idx.track(3) != nullptr);
  CHECK(idx.track(3)->looks.size() == 3);
}

TEST_CASE("series: detection statistic, threshold and miss marks (13.2.11 first row)", "[gui_detail]") {
  Records rec;
  Look a = done_look(1, 1, 1'000'000);  // BLAIR-OR, detected in dwell 0 only
  a.y = {20.0, kNaN, kNaN, kNaN, kNaN, kNaN};
  rec.add(look_row(rec, a));
  Look m = done_look(1, 2, 1'250'000);  // a miss look: no assigned detection
  m.detected = 0;
  rec.add(look_row(rec, m));
  Look n = done_look(1, 3, 1'500'000);  // NCI: the integrated Z; per-dwell values are not drawn
  n.combine = "NCI";
  n.snr = 50.0;
  n.threshold = 20.3;
  n.y = {40.0, kNaN, kNaN, kNaN, kNaN, kNaN};
  rec.add(look_row(rec, n));
  Look d = done_look(1, 4, 1'750'000);  // discarded: no execution, no statistic
  d.state = "DISCARDED";
  d.start = d.end = -1;
  d.detected = -1;
  d.y = {30.0, kNaN, kNaN, kNaN, kNaN, kNaN};
  rec.add(look_row(rec, d));
  HistoryIndex idx;
  idx.update(rec.stores);
  TrackSeries ts(1, 0);
  ts.extend(rec.stores, *idx.track(1));

  const auto& dw = ts.points(SeriesId::DWELL_STAT);
  REQUIRE(dw.size() == 1);
  CHECK(dw[0].t_us == 1'000'000);
  CHECK(dw[0].y == 10.0 * std::log10(20.0));
  CHECK(dw[0].column == look_col::kY0);
  CHECK(dw[0].aux == 0);
  const auto& nci = ts.points(SeriesId::NCI_STAT);
  REQUIRE(nci.size() == 1);
  CHECK(nci[0].y == 10.0 * std::log10(50.0));
  CHECK(nci[0].column == look_col::kSnr);
  const auto& thr = ts.points(SeriesId::THRESHOLD);
  REQUIRE(thr.size() == 3);  // the three executed looks
  CHECK(thr[2].y == 10.0 * std::log10(20.3));
  const auto& miss = ts.points(SeriesId::MISS);
  REQUIRE(miss.size() == 1);
  CHECK(miss[0].seq == 2);
  CHECK(miss[0].y == 10.0 * std::log10(13.0));  // on the threshold line
  CHECK(ts.points(SeriesId::K).size() == 3);
  CHECK(ts.points(SeriesId::LOOK_LEN).size() == 3);
  CHECK(ts.points(SeriesId::LOOK_LEN)[0].y == 2.05);   // end - start = 2050 us in ms
  CHECK(ts.points(SeriesId::LOOK_LEN)[0].column == -1);
  CHECK(ts.points(SeriesId::REL_DEADLINE).size() == 4);  // d - r exists for every row
  CHECK(ts.points(SeriesId::REL_DEADLINE)[3].y == 251.0);
  CHECK(ts.points(SeriesId::LATENESS).size() == 3);
  CHECK(ts.points(SeriesId::LATENESS)[0].y == -1.0);
}

TEST_CASE("series: NIS dimension, existence, misses and revisit columns", "[gui_detail]") {
  Records rec;
  Look a = done_look(1, 1, 1'000'000);
  a.nis = 2.5;
  a.nis_dim = 3;
  a.pd_hat = 0.85;
  a.cons_miss = 0;
  a.interval = 250'000;
  rec.add(look_row(rec, a));
  Look b = done_look(1, 2, 1'250'000);
  b.nis = 0.4;
  b.nis_dim = 2;
  b.cons_miss = 1;
  rec.add(look_row(rec, b));
  HistoryIndex idx;
  idx.update(rec.stores);
  TrackSeries ts(1, 0);
  ts.extend(rec.stores, *idx.track(1));
  REQUIRE(ts.points(SeriesId::NIS).size() == 2);
  CHECK(ts.points(SeriesId::NIS)[0].aux == 3);
  CHECK(ts.points(SeriesId::NIS)[1].aux == 2);
  CHECK(ts.nis_dims() == ((1u << 3) | (1u << 2)));
  CHECK(ts.points(SeriesId::P_EXIST).size() == 2);
  CHECK(ts.points(SeriesId::PD_HAT).size() == 1);
  CHECK(ts.points(SeriesId::CONS_MISS).size() == 2);
  CHECK(ts.points(SeriesId::CONS_MISS)[1].y == 1.0);
  REQUIRE(ts.points(SeriesId::INTERVAL).size() == 1);
  CHECK(ts.points(SeriesId::INTERVAL)[0].y == 250.0);
}

TEST_CASE("series: a target window takes truth columns only from rows bound to that target", "[gui_detail]") {
  Records rec;
  Look a = done_look(1, 1, 1'000'000);
  a.target = 7;
  a.nees3 = 2.0;
  a.nees6 = 5.0;
  a.aim_b_bw = 0.1;
  a.aim_e_bw = -0.05;
  a.aim_r_m = 12.0;
  a.est_pos = 30.0;
  a.est_vel = 3.0;
  a.truth_a = 29.4;
  a.man = {1, 1, -1, -1};
  rec.add(look_row(rec, a));
  Look b = done_look(1, 2, 1'250'000);  // the same track, then bound to another target
  b.target = 9;
  b.nees3 = 3.0;
  b.truth_a = 0.5;
  b.man = {0, 0, -1, -1};
  rec.add(look_row(rec, b));
  rec.add(dwell_row(rec, DwellTruth{1, 1, 997'950, 0, 2, 7, true, 25.0, true}));
  rec.add(dwell_row(rec, DwellTruth{1, 1, 998'950, 1, 2, 7, true, 12.0, false}));
  rec.add(dwell_row(rec, DwellTruth{1, 2, 1'247'950, 0, 2, 3, false, 18.0, false}));  // another target in the gate
  rec.add(dwell_row(rec, DwellTruth{1, 2, 1'248'950, 1, 2, 9, true, kNaN, false}));    // bin not computed

  HistoryIndex idx;
  idx.update(rec.stores);
  TrackSeries target7(1, 7);
  target7.extend(rec.stores, *idx.track(1));
  CHECK(target7.points(SeriesId::NEES3).size() == 1);
  CHECK(target7.points(SeriesId::NEES6).size() == 1);
  CHECK(target7.points(SeriesId::AIM_B).size() == 1);
  CHECK(target7.points(SeriesId::AIM_R).size() == 1);
  CHECK(target7.points(SeriesId::EST_POS).size() == 1);
  CHECK(target7.points(SeriesId::TRUTH_A).size() == 1);
  REQUIRE(target7.points(SeriesId::MAN0).size() == 1);
  CHECK(target7.points(SeriesId::MAN0)[0].y == 29.4);  // on the acceleration curve
  CHECK(target7.points(SeriesId::MAN1).size() == 1);
  CHECK(target7.points(SeriesId::MAN2).empty());
  CHECK(target7.points(SeriesId::P_EXIST).size() == 2);  // operator columns: every row of the track
  REQUIRE(target7.points(SeriesId::OBS_DET).size() == 1);
  CHECK(target7.points(SeriesId::OBS_DET)[0].y == 10.0 * std::log10(25.0));
  CHECK(target7.points(SeriesId::OBS_DET)[0].t_us == 997'950);
  REQUIRE(target7.points(SeriesId::OBS_NODET).size() == 1);
  CHECK(target7.points(SeriesId::OBS_NODET)[0].aux == 1);  // dwell index

  TrackSeries track(1, 0);  // track window: every looks.csv row; dwells.csv rows of the bound target
  track.extend(rec.stores, *idx.track(1));
  CHECK(track.points(SeriesId::NEES3).size() == 2);
  CHECK(track.points(SeriesId::TRUTH_A).size() == 2);
  CHECK(track.points(SeriesId::MAN0).size() == 1);
  CHECK(track.points(SeriesId::OBS_DET).size() == 1);
  CHECK(track.points(SeriesId::OBS_NODET).size() == 1);  // the unbound target-3 row and the empty value are left out
}

TEST_CASE("series: a row whose tokens have not arrived is decoded later, once", "[gui_detail]") {
  Records rec;
  rec.hold_strings_from(1);  // the first snapshot's string area was full: every token still shows "?"
  rec.add(look_row(rec, done_look(1, 1, 1'000'000)));
  HistoryIndex idx;
  idx.update(rec.stores);
  TrackSeries ts(1, 0);
  ts.extend(rec.stores, *idx.track(1));
  CHECK(ts.points(SeriesId::THRESHOLD).empty());
  CHECK(ts.points(SeriesId::P_EXIST).empty());
  rec.release_strings();
  ts.extend(rec.stores, *idx.track(1));
  CHECK(ts.points(SeriesId::THRESHOLD).size() == 1);
  CHECK(ts.points(SeriesId::P_EXIST).size() == 1);
  ts.extend(rec.stores, *idx.track(1));
  CHECK(ts.points(SeriesId::P_EXIST).size() == 1);
}

TEST_CASE("series: the synthetic run decodes into time-ordered series for every plot", "[gui_detail]") {
  Records rec;
  const std::vector<detail_fixture::SynthTrack> tracks{{1, 1, 1'000'000, 250'000, 80, 2, 11, false},
                                                       {2, 1, 9'000'000, 250'000, 60, 1, 12, false},
                                                       {3, 2, 1'500'000, 500'000, 40, 3, 13, true}};
  detail_fixture::synth_run(rec, tracks, 40'000'000);
  HistoryIndex idx;
  idx.update(rec.stores);
  for (const auto& st : tracks) {
    TrackSeries ts(st.track, st.target);
    ts.extend(rec.stores, *idx.track(st.track));
    for (std::size_t s = 0; s < kSeriesCount; ++s) {
      const auto& p = ts.points(static_cast<SeriesId>(s));
      for (std::size_t i = 1; i < p.size(); ++i) CHECK(p[i - 1].t_us <= p[i].t_us);
    }
    CHECK(!ts.points(st.nci ? SeriesId::NCI_STAT : SeriesId::DWELL_STAT).empty());
    CHECK(!ts.points(SeriesId::MISS).empty());
    CHECK(!ts.points(SeriesId::OBS_NODET).empty());
    CHECK(!ts.points(SeriesId::MAN0).empty());
  }
  CHECK(idx.tracks_of_target(1).size() == 2);
}
