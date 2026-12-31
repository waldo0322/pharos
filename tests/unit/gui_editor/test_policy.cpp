// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/test_policy.cpp: the policy slot model of CH13 13.2.3 (REQ-GUI-049, TST-GUI-023 second part):
// slot lists from the registry and the registration table, the lock of multi-layer items, policy.plugins, the CH08
// 8.6.2 name preview, the PluginMeta table and the CFG_COMBINATION rule-11 fix.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "core/config/values.hpp"
#include "gui/editor/policy_model.hpp"
#include "unit/gui_editor/editor_test_util.hpp"

using namespace edtest;
using ed::PolicyModel;
using ed::Slot;

namespace {

std::vector<std::string> ids(const PolicyModel& m, Slot s) {
  std::vector<std::string> out;
  for (const ed::SlotItem& it : m.items(s)) out.push_back(it.alg_id);
  return out;
}

// REQ-GUI-049 set, computed from the registry and the table independently of the model.
std::vector<std::string> expected(const reg::Registry& r, cfg::RegistrationTable t, std::string_view layer) {
  std::vector<std::string> out;
  for (const reg::Entry& e : r.entries()) {
    if (!e.is_alg() || e.status != reg::Status::kActive) continue;
    const bool registered = std::any_of(t.begin(), t.end(), [&](const auto* x) { return x->alg_id == e.id; });
    if (registered && std::find(e.layers.begin(), e.layers.end(), layer) != e.layers.end()) out.push_back(e.id);
  }
  return out;
}

}  // namespace

TEST_CASE("REQ-GUI-049: each slot lists the ACTIVE registered ALG items of that layer", "[gui_editor][policy]") {
  const PolicyModel m(test_registry(), test_plugins());
  CHECK(ids(m, Slot::L1) == expected(test_registry(), test_plugins(), "L1"));
  CHECK(ids(m, Slot::L2) == expected(test_registry(), test_plugins(), "L2"));
  CHECK(ids(m, Slot::L3) == expected(test_registry(), test_plugins(), "L3"));
  // The concrete lists of this build's test table (CH09 9.1.2 layers, CH08 TV-RRM-027 test plug-ins).
  CHECK(ids(m, Slot::L1) ==
        std::vector<std::string>{"ALG-EDF-v1", "ALG-EXT-TL1-v1", "ALG-MWMR-v1", "ALG-WB-v1"});
  CHECK(ids(m, Slot::L2) ==
        std::vector<std::string>{"ALG-DM-v1", "ALG-EXT-TL2-v1", "ALG-MWMR-v1", "ALG-WMDD-v1"});
  CHECK(ids(m, Slot::L3) == std::vector<std::string>{"ALG-EXT-TL3-v1"});
  CHECK(m.item("ALG-EXT-TL3-v1")->extension);
  CHECK_FALSE(m.item("ALG-EDF-v1")->extension);
  // An item of the registry that the table does not register is not offered (ALG-VKB-v1 here).
  CHECK(m.item("ALG-VKB-v1") == nullptr);
}

TEST_CASE("13.2.3: a multi-layer item fills and locks its slots; clearing frees them", "[gui_editor][policy]") {
  PolicyModel m(test_registry(), test_plugins());
  REQUIRE(m.choose(Slot::L1, "ALG-EDF-v1"));
  REQUIRE(m.choose(Slot::L2, "ALG-WMDD-v1"));
  CHECK(m.plugins() == std::vector<std::string>{"ALG-EDF-v1", "ALG-WMDD-v1"});
  CHECK(m.policy_name() == "Static+WMDD");
  REQUIRE(m.choose(Slot::L2, "ALG-MWMR-v1"));  // MWMR takes L1 + L2 (REQ-GUI-049 acceptance)
  for (const Slot s : {Slot::L1, Slot::L2}) {
    REQUIRE(m.chosen(s) != nullptr);
    CHECK(m.chosen(s)->alg_id == "ALG-MWMR-v1");
    CHECK(m.locked(s));
  }
  CHECK(m.chosen(Slot::L3) == nullptr);
  CHECK(m.plugins() == std::vector<std::string>{"ALG-MWMR-v1"});
  CHECK(m.policy_name() == "MWMR");
  m.clear(Slot::L2);
  for (const Slot s : {Slot::L1, Slot::L2, Slot::L3}) CHECK(m.chosen(s) == nullptr);
  CHECK(m.plugins().empty());
  CHECK_FALSE(m.choose(Slot::L2, "ALG-EDF-v1"));  // EDF takes L1 only
  REQUIRE(m.choose(Slot::L1, "ALG-MWMR-v1"));
  CHECK(m.locked(Slot::L2));
  CHECK_FALSE(m.locked(Slot::L3));
  REQUIRE(m.choose(Slot::L2, "ALG-DM-v1"));  // displaces MWMR from both of its slots
  CHECK(m.chosen(Slot::L1) == nullptr);
  CHECK(m.plugins() == std::vector<std::string>{"ALG-DM-v1"});
  CHECK(m.policy_name() == "?+DM");
}

