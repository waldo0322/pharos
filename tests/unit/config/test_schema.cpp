// SPDX-License-Identifier: MIT
// tests/unit/config/test_schema.cpp: the embedded configuration schema (CH10 10.1.7) as the resolver reads it:
// element count and fields (layer and class included), the type / range / len grammars, path lookups of class,
// plug-in and group keys, and the registry names the S2 rules use.
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>

#include "core/config/schema.hpp"
#include "core/config/values.hpp"
#include "core/registry/ids.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::TomlValue;

}  // namespace

TEST_CASE("the embedded schema loads with every condition parsed", "[config][schema]") {
  const cfg::Schema& s = schema();
  // The elements of the built-in entries; a user's copy may add extension entries (ALG-EXT-, CH02 2.7a.5) with
  // parameters of their own.
  std::size_t builtin = 0;
  for (const cfg::Element& e : s.elements()) {
    if (e.item.empty() || !reg::is_extension_id(e.item[0])) ++builtin;
  }
  CHECK(builtin == 328);
  const cfg::Element* p = s.find("radar_control.pfa_lin");
  REQUIRE(p);
  CHECK(p->type.kind == cfg::TypeSpec::Kind::kFloat);
  CHECK(p->default_value->as_float() == 1e-6);
  CHECK(p->range.text() == "[1.0e-12, 1.0e-2]");
  CHECK(p->allows(cfg::kFilePreset));
  CHECK(p->layer == reg::Layer::kReference);
  CHECK(p->key_class == reg::VariantClass::kStandard);
  // CH10 10.3.1: the track class of a target defaults to the standard class.
  const cfg::Element* tc = s.find("target.track_class");
  REQUIRE(tc);
  CHECK(tc->default_if.empty());
  REQUIRE(tc->default_value.has_value());
  CHECK(tc->default_value->as_string() == "aircraft");
  CHECK(tc->required_if_text.empty());
  CHECK(tc->layer == reg::Layer::kScenario);
  // CH10 10.1.6a: a per-kind default.
  const cfg::Element* outside = s.find("target.spawn_outside_ok");
  REQUIRE(outside);
  REQUIRE(outside->default_if.size() == 1);
  CHECK(outside->default_if[0].when_text ==
        "key kind = BLAIR-PRESET or key kind = AIRCRAFT-SEGMENTS or key kind = AIRCRAFT-RANDOM or key kind = AIRCRAFT-ARC");
  CHECK(outside->default_if[0].value.as_bool() == false);
  CHECK_FALSE(outside->default_value.has_value());
  const cfg::Element* preset = s.find("target.preset");
  REQUIRE(preset);
  CHECK_FALSE(preset->optional);
  CHECK(preset->required_if_text == "key kind = BLAIR-PRESET");
  // CH10 10.1.6a: per-kind guards of the target fields.
  CHECK(s.find("target.segments.x0_m")->required_if_text == "key kind = AIRCRAFT-SEGMENTS or key kind = AIRCRAFT-RANDOM");
  CHECK(s.find("target.arc.turns")->optional);
  // CH10 10.1.7 class field: a key's own class, or the class of enumeration values and variants.
  CHECK(s.find("oracle.enabled")->key_class == reg::VariantClass::kExperimental);
  CHECK(s.find("oracle.enabled")->layer == reg::Layer::kExperiment);
  const cfg::Element* kind = s.find("target.kind");
  CHECK(kind->key_class == reg::VariantClass::kStandard);
  CHECK(kind->class_of_value("AIRCRAFT-RANDOM") == reg::VariantClass::kExperimental);
  CHECK(kind->class_of_value("AIRCRAFT-ARC") == reg::VariantClass::kStandard);
  const cfg::Element* lookcomb = s.find("models.MDL-RAD-LOOKCOMB-v1");
  REQUIRE(lookcomb);
  CHECK(lookcomb->class_of_value("BLAIR-OR") == reg::VariantClass::kValidation);
  CHECK(lookcomb->class_of_value("NCI") == reg::VariantClass::kStandard);
  CHECK(lookcomb->layer == reg::Layer::kReference);
  CHECK(s.find("meta.title")->layer == reg::Layer::kUserPreference);
  CHECK(s.find("meta.title")->len.max == 200);
  // CH10 10.1.7: no models.<ID> for an item of one variant.
  CHECK(s.find("models.MDL-TGT-CUE-v1") == nullptr);
}

