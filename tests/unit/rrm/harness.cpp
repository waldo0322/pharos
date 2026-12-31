// SPDX-License-Identifier: MIT
// Test harness of the unit "rrm" (see harness.hpp) and the test plugins.
#include "harness.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

#include "control/rrm/api_adapters.hpp"
#include "core/errors.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/records/row_builder.hpp"
#include "core/rng/key.hpp"
#include "core/rng/plugin_key.hpp"

extern const sim::plugin::detail::Registration sim_reg_edf;   // src/plugins/edf/edf.cpp (sim_plugin_edf)

namespace rrmtest {

using sim::EndReason;
using sim::core::EventKind;
using sim::core::make_item;

namespace {

thread_local Harness* g_h = nullptr;   // test only: the test plugins reach their script and the trace through it

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

const TrackSpec* spec_of(TrackId id) {
  for (const TrackSpec& t : g_h->spec().tracks)
    if (t.id == id) return &t;
  return nullptr;
}

// ---------------------------------------------------------------------------------------------- test plugins

class TL1 final : public pl::IPlugin, public pl::IRevisitPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{1, 0};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return 0; }
  TL1() : decisions_(g_h->spec().script.l1_decisions), counters_(g_h->spec().script.l1_counters) {
    meta_ = pl::PluginMeta{.alg_id = "ALG-EXT-TL1-v1", .variant = "STANDARD", .short_name = "TL1",
                           .layers = static_cast<pl::LayerMask>(pl::Layer::L1), .api_required = kApiRequired,
                           .l2_mode = pl::L2Mode::KEY, .requires_may_change = 0, .decision_kinds = decisions_,
                           .counters = counters_, .params = {}, .citations = {}, .uses_rng = false,
                           .reads_class_meta = false, .admission_release_rule = ""};
  }
  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext& ctx, const pl::ParamSet& ps) override {
    const PluginScript& s = g_h->spec().script;
    if (s.l1_init) s.l1_init(ctx);
    if (s.l1_init_params) s.l1_init_params(ps);
    if (!s.l1_variant_after_init.empty()) meta_.variant = s.l1_variant_after_init;
  }
  pl::IRevisitPolicy* l1() override { return this; }
  void finalize(pl::FinalizeContext& ctx) override {
    if (g_h->spec().script.l1_finalize) g_h->spec().script.l1_finalize(ctx);
  }
  void on_track_confirmed(pl::L1Context& ctx, const sim::TrackView& v) override {
    g_h->call("L1 on_track_confirmed", v.id);
    if (g_h->spec().script.l1_confirmed) g_h->spec().script.l1_confirmed(ctx, v);
    else harness_l1_request(ctx, v.id);
  }
  void on_look_complete(pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& j) override {
    g_h->call("L1 on_look_complete", o.track_id);
    if (g_h->spec().script.l1_complete) g_h->spec().script.l1_complete(ctx, o, j);
    else if (!o.deleted) harness_l1_request(ctx, o.track_id);
  }
  void on_job_discarded(pl::L1Context& ctx, const pl::JobView& j) override {
    g_h->call("L1 on_job_discarded", j.track);
    if (g_h->spec().script.l1_discarded) g_h->spec().script.l1_discarded(ctx, j);
    else harness_l1_request(ctx, j.track);
  }
  void on_track_deleted(pl::L1Context&, TrackId id, EndReason) override { g_h->call("L1 on_track_deleted", id); }
  void on_timer(pl::L1Context& ctx, std::uint64_t tag) override {
    g_h->call("L1 on_timer", 0);
    if (g_h->spec().script.l1_timer) g_h->spec().script.l1_timer(ctx, tag);
  }

 private:
  std::vector<pl::DecisionKindDecl> decisions_;
  std::vector<pl::CounterDecl> counters_;
  pl::PluginMeta meta_{};
};

