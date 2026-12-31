// SPDX-License-Identifier: MIT
#include "gui/model/strings.hpp"

#include <algorithm>

namespace sim::gui {

std::string format_placeholders(std::string_view text, std::initializer_list<FmtArg> args) {
  std::string out;
  out.reserve(text.size() + 16);
  std::size_t i = 0;
  while (i < text.size()) {
    if (text[i] == '{') {
      const std::size_t close = text.find('}', i + 1);
      if (close != std::string_view::npos) {
        const std::string_view name = text.substr(i + 1, close - i - 1);
        const auto it = std::find_if(args.begin(), args.end(), [name](const FmtArg& a) { return a.name == name; });
        if (it != args.end()) {
          out += it->value;
          i = close + 1;
          continue;
        }
      }
    }
    out.push_back(text[i]);
    ++i;
  }
  return out;
}

const StringRow* Strings::find(std::string_view key) const noexcept {
  const auto it = std::lower_bound(rows_.begin(), rows_.end(), key,
                                   [](const StringRow& r, std::string_view k) { return std::string_view(r.key) < k; });
  if (it == rows_.end() || std::string_view(it->key) != key) return nullptr;
  return &*it;
}

const char* Strings::tr(std::string_view key) const {
  const StringRow* r = find(key);
  if (r == nullptr) return key.data();  // keys passed here are literals, so the pointer is NUL-terminated
  return r->en;
}

std::string Strings::fmt(std::string_view key, std::initializer_list<FmtArg> args) const {
  return format_placeholders(tr(key), args);
}

VariantText variant_text(std::string_view code) { return variant_text(code, {}); }

static std::string variant_key(std::string_view code) {
  std::string key;
  for (const char c : code) {
    if (c == '_') key += "__";
    else if (c == '-') key += '_';
    else key += static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
  }
  return key;
}

VariantText variant_text(std::string_view code, std::string_view owner) {
  const auto suffix = "v_" + variant_key(code);
  const Strings strings;
  if (!owner.empty()) {
    const auto key = "variant.by_" + variant_key(owner) + "." + suffix;
    const auto* name = strings.find(key + ".name");
    const auto* tip = strings.find(key + ".tip");
    if (name && tip) return {name->en, tip->en, true};
  }
  const auto key = "variant." + suffix;
  const auto* name = strings.find(key + ".name");
  const auto* tip = strings.find(key + ".tip");
  if (!name || !tip) return {"Unavailable", "This value has no recognized display name.", false};
  return {name->en, tip->en, true};
}

std::string variant_cell(std::string_view recorded, std::string_view owner) {
  if (recorded.empty()) return "Unavailable";
  const auto variant = variant_text(recorded, owner);
  return variant.recognized ? variant.name : std::string(recorded);
}

VariantText outcome_text(std::string_view recorded) { return variant_text(recorded, "OUTCOME"); }

std::string outcome_cell(std::string_view recorded) { return variant_cell(recorded, "OUTCOME"); }

const char* supplied_template_text(std::string_view id, bool description) {
  if (id == "SCN-LOAD-W2-BASE") id = "SCN-LOAD-W2";
  std::string key = "template.";
  for (char c : id) key += c == '-' ? '_' : c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
  key += description ? ".description" : ".title";
  const auto* row = Strings{}.find(key);
  return row ? row->en : nullptr;
}

const char* supplied_example_title(const Strings& strings, std::string_view scenario_id) {
  struct ExampleTitle { std::string_view scenario, key; };
  static constexpr ExampleTitle titles[]{
      {"SCN-LOAD-BASE", K("scene.busy_example")}, {"SCN-ARC-SINGLE", K("scene.open_example")},
      {"SCN-DEMO-50AC", K("template.scn_demo_50ac.title")},
      {"SCN-LOAD-W2-BASE", K("template.scn_load_w2.title")},
      {"SCN-OVERLOAD-DEMO", K("template.scn_overload_demo.title")},
      {"SCN-BLAIR-T1", K("template.scn_blair_t1.title")},
      {"SCN-BLAIR-T2", K("template.scn_blair_t2.title")},
      {"SCN-BLAIR-T3", K("template.scn_blair_t3.title")},
      {"SCN-BLAIR-T4", K("template.scn_blair_t4.title")},
      {"SCN-BLAIR-T5", K("template.scn_blair_t5.title")},
      {"SCN-BLAIR-T6", K("template.scn_blair_t6.title")}};
  for (const auto& example : titles) if (example.scenario == scenario_id) return strings.tr(example.key);
  return nullptr;
}
}  // namespace sim::gui