TEST_CASE("type grammar of CH10 10.1.7", "[config][schema]") {
  auto t = cfg::parse_type("array<enum{K, SHED, REJECT}>");
  REQUIRE(t);
  CHECK(t->kind == cfg::TypeSpec::Kind::kArray);
  CHECK(t->element->kind == cfg::TypeSpec::Kind::kEnum);
  CHECK(t->element->values.size() == 3);
  CHECK(t->leaf().has_value("SHED"));
  CHECK(cfg::parse_type("array<array<float64>>")->element->element->kind == cfg::TypeSpec::Kind::kFloat);
  CHECK(cfg::parse_type("turn-list")->kind == cfg::TypeSpec::Kind::kTurnList);
  CHECK_FALSE(cfg::parse_type("enum{}"));
  CHECK_FALSE(cfg::parse_type("array<int>"));
  CHECK_FALSE(cfg::parse_type("float"));
}

TEST_CASE("range grammar of CH10 10.1.7 with exact int64 bounds", "[config][schema]") {
  auto r = cfg::RangeSpec::parse("[1, 2251799813685247]");
  REQUIRE(r);
  CHECK(r->contains(TomlValue::integer(1)));
  CHECK(r->contains(TomlValue::integer(2251799813685247)));
  CHECK_FALSE(r->contains(TomlValue::integer(0)));
  CHECK_FALSE(r->contains(TomlValue::integer(2251799813685248)));
  auto h = cfg::RangeSpec::parse("[0, 9223372036854775807]");
  REQUIRE(h);
  CHECK(h->contains(TomlValue::integer(9223372036854775807)));
  auto open = cfg::RangeSpec::parse("(0, 1)");
  CHECK_FALSE(open->contains(TomlValue::real(0.0)));
  CHECK(open->contains(TomlValue::real(0.5)));
  CHECK_FALSE(open->contains(TomlValue::real(1.0)));
  auto inf = cfg::RangeSpec::parse("[0, inf)");
  CHECK(inf->contains(TomlValue::real(1e300)));
  CHECK_FALSE(inf->contains(TomlValue::real(-1e-300)));
  auto fixed = cfg::RangeSpec::parse("68.64655");
  CHECK(fixed->contains(TomlValue::real(68.64655)));
  CHECK_FALSE(fixed->contains(TomlValue::real(7 * 9.80665)));  // 68.64654999999999 (TV-SCN-002)
  auto set = cfg::RangeSpec::parse("{360, 720}");
  CHECK(set->contains(TomlValue::real(720.0)));
  CHECK_FALSE(set->contains(TomlValue::integer(361)));
  // A float against an integer bound and an integer against a fractional bound.
  auto mixed = cfg::RangeSpec::parse("[1.0e-12, 1.0e-2]");
  CHECK_FALSE(mixed->contains(TomlValue::integer(1)));
  CHECK(cfg::RangeSpec::parse("(0.5, 2]")->contains(TomlValue::integer(1)));
  CHECK_FALSE(cfg::RangeSpec::parse("[1, 2"));
  CHECK_FALSE(cfg::RangeSpec::parse("abc"));
  CHECK(cfg::LenSpec::parse("2-2")->min == 2);
  CHECK(cfg::LenSpec::parse("=target_group.rcs_set_m2")->same_as == "target_group.rcs_set_m2");
  CHECK_FALSE(cfg::LenSpec::parse("3-1"));
}

