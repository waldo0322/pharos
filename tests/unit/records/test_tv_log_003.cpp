// SPDX-License-Identifier: MIT
// TV-LOG-003 (CH12 12.8.5, TST-LOG-021): the 20 sample records of the five streams, the stream
// hashes and the result hash, bit exact. Expected bytes and hashes are copied from the CH12 table.
// Field values: the key-value column of that table, completed with the sample data of the generator
// tools/python/ch12/tv_log.py (RECORDS, TARGET0, P_INIT, P_UPD), which the table does not list in full.
#include "core/records/eval_records.hpp"  // first: the record headers must be self-contained
#include "core/records/meas_records.hpp"
#include "core/records/timeline_records.hpp"
#include "core/records/track_records.hpp"
#include "core/records/truth_records.hpp"

#include <array>
#include <cmath>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/hash/record_hasher.hpp"
#include "records_test_util.hpp"

using namespace sim::core::records;
using sim::Mat;
using sim::Time;
using sim::TrackId;
using sim::Vec;
using sim::core::StreamId;
using sim::hash::RecordHasher;
using records_test::hex;

namespace {

struct Encoded {
  StreamId stream;
  std::string name;
  std::vector<std::byte> bytes;
};

template <HashRecord R>
Encoded enc(const R& r) {
  RecordBuffer buf;
  const EncodedRecord e = encode_record(r, buf);
  return {e.stream, R::kName, std::vector<std::byte>(e.bytes.begin(), e.bytes.end())};
}

static_assert(HashRecord<TruthSampleRec> && HashRecord<TruthSpawnRec> && HashRecord<TruthEndRec>);
static_assert(HashRecord<TimelineDwellRec> && HashRecord<TimelineJobRec> && HashRecord<TimelineStopRec> &&
              HashRecord<TimelineReservedRec> && HashRecord<TimelineCountRec>);
static_assert(HashRecord<MeasDetRec> && HashRecord<MeasTruthRowRec>);
static_assert(HashRecord<TrackInitRec> && HashRecord<TrackUpdateRec> && HashRecord<TrackMissRec> &&
              HashRecord<TrackConfirmRec> && HashRecord<TrackEndRec> && HashRecord<TrackInitStateRec>);
static_assert(HashRecord<EvalEventRec> && HashRecord<EvalTargetRec> && HashRecord<EvalMetricRec> &&
              HashRecord<EvalQuantRec>);
static_assert(!HashRecord<QuantPair>);

constexpr UpperTriangle6 kPInit = {2500.0, 0, 0, 0, 0, 0, 2500.0, 0, 0, 0, 0, 2500.0, 0, 0, 0, 10000.0, 0, 0, 10000.0, 0, 10000.0};
constexpr UpperTriangle6 kPUpd = {100.0, 0, 0, 10.0, 0, 0, 100.0, 0, 0, 10.0, 0, 400.0, 0, 0, 20.0, 25.0, 0, 0, 25.0, 0, 25.0};
const double kThreshold = 13.815510557964274;            // -ln(1e-6) of the table row (tv_log.py)
const double kSigmaRW8 = 90.0 / std::sqrt(12.0);         // CH06 EQ-06-038, one binary64 division
constexpr std::int32_t kGateBinW8 = 9;                   // J = rd[775 / 90] = 9 (tv_log.py)
const double kMu[] = {0.9, 0.1};
const double kZero2[] = {0.0, 0.0};
const std::int64_t kZero2i[] = {0, 0};
const QuantPair kQuant[] = {{-998000.0, 2}};

EvalEventRec event(Time t, EvalKind kind, TrackId track, Sub sub) {
  return {t, t, kind, 0, track, Cause::NONE, sub, CovReason::NONE, 0, false, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, kNoTarget};
}

EvalTargetRec target0() {
  EvalTargetRec r{};
  r.target_id = 0;
  r.cls = TargetClass::AIRCRAFT;
  r.class_id = "aircraft";
  r.weight = 1.0;
  r.decl_waveform = 8;
  r.rcs_mean_m2 = 1.0;
  r.t_spawn_us = 0;
  r.t_end_us = 4000000;
  r.end_reason = TruthEndReason::SCENARIO_END;
  r.t_cue_us = 1000000;
  r.t_in_us = 0;
  r.t_out_g_us = 4000000;
  r.out_reason = OutReason::SCENARIO_END;
  r.state = EvalState::CENSORED;
  r.cause = Cause::NONE;
  r.sub = Sub::SCENARIO_END;
  r.sub_cov = CovReason::NONE;
  r.t_evt_us = 4000000;
  r.primary_track_id = 1;
  r.t_conf_us = 1001000;
  r.t_mis_us = kNoTimeUs;
  r.n_swap = 0;
  r.t_f1_us = kNoTimeUs;
  r.t_del_us = 4000000;
  r.del_reason = TrackEndReason::SCENARIO_END;
  r.lambda_del_us = kNoTimeUs;
  r.lambda_vis_us = kNoTimeUs;
  r.waste_time_us = 0;
  r.waste_energy_j = 0.0;
  r.tc = 0.74975;
  r.n_acc = 2;
  r.sse_pos_m2 = 1.125;
  r.sse_vel_m2ps2 = 0.5;
  r.sse_pos_man_m2 = kZero2;
  r.n_acc_man = kZero2i;
  r.n_pt = 2;
  r.sse_ptr_m2 = 84.5;
  r.sse_ptx_m2 = 60.5;
  r.sum_nu = 0.0064;
  r.sum_ploss_db = 0.125;
  r.sum_nees3 = 0.025;
  r.sum_nees6 = 0.04;
  r.n_nees = 2;
  r.sum_nis = 0.8333333333333334;
  r.n_nis = 2;
  r.n_looks = 3;
  r.energy_j = 468.0;
  r.radar_time_s = 0.005;
  r.has_cost = true;
  r.e_bar_jps = 117.0;
  r.t_bar = 0.00125;
  r.c1 = 118.25;
  r.c2 = 242.0;
  r.t_samp_s = 1.3333333333333333;
  r.n_dl_miss = 0;
  r.n_pl = 2;
  r.sse_vel_man_m2ps2 = kZero2;
  r.t_ref_us = 1000000;
  r.covexit_residual_us = kNoTimeUs;
  r.tc_any = 0.74975;
  r.n_grid_cov = 80;
  r.n_lowelev = 0;
  r.sse_acc_m2ps4 = 0.03125;
  r.n_grid = 59;
  r.sse_pos_grid_m2 = 88.5;
  r.sse_vel_grid_m2ps2 = 14.75;
  r.sse_acc_grid_m2ps4 = 0.921875;
  r.n_man_on = 0;
  r.n_man_undet = 0;
  r.sum_lambda_man_us = 0;
  r.n_norow = 0;
  return r;
}

// The records in stream order, as in the CH12 12.8.5 table.
std::vector<Encoded> sample_records() {
  const Vec<3> p0{{10000.0, 60000.0, 3000.0}};
  const Vec<3> v0{{-150.0, 0.0, 0.0}};
  const Vec<3> z3{{0.0, 0.0, 0.0}};
  std::vector<Encoded> r;
  r.push_back(enc(TruthSpawnRec{0, 0, TargetClass::AIRCRAFT, 1.0, p0, v0}));
  r.push_back(enc(TruthSampleRec{0, 0, p0, v0, z3}));
  r.push_back(enc(TruthSampleRec{0, 50000, Vec<3>{{9992.5, 60000.0, 3000.0}}, v0, z3}));
  r.push_back(enc(TimelineDwellRec{2000000, 2001000, TaskKind::TRACK, 1, 2, 0, 2, 8, Combine::BLAIR_OR, 0.1625, 0.0495,
                                   61010.0, 775.0, kThreshold}));
  r.push_back(enc(TimelineDwellRec{2001000, 2002000, TaskKind::TRACK, 1, 2, 1, 2, 8, Combine::BLAIR_OR, 0.1625, 0.0495,
                                   61010.0, 775.0, kThreshold}));
  r.push_back(enc(TimelineJobRec{2002000, 2, TaskKind::TRACK, 1, JobState::DONE, JobEndCause::NONE, 2000000, 3000000,
                                 2000000, 2002000, 2, false}));
  r.push_back(enc(MeasDetRec{2, 2000000, 0, 1, kGateBinW8, 52.75, 61005.0, 0.16245, 0.04952, 0.0125, -0.004, kSigmaRW8,
                             0.00075, 0.0008, 0.0, 2000000, AngleSrc::MONOPULSE, false, 0, false, false, 1}));
  r.push_back(enc(MeasTruthRowRec{.start_us = 2000000, .idx = 0, .target_id = 0, .t_truth_us = 2000000,
                                  .range_m = 61003.5, .b_rad = 0.16241, .e_rad = 0.04949, .vr_mps = -24.5,
                                  .bin = kGateBinW8, .rcs_m2 = 0.8125, .snr_mean_lin = 58.5, .snr_inst_lin = 46.25,
                                  .sigma_lin = 0.9921875, .pointing_loss_db = 0.0625, .scan_gain_db = -0.125,
                                  .doppler_loss_db = 0.0, .illum = 1, .has_obs = true, .obs_snr_lin = 52.75}));
  r.push_back(enc(TrackInitStateRec{1, 1000000, Vec<6>{{9852.0, 60004.0, 2996.0, -148.0, 1.0, 0.0}}, kPInit}));
  r.push_back(enc(TrackUpdateRec{1, 2000000, 2, false, Vec<6>{{9850.25, 60010.5, 2995.0, -149.5, 0.25, -0.125}}, kPUpd,
                                 kMu, true, 0.995, 1.25}));
  r.push_back(enc(TrackMissRec{1, 3002000, 3, true, 0.9, 0.85, 1}));
  r.push_back(enc(event(0, EvalKind::EVAL_COV_ENTER, 0, Sub::NONE)));
  r.push_back(enc(event(1001000, EvalKind::EVAL_PRIMARY, 1, Sub::NONE)));
  r.push_back(enc(event(4000000, EvalKind::EVAL_CENSOR, 1, Sub::SCENARIO_END)));
  r.push_back(enc(target0()));
  r.push_back(enc(EvalMetricRec{1, "FAIL_FRAC", "ALL", Form::RATIO, true, 0.0, 1.0, 0.0, 1}));
  r.push_back(enc(EvalMetricRec{10, "RMSE_POS_M", "ALL", Form::RMS, true, 1.125, 2.0, 0.0, 2}));
  r.push_back(enc(EvalMetricRec{28, "LATENESS_Q0_US", "ALL", Form::QUANT, true, 0.0, 0.0, 0.0, 2}));
  r.push_back(enc(EvalMetricRec{0, "N_TARGETS", "ALL", Form::COUNT, true, 0.0, 0.0, 0.0, 1}));
  r.push_back(enc(EvalQuantRec{28, kQuant}));
  return r;
}

struct Expected {
  const char* name;
  std::size_t length;
  const char* hex;
};

// CH12 12.8.5, record table (length and record bytes columns), in table order.
const Expected kExpected[] = {
    {"truth/SPAWN", 72, "02000000000000000000000000000100000000000000f03f000000000088c34000000000004ced40000000000070a7400000000000c062c000000000000000000000000000000000"},
    {"truth/SAMPLE", 86, "0100000000000000000000000000000000000088c34000000000004ced40000000000070a7400000000000c062c000000000000000000000000000000000000000000000000000000000000000000000000000000000"},
    {"truth/SAMPLE", 86, "01000000000050c3000000000000000000004084c34000000000004ced40000000000070a7400000000000c062c000000000000000000000000000000000000000000000000000000000000000000000000000000000"},
    {"timeline/DWELL", 77, "010080841e000000000068881e000000000001000100000002000000000000000002080100cdccccccccccc43ff2d24d621058a93f0000000040caed400000000000388840a0ff8f998aa12b40"},
    {"timeline/DWELL", 77, "010068881e0000000000508c1e000000000001000100000002000000000000000102080100cdccccccccccc43ff2d24d621058a93f0000000040caed400000000000388840a0ff8f998aa12b40"},
    {"timeline/JOB", 62, "0200508c1e000000000002000000000000000100010000000100000080841e0000000000c0c62d000000000080841e0000000000508c1e00000000000200"},
    {"meas/DET", 122, "0100020000000000000080841e00000000000001090000000000000000604a4000000000a0c9ed40091b9e5e29cbc43f5feffe78af5aa93f9a9999999999893ffca9f1d24d6270bfe0c7d23913fb3940fa7e6abc7493483f2d431cebe2364a3f000000000000000080841e000000000001000000000000000001"},
    {"meas/TRUTH_ROW", 128, "020080841e0000000000000000000080841e00000000000000000070c9ed40d28c45d3d9c9c43fbb44f5d6c056a93f00000000008038c009000000000000000000ea3f0000000000404d4000000000002047400000000000c0ef3f000000000000b03f000000000000c0bf000000000000000001000000010000000000604a40"},
    {"track/INIT_STATE", 230, "06000100000040420f000000000000000000003ec34000000000804ced40000000000068a74000000000008062c0000000000000f03f0000000000000000000000000088a34000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000088a3400000000000000000000000000000000000000000000000000000000000000000000000000088a340000000000000000000000000000000000000000000000000000000000088c34000000000000000000000000000000000000000000088c3400000000000000000000000000088c340"},
    {"track/UPDATE", 273, "02000100000080841e000000000002000000000000000000000000203dc34000000000504ded40000000000066a7400000000000b062c0000000000000d03f000000000000c0bf00000000000059400000000000000000000000000000000000000000000024400000000000000000000000000000000000000000000059400000000000000000000000000000000000000000000024400000000000000000000000000000794000000000000000000000000000000000000000000000344000000000000039400000000000000000000000000000000000000000000039400000000000000000000000000000394002cdccccccccccec3f9a9999999999b93f01d7a3703d0ad7ef3f000000000000f43f"},
    {"track/MISS", 43, "03000100000090ce2d0000000000030000000000000001cdccccccccccec3f333333333333eb3f01000000"},
    {"eval/EVENT", 88, "010000000000000000000000000000000000010000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000ffffffff"},
    {"eval/EVENT", 88, "010028460f000000000028460f0000000000020000000000010000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000ffffffff"},
    {"eval/EVENT", 88, "010000093d000000000000093d0000000000060000000000010000000000130000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000ffffffff"},
    {"eval/TARGET", 505, "0200000000000100080000006169726372616674000000000000f03f08000000000000f03f000000000000000000093d0000000000030040420f0000000000000000000000000000093d00000000000600020000001300000000093d00000000000100000028460f0000000000ffffffffffffffff00000000ffffffffffffffff00093d00000000000a00ffffffffffffffffffffffffffffffff00000000000000000000000000000000cba145b6f3fde73f0200000000000000000000000000f23f000000000000e03f020000000000000000000000000000000000000000000000000000000000000000020000000000000000000000002055400000000000404e402d431cebe2367a3f000000000000c03f9a9999999999993f7b14ae47e17aa43f0200000000000000abaaaaaaaaaaea3f020000000000000003000000000000000000000000407d407b14ae47e17a743f010000000000405d407b14ae47e17a543f0000000000905d400000000000406e40555555555555f53f00000000020000000000000000000000000000000000000040420f0000000000ffffffffffffffffcba145b6f3fde73f50000000000000000000000000000000000000000000a03f3b0000000000000000000000002056400000000000802d40000000000080ed3f0000000000000000000000000000000000000000"},
    {"eval/METRIC", 61, "030001000000090000004641494c5f4652414303000000414c4c0100010000000000000000000000000000f03f00000000000000000100000000000000"},
    {"eval/METRIC", 62, "03000a0000000a000000524d53455f504f535f4d03000000414c4c020001000000000000f23f000000000000004000000000000000000200000000000000"},
    {"eval/METRIC", 66, "03001c0000000e0000004c4154454e4553535f51305f555303000000414c4c0400010000000000000000000000000000000000000000000000000200000000000000"},
    {"eval/METRIC", 61, "030000000000090000004e5f5441524745545303000000414c4c0500010000000000000000000000000000000000000000000000000100000000000000"},
    {"eval/QUANT", 26, "04001c0000000100000000000000e0742ec10200000000000000"},
};

struct ExpectedStream {
  std::uint64_t records;
  std::uint64_t bytes;
  const char* digest;
};

// CH12 12.8.5, stream table, in CH03 3.8.1 order.
const ExpectedStream kStreams[] = {
    {3, 267, "e41bbc5a02abebcfaf14d6151dddc58293aab96a70139278f907853ec3cd79c6"},
    {3, 242, "8260644e492352e1ba74545f0cebf78dd48767913fdbf6d7c3ce0f0422138b49"},
    {2, 268, "946a5c6d24c959bbf1f52d3081fb60b1e90bb3b87ff65acdadbfa0fd495d514b"},
    {3, 569, "03991384d503eb3b7dd5f74fe61cf9d10e5dd47985759b2c791e14bbfcf33831"},
    {9, 1091, "f19080d8558aef2f33b84720f8ecadf2612144e47fcc5109a8939e974a696316"},
};

}  // namespace

