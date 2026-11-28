// SPDX-License-Identifier: MIT
// tests/unit/serial/test_schema.cpp: the JSON Schema subset checker of CH02 2.8.7 (keywords, pattern subset,
// control-character pre-check, jsonschema 4.23 semantics of the keywords used).
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

#include "core/serial/schema.hpp"
#include "serial_test_util.hpp"

using sim::serial::JsonSchema;
using sim::serial::Value;
using serial_test::parse_or_throw;

namespace {

JsonSchema schema_of(std::string_view text) {
  sim::serial::SchemaFailure err;
  auto s = JsonSchema::compile(parse_or_throw(text), &err);
  INFO("compile error at " << err.schema_path << ": " << err.detail);
  REQUIRE(s.has_value());
  return *s;
}

bool valid(const JsonSchema& s, std::string_view instance) { return s.validate(parse_or_throw(instance)).ok; }

bool compiles(std::string_view text) { return JsonSchema::compile(parse_or_throw(text)).has_value(); }

}  // namespace

TEST_CASE("schema keyword subset: unknown keywords and bad references stop the compile", "[serial][schema]") {
  CHECK(compiles("{\"$schema\":\"https://json-schema.org/draft/2020-12/schema\",\"$id\":\"urn:x\",\"title\":\"t\","
                 "\"description\":\"d\",\"type\":\"object\"}"));
  CHECK(compiles("true"));
  for (const char* bad : {"{\"format\":\"date-time\"}", "{\"patternProperties\":{}}", "{\"allOf\":[]}",
                          "{\"exclusiveMinimum\":0}", "{\"$ref\":\"#/definitions/x\"}", "{\"$ref\":\"#/$defs/missing\"}",
                          "{\"$ref\":\"other.json#/$defs/x\"}", "{\"items\":[{}]}", "{\"type\":\"int\"}",
                          "{\"minItems\":-1}", "{\"oneOf\":[]}", "{\"required\":[1]}", "3"}) {
    INFO(bad);
    sim::serial::SchemaFailure err;
    CHECK_FALSE(JsonSchema::compile(parse_or_throw(bad), &err).has_value());
    CHECK_FALSE(err.detail.empty());
  }
}

TEST_CASE("pattern subset of CH02 2.8.7", "[serial][schema]") {
  using sim::serial::check_pattern_subset;
  for (const char* ok : {"^[0-9a-f]{64}$", "^(0|[1-9][0-9]{0,18})$", "^[A-Za-z0-9._/-]+$", "^[0-9]+\\.[0-9]+$",
                         "^[A-Za-z0-9]+(\\+[A-Za-z0-9]+)*$", "^(E|W)-[A-Z][A-Z0-9]*$", "ab?c", "x{3}"}) {
    INFO(ok);
    CHECK_FALSE(check_pattern_subset(ok).has_value());
  }
  for (const char* bad : {"\\d+", "\\w", "^(?=a)", "(a)\\1", "[^a]", "a.b", "a{2,}", "a**", "a+?", "(a", "a)", "[a",
                          "\\", "{2}", "*a", "a{3,1}", "[\\d]"}) {
    INFO(bad);
    CHECK(check_pattern_subset(bad).has_value());
  }
}

TEST_CASE("pattern subset: no quantifier but ? on a group that can match the empty string", "[serial][schema]") {
  // Python re.search("^(|a){2,5}b$", "ab") matches (jsonschema 4.23.0: valid), MSVC 14.44
  // std::regex_search does not, so such patterns are refused when the schema is compiled.
  using sim::serial::check_pattern_subset;
  for (const char* bad : {"^(|a){2,5}b$", "^x(:|){2,5}9$", "(a?)*", "^(a|){2}$", "(a*)+", "((a)?)+", "(^)*",
                          "(a|b?){0,3}", "([a-z]{0}){1}", "((a|))+"}) {
    INFO(bad);
    const auto why = check_pattern_subset(bad);
    REQUIRE(why.has_value());
    CHECK(*why == "quantified group can match the empty string");
  }
  for (const char* ok : {"^[a-z][a-z0-9_]*(\\.[a-z][a-z0-9_]*)+$", "(a|)?", "(a?b)+", "(a|b)*", "(a?)", "(a{1,2}){3}",
                         "(a|(b|c?)d)+", "(a?)?"}) {
    INFO(ok);
    CHECK_FALSE(check_pattern_subset(ok).has_value());
  }
  sim::serial::SchemaFailure err;
  CHECK_FALSE(JsonSchema::compile(parse_or_throw(R"({"pattern":"^(|a){2,5}b$"})"), &err).has_value());
  CHECK(err.schema_path == "/pattern");
}

