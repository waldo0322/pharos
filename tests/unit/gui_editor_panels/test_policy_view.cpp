// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_policy_view.cpp: the headless part of the POLICY screen (CH13 13.2.3, REQ-GUI-049,
// TST-GUI-023 second part): the slots the screen shows, the lock of a multi-layer item through the screen edits,
// TV-SCN-017 #1 through the screen edits, the rule-11 button, and the PluginMeta rows.
#include <catch2/catch_test_macros.hpp>

#include <xmmintrin.h>

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/config/values.hpp"
#include "gui/panels/editor/policy_view.hpp"
#include "gui/panels/editor/setup_inspector.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"
#if defined(GUI_EDITOR_HAVE_SCENARIO)
#include "unit/gui_editor/world_stage.hpp"
#endif

using namespace eptest;
using namespace sim::gui::editor_panels;
using ed::Slot;
using sim::gui::GuiState;
using sim::gui::Strings;

namespace {

std::vector<std::string> ids(std::span<const ed::SlotItem> items) {
  std::vector<std::string> out;
  for (const ed::SlotItem& it : items) out.push_back(it.alg_id);
  return out;
}

// REQ-GUI-049 set from the registry and the registration table, independently of the models.
std::vector<std::string> expected(std::string_view layer) {
  std::vector<std::string> out;
  const cfg::RegistrationTable t = test_plugins();
  for (const reg::Entry& e : test_registry().entries()) {
    if (!e.is_alg() || e.status != reg::Status::kActive) continue;
    const bool registered = std::any_of(t.begin(), t.end(), [&](const auto* x) { return x->alg_id == e.id; });
    if (registered && std::find(e.layers.begin(), e.layers.end(), layer) != e.layers.end()) out.push_back(e.id);
  }
  return out;
}

namespace pl = sim::plugin;

pl::MayChangeMask fails_for_reserve(const pl::ParamSet& p) {
  _mm_setcsr(_mm_getcsr() ^ 0x6000u);
  for (const auto cls : p.class_names()) {
    if (cls == "reserve") throw std::runtime_error("no reserve");
  }
  return p.class_names().size() == 1 && p.class_names().front() == "aircraft"
             ? static_cast<pl::MayChangeMask>(pl::MayChange::K) : 0;
}

enum class Failure { None, Factory, Meta, Policy };

class InspectionProbe final : public pl::IPlugin {
 public:
  explicit InspectionProbe(Failure failure) : failure_(failure) { meta_.short_name = "Probe"; }
  ~InspectionProbe() override { _mm_setcsr(_mm_getcsr() | 0x8040u); }
  const pl::PluginMeta& meta() const override {
    if (failure_ == Failure::Meta) throw 7;
    return meta_;
  }
  pl::IPolicy* policy() override {
    if (failure_ == Failure::Policy) throw 7;
    return nullptr;
  }
  void init(pl::InitContext&, const pl::ParamSet&) override {}

 private:
  Failure failure_;
  pl::PluginMeta meta_{};
};

template <Failure failure>
std::unique_ptr<pl::IPlugin> make_probe() {
  _mm_setcsr(_mm_getcsr() ^ 0x6000u);
  if constexpr (failure == Failure::Factory) throw 7;
  return std::make_unique<InspectionProbe>(failure);
}

auto with_unchanged_controls(const auto& fn) {
  const unsigned before = _mm_getcsr();
  auto result = fn();
  const unsigned after = _mm_getcsr();
  _mm_setcsr(before);
  CHECK((after & 0xFFC0u) == (before & 0xFFC0u));
  return result;
}

std::string permission_text(const ed::PolicyModel& m, const EditorView& v, bool validating,
                            std::string_view id = "ALG-EDF-v1") {
  const auto row = component_details(m, id, v, schema(), validating);
  REQUIRE(row);
  return meta_table(*row, Strings{})[6].second;
}

}  // namespace