template <pl::L2Mode Mode>
class TL2 final : public pl::IPlugin, public pl::IDispatchPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{1, 0};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return 0; }
  TL2() {
    meta_ = pl::PluginMeta{.alg_id = Mode == pl::L2Mode::KEY ? "ALG-EXT-TL2-v1" : "ALG-EXT-TL2S-v1",
                           .variant = "STANDARD", .short_name = Mode == pl::L2Mode::KEY ? "TL2" : "TL2S",
                           .layers = static_cast<pl::LayerMask>(pl::Layer::L2), .api_required = kApiRequired,
                           .l2_mode = Mode, .requires_may_change = 0, .decision_kinds = {}, .counters = {},
                           .params = {}, .citations = {}, .uses_rng = false, .reads_class_meta = false,
                           .admission_release_rule = ""};
  }
  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext& ctx, const pl::ParamSet&) override {
    if (g_h->spec().script.l2_init) g_h->spec().script.l2_init(ctx);
  }
  pl::IDispatchPolicy* l2() override { return this; }
  pl::DispatchKey key(const pl::ReadContext& ctx, const pl::JobView& j, Time now) const override {
    g_h->call("L2 key", j.track);
    if (g_h->spec().script.l2_key) return g_h->spec().script.l2_key(ctx, j, now);
    return {};
  }
  std::optional<JobId> select_next(pl::L2SelectContext& ctx, std::span<const pl::JobView> e, Time now) override {
    g_h->call("L2 select_next", 0);
    if (g_h->spec().script.l2_select) return g_h->spec().script.l2_select(ctx, e, now);
    return pl::IDispatchPolicy::select_next(ctx, e, now);
  }
  void on_beam_idle(pl::L2Context& ctx, Time now) override {
    g_h->call("L2 on_beam_idle", 0);
    if (g_h->spec().script.l2_idle) g_h->spec().script.l2_idle(ctx, now);
  }
  void on_frame(pl::L2Context&, std::uint64_t frame) override {
    g_h->call("L2 on_frame", static_cast<TrackId>(frame));
  }
  void on_timer(pl::L2Context& ctx, std::uint64_t tag) override {
    g_h->call("L2 on_timer", 0);
    if (g_h->spec().script.l2_timer) g_h->spec().script.l2_timer(ctx, tag);
  }
  void on_track_deleted(pl::L2Context&, TrackId id, EndReason) override { g_h->call("L2 on_track_deleted", id); }

 private:
  pl::PluginMeta meta_{};
};

class TL3 final : public pl::IPlugin, public pl::IAdmissionPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{1, 0};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return 0; }
  TL3() {
    meta_ = pl::PluginMeta{.alg_id = "ALG-EXT-TL3-v1", .variant = "STANDARD", .short_name = "TL3",
                           .layers = static_cast<pl::LayerMask>(pl::Layer::L3), .api_required = kApiRequired,
                           .l2_mode = pl::L2Mode::KEY, .requires_may_change = 0, .decision_kinds = {},
                           .counters = {}, .params = {}, .citations = {}, .uses_rng = false,
                           .reads_class_meta = false, .admission_release_rule = ""};
  }
  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext&, const pl::ParamSet&) override {}
  pl::IAdmissionPolicy* l3() override { return this; }
  void on_track_confirmed(pl::L3Context& ctx, const sim::TrackView& v) override {
    g_h->call("L3 on_track_confirmed", v.id);
    if (g_h->spec().script.l3_confirmed) g_h->spec().script.l3_confirmed(ctx, v);
  }
  void on_look_complete(pl::L3Context& ctx, const sim::LookOutcome& o, const pl::JobView& j) override {
    g_h->call("L3 on_look_complete", o.track_id);
    if (g_h->spec().script.l3_complete) g_h->spec().script.l3_complete(ctx, o, j);
  }
  void on_frame(pl::L3Context&, std::uint64_t frame) override {
    g_h->call("L3 on_frame", static_cast<TrackId>(frame));
  }
  void on_track_deleted(pl::L3Context&, TrackId id, EndReason) override { g_h->call("L3 on_track_deleted", id); }

 private:
  pl::PluginMeta meta_{};
};

// Policy-interface test plug-ins: ALG-EXT-TU-v1 (N = 1, script.pol) and ALG-EXT-TU2-v1 (N = 2, script.pol2).
template <int N>
class TU final : public pl::IPlugin, public pl::IPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{1, 0};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return 0; }
  TU() {
    const PolicyScript& s = script();
    meta_ = pl::PluginMeta{.alg_id = N == 1 ? "ALG-EXT-TU-v1" : "ALG-EXT-TU2-v1", .variant = "STANDARD",
                           .short_name = N == 1 ? "TU" : "TU2", .layers = s.layers, .api_required = kApiRequired,
                           .l2_mode = s.l2_mode, .requires_may_change = 0, .decision_kinds = {}, .counters = {},
                           .params = {}, .citations = {}, .uses_rng = false, .reads_class_meta = false,
                           .admission_release_rule = "", .events = s.events};
  }
  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext& ctx, const pl::ParamSet&) override {
    if (script().init) script().init(ctx);
  }
  pl::IPolicy* policy() override { return this; }
  void on_track_confirmed(pl::PolicyContext& ctx, const sim::TrackView& v) override {
    g_h->call(tag("on_track_confirmed"), v.id);
    if (script().confirmed) script().confirmed(ctx, v);
  }
  void on_look_end(pl::PolicyContext& ctx, const pl::JobView& j, const sim::LookOutcome* o) override {
    g_h->call(tag(o != nullptr ? "on_look_end outcome" : "on_look_end"), static_cast<TrackId>(j.id));
    if (script().look_end) script().look_end(ctx, j, o);
  }
  void on_job_discarded(pl::PolicyContext& ctx, const pl::JobView& j) override {
    g_h->call(tag("on_job_discarded"), j.track);
    if (script().discarded) script().discarded(ctx, j);
  }
  void on_track_deleted(pl::PolicyContext& ctx, TrackId id, EndReason why) override {
    g_h->call(tag("on_track_deleted"), id);
    if (script().deleted) script().deleted(ctx, id, why);
  }
  void on_frame(pl::PolicyContext& ctx, std::uint64_t frame) override {
    g_h->call(tag("on_frame"), static_cast<TrackId>(frame));
    if (script().frame) script().frame(ctx, frame);
  }
  void on_timer(pl::PolicyContext& ctx, std::uint64_t t) override {
    g_h->call(tag("on_timer"), static_cast<TrackId>(t));
    if (script().timer) script().timer(ctx, t);
  }
  void on_beam_idle(pl::PolicyContext& ctx, Time now) override {
    g_h->call(tag("on_beam_idle"), 0);
    if (script().idle) script().idle(ctx, now);
  }
  pl::DispatchKey key(const pl::ReadContext&, const pl::JobView& j, Time) const override {
    g_h->call(tag("key"), j.track);
    return {};
  }

 private:
  static const PolicyScript& script() { return N == 1 ? g_h->spec().script.pol : g_h->spec().script.pol2; }
  static std::string tag(std::string_view hook) { return std::string(N == 1 ? "P " : "P2 ") + std::string(hook); }
  pl::PluginMeta meta_{};
};

