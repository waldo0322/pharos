// SPDX-License-Identifier: MIT
// Canonical encoding (CH03 3.8.2, EQ-03-023) and the CH12 12.8.3 record rules: widths, the flag rule
// for reals that may be undefined, E-NUM on non-finite reals, variable-length records.
#include "core/records/record_writer.hpp"  // first: the header must be self-contained

#include <xmmintrin.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/records/eval_records.hpp"
#include "core/records/meas_records.hpp"
#include "core/records/timeline_records.hpp"
#include "core/records/track_records.hpp"
#include "core/records/truth_records.hpp"
#include "records_test_util.hpp"

using namespace sim::core::records;
using sim::Vec;
using records_test::hex;

namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();
const double kInf = std::numeric_limits<double>::infinity();

std::string one_real(double x) {
  RecordBuffer b;
  RecordWriter w(b, "test");
  w.f64(x);
  return hex(w.bytes());
}

}  // namespace

TEST_CASE("EQ-03-023 real encoding", "[records][writer]") {
  CHECK(one_real(0.0) == "0000000000000000");
  CHECK(one_real(-0.0) == "0000000000000000");
  CHECK(one_real(1.0) == "000000000000f03f");
  CHECK(one_real(-150.0) == "0000000000c062c0");
  CHECK(one_real(5e-324) == "0100000000000000");          // smallest subnormal keeps its bits
  CHECK(one_real(-std::numeric_limits<double>::denorm_min()) == "0100000000000080");
  CHECK(one_real(std::numeric_limits<double>::max()) == "ffffffffffffef7f");
  CHECK_THROWS_AS(one_real(kNaN), EncodeError);
  CHECK_THROWS_AS(one_real(kInf), EncodeError);
  CHECK_THROWS_AS(one_real(-kInf), EncodeError);
}

TEST_CASE("EQ-03-023 zero test reads the bits, not the MXCSR DAZ view of them", "[records][writer]") {
  // With DAZ set, SSE compares read a subnormal as zero; the encoding must still keep its bits.
  volatile double smallest = std::numeric_limits<double>::denorm_min();
  const unsigned int saved = _mm_getcsr();
  std::string h;
  bool threw = false;
  _mm_setcsr(saved | 0x0040u);   // MXCSR.DAZ
  try {
    h = one_real(smallest);
  } catch (...) {
    threw = true;
  }
  _mm_setcsr(saved);
  CHECK_FALSE(threw);
  CHECK(h == "0100000000000000");
  CHECK(one_real(-0.0) == "0000000000000000");
}

TEST_CASE("integer, boolean, enum and string encodings", "[records][writer]") {
  RecordBuffer b;
  RecordWriter w(b, "test");
  w.u8(0xAB);
  w.boolean(true);
  w.boolean(false);
  w.u16(0x1234);
  w.u32(0xDEADBEEFu);
  w.i32(-1);
  w.u64(0x0102030405060708ull);
  w.i64(-2);
  w.code(Combine::BLAIR_OR);
  w.str("ab");
  w.str("");
  CHECK(hex(w.bytes()) == "ab0100" "3412" "efbeadde" "ffffffff" "0807060504030201" "feffffffffffffff" "0100"
                          "020000006162" "00000000");
  CHECK(w.size() == 1 + 2 + 2 + 4 + 4 + 8 + 8 + 2 + 6 + 4);
}

TEST_CASE("a writer clears and reuses its buffer", "[records][writer]") {
  RecordBuffer b;
  {
    RecordWriter w(b, "test");
    w.u64(1);
  }
  const auto cap = b.capacity();
  RecordWriter w2(b, "test");
  CHECK(w2.size() == 0);
  w2.u8(7);
  CHECK(hex(w2.bytes()) == "07");
  CHECK(b.capacity() == cap);
}

