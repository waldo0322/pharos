// SPDX-License-Identifier: MIT
// The CSV row parts of track management (CH12 12.4.2, 12.5.2, 12.5.4, 12.6.1) through TrackManagement and the CH02
// interfaces: looks.csv 38 - 97, detections.csv 24 - 25, updates.csv 2 - 50 and tracks.csv 2 - 20, 32. A strict
// recording bus keeps every part by file and RowKey, refuses a column sent twice for one key and checks that each part
// is one of the ranges track management owes. Every column is compared with a value computed in the test from the
// same state: the prediction before the look (innovation, innovation covariance, gate statistic by hand), the views
// before and after it, the detections the test made, the LookOutcome of the hook, and the look times.
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>
#include <pharos/plugin_api.hpp>

#include "control/control_api.hpp"
#include "control/tracker/measurement.hpp"
#include "control/trackmgmt/track_management.hpp"
#include "core/records/log_columns.hpp"
#include "core/records/row_builder.hpp"
#include "core/records/track_records.hpp"
#include "core/services.hpp"
#include "fgate_fixture.hpp"
#include "gate_expect.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;
namespace rec = sim::core::records;
namespace fid = sim::core::file_id;
namespace lk = rec::cols::looks;
namespace dt = rec::cols::detections;
namespace up = rec::cols::updates;
namespace tk = rec::cols::tracks;

namespace {

using Log = std::vector<std::string>;
using Val = std::variant<std::monostate, std::int64_t, std::uint64_t, double, bool, std::string>;

Val own(const core::Cell& c) {
  return std::visit(
      [](const auto& v) -> Val {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::string_view>) {
          return std::string(v);
        } else {
          return v;
        }
      },
      c);
}

using Key = std::tuple<core::FileId, JobId, TrackId, Time, int, std::uint64_t>;
Key key_of(core::FileId f, const core::RowKey& k) {
  return Key{f, k.job, k.track, k.dwell.start_us, static_cast<int>(k.dwell.idx), k.seq};
}

std::size_t columns_of(core::FileId f) {
  switch (f) {
    case fid::kLooks: return rec::cols::Looks::kCount;
    case fid::kDetections: return rec::cols::Detections::kCount;
    case fid::kUpdates: return rec::cols::Updates::kCount;
    case fid::kTracks: return rec::cols::Tracks::kCount;
    default: return 0;
  }
}

// The column ranges that track management sends.
bool owed_range(core::FileId f, std::uint16_t first, std::size_t n) {
  switch (f) {
    case fid::kLooks: return first == lk::detected.no && n == static_cast<std::size_t>(lk::delete_reason.no - first + 1);
    case fid::kDetections: return first == dt::assoc.no && n == 2;
    case fid::kUpdates: return first == up::t_us.no && n == static_cast<std::size_t>(up::p_exist.no - first + 1);
    case fid::kTracks:
      return (first == tk::track_id.no && n == static_cast<std::size_t>(tk::p_exist_end.no - first + 1)) ||
             (first == tk::class_id.no && n == 1);
    default: return false;
  }
}

struct UpdateRow {   // the cells of one events.csv TRACK_UPDATE row that the gate forms decide (CH12 12.3.2)
  std::uint64_t det_id;
  Val f1, f2, f3, tag;
};

struct Bus final : core::IRecordSink {
  Log& log;
  std::map<Key, std::vector<std::optional<Val>>> rows;   // per key: one entry per column, nullopt = not sent
  std::vector<std::string> events;                       // events.csv event names in order
  std::vector<UpdateRow> update_rows;                    // TRACK_UPDATE rows in order
  using UpdateKey = std::pair<TrackId, DetectionId>;
  std::vector<UpdateKey> update_records, update_parts;
  explicit Bus(Log& l) : log(l) {}
  void hash_record(core::StreamId stream, std::span<const std::byte> e) override {
    const auto r = static_cast<unsigned>(std::to_integer<unsigned>(e[0]) | (std::to_integer<unsigned>(e[1]) << 8));
    if (stream == core::StreamId::TRACK && r == rec::TrackUpdateRec::kRec) {
      // Little-endian track/1 UPDATE starts with u16 kind, u32 track, i64 t_post and u64 first detection.
      REQUIRE(e.size() >= 22);
      const auto read = [&](std::size_t offset, std::size_t n) {
        std::uint64_t x = 0;
        for (std::size_t i = 0; i < n; ++i) x |= std::to_integer<std::uint64_t>(e[offset + i]) << (8 * i);
        return x;
      };
      update_records.emplace_back(static_cast<TrackId>(read(2, 4)), read(14, 8));
    }
    log.push_back("bus.hash " + std::to_string(r));
  }
  void row(core::FileId f, const core::RowView& r) override {
    REQUIRE(f == fid::kEvents);
    events.emplace_back(std::get<std::string_view>(r.cells[2]));
    log.push_back("bus.row " + events.back());
    if (events.back() == "TRACK_UPDATE") {
      namespace ev = rec::cols::events;
      update_rows.push_back(UpdateRow{std::get<std::uint64_t>(r.cells[ev::det_id.no - 1u]), own(r.cells[ev::f1.no - 1u]),
                                      own(r.cells[ev::f2.no - 1u]), own(r.cells[ev::f3.no - 1u]),
                                      own(r.cells[ev::tag.no - 1u])});
    }
  }
  void row_part(core::FileId f, const core::RowKey& k, const core::RowPart& p) override {
    if (f == fid::kUpdates) update_parts.emplace_back(k.track, k.seq);
    REQUIRE(owed_range(f, p.first_col, p.cells.size()));
    std::vector<std::optional<Val>>& cells = rows[key_of(f, k)];
    if (cells.empty()) cells.resize(columns_of(f));
    for (std::size_t i = 0; i < p.cells.size(); ++i) {
      std::optional<Val>& c = cells.at(p.first_col - 1u + i);
      REQUIRE(!c.has_value());   // a column sent twice for one key (E-RES INTERNAL on the bus)
      c = own(p.cells[i]);
    }
    log.push_back("bus.row_part " + std::to_string(f));
  }
  void row_close(core::FileId, const core::RowKey&) override { FAIL("track management never closes a row"); }
  void warn(std::string_view w, Time, const core::RowView&) override { log.push_back("bus.warn " + std::string(w)); }

  [[nodiscard]] bool has(core::FileId f, const core::RowKey& k) const { return rows.count(key_of(f, k)) != 0; }
  [[nodiscard]] const Val& cell(core::FileId f, const core::RowKey& k, std::uint16_t no) const {
    const auto it = rows.find(key_of(f, k));
    REQUIRE(it != rows.end());
    const std::optional<Val>& c = it->second.at(no - 1u);
    REQUIRE(c.has_value());
    return *c;
  }
  [[nodiscard]] std::size_t count(core::FileId f) const {
    std::size_t n = 0;
    for (const auto& [k, v] : rows) n += std::get<0>(k) == f ? 1u : 0u;
    return n;
  }
};

// Typed reads of one row.
struct RowRef {
  const Bus& bus;
  core::FileId file;
  core::RowKey key;
  template <class F, class T, bool N>
  [[nodiscard]] bool missing(rec::Col<F, T, N> c) const {
    return std::holds_alternative<std::monostate>(bus.cell(file, key, c.no));
  }
  template <class F, bool N>
  [[nodiscard]] std::int64_t i(rec::Col<F, rec::I64, N> c) const { return std::get<std::int64_t>(bus.cell(file, key, c.no)); }
  template <class F, bool N>
  [[nodiscard]] std::uint64_t u(rec::Col<F, rec::U64, N> c) const { return std::get<std::uint64_t>(bus.cell(file, key, c.no)); }
  template <class F, bool N>
  [[nodiscard]] double f(rec::Col<F, rec::F64, N> c) const { return std::get<double>(bus.cell(file, key, c.no)); }
  template <class F, bool N>
  [[nodiscard]] bool b(rec::Col<F, rec::Bool, N> c) const { return std::get<bool>(bus.cell(file, key, c.no)); }
  template <class F, class T, bool N>
  [[nodiscard]] std::string s(rec::Col<F, T, N> c) const { return std::get<std::string>(bus.cell(file, key, c.no)); }
  // Every column first .. last is an empty cell.
  [[nodiscard]] bool all_missing(std::uint16_t first, std::uint16_t last) const {
    for (std::uint16_t no = first; no <= last; ++no)
      if (!std::holds_alternative<std::monostate>(bus.cell(file, key, no))) return false;
    return true;
  }
};