// ALG-EXT-VCHECK-v1 of TV-RRM-030: L1, int64 keys a_us, b_us, and a validate_of.
class TVCheck final : public pl::IPlugin, public pl::IRevisitPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{1, 0};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return 0; }
  static pl::PluginCheck validate_of(const pl::ParamSet& ps, const pl::ResolvedConfigView&) {
    const std::int64_t a = ps.get_int("a_us");
    const std::int64_t b = ps.get_int("b_us");
    if (a == 0) throw std::invalid_argument("a_us = 0");
    pl::PluginCheck c;
    if (b == 0) c.warnings.push_back(std::string(201, 'x'));
    else if (a > b) c.errors.push_back("a_us > b_us");
    else if (a == b) c.warnings.push_back("a_us = b_us");
    return c;
  }
  TVCheck() {
    meta_ = pl::PluginMeta{.alg_id = "ALG-EXT-VCHECK-v1", .variant = "STANDARD", .short_name = "VCHECK",
                           .layers = static_cast<pl::LayerMask>(pl::Layer::L1), .api_required = kApiRequired,
                           .l2_mode = pl::L2Mode::KEY, .requires_may_change = 0, .decision_kinds = {},
                           .counters = {}, .params = {}, .citations = {}, .uses_rng = false,
                           .reads_class_meta = false, .admission_release_rule = ""};
  }
  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext&, const pl::ParamSet&) override {}
  pl::IRevisitPolicy* l1() override { return this; }

 private:
  pl::PluginMeta meta_{};
};

template <class P>
std::unique_ptr<P> make_plugin() {
  return std::make_unique<P>();
}

template <class P>
constexpr pl::detail::Registration reg_of(std::string_view id) {
  return pl::detail::Registration{id, pl::detail::api_of(&make_plugin<P>),
                                  +[]() -> std::unique_ptr<pl::IPlugin> { return make_plugin<P>(); },
                                  pl::detail::rmc_of(&make_plugin<P>), pl::detail::val_of(&make_plugin<P>)};
}

const pl::detail::Registration kRegTL1 = reg_of<TL1>("ALG-EXT-TL1-v1");
const pl::detail::Registration kRegTL2 = reg_of<TL2<pl::L2Mode::KEY>>("ALG-EXT-TL2-v1");
const pl::detail::Registration kRegTL2S = reg_of<TL2<pl::L2Mode::SELECT>>("ALG-EXT-TL2S-v1");
const pl::detail::Registration kRegTL3 = reg_of<TL3>("ALG-EXT-TL3-v1");
const pl::detail::Registration kRegVCheck = reg_of<TVCheck>("ALG-EXT-VCHECK-v1");
const pl::detail::Registration kRegTU = reg_of<TU<1>>("ALG-EXT-TU-v1");
const pl::detail::Registration kRegTU2 = reg_of<TU<2>>("ALG-EXT-TU2-v1");

// ALG ID byte order (CH02 2.7a.1).
const pl::detail::Registration* const kTable[] = {&sim_reg_edf, &kRegTL1, &kRegTL2, &kRegTL2S, &kRegTL3,
                                                  &kRegTU,     &kRegTU2, &kRegVCheck};

