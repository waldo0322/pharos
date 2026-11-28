// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_exe.cpp. Bindings of the CH03 test vectors TV-EXE-001 .. TV-EXE-016 to the base,
// num, kernel and records units. Input and expected keys: the docstring of tools/python/ch03/tv_emit.py.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <tuple>
#include <vector>

#include <pharos/rng.hpp>
#include <pharos/types.hpp>

#include "bindings/bindings.hpp"
#include "core/constants.hpp"
#include "core/engine.hpp"
#include "core/event_queue.hpp"
#include "core/hash/record_hasher.hpp"
#include "core/hash/sha256.hpp"
#include "core/linalg/dynmat.hpp"
#include "core/linalg/linalg.hpp"
#include "core/num/expm.hpp"
#include "core/num/fmin.hpp"
#include "core/num/gammainv.hpp"
#include "core/num/munkres.hpp"
#include "core/num/pd_series.hpp"
#include "core/records/record_writer.hpp"
#include "core/records/stream_id.hpp"
#include "core/rng/key.hpp"
#include "core/time.hpp"
#include "unit/kernel/null_read_view.hpp"  // the TV-EXE-005 handlers hand out the empty read view of the kernel tests

namespace sim::test::tv {

namespace {

using sim::Time;
using sim::core::EventKind;
using sim::core::QueueItem;
using sim::rng::Stream;

std::uint64_t key_of(const Inputs& in) {
  return sim::rng::derive_key(in.u64("master"), in.u64("run"), static_cast<sim::rng::Purpose>(in.i64("purpose")),
                              in.u64("entity"), in.u64("index"));
}

template <class T>
T ok_or_throw(T r, const char* what) {
  if (r.status != sim::num::Status::Ok) throw TvError(std::string(what) + ": " + sim::num::rule_token(r.status));
  return r;
}

// ---------------------------------------------------------------------------------------------- INF-RNG-v1

void exe_001(const CaseContext& cx, Actuals& out) {
  if (cx.in.str("op") == "mix64") {
    out.u64("y", sim::rng::mix64(cx.in.u64("z")));
    return;
  }
  const std::uint64_t k = key_of(cx.in);
  Stream s(k);
  const std::array<std::uint64_t, 3> x = {s.next(), s.next(), s.next()};
  out.u64("key", k);
  out.u64s("x", x);
  Stream s2(k);
  out.f64("u01_first", s2.uniform01());
}

void exe_002(const CaseContext& cx, Actuals& out) {
  const std::uint64_t k = key_of(cx.in);
  Stream s(k);
  const std::array<std::uint64_t, 2> x = {s.next(), s.next()};
  out.u64("key", k);
  out.u64s("x", x);
}

void exe_003(const CaseContext& cx, Actuals& out) {
  const Inputs& in = cx.in;
  Stream s(in.has("key") ? in.u64("key") : key_of(in));   // the boundary rows supply the initial state directly
  const std::string& call = in.str("call");
  const std::int64_t count = in.i64("count");
  std::vector<double> reals;
  std::vector<std::int64_t> ints;
  for (std::int64_t i = 0; i < count; ++i) {
    if (call == "uniform01") reals.push_back(s.uniform01());
    else if (call == "uniform") reals.push_back(s.uniform(in.f64("lo"), in.f64("hi")));
    else if (call == "normal") reals.push_back(s.normal());
    else if (call == "exponential") reals.push_back(s.exponential());
    else if (call == "phase") reals.push_back(s.phase());
    else if (call == "gamma") reals.push_back(s.gamma(in.f64("shape")));
    else if (call == "complex_normal") {
      const auto [re, im] = s.complex_normal();
      reals.push_back(re);
      reals.push_back(im);
    } else if (call == "uniform_int") ints.push_back(s.uniform_int(in.i64("lo"), in.i64("hi")));
    else if (call == "binomial") ints.push_back(s.binomial(in.i64("n"), in.f64("p")));
    else if (call == "choose_sorted") {
      std::vector<std::int64_t> pick(static_cast<std::size_t>(in.i64("m")));
      s.choose_sorted(in.i64("n"), in.i64("m"), pick.data());
      ints.insert(ints.end(), pick.begin(), pick.end());
    } else {
      throw TvError("unknown call " + call);
    }
  }
  if (!reals.empty()) out.f64s("values", reals);
  else out.i64s("values", ints);
  out.i64("draws", static_cast<std::int64_t>(s.draws()));
}

// Theoretical CDFs of the KS rows of CH03 3.5.7 (argument: one sample).
double cdf_of(const std::string& call, const Inputs& in, double x) {
  if (call == "uniform01") return std::clamp(x, 0.0, 1.0);
  if (call == "uniform") {
    const double lo = in.f64("lo"), hi = in.f64("hi");
    return std::clamp((x - lo) / (hi - lo), 0.0, 1.0);
  }
  if (call == "normal") return 0.5 * std::erfc(-x * sim::constants::INV_SQRT2);
  if (call == "complex_normal") return 0.5 * std::erfc(-x);  // N(0, 1/2) parts
  if (call == "exponential") return x <= 0.0 ? 0.0 : -std::expm1(-x);
  if (call == "gamma") {
    const double a = in.f64("shape");
    if (x <= 0.0) return 0.0;
    if (a == 2.0) return 1.0 - (1.0 + x) * std::exp(-x);
    if (a == 0.5) return std::erf(std::sqrt(x));
    throw TvError("no closed-form CDF for gamma shape " + std::to_string(a));
  }
  if (call == "phase") return std::clamp(x / sim::constants::TWO_PI, 0.0, 1.0);
  throw TvError("no CDF for call " + call);
}

// TV-EXE-016: z statistics of the sample mean and variance (n - 1 divisor) and the KS statistic of REQ-EXE-015 on
// n draws of one stream, with the fixed-threshold decisions of the record check.
void exe_016(const CaseContext& cx, Actuals& out) {
  const Inputs& in = cx.in;
  Stream s(key_of(in));
  const std::string& call = in.str("call");
  const std::string& part = in.str("part");
  const std::int64_t n = in.i64("n");
  const double mu = in.f64("mu"), s2 = in.f64("sigma2"), mu4 = in.f64("mu4");
  const bool ks = in.boolean("ks");
  std::int64_t lo = 0, hi = 0, trials = 0;
  double p = 0.0, shape = 0.0, ulo = 0.0, uhi = 0.0;
  if (call == "uniform") { ulo = in.f64("lo"); uhi = in.f64("hi"); }
  if (call == "uniform_int") { lo = in.i64("lo"); hi = in.i64("hi"); }
  if (call == "gamma") shape = in.f64("shape");
  if (call == "binomial") { trials = in.i64("trials"); p = in.f64("p"); }
  std::vector<double> xs(static_cast<std::size_t>(n));
  for (double& x : xs) {
    if (call == "uniform01") x = s.uniform01();
    else if (call == "uniform") x = s.uniform(ulo, uhi);
    else if (call == "uniform_int") x = static_cast<double>(s.uniform_int(lo, hi));
    else if (call == "normal") x = s.normal();
    else if (call == "complex_normal") {
      const auto [re, im] = s.complex_normal();
      x = part == "re" ? re : im;
    } else if (call == "exponential") x = s.exponential();
    else if (call == "gamma") x = s.gamma(shape);
    else if (call == "phase") x = s.phase();
    else if (call == "binomial") x = static_cast<double>(s.binomial(trials, p));
    else throw TvError("unknown call " + call);
  }
  const double dn = static_cast<double>(n);
  double sum = 0.0;
  for (double x : xs) sum += x;
  const double m = sum / dn;
  double ss = 0.0;
  for (double x : xs) ss += (x - m) * (x - m);
  const double v = ss / (dn - 1.0);
  const double zm = (m - mu) / std::sqrt(s2 / dn);
  const double zv = (v - s2) / std::sqrt((mu4 - s2 * s2) / dn);
  out.f64("z_mean", zm);
  out.f64("z_var", zv);
  out.boolean("moments_pass", std::fabs(zm) <= 3.2905 && std::fabs(zv) <= 3.2905);  // REQ-EXE-015
  if (!ks) return;
  std::sort(xs.begin(), xs.end());
  double d = 0.0;
  for (std::size_t i = 0; i < xs.size(); ++i) {
    const double f = cdf_of(call, in, xs[i]);
    d = std::max({d, static_cast<double>(i + 1) / dn - f, f - static_cast<double>(i) / dn});
  }
  const double sqrtn_d = std::sqrt(dn) * d;
  out.f64("sqrtn_d", sqrtn_d);
  out.boolean("ks_pass", sqrtn_d <= 1.9495);  // REQ-EXE-015
}

// ---------------------------------------------------------------------------------------------- INF-EVENTQ-v1

EventKind kind_by_name(const std::string& name) {
  for (std::uint16_t c = 1; c <= sim::core::kMaxKindCode; ++c)
    if (sim::core::is_known_kind(c) && sim::core::kEventKinds[c].name == name) return static_cast<EventKind>(c);
  throw TvError("unknown event kind " + name);
}

std::string key_text(const QueueItem& e) {
  return std::to_string(e.key.cls) + "/" + std::to_string(sim::core::rank_of(e.key)) + "/" +
         std::to_string(sim::core::target_of(e.key)) + "/" + std::to_string(e.key.seq);
}

void exe_004(const CaseContext& cx, Actuals& out) {
  const auto t = cx.in.i64s("insert_t_us");
  const auto kinds = cx.in.strs("insert_kind");
  const auto targets = cx.in.i64s("insert_target");
  if (kinds.size() != t.size() || targets.size() != t.size()) throw TvError("insert arrays of different length");
  sim::core::EventQueue q;
  for (std::size_t i = 0; i < t.size(); ++i) {
    QueueItem e = sim::core::make_item(kind_by_name(kinds[i]), t[i], static_cast<std::uint64_t>(targets[i]));
    e.key.seq = i + 1;  // CH03 3.3.6: insertion i receives seq i
    q.push(e);
  }
  std::vector<std::int64_t> ts, cls, rank, target, seq;
  std::vector<std::string> kind;
  while (!q.empty()) {
    const QueueItem e = q.pop_min();
    ts.push_back(e.key.t_us);
    cls.push_back(e.key.cls);
    rank.push_back(sim::core::rank_of(e.key));
    target.push_back(static_cast<std::int64_t>(sim::core::target_of(e.key)));
    seq.push_back(static_cast<std::int64_t>(e.key.seq));
    kind.emplace_back(sim::core::kind_name(e.kind));
  }
  out.i64s("t_us", ts);
  out.i64s("cls", cls);
  out.i64s("rank", rank);
  out.i64s("target", target);
  out.i64s("seq", seq);
  out.strs("kind", kind);
}

// Handlers with the rules of CH03 3.3.7 on the real kernel: NP-EDF dispatch with the L2 key (0, 0) (EQ-08-013),
// START_LOOK enqueues the dwells and LOOK_END of EQ-03-010 (t_sw = 0), one test plug-in for L1 and L2.
class Tv005Handlers final : public sim::core::IEngineHandlers {
 public:
  enum class JobKind : std::uint8_t { kTrack, kInit };
  struct Job {
    JobKind kind;
    std::uint64_t track;
    Time k;
    Time release;
    Time deadline;
  };
  struct Row {
    Time t;
    std::string action;
    std::string key;
  };