TEST_CASE("EncodeError names the record and the real value", "[records][writer]") {
  RecordBuffer b;
  TrackUpdateRec u{};
  const double mu[] = {0.5, kNaN};
  u.mu = mu;
  u.has_p = true;
  u.p_exist = 0.5;
  u.nis = 1.0;
  try {
    encode(u, b);
    FAIL("no EncodeError");
  } catch (const EncodeError& e) {
    CHECK(std::strcmp(e.rule, "NONFINITE") == 0);
    CHECK(std::strcmp(e.what(), "NONFINITE") == 0);
    CHECK(std::strcmp(e.where, "track/UPDATE") == 0);
    CHECK(e.index == 6 + 21 + 1);   // x (6), P_ut (21), then mu[1]
  }
}

TEST_CASE("CH12 12.8.3 flag rule: undefined reals are 0.0 whatever they hold", "[records][writer]") {
  RecordBuffer b1;
  RecordBuffer b2;
  // MISS with has_p = 0: p_exist and pd_hat_used may be NaN (CH07 7.13.1) and encode as 0.0.
  const auto m1 = encode(TrackMissRec{1, 3002000, 3, false, kNaN, kNaN, 2}, b1);
  const auto m2 = encode(TrackMissRec{1, 3002000, 3, false, 0.0, 0.0, 2}, b2);
  CHECK(hex(m1) == hex(m2));
  CHECK(hex(m1).substr(2 * 22, 2 * 17) == "00" "0000000000000000" "0000000000000000");
  // With has_p = 1 a NaN is E-NUM.
  CHECK_THROWS_AS(encode(TrackMissRec{1, 3002000, 3, true, kNaN, 0.5, 2}, b1), EncodeError);

  // UPDATE: has_p = 0 zeroes p_exist only; nis is always defined.
  TrackUpdateRec u{};
  u.has_p = false;
  u.p_exist = kNaN;
  u.nis = 2.0;
  const std::string h = hex(encode(u, b1));
  CHECK(h.size() == 2 * 257);
  CHECK(h.substr(h.size() - 2 * 17) == "00" "0000000000000000" "0000000000000040");
  u.nis = kNaN;
  CHECK_THROWS_AS(encode(u, b1), EncodeError);

  // TRUTH_ROW: has_obs = 0 zeroes obs_snr_lin.
  MeasTruthRowRec t{};
  t.has_obs = false;
  t.obs_snr_lin = kNaN;
  const std::string th = hex(encode(t, b1));
  CHECK(th.size() == 2 * 128);
  CHECK(th.substr(th.size() - 18) == "000000000000000000");

  // EVENT: has_err = 0 zeroes the six error reals.
  EvalEventRec e{};
  e.has_err = false;
  e.dr_m = e.db_rad = e.de_rad = e.thb_rad = e.the_rad = e.dn = kNaN;
  e.swap_to = kNoTarget;
  const std::string eh = hex(encode(e, b1));
  CHECK(eh.size() == 2 * 88);
  CHECK(eh.substr(2 * 36, 2 * 48) == std::string(96, '0'));
  e.has_err = true;
  CHECK_THROWS_AS(encode(e, b1), EncodeError);

  // METRIC: an empty a, b or y cell is 0.0.
  EvalMetricRec m{0, "N_TARGETS", "ALL", Form::COUNT, true, std::nullopt, std::nullopt, std::nullopt, 1};
  EvalMetricRec m0{0, "N_TARGETS", "ALL", Form::COUNT, true, 0.0, 0.0, 0.0, 1};
  CHECK(hex(encode(m, b1)) == hex(encode(m0, b2)));
  // A cell the form writes is E-NUM when it is not finite (a of a RATIO row).
  EvalMetricRec ratio{1, "FAIL_FRAC", "ALL", Form::RATIO, true, kNaN, 1.0, std::nullopt, 1};
  CHECK_THROWS_AS(encode(ratio, b1), EncodeError);
}