TEST_CASE("CH08 8.6.2 names: host dispatch is EDF, equal neighbours once, no empty L3", "[gui_editor][policy]") {
  PolicyModel m(test_registry(), test_plugins());
  const std::vector<std::string> edf = {"ALG-EDF-v1"};
  m.load(edf);
  CHECK(m.policy_name() == "Static+EDF");  // EDF + host NP-EDF -> "EDF"
  const std::vector<std::string> l3 = {"ALG-EXT-TL3-v1", "ALG-EDF-v1"};
  m.load(l3);
  CHECK(m.plugins() == std::vector<std::string>{"ALG-EDF-v1", "ALG-EXT-TL3-v1"});  // plug-in order
  CHECK(m.policy_name() == "Static+EDF+TL3");  // TL3 has an object: its PluginMeta short name
}

TEST_CASE("REQ-GUI-049: L1 ALG-EDF-v1 + L3 test plug-in saved into the TV-SCN-017 base input validates (TV-SCN-017 #1)",
          "[gui_editor][policy][TV-SCN-017]") {
  const fs::path dir = scratch("tst_gui_023_policy");
  std::string base = read_text(scenario_file("scn_arc_single"));
  base += "\n[radar_control]\npolicy_may_change = [\"K\", \"SHED\", \"REJECT\"]\n";
  const fs::path in = dir / "tv_scn_017.toml";
  write_text(in, base);
  std::int64_t w = 0;
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(in)));
  (void)settle(e, w);
  PolicyModel m = e.policy();
  REQUIRE(m.choose(Slot::L1, "ALG-EDF-v1"));
  REQUIRE(m.choose(Slot::L3, "ALG-EXT-TL3-v1"));
  e.queue_edit([m](ed::ScenarioDoc& d) { return ed::write_policy(d, m); });
  e.edit(UserEventArgs{});  // the EDIT_VALUE the screen raises
  const auto ev = settle(e, w);
  INFO(lines(e.last_validation()->messages));
  CHECK(validation_done(ev).attrs.valid);
  const fs::path out = dir / "saved.toml";
  e.save(save_args(out, "SCN-TV-017-1"));
  REQUIRE(e.last_save().ok());
  ed::EditorService again(editor_config());
  REQUIRE(again.open(utf8(out)));
  const auto ev2 = settle(again, w);
  INFO(lines(again.last_validation()->messages));
  CHECK(validation_done(ev2).attrs.valid);
  const auto* list = again.doc()->find("policy.plugins");
  REQUIRE(list != nullptr);
  CHECK(sim::core::config::value_text(*list) == "[\"ALG-EDF-v1\", \"ALG-EXT-TL3-v1\"]");
  CHECK(again.identity().policy_name == "Static+EDF+TL3");
}

TEST_CASE("Explicit policy order retains surviving owners in both validation and launch", "[gui_editor][policy]") {
  auto source = read_text(scenario_file("scn_arc_single"));
  source += "\n[policy]\nplugins = [\"ALG-EDF-v1\", \"ALG-DM-v1\"]\norder = [\"ALG-DM-v1\", \"ALG-EDF-v1\"]\n";
  const auto path = scratch("policy_explicit_order") / "source.toml";
  write_text(path, source);
  ed::EditorService editor(editor_config());
  REQUIRE(editor.open(utf8(path)));
  std::int64_t wall = 0;
  settle(editor, wall);
  REQUIRE(editor.last_validation()->valid);
  UserEventArgs change;
  change.field = UserEventArgs::RunField::POLICY;
  change.policy_plugins = std::vector<std::string>{"ALG-WB-v1", "ALG-DM-v1", "ALG-WB-v1"};
  editor.edit(change);
  settle(editor, wall);
  const auto* result = editor.last_validation();
  REQUIRE(result->config);
  const auto* order = result->config->find("policy.order");
  REQUIRE(order);
  CHECK(sim::core::config::value_text(*order) == "[\"ALG-DM-v1\", \"ALG-WB-v1\"]");
  CHECK(editor.start_request(UserEventArgs::StartChoice::NONE, {}).policy_assignment == result->input.policy_assignment);
  CHECK(editor.effective_components() == std::vector<std::string>{"ALG-WB-v1", "ALG-DM-v1"});
  change.policy_plugins = std::vector<std::string>{"ALG-WB-v1"};
  editor.edit(change);
  settle(editor,wall);
  change.policy_plugins = std::vector<std::string>{"ALG-WB-v1","ALG-DM-v1"};
  editor.edit(change);
  settle(editor,wall);
  REQUIRE(editor.last_validation()->config);
  CHECK(sim::core::config::value_text(*editor.last_validation()->config->find("policy.order")) ==
        "[\"ALG-WB-v1\", \"ALG-DM-v1\"]");
  change.policy_plugins = std::vector<std::string>{"ALG-EDF-v1","ALG-DM-v1"};
  editor.edit(change);
  settle(editor,wall);
  REQUIRE(editor.last_validation()->valid);
  UserEventArgs copy;
  const auto saved = path.parent_path() / "copy.toml";
  copy.path = utf8(saved);
  copy.text = "SCN-A-DELIVERY-ORDER";
  REQUIRE(editor.copy_scenario(copy).empty());
  ed::EditorService reopened(editor_config());
  REQUIRE(reopened.open(utf8(saved)));
  settle(reopened,wall);
  REQUIRE(reopened.last_validation()->valid);
  REQUIRE(reopened.doc()->find("policy.order"));
  CHECK(sim::core::config::value_text(*reopened.doc()->find("policy.order")) ==
        "[\"ALG-DM-v1\", \"ALG-EDF-v1\"]");
  CHECK(read_text(path) == source);

  // Restore a run-only order recorded by A, even when its source file names the opposite order.
  change.policy_delivery_order = std::vector<std::string>{"ALG-EDF-v1", "ALG-DM-v1"};
  editor.edit(change);
  settle(editor, wall);
  REQUIRE(editor.last_validation()->valid);
  const auto* restored = editor.last_validation()->config->find("policy.order");
  REQUIRE(restored);
  CHECK(sim::core::config::value_text(*restored) == "[\"ALG-EDF-v1\", \"ALG-DM-v1\"]");
  CHECK(editor.start_request(UserEventArgs::StartChoice::NONE, {}).policy_assignment ==
        editor.last_validation()->input.policy_assignment);
}