struct Events final : core::IEventSink {
  void enqueue(const core::QueueItem&) override {}
};

struct Tap final : core::IEvalTap {
  Log& log;
  explicit Tap(Log& l) : log(l) {}
  void before_pointing(TrackId, Time, const PredictResult&, const core::DwellAim&) override {}
  void track_record(const core::TrackRecordView& v) override {
    log.push_back("tap.track_record " + std::to_string(static_cast<int>(v.kind)) + " " + std::to_string(v.track_id));
    if (v.kind == core::TrackRecordKind::TRACK_UPDATE) update_ls_fix.push_back(v.ls_fix);
  }
  std::vector<bool> update_ls_fix;   // TrackRecordView::ls_fix of every TRACK_UPDATE notification, in order
  void before_track_removed(TrackId, Time, core::TerminationReason) override {}
  void job_record(const core::JobRecordView&) override {}
  void policy_action(TrackId, Time, core::PolicyAction) override {}
  void stop_record(core::StopKind, Time, Time) override {}
  void reserved_block(std::uint64_t, Time, Time) override {}
  void clamp_record(JobId, Time, Time) override {}
  void decision_record(std::uint16_t, std::uint16_t, Time) override {}
};

core::JobRecordView job_end(TrackId id, plugin::JobKind kind, plugin::JobState state) {
  core::JobRecordView v{};
  v.job_id = 900;
  v.kind = kind;
  v.track_id = id;
  v.state = state;
  return v;
}

// The resource manager as track management sees it; it reports the jobs it cancels at a termination through the run
// assembler's forwarding of the job record (TrackManagement::on_job_end), as RunContext::job_record does.
struct Jobs final : IHostJobSink {
  Log& log;
  TrackManagement* tm = nullptr;
  int pending_at_end = 0;   // unstarted jobs of the track that the next cancel_jobs_of_track cancels
  explicit Jobs(Log& l) : log(l) {}
  JobId request_host_look(TrackId, plugin::JobKind, Time) override { return 1; }
  void cancel_jobs_of_track(TrackId id, Time) override {
    log.push_back("jobs.cancel " + std::to_string(id));
    for (; pending_at_end > 0; --pending_at_end)
      tm->on_job_end(job_end(id, plugin::JobKind::TRACK, plugin::JobState::CANCELLED));
  }
  TrackId running_look_track() const override { return 0; }
};

struct Hooks final : IHookSink {
  Log& log;
  std::vector<LookOutcome> outcomes;
  explicit Hooks(Log& l) : log(l) {}
  void hook_look_complete(const LookOutcome& o, Time) override {
    outcomes.push_back(o);
    log.push_back("hooks.look_complete " + std::to_string(o.job_id));
  }
  void hook_track_deleted(TrackId id, EndReason, Time) override { log.push_back("hooks.track_deleted " + std::to_string(id)); }
  void hook_track_confirmed(const TrackView&, Time) override {}
  void hook_job_discarded(const plugin::JobView&, Time) override {}
};

ClassId aircraft() {
  ClassId c{};
  std::memcpy(c.name, "aircraft", 9);
  return c;
}

struct Target {
  Vec<3> p0;
  Vec<3> v;
  [[nodiscard]] Vec<3> at(Time t) const {
    const double s = to_seconds(t);
    return Vec<3>{{p0.v[0] + v.v[0] * s, p0.v[1] + v.v[1] * s, p0.v[2] + v.v[2] * s}};
  }
};
const Target kT1{Vec<3>{{0.0, 80000.0, 5000.0}}, Vec<3>{{250.0, 0.0, 0.0}}};
const Target kT2{Vec<3>{{40000.0, 60000.0, 4000.0}}, Vec<3>{{-150.0, 100.0, 0.0}}};

constexpr double kEnergy = 93.6;   // E_d of every dwell of the test looks

struct Rig {
  Log log;
  tt::FakeRadarView radar;
  TrackerConfig cfg = tt::two_look_init();
  std::vector<ClassParams> classes = make_classes();
  Events events;
  Tap tap{log};
  Bus bus{log};
  Jobs jobs{log};
  Hooks hooks{log};
  TrackManagement impl{cfg, radar, classes, events, tap, bus};
  DetectionId next_det = 1;
  JobId next_job = 100;

  Rig() {
    jobs.tm = &impl;
    impl.connect(jobs, hooks);
  }
  static std::vector<ClassParams> make_classes() {
    ClassParams a{};
    a.id = aircraft();
    return {a};
  }
  core::Cue cue(const Target& tg, Time t, std::uint32_t id) const {
    const geo::Rbe z = geo::enu_to_rbe(radar.geo().site, tg.at(t));
    core::Cue q{};
    q.cue_id = id;
    q.t_us = t;
    q.range_m = z.range_m;
    q.bearing_rad = z.b_rad + 0.004;
    q.elevation_rad = z.e_rad - 0.003;
    q.search_waveform = 8;
    q.class_id = aircraft();
    return q;
  }
  // A detection on tg at t, offset from the truth so that the innovations are not zero.
  core::Detection det(const Target& tg, Time t, int bin, double snr = 50.0) {
    const geo::Rbe z = geo::enu_to_rbe(radar.geo().site, tg.at(t));
    core::Detection d{};
    d.id = next_det++;
    d.key = DwellKey{t, 0};
    d.bin = bin;
    d.k_int = 1;
    d.range_m = z.range_m + 12.5;
    d.snr_lin = snr;
    d.b_rad = z.b_rad - 2.0e-4;
    d.e_rad = z.e_rad + 1.5e-4;
    d.sigma_b_rad = 1.5e-3;
    d.sigma_e_rad = 1.2e-3;
    d.sigma_r_m = 90.0 / std::sqrt(12.0);
    d.rho_be = 0.125;
    d.t_meas_us = t;
    d.angle_src = core::AngleSource::MONOPULSE;
    return d;
  }
  // One look of `kind` for track id started at t0: t_s = t0 + 300 us, one dwell of 1 ms, LOOK_END at
  // t0 + 1300 us; `dets` are the dwell's detections (bin ascending).
  LookExec exec(TrackId id, plugin::JobKind kind, Time t0) {
    LookExec L{};
    L.job = next_job++;
    L.kind = kind;
    L.track = id;
    L.t0_us = t0;
    L.ts_us = t0 + 300;
    L.k = 1;
    L.threshold_lin = -std::log(1e-6);
    L.combine = 1;
    L.waveform[0] = 8;
    if (id != 0 && impl.view(id) != nullptr) {
      const PosCovResult pc = impl.predict_pos_cov(id, L.ts_us);
      L.r_hat_m[0] = pc.r_m;
      L.b_hat_rad[0] = pc.b_rad;
      L.e_hat_rad[0] = pc.e_rad;
    } else {
      L.r_hat_m[0] = 60000.0;
      L.b_hat_rad[0] = 0.1;
      L.e_hat_rad[0] = 0.05;
    }
    return L;
  }
  static core::LookReturn ret_of(const LookExec& L, const std::vector<core::Detection>& dets) {
    core::LookReturn ret{};
    ret.look_start_us = L.ts_us;
    ret.k = 1;
    ret.dwells[0].key = DwellKey{L.ts_us, 0};
    ret.dwells[0].executed = true;
    ret.dwells[0].energy_j = kEnergy;
    ret.dwells[0].det = dets;
    return ret;
  }
  static Time end_of(const LookExec& L) { return L.ts_us + 1000; }
  void run(const LookExec& L, const std::vector<core::Detection>& dets) {
    impl.on_look_end(L, ret_of(L, dets), end_of(L));
  }
  // Cue, TRACK_INIT item, two INIT looks, TRACK_CONFIRM item: a CONFIRMED track (IMMEDIATE confirmation).
  TrackId confirmed(const Target& tg, Time t_cue, std::uint32_t cue_id) {
    impl.on_cue(cue(tg, t_cue, cue_id), t_cue);
    const TrackId id = impl.live_tracks().back();
    impl.on_track_init(id, t_cue);
    LookExec a = exec(id, plugin::JobKind::INIT, t_cue);
    run(a, {det(tg, a.ts_us, 10)});
    LookExec b = exec(id, plugin::JobKind::INIT, t_cue + 100000);
    run(b, {det(tg, b.ts_us, 10)});
    impl.on_track_confirm(id, end_of(b));
    return id;
  }
  RowRef looks(JobId job, TrackId track) const { return RowRef{bus, fid::kLooks, rec::looks_key(job, track)}; }
  RowRef dets(DetectionId d) const { return RowRef{bus, fid::kDetections, rec::detection_key(d)}; }
  RowRef updates(TrackId t, DetectionId first) const { return RowRef{bus, fid::kUpdates, rec::update_key(t, first)}; }
  RowRef tracks(TrackId t) const { return RowRef{bus, fid::kTracks, rec::tracks_key(t)}; }
  [[nodiscard]] std::size_t find(std::string_view entry, std::size_t from = 0) const {
    for (std::size_t i = from; i < log.size(); ++i)
      if (log[i] == entry) return i;
    return log.size();
  }
};

