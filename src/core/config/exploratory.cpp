// SPDX-License-Identifier: MIT
// src/core/config/exploratory.cpp (sim_core). See exploratory.hpp.
#include "core/config/exploratory.hpp"

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

#include "core/config/fill.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

constexpr std::string_view kClassPrefix = "track_class.*.";

bool has_prefix(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

std::optional<double> number(const TomlValue& v) {
  if (v.is_float()) return v.as_float();
  if (v.is_int()) return static_cast<double>(v.as_int());
  return std::nullopt;
}

// Equal values (CH10 10.1.6 "differs from the registry default"): numbers by value, arrays element by element,
// tables member by member.
bool same_value(const TomlValue& a, const TomlValue& b) {
  if (a.is_int() && b.is_int()) return a.as_int() == b.as_int();
  if (const auto x = number(a), y = number(b); x && y) return *x == *y;
  if (a.is_string() && b.is_string()) return a.as_string() == b.as_string();
  if (a.is_bool() && b.is_bool()) return a.as_bool() == b.as_bool();
  if (a.is_array() && b.is_array()) {
    if (a.as_array().size() != b.as_array().size()) return false;
    for (std::size_t i = 0; i < a.as_array().size(); ++i) {
      if (!same_value(a.as_array()[i], b.as_array()[i])) return false;
    }
    return true;
  }
  if (a.is_table() && b.is_table()) {
    if (a.as_table().size() != b.as_table().size()) return false;
    for (const serial::TomlMember& m : a.as_table()) {
      const TomlValue* other = b.find(m.key);
      if (other == nullptr || !same_value(m.value, *other)) return false;
    }
    return true;
  }
  return false;
}

// The enumeration values of a value: the string itself or the strings of an array.
std::vector<std::string_view> enum_values(const TomlValue& v) {
  std::vector<std::string_view> out;
  if (v.is_string()) out.push_back(v.as_string());
  if (v.is_array()) {
    for (const TomlValue& x : v.as_array()) {
      if (x.is_string()) out.push_back(x.as_string());
    }
  }
  return out;
}

class Finder {
 public:
  explicit Finder(const ExploratoryInput& in)
      : in_(in), ctx_(in.d.tree, in.schema, in.variants) {
    const TomlValue* purpose = in.c.find_path("meta.purpose");
    const std::string_view p = (purpose != nullptr && purpose->is_string()) ? std::string_view(purpose->as_string())
                                                                              : std::string_view();
    validation_purpose_ = p == "VALIDATION" || p == "TEST";
  }

  ExploratoryMarks run() {
    items();
    globals();
    track_classes();
    plugin_classes();
    elements("target", Scope::kTarget);
    elements("target_group", Scope::kGroup);
    std::sort(out_.causes.begin(), out_.causes.end(), [](const ExploratoryCause& a, const ExploratoryCause& b) {
      return std::tie(a.reason, a.what) < std::tie(b.reason, b.what);
    });
    out_.causes.erase(std::unique(out_.causes.begin(), out_.causes.end(),
                                  [](const ExploratoryCause& a, const ExploratoryCause& b) {
                                    return a.reason == b.reason && a.what == b.what;
                                  }),
                      out_.causes.end());
    std::sort(out_.experimental_marks.begin(), out_.experimental_marks.end());
    out_.experimental_marks.erase(std::unique(out_.experimental_marks.begin(), out_.experimental_marks.end()),
                                  out_.experimental_marks.end());
    return std::move(out_);
  }

 private:
  void cause(ExploratoryReason r, std::string what) { out_.causes.push_back({r, std::move(what)}); }
  void mark(std::string what) { out_.experimental_marks.push_back(std::move(what)); }

  // The run variant of every item of U (single-variant items included, which [models] does not hold).
  void items() {
    for (const std::string& id : in_.used) {
      const registry::Entry* e = in_.reg.find(id);
      const auto it = in_.variants.find(id);
      if (e == nullptr || it == in_.variants.end()) continue;
      const registry::Variant* v = e->find_variant(it->second);
      if (v == nullptr) continue;
      const std::string what = id + ":" + it->second;
      if (v->cls == VariantClass::kExperimental) cause(ExploratoryReason::kExperimentalVariant, what);
      if (v->cls == VariantClass::kValidation && !validation_purpose_) {
        cause(ExploratoryReason::kValidationVariant, what);
      }
    }
  }

  // One value of C. path is the configuration path in the message spelling; element tells an element field, whose
  // experimental values and fields the manifest can see only through flags.experimental_marks (CH12 12.7.1).
  void judge(const Element& e, const std::string& path, const TomlValue& v, const std::optional<TomlValue>& ref, bool element) {
    bool class_reason = false;
    for (std::string_view x : enum_values(v)) {
      const VariantClass vc = e.class_of_value(x);
      const std::string what = path + "=" + std::string(x);
      if (vc == VariantClass::kExperimental) {
        class_reason = true;
        cause(ExploratoryReason::kExperimentalVariant, what);
        if (element) mark(what);
      } else if (vc == VariantClass::kValidation) {
        class_reason = true;
        if (!validation_purpose_) cause(ExploratoryReason::kValidationVariant, what);
      }
    }
    const bool differs = ref && !same_value(v, *ref);
    if (e.key_class == VariantClass::kExperimental && (differs || !ref)) {
      cause(ExploratoryReason::kExperimentalVariant, path);
      mark(path);
    }
    // A key whose value is a validation or experimental enumeration value takes that value's reason instead.
    if (e.layer == registry::Layer::kReference && !class_reason && differs) cause(ExploratoryReason::kReferenceChanged, path);
  }

  void globals() {
    for (const Element& e : in_.schema.elements()) {
      if ((e.scope != Scope::kGlobal && e.scope != Scope::kPlugin) || (e.files & kFileLayers) == 0) continue;
      const TomlValue* v = in_.c.find_path(e.path);
      if (v == nullptr) continue;
      judge(e, e.path, *v, global_default(e, ctx_), false);
    }
  }

  void track_classes() {
    for (const std::string& cls : in_.classes) {
      for (const Element& e : in_.schema.elements()) {
        if (e.scope != Scope::kClass || !has_prefix(e.path, kClassPrefix)) continue;
        const std::string_view name = std::string_view(e.path).substr(kClassPrefix.size());
        const std::string key = "track_class." + cls + "." + std::string(name);
        const TomlValue* v = in_.c.find_path(key);
        if (v == nullptr) continue;
        judge(e, key, *v, e.class_reference(cls), false);
      }
    }
  }

  // Class tables alg.<s>.<class> of the plug-ins in U (CH10 10.2.4): registry defaults of the plug-in schema.
  void plugin_classes() {
    for (const Element& e : in_.schema.elements()) {
      if (e.scope != Scope::kClass || !has_prefix(e.path, "alg.")) continue;
      const auto star = e.path.find(".*.");
      if (star == std::string::npos) continue;
      const std::string head = e.path.substr(0, star), tail = e.path.substr(star + 3);
      for (const std::string& cls : in_.classes) {
        const std::string key = head + "." + cls + "." + tail;
        if (const TomlValue* v = in_.c.find_path(key)) judge(e, key, *v, e.default_value, false);
      }
    }
  }

  void elements(std::string_view section, Scope scope) {
    const TomlValue* arr = in_.c.find(section);
    const TomlValue* src = in_.d.tree.find(section);
    if (arr == nullptr || !arr->is_array() || src == nullptr || !src->is_array()) return;
    const std::string prefix = std::string(section) + ".";
    for (std::size_t i = 0; i < arr->as_array().size() && i < src->as_array().size(); ++i) {
      const TomlValue& el = arr->as_array()[i];
      const TreeContext ec = ctx_.for_element(section, src->as_array()[i]);
      for (const Element& e : in_.schema.elements()) {
        if (e.scope != scope || !has_prefix(e.path, prefix)) continue;
        const std::string_view f = std::string_view(e.path).substr(prefix.size());
        const TomlValue* v = el.find_path(f);
        if (v == nullptr) continue;
        judge(e, display_path(in_.d.tree, element_key(section, i, f)), *v, element_reference(e, ec, el, f), true);
      }
      if (scope != Scope::kGroup) continue;
      // Fields a group passes to its members: type, range, activity and default of the target. row (CH10 10.3.7).
      walk(el, {}, [&](const std::string& f, const TomlValue& v) {
        const SchemaMatch sm = in_.schema.match(prefix + f);
        if (sm.element == nullptr || sm.element->scope != Scope::kTarget) return;
        judge(*sm.element, display_path(in_.d.tree, element_key(section, i, f)), v,
              member_default(*sm.element, src->as_array()[i], ctx_), true);
      });
    }
  }

  // The registry default of an element field; a BLAIR-PRESET target takes rcs_mean_m2 and life_us from the compiled
  // Blair table (CH10 10.3.2).
  static std::optional<TomlValue> element_reference(const Element& e, const TreeContext& ec, const TomlValue& el,
                                                     std::string_view f) {
    if (e.scope == Scope::kTarget && (f == "rcs_mean_m2" || f == "life_us")) {
      const TomlValue* kind = el.find("kind");
      const TomlValue* preset = el.find("preset");
      if (kind != nullptr && kind->is_string() && kind->as_string() == "BLAIR-PRESET" && preset != nullptr &&
          preset->is_string()) {
        if (const BlairDefaults* b = blair_defaults(preset->as_string())) {
          return f == "rcs_mean_m2" ? TomlValue::real(b->rcs_mean_m2) : TomlValue::integer(b->life_us);
        }
      }
    }
    return element_default(e, ec);
  }

  template <class F>
  static void walk(const TomlValue& t, const std::string& prefix, const F& f) {
    for (const serial::TomlMember& m : t.as_table()) {
      const std::string key = prefix.empty() ? m.key : prefix + "." + m.key;
      if (m.value.is_table()) walk(m.value, key, f);
      else f(key, m.value);
    }
  }

  const ExploratoryInput& in_;
  TreeContext ctx_;
  bool validation_purpose_ = false;
  ExploratoryMarks out_;
};

}  // namespace

