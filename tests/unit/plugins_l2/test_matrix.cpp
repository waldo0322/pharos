// SPDX-License-Identifier: MIT
// tests/unit/plugins_l2/test_matrix.cpp: TST-ALG-003 (REQ-ALG-003).
// (1) The policy-list matrix through the configuration resolver (stages S0 - S2, CH10 Algorithm 10.1, CH02
//     Algorithm 2.6 S2): every ordered list of length 1 and 2 over the nine ACTIVE built-in ALG items (81 lists) on
//     the TV-SCN-017 base (SCN-ARC-SINGLE with policy_may_change = [K, SHED, REJECT]). ALG-QRAM-v1 is DEFERRED (planned
//     work) and not one of them. The four plug-ins of this unit and ALG-EDF-v1 are registered with their
//     real registrations; the four built-in items whose code is in the unit policies_l1 (MWMR, TB, VKB, WB) with
//     stand-ins of this test program (S2 needs only their registration; their factories are never called). Their
//     real registrations go through the same S2 call in the policies_l1 tests (test_s2.cpp).
//     SPEC-GAP: REQ-ALG-003 allows stand-in registrations for items "without code yet"; these four have code that is
//     not linked into this program, which is read as the same case.
// (2) Every built L1 item with every built L2 item that CH09 9.1.2 allows, in both list orders, on the plug-in host:
//     plug-in index order, policy name, L2 mode, init with the run's ParamSet and the post-init metadata checks, and
//     one dispatch call routed through the host's L2 entry points.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "control/plugin_host/host.hpp"
#include "control/rrm/timeline.hpp"
#include "core/registry/bindings.hpp"
#include "core/registry/ids.hpp"
#include "plugins/dm/dm.hpp"
#include "plugins/hpedf/hpedf.hpp"
#include "plugins/wedd/wedd.hpp"
#include "plugins/wmdd/wmdd.hpp"
#include "unit/config/config_test_util.hpp"
#include "unit/plugins_l2/l2_test_util.hpp"
#include "unit/rrm/harness.hpp"

using namespace l2test;
namespace cfg = sim::core::config;
namespace reg = sim::core::registry;
namespace rrm = sim::control::rrm;
namespace ph = sim::control::plugin_host;