bool near(double a, double b, double rel_tol) {
  return std::fabs(a - b) <= rel_tol * std::max(std::fabs(a), std::fabs(b)) + 1e-300;
}

bool same_bits(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

// The mode tokens of MDL-TRK-IMM-v1 (CH12 12.3.2 TRACK_UPDATE tag).
std::string mode_name(ModeId m) {
  switch (m) {
    case ModeId::CV: return "CV";
    case ModeId::CT: return "CT";
    case ModeId::CA: return "CA";
    case ModeId::NONE: break;
  }
  return "";
}

// The gate of a detection against a track's combined prediction, by hand: z^hat = g_BE(p^-), H = dg/dp,
// S = H P_pp H^T + R (EQ-07-032), nu = z - z^hat with the bearing wrapped (EQ-12-006), d^2 = nu^T S^-1 nu through the
// adjugate of the symmetric S.
struct HandGate {
  Vec<3> nu;
  Mat<3, 3> s;
  double d2;
};
HandGate hand_gate(const geo::Site& site, const PredictResult& pr, const core::Detection& d) {
  const Vec<3> p{{pr.x_pred.v[0], pr.x_pred.v[1], pr.x_pred.v[2]}};
  const Vec<3> zhat = h_rbe(site, p);
  const Mat<3, 3> h = h_jac(p);
  const Mat<3, 3> r = meas_cov(d.sigma_r_m, d.sigma_b_rad, d.sigma_e_rad, d.rho_be);
  HandGate g{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) {
      double acc = 0.0;
      for (int k = 0; k < 3; ++k)
        for (int l = 0; l < 3; ++l) acc += h.m[i][k] * pr.p_pred.m[k][l] * h.m[j][l];
      g.s.m[i][j] = acc + r.m[i][j];
    }
  g.nu.v[0] = d.range_m - zhat.v[0];
  g.nu.v[1] = geo::wrap_pi(d.b_rad - zhat.v[1]);
  g.nu.v[2] = d.e_rad - zhat.v[2];
  const auto& s = g.s.m;
  const double c00 = s[1][1] * s[2][2] - s[1][2] * s[1][2];
  const double c01 = s[0][2] * s[1][2] - s[0][1] * s[2][2];
  const double c02 = s[0][1] * s[1][2] - s[0][2] * s[1][1];
  const double c11 = s[0][0] * s[2][2] - s[0][2] * s[0][2];
  const double c12 = s[0][1] * s[0][2] - s[0][0] * s[1][2];
  const double c22 = s[0][0] * s[1][1] - s[0][1] * s[0][1];
  const double det = s[0][0] * c00 + s[0][1] * c01 + s[0][2] * c02;
  const auto& n = g.nu.v;
  g.d2 = (n[0] * (c00 * n[0] + c01 * n[1] + c02 * n[2]) + n[1] * (c01 * n[0] + c11 * n[1] + c12 * n[2]) +
          n[2] * (c02 * n[0] + c12 * n[1] + c22 * n[2])) /
         det;
  return g;
}

// The six innov_cov columns of an updates.csv row against S, in the order (0,0), (0,1), (0,2), (1,1), (1,2), (2,2);
// each element within 1e-11 of sqrt(S_ii S_jj).
void check_innov_cov(const RowRef& u, const Mat<3, 3>& s) {
  const std::array<rec::Col<rec::cols::Updates, rec::F64, false>, 6> cols = {
      up::innov_cov_00, up::innov_cov_01, up::innov_cov_02, up::innov_cov_11, up::innov_cov_12, up::innov_cov_22};
  const int ij[6][2] = {{0, 0}, {0, 1}, {0, 2}, {1, 1}, {1, 2}, {2, 2}};
  for (std::size_t n = 0; n < 6; ++n) {
    const int i = ij[n][0];
    const int j = ij[n][1];
    const double scale = std::sqrt(s.m[i][i] * s.m[j][j]);
    CHECK(std::fabs(u.f(cols[n]) - s.m[i][j]) <= 1e-11 * scale);
  }
}

// x, v and the upper triangle of P in EQ-12-005 order, starting at column x0 (looks.csv 62, updates.csv 20), bit-equal.
void check_posterior(const RowRef& row, std::uint16_t x0, const Vec<6>& x, const Mat<6, 6>& p) {
  for (int a = 0; a < 6; ++a)
    CHECK(std::get<double>(row.bus.cell(row.file, row.key, static_cast<std::uint16_t>(x0 + a))) == x.v[a]);
  for (int i = 0; i < 6; ++i)
    for (int j = i; j < 6; ++j) {
      const auto no = static_cast<std::uint16_t>(x0 + 6 + rec::ut_index(i, j));
      CHECK(std::get<double>(row.bus.cell(row.file, row.key, no)) == p.m[i][j]);
    }
}

// looks.csv 50 - 57 of the detection d.
void check_meas(const RowRef& l, const core::Detection& d) {
  CHECK(l.u(lk::det_id) == d.id);
  CHECK(l.f(lk::snr_lin) == d.snr_lin);
  CHECK(l.i(lk::nis_dim) == 3);
  CHECK(l.i(lk::meas_t_us) == d.t_meas_us);
  CHECK(l.f(lk::meas_r_m) == d.range_m);
  CHECK(l.f(lk::meas_b_rad) == d.b_rad);
  CHECK(l.f(lk::meas_e_rad) == d.e_rad);
  CHECK(l.f(lk::sigma_r_m) == d.sigma_r_m);
  CHECK(l.f(lk::sigma_b_rad) == d.sigma_b_rad);
  CHECK(l.f(lk::sigma_e_rad) == d.sigma_e_rad);
  CHECK(l.f(lk::rho_be) == d.rho_be);
}

}  // namespace

