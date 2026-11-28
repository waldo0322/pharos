// SPDX-License-Identifier: MIT
// The plug-ins of this unit at configuration stage S2 (CH02 Algorithm 2.6 through core::config::check_plugins, the
// one S2_CALL implementation of the tree): the embedded configuration schema and registry, a registration table of
// ALG-EDF-v1 and the four plug-ins. Checks combination rule 11 for ALG-VKB-v1 K-SELECT (CH09 9.1.3, 9.6.4) and the
// layer rules of CH09 9.1.2 / CH08 8.6.2 for the lists these plug-ins appear in.
#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/layers.hpp"
#include "core/config/messages.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/schema.hpp"
#include "core/serial/toml_tree.hpp"
#include "registry_check.hpp"

extern const sim::plugin::detail::Registration sim_reg_edf;    // src/plugins/edf/edf.cpp
extern const sim::plugin::detail::Registration sim_reg_mwmr;   // src/plugins/mwmr/mwmr.cpp
extern const sim::plugin::detail::Registration sim_reg_tb;     // src/plugins/tb/tb.cpp
extern const sim::plugin::detail::Registration sim_reg_vkb;    // src/plugins/vkb/vkb.cpp
extern const sim::plugin::detail::Registration sim_reg_wb;     // src/plugins/wb/wb.cpp

namespace cfg = sim::core::config;

namespace {

// ALG ID byte order (CH02 2.7a.1).
const sim::plugin::detail::Registration* const kTable[] = {&sim_reg_edf, &sim_reg_mwmr, &sim_reg_tb, &sim_reg_vkb,
                                                           &sim_reg_wb};

const cfg::Schema& schema() {
  static const cfg::Schema s = [] {
    std::string error;
    std::optional<cfg::Schema> loaded = cfg::Schema::load_embedded(&error);
    INFO(error);
    REQUIRE(loaded.has_value());
    return std::move(*loaded);
  }();
  return s;
}

// (rule, text) of every S2 error, and (severity, text) of every warning, for policy.plugins = list and a TOML body.
std::vector<std::pair<std::string, std::string>> s2(const std::string& list, const std::string& body) {
  sim::serial::TomlParseResult c = sim::serial::parse_toml("[policy]\nplugins = " + list + "\n" + body);
  REQUIRE(c.ok());
  const cfg::Merged d{};
  cfg::ValidationLog log;
  cfg::check_plugins(c.root, d, schema(), l1test::registry(), {}, kTable, log);
  std::vector<std::pair<std::string, std::string>> out;
  for (const cfg::Message& m : log.messages()) out.emplace_back(m.error() ? m.rule : m.severity, m.text);
  return out;
}

using Msgs = std::vector<std::pair<std::string, std::string>>;

}  // namespace

TEST_CASE("ALG-VKB-v1 K-SELECT needs K in radar_control.policy_may_change (CH10 rule 11, CH09 9.6.4)", "[vkb][s2]") {
  const std::string k_select = "[alg.vkb]\nsnr_control = \"K-SELECT\"\n";
  // CH10 10.5.2 rule 11: "<id> requires <tokens>, which radar_control.policy_may_change does not allow".
  CHECK(s2("[\"ALG-VKB-v1\"]", k_select + "[radar_control]\npolicy_may_change = []\n") ==
        Msgs{{"CFG_COMBINATION", "ALG-VKB-v1 requires K, which radar_control.policy_may_change does not allow"}});
  CHECK(s2("[\"ALG-VKB-v1\"]", k_select + "[radar_control]\npolicy_may_change = [\"K\"]\n").empty());
  CHECK(s2("[\"ALG-VKB-v1\"]", "[alg.vkb]\nsnr_control = \"OFF\"\n[radar_control]\npolicy_may_change = []\n").empty());
}

TEST_CASE("Policy lists with the plug-ins of this unit (CH09 9.1.2 layer table)", "[s2]") {
  const std::string body = "[radar_control]\npolicy_may_change = []\n";
  // Accepted: an L1-only item alone or with one L2-only item; a composite item alone.
  for (const char* list : {"[\"ALG-VKB-v1\"]", "[\"ALG-WB-v1\"]", "[\"ALG-MWMR-v1\"]", "[\"ALG-EDF-v1\", \"ALG-TB-v1\"]",
                           "[\"ALG-TB-v1\", \"ALG-VKB-v1\"]", "[\"ALG-WB-v1\", \"ALG-TB-v1\"]"}) {
    INFO(list);
    CHECK(s2(list, body).empty());
  }
  CHECK(s2("[\"ALG-VKB-v1\", \"ALG-WB-v1\"]", body) ==
        Msgs{{"CFG_PLUGIN", "layer L1 is taken by ALG-VKB-v1 and ALG-WB-v1. Keep one of these two IDs in policy.plugins."}});
  CHECK(s2("[\"ALG-MWMR-v1\", \"ALG-TB-v1\"]", body) ==
        Msgs{{"CFG_PLUGIN", "layer L2 is taken by ALG-MWMR-v1 and ALG-TB-v1. Keep one of these two IDs in policy.plugins."}});
  CHECK(s2("[\"ALG-MWMR-v1\", \"ALG-EDF-v1\"]", body) ==
        Msgs{{"CFG_PLUGIN", "layer L1 is taken by ALG-MWMR-v1 and ALG-EDF-v1. Keep one of these two IDs in policy.plugins."}});
  CHECK(s2("[\"ALG-TB-v1\"]", body) == Msgs{{"CFG_PLUGIN", "no plugin takes layer L1. Select one L1 owner, for example ALG-EDF-v1 with this L2 policy."}});
}