TEST_CASE("REQ-GUI-049: the three slots of the screen list the ACTIVE registered items of their layer",
          "[gui_editor_panels][policy][REQ-GUI-049]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  const EditorView v = make_view(e, GuiState::READY);
  CHECK(document_plugins(v) == std::vector<std::string>{"ALG-EDF-v1"});  // the default list of C
  const ed::PolicyModel m = loaded_policy(e.policy(), v);
  const std::array<SlotView, 3> slots = slot_views(m);
  CHECK(ids(slots[0].items) == expected("L1"));
  CHECK(ids(slots[1].items) == expected("L2"));
  CHECK(ids(slots[2].items) == expected("L3"));
  REQUIRE(slots[0].chosen != nullptr);
  CHECK(slots[0].chosen->alg_id == "ALG-EDF-v1");
  CHECK(slots[0].owner);
  CHECK_FALSE(slots[0].locked);
  CHECK(slots[1].chosen == nullptr);  // host NP-EDF
  CHECK(slots[2].chosen == nullptr);  // every confirmed track accepted
  CHECK(m.policy_name() == "Static+EDF");
  REQUIRE(m.item("ALG-EXT-TL3-v1"));
  CHECK(item_label(*m.item("ALG-EXT-TL3-v1")) == "Test plug-in taking L3");
  CHECK(m.item("ALG-EXT-TL3-v1")->alg_id == "ALG-EXT-TL3-v1");
}

TEST_CASE("13.2.3: choosing ALG-MWMR-v1 in a slot fills and locks L1 and L2; clearing its slot frees them",
          "[gui_editor_panels][policy]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  ed::PolicyModel m = loaded_policy(e.policy(), make_view(e, GuiState::EDIT));
  e.queue_edit(choose_edit(m, Slot::L2, "ALG-MWMR-v1"));
  apply_settled(e, w);
  CHECK(sim::core::config::value_text(*e.doc()->find("policy.plugins")) == "[\"ALG-MWMR-v1\"]");
  m = loaded_policy(e.policy(), make_view(e, GuiState::EDIT));
  std::array<SlotView, 3> slots = slot_views(m);
  for (std::size_t i = 0; i < 2; ++i) {
    REQUIRE(slots[i].chosen != nullptr);
    CHECK(slots[i].chosen->alg_id == "ALG-MWMR-v1");
    CHECK(slots[i].locked);
  }
  CHECK(slots[2].chosen == nullptr);
  CHECK_FALSE(slots[2].locked);
  CHECK(slots[0].owner);  // the lowest layer of the item changes or clears it; the other is locked
  CHECK_FALSE(slots[1].owner);
  e.queue_edit(clear_edit(m, Slot::L1));
  apply_settled(e, w);
  m = loaded_policy(e.policy(), make_view(e, GuiState::EDIT));
  slots = slot_views(m);
  for (const SlotView& s : slots) CHECK(s.chosen == nullptr);
  CHECK(sim::core::config::value_text(*e.doc()->find("policy.plugins")) == "[]");
  // L1 empty: the validation, not the screen, reports it (13.2.3, CFG_PLUGIN).
  const std::vector<const cfg::Message*> verdict = policy_messages(make_view(e, GuiState::EDIT));
  CHECK(std::any_of(verdict.begin(), verdict.end(), [](const cfg::Message* x) { return x->rule == "CFG_PLUGIN"; }));
  CHECK_FALSE(e.last_validation()->valid);
}

TEST_CASE("TV-SCN-017 #1 through the POLICY screen: L1 ALG-EDF-v1 + L3 test plug-in, saved, validates",
          "[gui_editor_panels][policy][TV-SCN-017][REQ-GUI-049]") {
  const fs::path dir = scratch("tv_scn_017_screen");
  std::string base = read_text(scenario_file("scn_arc_single"));
  base += "\n[radar_control]\npolicy_may_change = [\"K\", \"SHED\", \"REJECT\"]\n";
  const fs::path in = dir / "tv_scn_017.toml";
  write_text(in, base);
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, in, w);
  ed::PolicyModel m = loaded_policy(e.policy(), make_view(e, GuiState::READY));
  e.queue_edit(choose_edit(m, Slot::L1, "ALG-EDF-v1"));
  apply_settled(e, w);
  m = loaded_policy(e.policy(), make_view(e, GuiState::EDIT));
  e.queue_edit(choose_edit(m, Slot::L3, "ALG-EXT-TL3-v1"));
  apply_settled(e, w);
  INFO(lines(e.last_validation()->messages));
  CHECK(e.last_validation()->valid);
  m = loaded_policy(e.policy(), make_view(e, GuiState::EDIT));
  CHECK(m.policy_name() == "Static+EDF+TL3");
  const fs::path out = dir / "saved.toml";
  e.save(save_args(out, "SCN-TV-017-1"));
  REQUIRE(e.last_save().ok());
  ed::EditorService again(editor_config());
  open_settled(again, out, w);
  INFO(lines(again.last_validation()->messages));
  CHECK(again.last_validation()->valid);
  CHECK(sim::core::config::value_text(*again.doc()->find("policy.plugins")) == "[\"ALG-EDF-v1\", \"ALG-EXT-TL3-v1\"]");
  CHECK(again.identity().policy_name == "Static+EDF+TL3");
}