TEST_CASE("pattern is an unanchored ECMAScript search with the control-character pre-check", "[serial][schema]") {
  const JsonSchema s = schema_of("{\"type\":\"string\",\"pattern\":\"[0-9]+\"}");
  CHECK(valid(s, "\"ab12\""));          // unanchored
  CHECK_FALSE(valid(s, "\"abc\""));
  const JsonSchema a = schema_of("{\"pattern\":\"^[a-z]+$\"}");
  CHECK(valid(a, "\"abc\""));
  CHECK_FALSE(valid(a, "\"abc\\n\""));  // Python re's '$' would match before the LF; the pre-check fails it
  CHECK_FALSE(valid(a, "\"a\\tb\""));
  CHECK(valid(a, "5"));                 // pattern ignores non-strings
}

TEST_CASE("type, integer and number follow jsonschema 4.23 (draft 2020-12)", "[serial][schema]") {
  const JsonSchema i = schema_of("{\"type\":\"integer\"}");
  CHECK(valid(i, "3"));
  CHECK(valid(i, "3.0"));       // integral binary64 is an integer
  CHECK_FALSE(valid(i, "3.5"));
  CHECK_FALSE(valid(i, "true"));
  const JsonSchema n = schema_of("{\"type\":[\"number\",\"null\"]}");
  CHECK(valid(n, "3"));
  CHECK(valid(n, "null"));
  CHECK_FALSE(valid(n, "\"3\""));
  CHECK_FALSE(valid(n, "false"));
}

TEST_CASE("object keywords: properties, required, additionalProperties, propertyNames", "[serial][schema]") {
  const JsonSchema s = schema_of(
      "{\"type\":\"object\",\"required\":[\"a\"],\"properties\":{\"a\":{\"type\":\"string\"}},"
      "\"additionalProperties\":{\"type\":\"integer\",\"minimum\":0},\"propertyNames\":{\"pattern\":\"^[a-z]+$\"}}");
  CHECK(valid(s, "{\"a\":\"x\",\"b\":1}"));
  CHECK_FALSE(valid(s, "{\"b\":1}"));
  CHECK_FALSE(valid(s, "{\"a\":1}"));
  CHECK_FALSE(valid(s, "{\"a\":\"x\",\"b\":-1}"));
  CHECK_FALSE(valid(s, "{\"a\":\"x\",\"B\":1}"));
  const auto r = s.validate(parse_or_throw("{\"a\":\"x\",\"c~/\":-1}"));
  CHECK_FALSE(r.ok);
  CHECK(r.failure.instance_path == "/c~0~1");
  const JsonSchema closed = schema_of("{\"properties\":{\"a\":{}},\"additionalProperties\":false}");
  CHECK(valid(closed, "{\"a\":[1]}"));
  CHECK_FALSE(valid(closed, "{\"z\":0}"));
}

TEST_CASE("array keywords, const, enum, oneOf, minLength in code points, $ref", "[serial][schema]") {
  const JsonSchema s = schema_of(
      "{\"$defs\":{\"lvl\":{\"enum\":[\"OK\",1,null]}},\"type\":\"array\",\"items\":{\"$ref\":\"#/$defs/lvl\"},"
      "\"minItems\":1,\"maxItems\":3,\"uniqueItems\":true}");
  CHECK(valid(s, "[\"OK\",1.0]"));
  CHECK_FALSE(valid(s, "[]"));
  CHECK_FALSE(valid(s, "[1,1.0]"));  // 1 and 1.0 are equal
  CHECK_FALSE(valid(s, "[\"OK\",1,null,\"OK\"]"));
  CHECK_FALSE(valid(s, "[true]"));    // true is not 1
  const JsonSchema c = schema_of("{\"const\":{\"a\":[1,2]}}");
  CHECK(valid(c, "{\"a\":[1.0,2]}"));
  CHECK_FALSE(valid(c, "{\"a\":[2,1]}"));
  const JsonSchema o = schema_of("{\"oneOf\":[{\"type\":\"null\"},{\"type\":\"integer\"},{\"type\":\"number\"}]}");
  CHECK(valid(o, "null"));
  CHECK(valid(o, "2.5"));
  CHECK_FALSE(valid(o, "2"));  // integer and number both match
  const JsonSchema l = schema_of("{\"minLength\":2}");
  CHECK_FALSE(valid(l, "\"\\u00e9\""));  // one code point, two bytes
  CHECK(valid(l, "\"\\u00e9\\u00e9\""));
  const JsonSchema mm = schema_of("{\"minimum\":0,\"maximum\":4294967295}");
  CHECK(valid(mm, "4294967295"));
  CHECK_FALSE(valid(mm, "4294967296"));
  CHECK_FALSE(valid(mm, "-0.5"));
}

