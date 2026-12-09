// SPDX-License-Identifier: MIT
// Lifetime and MDL-TGT-CUE-v1 (CH05 5.9: TV-TGT-032, EQ-05-059, EQ-05-060) and the ITargetSim of a run (5.1.2, 5.1.3).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <vector>

#include "core/errors.hpp"
#include "core/rng/key.hpp"
#include "targets_test_util.hpp"
#include "world/target/aircraft_rand.hpp"
#include "world/target/blair6.hpp"
#include "world/target/cue.hpp"
#include "world/target/target_sim.hpp"

using sim::Time;
using sim::Vec;
using sim::ClassId;
using namespace sim::world;
using namespace sim::world::target;
namespace geo = sim::geo;
namespace rng = sim::rng;

namespace {

template <class T>
concept HasTargetField = requires(T t) { t.target; } || requires(T t) { t.target_id; } || requires(T t) { t.tid; };

ClassId class_id(const char* s) {
  ClassId c{};
  for (int i = 0; s[i] != '\0' && i < 32; ++i) c.name[i] = s[i];
  return c;
}

TargetSimConfig blair_config(Time t_end) {
  TargetSimConfig cfg;
  cfg.geo = tt::blair_geo();
  cfg.cue.search_waveform = 8;
  cfg.cue.tau_e_s = 1.0e-5;
  cfg.cue.dr_m = 90.0;
  cfg.cue.mode = BeamSpacingMode::DECLARED;
  cfg.cue.spacing_rad = 0.0387;
  cfg.t_scn_end_us = t_end;
  cfg.master = 20261023;
  cfg.run = 0;
  return cfg;
}

AircraftTargetSpec blair_spec(int n, TargetId id, Time t_spawn, Time life, double r_cue, const TargetSimConfig& cfg) {
  Findings f;
  const BlairTarget bt = make_blair_target(n, BlairVariant::RECON_FIG, cfg.aircraft, cfg.geo.site, cfg.geo.earth, f, id);
  AircraftTargetSpec s;
  s.id = id;
  s.t_spawn_us = t_spawn;
  s.life_us = life < 0 ? bt.life_us : life;
  s.motion = bt.motion;
  s.rcs = RcsMeanSpec{bt.rcs_mean_m2};
  s.cue_range_m = r_cue;
  s.class_id = class_id("air");
  return s;
}

}  // namespace

TEST_CASE("TV-TGT-032 cue content (EQ-05-061, EQ-05-062)", "[targets][cue][TV-TGT-032]") {
  rng::Stream s(rng::derive_key(20261023, 0, rng::Purpose::Cue, 5, 0));
  const CueMeasurement m = cue_measurement(100000.0, 0.1, 0.3, 90.0, CueSpacing{0.0387, 0.0387}, s);
  rng::Stream u(rng::derive_key(20261023, 0, rng::Purpose::Cue, 5, 0));
  const double u1 = u.uniform01();
  const double u2 = u.uniform01();
  CHECK(tt::bits(u1) == tt::bits(0.9713756962908635));
  CHECK(tt::bits(u2) == tt::bits(0.24021069456914312));
  CHECK(m.range_m == 99990.0);
  CHECK(tt::rel_close(m.bearing_rad, 0.11824223944645643, 1e-15));
  CHECK(tt::rel_close(m.elevation_rad, 0.2899461538798258, 1e-15));
  CHECK(s.draws() == 2);
  // DECLARED spacing; BEAMWIDTH reads the one-way tables at |B| and |E - e_b|
  CueParams p;
  p.mode = BeamSpacingMode::BEAMWIDTH;
  std::array<double, 601> tb{}, te{};
  for (std::size_t i = 0; i < 601; ++i) tb[i] = 0.0388 + 1e-5 * static_cast<double>(i), te[i] = 0.05 + 1e-5 * static_cast<double>(i);
  p.bw_one_way_b = &tb;
  p.bw_one_way_e = &te;
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);  // tilt 15 deg
  const CueSpacing sp = cue_spacing(p, site, 0.0, site.tilt_rad);
  CHECK(sp.s_b_rad == tb[0]);
  CHECK(sp.s_e_rad == te[0]);
}