TEST_CASE("CFG_COMBINATION rule 11: the screen's button adds the missing token, only when pressed (13.2.3)",
          "[gui_editor_panels][policy]") {
  const fs::path dir = scratch("rule11_screen");
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "k = [2]", "k = [1]");  // band k differs from dwells = 2: ALG-EDF-v1 requires K (CH09 9.1.3)
  text += "\n[radar_control]\npolicy_may_change = [\"SHED\"]\n";
  const fs::path in = dir / "rule11.toml";
  write_text(in, text);
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, in, w);
  const EditorView v = make_view(e, GuiState::EDIT);
  const std::vector<Rule11> fixes = rule11_messages(v);
  INFO(lines(e.last_validation()->messages));
  REQUIRE(fixes.size() == 1);
  CHECK(fixes[0].missing == std::vector<std::string>{"K"});
  CHECK(fixes[0].message->error());  // E-CFG: READY is blocked until the file changes
  CHECK_FALSE(e.last_validation()->valid);
  const std::vector<const cfg::Message*> verdict = policy_messages(v);
  CHECK(std::find(verdict.begin(), verdict.end(), fixes[0].message) != verdict.end());
  CHECK(permission_text(e.policy(), v, false) == "Unavailable (missing: Dwells per look)");
  CHECK(permission_text(e.policy(), v, false, "ALG-EXT-TL3-v1") == "Unavailable");
  e.restart_validation();
  CHECK(permission_text(e.policy(), make_view(e, GuiState::EDIT), e.validating()) == "Pending (missing: Dwells per look)");
  e.queue_edit(rule11_edit(*fixes[0].message));
  apply_settled(e, w);
  INFO(lines(e.last_validation()->messages));
  CHECK(e.last_validation()->valid);
  CHECK(rule11_messages(make_view(e, GuiState::EDIT)).empty());
  CHECK(cfg::value_text(*e.doc()->find("radar_control.policy_may_change")) == "[\"SHED\", \"K\"]");
  CHECK(permission_text(e.policy(), make_view(e, GuiState::EDIT), e.validating()) == "Dwells per look");
}

TEST_CASE("The inspector shows permissions only for the current document after S2", "[gui_editor_panels][policy]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  REQUIRE(e.open(utf8(scenario_file("scn_arc_single"))));
  const auto permissions = [&] { return permission_text(e.policy(), make_view(e, GuiState::EDIT), e.validating()); };
  CHECK(permissions() == "Pending");
  settle(e, w);
  REQUIRE(e.last_validation()->config);
  CHECK(permissions() == "None");
  e.restart_validation();
  CHECK(permissions() == "Pending");  // same revision, check in progress
  settle(e, w);
  e.edit(edit_args("alg.edf.aircraft.k", "[1]"));
  const EditorView stale = make_view(e, GuiState::EDIT);
  REQUIRE(stale.result->input.revision != stale.doc->revision());
  CHECK(permission_text(e.policy(), stale, false) == "Pending");
  e.edit(edit_args("radar_control.pfa_lin", "1.0"));
  CHECK(permissions() == "Pending");
  settle(e, w);
  REQUIRE(e.last_validation()->last_stage == cfg::Stage::kS1);
  REQUIRE_FALSE(e.last_validation()->config);
  CHECK(permissions() == "Unavailable");
}

