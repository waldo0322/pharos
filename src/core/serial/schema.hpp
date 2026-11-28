// SPDX-License-Identifier: MIT
// src/core/serial/schema.hpp (sim_serial). Own JSON Schema (draft 2020-12) checker for the keyword subset of
// CH02 2.8.7, used for manifest.json and campaign_manifest.json (CH12 12.7.6, 12.10.2) before they are written.
//   keywords: $schema $id $defs $ref (only "#/$defs/<name>") type properties required additionalProperties
//             propertyNames const enum pattern items minItems maxItems uniqueItems minimum maximum minLength oneOf
//             title description; boolean schemas (true, false)
//   pattern:  anchors, character sets and ranges, ? * + {m} {m,n}, groups, |, one backslash-escaped character;
//             a group that can match the empty string takes no quantifier but ?; judged as an unanchored match
//             (std::regex_search, ECMAScript); a string that holds a control character U+0000 - U+001F fails every
//             pattern (ADR-0123)
// The judgement is meant to equal Python jsonschema 4.23.0 under that pre-check (TST-ARC-018).
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "core/serial/json.hpp"

namespace sim::serial {

struct SchemaFailure {
  std::string instance_path;  // JSON Pointer of the instance location (MANIFEST_SCHEMA message: the first path)
  std::string schema_path;    // JSON Pointer of the failing keyword in the schema document
  std::string detail;         // English, fixed template
};

// The first failure (CH02 2.8.7) is that of the first failing instance in written order: members in
// instance order, items by index, each instance's own keywords (type const enum pattern minLength minimum maximum
// required propertyNames minItems maxItems uniqueItems oneOf, those of a $ref target before those of the node that
// refers to it) before its members and items. A propertyNames failure has the member as its instance path.
struct SchemaResult {
  bool ok = true;
  SchemaFailure failure;  // the first failure (valid when !ok)
};

class JsonSchema {
 public:
  // Compiles a schema document. Returns nothing (and fills *error when given) for a keyword outside the subset,
  // a keyword value of the wrong form, a pattern outside the subset, a $ref that names no "$defs" member, or a
  // cycle of $ref and oneOf that never descends into the instance (it would recurse without end in validate).
  // sim_regtool stops the build in that case (CH02 2.8.7).
  static std::optional<JsonSchema> compile(const Value& document, SchemaFailure* error = nullptr);

  SchemaResult validate(const Value& instance) const;
  // Validates against the sub-schema at a JSON Pointer of the document, for example
  // "/$defs/plugin/properties/decision_kinds"; a pointer that names no compiled schema fails at "".
  SchemaResult validate(const Value& instance, std::string_view schema_pointer) const;

  struct Impl;  // the compiled schema, defined in schema.cpp; shared and immutable, so copies are cheap

 private:
  explicit JsonSchema(std::shared_ptr<const Impl> impl) : impl_(std::move(impl)) {}
  std::shared_ptr<const Impl> impl_;
};

// Checks that a pattern uses only the CH02 2.8.7 subset. Empty optional when it does, else the reason. A group
// quantified by *, +, {m} or {m,n} must not match the empty string ("^(|a){2,5}b$" is outside the subset).
std::optional<std::string> check_pattern_subset(std::string_view pattern);

}  // namespace sim::serial