// Purpose-6 stream factory of the run: K_plg of EQ-02-011 from derive_key(M, r, PLUGIN, entity, index).
class TestRng final : public sim::core::IPluginRngFactory {
 public:
  sim::rng::Stream make(std::uint64_t entity, std::uint64_t index) override {
    const std::uint64_t k = sim::rng::derive_key(0x0123456789ABCDEFull, 7, sim::rng::Purpose::Plugin, entity, index);
    return sim::rng::Stream(sim::rng::plugin_stream_key(k), &slot_);
  }

 private:
  sim::rng::DrawSlot slot_{};
};

sim::ClassId class_id(const std::string& s) {
  sim::ClassId c{};
  std::memcpy(c.name, s.data(), std::min<std::size_t>(s.size(), 32));
  return c;
}

class NullTap final : public sim::core::IEvalTap {
 public:
  void before_pointing(TrackId, Time, const sim::PredictResult&, const sim::core::DwellAim&) override {}
  void track_record(const sim::core::TrackRecordView&) override {}
  void before_track_removed(TrackId, Time, sim::core::TerminationReason) override {}
  void job_record(const sim::core::JobRecordView&) override {}
  void policy_action(TrackId, Time, sim::core::PolicyAction) override {}
  void stop_record(sim::core::StopKind, Time, Time) override {}
  void reserved_block(std::uint64_t, Time, Time) override {}
  void clamp_record(JobId, Time, Time) override {}
  void decision_record(std::uint16_t, std::uint16_t, Time) override {}
};

}  // namespace

void harness_l1_request(pl::L1Context& ctx, TrackId id) {   // 8.16.1 harness L1: request_look(PERIODIC, T, k)
  const TrackSpec* t = spec_of(id);
  if (t == nullptr || t->period_us == 0) return;
  pl::LookRequest r;
  r.track = id;
  r.mode = pl::ReleaseMode::PERIODIC;
  r.period_us = t->period_us;
  r.k = static_cast<std::int8_t>(t->k);
  (void)ctx.request_look(r);
}

PluginTable registrations() { return kTable; }

static const pl::detail::Registration* find_registration(PluginTable table, std::string_view alg_id) {
  for (const pl::detail::Registration* r : table)
    if (r->alg_id == alg_id) return r;
  return nullptr;
}

const pl::detail::Registration* registration(std::string_view alg_id) { return find_registration(kTable, alg_id); }

std::shared_ptr<Params> edf_params(const std::string& cls, std::vector<double> edges, std::vector<std::int64_t> periods,
                                   std::vector<std::int64_t> k, std::int64_t dwells) {
  auto p = std::make_shared<Params>(std::vector<std::string>{cls});
  p->set_float_array("band_edges_m", std::move(edges), cls);
  p->set_int_array("period_us", std::move(periods), cls);
  p->set_int_array("k", std::move(k), cls);
  p->set_class_dwells(cls, dwells);
  return p;
}

sim::geo::GeoConfig test_geo() {
  const double d2r = sim::geo::deg_to_rad(1.0);
  const sim::geo::Site site =
      sim::geo::make_site(sim::geo::Lla{37.0 * d2r, 127.0 * d2r, 50.0}, 0.0, sim::geo::deg_to_rad(15.0));
  return sim::geo::make_geo_config(site, sim::geo::EarthVariant::CurvedSphere, sim::geo::LosVariant::Spherical, 0.0, sim::to_seconds(1000));
}

pl::MayChangeMask all_changes() {
  return static_cast<pl::MayChangeMask>(static_cast<pl::MayChangeMask>(pl::MayChange::K) |
                                        static_cast<pl::MayChangeMask>(pl::MayChange::SHED) |
                                        static_cast<pl::MayChangeMask>(pl::MayChange::REJECT));
}

RunSpec default_spec(Time t_end) {
  RunSpec s;
  s.rrm.t_end_us = t_end;
  s.rrm.look_combine = sim::LookCombine::BLAIR_OR;
  s.rrm.acq_deadline_us = 200000;   // track_mgmt.acq_deadline_us of the harness (registry default 100 000)
  s.rrm.geo = test_geo();
  s.host.may_change = all_changes();
  return s;
}

// ---------------------------------------------------------------------------------------------- harness

Harness::Harness(RunSpec spec) : Harness(std::move(spec), registrations()) {}