TEST_CASE("Saving checked text under another name in the same folder keeps the permissions", "[gui_editor_panels][policy]") {
  const auto dir = scratch("permission_save");
  const auto source = dir / "template.toml";
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "k = [2]", "k = [1]");
  text += "\n[radar_control]\npolicy_may_change = [\"K\"]\n";
  write_text(source, text);
  ed::EditorService e(editor_config());
  UserEventArgs create;
  create.path = utf8(source);
  create.text = "SCN-PERMISSIONS";
  e.create(create);
  REQUIRE(e.doc());
  std::int64_t w = 0;
  settle(e, w);
  const auto search_text = [&] {
    const auto rows = overview_lines(e);
    const auto it = std::find_if(rows.begin(), rows.end(), [](const auto& row) { return row.label == "Search"; });
    REQUIRE(it != rows.end());
    return it->text;
  };
  const auto before = search_text();
  REQUIRE(before == "No search jobs");
  const auto save = save_args(dir / "saved.toml");
  const auto check = e.check_save(save);
  REQUIRE(check.valid);
  REQUIRE(check.same_bytes);
  REQUIRE(check.same_folder);
  e.save(save);
  REQUIRE(e.last_save().ok());
  REQUIRE(e.last_validation()->input.path != e.doc()->base_path());
  CHECK(search_text() == before);
  CHECK(permission_text(e.policy(), make_view(e, GuiState::READY), e.validating()) == "Dwells per look");
  // The next new document starts with the same revision number. It waits for its own check.
  const auto revision = e.doc()->revision();
  create.path = utf8(scenario_file("scn_load_base"));
  create.text = "SCN-NEXT";
  e.create(create);
  REQUIRE(e.doc()->revision() == revision);
  CHECK(search_text() == "Pending");
}

TEST_CASE("After a save into another folder the recording level waits for the new check", "[gui_editor_panels][policy]") {
  const auto dir = scratch("recording_level_save");
  for (const auto& [folder, level] : {std::pair{"first", "L1"}, std::pair{"second", "L3"}}) {
    fs::create_directories(dir / folder / "presets");
    write_text(dir / folder / "presets" / "recording.toml",
               "[meta]\nkind = \"PRESET\"\nformat_version = \"1.0\"\ntitle = \"Recording level\"\n\n[logging]\nlevel = \"" +
                   std::string(level) + "\"\n");
  }
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "purpose = \"EXPERIMENT\"", "presets = [\"recording\"]\npurpose = \"EXPERIMENT\"");
  write_text(dir / "first" / "scenario.toml", text);
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, dir / "first" / "scenario.toml", w);
  const auto recording = [&] {
    const auto rows = overview_lines(e);
    const auto it = std::find_if(rows.begin(), rows.end(), [](const auto& row) { return row.label == "Recording"; });
    REQUIRE(it != rows.end());
    return it->text;
  };
  CHECK(recording().starts_with("L1 "));
  e.save(save_args(dir / "second" / "scenario.toml"));   // the same text, but another preset of the same name
  REQUIRE(e.last_save().ok());
  e.restart_validation();
  REQUIRE(e.validating());
  CHECK(recording() == "Pending");
  settle(e, w);
  CHECK(recording().starts_with("L3 "));
  e.edit(edit_args("logging.level", "\"L2\""));
  CHECK(recording().starts_with("L2 "));   // stated by the file itself
}

#if defined(GUI_EDITOR_HAVE_SCENARIO)
TEST_CASE("An S3 error leaves the inspector the permissions computed from S2", "[gui_editor_panels][policy]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  auto config = editor_config();
  config.scenario_stage = &stage;
  ed::EditorService e(config);
  std::int64_t w = 0;
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "t_on_us = 110_000_000", "t_on_us = 90_000_000");  // TV-SCN-012 #22
  const auto file = scratch("permission_s3") / "s3.toml";
  write_text(file, text);
  open_settled(e, file, w);
  REQUIRE_FALSE(e.last_validation()->valid);
  REQUIRE(e.last_validation()->last_stage == cfg::Stage::kS3);
  CHECK(permission_text(e.policy(), make_view(e, GuiState::EDIT), e.validating()) == "None");
}
#endif