TEST_CASE("TV-LOG-003 record bytes", "[records][TV-LOG-003]") {
  const std::vector<Encoded> recs = sample_records();
  REQUIRE(recs.size() == std::size(kExpected));
  for (std::size_t i = 0; i < recs.size(); ++i) {
    INFO("row " << i << " " << kExpected[i].name);
    CHECK(recs[i].name == kExpected[i].name);
    CHECK(recs[i].bytes.size() == kExpected[i].length);
    CHECK(hex(recs[i].bytes) == kExpected[i].hex);
  }
}

TEST_CASE("TV-LOG-003 record lengths follow the CH12 12.8.3 byte column", "[records][TV-LOG-003]") {
  const std::vector<Encoded> recs = sample_records();
  CHECK(recs[9].bytes.size() == 257 + 8 * 2);         // UPDATE: 257 + 8 n_modes
  CHECK(recs[14].bytes.size() == 449 + 8 + 24 * 2);   // TARGET: 449 + L + 24 n_man, "aircraft", n_man = 2
  CHECK(recs[15].bytes.size() == 49 + 9 + 3);         // METRIC: 49 + L1 + L2
  CHECK(recs[19].bytes.size() == 10 + 16 * 1);        // QUANT: 10 + 16 n_pairs
}

TEST_CASE("TV-LOG-003 MISS byte breakdown of CH12 12.8.5", "[records][TV-LOG-003]") {
  RecordBuffer buf;
  const std::string h = hex(encode(TrackMissRec{1, 3002000, 3, true, 0.9, 0.85, 1}, buf));
  CHECK(h == std::string("0300") + "01000000" + "90ce2d0000000000" + "0300000000000000" + "01" + "cdccccccccccec3f" +
                 "333333333333eb3f" + "01000000");
}