Harness::Harness(RunSpec spec, PluginTable table) : spec_(std::move(spec)) {
  g_h = this;
  if (spec_.bus != nullptr) {
    if (spec_.tap == nullptr) null_tap_ = std::make_unique<NullTap>();
    product_ = std::make_unique<rrm::RrmEventsAdapter>(spec_.tap != nullptr ? *spec_.tap : *null_tap_, *spec_.bus);
  }
  for (const TrackSpec& t : spec_.tracks) {
    StubTrack s;
    sim::TrackView& v = s.view;
    v.id = t.id;
    v.status = t.init_track ? sim::TrackStatus::INIT : sim::TrackStatus::CONFIRMED;
    v.t_created_us = t.t_conf;
    v.t_confirmed_us = t.init_track ? -1 : t.t_conf;
    v.t_last_look_us = t.s_prev ? *t.s_prev : -1;
    v.k_decl = t.k_decl;
    v.waveform_decl = spec_.rrm.waveform_id;
    v.cls.id = class_id(t.cls);
    v.cls.weight = t.weight;
    v.range_upd_m = t.range_m;
    v.p_exist = kNaN;
    v.pd_hat = kNaN;
    const double e = t.elev_rad ? *t.elev_rad : spec_.rrm.geo.site.tilt_rad;
    s.p0 = sim::geo::rbe_to_enu(spec_.rrm.geo.site, sim::geo::Rbe{t.range_m, t.bearing_rad, e});
    s.v = t.vel;
    for (int i = 0; i < 3; ++i) v.x_upd.v[i] = s.p0.v[i];
    tracks_[t.id] = s;
  }
  engine_ = std::make_unique<sim::core::Engine>(sim::core::kEngineLimits, *this, nullptr);
  rrm_ = std::make_unique<rrm::ResourceManager>(spec_.rrm, *this, *this, *this);
  for (const TrackSpec& t : spec_.tracks)
    if (t.s_prev) rrm_->seed_s_prev(t.id, *t.s_prev);
  ph::RadarConstants rc;
  rc.waveforms.push_back(pl::WaveformInfo{8, spec_.rrm.waveform_tau_e_s, 1, 0.0, 93.6});
  rc.may_change = spec_.host.may_change;
  const rrm::ThresholdTable thresholds(spec_.rrm.pfa, spec_.rrm.look_combine, spec_.rrm.max_dwells_per_look);
  radar_ = std::make_unique<ph::HostRadarView>(spec_.rrm, thresholds, rc, nullptr);
  rng_ = std::make_unique<TestRng>();
  std::vector<ph::PluginSpec> plugins;
  for (const std::string& id : spec_.plugins) {
    ph::PluginSpec p;
    p.reg = find_registration(table, id);
    if (p.reg == nullptr) throw std::invalid_argument("test: unknown ALG ID " + id);
    const auto it = spec_.params.find(id);
    p.params = it == spec_.params.end() ? nullptr : it->second.get();
    p.access = it == spec_.params.end() ? nullptr : it->second.get();
    p.alg_variant = id == "ALG-EDF-v1" ? "STATIC" : "STANDARD";
    static const Params kNone;
    p.requires_may_change = p.reg->requires_may_change_of(p.params ? *p.params : kNone);
    plugins.push_back(std::move(p));
  }
  host_ = std::make_unique<ph::PluginHost>(spec_.host, std::move(plugins), *rrm_, *this, *radar_, *rng_, spec_.oracle,
                                           *this, *this);
  rrm_->connect(*host_, *host_);
  // The real track management takes the L3 plugin's index and ALG ID from the resolved configuration (CH12 12.3.2);
  // the stub reads them from the host's plugin table.
  for (std::size_t i = 0; i < host_->plugin_count(); ++i) {
    if ((host_->meta_of(i).layers & static_cast<pl::LayerMask>(pl::Layer::L3)) != 0) {
      l3_index_ = static_cast<std::uint16_t>(i);
      l3_alg_ = host_->meta_of(i).alg_id;
    }
  }
}

Harness::~Harness() { g_h = nullptr; }

void Harness::run() {
  const Time t_end = spec_.rrm.t_end_us;
  enqueue(make_item(EventKind::SCENARIO_END, t_end, 0));                          // CH03 3.3.2 step 1
  std::uint64_t tick = 0;
  for (const auto& kv : spec_.tm_ticks) enqueue(make_item(EventKind::TM_TICK, kv.first, 0, 0, tick++));   // step 4
  rrm_->enqueue_initial_items();                                                  // step 5
  host_->init_all(0);                                                             // step 6
  for (const TrackSpec& t : spec_.tracks) {                                       // harness injections (8.16.1)
    if (t.init_track) enqueue(make_item(EventKind::TRACK_INIT, t.t_conf, t.id));
    else host_->hook_track_confirmed(tracks_[t.id].view, t.t_conf);
  }
  engine_->run();
  now_ = t_end;
  host_->finalize_all(t_end);   // status OK
}

sim::core::DispatchResult Harness::dispatch(Time now) {
  const sim::core::DispatchResult r = rrm_->dispatch(now);
  if (r != sim::core::DispatchResult::BEAM_BUSY) {
    const sim::control::StartedLook* look = rrm_->started_look();
    dispatch_log.push_back({now, r, look ? look->exec.job : JobId{0}, look ? look->cmd.size() : std::size_t{0}});
  }
  close_look_rows(now);
  return r;
}

void Harness::call_idle_hook(Time now) {
  host_->on_beam_idle(now);
  close_look_rows(now);
}