  Tv005Handlers(Time t_dwell, Time t_end) : t_d_(t_dwell), t_end_(t_end) {}
  void attach(sim::core::Engine& e) { eng_ = &e; }

  bool stale(const QueueItem&) const override { return false; }
  bool wakes_control(const QueueItem& e) const override { return sim::core::wakes_control_class(e.key.cls); }

  void handle(const QueueItem& e) override {
    const Time t = e.key.t_us;
    switch (static_cast<EventKind>(e.kind)) {
      case EventKind::LOOK_END: {
        beam_free_ = true;
        const Job& j = jobs_.at(e.a);
        if (e.a == 9) {  // track 2: miss, existence below the threshold, deleted
          put(EventKind::HOOK_LOOK_COMPLETE, t, j.track);
          put(EventKind::HOOK_TRACK_DELETED, t, j.track);
        } else if (j.kind == JobKind::kTrack) {  // hooks only for TRACK looks (CH08 8.6a.2)
          put(EventKind::HOOK_LOOK_COMPLETE, t, j.track);
        }
        break;
      }
      case EventKind::EVAL_TICK:
      case EventKind::TM_TICK:
        if (t + 50000 <= t_end_) put(static_cast<EventKind>(e.kind), t + 50000, 0);
        break;
      case EventKind::CUE:
        put(EventKind::TRACK_INIT, t, next_track_++);
        break;
      case EventKind::TRACK_INIT: {
        const std::uint64_t id = next_job_++;
        jobs_[id] = Job{JobKind::kInit, sim::core::target_of(e.key), 2, t, t + 200000};
        put(EventKind::JOB_RELEASE, t, id, id);
        break;
      }
      case EventKind::PLUGIN_TIMER:
        if (first_timer_) {  // the L1 timer requests a look of track 3
          first_timer_ = false;
          const std::uint64_t id = next_job_++;
          jobs_[id] = Job{JobKind::kTrack, 3, 2, t, t + 100000};
          put(EventKind::JOB_RELEASE, t, id, id);
        }
        break;
      case EventKind::JOB_RELEASE:
        ready_.push_back(e.a);
        break;
      default:
        break;
    }
    log.push_back({t, std::string(sim::core::kind_name(e.kind)), key_text(e)});
  }