namespace {

// ---------------------------------------------------------------------------------------------- (1) S2 matrix

std::unique_ptr<pl::IPlugin> no_object() { return nullptr; }
pl::MayChangeMask none_required(const pl::ParamSet&) { return 0; }   // CH09 9.1.3 at the registry defaults
constexpr pl::ApiVersion kApi{1, 0};                                   // CH08 8.6.5
const pl::detail::Registration kMwmr{"ALG-MWMR-v1", kApi, &no_object, &none_required, &pl::detail::validate_none};
const pl::detail::Registration kTb{"ALG-TB-v1", kApi, &no_object, &none_required, &pl::detail::validate_none};
const pl::detail::Registration kVkb{"ALG-VKB-v1", kApi, &no_object, &none_required, &pl::detail::validate_none};
const pl::detail::Registration kWb{"ALG-WB-v1", kApi, &no_object, &none_required, &pl::detail::validate_none};
// ALG ID byte order (CH02 2.7a.1).
const pl::detail::Registration* const kTable[] = {&sim_reg_dm, &sim_reg_edf, &sim_reg_hpedf, &kMwmr,       &kTb,
                                                  &kVkb,       &kWb,         &sim_reg_wedd,  &sim_reg_wmdd};

// The nine ACTIVE built-in items and their role in CH09 9.1.2 (the expectation is written from that table, not
// from the registry layers).
enum class Role { L1_ONLY, L2_ONLY, COMPOSITE };
const std::map<std::string, Role> kBuiltIns{
    {"ALG-DM-v1", Role::L2_ONLY},     {"ALG-EDF-v1", Role::L1_ONLY}, {"ALG-HPEDF-v1", Role::L2_ONLY},
    {"ALG-MWMR-v1", Role::COMPOSITE}, {"ALG-TB-v1", Role::L2_ONLY},  {"ALG-VKB-v1", Role::L1_ONLY},
    {"ALG-WB-v1", Role::L1_ONLY},     {"ALG-WEDD-v1", Role::L2_ONLY}, {"ALG-WMDD-v1", Role::L2_ONLY}};

// 9.1.2: one L1-only item, optionally with one L2-only item, or one composite item alone.
bool allowed(const std::vector<std::string>& list) {
  if (list.size() == 1) return kBuiltIns.at(list[0]) != Role::L2_ONLY;
  const Role a = kBuiltIns.at(list[0]);
  const Role b = kBuiltIns.at(list[1]);
  return (a == Role::L1_ONLY && b == Role::L2_ONLY) || (a == Role::L2_ONLY && b == Role::L1_ONLY);
}

std::string list_text(const std::vector<std::string>& list) {
  std::string s = "[";
  for (std::size_t i = 0; i < list.size(); ++i) s += (i ? ", \"" : "\"") + list[i] + "\"";
  return s + "]";
}

cfgtest::Run resolve_list(const std::vector<std::string>& list) {
  cfgtest::Case c;
  c.plugins = kTable;
  c.edit = [](std::string& s) { s += "\n[radar_control]\npolicy_may_change = [\"K\", \"SHED\", \"REJECT\"]\n"; };
  c.set_list = {"policy.plugins=" + list_text(list)};
  return cfgtest::resolve(c);
}

std::size_t error_count(const cfgtest::Run& r) {
  std::size_t n = 0;
  for (const cfg::Message& m : r.result.log.messages()) n += m.error() ? 1 : 0;
  return n;
}

// ---------------------------------------------------------------------------------------------- (2) host rig

class NullSink final : public sim::core::IEventSink {
 public:
  void enqueue(const sim::core::QueueItem&) override { ++items; }
  int items = 0;
};

class NoTracks final : public rrm::ITrackSource {
 public:
  const sim::TrackView* view(TrackId) const override { return nullptr; }
  sim::PredictResult predict_state(TrackId, Time) const override {
    sim::PredictResult r{};
    r.status = sim::PlanStatus::NO_TRACK;
    return r;
  }
  sim::PosCovResult predict_pos_cov(TrackId, Time) const override { return {}; }
  sim::Vec<3> accel_estimate(TrackId, Time) const override { return {}; }
  sim::SnrPlan expected_snr_db(TrackId, std::int8_t, std::int8_t, Time) const override {
    return {sim::PlanStatus::NO_TRACK, kNaN, kNaN};
  }
  double plan_pd(TrackId, std::int8_t, std::int8_t, Time, std::uint8_t) const override { return kNaN; }
  void terminate_by_policy(TrackId, sim::core::PolicyAction, Time) override { FAIL("no L3 plug-in here"); }
};

class NoRng final : public sim::core::IPluginRngFactory {
 public:
  sim::rng::Stream make(std::uint64_t, std::uint64_t) override {
    FAIL("the plug-ins of this test use no random stream");
    return sim::rng::Stream(0, &slot_);
  }

 private:
  sim::rng::DrawSlot slot_{};
};

// A resource manager and a plug-in host over the internal seams, no engine: the host's lifecycle and its L2 entry
// points (control::IDispatchHook) are called directly. The host reads the radar constants through the public
// RadarView interface (CH08 8.6.4), here the test radar of l2_test_util.hpp.
struct HostRig {
  rrm::RrmConfig cfg;
  NullSink sink;
  NoTracks tracks;
  rrm::IRrmEvents events;
  NoRng rng;
  TestRadar radar;
  std::unique_ptr<rrm::ResourceManager> rm;
  std::unique_ptr<ph::PluginHost> host;
  std::vector<std::shared_ptr<Params>> params;

  explicit HostRig(const std::vector<std::pair<const pl::detail::Registration*, std::shared_ptr<Params>>>& list) {
    cfg.t_end_us = 10000000;
    cfg.geo = rrmtest::test_geo();
    rm = std::make_unique<rrm::ResourceManager>(cfg, sink, tracks, events);
    std::vector<ph::PluginSpec> specs;
    for (const auto& [r, p] : list) {
      params.push_back(p);
      ph::PluginSpec s;
      s.reg = r;
      s.params = p.get();
      s.access = p.get();
      s.alg_variant = default_variant(r->alg_id);
      s.requires_may_change = r->requires_may_change_of(*p);   // m_id of S2
      specs.push_back(std::move(s));
    }
    ph::HostConfig hc;
    hc.may_change = radar.may_change();
    host = std::make_unique<ph::PluginHost>(hc, std::move(specs), *rm, tracks, radar, rng, nullptr, sink, events);
    rm->connect(*host, *host);
  }
};

}  // namespace