TEST_CASE("PluginMeta table rows (13.2.3)", "[gui_editor][policy]") {
  const PolicyModel m(test_registry(), test_plugins());
  const fs::path p = scenario_file("scn_arc_single");
  ed::OpenResult r = ed::open_scenario(read_text(p), p, "scenarios/scn_arc_single.toml");
  REQUIRE(r.doc);
  const auto tl3 = m.meta_row("ALG-EXT-TL3-v1", *r.doc, nullptr, schema(), {});
  REQUIRE(tl3);
  CHECK(tl3->short_name == "TL3");
  CHECK(tl3->layers == std::vector<std::string>{"L3"});
  CHECK(tl3->variant == "TEST");
  CHECK(tl3->requires_may_change == std::vector<std::string>{"SHED", "REJECT"});
  CHECK_FALSE(tl3->requires_from_validation);
  REQUIRE(tl3->decision_kinds.size() == 1);
  CHECK(tl3->decision_kinds[0].name == "ADMIT");
  CHECK(tl3->counters == std::vector<std::string>{"shed_tracks"});
  CHECK(tl3->admission_release_rule == "released when the track is deleted");
  const auto edf = m.meta_row("ALG-EDF-v1", *r.doc, nullptr, schema(), {});
  REQUIRE(edf);
  CHECK(edf->variant == "STATIC");
  CHECK_FALSE(m.meta_row("ALG-VKB-v1", *r.doc, nullptr, schema(), {}).has_value());
}

TEST_CASE("CFG_COMBINATION rule 11: the 'add that item' fix adds the missing tokens (13.2.3)", "[gui_editor][policy]") {
  const fs::path dir = scratch("rule11");
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "k = [2]", "k = [1]");  // band k differs from dwells = 2: ALG-EDF-v1 requires K (CH09 9.1.3)
  text += "\n[radar_control]\npolicy_may_change = []\n";
  const fs::path in = dir / "rule11.toml";
  write_text(in, text);
  std::int64_t w = 0;
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(in)));
  const auto ev = settle(e, w);
  CHECK_FALSE(validation_done(ev).attrs.valid);
  const cfg::Message* rule11 = nullptr;
  for (const cfg::Message& m : e.last_validation()->messages) {
    if (ed::missing_may_change(m)) rule11 = &m;
  }
  INFO(lines(e.last_validation()->messages));
  REQUIRE(rule11 != nullptr);
  CHECK(*ed::missing_may_change(*rule11) == std::vector<std::string>{"K"});
  const cfg::Message fix = *rule11;
  e.queue_edit([fix](ed::ScenarioDoc& d) { return ed::add_may_change(d, fix); });
  e.edit(UserEventArgs{});
  const auto ev2 = settle(e, w);
  INFO(lines(e.last_validation()->messages));
  CHECK(validation_done(ev2).attrs.valid);
  const auto* list = e.doc()->find("radar_control.policy_may_change");
  REQUIRE(list != nullptr);
  CHECK(std::find_if(list->as_array().begin(), list->as_array().end(),
                     [](const auto& v) { return v.as_string() == "K"; }) != list->as_array().end());
}
