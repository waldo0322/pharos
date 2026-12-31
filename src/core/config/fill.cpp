// SPDX-License-Identifier: MIT
// src/core/config/fill.cpp (sim_core). See fill.hpp.
#include "core/config/fill.hpp"

#include <algorithm>
#include <functional>
#include <set>

#include "core/config/values.hpp"
#include "core/registry/ids.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

constexpr std::string_view kClassPrefix = "track_class.*.";

bool contains(std::span<const std::string> sorted, std::string_view id) {
  return std::binary_search(sorted.begin(), sorted.end(), id,
                            [](const auto& a, const auto& b) { return std::string_view(a) < std::string_view(b); });
}

bool has_prefix(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

void for_each_leaf(const TomlValue& t, const std::string& prefix,
                   const std::function<void(const std::string&, const TomlValue&)>& f) {
  if (!t.is_table()) {
    f(prefix, t);
    return;
  }
  for (const serial::TomlMember& m : t.as_table()) for_each_leaf(m.value, join_key(prefix, m.key), f);
}

std::string_view status_word(registry::Status s) {
  switch (s) {
    case registry::Status::kActive: return "ACTIVE";
    case registry::Status::kDeferred: return "DEFERRED";
    case registry::Status::kDeprecated: return "DEPRECATED";
  }
  return "";
}

std::string inactive_text(const Element& e, const VariantMap& variants, bool variant_mismatch) {
  if (variant_mismatch) {
    const auto it = variants.find(e.item.front());
    return "key is not used by variant " + (it == variants.end() ? std::string() : it->second) + " of " +
           e.item.front();
  }
  if (e.used_if) return "key is not used by this run (" + e.used_if_text + " does not hold)";
  std::string items;
  for (const std::string& i : e.item) items += (items.empty() ? "" : ", ") + i;
  return "key is not used by this run (" + items + " not used)";
}

// Whether the atom reads the targets or groups, which target expansion replaces (CH10 10.1.8). The expanded file does
// not tell whether such an atom held before. A model whose condition has one term on the targets and another on the
// policy therefore stays in the run when the policy changes, even if only the term on the policy had selected it.
bool reads_targets(const registry::Atom& a) {
  switch (a.kind) {
    case registry::AtomKind::kClass:
    case registry::AtomKind::kKind:
    case registry::AtomKind::kGroup:
    case registry::AtomKind::kExplicitAtLeast: return true;
    case registry::AtomKind::kKeyEq:
    case registry::AtomKind::kDeclared:
    case registry::AtomKind::kUndeclared:
      return has_prefix(a.subject, "target.") || has_prefix(a.subject, "target_group.");
    default: return false;
  }
}

// Whether c can hold for the targets and groups before the expansion: all other atoms of one of its terms hold.
bool holds_for_other_targets(const registry::Cond& c, const TreeContext& ctx) {
  return std::any_of(c.terms.begin(), c.terms.end(), [&](const std::vector<registry::Atom>& term) {
    return std::all_of(term.begin(), term.end(),
                       [&](const registry::Atom& a) { return reads_targets(a) || registry::evaluate(a, ctx); });
  });
}

const TomlValue* default_for(const Element& e, const TreeContext& ctx) {
  for (const ConditionalValue& cv : e.default_if) {
    if (ctx.evaluate(cv.when)) return &cv.value;
  }
  return e.default_value ? &*e.default_value : nullptr;
}

constexpr std::string_view kP0 = "track_mgmt.p0";

class Filler {
 public:
  Filler(const Merged& d, const Schema& s, const registry::Registry& reg, const VariantMap& v,
         std::span<const std::string> used, std::span<const std::string> classes, ValidationLog& log)
      : d_(d), schema_(s), reg_(reg), variants_(v), used_(used), classes_(classes), log_(log), ctx_(d.tree, s, v) {}

  TomlValue run() {
    TomlValue c;
    meta(c);
    globals(c);
    track_classes(c);
    plugin_classes(c);
    elements(c, "target", Scope::kTarget);
    elements(c, "target_group", Scope::kGroup);
    models(c);
    return c;
  }

 private:
  bool active(const Element& e, bool* variant_mismatch = nullptr) const {
    const bool used = e.used_if ? ctx_.evaluate(*e.used_if)
                                : std::any_of(e.item.begin(), e.item.end(),
                                              [this](const std::string& i) { return contains(used_, i); });
    if (variant_mismatch != nullptr) *variant_mismatch = false;
    if (!used) return false;
    if (std::find(e.variants.begin(), e.variants.end(), "*") != e.variants.end()) return true;
    const auto it = variants_.find(e.item.front());
    const bool ok = it != variants_.end() && e.used_by_variant(it->second);
    if (variant_mismatch != nullptr) *variant_mismatch = !ok;
    return ok;
  }

  void inactive(const std::string& key, const TomlValue& v, std::string text) {
    const Source src = d_.source_of(key);
    if (src.rank == SourceRank::kRegistry || d_.inherited.contains(key)) return;
    log_.warning(Stage::kS2, "CFG_INACTIVE_KEY", src, display_path(d_.tree, key), value_text(v), std::move(text));
  }

  void required(const std::string& display, Source src, std::string text = "key must be declared") {
    log_.error(Stage::kS2, "CFG_REQUIRED", std::move(src), display, "-", std::move(text));
  }

  // [meta] of L3 with the 10.2.2 defaults (10.1.4).
  void meta(TomlValue& c) {
    const TomlValue* m = d_.tree.find("meta");
    TomlValue meta = (m != nullptr && m->is_table()) ? *m : TomlValue();
    for (const Element& e : schema_.elements()) {
      if (e.scope != Scope::kMeta || !e.allows(kFileScenario)) continue;
      const std::string_view name = std::string_view(e.path).substr(5);
      if (meta.find_path(name) != nullptr || e.path == "meta.kind" || e.path == "meta.format_version") continue;
      if (e.default_value) set_path(meta, name, *e.default_value);
      else if (e.required_if && ctx_.evaluate(*e.required_if)) required(e.path, d_.source_of("meta"));
    }
    meta.set("kind", TomlValue::string("SCENARIO"));
    meta.set("format_version", TomlValue::string(std::to_string(kFormatMajor) + "." + std::to_string(kFormatMinor)));
    // Empty tables such as [meta.campaign] have no header in the canonical file (10.1.8 rule 2).
    std::erase_if(meta.as_table(), [](const serial::TomlMember& x) {
      return x.value.is_table() && x.value.as_table().empty();
    });
    c.set("meta", std::move(meta));
  }

  void globals(TomlValue& c) {
    for (const Element& e : schema_.elements()) {
      if ((e.scope != Scope::kGlobal && e.scope != Scope::kPlugin) || (e.files & kFileLayers) == 0) continue;
      if (e.path == "run.master_seed" || e.path == "run.index") continue;  // M and r (Algorithm 10.1)
      const TomlValue* declared = d_.tree.find_path(e.path);
      bool mismatch = false;
      if (!active(e, &mismatch)) {
        if (declared != nullptr) inactive(e.path, *declared, inactive_text(e, variants_, mismatch));
        continue;
      }
      if (declared != nullptr) {
        set_path(c, e.path, *declared);
        continue;
      }
      if (const std::optional<TomlValue> v = global_default(e, ctx_)) {
        set_path(c, e.path, *v);
        continue;
      }
      // Use the registry as the source of a missing global key. Element keys use the element's position (CH10 10.5.3).
      if ((e.required_if && ctx_.evaluate(*e.required_if)) || e.required()) required(e.path, Source::registry());
    }
  }

  void track_classes(TomlValue& c) {
    const TomlValue* tc = d_.tree.find("track_class");
    for (const std::string& cls : classes_) {
      const TomlValue* table = tc != nullptr ? tc->find(cls) : nullptr;
      if (table == nullptr && !is_predefined_class(cls)) continue;  // SCN_TRACK_CLASS at S3
      const std::string base = "track_class." + cls;
      for (const Element& e : schema_.elements()) {
        if (e.scope != Scope::kClass || !has_prefix(e.path, kClassPrefix)) continue;
        const std::string_view name = std::string_view(e.path).substr(kClassPrefix.size());
        if (name == "inherit") continue;
        const std::string key = base + "." + std::string(name);
        const TomlValue* declared = table != nullptr ? table->find_path(name) : nullptr;
        bool mismatch = false;
        if (!active(e, &mismatch)) {
          if (declared != nullptr) inactive(key, *declared, inactive_text(e, variants_, mismatch));
          continue;
        }
        if (declared != nullptr) set_path(c, key, *declared);
        else if (const auto& dv = e.class_default(cls)) set_path(c, key, *dv);
        else required(key, table != nullptr ? d_.source_of(base) : Source::registry());
      }
    }
    if (tc == nullptr || !tc->is_table()) return;
    for (const serial::TomlMember& m : tc->as_table()) {
      if (contains(classes_, m.key)) continue;
      for_each_leaf(m.value, "track_class." + m.key, [&](const std::string& key, const TomlValue& v) {
        inactive(key, v, "class " + m.key + " is not used by this run");
      });
    }
  }

  // Class tables alg.<s>.<class> of the plugins in policy.plugins (CH10 10.2.4).
  void plugin_classes(TomlValue& c) {
    std::set<std::string> listed;  // configuration prefixes of the ALG items in U
    std::optional<std::vector<std::string>> referenced;
    for (const std::string& id : used_) {
      if (!registry::is_alg_id(id)) continue;
      const std::string s = registry::config_prefix(id);
      listed.insert(s);
      const std::string prefix = "alg." + s + ".*.";
      for (const Element& e : schema_.elements()) {
        if (e.scope != Scope::kClass || !has_prefix(e.path, prefix)) continue;
        const std::string_view name = std::string_view(e.path).substr(prefix.size());
        for (const std::string& cls : classes_) {
          const std::string table = "alg." + s + "." + cls;
          const std::string key = table + "." + std::string(name);
          if (const TomlValue* declared = d_.tree.find_path(key)) {
            set_path(c, key, *declared);
          } else if (e.default_value) {
            set_path(c, key, *e.default_value);
          } else {
            const Source src = d_.tree.find_path(table) != nullptr ? d_.source_of(table) : Source::registry();
            if (!referenced) referenced = used_classes(d_, schema_, variants_, nullptr);
            const std::string reason = contains(*referenced, cls) ? "class " + cls + " can create tracks"
                                                                  : "the resolved file declares class " + cls;
            required(key, src, reason + "; " + id + " needs this class key");
          }
        }
      }
    }
    const TomlValue* alg = d_.tree.find("alg");
    if (alg == nullptr || !alg->is_table()) return;
    for (const serial::TomlMember& sec : alg->as_table()) {
      if (!sec.value.is_table()) continue;
      for (const serial::TomlMember& m : sec.value.as_table()) {
        const std::string table = "alg." + sec.key + "." + m.key;
        if (!m.value.is_table() || schema_.is_exact_table(table)) continue;  // plugin keys: globals()
        if (schema_.is_plugin_key(sec.key, m.key)) {
          log_.error(Stage::kS2, "CFG_PATH", d_.source_of(table), table, "-",
                     "class name " + m.key + " equals the plugin key alg." + sec.key + "." + m.key + " (CH10 10.2.4)");
          continue;
        }
        if (listed.contains(sec.key) && contains(classes_, m.key)) continue;
        const std::string why = listed.contains(sec.key) ? "class " + m.key + " is not used by this run"
                                                          : "plugin alg." + sec.key + " is not in policy.plugins";
        for_each_leaf(m.value, table, [&](const std::string& key, const TomlValue& v) { inactive(key, v, why); });
      }
    }
  }

  void elements(TomlValue& c, std::string_view section, Scope scope) {
    const TomlValue* arr = d_.tree.find(section);
    if (arr == nullptr || !arr->is_array()) return;
    const std::string prefix = std::string(section) + ".";
    serial::TomlArray out;
    for (std::size_t i = 0; i < arr->as_array().size(); ++i) {
      const TomlValue& el = arr->as_array()[i];
      const TreeContext ec = ctx_.for_element(section, el);
      TomlValue ce;
      ce.set_pos(el.pos());  // stage S3 names the place of a group
      for (const Element& e : schema_.elements()) {
        if (e.scope != scope || !has_prefix(e.path, prefix)) continue;
        const std::string_view f = std::string_view(e.path).substr(prefix.size());
        const std::string key = element_key(section, i, f);
        const TomlValue* declared = el.find_path(f);
        bool mismatch = false;
        if (!active(e, &mismatch)) {
          if (declared != nullptr) inactive(key, *declared, inactive_text(e, variants_, mismatch));
          continue;
        }
        if (declared != nullptr) {
          set_path(ce, f, *declared);
          if (scope == Scope::kTarget && f == "life_us") blair_life(el, *declared, key);
          continue;
        }
        if (scope == Scope::kTarget && (f == "rcs_mean_m2" || f == "life_us")) {
          if (const BlairDefaults* b = blair_of(el)) {
            set_path(ce, f, f == "rcs_mean_m2" ? TomlValue::real(b->rcs_mean_m2) : TomlValue::integer(b->life_us));
            continue;
          }
        }
        if (const TomlValue* v = default_for(e, ec)) {
          set_path(ce, f, *v);
          continue;
        }
        if ((e.required_if && ec.evaluate(*e.required_if)) || e.required()) {
          required(display_path(d_.tree, key), d_.source_of(element_key(section, i)));
        }
      }
      // Declared leaves without an element of this scope: group fields passed to members (10.3.7) and the
      // origin.* / derived.* records of resolved files (10.1.8).
      for (const serial::TomlMember& m : el.as_table()) {
        if (scope == Scope::kTarget && (m.key == "origin" || m.key == "derived")) {
          ce.set(m.key, m.value);
          continue;
        }
        if (scope != Scope::kGroup) continue;
        for_each_leaf(m.value, m.key, [&](const std::string& f, const TomlValue& v) {
          const SchemaMatch sm = schema_.match(prefix + f);
          if (sm.element == nullptr || sm.element->scope != Scope::kTarget) return;
          bool mismatch = false;
          if (active(*sm.element, &mismatch)) set_path(ce, f, v);
          else inactive(element_key(section, i, f), v, inactive_text(*sm.element, variants_, mismatch));
        });
      }
      if (scope == Scope::kTarget) turn_defaults(ce);
      out.push_back(std::move(ce));
    }
    c.set(section, TomlValue::array(std::move(out)));
  }

  const BlairDefaults* blair_of(const TomlValue& el) const {
    const TomlValue* kind = el.find("kind");
    const TomlValue* preset = el.find("preset");
    if (kind == nullptr || !kind->is_string() || kind->as_string() != "BLAIR-PRESET") return nullptr;
    if (preset == nullptr || !preset->is_string()) return nullptr;
    return blair_defaults(preset->as_string());
  }

  // CH10 10.3.2: a BLAIR-PRESET life_us is at most the table length.
  void blair_life(const TomlValue& el, const TomlValue& life, const std::string& key) {
    const BlairDefaults* b = blair_of(el);
    if (b == nullptr || !life.is_int() || life.as_int() <= b->life_us) return;
    log_.error(Stage::kS2, "CFG_RANGE", d_.source_of(key), display_path(d_.tree, key), value_text(life),
               "life of preset " + el.find("preset")->as_string() + " is at most " + std::to_string(b->life_us) +
                   " us (CH10 10.3.2)");
  }

  // Undeclared turn element fields take their CH10 10.3.4 defaults in C.
  static void turn_defaults(TomlValue& ce) {
    TomlValue* arc = ce.find("arc");
    TomlValue* turns = arc != nullptr ? arc->find("turns") : nullptr;
    if (turns == nullptr || !turns->is_array()) return;
    for (TomlValue& t : turns->as_array()) {
      if (!t.is_table()) continue;
      if (t.find("angle_deg") == nullptr) t.set("angle_deg", TomlValue::real(360.0));
      if (t.find("side") == nullptr) t.set("side", TomlValue::string("TOWARD"));
    }
  }

  // CH10 10.1.4: [models] of C holds every item of U that has two or more variants, at its run variant.
  // A declaration of the sole variant of an item is valid input and has no effect on C.
  void models(TomlValue& c) {
    TomlValue models;
    for (const std::string& id : used_) {
      const registry::Entry* e = reg_.find(id);
      if (e == nullptr || e->variants.size() < 2) continue;
      const auto it = variants_.find(id);
      models.set(id, TomlValue::string(it == variants_.end() ? std::string() : it->second));
    }
    if (const TomlValue* declared = d_.tree.find("models"); declared != nullptr && declared->is_table()) {
      for (const serial::TomlMember& m : declared->as_table()) {
        // Declarations select_variants refused (CFG_MODEL_ID) keep the default in variants_ and are not warned.
        const auto vit = variants_.find(m.key);
        if (contains(used_, m.key) || vit == variants_.end() || !m.value.is_string() ||
            vit->second != m.value.as_string()) {
          continue;
        }
        inactive("models." + m.key, m.value, "item " + m.key + " is not used by this run");
      }
    }
    c.set("models", std::move(models));
  }

  const Merged& d_;
  const Schema& schema_;
  const registry::Registry& reg_;
  const VariantMap& variants_;
  std::span<const std::string> used_;
  std::span<const std::string> classes_;
  ValidationLog& log_;
  TreeContext ctx_;
};

}  // namespace