TEST_CASE("concrete paths find their schema elements", "[config][schema]") {
  const cfg::Schema& s = schema();
  const auto dw = s.match("track_class.fighter.dwells");
  REQUIRE(dw.element);
  CHECK(dw.element->path == "track_class.*.dwells");
  CHECK(dw.cls == "fighter");
  const auto k = s.match("alg.edf.aircraft.k");
  REQUIRE(k.element);
  CHECK(k.element->path == "alg.edf.*.k");
  CHECK(k.cls == "aircraft");
  CHECK(s.match("alg.vkb.analytic.sigma_mps2").element->scope == cfg::Scope::kPlugin);
  // Group fields passed to members use the target rows (CH10 10.3.7).
  CHECK(s.match("target_group.cue_range_m").element->path == "target.cue_range_m");
  CHECK(s.match("target_group.aircraft.markov.turn_min_s").element->path == "target.aircraft.markov.turn_min_s");
  CHECK_FALSE(s.match("target_group.segments.x0_m").element);
  CHECK(s.is_table("radar.waveform"));
  CHECK(s.is_table("track_class.anything"));
  CHECK(s.is_table("alg.edf.aircraft"));
  CHECK_FALSE(s.is_table("radar_control.waveform"));
  CHECK(s.is_plugin_key("hpedf", "k_permille"));
  CHECK_FALSE(s.is_plugin_key("edf", "band_eval"));  // an internal constant of ALG-EDF-v1 (CH09 9.2)
  // Class keys of the standard class take class_values, other classes the element's own (CH10 10.1.7, 10.6.2).
  const cfg::Element* alat = s.find("track_class.*.a_lat_max_mps2");
  CHECK(alat->class_default("aircraft")->as_float() == 68.64655);
  CHECK(s.find("track_class.*.a_lon_max_mps2")->class_default("aircraft")->as_float() == 19.6133);
  CHECK_FALSE(alat->class_default("fighter").has_value());
  CHECK(s.find("track_class.*.weight")->class_default("fighter")->as_float() == 1.0);
  CHECK(cfg::is_predefined_class("aircraft"));
  CHECK_FALSE(cfg::is_predefined_class("fighter"));
  CHECK(alat->class_range("aircraft").text() == "(0, 200]");
  CHECK(alat->class_range("fighter").text() == "(0, 1000]");
}

TEST_CASE("the variant names and keys of the S2 rules exist in the registry and schema", "[config][schema]") {
  const reg::Registry& r = registry();
  const std::pair<std::string_view, std::string_view> variants[] = {
      {"MDL-RAD-LOOKCOMB-v1", "NCI"},        {"MDL-RAD-LOOKCOMB-v1", "BLAIR-OR"},     {"MDL-TGT-RCSFLUCT-v1", "SW2"},
      {"MDL-TGT-RCSFLUCT-v1", "SW4"},        {"MDL-TGT-RCSCORR-v1", "OU-GRID"},       {"MDL-GEO-EARTH-v1", "FLAT"},
      {"MDL-GEO-EARTH-v1", "CURVED-SPHERE"}, {"MDL-GEO-LOS-v1", "NONE"},              {"MDL-TRK-ASSOC-v1", "IPDA-PDA"},
      {"MDL-RAD-PATTERN-v1", "GAUSS"},       {"MDL-RAD-MONOPULSE-v1", "BLAIR-SIGNAL"}, {"MDL-RRM-SEARCH-v1", "SCHEDULED"},
      {"MDL-RAD-RANGE-v1", "SNR-GAUSS"},     {"MDL-RAD-FA-v1", "OFF"},                {"MDL-TRK-CONFIRM-v1", "IMMEDIATE"},
      {"MDL-RAD-RANGE-v1", "ABS-GRID"},      {"MDL-RRM-TIMELINE-v1", "PLANNED"},      {"MDL-RRM-DECOVH-v1", "HOLD-DECLARED"},
      {"MDL-RAD-MONOPULSE-v1", "BLAIR-CAL"},
  };
  for (const auto& [id, v] : variants) {
    INFO(id << ":" << v);
    const reg::Entry* e = r.find(id);
    REQUIRE(e);
    CHECK(e->find_variant(v) != nullptr);
  }
  for (std::string_view key :
       {"tracker.assoc.opportunistic", "oracle.enabled", "tracker.meas.range_per_look", "track_mgmt.init_dwells",
        "radar.max_dwells_per_look", "target.cue_range_rule",
        "target.aircraft.markov.turn_min_s", "target.aircraft.markov.accel_max_mps2", "alg.vkb.t_min_us",
        "alg.wb.t_max_us", "target_model.aircraft.lat_limit_mps2",
        "target_model.aircraft.rise_us", "target.aircraft.weave.amp_radps", "target.aircraft.weave.freq_radps",
        "target.aircraft.weave.start_us", "target.aircraft.weave.end_us", "target.aircraft.singer.sigma_mps2",
        "track_mgmt.init_max_looks", "track_mgmt.n_init", "track_mgmt.confirm.m", "track_mgmt.confirm.n",
        "track_mgmt.p0", "track_mgmt.exist.tau_del", "track_mgmt.confirm.p_init", "track_mgmt.confirm.p_confirm",
        "evaluation.assign.diverge_thr", "evaluation.assign.assign_thr", "evaluation.stat.two_stage",
        "evaluation.stat.runs_total_stage2", "evaluation.stat.runs_stage1", "alg.qram.periods_us",
        "evaluation.survival.report_times_s", "evaluation.rt.quantiles", "site.height_m", "site.face_azimuth_deg",
        "track_mgmt.exist.lambda_per_s", "alg.mwmr.wcet_basis", "alg.mwmr.wcet_source",
        "radar_control.policy_may_change", "policy.plugins", "radar.waveform.dr_m", "radar.waveform.n_sub",
        "radar.waveform.tau_e_s", "radar.range.track_gate_half_m", "search.dwells_per_frame", "search.frame_us",
        "search.block_us", "search.block_period_us", "alg.qram.k_set", "alg.mwmr.maneuver_mode"}) {
    INFO(key);
    CHECK(schema().match(key).element != nullptr);
  }
  // Internal constants the rules read are no keys (CH05 5.2.9, CH07 7.8.4).
  CHECK(schema().find("target_model.aircraft.min_speed_mps") == nullptr);
  CHECK(schema().find("track_mgmt.exist.p_clamp") == nullptr);
}