TEST_CASE("Policy names and details restore MXCSR after the entire temporary object lifetime",
          "[gui_editor_panels][policy]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  constexpr std::string_view id = "ALG-EXT-TL1-v1";
  const auto check = [&](pl::PluginFactory factory, std::string_view name, std::string_view policy) {
    const pl::detail::Registration reg{id, {SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR}, factory,
                                       nullptr, &pl::detail::validate_none};
    const pl::detail::Registration* const table[] = {&reg};
    ed::PolicyModel model(test_registry(), table);
    REQUIRE(model.choose(Slot::L1, id));
    CHECK(with_unchanged_controls([&] { return model.short_name(id); }) == name);
    CHECK(with_unchanged_controls([&] { return model.policy_name(); }) == policy);
    const auto row = with_unchanged_controls([&] { return model.meta_row(id, *e.doc(), nullptr, schema(), {}); });
    REQUIRE(row);
    CHECK(row->short_name == name);
    CHECK(row->layers == std::vector<std::string>{"L1"});
    CHECK(row->variant == "TEST");
  };
  check(&make_probe<Failure::None>, "Probe", "Probe+EDF");
  check(&make_probe<Failure::Factory>, "EXT-TL1", "EXT-TL1+EDF");
  check(&make_probe<Failure::Meta>, "EXT-TL1", "EXT-TL1+EDF");
  check(&make_probe<Failure::Policy>, "Probe", "EXT-TL1+EDF");
}

TEST_CASE("The inspector passes only the run's classes and restores MXCSR on return and on exception",
          "[gui_editor_panels][policy]") {
  std::string text = read_text(scenario_file("scn_arc_single"));
  text += "\n[track_class.reserve]\ninherit = \"aircraft\"\n";
  bool used = false;
  SECTION("declared but unused") {}
  SECTION("used by the target") {
    used = true;
    replace(text, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"reserve\"");
    text += "\n[alg.edf.reserve]\nband_edges_m = [0.0]\nperiod_us = [1_000_000]\nk = [2]\n";
  }
  const auto file = scratch("permission_classes") / "classes.toml";
  write_text(file, text);
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, file, w);
  const auto view = make_view(e, GuiState::EDIT);
  INFO(lines(view.result->messages));
  REQUIRE(view.result->config);
  REQUIRE(track_classes(view) == std::vector<std::string>{"aircraft", "reserve"});
  const cfg::RegistrationTable all = test_plugins();
  const auto edf = std::find_if(all.begin(), all.end(), [](const auto* x) { return x->alg_id == "ALG-EDF-v1"; });
  REQUIRE(edf != all.end());
  auto changed = **edf;
  changed.requires_may_change_of = &fails_for_reserve;
  changed.factory = []() -> std::unique_ptr<pl::IPlugin> { return std::make_unique<InspectionProbe>(Failure::None); };
  const pl::detail::Registration* const table[] = {&changed};
  const ed::PolicyModel m(test_registry(), table);
  const auto row = with_unchanged_controls([&] {
    return component_details(m, "ALG-EDF-v1", view, schema(), e.validating());
  });
  REQUIRE(row);
  CHECK(row->short_name == (used ? "EDF" : "Probe"));
  CHECK(row->uses_rng.has_value() == !used);
  CHECK(meta_table(*row, Strings{})[6].second == (used ? "Unavailable" : "Dwells per look"));
}