  sim::core::DispatchResult dispatch(Time t) override {
    if (!beam_free_) return sim::core::DispatchResult::BEAM_BUSY;
    if (ready_.empty()) return sim::core::DispatchResult::NOT_STARTED;
    std::size_t best = 0;  // lexicographic minimum of (deadline, release, JobId)
    for (std::size_t i = 1; i < ready_.size(); ++i) {
      const Job& a = jobs_.at(ready_[i]);
      const Job& b = jobs_.at(ready_[best]);
      if (std::tuple(a.deadline, a.release, ready_[i]) < std::tuple(b.deadline, b.release, ready_[best])) best = i;
    }
    const std::uint64_t id = ready_[best];
    ready_.erase(ready_.begin() + static_cast<std::ptrdiff_t>(best));
    const Job& j = jobs_.at(id);
    for (Time i = 0; i < j.k; ++i) put(EventKind::DWELL_START, t + i * t_d_, static_cast<std::uint64_t>(i), 0);
    put(EventKind::LOOK_END, t + j.k * t_d_, j.track, id);  // TRACK and INIT jobs: target = TrackId
    beam_free_ = false;
    idle_called_ = false;
    log.push_back({t, "dispatch", "-"});
    return sim::core::DispatchResult::STARTED;
  }

  bool idle_hook_due(Time) override {
    if (idle_called_) return false;
    idle_called_ = true;
    return true;  // the test plug-in is also the L2 layer
  }