TEST_CASE("EQ-05-061 rd[] rounds half away from zero; BEAMWIDTH spacing off broadside", "[targets][cue]") {
  rng::Stream s(rng::derive_key(20261023, 0, rng::Purpose::Cue, 5, 0));
  // 99 945 / 90 = 1110.5 exactly: half away from zero gives 1111 (half to even would give 1110)
  CHECK(cue_measurement(99945.0, 0.1, 0.3, 90.0, CueSpacing{0.0387, 0.0387}, s).range_m == 99990.0);
  // BEAMWIDTH reads the bearing table at |B| and the elevation table at |E - e_b|, also for E below the tilt
  CueParams p;
  p.mode = BeamSpacingMode::BEAMWIDTH;
  std::array<double, 601> tb{}, te{};
  for (std::size_t i = 0; i < 601; ++i) tb[i] = 0.0388 + 1e-5 * static_cast<double>(i), te[i] = 0.05 + 1e-5 * static_cast<double>(i);
  p.bw_one_way_b = &tb;
  p.bw_one_way_e = &te;
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);  // tilt 15 deg
  const double h = geo::deg_to_rad(0.1);                 // table step (CH06 6.4.5)
  const CueSpacing a = cue_spacing(p, site, -0.3, site.tilt_rad - 0.2);
  CHECK(std::fabs(a.s_b_rad - (0.0388 + 1e-5 * (0.3 / h))) <= 1e-15);
  CHECK(std::fabs(a.s_e_rad - (0.05 + 1e-5 * (0.2 / h))) <= 1e-15);
  const CueSpacing b = cue_spacing(p, site, 0.3, site.tilt_rad + 0.2);
  CHECK(std::fabs(b.s_b_rad - a.s_b_rad) <= 1e-17);
  CHECK(std::fabs(b.s_e_rad - a.s_e_rad) <= 1e-15);
}

TEST_CASE("EQ-05-060 boundaries: grid times, half-open life, R <= R_cue", "[targets][cue]") {
  const geo::GeoConfig cfg = tt::blair_geo();
  CueParams prm;
  prm.tau_e_s = 1.0e-5;
  prm.dr_m = 90.0;
  prm.mode = BeamSpacingMode::DECLARED;
  prm.spacing_rad = 0.0387;
  // inbound along +y at 300 m/s from 90 km at 5 km altitude: range 79 986 m <= 80 km first at the grid time 33.9 s
  auto pos = [](Time t) { return Vec<3>{{0.0, 90000.0 - 300.0 * sim::to_seconds(t), 5000.0}}; };
  const double r_cue = 80000.0;
  struct Case {
    Time spawn, stop, cue;
  };
  const Case cases[] = {{0, 200000000, 33900000},          {33900000, 200000000, 33900000},
                        {33900001, 200000000, 33950000},   {33850001, 200000000, 33900000},
                        {0, 33900000, -1},                 {0, 33900001, 33900000}};
  for (const Case& c : cases) {
    INFO("spawn " << c.spawn << " stop " << c.stop);
    CHECK(scan_cue_time(cfg, prm, pos, c.spawn, c.stop, r_cue).value_or(-1) == c.cue);
  }
  // a range exactly equal to R_cue counts; one ulp less does not (the target is inside the coverage at every time)
  auto fixed = [](Time) { return Vec<3>{{0.0, 60000.0, 0.0}}; };
  CHECK(geo::coverage(cfg, fixed(0), prm.tau_e_s, 0.0).inside);
  CHECK(scan_cue_time(cfg, prm, fixed, 0, 1000000, 60000.0).value_or(-1) == 0);
  CHECK_FALSE(scan_cue_time(cfg, prm, fixed, 0, 1000000, std::nextafter(60000.0, 0.0)).has_value());
}

