// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/engine_test_util.cpp: see engine_test_util.hpp.
#include "unit/gui_engine/engine_test_util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <limits>
#include <thread>

#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "core/config/resolve.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "unit/app/app_test_util.hpp"

namespace gtest {

namespace rec = sim::core::records;
namespace gui = sim::gui;

Row::Row(sim::core::FileId f) : id_(f) {
  const rec::FileSchema* s = rec::log_schema(f);
  REQUIRE(s != nullptr);
  file_ = s->file;
  cells_.resize(s->columns.size());
}

void JumpClock::wait_pacing_until_us(std::condition_variable&, std::unique_lock<std::mutex>&, std::int64_t w_us) {
  std::int64_t w = w_.load(std::memory_order_acquire);
  while (w < w_us && !w_.compare_exchange_weak(w, w_us, std::memory_order_acq_rel)) {
  }
}

void JumpClock::wait_real_for_us(std::condition_variable& cv, std::unique_lock<std::mutex>& lock, std::int64_t d_us) {
  if (on_wait) {
    lock.unlock();
    on_wait();
    lock.lock();
  } else {
    cv.wait_for(lock, std::chrono::microseconds(std::min<std::int64_t>(d_us, 2000)));   // wakes on a command
  }
  w_.fetch_add(d_us, std::memory_order_acq_rel);
}

std::optional<sim::world::TargetId> FakeEval::bound_target(sim::TrackId id) const {
  for (const auto& [t, e] : tracks)
    if (t == id && e.target != sim::world::kNoTarget) return e.target;
  return std::nullopt;
}

sim::eval::TrackEval FakeEval::track_eval(sim::TrackId id) const {
  for (const auto& [t, e] : tracks)
    if (t == id) return e;
  return sim::eval::TrackEval{sim::world::kNoTarget, false, -1, false};
}

sim::eval::TargetEval FakeEval::target_eval(sim::world::TargetId id) const {
  for (const auto& [t, e] : targets)
    if (t == id) return e;
  return sim::eval::TargetEval{sim::eval::TargetEvalState::PRE, rec::Cause::NONE, -1};
}

const sim::TrackView* FakeView::track(sim::TrackId id) const {
  for (std::size_t i = 0; i < ids.size(); ++i)
    if (ids[i] == id) return &views[i];
  return nullptr;
}

std::uint8_t FakeView::init_phase(sim::TrackId id) const {
  for (std::size_t i = 0; i < ids.size(); ++i)
    if (ids[i] == id) return phases[i];
  return 0;
}

sim::plugin::JobView job_view(sim::JobId id, sim::plugin::JobKind kind, sim::TrackId track, sim::plugin::JobState state,
                              Time release, Time deadline, int k) {
  sim::plugin::JobView j{};
  j.id = id;
  j.kind = kind;
  j.track = track;
  j.state = state;
  j.mode = sim::plugin::ReleaseMode::PERIODIC;
  j.request_us = release - 1000;
  j.release_req_us = release;
  j.release_us = release;
  j.deadline_us = deadline;
  j.expiry_us = sim::plugin::kNoTime;
  j.latest_start_us = sim::plugin::kNoTime;
  j.period_us = 1'000'000;
  j.fixed_start_us = sim::plugin::kNoTime;
  j.start_us = sim::plugin::kNoTime;
  j.end_us = sim::plugin::kNoTime;
  j.k = static_cast<std::int8_t>(k);
  j.waveform = 8;
  j.exec_us = 1000 * k;
  j.clamped = false;
  j.weight = 1.0;
  j.search_cell = -1;
  j.version = 1;
  return j;
}

sim::TrackView track_view(sim::TrackId id, sim::TrackStatus status, const char* cls) {
  sim::TrackView v{};
  v.id = id;
  v.status = status;
  v.t_created_us = 100'000;
  v.t_confirmed_us = status == sim::TrackStatus::CONFIRMED ? 300'000 : -1;
  v.p_exist = 0.875;
  v.pd_hat = 0.5;
  v.consecutive_misses = 1;
  v.n_looks = 7;
  v.n_hits = 6;
  v.n_opp = 2;
  v.t_last_look_us = 900'000;
  v.t_last_update_us = 901'000;
  for (int i = 0; i < 6; ++i) {
    v.x_upd.v[i] = 1000.0 * (i + 1) + id;
    for (int j = 0; j < 6; ++j) v.p_upd.m[i][j] = 10.0 * i + j;
  }
  v.n_modes = 2;
  v.mu[0] = 0.75;
  v.mu[1] = 0.25;
  v.mu[2] = std::numeric_limits<double>::quiet_NaN();
  v.nis_last = 1.5;
  v.nis_dim = 3;
  v.waveform_decl = 8;
  v.k_decl = 2;
  v.pending = sim::PendingInfo{2'000'000, 3'000'000, 2, false};
  std::memcpy(v.cls.id.name, cls, std::min(std::strlen(cls), sizeof(v.cls.id.name) - 1));
  return v;
}

const sim::app::SharedData& shared_data() {
  static const sim::app::SharedData kEmbedded = [] {
    sim::app::SharedData s(apptest::schema(), apptest::embedded_registry(), sim::app::registration_table(),
                           apptest::repo_root(), "1.0.0");
    s.exe_sha256 = sim::hash::to_hex(sim::hash::sha256(apptest::read_text(sim::platform::executable_path())));
    return s;
  }();
  return kEmbedded;
}

fs::path test_out_root() { return apptest::out_root(); }

std::string config_hash_of(const std::string& scenario, std::int64_t master_seed, std::uint32_t run_index) {
  const sim::app::SharedData& sh = shared_data();
  sim::core::config::ResolveOptions opt;
  opt.deploy_root = sh.deploy_root();
  opt.master_seed = master_seed;
  opt.run_index = run_index;
  opt.plugins = sh.plugins();
  const sim::core::config::ResolveResult r = sim::core::config::resolve_config(
      sim::core::config::ScenarioInput{apptest::repo_root() / "scenarios" / fs::path(scenario + ".toml"), std::nullopt},
      opt, sh.schema(), sh.registry(), sim::core::config::DiskFileSource());
  REQUIRE(r.config.has_value());
  return r.config->config_hash;
}

std::string read_file(const fs::path& p) { return apptest::read_text(p); }

std::string json_text(const std::string& manifest, std::string_view a, std::string_view b, std::string_view c,
                      std::string_view d) {
  const sim::serial::JsonParseResult parsed = sim::serial::parse_json(manifest);
  if (!parsed.ok) return {};
  const sim::serial::Value* v = parsed.value.find(a);
  for (std::string_view k : {b, c, d}) {
    if (v == nullptr || k.empty()) break;
    v = v->find(k);
  }
  if (v == nullptr) return {};
  if (v->is_string()) return v->as_string();
  std::string out;
  if (!sim::serial::write_jcs(*v, out).ok()) return {};
  return out;
}

GuiRunOut run_gui(const GuiRunCase& c) {
  GuiRunOut out;
  const fs::path root = test_out_root() / fs::path(c.tag);
  if (!c.keep_out) {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  const sim::app::SharedData& sh = shared_data();
  sim::app::RunLauncher launcher(sh, sim::app::RunLauncherOptions{apptest::repo_root(), true});
  gui::StartRequest req;
  const fs::path scenario = apptest::repo_root() / "scenarios" / fs::path(c.scenario + ".toml");
  const std::u8string s8 = scenario.u8string();
  req.scenario_file.assign(s8.begin(), s8.end());
  req.master_seed = c.master_seed;
  req.run_index = c.run_index;
  const std::u8string r8 = root.u8string();
  req.out_root.assign(r8.begin(), r8.end());
  req.overwrite = c.overwrite;
  req.speed_pm = c.speed_pm;
  req.gui = c.gui;
  req.config_hash = c.config_hash.empty() ? config_hash_of(c.scenario, c.master_seed, c.run_index) : c.config_hash;

  gui::SteadyWallClock steady;
  gui::IWallClock& clock = c.clock != nullptr ? *c.clock : steady;
  gui::EngineSession session(clock);
  session.start(c.run_fn ? c.run_fn : launcher.make_run(req), c.gui, true);
  const auto hold_end = std::chrono::steady_clock::now() + std::chrono::minutes(4);
  while (c.render_hold_until && !c.render_hold_until() && std::chrono::steady_clock::now() < hold_end) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  // The render thread: 13.3b.10 frame order, events applied to a state machine that is in STARTING.
  gui::GuiFsm fsm;
  gui::EventAttrs a;
  a.s0_ok = a.valid = a.saved = a.hashes_match = true;
  fsm.apply(gui::GuiEvent::OPEN_SCENARIO, a);
  fsm.apply(gui::GuiEvent::VALIDATION_DONE, a);
  fsm.apply(gui::GuiEvent::START, a);
  bool calling = static_cast<bool>(c.on_frame);
  std::uint64_t last_seq = 0;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(4);
  for (;;) {
    REQUIRE(std::chrono::steady_clock::now() < deadline);
    std::vector<gui::SystemEvent> ev;
    const bool done = session.poll_snapshot(ev);
    for (const gui::SystemEvent& e : ev) {
      out.events.push_back(e.event);
      fsm.apply(e.event, e.attrs);
    }
    if (const gui::Snapshot* sn = session.snapshot(); sn != nullptr && sn->head.seq != last_seq) {
      last_seq = sn->head.seq;
      const std::string e = gui::check_snapshot(*sn);
      if (!e.empty()) out.snapshot_errors.push_back(e);
    }
    if (calling) calling = c.on_frame(session, session.snapshot());
    if (done) {
      ev.clear();
      session.poll_done(fsm.state(), ev);
      for (const gui::SystemEvent& e : ev) {
        out.events.push_back(e.event);
        fsm.apply(e.event, e.attrs);
      }
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  out.state = fsm.state();
  REQUIRE(session.outcome() != nullptr);
  out.outcome = *session.outcome();
  out.snapshots = session.consumed();
  out.checksum_errors = session.checksum_errors();
  out.seq_decreases = session.seq_decreases();
  out.stores = session.stores();
  if (const gui::Snapshot* sn = session.snapshot()) {
    out.last = *sn;
    if (sn->head.run_static != nullptr) out.run_static = std::make_shared<const gui::RunStatic>(*sn->head.run_static);
    out.last->head.run_static = out.run_static.get();
    out.stores_ok = true;
    for (std::size_t q = 0; q < gui::kRingCount; ++q) {
      out.stores_ok = out.stores_ok && sn->ring_head[q] == out.stores.rings[q].received() + out.stores.rings[q].missed();
    }
  }
  if (!out.outcome.run_folder.empty()) {
    out.run_dir = fs::path(std::u8string(out.outcome.run_folder.begin(), out.outcome.run_folder.end()));
    out.manifest_text = read_file(out.run_dir / "manifest.json");
  }
  return out;
}

}  // namespace gtest
