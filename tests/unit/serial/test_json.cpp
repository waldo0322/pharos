// SPDX-License-Identifier: MIT
// tests/unit/serial/test_json.cpp: JSON reader and writer rules of CH12 12.2.3 (no test vector of its own; the
// manifest vectors TV-LOG-006 and TV-LOG-010 are in test_manifest.cpp).
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "serial_test_util.hpp"

using sim::serial::Array;
using sim::serial::Kind;
using sim::serial::Member;
using sim::serial::Object;
using sim::serial::Value;
using sim::serial::WriteError;
using sim::serial::parse_json;
using sim::serial::write_json;

namespace {

std::string pretty(const Value& v) {
  std::string s;
  const auto r = write_json(v, s);
  REQUIRE(r.ok());
  return s;
}

}  // namespace

TEST_CASE("JSON writer layout of CH12 12.2.3", "[serial][json]") {
  Value o = Value::object();
  o.set("b", Value::integer(-3));
  o.set("a", Value::array({Value::number(0.5), Value::boolean(true), Value::null()}));
  o.set("e", Value::object());
  o.set("f", Value::array());
  o.set("g", Value::object({Member{"x", Value::number(100.0)}}));
  // members in insertion order, two-space indent, ": ", one member or element per line, {} and [], final LF
  CHECK(pretty(o) ==
        "{\n"
        "  \"b\": -3,\n"
        "  \"a\": [\n"
        "    0.5,\n"
        "    true,\n"
        "    null\n"
        "  ],\n"
        "  \"e\": {},\n"
        "  \"f\": [],\n"
        "  \"g\": {\n"
        "    \"x\": 100\n"
        "  }\n"
        "}\n");
  CHECK(pretty(Value::string("x")) == "\"x\"\n");
}

TEST_CASE("JSON strings use the RFC 8785 sec. 3.2.2.2 escapes", "[serial][json]") {
  const std::string in = std::string("q\"b\\") + '\b' + '\t' + '\n' + '\f' + '\r' + std::string(1, '\0') + '\x1f' +
                         "/\x7f" + "\xc3\xa9\xed\x95\xad";  // '/' and U+007F verbatim, then e-acute and a Hangul syllable
  CHECK(pretty(Value::string(in)) == "\"q\\\"b\\\\\\b\\t\\n\\f\\r\\u0000\\u001f/\x7f\xc3\xa9\xed\x95\xad\"\n");
}

TEST_CASE("JSON writer refuses non-finite reals, integers of 2^53 and more, and broken UTF-8", "[serial][json]") {
  std::string s = "keep";
  Value o = Value::object({Member{"a", Value::array({Value::number(1.0), Value::number(std::numeric_limits<double>::quiet_NaN())})}});
  auto r = write_json(o, s);
  CHECK(r.error == WriteError::kNonFinite);
  CHECK(r.path == "/a/1");
  CHECK(s == "keep");

  CHECK(write_json(Value::integer((std::int64_t{1} << 53) - 1), s).ok());
  r = write_json(Value::integer(std::int64_t{1} << 53), s);
  CHECK(r.error == WriteError::kIntRange);
  r = write_json(Value::integer(-(std::int64_t{1} << 53)), s);
  CHECK(r.error == WriteError::kIntRange);

  r = write_json(Value::object({Member{"k~/", Value::string("\xc3")}}), s);
  CHECK(r.error == WriteError::kInvalidUtf8);
  CHECK(r.path == "/k~0~1");

  r = write_json(Value::object({Member{"k", Value::null()}, Member{"k", Value::null()}}), s);
  CHECK(r.error == WriteError::kDuplicateName);
}

TEST_CASE("JSON writer writes -0.0 as 0 and reals by EQ-12-001", "[serial][json]") {
  CHECK(pretty(Value::array({Value::number(-0.0), Value::number(1e-7), Value::number(1e16), Value::number(1e5)})) ==
        "[\n  0,\n  1e-07,\n  1e+16,\n  1e+05\n]\n");
}

TEST_CASE("JSON reader: values, integers and reals kept apart", "[serial][json]") {
  const Value v = serial_test::parse_or_throw(
      " {\"i\": 7, \"neg\": -0, \"f\": 7.0, \"e\": 1e2, \"big\": 9007199254740992, \"s\": \"a\\u00e9\\ud83d\\ude00\","
      " \"t\": true, \"n\": null, \"arr\": [ ], \"obj\": { } }\r\n");
  REQUIRE(v.is_object());
  CHECK(v.find("i")->kind() == Kind::kInt);
  CHECK(v.find("i")->as_int() == 7);
  CHECK(v.find("neg")->kind() == Kind::kInt);
  CHECK(v.find("f")->kind() == Kind::kFloat);
  CHECK(v.find("e")->kind() == Kind::kFloat);
  CHECK(v.find("e")->as_float() == 100.0);
  CHECK(v.find("big")->kind() == Kind::kFloat);  // |v| >= 2^53: read as binary64
  CHECK(v.find("s")->as_string() == "a\xc3\xa9\xf0\x9f\x98\x80");
  CHECK(v.find("t")->as_bool());
  CHECK(v.find("n")->is_null());
  CHECK(v.find("arr")->as_array().empty());
  CHECK(v.find("obj")->as_object().empty());
  CHECK(v.as_object()[0].name == "i");  // member order is kept
  CHECK(v.as_object()[9].name == "obj");
}