TEST_CASE("Track management rows: hit, opportunistic update, miss and track end", "[tracker][rows]") {
  Rig r;
  const geo::Site& site = r.radar.geo().site;
  const TrackId a = r.confirmed(kT1, 1000000, 0);
  const TrackId b = r.confirmed(kT2, 1500000, 1);
  REQUIRE(r.impl.view(a) != nullptr);
  REQUIRE(r.impl.view(b) != nullptr);

  // --- One hit look of a whose dwell also holds a detection of b: a's own update and b's opportunistic update. ---
  const LookExec L1 = r.exec(a, plugin::JobKind::TRACK, 3000000);
  const core::Detection da = r.det(kT1, L1.ts_us, 10, 61.5);
  const core::Detection db = r.det(kT2, L1.ts_us, 30, 44.25);
  const PredictResult pa = r.impl.predict_state(a, L1.ts_us);   // the gating predictions (pure)
  const PredictResult pb = r.impl.predict_state(b, L1.ts_us);
  const double p_a_before = r.impl.view(a)->p_exist;
  const double p_b_before = r.impl.view(b)->p_exist;
  const std::size_t log1 = r.log.size();
  const std::size_t n_fix = r.tap.update_ls_fix.size();   // the least-squares fixes of the four INIT looks
  for (const bool ls : r.tap.update_ls_fix) CHECK(ls);
  r.run(L1, {da, db});
  // The IMM updates of a (own) and b (opportunistic): not least-squares fixes, each with its updates.csv part.
  REQUIRE(r.tap.update_ls_fix.size() == n_fix + 2);
  CHECK_FALSE(r.tap.update_ls_fix[n_fix]);
  CHECK_FALSE(r.tap.update_ls_fix[n_fix + 1]);
  CHECK(r.bus.count(fid::kUpdates) == 2);
  CHECK(r.bus.update_records == std::vector<Bus::UpdateKey>{{a, da.id}, {b, db.id}});
  CHECK(r.bus.update_parts == r.bus.update_records);
  const TrackView va = *r.impl.view(a);
  const TrackView vb = *r.impl.view(b);
  REQUIRE(!r.hooks.outcomes.empty());
  const LookOutcome o1 = r.hooks.outcomes.back();
  REQUIRE(o1.job_id == L1.job);
  const HandGate ga = hand_gate(site, pa, da);
  const HandGate gb = hand_gate(site, pb, db);

  SECTION("looks.csv 38 - 97 of the hit look") {
    const RowRef l = r.looks(L1.job, a);
    CHECK(l.b(lk::detected));
    CHECK(l.i(lk::n_det_assigned) == 1);
    CHECK(l.f(lk::y0_lin) == da.snr_lin);
    CHECK(l.all_missing(lk::y1_lin.no, lk::y5_lin.no));
    check_meas(l, da);
    CHECK(near(l.f(lk::nis), ga.d2, 1e-9));
    CHECK(l.f(lk::nis) == o1.nis);
    CHECK(std::fabs(l.f(lk::innov_r_m) - ga.nu.v[0]) <= 1e-9);
    CHECK(std::fabs(l.f(lk::innov_b_rad) - ga.nu.v[1]) <= 1e-13);
    CHECK(std::fabs(l.f(lk::innov_e_rad) - ga.nu.v[2]) <= 1e-13);
    CHECK(l.i(lk::t_post_us) == L1.ts_us);   // t_post = the detection's measurement time
    check_posterior(l, lk::x_e_m.no, va.x_upd, va.p_upd);
    REQUIRE(va.n_modes == 2);
    CHECK(l.f(lk::mu_0) == va.mu[0]);
    CHECK(l.f(lk::mu_1) == va.mu[1]);
    CHECK(l.missing(lk::mu_2));
    CHECK(l.f(lk::p_exist) == va.p_exist);
    CHECK(l.f(lk::p_exist) == o1.p_exist_after);
    CHECK(l.f(lk::pd_hat_used) == o1.pd_hat_used);
    CHECK(std::isfinite(o1.pd_hat_used));
    CHECK(l.i(lk::cons_miss) == 0);
    CHECK(l.i(lk::n_opp_updates) == 1);
    CHECK(!l.b(lk::deleted));
    CHECK(l.missing(lk::delete_reason));
  }
  SECTION("updates.csv 2 - 50 of the own update") {
    const RowRef u = r.updates(a, da.id);
    CHECK(u.i(up::t_us) == Rig::end_of(L1));
    CHECK(u.i(up::track_id) == static_cast<std::int64_t>(a));
    CHECK(u.u(up::job_id) == L1.job);
    CHECK(u.u(up::det_id) == da.id);
    CHECK(u.i(up::n_det) == 1);
    CHECK(!u.b(up::opportunistic));
    CHECK(u.i(up::t_post_us) == L1.ts_us);
    CHECK(near(u.f(up::nis), ga.d2, 1e-9));
    CHECK(u.i(up::nis_dim) == 3);
    CHECK(std::fabs(u.f(up::innov_r_m) - ga.nu.v[0]) <= 1e-9);
    CHECK(std::fabs(u.f(up::innov_b_rad) - ga.nu.v[1]) <= 1e-13);
    CHECK(std::fabs(u.f(up::innov_e_rad) - ga.nu.v[2]) <= 1e-13);
    check_innov_cov(u, ga.s);
    check_posterior(u, up::x_e_m.no, va.x_upd, va.p_upd);
    CHECK(u.f(up::mu_0) == va.mu[0]);
    CHECK(u.f(up::mu_1) == va.mu[1]);
    CHECK(u.missing(up::mu_2));
    CHECK(u.f(up::p_exist) == p_a_before);   // before LOOK_BOOKKEEPING of this look
  }
  SECTION("updates.csv 2 - 50 of the opportunistic update") {
    const RowRef u = r.updates(b, db.id);
    CHECK(u.i(up::t_us) == Rig::end_of(L1));
    CHECK(u.i(up::track_id) == static_cast<std::int64_t>(b));
    CHECK(u.u(up::job_id) == L1.job);
    CHECK(u.u(up::det_id) == db.id);
    CHECK(u.i(up::n_det) == 1);
    CHECK(u.b(up::opportunistic));
    CHECK(u.i(up::t_post_us) == L1.ts_us);
    CHECK(near(u.f(up::nis), gb.d2, 1e-9));
    CHECK(u.i(up::nis_dim) == 3);
    CHECK(std::fabs(u.f(up::innov_r_m) - gb.nu.v[0]) <= 1e-9);
    CHECK(std::fabs(u.f(up::innov_b_rad) - gb.nu.v[1]) <= 1e-13);
    CHECK(std::fabs(u.f(up::innov_e_rad) - gb.nu.v[2]) <= 1e-13);
    check_innov_cov(u, gb.s);
    check_posterior(u, up::x_e_m.no, vb.x_upd, vb.p_upd);
    CHECK(u.f(up::mu_0) == vb.mu[0]);
    CHECK(u.f(up::mu_1) == vb.mu[1]);
    CHECK(u.missing(up::mu_2));
    CHECK(u.f(up::p_exist) == p_b_before);   // before OPPORTUNISTIC_BOOKKEEPING
    CHECK(vb.n_opp == 1);
  }
  SECTION("detections.csv 24 - 25 and the order of the update parts") {
    CHECK(r.dets(da.id).s(dt::assoc) == "OWN");
    CHECK(r.dets(da.id).i(dt::assoc_track_id) == static_cast<std::int64_t>(a));
    CHECK(r.dets(db.id).s(dt::assoc) == "OPPORTUNISTIC");
    CHECK(r.dets(db.id).i(dt::assoc_track_id) == static_cast<std::int64_t>(b));
    // Each updates.csv part comes before the evaluator notification of the same update (RunContext closes the row
    // right after that notification).
    const std::string upd = "bus.row_part " + std::to_string(fid::kUpdates);
    const std::size_t i_ua = r.find(upd, log1);
    const std::size_t i_ta = r.find("tap.track_record 3 " + std::to_string(a), log1);
    const std::size_t i_ub = r.find(upd, i_ua + 1);
    const std::size_t i_tb = r.find("tap.track_record 3 " + std::to_string(b), log1);
    CHECK(i_ua < i_ta);
    CHECK(i_ta < i_ub);
    CHECK(i_ub < i_tb);
    CHECK(i_tb < r.log.size());
  }

  // --- One miss look of a. ---
  const LookExec L2 = r.exec(a, plugin::JobKind::TRACK, 4000000);
  r.run(L2, {});
  const TrackView va2 = *r.impl.view(a);
  const LookOutcome o2 = r.hooks.outcomes.back();
  REQUIRE(o2.job_id == L2.job);
  SECTION("looks.csv 38 - 97 of the miss look") {
    const RowRef l = r.looks(L2.job, a);
    CHECK(!l.b(lk::detected));
    CHECK(l.i(lk::n_det_assigned) == 0);
    CHECK(l.all_missing(lk::det_id.no, lk::innov_e_rad.no));   // no assigned detection
    CHECK(l.all_missing(lk::t_post_us.no, lk::mu_2.no));        // no own update in the look
    CHECK(l.f(lk::p_exist) == va2.p_exist);
    CHECK(l.f(lk::p_exist) == o2.p_exist_after);
    CHECK(l.f(lk::pd_hat_used) == o2.pd_hat_used);
    CHECK(l.i(lk::cons_miss) == 1);
    CHECK(l.i(lk::n_opp_updates) == 0);
    CHECK(!l.b(lk::deleted));
    CHECK(l.missing(lk::delete_reason));
  }

  // --- The end of a: an L3 drop at 5 s, after one discarded and one plug-in-cancelled job; the termination cancels
  //     two more (step 4), which the tracks.csv part counts because it is written at the end of the termination. ---
  r.impl.on_job_end(job_end(a, plugin::JobKind::TRACK, plugin::JobState::DISCARDED));
  r.impl.on_job_end(job_end(a, plugin::JobKind::TRACK, plugin::JobState::CANCELLED));
  r.impl.on_job_end(job_end(a, plugin::JobKind::TRACK, plugin::JobState::DONE));   // not counted
  r.impl.on_job_end(job_end(0, plugin::JobKind::SEARCH, plugin::JobState::DISCARDED));   // no track
  r.jobs.pending_at_end = 2;
  const double p_end = r.impl.view(a)->p_exist;
  const std::size_t log3 = r.log.size();
  r.impl.terminate_by_policy(a, core::PolicyAction::SHED, 5000000);
  SECTION("tracks.csv 2 - 20, 32 at the track end") {
    const RowRef t = r.tracks(a);
    CHECK(t.i(tk::track_id) == static_cast<std::int64_t>(a));
    CHECK(t.s(tk::init_cause) == "CUE");
    CHECK(t.i(tk::t_create_us) == 1000000);
    CHECK(t.i(tk::t_confirm_us) == 1101300);   // LOOK_END of the second INIT look (IMMEDIATE)
    CHECK(t.i(tk::t_end_us) == 5000000);
    CHECK(t.s(tk::end_reason) == "SHED");
    CHECK(t.s(tk::end_status) == "CONFIRMED");
    CHECK(t.i(tk::n_looks) == 4);   // two INIT looks, the hit and the miss
    CHECK(t.i(tk::n_hits) == 3);
    CHECK(t.i(tk::n_misses) == 1);
    CHECK(t.i(tk::n_opp) == 0);
    CHECK(t.i(tk::n_cancelled) == 3);   // one by the plug-in, two at the termination
    CHECK(t.i(tk::n_discarded) == 1);
    CHECK(t.i(tk::max_cons_miss) == 1);
    // Look starts s_J: 1.0, 1.1, 3.0, 4.0 s.
    CHECK(t.i(tk::max_interval_us) == 1900000);
    CHECK(t.f(tk::mean_interval_us) == static_cast<double>(4000000 - 1000000) / 3.0);
    CHECK(t.i(tk::beam_us) == 4 * 1300);   // f_J - s_J = 1300 us per look
    double e = 0.0;
    for (int n = 0; n < 4; ++n) e = e + kEnergy;
    CHECK(t.f(tk::energy_j) == e);
    CHECK(t.f(tk::p_exist_end) == p_end);
    CHECK(t.s(tk::class_id) == "aircraft");
    // The part is the last output of the termination, after the cancellations and the hook (CH07 7.10.3 (4), (5)).
    const std::size_t i_hook = r.find("hooks.track_deleted " + std::to_string(a), log3);
    CHECK(i_hook < r.log.size());
    CHECK(r.find("bus.row_part " + std::to_string(fid::kTracks), log3) > i_hook);
  }
  SECTION("tracks.csv of a track still live at SCENARIO_END") {
    r.impl.on_scenario_end(9000000);
    const RowRef t = r.tracks(b);
    CHECK(t.s(tk::end_reason) == "SCENARIO_END");
    CHECK(t.i(tk::t_end_us) == 9000000);
    CHECK(t.i(tk::t_create_us) == 1500000);
    CHECK(t.i(tk::n_looks) == 2);
    CHECK(t.i(tk::n_opp) == 1);
    CHECK(t.i(tk::n_cancelled) == 0);
    CHECK(t.i(tk::max_cons_miss) == 0);
    CHECK(t.i(tk::max_interval_us) == 100000);
    CHECK(t.f(tk::mean_interval_us) == 100000.0);
    CHECK(t.f(tk::p_exist_end) == vb.p_exist);
    CHECK(r.bus.count(fid::kTracks) == 2);
  }
}

