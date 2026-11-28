// SPDX-License-Identifier: MIT
// tests/unit/registry/test_cond.cpp: the condition grammar of CH10 10.1.6a and TV-ARC-011 (CH02 2.8.3).
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

#include "core/registry/cond.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"

using sim::core::registry::Cond;
using sim::core::registry::CondContext;
using sim::serial::TomlValue;

namespace {

// A tree-wide context over one merged declaration tree, with the registry defaults of the embedded registry for
// undeclared variants and keys (TV-ARC-011: target_group.maneuver = NONE, MDL-RAD-LOOKCOMB-v1 = NCI).
class TreeContext final : public CondContext {
 public:
  TreeContext(TomlValue tree, const sim::core::registry::Registry& reg) : tree_(std::move(tree)), reg_(reg) {}

  std::string_view variant_of(std::string_view item_id) const override {
    if (const TomlValue* m = tree_.find("models")) {
      if (const TomlValue* v = m->find(item_id); v && v->is_string()) return v->as_string();
    }
    const auto* e = reg_.find(item_id);
    return e ? std::string_view(e->default_variant) : std::string_view();
  }
  bool plugin_listed(std::string_view alg_id) const override {
    if (const TomlValue* p = tree_.find_path("policy.plugins"); p && p->is_array()) {
      for (const TomlValue& x : p->as_array()) {
        if (x.is_string() && x.as_string() == alg_id) return true;
      }
    }
    return false;
  }
  bool has_aircraft() const override {
    if (!elements("target").empty()) return true;   // CH10 10.3.1: every target kind is AIRCRAFT
    for (const TomlValue* g : elements("target_group")) {
      if (kind(*g) == "AIRCRAFT") return true;   // count = 0 too
    }
    return false;
  }
  bool has_kind(std::string_view k) const override {
    for (const TomlValue* t : elements("target")) {
      if (kind(*t) == k) return true;
    }
    return false;
  }
  bool has_group() const override { return !elements("target_group").empty(); }
  bool key_equals(std::string_view path, std::string_view value) const override {
    for (std::string_view arr : {"target", "target_group"}) {
      const std::string prefix = std::string(arr) + ".";
      if (path.substr(0, prefix.size()) == prefix) {
        for (const TomlValue* e : elements(arr)) {
          const TomlValue* v = e->find_path(path.substr(prefix.size()));
          const std::string text = v && v->is_string() ? v->as_string() : default_text(path);
          if (text == value) return true;
        }
        return false;
      }
    }
    const TomlValue* v = tree_.find_path(path);
    return (v && v->is_string() ? v->as_string() : default_text(path)) == value;
  }
  bool declared(std::string_view path) const override { return tree_.find_path(path) != nullptr; }
  std::int64_t explicit_count() const override { return static_cast<std::int64_t>(elements("target").size()); }

 private:
  std::vector<const TomlValue*> elements(std::string_view name) const {
    std::vector<const TomlValue*> out;
    if (const TomlValue* a = tree_.find(name); a && a->is_array()) {
      for (const TomlValue& e : a->as_array()) out.push_back(&e);
    }
    return out;
  }
  static std::string kind(const TomlValue& e) {
    const TomlValue* k = e.find("kind");
    return k && k->is_string() ? k->as_string() : std::string();
  }
  std::string default_text(std::string_view path) const {
    if (path == "target_group.maneuver") return "NONE";   // TV-ARC-011: registry default of the structure key
    const auto* p = reg_.find_param(path);
    return p && p->default_value && p->default_value->is_string() ? p->default_value->as_string() : std::string();
  }

  TomlValue tree_;
  const sim::core::registry::Registry& reg_;
};

TomlValue parse(std::string_view text) {
  auto r = sim::serial::parse_toml(text);
  REQUIRE(r.ok());
  return std::move(r.root);
}

Cond cond(std::string_view text) {
  sim::core::registry::CondError err;
  auto c = sim::core::registry::parse_cond(text, &err);
  INFO(err.message);
  REQUIRE(c.has_value());
  return *c;
}

constexpr std::string_view kI1 =
    "policy.plugins = [\"ALG-EDF-v1\"]\n[models]\nMDL-RAD-LOOKCOMB-v1 = \"BLAIR-OR\"\n[[target]]\nkind = \"BLAIR-PRESET\"\n";
constexpr std::string_view kI2 =
    "policy.plugins = [\"ALG-EDF-v1\"]\n[models]\nMDL-RAD-LOOKCOMB-v1 = \"NCI\"\n"
    "[[target_group]]\nkind = \"AIRCRAFT\"\ncount = 5\nmaneuver = \"RANDOM\"\n";
constexpr std::string_view kI3 =
    "policy.plugins = [\"ALG-EDF-v1\"]\n[models]\nMDL-RAD-LOOKCOMB-v1 = \"NCI\"\n[[target]]\nkind = \"AIRCRAFT-RANDOM\"\n";
constexpr std::string_view kI4 =
    "policy.plugins = [\"ALG-QRAM-v1\"]\n[[target_group]]\nkind = \"AIRCRAFT\"\ncount = 0\nmaneuver = \"NONE\"\n";

}  // namespace

