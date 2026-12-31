// SPDX-License-Identifier: MIT
// src/core/config/schema.hpp (sim_core). The configuration schema of CH10 10.1.7 as the resolver uses it: the
// elements of schemas/config.schema.toml (registry parameters, structure keys of schemas/structure.toml and the
// models.<ID> keys) with the type, range and len grammars parsed, the conditions of 10.1.6a parsed, the layer and
// class of every element (CH00 0.6.3, 0.7), and lookups from a concrete configuration path to its element (class
// keys, plugin keys, target and group fields).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <regex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/registry/cond.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

using registry::Scope;
using registry::VariantClass;

// The configuration format version this program reads and writes (CH10 10.1.10: "1.0").
inline constexpr int kFormatMajor = 1;
inline constexpr int kFormatMinor = 0;

// Bits of the schema field files (CH10 10.1.7).
inline constexpr std::uint8_t kFileScenario = 1;
inline constexpr std::uint8_t kFilePreset = 2;
inline constexpr std::uint8_t kFileCampaign = 4;
inline constexpr std::uint8_t kFileCampaignSet = 8;
inline constexpr std::uint8_t kFileCli = 16;
// Files of the configuration layers L2 - L5 (CH10 10.1.4: the keys fill may write).
inline constexpr std::uint8_t kFileLayers = kFileScenario | kFilePreset | kFileCampaignSet | kFileCli;

// CH10 10.1.7 type grammar.
struct TypeSpec {
  enum class Kind : std::uint8_t {
    kInt, kFloat, kBool, kString, kEnum, kArray, kTable, kBreakpoints, kMacroList, kTurnList, kSetList, kAny,
  };
  Kind kind = Kind::kAny;
  std::vector<std::string> values;          // kEnum, in schema order
  std::shared_ptr<const TypeSpec> element;  // kArray
  std::string text;

  bool has_value(std::string_view v) const noexcept;
  // The scalar kind of the leaves (element type of arrays, recursively).
  const TypeSpec& leaf() const noexcept;
};
std::optional<TypeSpec> parse_type(std::string_view text);

// A number of the range grammar: integer literals stay integers so that int64 bounds compare exactly.
struct RangeNumber {
  bool is_int = false;
  std::int64_t i = 0;
  double d = 0.0;
};

// CH10 10.1.7 range grammar: "" | number | interval | "{" number ( ", " number )* "}".
class RangeSpec {
 public:
  enum class Kind : std::uint8_t { kNone, kFixed, kInterval, kSet };
  static std::optional<RangeSpec> parse(std::string_view text);
  Kind kind() const noexcept { return kind_; }
  bool empty() const noexcept { return kind_ == Kind::kNone; }
  // True for an int64 or float64 inside the range; any other value is inside (pattern and type rule them).
  bool contains(const serial::TomlValue& v) const;
  const std::string& text() const noexcept { return text_; }

 private:
  Kind kind_ = Kind::kNone;
  RangeNumber lo_, hi_;
  bool lo_inf_ = true, hi_inf_ = true, lo_open_ = false, hi_open_ = false;
  std::vector<RangeNumber> set_;
  std::string text_;
};

// CH10 10.1.7 len: "a-b" or "=<path>" (the length of another array key of the same table or element).
struct LenSpec {
  enum class Kind : std::uint8_t { kNone, kMinMax, kSameAs };
  Kind kind = Kind::kNone;
  std::size_t min = 0;
  std::size_t max = 0;
  std::string same_as;
  static std::optional<LenSpec> parse(std::string_view text);
};

struct ConditionalValue {
  std::string when_text;
  registry::Cond when;
  serial::TomlValue value;
};

// Per-class default and range of a track_class.*.<name> key (CH10 10.1.7 class_values).
struct ClassSpec {
  std::string cls;
  std::optional<serial::TomlValue> default_value;
  RangeSpec range;
};