TEST_CASE("Track management rows: ACQUIRE fix, IMM initialisation, unassigned and consumed detections",
          "[tracker][rows]") {
  Rig r;
  r.impl.on_cue(r.cue(kT1, 1000000, 0), 1000000);
  const TrackId a = r.impl.live_tracks().back();
  r.impl.on_track_init(a, 1000000);

  // First INIT look: an ACQUIRE least-squares fix. No updates.csv row (CH12 12.5.4), no posterior columns, OWN.
  const LookExec L1 = r.exec(a, plugin::JobKind::INIT, 1000000);
  const core::Detection d1 = r.det(kT1, L1.ts_us, 10);
  r.run(L1, {d1});
  CHECK(r.bus.count(fid::kUpdates) == 0);
  // The evaluator is notified of the fix as of an update (CH07 7.13.4); the notification says that it is a
  // least-squares fix, so that nobody sends or closes an updates.csv row for it.
  CHECK(r.tap.update_ls_fix == std::vector<bool>{true});
  {
    const RowRef l = r.looks(L1.job, a);
    CHECK(l.b(lk::detected));
    CHECK(l.i(lk::n_det_assigned) == 1);
    check_meas(l, d1);
    CHECK(l.f(lk::y0_lin) == d1.snr_lin);
    CHECK(l.all_missing(lk::t_post_us.no, lk::mu_2.no));
    CHECK(l.missing(lk::p_exist));        // an INIT track keeps no existence probability (IMMEDIATE)
    CHECK(l.missing(lk::pd_hat_used));
    CHECK(r.dets(d1.id).s(dt::assoc) == "OWN");
    CHECK(r.dets(d1.id).i(dt::assoc_track_id) == static_cast<std::int64_t>(a));
  }

  // The first INIT look of a second track c: one detection on a's predicted measurement (assigned to the ACQUIRE
  // track a: CONSUMED, 7.6.6) and c's own (OWN, its least-squares fix).
  const Target far_target{Vec<3>{{-30000.0, 50000.0, 3000.0}}, Vec<3>{}};
  r.impl.on_cue(r.cue(far_target, 1050000, 1), 1050000);
  const TrackId c = r.impl.live_tracks().back();
  r.impl.on_track_init(c, 1050000);
  const LookExec S = r.exec(c, plugin::JobKind::INIT, 1050000);
  core::Detection near_a = r.det(kT1, S.ts_us, 3);
  {
    const PredictResult pr = r.impl.predict_state(a, S.ts_us);
    const Vec<3> z = h_rbe(r.radar.geo().site, Vec<3>{{pr.x_pred.v[0], pr.x_pred.v[1], pr.x_pred.v[2]}});
    near_a.range_m = z.v[0];
    near_a.b_rad = z.v[1];
    near_a.e_rad = z.v[2];
  }
  const core::Detection own_c = r.det(far_target, S.ts_us, 40);
  r.run(S, {near_a, own_c});
  REQUIRE(r.impl.live_tracks().size() == 2);
  CHECK(r.dets(near_a.id).s(dt::assoc) == "CONSUMED");
  CHECK(r.dets(near_a.id).i(dt::assoc_track_id) == static_cast<std::int64_t>(a));
  CHECK(r.dets(own_c.id).s(dt::assoc) == "OWN");
  CHECK(r.dets(own_c.id).i(dt::assoc_track_id) == static_cast<std::int64_t>(c));
  CHECK(r.bus.has(fid::kLooks, rec::looks_key(S.job, c)));

  // Second INIT look of a: ACQUIRE done, IMM initialisation. Posterior columns with t_post = t_ref of the last fix.
  const LookExec L2 = r.exec(a, plugin::JobKind::INIT, 1100000);
  const core::Detection d2 = r.det(kT1, L2.ts_us, 10);
  r.run(L2, {d2});
  {
    const TrackView v = *r.impl.view(a);
    const RowRef l = r.looks(L2.job, a);
    CHECK(l.i(lk::t_post_us) == L2.ts_us);
    CHECK(v.t_last_update_us == L2.ts_us);
    check_posterior(l, lk::x_e_m.no, v.x_upd, v.p_upd);
    CHECK(l.f(lk::mu_0) == v.mu[0]);
    CHECK(l.f(lk::mu_1) == v.mu[1]);
    CHECK(l.missing(lk::mu_2));
    CHECK(r.bus.count(fid::kUpdates) == 0);   // the IMM initialisation is not an update either
    for (const bool ls : r.tap.update_ls_fix) CHECK(ls);   // every notification so far is a least-squares fix
  }

  // A detection that no track takes in a TRACK look: NONE with an empty track cell; the look of a track that ended
  // while it ran: 38 - 97 all empty from track management.
  const LookExec L3 = r.exec(a, plugin::JobKind::TRACK, 1300000);
  const core::Detection lone = r.det(Target{Vec<3>{{30000.0, 30000.0, 2000.0}}, Vec<3>{}}, L3.ts_us, 50);
  r.impl.terminate_by_policy(a, core::PolicyAction::REJECT, 1300500);   // a ends while L3 runs
  r.run(L3, {lone});
  {
    const RowRef l = r.looks(L3.job, a);
    CHECK(l.all_missing(lk::detected.no, lk::delete_reason.no));
    CHECK(r.dets(lone.id).s(dt::assoc) == "NONE");
    CHECK(r.dets(lone.id).missing(dt::assoc_track_id));
  }
  // Every detection of every look has its part, and every own look of a live track has its looks.csv part.
  CHECK(r.bus.count(fid::kDetections) == 5);
  CHECK(r.bus.count(fid::kLooks) == 4);
}