TEST_CASE("JSON reader refuses what is not I-JSON or not RFC 8259", "[serial][json]") {
  const char* bad[] = {
      "",            "{",          "{\"a\":1,}",      "[1,]",       "01",          "1.",         ".5",
      "+1",          "1e",         "\"\\x\"",         "\"\x01\"",   "\"\\ud800\"", "\"\\udc00\"", "{\"a\":1,\"a\":2}",
      "\"\xc3\"",    "\"\xed\xa0\x80\"",             "1e400",      "nul",         "[1] 2",      "\xef\xbb\xbf{}",
      "NaN",         "-",          "{\"a\" 1}",       "[1 2]",
  };
  for (const char* t : bad) {
    INFO("input: " << t);
    CHECK_FALSE(parse_json(t).ok);
  }
  const auto r = parse_json("{\n  \"a\": tru\n}");
  REQUIRE_FALSE(r.ok);
  CHECK(r.error.line == 2);
  CHECK(r.error.column == 8);
}

TEST_CASE("JSON reader nesting limit: kJsonMaxDepth containers, whatever the innermost one holds", "[serial][json]") {
  constexpr std::size_t kMax = sim::serial::kJsonMaxDepth;
  const auto nested = [](std::size_t n, std::string_view inner) {
    return std::string(n, '[') + std::string(inner) + std::string(n, ']');
  };
  CHECK(parse_json(nested(kMax, "")).ok);
  CHECK(parse_json(nested(kMax, "1")).ok);
  CHECK(parse_json(nested(kMax - 1, "{\"a\":1}")).ok);
  CHECK(parse_json(nested(kMax - 1, "{\"a\":\"x\"}")).ok);
  CHECK_FALSE(parse_json(nested(kMax + 1, "")).ok);
  CHECK_FALSE(parse_json(nested(kMax + 1, "1")).ok);
  CHECK_FALSE(parse_json(nested(kMax, "{\"a\":1}")).ok);
  CHECK(parse_json(nested(kMax + 1, "")).error.message == "nesting too deep");
}

// Reference cases: escapes and UTF-8 forms the vector tests do not reach.
TEST_CASE("JSON reader escapes, UTF-8 forms and number edges", "[serial][json]") {
  using serial_test::parse_or_throw;
  CHECK(parse_or_throw("\"\\uD83D\\uDE00\\u00E9\\u00e9\"").as_string() == "\xf0\x9f\x98\x80\xc3\xa9\xc3\xa9");  // upper-case hex
  CHECK(parse_or_throw("\"\\/\\b\\f\\n\\r\\t\"").as_string() == "/\b\f\n\r\t");
  CHECK(parse_or_throw("\"\\u20ac\\ud55c\\uffff\"").as_string() == "\xe2\x82\xac\xed\x95\x9c\xef\xbf\xbf");  // 3-byte forms
  CHECK(parse_or_throw("[1E5]").as_array()[0].as_float() == 100000.0);
  for (const char* bad : {"\"\\ud83d\\u0041\"", "\"\\ud83dx\"", "\"\x1f\"", "\"\xc0\x80\"", "\"\xe0\x80\x80\"",
                          "\"\xf4\x90\x80\x80\"", "\"\xf8\x88\x80\x80\x80\"", "\"\xe2\x82\"", "\"\x80\"", "2e-324",
                          "[1]x", "\x0b[1]", "\"\xc3\xff\"", "\"\xe2\x82\xc0\"", "\"\xc3"}) {
    INFO(bad);
    CHECK_FALSE(parse_json(bad).ok);
  }
  CHECK(parse_json("\"\x7f\"").ok);              // U+007F is not a control character of RFC 8259
  CHECK(parse_json("\"\xf4\x8f\xbf\xbf\"").ok);  // U+10FFFF
  CHECK(parse_json("-9007199254740991").value.is_int());
  CHECK(parse_json("-9007199254740992").value.is_float());
  CHECK(parse_json("5e-324").ok);
  CHECK(parse_json("3e-324").value.as_float() == 5e-324);
  CHECK(parse_json("9007199254740993").value.as_float() == 9007199254740992.0);
  CHECK(parse_json("1e400").error.message == "number outside the binary64 range");
  CHECK(parse_json("1e-400").error.message == "number outside the binary64 range");
}