TEST_CASE("Cue type carries no target identity (REQ-TGT-024, code check)", "[targets][cue]") {
  static_assert(!HasTargetField<sim::core::Cue>);
  static_assert(HasTargetField<CueEvent>);  // the evaluator's side links cue_id to the TargetId
  SUCCEED();
}

TEST_CASE("EQ-05-059 lifetime and the TRUTH_END plan (5.9.1, CH03 3.2.4)", "[targets][lifetime]") {
  CHECK(truth_stop_us(1000000, 5000000, 100000000) == 6000000);
  CHECK(truth_stop_us(1000000, -1, 100000000) == 100000000);
  const auto a = plan_truth_end(1000000, 5000000, 100000000);
  REQUIRE(a.has_value());
  CHECK(a->t_us == 6000000);
  CHECK_FALSE(plan_truth_end(1000000, -1, 100000000).has_value());
  CHECK_FALSE(plan_truth_end(1000000, 99000000, 100000000).has_value());  // t_stop = T_end: SCENARIO_END handles it
}

TEST_CASE("TargetSim: query, query_enu, alive, lifetime, cue (5.1.2, 5.1.3, EQ-05-060)", "[targets][targetsim][TST-TGT-020]") {
  const Time t_end = 300000000;
  TargetSimConfig cfg = blair_config(t_end);
  std::vector<AircraftTargetSpec> specs;
  specs.push_back(blair_spec(1, 3, 1234567, -1, 100000.0, cfg));  // T1, spawn off the 50 ms grid
  specs.push_back(blair_spec(6, 1, 0, 60000000, 1000.0, cfg));    // T6 cut to 60 s; R_cue too short: no cue
  specs.push_back(blair_spec(2, 8, 5000000, -1, 0.0, cfg));       // T2 without R_cue: E-CFG
  // a MARKOV-CT aircraft (5.4.2) built from the generator's TURN list
  {
    const MarkovCtParams mk{20.0, 5.0, 15.0, 10.0, 60.0};
    const std::vector<Macro> turns = markov_ct_turns(cfg.aircraft, mk, 60.0, cfg.master, cfg.run, 12, 2000000, t_end);
    ExpandedChannels ch;
    Findings f0;
    REQUIRE(expand_macros(cfg.aircraft, 0.0, {}, {}, {}, turns, ch, f0, 12));
    AircraftTargetSpec s;
    s.id = 12;
    s.t_spawn_us = 2000000;
    s.life_us = 120000000;
    s.motion.init = AircraftInit{-20000.0, 60000.0, 3000.0, 300.0, geo::deg_to_rad(170.0), 0.0};
    s.motion.a_h = ch.a_h;
    s.rcs = RcsMeanSpec{2.0};
    s.cue_range_m = 80000.0;
    specs.push_back(s);
  }
  Findings f;
  const TargetSim sim(cfg, specs, f);
  CHECK(sim.target_count() == 4);
  const std::span<const TargetId> ids = sim.target_ids();
  CHECK(std::vector<TargetId>(ids.begin(), ids.end()) == std::vector<TargetId>{1, 3, 8, 12});
  CHECK(sim.target_ids().data() == ids.data());  // one list for the run, not a copy per call
  // the missing R_cue is the only finding: the target without a cue time gets no W-NOCUE from the run (CH05 5.9.2)
  CHECK(f.size() == 1);
  CHECK(count_rule(f, kRuleCfgRequired) == 1);

  // lifetime and TRUTH_END (5.9.1)
  CHECK(sim.lifetime(3).t_spawn_us == 1234567);
  CHECK(sim.lifetime(3).t_stop_us == 1234567 + 165000000);
  // t_stop < T_end = 300 s for both, so TRUTH_END is planned at t_stop (CH05 5.9.1): 1 234 567 + 165 000 000 us for T1,
  // 0 + 60 000 000 us for the cut T6.
  REQUIRE(sim.truth_end(3).has_value());
  CHECK(sim.truth_end(3)->t_us == 1234567 + 165000000);
  CHECK(sim.lifetime(1).t_stop_us == 60000000);
  REQUIRE(sim.truth_end(1).has_value());
  CHECK(sim.truth_end(1)->t_us == 60000000);

  // alive is the half-open life [t_spawn, t_stop); values clamp to t_spawn / t_stop (5.1.3)
  CHECK_FALSE(sim.query_enu(3, 1234566).alive);
  CHECK(sim.query_enu(3, 1234567).alive);
  CHECK(sim.query_enu(3, 1234567 + 164999999).alive);
  CHECK_FALSE(sim.query_enu(3, 1234567 + 165000000).alive);
  CHECK(tt::bits(sim.query_enu(3, 0).p_enu_m.v[0]) == tt::bits(sim.query_enu(3, 1234567).p_enu_m.v[0]));
  CHECK(sim.query_enu(3, 0).t_us == 0);  // t_us is the requested time
  CHECK(tt::bits(sim.query_enu(1, 250000000).p_enu_m.v[1]) == tt::bits(sim.query_enu(1, 60000000).p_enu_m.v[1]));

  // the spawn shifts the trajectory in time only (CH10 EQ-10-005): T1 at spawn + 60 s equals TV-TGT-007's T1 at 60 s
  const TruthStateEnu e60 = sim.query_enu(3, 1234567 + 60000000);
  CHECK(std::fabs(e60.p_enu_m.v[0] - -21655.295) <= 0.01);
  CHECK(std::fabs(e60.p_enu_m.v[1] - 57388.583) <= 0.01);
  CHECK(e60.rcs_mean_m2 == 4.0);
  CHECK(e60.cls == TargetClass::AIRCRAFT);

  // ECEF view = EQ-04-007 of the ENU view (5.1.2)
  for (Time t : {1234567, 50000000, 120000000}) {
    const TruthState s = sim.query(3, t);
    const TruthStateEnu e = sim.query_enu(3, t);
    CHECK(tt::dist3(geo::ecef_to_enu(cfg.geo.site, s.p_ecef_m), e.p_enu_m) <= 1e-6);
    CHECK(tt::dist3(geo::rot_ecef_to_enu(cfg.geo.site, s.v_ecef_mps), e.v_enu_mps) <= 1e-9);
    CHECK(tt::dist3(geo::rot_ecef_to_enu(cfg.geo.site, s.a_ecef_mps2), e.a_enu_mps2) <= 1e-9);
    CHECK(tt::bits(s.rcs_mean_m2) == tt::bits(e.rcs_mean_m2));
    CHECK(s.alive == e.alive);
  }

  // cue (EQ-05-060): first grid time m * 50 000 us >= t_spawn inside the coverage and within R_cue
  const std::optional<CueEvent> c3 = sim.cue(3);
  REQUIRE(c3.has_value());
  CHECK(c3->target == 3);
  CHECK(c3->t_us % kCueGridUs == 0);
  CHECK(c3->t_us >= 1234567);
  CHECK(c3->cue.t_us == c3->t_us);
  CHECK(c3->cue.cue_id == 0);
  CHECK(c3->cue.search_waveform == 8);
  CHECK(std::string(c3->cue.class_id.name) == "air");
  CHECK(std::fmod(c3->cue.range_m, 90.0) == 0.0);
  Time brute = -1;
  for (Time t = 1250000; t < sim.lifetime(3).t_stop_us; t += kCueGridUs) {
    const Vec<3> p = sim.query_enu(3, t).p_enu_m;
    if (geo::coverage(cfg.geo, p, cfg.cue.tau_e_s, 0.0).inside && geo::enu_to_rbe(cfg.geo.site, p).range_m <= 100000.0) {
      brute = t;
      break;
    }
  }
  CHECK(c3->t_us == brute);
  const geo::Rbe truth = geo::enu_to_rbe(cfg.geo.site, sim.query_enu(3, c3->t_us).p_enu_m);
  CHECK(std::fabs(c3->cue.range_m - truth.range_m) <= 45.0);
  CHECK(std::fabs(c3->cue.bearing_rad - truth.b_rad) <= 0.0387 / 2);
  CHECK(std::fabs(c3->cue.elevation_rad - truth.e_rad) <= 0.0387 / 2);
  CHECK_FALSE(sim.cue(1).has_value());
  CHECK_FALSE(sim.cue(8).has_value());
  REQUIRE(sim.cue(12).has_value());
  CHECK(sim.cue(12)->t_us >= 2000000);
}

