// SPDX-License-Identifier: MIT
// tests/unit/serial/test_schema_crosscheck.cpp: TST-ARC-018 style comparison (REQ-ARC-033) of the own schema checker
// with Python jsonschema 4.23.0 on 240 variants of the TV-LOG-006 and TV-LOG-010 samples (deleted members, other
// types, unknown members, LF after pattern-checked strings). The variants and the jsonschema verdicts are made by
// data/gen_schema_crosscheck.py; the bases are the spec blocks in data/.
#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "core/serial/schema.hpp"
#include "serial_test_util.hpp"

using sim::serial::JsonSchema;
using sim::serial::Value;
using serial_test::parse_or_throw;
using serial_test::read_data;

namespace {

std::vector<std::string> pointer_tokens(std::string_view p) {
  std::vector<std::string> out;
  std::size_t i = 1;
  while (i <= p.size()) {
    const auto next = p.find('/', i);
    const std::string_view raw = p.substr(i, next == std::string_view::npos ? std::string_view::npos : next - i);
    std::string t;
    for (std::size_t k = 0; k < raw.size(); ++k) {
      if (raw[k] == '~' && k + 1 < raw.size()) {
        t.push_back(raw[k + 1] == '1' ? '/' : '~');
        ++k;
      } else {
        t.push_back(raw[k]);
      }
    }
    out.push_back(std::move(t));
    if (next == std::string_view::npos) break;
    i = next + 1;
  }
  return out;
}

void apply(Value& doc, std::string_view op, std::string_view path, const Value& value) {
  const auto tokens = pointer_tokens(path);
  REQUIRE_FALSE(tokens.empty());
  Value* parent = &doc;
  for (std::size_t k = 0; k + 1 < tokens.size(); ++k) {
    parent = parent->is_array() ? &parent->as_array()[std::stoul(tokens[k])] : parent->find(tokens[k]);
    REQUIRE(parent != nullptr);
  }
  const std::string& last = tokens.back();
  if (parent->is_array()) {
    auto& a = parent->as_array();
    const auto idx = std::stoul(last);
    REQUIRE(idx < a.size());
    if (op == "delete") {
      a.erase(a.begin() + static_cast<std::ptrdiff_t>(idx));
    } else {
      a[idx] = value;
    }
  } else if (op == "delete") {
    REQUIRE(parent->erase(last));
  } else {
    parent->set(last, value);
  }
}

}  // namespace

TEST_CASE("TST-ARC-018 style: same verdict as jsonschema 4.23.0 on 240 variants", "[serial][schema][TST-ARC-018]") {
  const std::map<std::string, std::string> schema_of = {
      {"tv_log_006_manifest.json", "manifest.schema.json"},
      {"tv_log_010_campaign_manifest.json", "campaign_manifest.schema.json"}};
  std::map<std::string, Value> bases;
  std::map<std::string, JsonSchema> schemas;
  for (const auto& [base, schema] : schema_of) {
    bases.emplace(base, parse_or_throw(read_data(base)));
    auto compiled = JsonSchema::compile(parse_or_throw(read_data(schema)));
    REQUIRE(compiled.has_value());
    schemas.emplace(base, *compiled);
    REQUIRE(schemas.at(base).validate(bases.at(base)).ok);
  }

  const std::string lines = read_data("schema_crosscheck.jsonl");
  std::size_t n = 0;
  std::size_t n_valid = 0;
  std::size_t pos = 0;
  while (pos < lines.size()) {
    const auto nl = lines.find('\n', pos);
    const std::string_view line(lines.data() + pos, (nl == std::string::npos ? lines.size() : nl) - pos);
    pos = nl == std::string::npos ? lines.size() : nl + 1;
    if (line.empty()) continue;
    const Value row = parse_or_throw(line);
    const std::string& base = row.find("base")->as_string();
    Value doc = bases.at(base);
    apply(doc, row.find("op")->as_string(), row.find("path")->as_string(), *row.find("value"));
    const auto r = schemas.at(base).validate(doc);
    INFO(line << "\n  own checker: " << (r.ok ? "valid" : "invalid at " + r.failure.instance_path + " (" +
                                                             r.failure.schema_path + ")"));
    CHECK(r.ok == row.find("valid")->as_bool());
    ++n;
    n_valid += r.ok ? 1 : 0;
  }
  CHECK(n == 240);
  CHECK(n_valid == 35);   // the jsonschema count of data/gen_schema_crosscheck.py on the regenerated samples
}