TEST_CASE("value rules: float64 places take integers up to 2^53, enumerations and element fields", "[config][schema]") {
  TomlValue v = TomlValue::integer(1);
  CHECK(cfg::check_type(*cfg::parse_type("float64"), v).issue == cfg::TypeIssue::kNone);
  CHECK(v.is_float());
  TomlValue big = TomlValue::integer((std::int64_t{1} << 53) + 1);
  CHECK(cfg::check_type(*cfg::parse_type("float64"), big).issue == cfg::TypeIssue::kType);
  TomlValue f = TomlValue::real(3.0);
  CHECK(cfg::check_type(*cfg::parse_type("int64"), f).issue == cfg::TypeIssue::kType);
  TomlValue e = TomlValue::string("PULSE");
  CHECK(cfg::check_type(*cfg::parse_type("array<enum{K, SHED}>"), e).issue == cfg::TypeIssue::kType);
  TomlValue arr = TomlValue::array({TomlValue::string("PULSE")});
  CHECK(cfg::check_type(*cfg::parse_type("array<enum{K, SHED}>"), arr).issue == cfg::TypeIssue::kEnum);
  TomlValue bp = TomlValue::array({TomlValue::array({TomlValue::integer(0), TomlValue::integer(2)})});
  CHECK(cfg::check_type(*cfg::parse_type("breakpoints"), bp).issue == cfg::TypeIssue::kNone);
  CHECK(bp.as_array()[0].as_array()[1].is_float());
  sim::serial::TomlTable turn{{"t_on_us", TomlValue::integer(1)}, {"n_g", TomlValue::integer(3)}, {"side", TomlValue::string("UP")}};
  TomlValue turns = TomlValue::array({TomlValue::table(turn)});
  CHECK(cfg::check_type(*cfg::parse_type("turn-list"), turns).issue == cfg::TypeIssue::kEnum);
  sim::serial::TomlTable bad{{"t_on_us", TomlValue::integer(1)}, {"spin", TomlValue::integer(3)}};
  TomlValue turns2 = TomlValue::array({TomlValue::table(bad)});
  CHECK(cfg::check_type(*cfg::parse_type("turn-list"), turns2).issue == cfg::TypeIssue::kUnknownField);
  CHECK(cfg::value_matches(TomlValue::string("ON"), "ON"));
  CHECK(cfg::value_matches(TomlValue::boolean(true), "true"));
  CHECK(cfg::value_matches(TomlValue::integer(-3), "-3"));
  CHECK(cfg::value_matches(TomlValue::real(0.5), "0.5"));
}