TEST_CASE("TargetSim::target_ids: the TV-SCN-004 TargetIds, strictly ascending", "[targets][targetsim]") {
  // CH10 TV-SCN-004 (EQ-10-006): three explicit targets and two groups (count 50 and 10) give the TargetIds
  // 0, 1, 2, 65536 - 65585, 131072 - 131081. The specs are handed over in another order; target_ids() lists every
  // target, also those not spawned yet or already ended.
  std::vector<TargetId> expect = {0, 1, 2};
  for (TargetId m = 0; m < 50; ++m) expect.push_back(65536 + m);
  for (TargetId m = 0; m < 10; ++m) expect.push_back(131072 + m);
  REQUIRE(expect.size() == 63);
  TargetSimConfig cfg = blair_config(20000000);
  std::vector<AircraftTargetSpec> specs;
  for (std::size_t q = 0; q < expect.size(); ++q) {
    AircraftTargetSpec s;
    s.id = expect[(q * 37) % expect.size()];  // 37 and 63 are coprime: a permutation
    s.t_spawn_us = static_cast<Time>(q % 3) * 5000000;
    s.life_us = 4000000;
    s.motion.init = AircraftInit{1000.0 * static_cast<double>(q), 50000.0, 3000.0, 250.0, 0.0, 0.0};  // straight line
    s.rcs = RcsMeanSpec{1.0};
    s.cue_range_m = 0.0;  // no cue (E-CFG finding only)
    specs.push_back(s);
  }
  Findings f;
  const TargetSim sim(cfg, specs, f);
  const std::span<const TargetId> ids = sim.target_ids();
  CHECK(sim.target_count() == 63);
  CHECK(std::vector<TargetId>(ids.begin(), ids.end()) == expect);
  for (std::size_t q = 1; q < ids.size(); ++q) CHECK(ids[q - 1] < ids[q]);
  // The listed targets include ones that are not alive at a given time.
  CHECK_FALSE(sim.query_enu(1, 0).alive);           // spawns at 5 s
  CHECK_FALSE(sim.query_enu(0, 19000000).alive);    // ended at 4 s
}