std::optional<TomlValue> global_default(const Element& e, const TreeContext& ctx) {
  if (const TomlValue* v = default_for(e, ctx)) return *v;
  // CH07 7.7.5: the default of track_mgmt.p0 is 1 - epsilon_p, one binary64 subtraction.
  if (e.path == kP0) return TomlValue::real(1.0 - kExistProbClamp);
  return std::nullopt;
}

std::optional<TomlValue> element_default(const Element& e, const TreeContext& element_ctx) {
  if (const TomlValue* v = default_for(e, element_ctx)) return *v;
  return std::nullopt;
}

std::optional<TomlValue> member_default(const Element& target_field, const TomlValue& group, const TreeContext& ctx) {
  // Evaluate missing member defaults as AIRCRAFT-RANDOM target fields (CH10 10.3.7, 10.1.6a).
  TomlValue member = group.is_table() ? group : TomlValue();
  member.set("kind", TomlValue::string("AIRCRAFT-RANDOM"));
  return element_default(target_field, ctx.for_element("target", member));
}

VariantMap select_variants(const Merged& d, const registry::Registry& reg, ValidationLog& log) {
  VariantMap v;
  for (const registry::Entry& e : reg.entries()) {
    if (e.status == registry::Status::kActive) v[e.id] = e.default_variant;
  }
  const TomlValue* models = d.tree.find("models");
  if (models == nullptr || !models->is_table()) return v;
  for (const serial::TomlMember& m : models->as_table()) {
    if (!m.value.is_string()) continue;  // CFG_TYPE at S1
    const std::string key = "models." + m.key;
    const std::string& name = m.value.as_string();
    auto fail = [&](std::string text) {
      log.error(Stage::kS2, "CFG_MODEL_ID", d.source_of(key), key, value_text(m.value), std::move(text));
    };
    const registry::Entry* e = reg.find(m.key);
    if (e == nullptr) {
      fail(m.key + " is not a registry item");
      continue;
    }
    if (e->status != registry::Status::kActive) {
      fail(m.key + " is " + std::string(status_word(e->status)) + ", not ACTIVE");
      continue;
    }
    const registry::Variant* var = e->find_variant(name);
    if (var == nullptr) {
      fail(m.key + " has no variant " + name);
      continue;
    }
    if (!var->implemented) {
      fail("variant " + name + " of " + m.key + " has no implementation in this build");
      continue;
    }
    v[m.key] = name;
  }
  return v;
}

