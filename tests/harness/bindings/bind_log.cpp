// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_log.cpp. Bindings of the CH12 test vectors TV-LOG-001, 002, 003, 004, 006, 010 to the
// serial unit (number text, JSON reader and writer, JCS, prune, CSV rows, JSON Schema), the records unit (the
// encoders of CH12 12.8.3) and the record hasher of base. Keys: the docstring of tools/python/ch12/tv_emit.py.
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "bindings/bindings.hpp"
#include "bindings/json_edits.hpp"
#include "core/hash/record_hasher.hpp"
#include "core/hash/sha256.hpp"
#include "core/records/eval_records.hpp"
#include "core/records/meas_records.hpp"
#include "core/records/record_writer.hpp"
#include "core/records/timeline_records.hpp"
#include "core/records/track_records.hpp"
#include "core/records/truth_records.hpp"
#include "core/serial/csv.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/number.hpp"
#include "core/serial/schema.hpp"

namespace sim::test::tv {

namespace {

namespace rec = sim::core::records;
using sim::serial::Value;

std::string text_of(const sim::serial::NumberText& t) {
  if (!t.ok) throw TvError("number formatting refused a finite input");
  return std::string(t.buf, t.len);
}

std::string sha_hex(std::string_view bytes) { return sim::hash::to_hex(sim::hash::sha256(bytes)); }

std::string hex_of(std::span<const std::byte> b) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string s;
  s.reserve(2 * b.size());
  for (const std::byte x : b) {
    s.push_back(kDigits[std::to_integer<unsigned>(x) >> 4]);
    s.push_back(kDigits[std::to_integer<unsigned>(x) & 15u]);
  }
  return s;
}

std::vector<std::byte> bytes_of_hex(std::string_view h) {
  const auto nibble = [&](char c) -> unsigned {
    if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a' + 10);
    throw TvError("not lower-case hexadecimal: " + std::string(h.substr(0, 16)));
  };
  if (h.size() % 2 != 0) throw TvError("hexadecimal text of odd length");
  std::vector<std::byte> out(h.size() / 2);
  for (std::size_t i = 0; i < out.size(); ++i)
    out[i] = static_cast<std::byte>(nibble(h[2 * i]) << 4 | nibble(h[2 * i + 1]));
  return out;
}

std::string jcs_hash(const Value& v) {
  sim::serial::WriteResult r;
  std::string h = sim::serial::jcs_sha256_hex(v, &r);
  if (h.empty()) throw TvError("JCS refused the value at " + r.path);
  return h;
}

void prune(Value& v, const std::vector<std::string>& patterns) {
  std::vector<std::string_view> views(patterns.begin(), patterns.end());
  sim::serial::prune_paths(v, views);
}

// ---------------------------------------------------------------------------------------------- TV-LOG-001, 002

void log_001(const CaseContext& cx, Actuals& out) {
  const double x = std::bit_cast<double>(cx.in.u64("x_bits"));
  out.str("csv_json", text_of(sim::serial::format_txt(x)));
  out.str("toml", text_of(sim::serial::format_toml_float(x)));
  out.str("jcs", text_of(sim::serial::format_jcs_number(x)));
}

// EQ-12-013 and the config.hash rule of CH02 EQ-02-002 on a JSON object read from text.
void log_002(const CaseContext& cx, Actuals& out) {
  const Value v = parse_json_or_throw(cx.in.str("json"));
  std::string jcs;
  const sim::serial::WriteResult w = sim::serial::write_jcs(v, jcs);
  if (!w.ok()) throw TvError("JCS refused the value at " + w.path);
  out.str("jcs", jcs);
  out.i64("jcs_bytes", static_cast<std::int64_t>(jcs.size()));
  out.str("sha256_full", sha_hex(jcs));
  Value pruned = v;
  prune(pruned, cx.in.strs("prune"));
  out.str("hash_result_keys", jcs_hash(pruned));
}

// ---------------------------------------------------------------------------------------------- TV-LOG-003

template <class T>
  requires(sizeof(T) <= 4)
T narrow(const Inputs& in, std::string_view key) {
  const std::int64_t v = in.i64(key);
  if (v < static_cast<std::int64_t>(std::numeric_limits<T>::min()) ||
      v > static_cast<std::int64_t>(std::numeric_limits<T>::max()))
    throw TvError("input " + std::string(key) + " is outside its field type");
  return static_cast<T>(v);
}

template <class E>
E code(const Inputs& in, std::string_view key) {
  return static_cast<E>(narrow<std::uint16_t>(in, key));
}

bool flag(const Inputs& in, std::string_view key) {
  const std::int64_t v = in.i64(key);
  if (v != 0 && v != 1) throw TvError("input " + std::string(key) + " is not 0 or 1");
  return v == 1;
}

template <int N>
Vec<N> vec(const Inputs& in, std::string_view key) {
  const std::vector<double> x = in.f64s(key);
  if (x.size() != static_cast<std::size_t>(N)) throw TvError("input " + std::string(key) + " has the wrong length");
  Vec<N> v{};
  for (int i = 0; i < N; ++i) v.v[i] = x[static_cast<std::size_t>(i)];
  return v;
}

rec::UpperTriangle6 upper_triangle(const Inputs& in, std::string_view key) {
  const std::vector<double> x = in.f64s(key);
  rec::UpperTriangle6 u{};
  if (x.size() != u.size()) throw TvError("input " + std::string(key) + " is not 21 values");
  for (std::size_t i = 0; i < u.size(); ++i) u[i] = x[i];
  return u;
}

std::vector<double> counted_reals(const Inputs& in, std::string_view key, std::string_view count_key) {
  std::vector<double> x = in.f64s(key);
  if (x.size() != static_cast<std::size_t>(in.i64(count_key)))
    throw TvError("input " + std::string(key) + " does not hold " + std::string(count_key) + " values");
  return x;
}

template <class R>
std::string encoded(const R& r) {
  rec::RecordBuffer buf;
  const rec::EncodedRecord e = rec::encode_record(r, buf);
  if (e.stream != R::kStream) throw TvError("encoder returned another stream");
  return hex_of(e.bytes);
}

std::string encode_truth(const Inputs& in, const std::string& name) {
  if (name == "SPAWN") {
    rec::TruthSpawnRec r{};
    r.target_id = narrow<std::uint32_t>(in, "target_id");
    r.t_us = in.i64("t_us");
    r.cls = code<rec::TargetClass>(in, "class");
    r.rcs_mean_m2 = in.f64("rcs_mean_m2");
    r.p_enu_m = vec<3>(in, "p_enu_m");
    r.v_enu_mps = vec<3>(in, "v_enu_mps");
    return encoded(r);
  }
  if (name == "SAMPLE") {
    rec::TruthSampleRec r{};
    r.target_id = narrow<std::uint32_t>(in, "target_id");
    r.t_us = in.i64("t_us");
    r.p_enu_m = vec<3>(in, "p_enu_m");
    r.v_enu_mps = vec<3>(in, "v_enu_mps");
    r.a_enu_mps2 = vec<3>(in, "a_enu_mps2");
    return encoded(r);
  }
  throw TvError("no truth record " + name);
}

std::string encode_timeline(const Inputs& in, const std::string& name) {
  if (name == "DWELL") {
    rec::TimelineDwellRec r{};
    r.start_us = in.i64("start_us");
    r.end_us = in.i64("end_us");
    r.task_kind = code<rec::TaskKind>(in, "task_kind");
    r.track_id = narrow<std::uint32_t>(in, "track_id");
    r.job_id = in.u64("job_id");
    r.idx = narrow<std::uint8_t>(in, "idx");
    r.k = narrow<std::uint8_t>(in, "k");
    r.waveform = narrow<std::uint8_t>(in, "waveform");
    r.combine = code<rec::Combine>(in, "combine");
    r.b_hat_rad = in.f64("b_hat_rad");
    r.e_hat_rad = in.f64("e_hat_rad");
    r.r_hat_m = in.f64("r_hat_m");
    r.gate_half_m = in.f64("gate_half_m");
    r.threshold_lin = in.f64("threshold_lin");
    return encoded(r);
  }
  if (name == "JOB") {
    rec::TimelineJobRec r{};
    r.t_us = in.i64("t_us");
    r.job_id = in.u64("job_id");
    r.task_kind = code<rec::TaskKind>(in, "task_kind");
    r.track_id = narrow<std::uint32_t>(in, "track_id");
    r.state = code<rec::JobState>(in, "state");
    r.end_cause = code<rec::JobEndCause>(in, "end_cause");
    r.release_us = in.i64("release_us");
    r.deadline_us = in.i64("deadline_us");
    r.start_us = in.i64("start_us");
    r.end_us = in.i64("end_us");
    r.k = narrow<std::uint8_t>(in, "k");
    r.clamped = flag(in, "clamped");
    return encoded(r);
  }
  throw TvError("no timeline record " + name);
}

std::string encode_meas(const Inputs& in, const std::string& name) {
  if (name == "DET") {
    rec::MeasDetRec r{};
    r.det_id = in.u64("det_id");
    r.start_us = in.i64("start_us");
    r.idx = narrow<std::uint8_t>(in, "idx");
    r.k_int = narrow<std::uint8_t>(in, "k_int");
    r.bin = narrow<std::int32_t>(in, "bin");
    r.snr_lin = in.f64("snr_lin");
    r.range_m = in.f64("range_m");
    r.b_rad = in.f64("b_rad");
    r.e_rad = in.f64("e_rad");
    r.r_b_lin = in.f64("r_b_lin");
    r.r_e_lin = in.f64("r_e_lin");
    r.sigma_r_m = in.f64("sigma_r_m");
    r.sigma_b_rad = in.f64("sigma_b_rad");
    r.sigma_e_rad = in.f64("sigma_e_rad");
    r.rho_be = in.f64("rho_be");
    r.t_meas_us = in.i64("t_meas_us");
    r.angle_src = code<rec::AngleSrc>(in, "angle_src");
    r.domain_warn = flag(in, "domain_warn");
    r.provenance = narrow<std::uint32_t>(in, "provenance");
    r.merged = flag(in, "merged");
    r.false_alarm = flag(in, "false_alarm");
    r.n_contrib = narrow<std::uint8_t>(in, "n_contrib");
    return encoded(r);
  }
  if (name == "TRUTH_ROW") {
    rec::MeasTruthRowRec r{};
    r.start_us = in.i64("start_us");
    r.idx = narrow<std::uint8_t>(in, "idx");
    r.target_id = narrow<std::uint32_t>(in, "target_id");
    r.t_truth_us = in.i64("t_truth_us");
    r.range_m = in.f64("range_m");
    r.b_rad = in.f64("b_rad");
    r.e_rad = in.f64("e_rad");
    r.vr_mps = in.f64("vr_mps");
    r.bin = narrow<std::int32_t>(in, "bin");
    r.rcs_m2 = in.f64("rcs_m2");
    r.snr_mean_lin = in.f64("snr_mean_lin");
    r.snr_inst_lin = in.f64("snr_inst_lin");
    r.sigma_lin = in.f64("sigma_lin");
    r.pointing_loss_db = in.f64("pointing_loss_db");
    r.scan_gain_db = in.f64("scan_gain_db");
    r.doppler_loss_db = in.f64("doppler_loss_db");
    r.illum = narrow<std::uint32_t>(in, "illum");
    r.has_obs = flag(in, "has_obs");
    r.obs_snr_lin = in.f64("obs_snr_lin");
    return encoded(r);
  }
  throw TvError("no meas record " + name);
}

std::string encode_track(const Inputs& in, const std::string& name) {
  if (name == "INIT_STATE") {
    rec::TrackInitStateRec r{};
    r.track_id = narrow<std::uint32_t>(in, "track_id");
    r.t_post_us = in.i64("t_post_us");
    r.x = vec<6>(in, "x");
    r.p_ut = upper_triangle(in, "P_ut");
    return encoded(r);
  }
  if (name == "UPDATE") {
    const std::vector<double> mu = counted_reals(in, "mu", "n_modes");
    rec::TrackUpdateRec r{};
    r.track_id = narrow<std::uint32_t>(in, "track_id");
    r.t_post_us = in.i64("t_post_us");
    r.det_id = in.u64("det_id");
    r.opportunistic = flag(in, "opportunistic");
    r.x = vec<6>(in, "x");
    r.p_ut = upper_triangle(in, "P_ut");
    r.mu = mu;
    r.has_p = flag(in, "has_p");
    r.p_exist = in.f64("p_exist");
    r.nis = in.f64("nis");
    return encoded(r);
  }
  if (name == "MISS") {
    rec::TrackMissRec r{};
    r.track_id = narrow<std::uint32_t>(in, "track_id");
    r.t_us = in.i64("t_us");
    r.job_id = in.u64("job_id");
    r.has_p = flag(in, "has_p");
    r.p_exist = in.f64("p_exist");
    r.pd_hat_used = in.f64("pd_hat_used");
    r.cons_miss = narrow<std::int32_t>(in, "cons_miss");
    return encoded(r);
  }
  throw TvError("no track record " + name);
}

std::string encode_eval_target(const Inputs& in) {
  const std::vector<double> sse_pos_man = counted_reals(in, "sse_pos_man_m2", "n_man");
  const std::vector<std::int64_t> n_acc_man = in.i64s("n_acc_man");
  const std::vector<double> sse_vel_man = counted_reals(in, "sse_vel_man_m2ps2", "n_man");
  const std::string& class_id = in.str("class_id");
  rec::EvalTargetRec r{};
  r.target_id = narrow<std::uint32_t>(in, "target_id");
  r.cls = code<rec::TargetClass>(in, "class");
  r.class_id = class_id;
  r.weight = in.f64("weight");
  r.decl_waveform = narrow<std::uint8_t>(in, "decl_waveform");
  r.rcs_mean_m2 = in.f64("rcs_mean_m2");
  r.t_spawn_us = in.i64("t_spawn_us");
  r.t_end_us = in.i64("t_end_us");
  r.end_reason = code<rec::TruthEndReason>(in, "end_reason");
  r.t_cue_us = in.i64("t_cue_us");
  r.t_in_us = in.i64("t_in_us");
  r.t_out_g_us = in.i64("t_out_g_us");
  r.out_reason = code<rec::OutReason>(in, "out_reason");
  r.state = code<rec::EvalState>(in, "state");
  r.cause = code<rec::Cause>(in, "cause");
  r.sub = code<rec::Sub>(in, "sub");
  r.sub_cov = code<rec::CovReason>(in, "sub_cov");
  r.t_evt_us = in.i64("t_evt_us");
  r.primary_track_id = narrow<std::uint32_t>(in, "primary_track_id");
  r.t_conf_us = in.i64("t_conf_us");
  r.t_mis_us = in.i64("t_mis_us");
  r.n_swap = narrow<std::int32_t>(in, "n_swap");
  r.t_f1_us = in.i64("t_f1_us");
  r.t_del_us = in.i64("t_del_us");
  r.del_reason = code<rec::TrackEndReason>(in, "del_reason");
  r.lambda_del_us = in.i64("lambda_del_us");
  r.lambda_vis_us = in.i64("lambda_vis_us");
  r.waste_time_us = in.i64("waste_time_us");
  r.waste_energy_j = in.f64("waste_energy_j");
  r.tc = in.f64("tc");
  r.n_acc = in.i64("n_acc");
  r.sse_pos_m2 = in.f64("sse_pos_m2");
  r.sse_vel_m2ps2 = in.f64("sse_vel_m2ps2");
  r.sse_pos_man_m2 = sse_pos_man;
  r.n_acc_man = n_acc_man;
  r.n_pt = in.i64("n_pt");
  r.sse_ptr_m2 = in.f64("sse_ptr_m2");
  r.sse_ptx_m2 = in.f64("sse_ptx_m2");
  r.sum_nu = in.f64("sum_nu");
  r.sum_ploss_db = in.f64("sum_ploss_db");
  r.sum_nees3 = in.f64("sum_nees3");
  r.sum_nees6 = in.f64("sum_nees6");
  r.n_nees = in.i64("n_nees");
  r.sum_nis = in.f64("sum_nis");
  r.n_nis = in.i64("n_nis");
  r.n_looks = in.i64("n_looks");
  r.energy_j = in.f64("energy_j");
  r.radar_time_s = in.f64("radar_time_s");
  r.has_cost = flag(in, "has_cost");
  r.e_bar_jps = in.f64("e_bar_jps");
  r.t_bar = in.f64("t_bar");
  r.c1 = in.f64("c1");
  r.c2 = in.f64("c2");
  r.t_samp_s = in.f64("t_samp_s");
  r.n_dl_miss = narrow<std::int32_t>(in, "n_dl_miss");
  r.n_pl = narrow<std::int32_t>(in, "n_pl");
  r.sse_vel_man_m2ps2 = sse_vel_man;
  r.t_ref_us = in.i64("t_ref_us");
  r.covexit_residual_us = in.i64("covexit_residual_us");
  r.tc_any = in.f64("tc_any");
  r.n_grid_cov = in.i64("n_grid_cov");
  r.n_lowelev = in.i64("n_lowelev");
  r.sse_acc_m2ps4 = in.f64("sse_acc_m2ps4");
  r.n_grid = in.i64("n_grid");
  r.sse_pos_grid_m2 = in.f64("sse_pos_grid_m2");
  r.sse_vel_grid_m2ps2 = in.f64("sse_vel_grid_m2ps2");
  r.sse_acc_grid_m2ps4 = in.f64("sse_acc_grid_m2ps4");
  r.n_man_on = narrow<std::int32_t>(in, "n_man_on");
  r.n_man_undet = narrow<std::int32_t>(in, "n_man_undet");
  r.sum_lambda_man_us = in.i64("sum_lambda_man_us");
  r.n_norow = narrow<std::int32_t>(in, "n_norow");
  return encoded(r);
}

std::string encode_eval(const Inputs& in, const std::string& name) {
  if (name == "EVENT") {
    rec::EvalEventRec r{};
    r.t_us = in.i64("t_us");
    r.t_evt_us = in.i64("t_evt_us");
    r.kind = code<rec::EvalKind>(in, "kind");
    r.target_id = narrow<std::uint32_t>(in, "target_id");
    r.track_id = narrow<std::uint32_t>(in, "track_id");
    r.cause = code<rec::Cause>(in, "cause");
    r.sub = code<rec::Sub>(in, "sub");
    r.sub_cov = code<rec::CovReason>(in, "sub_cov");
    r.axes = narrow<std::uint8_t>(in, "axes");
    r.has_err = flag(in, "has_err");
    r.dr_m = in.f64("dr_m");
    r.db_rad = in.f64("db_rad");
    r.de_rad = in.f64("de_rad");
    r.thb_rad = in.f64("thb_rad");
    r.the_rad = in.f64("the_rad");
    r.dn = in.f64("dn");
    r.swap_to = narrow<std::uint32_t>(in, "swap_to");
    return encoded(r);
  }
  if (name == "TARGET") return encode_eval_target(in);
  if (name == "METRIC") {
    const std::string& metric = in.str("metric");
    const std::string& group = in.str("group");
    rec::EvalMetricRec r{};
    r.e = narrow<std::uint32_t>(in, "e");
    r.metric = metric;
    r.group = group;
    r.form = code<rec::Form>(in, "form");
    r.defined = flag(in, "defined");
    r.a = in.f64("a");
    r.b = in.f64("b");
    r.y = in.f64("y");
    r.n = in.i64("n");
    return encoded(r);
  }
  if (name == "QUANT") {
    std::vector<rec::QuantPair> pairs;
    for (const serial::TomlValue& p : in.raw("pairs").as_array()) {
      if (!p.is_array() || p.as_array().size() != 2 || !p.as_array()[0].is_float() || !p.as_array()[1].is_int())
        throw TvError("input pairs: element is not [real, integer]");
      pairs.push_back({p.as_array()[0].as_float(), static_cast<std::uint64_t>(p.as_array()[1].as_int())});
    }
    if (pairs.size() != static_cast<std::size_t>(in.i64("n_pairs"))) throw TvError("input pairs: not n_pairs pairs");
    rec::EvalQuantRec r{};
    r.e = narrow<std::uint32_t>(in, "e");
    r.pairs = pairs;
    return encoded(r);
  }
  throw TvError("no eval record " + name);
}

sim::core::StreamId stream_of(std::string_view s) {
  for (std::size_t i = 0; i < sim::core::kStreamCount; ++i)
    if (rec::kStreamName[i] == s) return static_cast<sim::core::StreamId>(i);
  throw TvError("unknown stream " + std::string(s));
}

void log_003(const CaseContext& cx, Actuals& out) {
  const Inputs& in = cx.in;
  if (in.str("op") == "record") {
    const std::string& stream = in.str("stream");
    const std::string& name = in.str("record");
    std::string hex;
    switch (stream_of(stream)) {
      case sim::core::StreamId::TRUTH: hex = encode_truth(in, name); break;
      case sim::core::StreamId::TIMELINE: hex = encode_timeline(in, name); break;
      case sim::core::StreamId::MEAS: hex = encode_meas(in, name); break;
      case sim::core::StreamId::TRACK: hex = encode_track(in, name); break;
      case sim::core::StreamId::EVAL: hex = encode_eval(in, name); break;
    }
    out.str("encoded", hex);
    return;
  }
  const std::vector<std::string> streams = in.strs("streams");
  const std::vector<std::string> records = in.strs("encoded");
  if (streams.size() != records.size()) throw TvError("streams and encoded differ in length");
  sim::hash::RecordHasher hasher;
  for (std::size_t i = 0; i < records.size(); ++i) hasher.add(stream_of(streams[i]), bytes_of_hex(records[i]));
  const sim::hash::ResultSummary s = hasher.summary();
  for (const sim::hash::StreamSummary& x : s.streams) {
    const std::string n(x.name);
    out.i64(n + "_records", static_cast<std::int64_t>(x.records));
    out.i64(n + "_bytes", static_cast<std::int64_t>(x.bytes));
    out.str(n + "_digest", x.digest.hex());
  }
  out.str("result_hash", s.result.hex());
  out.str("result_hash16", s.result.hex16());
}

// ---------------------------------------------------------------------------------------------- TV-LOG-004

void log_004(const CaseContext& cx, Actuals& out) {
  const std::string& file = cx.in.str("file");
  const std::vector<std::string> columns = cx.in.strs("columns");
  const std::vector<std::string_view> names(columns.begin(), columns.end());
  std::string content = sim::serial::csv_header(names);
  sim::serial::CsvRow row;
  for (const serial::TomlValue& r : cx.in.raw("rows").as_array()) {
    if (!r.is_array()) throw TvError("input rows: a row is not an array");
    row.clear();
    for (const serial::TomlValue& c : r.as_array()) {
      switch (c.kind()) {
        case serial::TomlKind::kInt: row.add_int(c.as_int()); break;
        case serial::TomlKind::kFloat:
          if (!row.add_float(c.as_float())) throw TvError(file + ": a real cell is not finite");
          break;
        case serial::TomlKind::kBool: row.add_bool(c.as_bool()); break;
        case serial::TomlKind::kString:
          if (!row.add_token(c.as_string())) throw TvError(file + ": cell " + c.as_string() + " breaks CSV_TOKEN");
          break;
        case serial::TomlKind::kTable:
          if (!c.as_table().empty()) throw TvError(file + ": a table cell must be {} (absent)");
          row.add_absent();
          break;
        case serial::TomlKind::kArray: throw TvError(file + ": an array is no CSV cell");
      }
    }
    if (row.cells() != columns.size()) throw TvError(file + ": a row has " + std::to_string(row.cells()) + " cells");
    content += row.finish();
  }
  out.str("sha256", sha_hex(content));
  out.str("content", std::move(content));
}

// ---------------------------------------------------------------------------------------------- TV-LOG-006, 010

// EQ-12-004: SHA256(UTF8(JCS(M without env and manifest_digest))).
std::string manifest_digest(Value m) {
  m.erase("env");
  m.erase("manifest_digest");
  return jcs_hash(m);
}

sim::serial::JsonSchema schema_of(const CaseContext& cx) {
  const std::string path = cx.in.str("schema");
  sim::serial::SchemaFailure err;
  std::optional<sim::serial::JsonSchema> s =
      sim::serial::JsonSchema::compile(parse_json_or_throw(cx.tv.repo_file(path)), &err);
  if (!s) throw TvError(path + " does not compile at " + err.schema_path + ": " + err.detail);
  return *s;
}

void manifest_case(const CaseContext& cx, Actuals& out) {
  const Inputs& in = cx.in;
  const std::string& op = in.str("op");
  if (op == "fragment") {
    Value v = parse_json_or_throw(in.str("json"));
    apply_edits(v, in.raw("edits"));
    out.boolean("schema_valid", schema_of(cx).validate(v, in.str("pointer")).ok);
    return;
  }
  const std::string& bytes = cx.tv.data_file(in.str("manifest")).bytes;
  Value m = parse_json_or_throw(bytes);
  if (op == "file") {
    out.i64("bytes", static_cast<std::int64_t>(bytes.size()));
    out.str("sha256", sha_hex(bytes));
    std::string again;
    const sim::serial::WriteResult w = sim::serial::write_json(m, again);
    if (!w.ok()) throw TvError("write_json refused the manifest at " + w.path);
    out.str("rewritten_sha256", sha_hex(again));
    out.str("manifest_digest", manifest_digest(m));
    if (in.has("prune_result")) {  // the config hashes of the run manifest (CH12 12.7.1, 12.7.3)
      const Value* resolved = m.find("config") != nullptr ? m.find("config")->find("resolved") : nullptr;
      if (resolved == nullptr) throw TvError("manifest has no config.resolved");
      out.str("config_hash", jcs_hash(*resolved));
      Value result_keys = *resolved;
      prune(result_keys, in.strs("prune_result"));
      out.str("hash_result_keys", jcs_hash(result_keys));
      Value cell = *resolved;
      prune(cell, in.strs("prune_cell"));
      out.str("hash_cell", jcs_hash(cell));
    }
    out.boolean("schema_valid", schema_of(cx).validate(m).ok);
    return;
  }
  apply_edits(m, in.raw("edits"));
  if (op == "digest") out.str("manifest_digest", manifest_digest(std::move(m)));
  else if (op == "validate") out.boolean("schema_valid", schema_of(cx).validate(m).ok);
  else throw TvError("unknown op " + op);
}

constexpr std::array<Binding, 6> kLog = {{
    {"TV-LOG-001", Runner::kEngine, log_001},
    {"TV-LOG-002", Runner::kEngine, log_002},
    {"TV-LOG-003", Runner::kEngine, log_003},
    {"TV-LOG-004", Runner::kEngine, log_004},
    {"TV-LOG-006", Runner::kEngine, manifest_case},
    {"TV-LOG-010", Runner::kEngine, manifest_case},
}};

}  // namespace

std::span<const Binding> log_bindings() { return kLog; }

}  // namespace sim::test::tv