TEST_CASE("TargetSim errors name the TARGET_SIM source (CH12 12.3.3 events.csv ERROR row)", "[targets][targetsim]") {
  TargetSimConfig cfg = blair_config(100000000);
  Findings f;
  const TargetSim sim(cfg, {blair_spec(1, 4, 0, -1, 100000.0, cfg)}, f);
  try {
    (void)sim.query_enu(5, 1000);
    FAIL("no error for an unknown TargetId");
  } catch (const sim::core::RunAbort& e) {
    CHECK(e.error().src == sim::core::Source::TARGET_SIM);
    CHECK(e.error().cls == sim::core::ErrorClass::RES);
    CHECK(e.error().rule == "INTERNAL");
    CHECK(e.error().t_us == 1000);
  }
}

TEST_CASE("TargetSim findings: no cue without coverage, negative mean RCS (CH05 5.9.2, 5.10)", "[targets][targetsim]") {
  TargetSimConfig cfg = blair_config(20000000);
  {
    // behind the array face for its whole life, flying away: EQ-05-060 has no time, so no cue. W-NOCUE belongs to
    // scenario interpretation (CH10 10.5.2, TV-SCN-012 rows 20 and 21); the run does not write it again (CH05 5.9.2).
    AircraftTargetSpec s;
    s.id = 1;
    s.motion.init = AircraftInit{0.0, -60000.0, 3000.0, 250.0, geo::deg_to_rad(180.0), 0.0};
    s.rcs = RcsMeanSpec{1.0};
    s.cue_range_m = 100000.0;
    Findings f;
    const TargetSim sim(cfg, {s}, f);
    CHECK_FALSE(sim.cue(1).has_value());
    CHECK(f.empty());
  }
  {
    AircraftTargetSpec s;
    s.id = 2;
    s.motion.init = AircraftInit{0.0, 60000.0, 3000.0, 250.0, 0.0, 0.0};
    s.rcs = RcsMeanSpec{-1.0};
    s.cue_range_m = 100000.0;
    Findings f;
    const TargetSim sim(cfg, {s}, f);
    CHECK(count_rule(f, kRuleCfgRange) == 1);
    CHECK(has_error(f));
  }
}