TEST_CASE("CH12 12.6.4 form table: METRIC writes only the cells its form fills", "[records][writer]") {
  // Bytes 19-42, after rec, e, metric "M", group "G", form, defined: a, b, y (8 bytes each); then n.
  RecordBuffer b;
  auto cells = [&b](const EvalMetricRec& r) { return hex(encode(r, b)).substr(2 * 19, 2 * 24); };
  const std::string zero(16, '0');
  const std::string one = "000000000000f03f";
  const std::string two = "0000000000000040";
  const std::string three = "0000000000000840";
  const EvalMetricRec all{5, "M", "G", Form::RATIO, true, 1.0, 2.0, 3.0, 4};
  CHECK(hex(encode(all, b)).size() == 2 * (49 + 1 + 1));

  EvalMetricRec r = all;
  CHECK(cells(r) == one + two + zero);              // RATIO: a, b; y empty
  r.form = Form::RMS;
  CHECK(cells(r) == one + two + zero);              // RMS: a, b; y empty
  r.form = Form::MEAN;
  CHECK(cells(r) == zero + zero + three);           // MEAN: y; a, b empty
  for (Form f : {Form::QUANT, Form::COUNT, Form::KM, Form::AJ, Form::NONE}) {
    r.form = f;
    INFO("form " << code(f));
    CHECK(cells(r) == zero + zero + zero);          // QUANT, COUNT: all three empty
  }

  // A QUANT row of the summary rows carries Q_p in y (src/log/summary_rows.hpp); the record holds 0.0.
  const EvalMetricRec quant_with_qp{28, "LATENESS_Q0_US", "ALL", Form::QUANT, true, std::nullopt, std::nullopt,
                                    -998000.0, 2};
  RecordBuffer b2;
  CHECK(hex(encode(quant_with_qp, b)) ==
        hex(encode(EvalMetricRec{28, "LATENESS_Q0_US", "ALL", Form::QUANT, true, 0.0, 0.0, 0.0, 2}, b2)));

  // A cell the form leaves empty is not read, so a non-finite value there is no E-NUM; in a cell it fills, it is.
  r = all;
  r.y = kNaN;
  CHECK(cells(r) == one + two + zero);
  r.form = Form::MEAN;
  CHECK_THROWS_AS(encode(r, b), EncodeError);
  r.y = 3.0;
  r.a = kInf;
  r.b = kNaN;
  CHECK(cells(r) == zero + zero + three);
  r.form = Form::RMS;
  try {
    encode(r, b);
    FAIL("no EncodeError");
  } catch (const EncodeError& e) {
    CHECK(std::strcmp(e.where, "eval/METRIC") == 0);
    CHECK(e.index == 0);
  }
}

TEST_CASE("TARGET cost reals: has_cost and n_looks", "[records][writer]") {
  EvalTargetRec r{};
  r.class_id = "x";
  r.has_cost = false;
  r.n_looks = 5;
  r.e_bar_jps = r.t_bar = r.c1 = r.c2 = r.t_samp_s = kNaN;
  RecordBuffer b;
  const std::string h = hex(encode(r, b));
  CHECK(h.size() == 2 * (449 + 1));
  // has_cost u8 sits at byte 300 + L; the five cost reals follow it.
  CHECK(h.substr(2 * 301, 2 * 41) == std::string(82, '0'));
  // has_cost = 1 and n_looks = 0: t_samp_s alone is 0.0.
  r.has_cost = true;
  r.n_looks = 0;
  r.e_bar_jps = 117.0;
  r.t_bar = 0.00125;
  r.c1 = 118.25;
  r.c2 = 242.0;
  const std::string h2 = hex(encode(r, b));
  CHECK(h2.substr(2 * 301, 2) == "01");
  CHECK(h2.substr(2 * 302 + 2 * 32, 16) == "0000000000000000");
  r.t_samp_s = 1.5;
  r.n_looks = 1;
  CHECK(hex(encode(r, b)).substr(2 * 302 + 2 * 32, 16) == "000000000000f83f");
}