TEST_CASE("JSON equality and number comparison follow JSON Schema", "[serial][json]") {
  using sim::serial::compare_numbers;
  using sim::serial::json_equal;
  CHECK(json_equal(Value::integer(1), Value::number(1.0)));
  CHECK_FALSE(json_equal(Value::integer(1), Value::boolean(true)));
  CHECK(json_equal(serial_test::parse_or_throw("{\"a\":1,\"b\":[1,2]}"), serial_test::parse_or_throw("{\"b\":[1.0,2],\"a\":1}")));
  CHECK_FALSE(json_equal(serial_test::parse_or_throw("[1,2]"), serial_test::parse_or_throw("[2,1]")));
  CHECK(compare_numbers(Value::integer(INT64_MAX), Value::number(0x1p63)) < 0);
  CHECK(compare_numbers(Value::integer((std::int64_t{1} << 53) + 1), Value::number(0x1p53)) > 0);
  CHECK(compare_numbers(Value::number(2.5), Value::integer(2)) > 0);
  CHECK(compare_numbers(Value::integer(-3), Value::number(-2.5)) < 0);
  CHECK(compare_numbers(Value::integer(4294967295), Value::number(4294967295.0)) == 0);
}

TEST_CASE("sort_members_deep orders data-named members by UTF-16 code units", "[serial][json]") {
  Value v = serial_test::parse_or_throw("{\"b\":{\"z\":1,\"y\":2},\"a\":[{\"d\":1,\"c\":2}]}");
  sim::serial::sort_members_deep(v);
  CHECK(pretty(v) == "{\n  \"a\": [\n    {\n      \"c\": 2,\n      \"d\": 1\n    }\n  ],\n  \"b\": {\n    \"y\": 2,\n    \"z\": 1\n  }\n}\n");
}

TEST_CASE("prune_paths: leaves, '.*' subtrees, arrays, objects that became empty", "[serial][json]") {
  Value v = serial_test::parse_or_throw(
      "{\"run\":{\"master_seed\":\"1\",\"index\":\"2\"},\"logging\":{\"level\":\"L1\",\"x\":{\"y\":1}},"
      "\"keep\":{},\"target\":[{\"name\":\"t1\",\"label\":\"a\"},{\"label\":\"b\"}],\"m\":{\"a\":1,\"b\":2}}");
  const std::string_view patterns[] = {"run.master_seed", "run.index", "logging.*", "target.label", "m.b"};
  sim::serial::prune_paths(v, patterns);
  CHECK(serial_test::jcs_text(v) == "{\"keep\":{},\"m\":{\"a\":1},\"target\":[{\"name\":\"t1\"},{}]}");
}

TEST_CASE("prune_paths: sibling names, three-level paths, tables inside array elements", "[serial][json]") {
  Value v = serial_test::parse_or_throw(
      R"({"logging":{"level":"L1"},"loggingx":{"a":1},"a":{"b":{"c":1,"d":2}},"t":[{"b":{"c":1}},{"b":{}}]})");
  const std::string_view k[] = {"logging.*", "a.b.c", "t.b.c"};
  sim::serial::prune_paths(v, k);
  CHECK(serial_test::jcs_text(v) == R"({"a":{"b":{"d":2}},"loggingx":{"a":1},"t":[{},{"b":{}}]})");
  // The prune rules of CH12 12.7.3 that no vector pins: an element table emptied by the
  // prune stays as {}, and a member name holding a dot matches the same dotted path as the nested member.
  Value e = serial_test::parse_or_throw(R"({"t":[{"label":"x"}],"a.b":1,"a":{"b":2},"c":3})");
  const std::string_view k2[] = {"t.label", "a.b"};
  sim::serial::prune_paths(e, k2);
  CHECK(serial_test::jcs_text(e) == R"({"c":3,"t":[{}]})");
}

TEST_CASE("number comparison and equality corners", "[serial][json]") {
  using sim::serial::compare_numbers;
  using sim::serial::json_equal;
  using serial_test::parse_or_throw;
  CHECK(compare_numbers(Value::integer(-2), Value::number(-2.5)) > 0);
  CHECK(compare_numbers(Value::number(-2.5), Value::integer(-2)) < 0);
  CHECK(compare_numbers(Value::integer(std::numeric_limits<std::int64_t>::min()), Value::number(-0x1p64)) > 0);
  CHECK(compare_numbers(Value::number(-0x1p64), Value::integer(std::numeric_limits<std::int64_t>::min())) < 0);
  CHECK_FALSE(json_equal(parse_or_throw(R"({"a":1})"), parse_or_throw(R"({"a":1,"b":2})")));
  CHECK_FALSE(json_equal(parse_or_throw(R"({"a":1,"b":2})"), parse_or_throw(R"({"a":1})")));
  // NaN is no JSON number; a comparison with it is defined and never equal.
  const double nan = std::numeric_limits<double>::quiet_NaN();
  CHECK(compare_numbers(Value::integer(1), Value::number(nan)) != 0);
  CHECK(compare_numbers(Value::number(nan), Value::integer(1)) != 0);
  CHECK(compare_numbers(Value::number(nan), Value::number(nan)) != 0);
  CHECK_FALSE(json_equal(Value::number(nan), Value::number(1.0)));
  std::string ptr;
  sim::serial::append_pointer_token(ptr, "a~b/c");
  CHECK(ptr == "a~0b~1c");
}