TEST_CASE("TV-LOG-003 stream hashes and result hash", "[records][TV-LOG-003]") {
  RecordHasher hasher;
  for (const Encoded& e : sample_records()) hasher.add(e.stream, e.bytes);
  const sim::hash::ResultSummary s = hasher.summary();
  for (std::size_t i = 0; i < 5; ++i) {
    INFO("stream " << s.streams[i].name);
    CHECK(s.streams[i].name == kStreamName[i]);
    CHECK(s.streams[i].major == 1);
    CHECK(s.streams[i].records == kStreams[i].records);
    CHECK(s.streams[i].bytes == kStreams[i].bytes);
    CHECK(s.streams[i].digest.hex() == kStreams[i].digest);
  }
  CHECK(s.result.hex() == "19137c4d933226080171bfd879d0b9ddab5270bba99c6116bc6fe0343eb6ea24");
  CHECK(s.result.hex16() == "19137c4d93322608");
}

TEST_CASE("TV-LOG-003 P_ut of the sample is the EQ-12-005 upper triangle", "[records][TV-LOG-003]") {
  Mat<6, 6> p{};
  const double d[6] = {2500.0, 2500.0, 2500.0, 10000.0, 10000.0, 10000.0};
  for (int i = 0; i < 6; ++i) p.m[i][i] = d[i];
  CHECK(upper_triangle(p) == kPInit);
  Mat<6, 6> q{};
  for (int i = 0; i < 6; ++i) q.m[i][i] = (i < 2 ? 100.0 : i == 2 ? 400.0 : 25.0);
  q.m[0][3] = q.m[3][0] = 10.0;
  q.m[1][4] = q.m[4][1] = 10.0;
  q.m[2][5] = q.m[5][2] = 20.0;
  CHECK(upper_triangle(q) == kPUpd);
}
