// SPDX-License-Identifier: MIT
// The public geo header is part of the plugin API (CH04 4.4.6, CH02 2.1.3): it must compile on its own,
// with nothing included before it, and a plugin-style caller needs nothing else to use it.
#include <pharos/geo.hpp>  // first include on purpose

#include <type_traits>

#include <catch2/catch_test_macros.hpp>

namespace {

// What a plugin does with RadarView::geo() (CH04 4.4.6 example): coverage of a predicted position.
bool predicted_inside(const sim::geo::GeoConfig& cfg, const sim::Vec<3>& p, double tau_e_s) {
  return sim::geo::coverage(cfg, p, tau_e_s, 0.0).inside;
}

}  // namespace

TEST_CASE("pharos/geo.hpp is self-contained and stateless", "[geo][api]") {
  STATIC_REQUIRE(std::is_trivially_copyable_v<sim::geo::GeoConfig>);
  STATIC_REQUIRE(std::is_aggregate_v<sim::geo::Site>);
  STATIC_REQUIRE(sizeof(sim::geo::CoverageReason) == 1);
  sim::geo::GeoConfig cfg{};
  cfg.site.r_fe.m[0][0] = 1.0;  // identity FACE, alpha_f = 0, e_b = 0
  cfg.site.r_fe.m[1][1] = 1.0;
  cfg.site.r_fe.m[2][2] = 1.0;
  cfg.site.rg_m = 6.4e6;
  cfg.los = sim::geo::LosVariant::None;
  cfg.b_max_rad = sim::geo::deg_to_rad(60.0);
  cfg.eb_max_rad = sim::geo::deg_to_rad(60.0);
  cfg.eps_rad = 1e-9;
  cfg.td_s = 0.001;
  const sim::Vec<3> p{{0.0, 50000.0, 1000.0}};
  CHECK(predicted_inside(cfg, p, 93.6e-6));
  // same inputs, same bits
  const sim::geo::Rbe a = sim::geo::enu_to_rbe(cfg.site, p);
  const sim::geo::Rbe b = sim::geo::enu_to_rbe(cfg.site, p);
  CHECK(a.range_m == b.range_m);
  CHECK(a.b_rad == b.b_rad);
  CHECK(a.e_rad == b.e_rad);
}