void Harness::enqueue(const sim::core::QueueItem& item) {
  if (in_look_end_ && static_cast<EventKind>(item.kind) == EventKind::HOOK_LOOK_COMPLETE) look_hook_enqueued_ = true;
  engine_->enqueue(item);
}

void Harness::handle(const sim::core::QueueItem& e) {
  handle_item(e);
  close_look_rows(e.key.t_us);
}

void Harness::close_look_rows(Time now) {   // the run assembler's looks.csv closes (CH12 12.5.1)
  now_ = now;
  std::size_t kept = 0;
  for (const LookRow& r : look_rows_) {
    if (r.after_hook) {
      look_rows_[kept++] = r;
      continue;
    }
    rrm_->fill_look_row(r.job, now);   // the evaluator's fill_look_row would follow here
    if (spec_.bus != nullptr) {
      spec_.bus->row_close(sim::core::file_id::kLooks, sim::core::records::looks_key(r.job, r.track));
    }
  }
  look_rows_.resize(kept);
}

void Harness::look_end(JobId job, Time t) {   // CH02 Algorithm 2.1 LOOK_END step
  rrm_->on_look_end_host(job, t);
  const rrm::JobRecord& j = *rrm_->record(job);
  if (j.kind == pl::JobKind::SEARCH) {   // a search look has no returns: no tracker call (CH08 Algorithm 8.6 (c))
    rrm_->search_next(j.id, t);
    return;
  }
  look_end_tracks(j, t);
}

void Harness::handle_item(const sim::core::QueueItem& e) {
  const Time t = e.key.t_us;
  now_ = t;
  const auto kind = static_cast<EventKind>(e.kind);
  switch (kind) {
    case EventKind::LOOK_END: {
      in_look_end_ = true;
      look_hook_enqueued_ = false;
      look_end(e.a, t);
      host_->hook_look_end(e.a, t);   // the run assembler's call: LOOK_END of every job kind (policy interface)
      in_look_end_ = false;
      // The DONE look's row waits for the HOOK_LOOK_COMPLETE this processing enqueued (CH12 12.5.1).
      if (look_hook_enqueued_)
        for (LookRow& r : look_rows_)
          if (r.job == e.a) r.after_hook = true;
      return;
    }
    case EventKind::HOOK_LOOK_COMPLETE:
      host_->deliver(e);
      for (LookRow& r : look_rows_)
        if (r.after_hook &&
            (e.b != 0 ? r.job == e.c : r.track == static_cast<TrackId>(sim::core::target_of(e.key))))
          r.after_hook = false;
      return;
    case EventKind::HOOK_TRACK_DELETED:
    case EventKind::HOOK_TRACK_CONFIRMED:
    case EventKind::HOOK_JOB_DISCARDED:
    case EventKind::ADMISSION_TIMEOUT:
    case EventKind::PLUGIN_TIMER: host_->deliver(e); return;
    case EventKind::JOB_RELEASE: rrm_->on_job_release(e.a, e.version, t); return;
    case EventKind::JOB_EXPIRE: rrm_->on_job_expire(e.a, e.version, t); return;
    case EventKind::RESERVED_BLOCK_START:
    case EventKind::RESERVED_BLOCK_END:
    case EventKind::OVERHEAD_END: rrm_->on_block_or_frame(e.kind, e.a, t); return;
    case EventKind::FRAME_BOUNDARY:
      rrm_->on_block_or_frame(e.kind, e.a, t);
      host_->deliver(e);
      return;
    case EventKind::DWELL_START: dwells.push_back(rrm_->started_look()->cmd[e.a]); return;
    case EventKind::TRACK_INIT: rrm_->on_track_init(static_cast<TrackId>(sim::core::target_of(e.key)), t); return;
    case EventKind::TRACK_CONFIRM: {
      const auto id = static_cast<TrackId>(sim::core::target_of(e.key));
      stub_row({.token = "TRACK_CONFIRM", .t_us = t, .track_id = id});
      host_->hook_track_confirmed(tracks_.at(id).view, t);
      return;
    }
    case EventKind::TM_TICK: {
      const auto it = spec_.tm_ticks.find(t);
      if (it == spec_.tm_ticks.end()) return;
      for (const auto& [id, why] : it->second)
        if (rrm_->running_look_track() != id) terminate(id, why, t);
      return;
    }
    case EventKind::SCENARIO_END:   // track management first: every live track ends with SCENARIO_END (2.3.2a)
      for (auto& [id, s] : tracks_)
        if (s.live) host_->hook_track_deleted(id, EndReason::SCENARIO_END, t);
      rrm_->on_scenario_end(t);
      return;
    default: throw std::logic_error("harness: unexpected queue item kind");
  }
}