// One element of schemas/config.schema.toml (CH10 10.1.7 field table).
struct Element {
  std::string path;
  Scope scope = Scope::kGlobal;
  TypeSpec type;
  std::string unit;
  std::optional<serial::TomlValue> default_value;
  std::vector<ConditionalValue> default_if;
  std::string required_if_text;
  std::optional<registry::Cond> required_if;
  bool optional = false;
  RangeSpec range;
  std::string pattern_text;
  std::shared_ptr<const std::regex> pattern;
  LenSpec len;
  std::vector<std::string> item;      // item[0] defines the key
  std::vector<std::string> variants;  // ["*"] = every variant
  std::string used_if_text;
  std::optional<registry::Cond> used_if;
  std::uint8_t files = 0;
  registry::Layer layer = registry::Layer::kReference;  // field layer (CH00 0.7)
  // Field class (CH10 10.1.7): a string is the key's own class; a table gives the class of each enumeration value
  // (or variant of a models.<ID> element) that is not STANDARD.
  VariantClass key_class = VariantClass::kStandard;
  std::vector<std::pair<std::string, VariantClass>> value_classes;
  bool hash = true;
  int since_major = 1;
  int since_minor = 0;
  std::vector<ClassSpec> class_values;

  // Declaration required without condition: no default, default_if or required_if, and not optional.
  bool required() const noexcept;
  bool allows(std::uint8_t file_bit) const noexcept { return (files & file_bit) != 0; }
  bool used_by_variant(std::string_view variant) const noexcept;
  // The class of one enumeration value (or variant) of this key: its value_classes entry, else STANDARD.
  VariantClass class_of_value(std::string_view value) const noexcept;
  // Default and range of a CLASS key for class cls: the predefined class's class_values, else the element's own
  // (the "other class" rule of CH07 7.3.7).
  const std::optional<serial::TomlValue>& class_default(std::string_view cls) const noexcept;
  // Comparison only (CH10 10.1.6): a track class without its own value uses the aircraft reference.
  const std::optional<serial::TomlValue>& class_reference(std::string_view cls) const noexcept;
  const RangeSpec& class_range(std::string_view cls) const noexcept;
  // The last segment of the path ("dwells" of track_class.*.dwells).
  std::string_view name() const noexcept;
};

// The element a concrete path refers to, with the class segment of a CLASS key.
struct SchemaMatch {
  const Element* element = nullptr;
  std::string cls;
};

class Schema {
 public:
  // Reads the text of schemas/config.schema.toml (the layout of the registry report: [meta] format_version, then
  // one [[element]] table per key). Returns nothing on any error and fills *error.
  static std::optional<Schema> parse(std::string_view text, std::string* error = nullptr);
  // The embedded schemas/config.schema.toml (generated/schema_blob.cpp).
  static std::optional<Schema> load_embedded(std::string* error = nullptr);

  std::span<const Element> elements() const noexcept { return elements_; }
  // Exact schema path ("track_class.*.dwells", "models.MDL-RAD-LOOKCOMB-v1").
  const Element* find(std::string_view schema_path) const noexcept;
  // A concrete path without selectors and element indices: track_class.<c>.<n> -> track_class.*.<n>,
  // alg.<s>.<c>.<n> -> alg.<s>.*.<n> (when no PLUGIN key alg.<s>.<c>.<n> exists), target.<f>, target_group.<f>;
  // a group field without a group row falls back to the target field it passes to members (CH10 10.3.7).
  SchemaMatch match(std::string_view path) const;
  // True when path is an inner table of some element path (class segments compared as "*").
  // A nonzero file bit restricts the search to keys allowed in that layer.
  bool is_table(std::string_view path, std::uint8_t file_bit = 0) const;
  // True when path is an inner table of some element path as written (no class substitution).
  bool is_exact_table(std::string_view path) const;
  // True when s is the configuration prefix of some plugin, so that the schema has keys alg.<s>.
  bool is_plugin_section(std::string_view s) const;
  // True when alg.<s>.<name> is a PLUGIN-scope element (CFG_PATH when a class table has that name, 10.2.4).
  bool is_plugin_key(std::string_view s, std::string_view name) const;
  // The elements of configuration prefix s: alg.<s>.<key> and alg.<s>.*.<key>.
  std::vector<const Element*> plugin_elements(std::string_view s) const;

 private:
  std::vector<Element> elements_;
  std::unordered_map<std::string, std::size_t> by_path_;
  std::unordered_set<std::string> tables_;
};

// The class segment rule of CH10 10.2.5: ^[a-z][a-z0-9_]{0,31}$.
bool is_class_name(std::string_view s) noexcept;
// The standard target class of CH10 10.2.5 (aircraft): the registry class that exists without a declaration and
// carries registry class values.
bool is_predefined_class(std::string_view s) noexcept;

}  // namespace sim::core::config