TEST_CASE("Track management rows: a deletion at LOOK_END and the IPDA-PDA representative", "[tracker][rows]") {
  SECTION("COUNT_K at the LOOK_END of a miss") {
    Rig r;
    r.cfg.delete_rule = DeleteRule::COUNT_K;
    r.cfg.count_k = 1;
    r.cfg.covguard = false;
    const TrackId a = r.confirmed(kT1, 1000000, 0);
    const LookExec L = r.exec(a, plugin::JobKind::TRACK, 2000000);
    const std::size_t log0 = r.log.size();
    r.run(L, {});
    REQUIRE(r.impl.view(a) == nullptr);
    const RowRef l = r.looks(L.job, a);
    CHECK(l.b(lk::deleted));
    CHECK(l.s(lk::delete_reason) == "COUNT_K");
    CHECK(l.i(lk::cons_miss) == 1);
    const RowRef t = r.tracks(a);
    CHECK(t.s(tk::end_reason) == "COUNT_K");
    CHECK(t.i(tk::t_end_us) == Rig::end_of(L));
    CHECK(t.i(tk::n_looks) == 3);
    CHECK(t.i(tk::n_misses) == 1);
    CHECK(t.i(tk::max_cons_miss) == 1);
    // The looks.csv part (EMIT_LOOK_OUTCOME) comes before the termination's tracks.csv parts.
    const std::size_t i_look = r.find("bus.row_part " + std::to_string(fid::kLooks), log0);
    const std::size_t i_track = r.find("bus.row_part " + std::to_string(fid::kTracks), log0);
    CHECK(i_look < i_track);
    CHECK(i_track < r.log.size());
  }
  SECTION("IPDA-PDA: the measurement columns describe the representative detection") {
    Rig r;
    // 7.6.7: IPDA-PDA runs with false alarms ON and opportunistic updates OFF (every other combination is E-CFG).
    r.cfg.assoc = AssocVariant::IPDA_PDA;
    r.cfg.false_alarms_on = true;
    r.cfg.opportunistic = false;
    r.cfg.p0 = 0.9;
    r.cfg.pdest = PdEstVariant::DESIGN;   // P_D-hat = 0.5: the miss of the third look leaves p above tau_del
    r.cfg.pd_design = 0.5;
    const geo::Site& site = r.radar.geo().site;
    const TrackId a = r.confirmed(kT1, 1000000, 0);
    // The two detections of a look: bin 10 offset from the combined prediction, bin 11 on it (the smallest statistic).
    const auto pair_of_look = [&](const LookExec& L, double snr0, double snr1, core::Detection& d0,
                                  core::Detection& d1) {
      const PredictResult pr = r.impl.predict_state(a, L.ts_us);
      const Vec<3> z = h_rbe(site, Vec<3>{{pr.x_pred.v[0], pr.x_pred.v[1], pr.x_pred.v[2]}});
      d0 = r.det(kT1, L.ts_us, 10, snr0);
      d0.range_m = z.v[0] + 15.0;
      d0.b_rad = z.v[1] + 5.0e-4;
      d0.e_rad = z.v[2] - 4.0e-4;
      d1 = r.det(kT1, L.ts_us, 11, snr1);
      d1.range_m = z.v[0];
      d1.b_rad = z.v[1];
      d1.e_rad = z.v[2];
      return pr;
    };
    // The representative is the detection with the smaller gate statistic of the run's form (7.6.7 step 7).
    const auto rep_is_second = [&](const core::Detection& d0, const core::Detection& d1) {
      const Track& c = *r.impl.manager().track(a);
      const GateForm form = r.cfg.gate_form;
      return tt::expected_gate(site, c, form, d1).d2_g < tt::expected_gate(site, c, form, d0).d2_g;
    };

    // --- First look: both detections in the gate set, the representative is the later bin. ---
    const LookExec L = r.exec(a, plugin::JobKind::TRACK, 2000000);
    core::Detection d0{};
    core::Detection d1{};
    const PredictResult pa = pair_of_look(L, 41.5, 77.25, d0, d1);
    d1.sigma_r_m = 20.0;   // its own reported sigmas: meas_last names the detection it was taken from
    d1.sigma_b_rad = 1.1e-3;
    d1.sigma_e_rad = 0.9e-3;
    REQUIRE(rep_is_second(d0, d1));
    r.run(L, {d0, d1});
    const LookOutcome o = r.hooks.outcomes.back();
    REQUIRE(o.job_id == L.job);
    const HandGate g0 = hand_gate(site, pa, d0);
    const HandGate g1 = hand_gate(site, pa, d1);
    REQUIRE(g1.d2 < g0.d2);
    const RowRef l = r.looks(L.job, a);
    CHECK(l.i(lk::n_det_assigned) == 2);
    check_meas(l, d1);
    CHECK(l.f(lk::nis) == o.nis);
    CHECK(near(l.f(lk::nis) + 1.0, g1.d2 + 1.0, 1e-12));
    CHECK(l.f(lk::y0_lin) == d1.snr_lin);
    CHECK(l.f(lk::y0_lin) == 77.25);
    CHECK(o.y_dwell[0] == 77.25);
    CHECK(l.i(lk::t_post_us) == L.ts_us);
    // updates.csv: one row for the gate set, keyed and described by its first detection in bin order.
    const RowRef u = r.updates(a, d0.id);
    CHECK(u.u(up::det_id) == d0.id);
    CHECK(u.i(up::n_det) == 2);
    CHECK(near(u.f(up::nis), g0.d2, 1e-9));
    check_innov_cov(u, g0.s);
    CHECK(r.bus.count(fid::kUpdates) == 1);
    CHECK(r.dets(d0.id).s(dt::assoc) == "OWN");
    CHECK(r.dets(d1.id).s(dt::assoc) == "OWN");
    // The representative's measurement is meas_last (7.13.1) and its SNR the P_D sample of the look (7.9.2).
    const TrackView v1 = *r.impl.view(a);
    REQUIRE(v1.meas_last.has_value());
    CHECK(v1.meas_last->t_meas_us == d1.t_meas_us);
    CHECK(v1.meas_last->range_m == d1.range_m);
    CHECK(v1.meas_last->sigma_r_m == 20.0);
    CHECK(v1.meas_last->sigma_b_rad == 1.1e-3);
    CHECK(v1.meas_last->sigma_e_rad == 0.9e-3);
    CHECK(r.impl.manager().track(a)->pdest.window.back().y == 77.25);

    // --- Second look: the representative is a domain_warn detection. It gives nis, y and the measurement columns;
    //     meas_last keeps the measurement of the first look (7.6.7 step 7: only if domain_warn is false). ---
    const LookExec L2 = r.exec(a, plugin::JobKind::TRACK, 3000000);
    core::Detection e0{};
    core::Detection e1{};
    const PredictResult pa2 = pair_of_look(L2, 35.0, 66.5, e0, e1);
    e1.domain_warn = true;
    e1.sigma_r_m = 24.0;
    REQUIRE(rep_is_second(e0, e1));
    r.run(L2, {e0, e1});
    const LookOutcome o2 = r.hooks.outcomes.back();
    REQUIRE(o2.job_id == L2.job);
    CHECK(o2.detected);
    const RowRef l2 = r.looks(L2.job, a);
    CHECK(l2.i(lk::n_det_assigned) == 2);
    check_meas(l2, e1);
    CHECK(l2.f(lk::y0_lin) == 66.5);
    CHECK(o2.y_dwell[0] == 66.5);
    CHECK(l2.f(lk::nis) == o2.nis);
    CHECK(near(l2.f(lk::nis) + 1.0, hand_gate(site, pa2, e1).d2 + 1.0, 1e-12));
    const TrackView v2 = *r.impl.view(a);
    REQUIRE(v2.meas_last.has_value());
    CHECK(v2.meas_last->t_meas_us == d1.t_meas_us);
    CHECK(v2.meas_last->range_m == d1.range_m);
    CHECK(v2.meas_last->sigma_r_m == 20.0);
    CHECK(v2.meas_last->sigma_b_rad == 1.1e-3);
    CHECK(v2.meas_last->sigma_e_rad == 0.9e-3);
    CHECK(v2.nis_last == o2.nis);
    CHECK(v2.t_last_update_us == L2.ts_us);
    CHECK(r.impl.manager().track(a)->pdest.window.back().y == 66.5);
    CHECK(r.bus.count(fid::kUpdates) == 2);

    // --- Third look: every detection is outside the gate (0.1 rad off in bearing). The gate set is empty: a miss
    //     with no assigned detection and no update; the posterior, nis_last and meas_last stay. ---
    const LookExec L3 = r.exec(a, plugin::JobKind::TRACK, 4000000);
    core::Detection f0{};
    core::Detection f1{};
    (void)pair_of_look(L3, 52.0, 58.0, f0, f1);
    f0.b_rad += 0.1;
    f1.b_rad -= 0.1;
    const std::size_t n_update_rows = r.bus.update_rows.size();
    r.run(L3, {f0, f1});
    const LookOutcome o3 = r.hooks.outcomes.back();
    REQUIRE(o3.job_id == L3.job);
    CHECK(!o3.detected);
    CHECK(std::isnan(o3.nis));
    CHECK(std::isnan(o3.y_dwell[0]));
    const RowRef l3 = r.looks(L3.job, a);
    CHECK(!l3.b(lk::detected));
    CHECK(l3.i(lk::n_det_assigned) == 0);
    CHECK(l3.missing(lk::y0_lin));
    CHECK(l3.all_missing(lk::det_id.no, lk::innov_e_rad.no));
    CHECK(l3.all_missing(lk::t_post_us.no, lk::mu_2.no));
    CHECK(l3.i(lk::cons_miss) == 1);
    CHECK(!l3.b(lk::deleted));
    CHECK(r.bus.count(fid::kUpdates) == 2);
    CHECK(r.bus.update_records == std::vector<Bus::UpdateKey>{{a, d0.id}, {a, e0.id}});
    CHECK(r.bus.update_parts == r.bus.update_records);
    CHECK(r.bus.update_rows.size() == n_update_rows);
    CHECK(r.dets(f0.id).s(dt::assoc) == "NONE");
    CHECK(r.dets(f1.id).s(dt::assoc) == "NONE");
    REQUIRE(r.impl.view(a) != nullptr);
    const TrackView v3 = *r.impl.view(a);
    CHECK(v3.consecutive_misses == 1);
    CHECK(same_bits(v3.nis_last, v2.nis_last));
    CHECK(v3.t_last_update_us == L2.ts_us);
    for (int i = 0; i < 6; ++i) CHECK(same_bits(v3.x_upd.v[i], v2.x_upd.v[i]));
    REQUIRE(v3.meas_last.has_value());
    CHECK(v3.meas_last->t_meas_us == d1.t_meas_us);
    CHECK(v3.meas_last->range_m == d1.range_m);
    CHECK(v3.meas_last->sigma_r_m == 20.0);
    CHECK(l3.f(lk::p_exist) == v3.p_exist);
    CHECK(v3.p_exist < v2.p_exist);
  }
}