void Harness::look_end_tracks(const rrm::JobRecord& j, Time t) {
  auto it = tracks_.find(j.track);
  if (it == tracks_.end() || !it->second.live) return;
  StubTrack& s = it->second;
  s.view.t_last_look_us = j.start_us;
  if (j.kind != pl::JobKind::TRACK) {   // INIT / CONFIRM look of an INIT track: confirmed after host_looks looks
    if (s.view.status == sim::TrackStatus::INIT) {
      const TrackSpec* spec = spec_of(j.track);
      if (++s.host_looks_done < (spec != nullptr ? spec->host_looks : 1)) {
        (void)rrm_->request_host_look(j.track, pl::JobKind::CONFIRM, t);   // CH07 7.7: next host look
        return;
      }
      s.view.status = sim::TrackStatus::CONFIRMED;
      s.view.t_confirmed_us = t;
      enqueue(make_item(EventKind::TRACK_CONFIRM, t, j.track));
    }
    return;
  }
  const sim::control::StartedLook& look = *rrm_->started_look();
  const bool hit = spec_.miss_jobs.count(j.id) == 0;
  s.view.consecutive_misses = hit ? 0 : s.view.consecutive_misses + 1;
  ++s.view.n_looks;
  if (hit) ++s.view.n_hits;
  sim::LookOutcome o{};
  o.job_id = j.id;
  o.track_id = j.track;
  o.kind = sim::LookKind::TRACK;
  o.t_start_us = j.start_us;
  o.t_first_dwell_us = look.exec.ts_us;
  o.t_end_us = t;
  o.k = j.k;
  for (int i = 0; i < j.k; ++i) o.waveform[i] = j.waveform;
  o.comb = spec_.rrm.look_combine;
  o.eta = look.exec.threshold_lin;
  o.aim_range_m = look.cmd[0].r_hat_m;
  o.aim_b_rad = look.cmd[0].b_hat_rad;
  o.aim_e_rad = look.cmd[0].e_hat_rad;
  o.detected = hit;
  o.consecutive_misses_after = s.view.consecutive_misses;
  const auto del = spec_.delete_at_look_end.find(j.id);
  o.deleted = del != spec_.delete_at_look_end.end();
  o.delete_reason = o.deleted ? del->second : EndReason::NONE;
  o.view_after = s.view;
  host_->hook_look_complete(o, t);   // HOOK_LOOK_COMPLETE before HOOK_TRACK_DELETED
  if (o.deleted) terminate(j.track, del->second, t);
}

void Harness::terminate(TrackId id, EndReason reason, Time t) {   // CH02 2.3.2 order, steps 2 - 6
  call("EVAL check_at_termination", id);
  stub_row({.token = "TRACK_DELETE", .t_us = t, .track_id = id, .reason = "OPERATIONAL"});
  rrm_->cancel_jobs_of_track(id, t);
  host_->hook_track_deleted(id, reason, t);
  tracks_.at(id).live = false;
}

void Harness::terminate_by_policy(TrackId id, sim::core::PolicyAction action, Time t) {
  const bool shed = action == sim::core::PolicyAction::SHED;
  call(shed ? "EVAL policy_action SHED" : "EVAL policy_action REJECT", id);                     // step 1
  call("EVAL check_at_termination", id);                                                       // step 2
  stub_row({.token = "TRACK_DELETE", .t_us = t, .track_id = id, .reason = shed ? "SHED" : "REJECT",
          .tag = l3_alg_});                                                                    // step 3
  stub_row({.token = shed ? "TRACK_SHED" : "TRACK_REJECT", .t_us = t, .track_id = id, .i1 = l3_index_});
  rrm_->cancel_jobs_of_track(id, t);                                                          // step 4
  if (shed) host_->hook_track_deleted(id, EndReason::SHED, t);               // step 5
  tracks_.at(id).live = false;                                                                 // step 6
}

const sim::TrackView* Harness::view(TrackId id) const {
  const auto it = tracks_.find(id);
  return (it == tracks_.end() || !it->second.live) ? nullptr : &it->second.view;
}

sim::PredictResult Harness::predict_state(TrackId id, Time t) const {
  sim::PredictResult r{};
  const auto it = tracks_.find(id);
  if (it == tracks_.end() || !it->second.live) {
    r.status = sim::PlanStatus::NO_TRACK;
    return r;
  }
  const StubTrack& s = it->second;
  const double dt = sim::to_seconds(t);
  r.status = sim::PlanStatus::OK;
  for (int i = 0; i < 3; ++i) {
    r.x_pred.v[i] = s.p0.v[i] + s.v.v[i] * dt;
    r.x_pred.v[i + 3] = s.v.v[i];
  }
  for (int i = 0; i < 6; ++i) r.p_pred.m[i][i] = 100.0;
  r.n_modes = 1;
  r.mu_pred[0] = 1.0;
  r.mu_pred[1] = r.mu_pred[2] = kNaN;
  return r;
}