  void call_idle_hook(Time t) override {
    if (first_idle_) {  // the first on_beam_idle sets an L2 timer 5000 us later
      first_idle_ = false;
      put(EventKind::PLUGIN_TIMER, t + 5000, 0, 1);
    }
    log.push_back({t, "on_beam_idle", "-"});
  }

  const sim::core::EngineReadView& read_view() const override { return view_; }

  // Initial state of CH03 3.3.7: job 9 (TRACK, track 2, k = 2) ends at 1 000 000 with the beam in LOOK; seq 1-7.
  void seed() {
    jobs_[9] = Job{JobKind::kTrack, 2, 2, 0, 0};
    beam_free_ = false;
    put(EventKind::LOOK_END, 1000000, 2, 9);
    put(EventKind::EVAL_TICK, 1000000, 0);
    put(EventKind::CUE, 1000000, 3);
    put(EventKind::CUE, 1000000, 1);
    put(EventKind::TM_TICK, 1000000, 0);
    put(EventKind::PLUGIN_TIMER, 1000000, 0, 0);
    put(EventKind::SCENARIO_END, t_end_, 0);
  }

  std::vector<Row> log;

 private:
  void put(EventKind k, Time t, std::uint64_t target, std::uint64_t a = 0) {
    eng_->enqueue(sim::core::make_item(k, t, target, 0, a));
  }