namespace {
template <class F> struct TidOf;
template <class R, class... A> struct TidOf<R (*)(A...)> { using type = std::tuple_element_t<6, std::tuple<A...>>; };
using CueTid = TidOf<decltype(&make_cue)>::type;

// Largest bearing (rad) at elevation e that fov_angle_inside accepts, by bisection on [0, pi/2].
double bearing_limit(const geo::GeoConfig& cfg, double e_rad) {
  double lo = 0.0, hi = 1.5707963267948966;
  for (int i = 0; i < 60; ++i) {
    const double mid = 0.5 * (lo + hi);
    (geo::fov_angle_inside(cfg, mid, e_rad) ? lo : hi) = mid;
  }
  return lo;
}

// Draws make_cue for targets 1..n and compares each with the first draw of the same stream.
struct EdgeCount { int n = 0, first_outside = 0, unchanged_inside = 0, all_inside = 0; };
EdgeCount cue_edge_run(const geo::GeoConfig& cfg, const CueParams& prm, const geo::Rbe& truth, int n) {
  EdgeCount r;
  const Vec<3> p = geo::rbe_to_enu(cfg.site, truth);
  const ClassId cls = class_id("aircraft");
  for (int k = 1; k <= n; ++k) {
    const CueTid tid = static_cast<CueTid>(k);
    const sim::core::Cue c = make_cue(cfg, prm, p, 0, 7, 0, tid, cls);
    rng::Stream s(rng::derive_key(7, 0, rng::Purpose::Cue, tid, 0));
    const CueMeasurement first =
        cue_measurement(truth.range_m, truth.b_rad, truth.e_rad, prm.dr_m, cue_spacing(prm, cfg.site, truth.b_rad, truth.e_rad), s);
    ++r.n;
    if (cue_pointing_inside(cfg, CueMeasurement{c.range_m, c.bearing_rad, c.elevation_rad})) ++r.all_inside;
    if (!cue_pointing_inside(cfg, first)) ++r.first_outside;
    else if (c.bearing_rad == first.bearing_rad && c.elevation_rad == first.elevation_rad) ++r.unchanged_inside;
  }
  return r;
}

TargetSimConfig redraw_config() {
  TargetSimConfig cfg = blair_config(100000);
  cfg.geo = geo::make_geo_config(cfg.geo.site, geo::EarthVariant::CurvedSphere, geo::LosVariant::Spherical, 0.0, 0.002);
  cfg.cue.spacing_rad = geo::deg_to_rad(4.0);
  return cfg;
}

// Reference for these sea-level spherical fixtures: the local tangent plane is the horizon.
// Draw bearing then elevation even if the bearing alone rules out the pair.
std::optional<CueMeasurement> first_visible_draw(const TargetSimConfig& cfg, const geo::Rbe& truth, rng::Stream& s) {
  const double range = cfg.cue.dr_m * std::round(truth.range_m / cfg.cue.dr_m);
  for (int attempt = 0; attempt < 64; ++attempt) {
    const double b = truth.b_rad + cfg.cue.spacing_rad * (s.uniform01() - 0.5);
    const double e = truth.e_rad + cfg.cue.spacing_rad * (s.uniform01() - 0.5);
    if (geo::fov_angle_inside(cfg.geo, b, e) && e >= 0.0) return CueMeasurement{range, b, e};
  }
  return std::nullopt;
}
}  // namespace