TEST_CASE("Track management rows: TRACK_UPDATE f2 and tag by gate form", "[tracker][rows][MDL-TRK-GATE-v1]") {
  // CH12 12.3.2: f1 = d2_c in every row; f2 = d2_g and tag = the deciding mode only when the form is not COMBINED and
  // the track has two or more modes; f3 stays empty. f1 and f2 carry the bits of the manager's statistics.
  for (const GateForm form : {GateForm::MODE_UNION, GateForm::COMBINED, GateForm::COMMON_MAX}) {
    INFO("gate form " << static_cast<int>(form));
    Rig r;
    r.cfg.gate_form = form;
    const geo::Site& site = r.radar.geo().site;
    const TrackId a = r.confirmed(kT1, 1000000, 0);
    // The two ACQUIRE fixes gate on one prediction: no deciding mode under any form.
    REQUIRE(r.bus.update_rows.size() == 2);
    for (const UpdateRow& u : r.bus.update_rows) {
      CHECK(std::holds_alternative<double>(u.f1));
      CHECK(std::holds_alternative<std::monostate>(u.f2));
      CHECK(std::holds_alternative<std::monostate>(u.f3));
      CHECK(std::holds_alternative<std::monostate>(u.tag));
    }
    const LookExec L = r.exec(a, plugin::JobKind::TRACK, 3000000);
    const core::Detection d = r.det(kT1, L.ts_us, 10);
    const PredictResult pa = r.impl.predict_state(a, L.ts_us);
    // The pair as the manager gates it, from the track state before the look; under a mode form the gate statistic
    // differs from d2_c and from the other mode's d2, so a cell holding either would not match.
    const Track before = *r.impl.manager().track(a);
    REQUIRE(before.model.n == 2);
    const PairGate g = tt::expected_gate(site, before, form, d);
    REQUIRE(g.d2_g <= 16.0);
    r.run(L, {d});
    REQUIRE(r.bus.update_rows.size() == 3);
    const UpdateRow& u = r.bus.update_rows.back();
    CHECK(u.det_id == d.id);
    REQUIRE(std::holds_alternative<double>(u.f1));
    CHECK(near(std::get<double>(u.f1), hand_gate(site, pa, d).d2, 1e-9));
    CHECK(same_bits(std::get<double>(u.f1), g.comb.d2));
    CHECK(std::holds_alternative<std::monostate>(u.f3));
    if (form == GateForm::COMBINED) {
      CHECK(std::holds_alternative<std::monostate>(u.f2));
      CHECK(std::holds_alternative<std::monostate>(u.tag));
    } else {
      REQUIRE(g.mode_g >= 0);
      CHECK(!same_bits(g.d2_g, g.comb.d2));
      CHECK(!same_bits(g.d2_g, g.mode[static_cast<std::size_t>(1 - g.mode_g)].d2));
      REQUIRE(std::holds_alternative<double>(u.f2));
      CHECK(same_bits(std::get<double>(u.f2), g.d2_g));
      REQUIRE(std::holds_alternative<std::string>(u.tag));
      CHECK(std::get<std::string>(u.tag) == mode_name(before.model.kind[static_cast<std::size_t>(g.mode_g)]));
    }
  }
}