void expand_class_inheritance(Merged& d, const Schema& schema, ValidationLog& log) {
  TomlValue* tc = d.tree.find("track_class");
  if (tc == nullptr || !tc->is_table()) return;
  const TomlValue parents = *tc;  // parents never inherit, so their values are final
  for (serial::TomlMember& m : tc->as_table()) {
    if (!m.value.is_table()) continue;
    const TomlValue* inh = m.value.find("inherit");
    if (inh == nullptr || !inh->is_string()) continue;
    const std::string parent = inh->as_string();
    const std::string key = "track_class." + m.key + ".inherit";
    const TomlValue* ptable = parents.find(parent);
    auto fail = [&](std::string text) {
      log.error(Stage::kS2, "CFG_RANGE", d.source_of(key), key, value_text(*inh), std::move(text));
    };
    if (parent == m.key) {
      fail("a class cannot inherit from itself (CH10 10.2.5)");
      continue;
    }
    if (ptable == nullptr && !is_predefined_class(parent)) {
      fail("parent class " + parent + " is neither predefined nor declared (CH10 10.2.5)");
      continue;
    }
    if (ptable != nullptr && ptable->find("inherit") != nullptr) {
      fail("parent class " + parent + " has a parent of its own; inheritance has one level (CH10 10.2.5)");
      continue;
    }
    for (const Element& e : schema.elements()) {
      if (e.scope != Scope::kClass || !has_prefix(e.path, kClassPrefix)) continue;
      const std::string_view name = std::string_view(e.path).substr(kClassPrefix.size());
      if (name == "inherit") continue;
      const std::string child_key = "track_class." + m.key + "." + std::string(name);
      if (const TomlValue* own = m.value.find_path(name)) {
        // The parent's range applies to the child (10.2.5); S1 judged the child by its own class rule.
        if (is_predefined_class(parent) && !e.class_range(parent).contains(*own)) {
          log.error(Stage::kS2, "CFG_RANGE", d.source_of(child_key), child_key, value_text(*own),
                    "value outside " + e.class_range(parent).text() + " of the parent class " + parent);
        }
        continue;
      }
      if (const TomlValue* pv = ptable != nullptr ? ptable->find_path(name) : nullptr) {
        set_path(m.value, name, *pv);
        d.origins[child_key] = d.source_of("track_class." + parent + "." + std::string(name));
        d.inherited.insert(child_key);
      } else if (is_predefined_class(parent)) {
        if (const auto& dv = e.class_default(parent)) {
          set_path(m.value, name, *dv);
          d.origins[child_key] = Source::registry();
          d.inherited.insert(child_key);
        }
      }
    }
    d.origins.erase(key);
    m.value.erase("inherit");
  }
}

