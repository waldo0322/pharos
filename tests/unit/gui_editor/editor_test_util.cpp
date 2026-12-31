// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/editor_test_util.cpp: see editor_test_util.hpp.
#include "unit/gui_editor/editor_test_util.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <fstream>
#include <iterator>
#include <system_error>

#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"

namespace edtest {
namespace {

using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;
using sim::plugin::detail::Registration;
using sim::serial::Value;

std::unique_ptr<sim::plugin::IPlugin> no_object() { return nullptr; }

// CH09 9.1.3: K when a band k differs from the declared dwells of its class.
MayChangeMask edf_requires(const ParamSet& ps) {
  MayChangeMask m = 0;
  for (std::string_view cls : ps.class_names()) {
    if (!ps.has("k", cls)) continue;
    for (std::int64_t k : ps.get_int_array("k", cls)) {
      if (k != ps.class_dwells(cls)) m |= static_cast<MayChangeMask>(sim::plugin::MayChange::K);
    }
  }
  return m;
}
MayChangeMask nothing_required(const ParamSet&) { return 0; }

// ALG-EXT-TL3-v1: an L3 test plug-in with a real object, for the PluginMeta table of 13.2.3.
constexpr sim::plugin::DecisionKindDecl kTl3Decisions[] = {{"ADMIT", 50}};
constexpr sim::plugin::CounterDecl kTl3Counters[] = {{"shed_tracks", true}};
constexpr std::string_view kTl3Citations[] = {"pharos-test-plugins"};
const sim::plugin::PluginMeta kTl3Meta{
    "ALG-EXT-TL3-v1", "TEST", "TL3", static_cast<sim::plugin::LayerMask>(sim::plugin::Layer::L3),
    sim::plugin::ApiVersion{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR}, sim::plugin::L2Mode::KEY,
    static_cast<MayChangeMask>(static_cast<unsigned>(sim::plugin::MayChange::SHED) |
                               static_cast<unsigned>(sim::plugin::MayChange::REJECT)),
    kTl3Decisions, kTl3Counters, {}, kTl3Citations, false, false, "released when the track is deleted"};

class TestL3 final : public sim::plugin::IPlugin, public sim::plugin::IPolicy {
 public:
  const sim::plugin::PluginMeta& meta() const override { return kTl3Meta; }
  sim::plugin::IPolicy* policy() noexcept override { return this; }
  void init(sim::plugin::InitContext&, const ParamSet&) override {}
};
std::unique_ptr<sim::plugin::IPlugin> make_tl3() { return std::make_unique<TestL3>(); }
MayChangeMask tl3_requires(const ParamSet&) { return kTl3Meta.requires_may_change; }

constexpr sim::plugin::ApiVersion kApi{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
const Registration kRegs[] = {
    {"ALG-EDF-v1", kApi, &no_object, &edf_requires, &sim::plugin::detail::validate_none},
    {"ALG-WMDD-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-DM-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-WB-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-QRAM-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-MWMR-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL1-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL2-v1", kApi, &no_object, &nothing_required, &sim::plugin::detail::validate_none},
    {"ALG-EXT-TL3-v1", kApi, &make_tl3, &tl3_requires, &sim::plugin::detail::validate_none},
};
const Registration* const kRegTable[] = {&kRegs[0], &kRegs[1], &kRegs[2], &kRegs[3], &kRegs[4],
                                         &kRegs[5], &kRegs[6], &kRegs[7], &kRegs[8]};

Value* find_entry(Value& files, std::string_view id) {
  for (auto& f : files.as_object()) {
    Value* entries = f.value.find("entry");
    if (entries == nullptr || !entries->is_array()) continue;
    for (Value& e : entries->as_array()) {
      const Value* x = e.find("id");
      if (x != nullptr && x->is_string() && x->as_string() == id) return &e;
    }
  }
  return nullptr;
}

void implement(Value& files, std::string_view id, std::string_view variant) {
  Value* e = find_entry(files, id);
  REQUIRE(e != nullptr);
  for (Value& v : e->find("variant")->as_array()) {
    if (variant.empty() || v.find("name")->as_string() == variant) v.set("implemented", Value::boolean(true));
  }
}

}  // namespace

const cfg::Schema& schema() {
  static const cfg::Schema s = [] {
    std::string err;
    auto x = cfg::Schema::load_embedded(&err);
    INFO(err);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return s;
}

const reg::Registry& registry() {
  static const reg::Registry r = [] {
    reg::LoadError err;
    auto x = reg::load_embedded_registry(&err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

static reg::Registry make_test_registry(bool multi_role) {
  const auto bytes = reg::embedded::registry_jcs();
  const std::string_view jcs(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  auto parsed = sim::serial::parse_json(jcs);
  REQUIRE(parsed.ok);
  Value& files = parsed.value;
  for (std::string_view id : {"ALG-WMDD-v1", "ALG-DM-v1", "ALG-WB-v1", "ALG-QRAM-v1", "ALG-MWMR-v1"}) {
    implement(files, id, {});
  }
  implement(files, "MDL-SCN-MIXGEN-v1", "BLAIR-SPEC");
  implement(files, "MDL-TGT-AIRRAND-v1", "MARKOV-CT");
  implement(files, "MDL-SCN-MINSEP-v1", "TWO-WAY");
  const Value wb = *find_entry(files, "ALG-WB-v1");
  for (auto& f : files.as_object()) {
    if (f.name != "registry/alg.toml") continue;
    for (int n = 1; n <= 3; ++n) {
      Value e = wb;
      const std::string id = "ALG-EXT-TL" + std::to_string(n) + "-v1";
      e.set("id", Value::string(id));
      e.set("title", Value::string("Test plug-in taking L" + std::to_string(n)));
      e.set("used_if", Value::string("plugin " + id));
      e.set("layers", Value::array({Value::string("L" + std::to_string(n))}));
      e.set("default_variant", Value::string("TEST"));
      Value v = e.find("variant")->as_array().front();
      v.set("name", Value::string("TEST"));
      v.set("implemented", Value::boolean(true));
      e.set("variant", Value::array({v}));
      e.erase("param");
      f.value.find("entry")->push_back(std::move(e));
    }
  }
  if (multi_role) {
    find_entry(files,"ALG-EXT-TL1-v1")->set("layers",Value::array({Value::string("L3")}));
    find_entry(files,"ALG-EXT-TL3-v1")->set("layers",Value::array({Value::string("L1"),Value::string("L3")}));
    find_entry(files,"ALG-MWMR-v1")->set("layers",Value::array({Value::string("L1"),Value::string("L2"),Value::string("L3")}));
  }
  std::string out;
  REQUIRE(sim::serial::write_jcs(files, out).ok());
  reg::LoadError err;
  auto x = reg::Registry::from_jcs(out, sim::hash::to_hex(sim::hash::sha256(out)), &err);
  INFO(err.path << ": " << err.message);
  REQUIRE(x.has_value());
  return std::move(*x);
}

const reg::Registry& test_registry() {
  static const auto registry = make_test_registry(false);
  return registry;
}
const reg::Registry& multi_role_registry() {
  static const auto registry = make_test_registry(true);
  return registry;
}

cfg::RegistrationTable test_plugins() { return kRegTable; }

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }

fs::path scenario_file(std::string_view name) {
  return repo_root() / "scenarios" / fs::path(std::u8string(name.begin(), name.end()) + u8".toml");
}

fs::path scratch(std::string_view name) {
  struct SessionDirectory {
    fs::path path;
    SessionDirectory() {
      const fs::path parent(GUI_EDITOR_SCRATCH_U8);
      fs::create_directories(parent);
      for (unsigned i = 0;; ++i) {
        path = parent / ("session_" + std::to_string(i));
        if (fs::create_directory(path)) break;
      }
    }
    ~SessionDirectory() {
      std::error_code ignored;
      fs::remove_all(path, ignored);
    }
  };
  static const SessionDirectory session;
  static std::atomic<int> counter{0};
  const auto p = session.path / (std::string(name) + "_" + std::to_string(counter++));
  REQUIRE(fs::create_directory(p));
  return p;
}

std::string read_text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  REQUIRE(in.good());
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void write_text(const fs::path& p, std::string_view text) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  out.close();
  REQUIRE(out.good());
}

std::string utf8(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

void replace(std::string& s, std::string_view from, std::string_view to) {
  const auto at = s.find(from);
  INFO("missing: " << from);
  REQUIRE(at != std::string::npos);
  s.replace(at, from.size(), to);
}

ed::EditorConfig editor_config(const reg::Registry* r) {
  ed::EditorConfig c;
  c.schema = &schema();
  c.registry = r != nullptr ? r : &test_registry();
  c.plugins = test_plugins();
  c.deploy_root = repo_root();
  c.default_template = scenario_file("scn_arc_single");
  c.version = std::string(kVersion);
  c.program_version = "v1.2.3";
  c.debounce_us = 0;
  c.watch_interval_us = 0;
  c.threaded = false;
  return c;
}

std::vector<SystemEvent> settle(ed::EditorService& e, std::int64_t& wall_us) {
  std::vector<SystemEvent> events;
  for (int i = 0; i < 50; ++i) {
    wall_us += 1000;
    std::vector<SystemEvent> step;
    e.poll(wall_us, step);
    bool done = false;
    for (const SystemEvent& s : step) {
      events.push_back(s);
      done = done || s.event == GuiEvent::VALIDATION_DONE;
    }
    if (done) break;
  }
  return events;
}

const SystemEvent& validation_done(const std::vector<SystemEvent>& events) {
  const SystemEvent* last = nullptr;
  for (const SystemEvent& s : events) {
    if (s.event == GuiEvent::VALIDATION_DONE) last = &s;
  }
  REQUIRE(last != nullptr);
  return *last;
}

UserEventArgs edit_args(std::string key, std::string text) {
  UserEventArgs a;
  a.key = std::move(key);
  a.text = std::move(text);
  return a;
}

UserEventArgs save_args(const fs::path& path, std::string new_id) {
  UserEventArgs a;
  a.path = path.empty() ? std::string() : utf8(path);
  a.text = std::move(new_id);
  return a;
}

std::vector<std::string> rules(const std::vector<cfg::Message>& m) {
  std::vector<std::string> out;
  for (const cfg::Message& x : m) out.push_back(x.rule);
  return out;
}

std::string lines(const std::vector<cfg::Message>& m) {
  std::string s;
  for (const cfg::Message& x : m) s += x.line() + "\n";
  return s;
}

}  // namespace edtest