TEST_CASE("record lengths of CH12 12.8.3", "[records][writer]") {
  RecordBuffer b;
  CHECK(encode(TruthSampleRec{}, b).size() == 86);
  CHECK(encode(TruthSpawnRec{}, b).size() == 72);
  CHECK(encode(TruthEndRec{}, b).size() == 16);
  CHECK(encode(TimelineDwellRec{}, b).size() == 77);
  CHECK(encode(TimelineJobRec{}, b).size() == 62);
  CHECK(encode(TimelineStopRec{}, b).size() == 20);
  CHECK(encode(TimelineReservedRec{}, b).size() == 26);
  CHECK(encode(TimelineCountRec{0, "", 0.0}, b).size() == 18);
  CHECK(encode(TimelineCountRec{0, "n_calls", 0.0}, b).size() == 18 + 7);
  CHECK(encode(MeasDetRec{}, b).size() == 122);
  CHECK(encode(MeasTruthRowRec{}, b).size() == 128);
  CHECK(encode(TrackInitRec{}, b).size() == 24);
  CHECK(encode(TrackUpdateRec{}, b).size() == 257);
  const double mu3[] = {0.2, 0.3, 0.5};
  TrackUpdateRec u{};
  u.mu = mu3;
  CHECK(encode(u, b).size() == 257 + 8 * 3);
  CHECK(encode(TrackMissRec{}, b).size() == 43);
  CHECK(encode(TrackConfirmRec{}, b).size() == 22);
  CHECK(encode(TrackEndRec{}, b).size() == 16);
  CHECK(encode(TrackInitStateRec{}, b).size() == 230);
  CHECK(encode(EvalEventRec{}, b).size() == 88);
  EvalTargetRec t{};
  t.class_id = "heavy";
  const double man4[] = {1.0, 2.0, 3.0, 4.0};
  const std::int64_t man4i[] = {1, 2, 3, 4};
  t.sse_pos_man_m2 = man4;
  t.n_acc_man = man4i;
  t.sse_vel_man_m2ps2 = man4;
  CHECK(encode(t, b).size() == 449 + 5 + 24 * 4);
  CHECK(encode(EvalMetricRec{1, "FAIL_FRAC", "KIND_INIT", Form::RATIO, false, {}, {}, {}, 0}, b).size() ==
        49 + 9 + 9);
  const QuantPair q[] = {{-1.0, 1}, {0.0, 3}, {2.5, 1}};
  CHECK(encode(EvalQuantRec{3, q}, b).size() == 10 + 16 * 3);
  CHECK(encode(EvalQuantRec{3, {}}, b).size() == 10);
}

