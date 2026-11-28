// SPDX-License-Identifier: MIT
// tests/unit/serial/test_jcs.cpp: RFC 8785 canonical form. TV-LOG-002 (CH12 12.7.3).
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "serial_test_util.hpp"

using sim::serial::Value;
using serial_test::jcs_text;
using serial_test::parse_or_throw;
using serial_test::sha_hex;

namespace {

// CH12 12.7.3, TV-LOG-002 input object, as printed (JSON text, UTF-8).
constexpr std::string_view kTvLog002Input =
    "{\"run\": {\"master_seed\": \"20261023\", \"index\": \"7\"},\n"
    " \"radar\": {\"dwell_time_us\": \"1000\", \"pfa\": 1e-06, \"nci\": {\"angle_var\": \"INTEGRATED-SNR\"}},\n"
    " \"logging\": {\"level\": \"L1\", \"compress\": \"NONE\"},\n"
    " \"target\": [{\"rcs_mean_m2\": 1.0, \"cue_range_m\": 135000.0, \"name\": \"A\xc3\xa9\\\"x\"}],\n"
    " \"evaluation\": {\"lost\": {\"bw_source\": \"MODEL\"}, \"misassoc_count\": \"3\"},\n"
    " \"z_float_examples\": [1e21, 1e20, 1e-7, 0.000001, 100.0, -0.0, 5e-324, 0.1, 123456.789]}\n";

constexpr std::string_view kTvLog002Jcs =
    "{\"evaluation\":{\"lost\":{\"bw_source\":\"MODEL\"},\"misassoc_count\":\"3\"},\"logging\":{\"compress\":\"NONE\","
    "\"level\":\"L1\"},\"radar\":{\"dwell_time_us\":\"1000\",\"nci\":{\"angle_var\":\"INTEGRATED-SNR\"},"
    "\"pfa\":0.000001},\"run\":{\"index\":\"7\",\"master_seed\":\"20261023\"},\"target\":[{\"cue_range_m\":135000,"
    "\"name\":\"A\xc3\xa9\\\"x\",\"rcs_mean_m2\":1}],\"z_float_examples\":[1e+21,100000000000000000000,1e-7,0.000001,"
    "100,0,5e-324,0.1,123456.789]}";

std::string result_key_hash(Value v) {
  const std::string_view k_empty[] = {"logging.*"};  // the K-empty of this input (TV-LOG-002 table)
  sim::serial::prune_paths(v, k_empty);
  return sim::serial::jcs_sha256_hex(v);
}

}  // namespace

TEST_CASE("TV-LOG-002: JCS text, configuration hash, result-key hash", "[serial][TV-LOG-002]") {
  const Value in = parse_or_throw(kTvLog002Input);
  const std::string j = jcs_text(in);
  CHECK(j == kTvLog002Jcs);
  CHECK(j.size() == 396);
  CHECK(sha_hex(j) == "6dc0e38a435088f025a03b149b735ea6ac46ef17369a81f572353d35c39e00a7");
  CHECK(sim::serial::jcs_sha256_hex(in) == "6dc0e38a435088f025a03b149b735ea6ac46ef17369a81f572353d35c39e00a7");
  CHECK(result_key_hash(in) == "a28279c639da64a0be8b510382bc07bf644bf909ebacb098e57ca30d6b62c50e");

  // logging.level = L3: the full hash changes, h_res does not.
  Value l3 = in;
  l3.find("logging")->set("level", Value::string("L3"));
  CHECK(sim::serial::jcs_sha256_hex(l3) != "6dc0e38a435088f025a03b149b735ea6ac46ef17369a81f572353d35c39e00a7");
  CHECK(result_key_hash(l3) == "a28279c639da64a0be8b510382bc07bf644bf909ebacb098e57ca30d6b62c50e");
}

TEST_CASE("JCS member order is UTF-16 code unit order (RFC 8785 sec. 3.2.3)", "[serial][jcs]") {
  // The member names of the RFC 8785 sec. 3.2.3 sorting example: U+20AC, CR, U+FB33, "1", U+1F600, U+0080, U+00F6.
  Value o = Value::object();
  o.set("\xe2\x82\xac", Value::string("Euro Sign"));
  o.set("\r", Value::string("Carriage Return"));
  o.set("\xef\xac\xb3", Value::string("Hebrew Letter Dalet With Dagesh"));
  o.set("1", Value::string("One"));
  o.set("\xf0\x9f\x98\x80", Value::string("Emoji: Grinning Face"));
  o.set("\xc2\x80", Value::string("Control"));
  o.set("\xc3\xb6", Value::string("Latin Small Letter O With Diaeresis"));
  CHECK(jcs_text(o) ==
        "{\"\\r\":\"Carriage Return\",\"1\":\"One\",\"\xc2\x80\":\"Control\",\"\xc3\xb6\":\"Latin Small Letter O With "
        "Diaeresis\",\"\xe2\x82\xac\":\"Euro Sign\",\"\xf0\x9f\x98\x80\":\"Emoji: Grinning Face\",\"\xef\xac\xb3\":"
        "\"Hebrew Letter Dalet With Dagesh\"}");
  // UTF-8 byte order would put U+FB33 (EF AC B3) before U+1F600 (F0 9F 98 80); UTF-16 puts the surrogate D83D first.
  CHECK(sim::serial::utf16_less("\xf0\x9f\x98\x80", "\xef\xac\xb3"));
  CHECK_FALSE(sim::serial::utf16_less("\xef\xac\xb3", "\xf0\x9f\x98\x80"));
  CHECK(sim::serial::utf16_less("a", "ab"));
  CHECK_FALSE(sim::serial::utf16_less("ab", "ab"));
}

