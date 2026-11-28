// SPDX-License-Identifier: MIT
// tests/unit/app/app_test_util.cpp: see app_test_util.hpp.
#include "unit/app/app_test_util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <variant>

#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "app/run_context.hpp"
#include "app/run_observer.hpp"
#include "app/run_probe.hpp"
#include "app/shared_data.hpp"
#include "control/rrm/pointing.hpp"
#include "core/hash/sha256.hpp"
#include "support/temporary_directory.hpp"
#include "core/records/log_columns.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"

namespace apptest {

namespace {

namespace rec = sim::core::records;
namespace fid = sim::core::file_id;
using sim::core::Cell;

std::optional<std::int64_t> cell_int(const Cell& c) {
  if (const auto* v = std::get_if<std::int64_t>(&c)) return *v;
  if (const auto* v = std::get_if<std::uint64_t>(&c)) return static_cast<std::int64_t>(*v);
  if (const auto* v = std::get_if<bool>(&c)) return *v ? 1 : 0;
  return std::nullopt;
}
std::optional<double> cell_real(const Cell& c) {
  if (const auto* v = std::get_if<double>(&c)) return *v;
  return std::nullopt;
}
std::optional<bool> cell_bool(const Cell& c) {
  if (const auto* v = std::get_if<bool>(&c)) return *v;
  return std::nullopt;
}
std::string cell_text(const Cell& c) {
  if (const auto* v = std::get_if<std::string_view>(&c)) return std::string(*v);
  return std::string();
}

template <class Col>
const Cell& at(const sim::core::RowView& row, Col col) {
  return row.cells[col.no - 1u];
}

bool same_bits(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

EventCopy copy_event(const sim::core::RowView& row) {
  namespace ev = rec::cols::events;
  EventCopy e;
  e.t_us = cell_int(at(row, ev::t_us)).value_or(-1);
  e.event = cell_text(at(row, ev::event));
  e.source = cell_text(at(row, ev::source));
  e.reason = cell_text(at(row, ev::reason));
  e.code = cell_text(at(row, ev::code));
  e.tag = cell_text(at(row, ev::tag));
  e.target = cell_int(at(row, ev::target_id));
  e.track = cell_int(at(row, ev::track_id));
  e.job = cell_int(at(row, ev::job_id));
  e.det = cell_int(at(row, ev::det_id));
  e.i1 = cell_int(at(row, ev::i1));
  e.i2 = cell_int(at(row, ev::i2));
  e.f1 = cell_real(at(row, ev::f1));
  e.f2 = cell_real(at(row, ev::f2));
  e.f3 = cell_real(at(row, ev::f3));
  return e;
}

DwellCopy copy_dwell(const sim::core::RowView& row) {
  namespace dw = rec::cols::dwells;
  DwellCopy d;
  d.start_us = cell_int(at(row, dw::start_us)).value_or(-1);
  d.look_start_us = cell_int(at(row, dw::look_start_us)).value_or(-1);
  d.idx = cell_int(at(row, dw::idx)).value_or(-1);
  d.k = cell_int(at(row, dw::k)).value_or(-1);
  d.job = cell_int(at(row, dw::job_id)).value_or(-1);
  d.n_rows = cell_int(at(row, dw::n_rows)).value_or(-1);
  d.row = cell_int(at(row, dw::row)).value_or(-1);
  d.track = cell_int(at(row, dw::track_id));
  d.truth_target = cell_int(at(row, dw::truth_target_id));
  d.truth_bin = cell_int(at(row, dw::truth_bin));
  d.truth_det = cell_int(at(row, dw::truth_det_id));
  d.task_kind = cell_text(at(row, dw::task_kind));
  d.combine = cell_text(at(row, dw::combine));
  d.b_hat_rad = cell_real(at(row, dw::b_hat_rad)).value_or(0.0);
  d.e_hat_rad = cell_real(at(row, dw::e_hat_rad)).value_or(0.0);
  d.r_hat_m = cell_real(at(row, dw::r_hat_m)).value_or(0.0);
  d.gate_half_m = cell_real(at(row, dw::gate_half_m)).value_or(0.0);
  d.threshold_lin = cell_real(at(row, dw::threshold_lin)).value_or(0.0);
  d.truth_bound = cell_bool(at(row, dw::truth_bound));
  d.truth_in_gate = cell_bool(at(row, dw::truth_in_gate));
  d.truth_bin_det = cell_bool(at(row, dw::truth_bin_det));
  d.truth_range_m = cell_real(at(row, dw::truth_range_m));
  d.truth_b_rad = cell_real(at(row, dw::truth_b_rad));
  d.truth_e_rad = cell_real(at(row, dw::truth_e_rad));
  d.pointing_loss_db = cell_real(at(row, dw::truth_pointing_loss_db));
  d.scan_gain_db = cell_real(at(row, dw::truth_scan_gain_db));
  d.obs_snr_lin = cell_real(at(row, dw::truth_obs_snr_lin));
  return d;
}

TruthCopy copy_truth(const sim::core::RowView& row) {
  namespace tr = rec::cols::truth;
  TruthCopy t;
  t.t_us = cell_int(at(row, tr::t_us)).value_or(-1);
  t.target = cell_int(at(row, tr::target_id)).value_or(-1);
  t.p[0] = cell_real(at(row, tr::p_e_m)).value_or(0.0);
  t.p[1] = cell_real(at(row, tr::p_n_m)).value_or(0.0);
  t.p[2] = cell_real(at(row, tr::p_u_m)).value_or(0.0);
  t.v[0] = cell_real(at(row, tr::v_e_mps)).value_or(0.0);
  t.v[1] = cell_real(at(row, tr::v_n_mps)).value_or(0.0);
  t.v[2] = cell_real(at(row, tr::v_u_mps)).value_or(0.0);
  t.a[0] = cell_real(at(row, tr::a_e_mps2)).value_or(0.0);
  t.a[1] = cell_real(at(row, tr::a_n_mps2)).value_or(0.0);
  t.a[2] = cell_real(at(row, tr::a_u_mps2)).value_or(0.0);
  t.range_m = cell_real(at(row, tr::range_m)).value_or(0.0);
  t.b_rad = cell_real(at(row, tr::b_rad)).value_or(0.0);
  t.e_rad = cell_real(at(row, tr::e_rad)).value_or(0.0);
  t.in_cov = cell_bool(at(row, tr::in_cov)).value_or(false);
  return t;
}

// The observer of a test run: tap, step observer and context probe in one object.
class Probe final : public sim::app::IRunObserver, public sim::app::detail::IRunProbe, public sim::core::IRecordSink {
 public:
  Probe(RunOut& out, const Case& c) : out_(out), stop_at_us_(c.stop_at_us), case_(c) {}

  // ---- core::IRecordSink (the GUI tap position: complete rows and warnings before the level filters) ----
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override {}
  void row(sim::core::FileId f, const sim::core::RowView& row) override {
    ++out_.rows.at(f);
    if (f == fid::kEvents) out_.events.push_back(copy_event(row));
    else if (f == fid::kDwells) out_.dwells.push_back(copy_dwell(row));
    else if (f == fid::kTruth) out_.truth.push_back(copy_truth(row));
  }
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override {}
  void row_close(sim::core::FileId, const sim::core::RowKey&) override {}
  void warn(std::string_view w_class, Time, const sim::core::RowView& row) override {
    ++out_.warnings[std::string(w_class)];
    out_.events.push_back(copy_event(row));
  }

  // ---- app::IRunObserver ----
  void on_run_start(const sim::app::RunStatic& s) override {
    out_.run_static = s;
    if (case_.on_run_start) case_.on_run_start();
  }
  void on_run_ending(sim::log::RunStatus status, const sim::core::EngineReadView&) override {
    ++out_.run_ending_calls;
    out_.run_ending_status = status;
  }
  void on_run_end(const sim::app::RunEnd& end) override {
    ++out_.run_end_calls;
    out_.run_end = end;
  }
  sim::core::Control before_instant(Time t_next, const sim::core::EngineReadView&) override {
    return case_.before_instant ? case_.before_instant(t_next) : sim::core::Control::CONTINUE;
  }
  sim::core::Control at_step(sim::core::StepKind kind, Time t, std::int64_t step,
                             const sim::core::EngineReadView& view) override {
    if (case_.at_step && case_.at_step(kind, t, step, view) == sim::core::Control::STOP_USER)
      return sim::core::Control::STOP_USER;
    ++out_.steps;
    out_.max_live_tracks = std::max<std::int64_t>(out_.max_live_tracks, static_cast<std::int64_t>(view.tracks().size()));
    if (kind == sim::core::StepKind::DISPATCH && rc_ != nullptr) look_started(t);
    if (kind == sim::core::StepKind::QUEUE_ITEM && !out_.looks.empty() &&
        view.last_queue_item_kind() == static_cast<std::uint16_t>(sim::core::EventKind::LOOK_END)) {
      // One beam: the look that ends is the last one started. Its track's posterior after the update of this look.
      LookProbe& p = out_.looks.back();
      if (const sim::TrackView* tv = p.track != 0 ? view.track(p.track) : nullptr) {
        const double e = tv->x_upd.v[0];
        const double n = tv->x_upd.v[1];
        const double u = tv->x_upd.v[2];
        p.range_after_m = std::sqrt(e * e + n * n + u * u);
      }
    }
    if (kind == sim::core::StepKind::QUEUE_ITEM && rc_ != nullptr &&
        view.last_queue_item_kind() == static_cast<std::uint16_t>(sim::core::EventKind::EVAL_TICK)) {
      // Once per grid time (a GUI frame reads the view no more often): every listed track has a view, and its
      // `pending` is the unstarted TRACK job of the track in the host job table (CH07 7.13.1, CH08 J2).
      for (const sim::TrackId id : view.tracks()) {
        const sim::TrackView* tv = view.track(id);
        if (tv == nullptr) {
          ++out_.view_tracks_missing;
          continue;
        }
        const sim::plugin::JobView* job = nullptr;
        for (const sim::plugin::JobView& j : view.host_jobs()) {
          const bool unstarted = j.state == sim::plugin::JobState::PENDING || j.state == sim::plugin::JobState::RELEASED;
          if (j.track == id && j.kind == sim::plugin::JobKind::TRACK && unstarted) {
            job = &j;
            break;
          }
        }
        ++out_.view_pending_checked;
        if (job != nullptr) ++out_.view_pending_with_job;
        const bool same = job == nullptr ? !tv->pending.has_value()
                                         : (tv->pending.has_value() && tv->pending->release_us == job->release_us &&
                                            tv->pending->deadline_us == job->deadline_us && tv->pending->k == job->k);
        if (!same) ++out_.view_pending_wrong;
      }
      check_truth_rows(t);
    }
    if (stop_at_us_ && t >= *stop_at_us_) return sim::core::Control::STOP_USER;
    return sim::core::Control::CONTINUE;
  }
  sim::core::IRecordSink* tap() override { return this; }

  // ---- app::detail::IRunProbe ----
  void context_ready(const sim::app::RunContext& rc) override { rc_ = &rc; }
  void context_gone() override {
    out_.control_calls_in_truth_items = rc_->control_calls_in_truth_items();
    if (case_.before_context_gone) case_.before_context_gone(*rc_);
    rc_ = nullptr;
  }

 private:
  // TST-SYS-004 (a): right after the dispatch that started a track look, predict_state(TrackId, t_s) again through
  // MDL-RRM-POINTING-v1:LOOK-START (EQ-08-008, EQ-08-011) against every DwellCommand of the look.
  void look_started(Time t) {
    const sim::control::StartedLook* look = rc_->resource_manager().started_look();
    if (look == nullptr || look->exec.t0_us != t) return;
    if (!out_.looks.empty() && out_.looks.back().job == look->exec.job) return;
    LookProbe p;
    p.job = look->exec.job;
    p.track = look->exec.track;
    p.kind = std::string(sim::control::rrm::kind_token(look->exec.kind));
    p.t0_us = look->exec.t0_us;
    p.ts_us = look->exec.ts_us;
    p.k = look->exec.k;
    if (look->exec.track != 0 && !look->cmd.empty()) {
      const sim::PredictResult pr = rc_->track_management().predict_state(look->exec.track, look->exec.ts_us);
      const sim::control::rrm::PointingResult a = sim::control::rrm::point_at(rc_->units().rrm.geo, pr.x_pred);
      p.pointing_recomputed = true;
      p.pointing_bit_equal = pr.status == sim::PlanStatus::OK;
      for (const sim::core::DwellCommand& c : look->cmd) {
        p.pointing_bit_equal = p.pointing_bit_equal && same_bits(c.b_hat_rad, a.aim.b_hat_rad) &&
                               same_bits(c.e_hat_rad, a.aim.e_hat_rad) && same_bits(c.r_hat_m, a.aim.r_hat_m) &&
                               same_bits(c.rdot_hat_mps, a.aim.rdot_hat_mps);
      }
    }
    out_.looks.push_back(std::move(p));
  }

  // CH12 REQ-LOG-014: the truth.csv rows of this grid time against ITargetSim::query_enu, bit for bit.
  void check_truth_rows(Time t) {
    for (std::size_t i = out_.truth.size(); i-- > 0 && out_.truth[i].t_us == t;) {
      const TruthCopy& row = out_.truth[i];
      const sim::world::TruthStateEnu s = rc_->targets().query_enu(static_cast<sim::world::TargetId>(row.target), t);
      bool equal = s.alive;
      for (std::size_t a = 0; a < 3; ++a) {
        equal = equal && same_bits(row.p[a], s.p_enu_m.v[a]) && same_bits(row.v[a], s.v_enu_mps.v[a]) &&
                same_bits(row.a[a], s.a_enu_mps2.v[a]);
      }
      ++out_.truth_rows_checked;
      if (equal) ++out_.truth_rows_equal;
    }
  }

  RunOut& out_;
  std::optional<Time> stop_at_us_;
  const Case& case_;
  const sim::app::RunContext* rc_ = nullptr;
};

// build.exe_sha256 as the entry point computes it (CH02 Algorithm 2.4): SHA-256 of the running executable file.
const std::string& exe_sha256() {
  static const std::string kHash = sim::hash::to_hex(sim::hash::sha256(read_text(sim::platform::executable_path())));
  return kHash;
}

const sim::serial::Value* member(const sim::serial::Value& v, std::string_view a, std::string_view b = {},
                                 std::string_view c = {}) {
  const sim::serial::Value* x = v.find(a);
  if (x != nullptr && !b.empty()) x = x->find(b);
  if (x != nullptr && !c.empty()) x = x->find(c);
  return x;
}

}  // namespace

const sim::core::config::Schema& schema() {
  static const sim::core::config::Schema s = [] {
    std::string err;
    auto x = sim::core::config::Schema::load_embedded(&err);
    INFO(err);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return s;
}

const sim::core::registry::Registry& embedded_registry() {
  static const sim::core::registry::Registry r = [] {
    sim::core::registry::LoadError err;
    auto x = sim::core::registry::load_embedded_registry(&err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

sim::app::SharedData shared_data() {
  sim::app::SharedData shared(schema(), embedded_registry(), sim::app::registration_table(), repo_root(),
                              "1.0.0");
  shared.exe_sha256 = exe_sha256();
  return shared;
}

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }
fs::path out_root() {
  static const test_support::TemporaryDirectory output{fs::path(PILOT_APP_OUT_DIR_U8)};
  return output.path();
}

std::string read_text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in.good()) return std::string();
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> read_lines(const fs::path& p) {
  std::vector<std::string> out;
  const std::string text = read_text(p);
  std::size_t from = 0;
  while (from < text.size()) {
    const std::size_t nl = text.find('\n', from);
    if (nl == std::string::npos) {
      out.push_back(text.substr(from));
      break;
    }
    out.push_back(text.substr(from, nl - from));
    from = nl + 1;
  }
  return out;
}

std::size_t RunOut::count(std::string_view event) const {
  return static_cast<std::size_t>(
      std::count_if(events.begin(), events.end(), [&](const EventCopy& e) { return e.event == event; }));
}

const EventCopy* RunOut::first(std::string_view event) const {
  for (const EventCopy& e : events)
    if (e.event == event) return &e;
  return nullptr;
}

std::string RunOut::status() const {
  const sim::serial::Value* v = member(manifest, "run", "status");
  return v != nullptr && v->is_string() ? v->as_string() : std::string();
}

std::string RunOut::stop_text() const {
  const sim::serial::Value* stop = member(manifest, "run", "stop");
  if (stop == nullptr || !stop->is_object()) return std::string();
  const auto text = [&](std::string_view name) {
    const sim::serial::Value* v = stop->find(name);
    return v != nullptr && v->is_string() ? v->as_string() : std::string("-");
  };
  return text("rule") + " t_us=" + text("t_us") + " " + text("message");
}

std::int64_t RunOut::stream_records(std::string_view stream) const {
  const sim::serial::Value* s = member(manifest, "results", "streams", stream);
  const sim::serial::Value* v = s != nullptr ? s->find("records") : nullptr;
  return v != nullptr && v->is_int() ? v->as_int() : -1;
}

std::string RunOut::stream_digest(std::string_view stream) const {
  const sim::serial::Value* s = member(manifest, "results", "streams", stream);
  const sim::serial::Value* v = s != nullptr ? s->find("digest") : nullptr;
  return v != nullptr && v->is_string() ? v->as_string() : std::string();
}

std::string RunOut::result_hash() const {
  const sim::serial::Value* v = member(manifest, "results", "result_hash");
  return v != nullptr && v->is_string() ? v->as_string() : std::string();
}

RunOut run(const Case& c) {
  RunOut out;
  const fs::path root = out_root() / fs::path(c.tag);
  if (!c.keep_out) {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  sim::app::SharedData shared = shared_data();
  shared.cell = c.cell;
  sim::app::RunSpec spec{};
  spec.mode = c.cell_ref ? sim::app::RunMode::CAMPAIGN : sim::app::RunMode::RUN;
  spec.scenario_file = c.scenario_file ? *c.scenario_file : repo_root() / "scenarios" / fs::path(c.scenario + ".toml");
  spec.cell = c.cell_ref;
  spec.set_list = c.set_list;
  spec.master_seed = c.seed;
  spec.run_index = c.run_index;
  spec.out_root = root;
  spec.overwrite = c.overwrite;
  spec.allow_unknown_keys = false;
  spec.threads = c.threads;
  Probe probe(out, c);
  const auto t0 = std::chrono::steady_clock::now();
  if (c.mxcsr_on_entry) sim::platform::restore_mxcsr(*c.mxcsr_on_entry);
  out.result = c.observe ? sim::app::detail::run_one_probed(spec, shared, &probe, &probe)
                         : sim::app::run_one(spec, shared, nullptr);
  out.mxcsr_after = sim::platform::read_mxcsr();
  out.wall_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  out.run_id = out.result.run_id;
  if (!out.run_id.empty()) {
    out.run_dir = root / fs::path(out.run_id);
    out.done = read_text(out.run_dir / "DONE");
    const std::string manifest = read_text(out.run_dir / "manifest.json");
    if (!manifest.empty()) {
      sim::serial::JsonParseResult parsed = sim::serial::parse_json(manifest);
      if (parsed.ok) out.manifest = std::move(parsed.value);
    }
  }
  return out;
}

int Csv::col(std::string_view name) const {
  for (std::size_t i = 0; i < header.size(); ++i)
    if (header[i] == name) return static_cast<int>(i);
  return -1;
}

const std::string& Csv::at(std::size_t row, std::string_view name) const {
  static const std::string kEmpty;
  const int c = col(name);
  if (c < 0 || row >= rows.size() || static_cast<std::size_t>(c) >= rows[row].size()) return kEmpty;
  return rows[row][static_cast<std::size_t>(c)];
}

Csv read_csv(const fs::path& p) {
  Csv out;
  const auto split = [](const std::string& line) {
    std::vector<std::string> cells;
    std::size_t from = 0;
    while (true) {
      const std::size_t comma = line.find(',', from);
      if (comma == std::string::npos) {
        cells.push_back(line.substr(from));
        break;
      }
      cells.push_back(line.substr(from, comma - from));
      from = comma + 1;
    }
    return cells;
  };
  const std::vector<std::string> lines = read_lines(p);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (i == 0) out.header = split(lines[i]);
    else out.rows.push_back(split(lines[i]));
  }
  return out;
}

std::optional<double> csv_real(const std::string& cell) {
  if (cell.empty()) return std::nullopt;
  double v = 0.0;
  const std::from_chars_result r = std::from_chars(cell.data(), cell.data() + cell.size(), v);
  if (r.ec != std::errc() || r.ptr != cell.data() + cell.size()) return std::nullopt;
  return v;
}

std::optional<std::int64_t> csv_int(const std::string& cell) {
  if (cell.empty()) return std::nullopt;
  std::int64_t v = 0;
  const std::from_chars_result r = std::from_chars(cell.data(), cell.data() + cell.size(), v);
  if (r.ec != std::errc() || r.ptr != cell.data() + cell.size()) return std::nullopt;
  return v;
}

std::optional<double> summary_value(const fs::path& run_dir, int e) {
  const Csv csv = read_csv(run_dir / "summary.csv");
  const std::string key = std::to_string(e);
  for (std::size_t i = 0; i < csv.rows.size(); ++i)
    if (csv.at(i, "e") == key && csv.at(i, "group") == "ALL") return csv_real(csv.at(i, "value"));
  return std::nullopt;
}

const RunOut& blair_t1() {
  static const RunOut kRun = run(Case{.scenario = "scn_blair_t1", .tag = "blair_t1_cached"});
  return kRun;
}

Time PeriodTable::period(double range_m) const {
  std::size_t j = 0;
  for (std::size_t i = 0; i < edges_m.size(); ++i)
    if (edges_m[i] <= range_m) j = i;
  return period_us.at(j);
}

const PeriodTable& table_blair6() {
  static const PeriodTable kTable{{0.0, 20000.0, 40000.0, 60000.0, 80000.0, 100000.0, 120000.0},
                                  {1000000, 1000000, 1000000, 980000, 910000, 730000, 530000}};
  return kTable;
}

EdfLooks edf_track_looks(const PeriodTable& table, Time s0, Time t_end, const std::function<double(Time)>& range_at) {
  EdfLooks out;
  Time before = s0;   // s_{q-1}; s_0 for the first two TRACK looks
  Time at = s0;       // s_q
  for (;;) {
    const Time next = at + table.period(range_at(before));
    if (next >= t_end) {
      out.next_release = next;
      return out;
    }
    out.starts.push_back(next);
    before = at;
    at = next;
  }
}

namespace {

std::function<double(Time)> range_lookup(std::map<Time, double> ranges, std::string what) {
  return [ranges = std::move(ranges), what = std::move(what)](Time s) {
    const auto it = ranges.find(s);
    if (it == ranges.end()) throw std::runtime_error("no " + what + " the look at " + std::to_string(s));
    return it->second;
  };
}

}  // namespace

std::function<double(Time)> posterior_range(const RunOut& r) {
  std::map<Time, double> ranges;
  for (const LookProbe& p : r.looks)
    if (p.range_after_m) ranges.emplace(p.t0_us, *p.range_after_m);
  return range_lookup(std::move(ranges), "posterior range after");
}

std::function<double(Time)> dwell_truth_range(const RunOut& r) {
  std::map<Time, double> ranges;
  for (const DwellCopy& d : r.dwells)
    if (d.truth_range_m) ranges.emplace(d.look_start_us, *d.truth_range_m);
  return range_lookup(std::move(ranges), "dwell with a truth range for");
}

}  // namespace apptest