std::vector<std::string> used_items(const Merged& d, const Schema& schema, const registry::Registry& reg,
                                    const VariantMap& variants, std::span<const std::string> forced) {
  const TreeContext ctx(d.tree, schema, variants);
  std::vector<std::string> u;
  auto eligible = [](const registry::Entry& e) {
    return e.status == registry::Status::kActive && e.result_impact != registry::ResultImpact::kOracle;
  };
  for (const registry::Entry& e : reg.entries()) {
    if (!eligible(e)) continue;
    const auto c = registry::parse_cond(e.used_if);
    if (c && ctx.evaluate(*c)) u.push_back(e.id);
  }
  for (const std::string& f : forced) {
    const registry::Entry* e = reg.find(f);
    if (e == nullptr || !eligible(*e) || std::find(u.begin(), u.end(), f) != u.end()) continue;
    const auto c = registry::parse_cond(e->used_if);
    if (c && holds_for_other_targets(*c, ctx)) u.push_back(f);
  }
  std::sort(u.begin(), u.end());
  return u;
}

void check_used_variants(const Merged& d, const registry::Registry& reg, const VariantMap& variants,
                         std::span<const std::string> used, ValidationLog& log) {
  const TomlValue* models = d.tree.find("models");
  for (const std::string& id : used) {
    const registry::Entry* e = reg.find(id);
    const auto vit = variants.find(id);
    if (e == nullptr || vit == variants.end()) continue;
    // A declared variant without code was reported by select_variants.
    if (models != nullptr && models->is_table() && models->find(id) != nullptr) continue;
    const registry::Variant* v = e->find_variant(vit->second);
    if (v != nullptr && v->implemented) continue;
    log.error(Stage::kS2, "CFG_MODEL_ID", Source::registry(), "models." + id, "-",
              "default variant " + vit->second + " of " + id + " has no implementation in this build");
  }
}