TEST_CASE("TST-ALG-003: policy lists of the nine built-in items through stage S2 (REQ-ALG-003)",
          "[policies_l2][tst][matrix]") {
  // The nine items are the ACTIVE built-in ALG entries of the registry; ALG-QRAM-v1 is DEFERRED (CH09 9.5). An
  // extension entry (ALG-EXT-) that a user's copy appends is not built in (CH02 2.7a.5).
  std::set<std::string> active;
  for (const reg::Entry& e : cfgtest::registry().entries())
    if (e.is_alg() && e.status == reg::Status::kActive && !reg::is_extension_id(e.id)) active.insert(e.id);
  std::set<std::string> built_in;
  for (const auto& [id, role] : kBuiltIns) built_in.insert(id);
  CHECK(active == built_in);
  REQUIRE(cfgtest::registry().find("ALG-QRAM-v1") != nullptr);
  CHECK(cfgtest::registry().find("ALG-QRAM-v1")->status == reg::Status::kDeferred);
  // The registration table of this program passes the table part of the start self-check (CH02 2.7a.2 condition 1,
  // ACTIVE entries only).
  std::vector<std::string_view> ids;
  for (const pl::detail::Registration* r : kTable) ids.push_back(r->alg_id);
  CHECK(reg::check_registered_plugins(cfgtest::registry(), ids).empty());

  std::vector<std::vector<std::string>> lists;
  for (const auto& [a, ra] : kBuiltIns) lists.push_back({a});
  for (const auto& [a, ra] : kBuiltIns)
    for (const auto& [b, rb] : kBuiltIns)
      if (a != b) lists.push_back({a, b});
  REQUIRE(lists.size() == 81);   // 9 + 9 x 8
  int pass = 0, pass1 = 0, pass2 = 0, rejected = 0;
  for (const auto& list : lists) {
    const std::string text = list_text(list);
    INFO(text);
    const cfgtest::Run r = resolve_list(list);
    INFO(r.lines());
    const bool ok = error_count(r) == 0;
    CHECK(ok == allowed(list));
    if (ok) {
      ++pass;
      (list.size() == 1 ? pass1 : pass2) += 1;
      REQUIRE(r.result.config.has_value());
      // policy.plugins in plug-in order (lowest layer first, CH10 10.2.4): the L1 item first.
      std::vector<std::string> order = r.result.config->plugins;
      if (list.size() == 2) CHECK(kBuiltIns.at(order[0]) == Role::L1_ONLY);
      std::sort(order.begin(), order.end());
      std::vector<std::string> sorted = list;
      std::sort(sorted.begin(), sorted.end());
      CHECK(order == sorted);
    } else {
      ++rejected;
      // The rejection is a layer rule of the list (CFG_PLUGIN, CH08 8.6.2), not a side effect.
      REQUIRE(r.has("CFG_PLUGIN"));
      CHECK(r.first("CFG_PLUGIN")->path == "policy.plugins");
      const std::string why = r.first("CFG_PLUGIN")->text;
      CHECK((why.rfind("layer L", 0) == 0 || why == "no plugin takes layer L1. Select one L1 owner, for example ALG-EDF-v1 with this L2 policy."));
    }
  }
  CHECK(pass1 == 4);    // 3 L1-only + 1 composite
  CHECK(pass2 == 30);   // 3 L1-only x 5 L2-only x 2 orders
  CHECK(pass == 34);
  CHECK(rejected == 47);
}

TEST_CASE("TST-ALG-003: the resolved ParamSet of an allowed list reaches init with every key (S2 fill)",
          "[policies_l2][tst][matrix]") {
  // EDF + HPEDF with one parameter set in the scenario and the rest from the registry defaults; EDF + WEDD with the
  // experimental value PLAIN.
  {
    cfgtest::Case c;
    c.plugins = kTable;
    c.edit = [](std::string& s) { s += "\n[alg.hpedf]\nk_permille = 650\n"; };
    c.set_list = {R"(policy.plugins=["ALG-HPEDF-v1", "ALG-EDF-v1"])"};
    const cfgtest::Run r = cfgtest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.result.config.has_value());
    const cfg::ResolvedConfig& rc = *r.result.config;
    CHECK(rc.variant_of("ALG-HPEDF-v1") == "CONTINUOUS");
    const Params ps(rc.tree, cfgtest::schema(), "hpedf", rc.classes);
    for (const char* k : {"k_permille", "prio_confirm", "prio_miss", "prio_track", "prio_search", "miss_stable_looks"})
      CHECK(ps.has(k));
    const auto p = make_initialized<sim::plugins::hpedf::HpedfPlugin>(sim_reg_hpedf, ps);
    CHECK_FALSE(ps.violated());
    CHECK(p->run_params().chi == 650);
    CHECK(p->run_params().prio_confirm == 4);
    CHECK(p->run_params().miss_stable_looks == 3);
  }
  {
    cfgtest::Case c;
    c.plugins = kTable;
    c.set_list = {R"(policy.plugins=["ALG-EDF-v1", "ALG-WEDD-v1"])", "alg.wedd.negative=\"PLAIN\""};
    const cfgtest::Run r = cfgtest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.result.config.has_value());
    const cfg::ResolvedConfig& rc = *r.result.config;
    const Params ps(rc.tree, cfgtest::schema(), "wedd", rc.classes);
    const auto p = make_initialized<sim::plugins::wedd::WeddPlugin>(sim_reg_wedd, ps);
    CHECK_FALSE(ps.violated());
    CHECK(p->negative() == sim::plugins::wedd::Negative::PLAIN);
  }
}