// CH02 U-4 evidence: with MSVC 14.44, std::regex_search throws regex_error
// (error_stack) once the characters matched inside a repeated group add up to somewhere between about 300 and 600;
// Python re does not, and jsonschema 4.23.0 calls this 601-character name valid. The checker counts an engine failure
// as no match, so the verdicts differ. The check keeps the jsonschema verdict and is expected to fail until U-4 is
// decided (own matcher for the subset, or a length bound in the schema).
TEST_CASE("U-4: a group repeated 300 times (jsonschema: valid)", "[serial][schema][!shouldfail]") {
  const JsonSchema s = schema_of("{\"pattern\":\"^[a-z][a-z0-9_]*(\\\\.[a-z][a-z0-9_]*)+$\"}");
  std::string name = "a";
  for (int i = 0; i < 300; ++i) name += ".a";
  CHECK(s.validate(Value::string(name)).ok);
}

TEST_CASE("validate at a sub-schema pointer", "[serial][schema]") {
  const JsonSchema s = schema_of("{\"$defs\":{\"a~b\":{\"type\":\"string\"}},\"properties\":{\"x\":{\"type\":\"integer\"}}}");
  CHECK(s.validate(parse_or_throw("\"s\""), "/$defs/a~0b").ok);
  CHECK_FALSE(s.validate(parse_or_throw("1"), "/$defs/a~0b").ok);
  CHECK(s.validate(parse_or_throw("1"), "/properties/x").ok);
  CHECK_FALSE(s.validate(parse_or_throw("1"), "/nowhere").ok);
}