TEST_CASE("JCS refuses NaN, large integers and duplicate names, and writes -0 as 0", "[serial][jcs]") {
  std::string s;
  CHECK(sim::serial::write_jcs(Value::number(-0.0), s).ok());
  CHECK(s == "0");
  auto r = sim::serial::write_jcs(Value::array({Value::number(std::numeric_limits<double>::infinity())}), s);
  CHECK(r.error == sim::serial::WriteError::kNonFinite);
  CHECK(r.path == "/0");
  r = sim::serial::write_jcs(Value::integer(std::int64_t{1} << 60), s);
  CHECK(r.error == sim::serial::WriteError::kIntRange);
  Value dup = Value::object({sim::serial::Member{"a", Value::null()}, sim::serial::Member{"a", Value::null()}});
  CHECK(sim::serial::write_jcs(dup, s).error == sim::serial::WriteError::kDuplicateName);
  CHECK(sim::serial::jcs_sha256_hex(dup).empty());
  // The empty object (hash of REJECTED runs, CH12 12.7.5).
  CHECK(sim::serial::jcs_sha256_hex(Value::object()) == sha_hex("{}"));
}

TEST_CASE("JCS refuses broken UTF-8 in values and names and the integer -2^53, appending nothing", "[serial][jcs]") {
  using sim::serial::Member;
  using sim::serial::WriteError;
  std::string s = "keep";
  auto r = sim::serial::write_jcs(Value::object({Member{"a", Value::array({Value::string("\xc3")})}}), s);
  CHECK(r.error == WriteError::kInvalidUtf8);
  CHECK(r.path == "/a/0");
  r = sim::serial::write_jcs(Value::object({Member{"k\xff", Value::null()}}), s);
  CHECK(r.error == WriteError::kInvalidUtf8);
  r = sim::serial::write_jcs(Value::integer(-(std::int64_t{1} << 53)), s);
  CHECK(r.error == WriteError::kIntRange);
  CHECK(s == "keep");
  CHECK(jcs_text(Value::integer(-((std::int64_t{1} << 53) - 1))) == "-9007199254740991");
  CHECK(sim::serial::jcs_sha256_hex(Value::string("\xed\xa0\x80")).empty());
}

TEST_CASE("UTF-16 member order with supplementary characters, in JCS and in sort_members_deep", "[serial][jcs]") {
  // U+FB33, U+1F601, U+1F600, U+10000, U+E000, U+D7FF and U+1F600 "a" (same high surrogate D83D for the emoji).
  Value o = parse_or_throw(
      "{\"\xef\xac\xb3\":1,\"\xf0\x9f\x98\x81\":2,\"\xf0\x9f\x98\x80\":3,\"\xf0\x90\x80\x80\":4,"
      "\"\xee\x80\x80\":5,\"\xed\x9f\xbf\":6,\"\xf0\x9f\x98\x80\x61\":7}");
  // U+D7FF, U+10000, U+1F600, U+1F600 "a", U+1F601, U+E000, U+FB33
  CHECK(jcs_text(o) ==
        "{\"\xed\x9f\xbf\":6,\"\xf0\x90\x80\x80\":4,\"\xf0\x9f\x98\x80\":3,\"\xf0\x9f\x98\x80\x61\":7,"
        "\"\xf0\x9f\x98\x81\":2,\"\xee\x80\x80\":5,\"\xef\xac\xb3\":1}");
  sim::serial::sort_members_deep(o);
  std::string order;
  for (const sim::serial::Member& m : o.as_object()) order += std::to_string(m.value.as_int());
  CHECK(order == "6437251");
}

TEST_CASE("utf16_less is a strict weak order also on malformed UTF-8", "[serial][jcs]") {
  using sim::serial::utf16_less;
  const std::string a = "\xef\xac\xb3";      // U+FB33
  const std::string b = "\xf0\x9f\x98\x80";  // U+1F600
  const std::string c = "\xef\xff";          // not UTF-8
  const std::string d = "\x80";              // not UTF-8
  // Byte order for c and UTF-16 order for a, b would give a < c, c < b and b < a.
  CHECK_FALSE((utf16_less(a, c) && utf16_less(c, b) && utf16_less(b, a)));
  CHECK(utf16_less(b, a));
  CHECK(utf16_less(a, c));  // valid UTF-8 first
  CHECK(utf16_less(b, c));
  CHECK_FALSE(utf16_less(c, a));
  CHECK(utf16_less(d, c));  // two malformed strings: bytes
  CHECK_FALSE(utf16_less(c, c));
  // Transitivity and irreflexivity over every triple of a mixed set.
  const std::string all[] = {"", "a", "ab", a, b, "\xf0\x9f\x98\x80\x61", "\xee\x80\x80", c, d, "\xc3", "a\xff"};
  for (const std::string& x : all) {
    CHECK_FALSE(utf16_less(x, x));
    for (const std::string& y : all) {
      if (utf16_less(x, y)) CHECK_FALSE(utf16_less(y, x));
      for (const std::string& z : all) {
        if (utf16_less(x, y) && utf16_less(y, z)) CHECK(utf16_less(x, z));
      }
    }
  }
  // sort_members on names nobody has validated: a defined order, valid names first.
  sim::serial::Object members;
  for (const std::string& n : {c, b, d, a}) members.push_back(sim::serial::Member{n, Value::null()});
  sim::serial::sort_members(members);
  CHECK(members[0].name == b);
  CHECK(members[1].name == a);
  CHECK(members[2].name == d);
  CHECK(members[3].name == c);
}