TEST_CASE("Track management rows: updates.csv holds the lower triangle of the unsymmetrised S_c, bit for bit",
          "[tracker][rows][MDL-TRK-GATE-v1]") {
  // CH12 12.5.4: innov_cov_ij (i <= j) is the element S_ji that the Cholesky factorisation of S_c read (CH07
  // EQ-07-032: S_c = H U + R with U = P H^T is not symmetrised), and nis is the statistic of that S_c. The record is
  // written out here from the combined prediction (ITracker::predict_state), the measurement function and its
  // Jacobian: the sums of CH03 EQ-03-026 for U and S, and EQ-03-027 - EQ-03-029 for the statistic
  // (tt::ref_innovation_cov, tt::ref_stat). Off the axes the two triangles of S differ in their last bits, so a row
  // written from the upper triangle, or from a symmetrised S, does not match.
  Rig r;
  const geo::Site& site = r.radar.geo().site;
  const TrackId a = r.confirmed(kT1, 1000000, 0);
  const LookExec L = r.exec(a, plugin::JobKind::TRACK, 3000000);
  const core::Detection d = r.det(kT1, L.ts_us, 10, 61.5);
  const PredictResult pa = r.impl.predict_state(a, L.ts_us);
  const Vec<3> pos{{pa.x_pred.v[0], pa.x_pred.v[1], pa.x_pred.v[2]}};
  const Vec<3> zhat = h_rbe(site, pos);
  Mat<3, 3> rm{};
  rm.m[0][0] = d.sigma_r_m * d.sigma_r_m;
  rm.m[1][1] = d.sigma_b_rad * d.sigma_b_rad;
  rm.m[2][2] = d.sigma_e_rad * d.sigma_e_rad;
  rm.m[1][2] = (d.rho_be * d.sigma_b_rad) * d.sigma_e_rad;
  rm.m[2][1] = rm.m[1][2];
  const Mat<3, 3> s = tt::ref_innovation_cov(h_jac(pos), pa.p_pred, rm);
  const Vec<3> nu{{d.range_m - zhat.v[0], geo::wrap_pi(d.b_rad - zhat.v[1]), d.e_rad - zhat.v[2]}};
  const tt::RefStat st = tt::ref_stat(s, nu);
  // The case separates the triangles: all three off-diagonal pairs differ in bits.
  REQUIRE(!same_bits(s.m[0][1], s.m[1][0]));
  REQUIRE(!same_bits(s.m[0][2], s.m[2][0]));
  REQUIRE(!same_bits(s.m[1][2], s.m[2][1]));
  r.run(L, {d});
  const RowRef u = r.updates(a, d.id);
  CHECK(same_bits(u.f(up::innov_cov_00), s.m[0][0]));
  CHECK(same_bits(u.f(up::innov_cov_01), s.m[1][0]));
  CHECK(same_bits(u.f(up::innov_cov_02), s.m[2][0]));
  CHECK(same_bits(u.f(up::innov_cov_11), s.m[1][1]));
  CHECK(same_bits(u.f(up::innov_cov_12), s.m[2][1]));
  CHECK(same_bits(u.f(up::innov_cov_22), s.m[2][2]));
  CHECK(!same_bits(u.f(up::innov_cov_01), s.m[0][1]));
  CHECK(!same_bits(u.f(up::innov_cov_02), s.m[0][2]));
  CHECK(!same_bits(u.f(up::innov_cov_12), s.m[1][2]));
  CHECK(same_bits(u.f(up::innov_r_m), nu.v[0]));
  CHECK(same_bits(u.f(up::innov_b_rad), nu.v[1]));
  CHECK(same_bits(u.f(up::innov_e_rad), nu.v[2]));
  CHECK(same_bits(u.f(up::nis), st.d2));
  CHECK(u.i(up::nis_dim) == 3);
  // REQ-LOG-028: the statistic recomputed from the logged cells alone is the logged nis.
  Mat<3, 3> logged{};
  logged.m[0][0] = u.f(up::innov_cov_00);
  logged.m[1][0] = u.f(up::innov_cov_01);
  logged.m[2][0] = u.f(up::innov_cov_02);
  logged.m[1][1] = u.f(up::innov_cov_11);
  logged.m[2][1] = u.f(up::innov_cov_12);
  logged.m[2][2] = u.f(up::innov_cov_22);
  const Vec<3> logged_nu{{u.f(up::innov_r_m), u.f(up::innov_b_rad), u.f(up::innov_e_rad)}};
  CHECK(same_bits(tt::ref_stat(logged, logged_nu).d2, u.f(up::nis)));
  // The same statistic in the look row, the LookOutcome and the TRACK_UPDATE row (f1 = d2_c).
  CHECK(same_bits(r.looks(L.job, a).f(lk::nis), st.d2));
  CHECK(same_bits(r.hooks.outcomes.back().nis, st.d2));
  REQUIRE(!r.bus.update_rows.empty());
  REQUIRE(std::holds_alternative<double>(r.bus.update_rows.back().f1));
  CHECK(same_bits(std::get<double>(r.bus.update_rows.back().f1), st.d2));
}

TEST_CASE("Track management rows: TV-TRK-030 detection b in the emitted rows", "[tracker][rows][TV-TRK-030]") {
  // CH07 7.14.1 TV-TRK-030, detection b = (29867.5623 m, 0.5244334040 rad, 0.1006130815 rad) on fixture F-GATE one
  // second after its posterior: d2_c = 19.17126790323 (outside the combined gate at gamma_3 = 16), d2_CV =
  // 29.67565154319, d2_CT = 2.842164643094, COMMON-MAX statistic 2.81445721715 with deciding mode CT, and mode
  // probabilities (0.0002962349699, 0.999703765) after the update (the table values of the specification). The track
  // of the manager is given the F-GATE model and posterior; the rows are the ones track management emits for the look.
  for (const GateForm form : {GateForm::MODE_UNION, GateForm::COMMON_MAX, GateForm::COMBINED}) {
    INFO("gate form " << static_cast<int>(form));
    Rig r;
    r.cfg.gate_form = form;
    const TrackId a = r.confirmed(kT1, 1000000, 0);
    constexpr Time kStart = 5000000;
    {
      Track& c = tt::track_state(r.impl.manager(), a);
      REQUIRE(c.model.site != nullptr);
      c.model = tt::fgate_model(*c.model.site);
      c.imm = tt::fgate_state();
      c.imm.t_post = kStart + 300 - 1000000;
    }
    const LookExec L = r.exec(a, plugin::JobKind::TRACK, kStart);
    REQUIRE(L.ts_us == r.impl.manager().track(a)->imm.t_post + 1000000);
    core::Detection d = r.det(kT1, L.ts_us, 10, 61.5);
    d.range_m = 29867.5623;
    d.b_rad = 0.5244334040;
    d.e_rad = 0.1006130815;
    d.sigma_r_m = std::sqrt(675.0);
    d.sigma_b_rad = 0.15e-3;
    d.sigma_e_rad = 0.15e-3;
    d.rho_be = 0.0;
    const std::size_t n_rows = r.bus.update_rows.size();
    r.run(L, {d});
    const RowRef l = r.looks(L.job, a);
    if (form == GateForm::COMBINED) {
      CHECK(!l.b(lk::detected));
      CHECK(r.bus.update_rows.size() == n_rows);
      CHECK(r.dets(d.id).s(dt::assoc) == "NONE");
      continue;
    }
    CHECK(l.b(lk::detected));
    CHECK(near(l.f(lk::nis), 19.17126790323, 1e-9));
    CHECK(l.u(lk::det_id) == d.id);
    REQUIRE(r.bus.update_rows.size() == n_rows + 1);
    const UpdateRow& row = r.bus.update_rows.back();
    CHECK(row.det_id == d.id);
    REQUIRE(std::holds_alternative<double>(row.f1));
    CHECK(near(std::get<double>(row.f1), 19.17126790323, 1e-9));
    CHECK(std::get<double>(row.f1) > 16.0);
    REQUIRE(std::holds_alternative<double>(row.f2));
    CHECK(near(std::get<double>(row.f2), form == GateForm::MODE_UNION ? 2.842164643094 : 2.81445721715, 1e-9));
    CHECK(std::holds_alternative<std::monostate>(row.f3));
    REQUIRE(std::holds_alternative<std::string>(row.tag));
    CHECK(std::get<std::string>(row.tag) == "CT");
    const RowRef u = r.updates(a, d.id);
    CHECK(near(u.f(up::nis), 19.17126790323, 1e-9));
    CHECK(std::fabs(u.f(up::innov_r_m) - (-0.02053905082)) <= 1e-9);
    CHECK(std::fabs(u.f(up::innov_b_rad) - 1.155557041e-3) <= 1e-12);
    CHECK(std::fabs(u.f(up::mu_0) - 0.0002962349699) <= 1e-9);
    CHECK(std::fabs(u.f(up::mu_1) - 0.999703765) <= 1e-9);
    CHECK(r.dets(d.id).s(dt::assoc) == "OWN");
  }
}