std::string_view reason_token(ExploratoryReason r) noexcept {
  switch (r) {
    case ExploratoryReason::kExperimentalVariant: return "EXPERIMENTAL_VARIANT";
    case ExploratoryReason::kReferenceChanged: return "REFERENCE_CHANGED";
    case ExploratoryReason::kValidationVariant: return "VALIDATION_VARIANT";
  }
  return "";
}

bool ExploratoryMarks::has(ExploratoryReason r) const noexcept {
  return std::any_of(causes.begin(), causes.end(), [r](const ExploratoryCause& c) { return c.reason == r; });
}

std::vector<ExploratoryReason> ExploratoryMarks::reasons() const {
  std::vector<ExploratoryReason> out;
  for (ExploratoryReason r : {ExploratoryReason::kExperimentalVariant, ExploratoryReason::kReferenceChanged,
                              ExploratoryReason::kValidationVariant}) {
    if (has(r)) out.push_back(r);
  }
  return out;
}

void ExploratoryMarks::add_experimental_mark(std::string mark) {
  const ExploratoryCause c{ExploratoryReason::kExperimentalVariant, mark};
  const auto at = std::lower_bound(causes.begin(), causes.end(), c, [](const ExploratoryCause& a, const ExploratoryCause& b) {
    return std::tie(a.reason, a.what) < std::tie(b.reason, b.what);
  });
  if (at == causes.end() || at->reason != c.reason || at->what != c.what) causes.insert(at, c);
  const auto m = std::lower_bound(experimental_marks.begin(), experimental_marks.end(), mark);
  if (m == experimental_marks.end() || *m != mark) experimental_marks.insert(m, std::move(mark));
}

ExploratoryMarks exploratory_marks(const ExploratoryInput& in) { return Finder(in).run(); }

}  // namespace sim::core::config