  sim::core::Engine* eng_ = nullptr;
  Time t_d_;
  Time t_end_;
  std::map<std::uint64_t, Job> jobs_;
  std::vector<std::uint64_t> ready_;
  std::uint64_t next_track_ = 4;
  std::uint64_t next_job_ = 10;
  bool beam_free_ = true;
  bool idle_called_ = false;
  bool first_timer_ = true;
  bool first_idle_ = true;
  kt::NullReadView view_;
};

void exe_005(const CaseContext& cx, Actuals& out) {
  Tv005Handlers h(cx.in.i64("t_dwell_us"), cx.in.i64("t_end_us"));
  const Time until = cx.in.i64("run_until_us");
  sim::core::Engine eng(sim::core::EngineLimits{4194304, 1000000}, h, nullptr);  // CH03 3.3 defaults
  h.attach(eng);
  h.seed();
  if (eng.run() != sim::core::EndState::SCENARIO_END) throw TvError("run did not reach SCENARIO_END");
  std::vector<std::int64_t> ts;
  std::vector<std::string> action, key;
  for (const auto& r : h.log) {
    if (r.t > until) break;
    ts.push_back(r.t);
    action.push_back(r.action);
    key.push_back(r.key);
  }
  out.i64s("t_us", ts);
  out.strs("action", action);
  out.strs("key", key);
}

// ---------------------------------------------------------------------------------------------- INF-HASH-v2

class CollectTap final : public sim::hash::StreamTap {
 public:
  void on_bytes(std::span<const std::uint8_t> b) override { bytes.insert(bytes.end(), b.begin(), b.end()); }
  std::vector<std::uint8_t> bytes;
};

// The illustrative truth record of TV-EXE-006: u32 TargetId, i64 t, f64 p[3], f64 v[3]; no u16 rec.
std::vector<std::byte> tv006_record(std::uint32_t tid, std::int64_t t, std::span<const double> p,
                                    std::span<const double> v) {
  sim::core::records::RecordBuffer buf;
  sim::core::records::RecordWriter w(buf, "TV-EXE-006");
  w.u32(tid);
  w.i64(t);
  w.f64s(p);
  w.f64s(v);
  return buf;
}

void exe_006(const CaseContext& cx, Actuals& out) {
  const Inputs& in = cx.in;
  const std::string& op = in.str("op");
  if (op == "sha256") {
    std::string text;
    for (std::int64_t i = 0; i < in.i64("repeat"); ++i) text += in.str("text");
    out.str("sha256", sim::hash::to_hex(sim::hash::sha256(std::string_view(text))));
    return;
  }
  if (op == "negzero") {
    const auto a = tv006_record(static_cast<std::uint32_t>(in.i64("target_id")), in.i64("t_us"), in.f64s("p_m"),
                                in.f64s("v_mps"));
    const auto b = tv006_record(static_cast<std::uint32_t>(in.i64("target_id")), in.i64("t_us"),
                                in.f64s("p_m_neg"), in.f64s("v_mps_neg"));
    out.boolean("same_bytes", a == b);
    return;
  }
  const auto tid = in.i64s("target_id");
  const auto t = in.i64s("t_us");
  const auto p = in.f64_matrix("p_m");
  const auto v = in.f64_matrix("v_mps");
  CollectTap tap;
  sim::hash::RecordHasher h({&tap, nullptr, nullptr, nullptr, nullptr});
  for (std::size_t i = 0; i < tid.size(); ++i)
    h.add(sim::core::StreamId::TRUTH, tv006_record(static_cast<std::uint32_t>(tid.at(i)), t.at(i), p.at(i), v.at(i)));
  static constexpr char kHex[] = "0123456789abcdef";
  std::string hex;
  for (std::uint8_t b : tap.bytes) {
    hex += kHex[b >> 4];
    hex += kHex[b & 15];
  }
  const sim::hash::ResultSummary s = h.summary();
  out.i64("truth_len", static_cast<std::int64_t>(tap.bytes.size()));
  out.str("truth_stream", hex);
  const char* names[5] = {"h_truth", "h_timeline", "h_meas", "h_track", "h_eval"};
  for (std::size_t i = 0; i < 5; ++i) out.str(names[i], s.streams[i].digest.hex());
  out.str("h_result", s.result.hex());
  out.str("h_result16", s.result.hex16());
}

// ---------------------------------------------------------------------------------------------- INF-TIME-v1

void exe_007(const CaseContext& cx, Actuals& out) {
  const Inputs& in = cx.in;
  const std::string& op = in.str("op");
  if (op == "sec") {
    out.f64("t_s", sim::to_seconds(in.i64("t_us")));
  } else if (op == "us") {
    const double x = in.f64("x_s");
    const double prod = x * 1e6;  // fl(x 10^6) of EQ-03-004
    const sim::TimeConv c = sim::to_us(x);
    out.f64("prod", prod);
    out.i64("rounded", c.ok ? c.t_us : std::llround(prod));
    out.boolean("accepted", c.ok);
  } else if (op == "grid") {
    const std::int64_t t = in.i64("t"), t0 = in.i64("t0"), h = in.i64("h");
    out.i64("ceil", sim::core::grid_ceil(t, t0, h));
    out.i64("floor", sim::core::grid_floor(t, t0, h));
  } else {
    throw TvError("unknown op " + op);
  }
}

// ---------------------------------------------------------------------------------------------- INF-NUM-v1

void exe_008(const CaseContext& cx, Actuals& out) {
  const double pfa = cx.in.f64("pfa");
  std::vector<double> eta;
  for (std::int64_t k : cx.in.i64s("k")) eta.push_back(ok_or_throw(sim::num::q_inverse(k, pfa), "q_inverse").eta);
  out.f64s("eta", eta);
}

sim::num::Fluct fluct_of(const std::string& f) {
  if (f == "SW0") return sim::num::Fluct::None;
  if (f == "SCAN") return sim::num::Fluct::Scan;
  if (f == "PULSE") return sim::num::Fluct::Pulse;
  throw TvError("unknown fluct " + f);
}

double db_to_lin(double db) { return std::pow(10.0, db / 10.0); }

void exe_009(const CaseContext& cx, Actuals& out) {
  const sim::num::Fluct f = fluct_of(cx.in.str("fluct"));
  const std::int64_t m = cx.in.i64("m"), k = cx.in.i64("k");
  const double eta = ok_or_throw(sim::num::q_inverse(k, cx.in.f64("pfa")), "q_inverse").eta;
  std::vector<double> pd;
  for (double db : cx.in.f64s("snr_db")) {
    const double rbar = db_to_lin(db);
    const double x = f == sim::num::Fluct::Pulse ? rbar : static_cast<double>(k) * rbar;  // EQ-03-035 / 036
    pd.push_back(ok_or_throw(sim::num::pd_nci(k, eta, f, m, x), "pd_nci").pd);
  }
  out.f64s("pd", pd);
}

void exe_010(const CaseContext& cx, Actuals& out) {
  if (fluct_of(cx.in.str("fluct")) != sim::num::Fluct::Scan) throw TvError("TV-EXE-010 is scan-type only");
  const std::int64_t m = cx.in.i64("m"), k = cx.in.i64("k");
  const double eta = -std::log(cx.in.f64("pfa"));  // BLAIR-OR dwell threshold of CH03 3.10.5
  sim::num::DTable t;
  if (sim::num::build_d_table(k, eta, t) != sim::num::Status::Ok) throw TvError("build_d_table failed");
  std::vector<double> pd;
  for (double db : cx.in.f64s("snr_db"))
    pd.push_back(ok_or_throw(sim::num::pd_blairor_scan(t, m, db_to_lin(db)), "pd_blairor_scan").pd);
  out.i64("n_tr", t.n_tr());
  out.f64s("pd", pd);
}

template <int N>
void expm_rows(const std::vector<std::vector<double>>& q, double dt, Actuals& out) {
  sim::Mat<N, N> mq{};
  for (int i = 0; i < N; ++i)
    for (int j = 0; j < N; ++j) mq.m[i][j] = q.at(static_cast<std::size_t>(i)).at(static_cast<std::size_t>(j));
  const auto r = ok_or_throw(sim::num::ctmc_transition<N>(mq, dt), "ctmc_transition");
  out.f64s("row0", std::span<const double>(r.e.m[0], N));
  if constexpr (N >= 3) out.i64("s", r.s);  // EQ-03-032 scaling exponent; the two-mode closed form has none
}

void exe_011(const CaseContext& cx, Actuals& out) {
  const auto q = cx.in.f64_matrix("q_per_s");
  const double dt = cx.in.f64("dt_s");
  if (q.size() == 2) expm_rows<2>(q, dt, out);
  else if (q.size() == 3) expm_rows<3>(q, dt, out);
  else throw TvError("TV-EXE-011 has 2- and 3-mode generators only");
}

void exe_012(const CaseContext& cx, Actuals& out) {
  const auto sm = cx.in.f64_matrix("s_mat");
  const auto nu_in = cx.in.f64s("nu");
  sim::Mat<3, 3> s{};
  sim::Vec<3> nu{};
  for (int i = 0; i < 3; ++i) {
    nu.v[i] = nu_in.at(static_cast<std::size_t>(i));
    for (int j = 0; j < 3; ++j) s.m[i][j] = sm.at(static_cast<std::size_t>(i)).at(static_cast<std::size_t>(j));
  }
  sim::Mat<3, 3> l{};
  if (sim::linalg::cholesky(s, l) != sim::num::Status::Ok) throw TvError("cholesky failed");
  std::vector<std::vector<double>> lm(3, std::vector<double>(3));
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) lm[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = j <= i ? l.m[i][j] : 0.0;
  const sim::Vec<3> x = sim::linalg::chol_solve(l, nu);
  out.f64_matrix("l_mat", lm);
  out.f64s("s_inv_nu", std::span<const double>(x.v, 3));
  out.f64("nis", sim::linalg::sum_squares(sim::linalg::forward_sub(l, nu)));
  out.f64("ln_det_s", sim::linalg::ln_det_chol(l));
}

// The two functions of CH03 3.10.7 (tv_num.py lines 338, 340); squares as products, as the num unit tests do.
double quartic_plus_x(double x) { return (x - 2.0) * (x - 2.0) * ((x + 1.0) * (x + 1.0)) + x; }
double cos_plus_tenth_x(double x) { return std::cos(x) + 0.1 * x; }

void exe_013(const CaseContext& cx, Actuals& out) {
  const std::string& f = cx.in.str("f");
  const double a = cx.in.f64("a"), b = cx.in.f64("b"), tol = cx.in.f64("tol");
  sim::num::FminResult r{};
  if (f == "QUARTIC_PLUS_X") r = sim::num::fmin(quartic_plus_x, a, b, tol);
  else if (f == "COS_PLUS_TENTH_X") r = sim::num::fmin(cos_plus_tenth_x, a, b, tol);
  else throw TvError("unknown function " + f);
  out.f64("x", r.x);
  out.i64("evaluations", r.evaluations);
}

void exe_014(const CaseContext& cx, Actuals& out) {
  const auto c = cx.in.f64_matrix("c");
  const int n = static_cast<int>(c.size());
  sim::linalg::DynMat dm(n, n);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) dm(i, j) = c[static_cast<std::size_t>(i)].at(static_cast<std::size_t>(j));
  std::vector<std::int32_t> row_to_col;
  if (sim::num::munkres(dm, row_to_col) != sim::num::Status::Ok) throw TvError("munkres failed");
  out.i64s("row_to_col", std::vector<std::int64_t>(row_to_col.begin(), row_to_col.end()));
}

void exe_015(const CaseContext& cx, Actuals& out) {
  volatile double x = cx.in.f64("x");  // evaluated at run time, not folded
  out.f64("sqrt_x", std::sqrt(x));
}

constexpr std::array<Binding, 16> kExe = {{
    {"TV-EXE-001", Runner::kEngine, exe_001}, {"TV-EXE-002", Runner::kEngine, exe_002},
    {"TV-EXE-003", Runner::kEngine, exe_003}, {"TV-EXE-004", Runner::kEngine, exe_004},
    {"TV-EXE-005", Runner::kTests, exe_005},  {"TV-EXE-006", Runner::kEngine, exe_006},
    {"TV-EXE-007", Runner::kEngine, exe_007}, {"TV-EXE-008", Runner::kEngine, exe_008},
    {"TV-EXE-009", Runner::kEngine, exe_009}, {"TV-EXE-010", Runner::kEngine, exe_010},
    {"TV-EXE-011", Runner::kEngine, exe_011}, {"TV-EXE-012", Runner::kEngine, exe_012},
    {"TV-EXE-013", Runner::kEngine, exe_013}, {"TV-EXE-014", Runner::kEngine, exe_014},
    {"TV-EXE-015", Runner::kEngine, exe_015}, {"TV-EXE-016", Runner::kEngine, exe_016},
}};

}  // namespace

std::span<const Binding> exe_bindings() { return kExe; }

}  // namespace sim::test::tv
