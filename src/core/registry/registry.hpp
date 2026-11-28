// SPDX-License-Identifier: MIT
// src/core/registry/registry.hpp (sim_core). The embedded model registry (INF-REGISTRY-v1, CH02 2.8): the typed
// entries of every registry/<area>.toml, the model-data files, the registry hash H_reg (EQ-02-001) and lookups.
//
// The executable reads only the bytes sim_regtool embedded (generated/registry_blob.cpp): the RFC 8785 text of
// { path(f): J(T(f)) }. J maps integers to decimal strings (CH10 EQ-10-002), so the reader undoes J with the
// declared types: integer fields of 2.8.1 and parameter values of type int64 become integers again.
//
// Format of 2.8.1 for the scope of the first release: an entry's status is ACTIVE, DEFERRED (planned, not
// selectable) or DEPRECATED, and only an ACTIVE entry has used_if; every variant has a class (CH00 0.6.3); every
// param has a layer (CH00 0.7) and a class, which is the key's own class or, for an enumeration, the class of each
// value that is not STANDARD (CH10 10.1.7).
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::registry {

enum class Role : std::uint8_t { kWorld, kControl, kPlan, kEval, kInf };
enum class ResultImpact : std::uint8_t { kResult, kOracle, kNone };
enum class Status : std::uint8_t { kActive, kDeferred, kDeprecated };
enum class Basis : std::uint8_t { kSource, kCorrected, kDerived, kDesign };
// CH10 10.1.7 scope values.
enum class Scope : std::uint8_t { kGlobal, kClass, kPlugin, kTarget, kGroup, kModels, kMeta, kCampaign };
// CH10 10.1.7 files values.
enum class FileKind : std::uint8_t { kScenario, kPreset, kCampaign, kCampaignSet, kCli };
// CH00 0.6.3 classes of a variant, an enumeration value or a key (registry field class; absent = STANDARD).
enum class VariantClass : std::uint8_t { kStandard, kValidation, kExperimental };
// CH00 0.7 parameter layers that reach the registry (INTERNAL values are constants, not keys).
enum class Layer : std::uint8_t { kExperiment, kScenario, kReference, kUserPreference, kFileFormat };

std::string_view class_name(VariantClass c) noexcept;  // STANDARD, VALIDATION, EXPERIMENTAL
std::string_view layer_name(Layer l) noexcept;         // EXPERIMENT, SCENARIO, REFERENCE, USER-PREFERENCE, FILE-FORMAT

struct Variant {
  std::string name;
  std::string source;             // citation string, may be empty
  std::string tag;                // weakest evidence tag (P S B D A U)
  std::vector<std::string> tags;  // every tag of a compound cell, table order; empty when tag says all
  bool implemented = false;       // the variant has code and a binding in this build (CH02 2.8.1)
  VariantClass cls = VariantClass::kStandard;  // field class (CH02 2.8.1)
};

// The class of one enumeration value that is not STANDARD (CH10 10.1.7 class table).
struct ValueClass {
  std::string value;
  VariantClass cls = VariantClass::kStandard;
};

struct ConditionalDefault {
  std::string when;  // cond text (CH10 10.1.6a)
  serial::TomlValue value;
};

// Per-class default and range of a track_class.<class>.<name> key (CH02 2.8.1). No default: the key must be
// declared for that class.
struct ClassValue {
  std::string cls;
  std::optional<serial::TomlValue> default_value;
  std::string range;
};

struct Param {
  std::string key;  // registry key, placeholders as written (track_class.<class>.dwells)
  std::string symbol;
  std::string meaning_en;
  std::string unit;  // ASCII unit token, "-" for none
  std::string type;  // CH10 10.1.7 type grammar
  std::optional<serial::TomlValue> default_value;
  std::vector<ConditionalDefault> default_if;
  bool optional = false;
  std::string range;
  std::optional<std::string> len;
  std::optional<std::string> pattern;
  std::vector<ClassValue> class_values;
  std::string source;
  std::string tag;
  std::vector<std::string> tags;
  Layer layer = Layer::kReference;
  // Field class: a string is the key's own class (key_class); a table gives the class of the enumeration values
  // that are not STANDARD (value_classes, in the member order of the embedded JCS text: sorted by value).
  VariantClass key_class = VariantClass::kStandard;
  std::vector<ValueClass> value_classes;
  bool card = false;
  bool hash = true;
  Scope scope = Scope::kGlobal;
  std::vector<FileKind> files;
  std::vector<std::string> item;      // item[0] defines the key
  std::vector<std::string> variants;  // ["*"] = every variant
  std::optional<std::string> used_if;
  std::optional<std::string> required_if;
  std::string since;
  std::string doc;

  // Declaration required without condition: no default, default_if, required_if, and not optional (CH02 2.8.1).
  bool required() const noexcept;
  bool used_by_variant(std::string_view variant) const noexcept;
  // The class of one value of this key: its value_classes entry, else STANDARD (the key's own class is key_class).
  VariantClass class_of_value(std::string_view value) const noexcept;
};

struct RngUse {
  std::int64_t purpose = 0;  // CH03 3.6.1 purpose code
  std::string entity;
  std::string index;
  std::string draws;
};

struct Entry {
  std::string id;
  std::int64_t version = 0;
  std::string title;
  std::string area;
  Role role = Role::kInf;
  Status status = Status::kActive;
  std::string chapter;
  std::vector<std::string> citations;
  std::vector<std::string> layers;  // ALG items: L1, L2, L3
  ResultImpact result_impact = ResultImpact::kNone;
  Basis basis = Basis::kDesign;
  std::vector<std::string> deviation;
  std::vector<std::string> adr;
  std::string default_variant;
  std::string used_if;  // empty when the entry is not ACTIVE (registry_index.md section 12)
  std::string domain;
  std::vector<std::string> numeric;
  std::vector<RngUse> rng;
  std::vector<std::string> validation_tv;
  std::vector<std::string> validation_tst;
  std::string approx;
  std::vector<std::string> code;
  std::vector<std::string> equations;
  std::vector<Variant> variants;
  std::vector<Param> params;
  std::string file;  // path(f) of the registry file that holds the entry

  const Variant* find_variant(std::string_view name) const noexcept;
  bool is_mdl() const noexcept;
  bool is_alg() const noexcept;
  bool is_inf() const noexcept;
};

// A registry/data/*.toml file (meta.kind = "MODEL-DATA") or registry/deviations.toml, kept in the J form; the
// model that reads it knows its schema.
struct DataFile {
  std::string path;       // path(f), for example registry/data/tgt_blair6.toml
  serial::Value content;  // J(T(f)); meta.kind is MODEL-DATA or DEVIATIONS (registry/deviations.toml)
};

struct LoadError {
  std::string path;     // registry file or JSON Pointer of the offending value
  std::string message;  // English, fixed template
};

class Registry {
 public:
  // Move-only: the key index holds views into the entries.
  Registry(Registry&&) noexcept = default;
  Registry& operator=(Registry&&) noexcept = default;
  Registry(const Registry&) = delete;
  Registry& operator=(const Registry&) = delete;

  // Reads the embedded JCS bytes; checks SHA-256(bytes) = expected_hash_hex first (Algorithm 2.4
  // load_embedded_registry). Returns nothing on any failure and fills *error.
  static std::optional<Registry> from_jcs(std::string_view jcs, std::string_view expected_hash_hex,
                                          LoadError* error = nullptr);

  std::string_view hash_hex() const noexcept { return hash_; }
  // Entries sorted by ID bytes.
  std::span<const Entry> entries() const noexcept { return entries_; }
  const Entry* find(std::string_view id) const noexcept;
  // The param of a registry key, placeholders as written ("track_class.<class>.dwells").
  const Param* find_param(std::string_view key) const noexcept;
  // The param a concrete configuration path refers to: track_class.<c>.<n> -> track_class.<class>.<n>,
  // alg.<s>.<c>.<n> -> alg.<s>.<class>.<n>, target paths as written. nullptr when no registry key matches.
  const Param* match_param(std::string_view path) const noexcept;
  // The entry that defines a param (its item[0]).
  const Entry* entry_of(const Param& p) const noexcept;
  std::span<const DataFile> data_files() const noexcept { return data_; }
  const DataFile* find_data(std::string_view path) const noexcept;

 private:
  Registry() = default;
  std::string hash_;
  std::vector<Entry> entries_;
  std::vector<DataFile> data_;
  std::vector<std::pair<std::string_view, const Param*>> by_key_;  // sorted by key bytes
};

// The registry of this executable (generated/registry_blob.cpp). Thrown away and rebuilt on every call; the
// caller keeps the result (CH02 2.6.7: no lazily initialised state shared between runs).
std::optional<Registry> load_embedded_registry(LoadError* error = nullptr);

// Undoes J (CH10 EQ-10-002) for a value of a CH10 10.1.7 type: int64 from decimal strings, float64 from numbers,
// arrays element-wise, breakpoints as [int64, float64] pairs. table, macro-list, turn-list, set-list and any keep
// the J form of their members (strings stay strings, numbers become float64). Nothing on a mismatch.
std::optional<serial::TomlValue> value_from_j(const serial::Value& v, std::string_view type);

}  // namespace sim::core::registry