std::vector<std::string> used_classes(const Merged& d, const Schema& schema, const VariantMap& variants,
                                      const TomlValue* retained) {
  const TreeContext ctx(d.tree, schema, variants);
  std::set<std::string> out;
  if (retained != nullptr && retained->is_table()) {
    for (const serial::TomlMember& cls : retained->as_table()) out.insert(cls.key);
  }
  auto add = [&out](const TomlValue* v) {
    if (v != nullptr && v->is_string()) out.insert(v->as_string());
  };
  if (const TomlValue* t = d.tree.find("target"); t != nullptr && t->is_array()) {
    for (const TomlValue& el : t->as_array()) add(ctx.field_value("target", el, "track_class"));
  }
  if (const TomlValue* g = d.tree.find("target_group"); g != nullptr && g->is_array()) {
    for (const TomlValue& el : g->as_array()) add(ctx.field_value("target_group", el, "track_class"));
  }
  return {out.begin(), out.end()};
}

bool key_active(const Element& e, const TreeContext& ctx, std::span<const std::string> used,
                const VariantMap& variants) {
  const bool u = e.used_if ? ctx.evaluate(*e.used_if)
                           : std::any_of(e.item.begin(), e.item.end(),
                                         [&used](const std::string& i) { return contains(used, i); });
  if (!u) return false;
  if (std::find(e.variants.begin(), e.variants.end(), "*") != e.variants.end()) return true;
  const auto it = variants.find(e.item.front());
  return it != variants.end() && e.used_by_variant(it->second);
}