TEST_CASE("CH12 12.8.3 value-initialised records hold the no-value encodings", "[records][writer]") {
  RecordBuffer b;
  const EvalEventRec ev{};
  CHECK(ev.swap_to == kNoTarget);
  CHECK(ev.target_id == 0);
  const std::string eh = hex(encode(ev, b));
  CHECK(eh.size() == 2 * 88);
  CHECK(eh.substr(eh.size() - 8) == "ffffffff");   // swap_to, the last field

  const EvalTargetRec t{};
  for (sim::Time v : {t.t_cue_us, t.t_in_us, t.t_out_g_us, t.t_evt_us, t.t_conf_us, t.t_mis_us, t.t_f1_us, t.t_del_us,
                      t.lambda_del_us, t.lambda_vis_us, t.t_ref_us, t.covexit_residual_us})
    CHECK(v == kNoTimeUs);
  // Fields with a value in every targets.csv row stay zero.
  CHECK(t.t_spawn_us == 0);
  CHECK(t.t_end_us == 0);
  CHECK(t.waste_time_us == 0);
  CHECK(t.sum_lambda_man_us == 0);
  CHECK(t.target_id == 0);
  const std::string th = hex(encode(t, b));
  CHECK(th.size() == 2 * 449);
  // t_cue_us, t_in_us, t_out_g_us at bytes 47-70 (class_id empty).
  CHECK(th.substr(2 * 47, 2 * 24) == std::string(48, 'f'));
  CHECK(th.substr(2 * 29, 2 * 16) == std::string(32, '0'));   // t_spawn_us, t_end_us at bytes 29-44

  const TimelineJobRec j{};
  CHECK(j.start_us == kNoTimeUs);
  CHECK(j.end_us == kNoTimeUs);
  CHECK(j.release_us == 0);
  CHECK(j.deadline_us == 0);
  const std::string jh = hex(encode(j, b));
  CHECK(jh.size() == 2 * 62);
  CHECK(jh.substr(2 * 44, 2 * 16) == std::string(32, 'f'));   // start_us, end_us
  CHECK(jh.substr(2 * 28, 2 * 16) == std::string(32, '0'));   // release_us, deadline_us

  // Positional aggregate initialisation still sets every field.
  const TimelineJobRec p{1, 2, TaskKind::TRACK, 3, JobState::DONE, JobEndCause::NONE, 4, 5, 6, 7, 1, false};
  CHECK(p.start_us == 6);
  CHECK(p.end_us == 7);
}

TEST_CASE("record codes and the u16 rec header", "[records][writer]") {
  RecordBuffer b;
  CHECK(hex(encode(TruthEndRec{7, 1500000, TruthEndReason::DECLARED_END}, b)) ==
        "0400" "07000000" "60e3160000000000" "0100");
  CHECK(hex(encode(TimelineStopRec{100, 200, StopKind::DECISION}, b)) ==
        "0300" "6400000000000000" "c800000000000000" "0100");
  CHECK(hex(encode(TimelineReservedRec{0, 1000, 3}, b)) == "0400" "0000000000000000" "e803000000000000" "0300000000000000");
  CHECK(hex(encode(TrackInitRec{4, 10, InitCause::CUE, 77}, b)) ==
        "0100" "04000000" "0a00000000000000" "0100" "4d00000000000000");
  CHECK(hex(encode(TrackConfirmRec{4, 10, 0.5}, b)) == "0400" "04000000" "0a00000000000000" "000000000000e03f");
  CHECK(hex(encode(TrackEndRec{4, kNoTimeUs, TrackEndReason::SCENARIO_END}, b)) ==
        "0500" "04000000" "ffffffffffffffff" "0a00");
  CHECK(hex(encode(TimelineCountRec{2, "n", -0.0}, b)) == "0500" "02000000" "010000006e" "0000000000000000");
}

TEST_CASE("structural errors of variable-length records", "[records][writer]") {
  RecordBuffer b;
  EvalTargetRec t{};
  const double two[] = {0.0, 0.0};
  const std::int64_t one[] = {0};
  t.sse_pos_man_m2 = two;
  t.n_acc_man = one;
  t.sse_vel_man_m2ps2 = two;
  CHECK_THROWS_AS(encode(t, b), std::invalid_argument);
  const QuantPair dup[] = {{1.0, 1}, {1.0, 2}};
  CHECK_THROWS_AS(encode(EvalQuantRec{0, dup}, b), std::invalid_argument);
  const QuantPair desc[] = {{2.0, 1}, {1.0, 2}};
  CHECK_THROWS_AS(encode(EvalQuantRec{0, desc}, b), std::invalid_argument);
  const QuantPair nan[] = {{1.0, 1}, {kNaN, 2}};
  CHECK_THROWS_AS(encode(EvalQuantRec{0, nan}, b), EncodeError);   // NaN is E-NUM, not a structure error
  std::vector<double> many(256, 0.0);
  TrackUpdateRec u{};
  u.mu = many;
  CHECK_THROWS_AS(encode(u, b), std::length_error);
}