TEST_CASE("TV-ARC-011: used_if verdicts of eight conditions on four merged trees (CH02 2.8.3)", "[registry][TV-ARC-011]") {
  auto reg = sim::core::registry::load_embedded_registry();
  REQUIRE(reg.has_value());
  // The registry default the TV names (target_group.maneuver is a structure key; its default is in the schema).
  REQUIRE(reg->find("MDL-RAD-LOOKCOMB-v1")->default_variant == "NCI");

  const TreeContext i1(parse(kI1), *reg), i2(parse(kI2), *reg), i3(parse(kI3), *reg), i4(parse(kI4), *reg);
  struct Row {
    std::string_view text;
    bool v1, v2, v3, v4;
  };
  const Row rows[] = {
      {"always", true, true, true, true},
      {"class AIRCRAFT", true, true, true, true},
      {"kind AIRCRAFT-RANDOM or key target_group.maneuver = RANDOM", false, true, true, false},
      {"kind BLAIR-PRESET", true, false, false, false},
      {"group", false, true, false, true},
      {"variant MDL-RAD-LOOKCOMB-v1 != NCI", true, false, false, false},
      {"plugin ALG-EDF-v1 and variant MDL-RAD-LOOKCOMB-v1 = NCI", false, true, true, false},
      {"group or kind BLAIR-PRESET and key target_group.maneuver = RANDOM", false, true, false, true},
  };
  int judged = 0;
  for (const Row& r : rows) {
    INFO(r.text);
    const Cond c = cond(r.text);
    CHECK(sim::core::registry::evaluate(c, i1) == r.v1);
    CHECK(sim::core::registry::evaluate(c, i2) == r.v2);
    CHECK(sim::core::registry::evaluate(c, i3) == r.v3);
    CHECK(sim::core::registry::evaluate(c, i4) == r.v4);
    judged += 4;
  }
  CHECK(judged == 32);

  SECTION("c11 is true on I4 only because and binds tighter than or") {
    const Cond c = cond("group or kind BLAIR-PRESET and key target_group.maneuver = RANDOM");
    REQUIRE(c.terms.size() == 2);
    CHECK(c.terms[0].size() == 1);
    CHECK(c.terms[1].size() == 2);
    const Cond or_first = cond("group and key target_group.maneuver = RANDOM or kind BLAIR-PRESET and "
                               "key target_group.maneuver = RANDOM");
    CHECK_FALSE(sim::core::registry::evaluate(or_first, i4));
  }
}

TEST_CASE("cond grammar: atoms and refused texts (CH10 10.1.6a)", "[registry][cond]") {
  using sim::core::registry::AtomKind;
  const Cond c = cond("variant MDL-RAD-FA-v1 = ON and declared rcs.tau_c_s or explicit >= 2 or undeclared x");
  REQUIRE(c.terms.size() == 3);
  CHECK(c.terms[0][0].kind == AtomKind::kVariantEq);
  CHECK(c.terms[0][0].subject == "MDL-RAD-FA-v1");
  CHECK(c.terms[0][0].value == "ON");
  CHECK(c.terms[0][1].kind == AtomKind::kDeclared);
  CHECK(c.terms[1][0].kind == AtomKind::kExplicitAtLeast);
  CHECK(c.terms[1][0].count == 2);
  CHECK(c.terms[2][0].kind == AtomKind::kUndeclared);
  CHECK(sim::core::registry::uses_atom(c, AtomKind::kDeclared));
  CHECK_FALSE(sim::core::registry::uses_atom(c, AtomKind::kKeyEq));

  for (std::string_view bad : {"", "sometimes", "variant MDL-RAD-FA-v1 ON", "variant mdl-rad-fa-v1 = ON",
                               "plugin MDL-RAD-FA-v1", "class SHIP", "key radar.dwell_time_us=1000", "always  or group",
                               "explicit >= two", "kind aircraft", "group or", "always and"}) {
    INFO(bad);
    sim::core::registry::CondError err;
    CHECK_FALSE(sim::core::registry::parse_cond(bad, &err).has_value());
    CHECK_FALSE(err.message.empty());
  }
}