TEST_CASE("PluginMeta rows in the 13.2.3 order, in English", "[gui_editor_panels][policy]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  const ed::PolicyModel m = loaded_policy(e.policy(), make_view(e, GuiState::READY));
  const auto tl3 = m.meta_row("ALG-EXT-TL3-v1", *e.doc(), &e.last_validation()->config->tree, schema(),
                              e.last_validation()->config->classes);
  REQUIRE(tl3);
  const Strings en{};
  const auto rows = meta_table(*tl3, en);
  // 13.2.3: ALG ID, variant, short name, layers, required API, L2 mode, requires_may_change, decision kinds with
  // declared WCET, counters, randomness use, citations, admission_release_rule, registry basis, deviation PRM IDs.
  REQUIRE(rows.size() == 14);
  CHECK(rows[0] == std::pair<std::string_view, std::string>{"editor_panels.meta.alg_id", "ALG-EXT-TL3-v1"});
  CHECK(rows[1].second == "Test");
  CHECK(rows[2].second == "TL3");
  CHECK(rows[3].second == "Admission and resources (L3)");
  CHECK(rows[5].second == "\xE2\x80\x94");  // no L2 mode for an L3 item
  CHECK(rows[6].second == "Drop, Reject");  // the S2 value (Algorithm 2.6 on C): no "registry default" mark
  REQUIRE(tl3->decision_overhead_zero);  // MDL-RRM-DECOVH-v1 = ZERO, the registry default variant
  CHECK(rows[7].second == "ADMIT 50 \xC2\xB5s; No time charged");
  CHECK(rows[8].second == "shed_tracks");
  CHECK(rows[9].second == "No");
  CHECK(rows[11].second == "released when the track is deleted");
  CHECK(rows[12].first == "editor_panels.meta.basis");
  CHECK(rows[13].first == "editor_panels.meta.deviation");
  const auto edf = m.meta_row("ALG-EDF-v1", *e.doc(), nullptr, schema(), {});
  REQUIRE(edf);
  const auto edf_rows = meta_table(*edf, en);
  CHECK(edf_rows[6].second == "Unavailable");
  // The registry fields of ALG-DM-v1 (registry/alg.toml: basis = "DESIGN", deviation = ["PRM-928", "PRM-929"]).
  const auto dm = m.meta_row("ALG-DM-v1", *e.doc(), nullptr, schema(), {});
  REQUIRE(dm);
  CHECK(dm->basis == "DESIGN");
  CHECK(dm->deviation == std::vector<std::string>{"PRM-928", "PRM-929"});
  const auto dm_rows = meta_table(*dm, en);
  REQUIRE(dm_rows.size() == 14);
  CHECK(dm_rows[12] == std::pair<std::string_view, std::string>{"editor_panels.meta.basis", "Design value"});
  CHECK(dm_rows[13] == std::pair<std::string_view, std::string>{"editor_panels.meta.deviation", "PRM-928, PRM-929"});
}

TEST_CASE("A nonadjacent owner stays editable in its first role and is displaced as a whole", "[gui_editor_panels][policy]") {
  ed::PolicyModel policy(multi_role_registry(),test_plugins());
  const std::string x="ALG-EXT-TL3-v1", y="ALG-DM-v1", all="ALG-MWMR-v1";
  policy.load(std::vector<std::string>{x,y,x});
  auto slots = slot_views(policy);
  REQUIRE(slots[0].chosen);
  REQUIRE(slots[2].chosen);
  CHECK(slots[0].owner);
  CHECK_FALSE(slots[2].owner);
  CHECK(slots[2].locked);
  CHECK(item_label(*slots[0].chosen).ends_with(" (L1 + L3)"));
  CHECK(policy.plugins() == std::vector<std::string>{x,y});
  CHECK(policy.policy_name() == "TL3+DM");
  REQUIRE(policy.choose(ed::Slot::L2,all));
  CHECK(policy.plugins() == std::vector<std::string>{all});
  CHECK(item_label(*policy.chosen(ed::Slot::L1)).ends_with(" (L1 + L2 + L3)"));
  REQUIRE(policy.choose(ed::Slot::L1,"ALG-EDF-v1"));
  CHECK_FALSE(policy.chosen(ed::Slot::L2));
  CHECK_FALSE(policy.chosen(ed::Slot::L3));
  REQUIRE(policy.choose(ed::Slot::L2,y));
  REQUIRE(policy.choose(ed::Slot::L3,"ALG-EXT-TL1-v1"));
  CHECK(policy.plugins() == std::vector<std::string>{"ALG-EDF-v1",y,"ALG-EXT-TL1-v1"});
  policy.load(std::vector<std::string>{y,all});
  CHECK_FALSE(policy.chosen(ed::Slot::L1));
  CHECK_FALSE(policy.chosen(ed::Slot::L3));
  CHECK(policy.plugins() == std::vector<std::string>{y});
}