TEST_CASE("Cue pointing stays inside the scan limits and above the horizon (cue edge fix)", "[targets][cue]") {
  const double deg = 3.14159265358979323846 / 180.0;
  CueParams prm;
  prm.mode = BeamSpacingMode::DECLARED;
  prm.spacing_rad = 4.0 * deg;  // cell +-2 deg around the truth
  prm.dr_m = 90.0;
  SECTION("bearing 0.5 deg inside the scan limit: draws past the limit are redrawn, inside draws are kept") {
    const geo::GeoConfig cfg = tt::blair_geo();
    const double e0 = 3.0 * deg;
    const double b0 = bearing_limit(cfg, e0) - 0.5 * deg;
    const EdgeCount r = cue_edge_run(cfg, prm, geo::Rbe{50000.0, b0, e0}, 2000);
    CHECK(r.all_inside == r.n);
    CHECK(r.first_outside > 0);                         // about 3/8 of the first draws fall past the limit
    CHECK(r.unchanged_inside == r.n - r.first_outside);  // a first draw inside is the cue (cues away from edges unchanged)
  }
  SECTION("elevation 0.6 deg on a curved Earth: draws below the horizon are redrawn") {
    const geo::GeoConfig cfg = geo::make_geo_config(tt::site_deg(37.0, 127.0, 0.0), geo::EarthVariant::CurvedSphere,
                                                    geo::LosVariant::Spherical, 0.0, 0.002);
    const EdgeCount r = cue_edge_run(cfg, prm, geo::Rbe{60000.0, 0.0, 0.6 * deg}, 2000);
    CHECK(r.all_inside == r.n);
    CHECK(r.first_outside > 0);
    CHECK(r.unchanged_inside == r.n - r.first_outside);
  }
}

TEST_CASE("Cue uses the first visible pair from one stream", "[targets][cue]") {
  const TargetSimConfig cfg = redraw_config();
  const Vec<3> p = geo::rbe_to_enu(cfg.geo.site, {50000.0, geo::deg_to_rad(59.5), geo::deg_to_rad(3.0)});
  const geo::Rbe truth = geo::enu_to_rbe(cfg.geo.site, p);
  struct Case { TargetId id; unsigned redraws; };
  for (const Case c : {Case{2, 0}, Case{5, 1}, Case{11, 3}}) {
    CAPTURE(c.id, c.redraws);
    rng::Stream reference(rng::derive_key(cfg.master, cfg.run, rng::Purpose::Cue, c.id, 0));
    const auto expected = first_visible_draw(cfg, truth, reference);
    REQUIRE(expected.has_value());
    REQUIRE(reference.draws() == 2 * (1 + c.redraws));
    rng::DrawSlot slot{};
    const auto cue = make_cue(cfg.geo, cfg.cue, p, 0, cfg.master, cfg.run, c.id, class_id("air"), &slot);
    CHECK(slot.streams == 1);
    CHECK(slot.draws == reference.draws());
    CHECK(cue.range_m == expected->range_m);
    CHECK(tt::bits(cue.bearing_rad) == tt::bits(expected->bearing_rad));
    CHECK(tt::bits(cue.elevation_rad) == tt::bits(expected->elevation_rad));
  }
}