TEST_CASE("TST-ALG-003 on the host: every built L1 with every built L2, both list orders (CH08 8.6.2)",
          "[policies_l2][tst][matrix]") {
  struct L2 { const pl::detail::Registration* reg; std::string_view name; pl::L2Mode mode; };
  const L2 l2s[] = {{&sim_reg_dm, "DM", pl::L2Mode::KEY},
                    {&sim_reg_hpedf, "HPEDF", pl::L2Mode::SELECT},
                    {&sim_reg_wedd, "WEDD", pl::L2Mode::KEY},
                    {&sim_reg_wmdd, "WMDD", pl::L2Mode::KEY}};
  const auto edf_ps = rrmtest::edf_params("c1", {0.0, 80000.0}, {1000000, 500000}, {1, 2});
  for (const L2& x : l2s) {
    for (const bool l2_first : {false, true}) {
      INFO(x.reg->alg_id << (l2_first ? " listed first" : " listed second"));
      auto l2_ps = std::make_shared<Params>();
      if (x.name == "WEDD") l2_ps->set_string("negative", "PLAIN");
      if (x.name == "HPEDF") l2_ps->set_int("k_permille", 0);
      std::vector<std::pair<const pl::detail::Registration*, std::shared_ptr<Params>>> list{{&sim_reg_edf, edf_ps},
                                                                                           {x.reg, l2_ps}};
      if (l2_first) std::swap(list[0], list[1]);
      HostRig rig(list);
      ph::PluginHost& h = *rig.host;
      REQUIRE(h.plugin_count() == 2);
      CHECK(h.meta_of(0).alg_id == "ALG-EDF-v1");   // plug-in index: lowest owned layer first
      CHECK(h.meta_of(1).alg_id == x.reg->alg_id);
      CHECK(h.policy_name() == "EDF+" + std::string(x.name));
      CHECK(h.has_l2());
      CHECK(h.l2_mode() == x.mode);
      h.init_all(0);   // E-PLG PLUGIN_META / PARAM_ACCESS would throw here
      CHECK(h.meta_of(1).variant == default_variant(x.reg->alg_id));
      CHECK(h.meta_of(1).requires_may_change == 0);
      CHECK(h.meta_of(0).variant == "STATIC");
      CHECK_FALSE(edf_ps->violated());
      CHECK_FALSE(l2_ps->violated());
      // One dispatch call through the host (CH08 Algorithm 8.4): the host's L2 entry points reach the plug-in with
      // the run's parameters.
      const Time t = 1000000;
      const pl::JobView late = job_view(4, pl::JobKind::TRACK, 4, 900000, 995000, 1000, 3.0);
      if (x.mode == pl::L2Mode::KEY) {
        const pl::DispatchKey k = h.key(late, t);
        double want = 0.0;
        if (x.name == "DM") want = sim::plugins::dm::DmPlugin::kappa(995000, 900000);
        if (x.name == "WMDD") want = sim::plugins::wmdd::WmddPlugin::kappa(1000, 995000, 3.0, t);
        if (x.name == "WEDD") want = -5000.0 / 3.0;   // PLAIN from the host's ParamSet (SIGN-AWARE: -15 000)
        CHECK(k.k0 == want);
        CHECK(k.k1 == 0.0);
      } else {
        // TV-ALG-019 A2 at chi^H = 0 from the host's ParamSet: the CONFIRM job (12). The tracks are not visible to
        // plug-ins in this rig, so the TRACK jobs are of the tracking mode, as in the vector.
        std::vector<pl::JobView> a2{job_view(11, pl::JobKind::SEARCH, 0, 19001400, 20001000),
                                    job_view(12, pl::JobKind::CONFIRM, 0, 19904000, 20004000)};
        for (int i = 0; i < 6; ++i) {
          const Time d = 20010000 + 10000 * i;
          a2.push_back(job_view(static_cast<JobId>(13 + i), pl::JobKind::TRACK, static_cast<TrackId>(21 + i),
                                d - 1000000, d));
        }
        CHECK(h.select_next(a2, 20000000) == std::optional<JobId>{12});
      }
    }
  }
}