TomlValue fill(const Merged& d, const Schema& schema, const registry::Registry& reg, const VariantMap& variants,
               std::span<const std::string> used, std::span<const std::string> classes, ValidationLog& log) {
  return Filler(d, schema, reg, variants, used, classes, log).run();
}

const BlairDefaults* blair_defaults(std::string_view preset) noexcept {
  // CH10 10.3.2, 10.1.7: mean RCS (Blair et al. 1996 sec. 4) and table 6.1 length of the six benchmark targets, rows
  // of the compiled Blair table (CH05 5.3.9).
  static constexpr struct {
    std::string_view name;
    BlairDefaults d;
  } kTable[] = {{"T1", {4.0, 165000000}}, {"T2", {2.0, 150000000}}, {"T3", {1.5, 145000000}},
                {"T4", {1.7, 185000000}}, {"T5", {1.2, 182000000}}, {"T6", {1.9, 188000000}}};
  for (const auto& row : kTable) {
    if (row.name == preset) return &row.d;
  }
  return nullptr;
}

void set_path(TomlValue& table, std::string_view dotted, TomlValue v) {
  TomlValue* cur = &table;
  while (true) {
    const auto dot = dotted.find('.');
    if (dot == std::string_view::npos) {
      cur->set(dotted, std::move(v));
      return;
    }
    const std::string_view head = dotted.substr(0, dot);
    TomlValue* next = cur->find(head);
    if (next == nullptr || !next->is_table()) next = &cur->set(head, TomlValue());
    cur = next;
    dotted.remove_prefix(dot + 1);
  }
}

}  // namespace sim::core::config