TEST_CASE("Cue accepts attempt 64 or falls back to truth", "[targets][cue]") {
  TargetSimConfig cfg = redraw_config();
  cfg.geo.b_max_rad = geo::deg_to_rad(0.01);  // narrow scan window with the truth strictly inside
  const Vec<3> p = geo::rbe_to_enu(cfg.geo.site, {50000.0, geo::deg_to_rad(0.002), geo::deg_to_rad(3.0)});
  const geo::Rbe truth = geo::enu_to_rbe(cfg.geo.site, p);
  REQUIRE(geo::coverage(cfg.geo, p, cfg.cue.tau_e_s, 0.0).inside);
  for (TargetId id : {1, 127}) {
    CAPTURE(id);
    rng::Stream reference(rng::derive_key(cfg.master, cfg.run, rng::Purpose::Cue, id, 0));
    const auto expected = first_visible_draw(cfg, truth, reference);
    REQUIRE(expected.has_value() == (id == 127));  // ID 1 rejects all pairs, ID 127 accepts only the last
    REQUIRE(reference.draws() == 128);
    rng::DrawSlot slot{};
    const auto cue = make_cue(cfg.geo, cfg.cue, p, 0, cfg.master, cfg.run, id, class_id("air"), &slot);
    CHECK(slot.streams == 1);
    CHECK(slot.draws == 128);
    CHECK(cue.range_m == 50040.0);  // nearest 90 m bin to 50000 m, including on fallback
    CHECK(tt::bits(cue.bearing_rad) == tt::bits(expected ? expected->bearing_rad : truth.b_rad));
    CHECK(tt::bits(cue.elevation_rad) == tt::bits(expected ? expected->elevation_rad : truth.e_rad));
  }
}

TEST_CASE("TargetSim redraws cues at the scan edge and horizon", "[targets][cue][targetsim]") {
  const TargetSimConfig cfg = redraw_config();
  constexpr double arc_m = 50000.0;
  struct Case { TargetId id; double bearing_rad, altitude_m; unsigned redraws; };
  const Case cases[] = {{5, geo::deg_to_rad(59.5), 5000.0, 1}, {3, 0.0, 600.0, 2}};
  std::vector<AircraftTargetSpec> specs;
  for (const Case& c : cases) {
    AircraftTargetSpec spec;
    spec.id = c.id;
    spec.motion.init = AircraftInit{arc_m * std::sin(c.bearing_rad), arc_m * std::cos(c.bearing_rad),
                                   c.altitude_m, 250.0, 0.0, 0.0};
    spec.rcs = RcsMeanSpec{1.0};
    spec.cue_range_m = 60000.0;
    specs.push_back(spec);
  }
  Findings findings;
  const TargetSim sim(cfg, specs, findings);
  REQUIRE(findings.empty());
  for (const Case& c : cases) {
    CAPTURE(c.id);
    // Both aircraft spawn in coverage on grid time zero. Derive their pointings from the specified
    // surface arc, azimuth, and altitude, independently of TargetSim's trajectory and cue.
    const Vec<3> p = geo::sphere_to_enu(cfg.geo.site, arc_m, c.bearing_rad, c.altitude_m);
    rng::Stream reference(rng::derive_key(cfg.master, cfg.run, rng::Purpose::Cue, c.id, 0));
    const auto expected = first_visible_draw(cfg, geo::enu_to_rbe(cfg.geo.site, p), reference);
    REQUIRE(expected.has_value());
    REQUIRE(reference.draws() == 2 * (1 + c.redraws));
    const auto event = sim.cue(c.id);
    REQUIRE(event.has_value());
    CHECK(event->target == c.id);
    CHECK(event->t_us == 0);
    const auto& cue = event->cue;
    CHECK(cue.t_us == 0);
    CHECK(cue.range_m == expected->range_m);
    CHECK(std::fabs(cue.bearing_rad - expected->bearing_rad) <= 1e-14);
    CHECK(std::fabs(cue.elevation_rad - expected->elevation_rad) <= 1e-14);
    CHECK(geo::fov_angle_inside(cfg.geo, cue.bearing_rad, cue.elevation_rad));
    CHECK(geo::los_visible(cfg.geo, geo::rbe_to_enu(cfg.geo.site, {cue.range_m, cue.bearing_rad, cue.elevation_rad})));
  }
}