TEST_CASE("a $ref cycle that never descends into the instance stops the compile", "[serial][schema]") {
  // Such a schema must not compile: validate would overflow the stack.
  sim::serial::SchemaFailure err;
  const auto refused_at = [&](std::string_view text) {
    err = {};
    const bool compiled = JsonSchema::compile(parse_or_throw(text), &err).has_value();
    CHECK(err.detail == (compiled ? "" : "reference cycle that never descends into the instance"));
    return compiled ? std::string("(compiled)") : err.schema_path;
  };
  CHECK(refused_at(R"({"$defs":{"a":{"$ref":"#/$defs/a"}},"$ref":"#/$defs/a"})") == "/$defs/a/$ref");
  CHECK(refused_at(R"({"$defs":{"a":{"$ref":"#/$defs/b"},"b":{"oneOf":[{"$ref":"#/$defs/a"}]}},)"
                   R"("properties":{"x":{"$ref":"#/$defs/a"}}})") == "/$defs/b/oneOf/0/$ref");
  CHECK(refused_at(R"({"$defs":{"a":{"oneOf":[true,{"$ref":"#/$defs/a"}]}},"$ref":"#/$defs/a"})") ==
        "/$defs/a/oneOf/1/$ref");
  CHECK(refused_at(R"({"$defs":{"a":{"$ref":"#/$defs/b"},"b":{"$ref":"#/$defs/c"},"c":{"$ref":"#/$defs/a"}}})") ==
        "/$defs/c/$ref");
  // Recursion that goes down into the instance is fine, and so are shared targets without a cycle.
  const JsonSchema tree = schema_of(
      R"({"$defs":{"tree":{"type":"object","properties":{"kids":{"type":"array","items":{"$ref":"#/$defs/tree"}}}}},"$ref":"#/$defs/tree"})");
  CHECK(valid(tree, R"({"kids":[{"kids":[]}]})"));
  CHECK_FALSE(valid(tree, R"({"kids":[{"kids":3}]})"));
  const JsonSchema shared = schema_of(
      R"({"$defs":{"s":{"type":"string"},"t":{"$ref":"#/$defs/s"}},"oneOf":[{"$ref":"#/$defs/s"},{"$ref":"#/$defs/t","minLength":2}]})");
  CHECK(valid(shared, R"("a")"));
  CHECK_FALSE(valid(shared, R"("ab")"));  // both branches match
}

TEST_CASE("first failure: an instance's own keywords before its children", "[serial][schema]") {
  const JsonSchema u = schema_of(R"({"type":"array","items":{"type":"integer"},"uniqueItems":true})");
  auto r = u.validate(parse_or_throw(R"(["x","x"])"));
  REQUIRE_FALSE(r.ok);
  CHECK(r.failure.instance_path.empty());  // uniqueItems of the array, not /0
  CHECK(r.failure.schema_path == "/uniqueItems");
  r = u.validate(parse_or_throw(R"(["x","y"])"));
  REQUIRE_FALSE(r.ok);
  CHECK(r.failure.instance_path == "/0");

  const JsonSchema o =
      schema_of(R"({"properties":{"a":{"type":"string"}},"oneOf":[{"required":["x"]},{"required":["y"]}]})");
  r = o.validate(parse_or_throw(R"({"a":1})"));
  REQUIRE_FALSE(r.ok);
  CHECK(r.failure.instance_path.empty());  // oneOf of the object, not /a
  CHECK(r.failure.schema_path == "/oneOf");

  // Members in instance order, each member before the next one's subtree; the keywords of the $ref target and of
  // the referring node both count as the instance's own.
  const JsonSchema m = schema_of(
      R"({"$defs":{"pt":{"type":"object","required":["x"]}},"properties":{"p":{"$ref":"#/$defs/pt",)"
      R"("properties":{"x":{"type":"integer"}}},"q":{"type":"string"}}})");
  r = m.validate(parse_or_throw(R"({"q":1,"p":{}})"));
  REQUIRE_FALSE(r.ok);
  CHECK(r.failure.instance_path == "/q");
  r = m.validate(parse_or_throw(R"({"p":{"x":"s"},"q":1})"));
  REQUIRE_FALSE(r.ok);
  CHECK(r.failure.instance_path == "/p/x");
  r = m.validate(parse_or_throw(R"({"p":{},"q":"s"})"));
  REQUIRE_FALSE(r.ok);
  CHECK(r.failure.instance_path == "/p");
  CHECK(r.failure.schema_path == "/$defs/pt/required");

  // propertyNames is a keyword of the object; its failure names the member.
  const JsonSchema n = schema_of(R"({"propertyNames":{"pattern":"^[a-z]+$"},"additionalProperties":{"type":"integer"}})");
  r = n.validate(parse_or_throw(R"({"a":"s","B":1})"));
  REQUIRE_FALSE(r.ok);
  CHECK(r.failure.instance_path == "/B");
  CHECK(r.failure.schema_path == "/propertyNames/pattern");
}

TEST_CASE("schema keyword boundaries", "[serial][schema]") {
  const JsonSchema s = schema_of(
      R"({"type":"array","minItems":2,"maxItems":3,"uniqueItems":true,"items":{"type":"number","minimum":0,"maximum":10}})");
  CHECK(valid(s, "[0,10]"));
  CHECK(valid(s, "[0,5,10]"));
  CHECK_FALSE(valid(s, "[0]"));
  CHECK_FALSE(valid(s, "[0,1,2,3]"));
  CHECK_FALSE(valid(s, "[1,2,1]"));  // equal items that are not neighbours
  CHECK_FALSE(valid(s, "[0,10.5]"));
  CHECK_FALSE(valid(s, "[-0.5,1]"));
  const JsonSchema c = schema_of(R"({"const":1})");
  CHECK(valid(c, "1.0"));
  CHECK_FALSE(valid(c, "2"));
  const JsonSchema ref = schema_of(R"({"$defs":{"s":{"type":"string"}},"$ref":"#/$defs/s","minLength":2})");
  CHECK(valid(ref, "\"ab\""));
  CHECK_FALSE(valid(ref, "\"a\""));  // a keyword beside $ref applies too
  // ADR-0123 pre-check: any U+0000 - U+001F fails a pattern, also one that would match without the check
  const JsonSchema p = schema_of(R"({"pattern":"[a-z]+"})");
  CHECK(p.validate(Value::string("1ab2")).ok);
  CHECK(p.validate(Value::string("ab\x7f")).ok);
  CHECK_FALSE(p.validate(Value::string("ab\x1f")).ok);
  CHECK_FALSE(p.validate(Value::string("ab\r")).ok);
  CHECK_FALSE(p.validate(Value::string("\tab")).ok);
  CHECK_FALSE(p.validate(Value::string(std::string("ab\0", 3))).ok);
  CHECK_FALSE(compiles(R"({"pattern":"[\\d]"})"));
  CHECK_FALSE(compiles(R"({"type":[]})"));
  CHECK_FALSE(compiles(R"({"$defs":{"a":{"$defs":{"b":true}}},"$ref":"#/$defs/a/$defs/b"})"));
}