sim::PosCovResult Harness::predict_pos_cov(TrackId, Time) const { return sim::PosCovResult{}; }
sim::Vec<3> Harness::accel_estimate(TrackId, Time) const { return sim::Vec<3>{{0.0, 0.0, 0.0}}; }
sim::SnrPlan Harness::expected_snr_db(TrackId, std::int8_t, std::int8_t, Time) const {
  return {sim::PlanStatus::OK, 20.0, 23.0};
}
double Harness::plan_pd(TrackId, std::int8_t, std::int8_t, Time, std::uint8_t) const { return 0.9; }

void Harness::stub_row(rrm::RrmRecord r) {
  Row w;
  w.token = std::string(r.token);
  w.t = r.t_us;
  w.job = r.job_id;
  w.track = r.track_id;
  w.i1 = r.i1;
  w.i2 = r.i2;
  w.f1 = r.f1;
  w.f2 = r.f2;
  w.reason = std::string(r.reason);
  w.tag = std::string(r.tag);
  trace.push_back(std::move(w));
}

void Harness::record(const rrm::RrmRecord& r) {
  stub_row(r);
  if (product_) product_->record(r);
}

void Harness::look_columns(const rrm::LookColumns& c) {
  look_cols.push_back({now_, c});
  if (product_) product_->look_columns(c);
}

void Harness::job_record(const rrm::JobRecord& j, Time t, rrm::EndCause cause) {
  jobs_out.push_back({j.id, j.state, cause, t});
  Row w;
  w.token = "JOB";
  w.t = t;
  w.job = j.id;
  w.track = j.track;
  w.reason = std::string(rrm::state_token(j.state));
  w.tag = std::string(rrm::end_cause_token(cause));
  trace.push_back(std::move(w));
  look_rows_.push_back(LookRow{j.id, j.track, false});   // one looks.csv row per JOB record (CH12 12.5.1)
  if (product_) product_->job_record(j, t, cause);
}

void Harness::clamp_record(JobId job, Time release_req_us, Time release_us) {
  if (product_) product_->clamp_record(job, release_req_us, release_us);
}

void Harness::stop_record(pl::StopKind kind, Time start_us, Time end_us) {
  if (product_) product_->stop_record(kind, start_us, end_us);
}

void Harness::reserved_block(std::uint64_t block, Time start_us, Time end_us) {
  if (product_) product_->reserved_block(block, start_us, end_us);
}

void Harness::decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) {
  if (product_) product_->decision_record(plugin_index, decision_kind, t);
}

void Harness::before_pointing(TrackId track, Time t0, const sim::PredictResult& pred, const rrm::Aim& aim,
                              Time dwell_us) {
  pointing_aims.push_back(aim);
  pointing_dwells.push_back(dwell_us);
  if (product_) product_->before_pointing(track, t0, pred, aim, dwell_us);
}

void Harness::count_record(std::uint16_t plugin_index, std::string_view counter, double value) {
  Row w;
  w.token = "COUNT";
  w.t = now_;
  w.i1 = plugin_index;
  w.f1 = value;
  w.tag = std::string(counter);
  counts.push_back(std::move(w));
  if (product_) product_->count_record(plugin_index, counter, value);
}

void Harness::admission(TrackId track, Time t, sim::core::PolicyAction action, std::optional<rrm::AdmissionDetails> details) {
  if (action != sim::core::PolicyAction::REJECT)
    call(action == sim::core::PolicyAction::DEFER ? "EVAL policy_action DEFER" : "EVAL policy_action ADMIT", track);
  if (product_) product_->admission(track, t, action, details);
}

void Harness::call(std::string what, TrackId track) {
  Row w;
  w.token = "CALL";
  w.t = now_;
  w.track = track;
  w.tag = std::move(what);
  trace.push_back(std::move(w));
}

std::size_t Harness::count(std::string_view token) const {
  return static_cast<std::size_t>(std::count_if(trace.begin(), trace.end(), [&](const Row& r) { return r.token == token; }));
}

std::vector<Row> Harness::rows(std::string_view token) const {
  std::vector<Row> out;
  for (const Row& r : trace)
    if (r.token == token) out.push_back(r);
  return out;
}

std::vector<std::string> Harness::trace_at(Time t) const {
  std::vector<std::string> out;
  for (const Row& r : trace) {
    if (r.t != t) continue;
    std::string s = r.token;
    if (r.token == "CALL") s += " " + r.tag + " " + std::to_string(r.track);
    else {
      if (r.job) s += " job=" + std::to_string(r.job);
      if (r.track) s += " track=" + std::to_string(r.track);
      if (!r.reason.empty()) s += " " + r.reason;
      if (!r.tag.empty()) s += " [" + r.tag + "]";
    }
    out.push_back(std::move(s));
  }
  return out;
}

}  // namespace rrmtest
