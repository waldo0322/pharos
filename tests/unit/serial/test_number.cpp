// SPDX-License-Identifier: MIT
// tests/unit/serial/test_number.cpp: number text of INF-SERIAL-v1 and JCS.
//   TV-LOG-001 (CH12 12.2.2), TV-SCN-002 (CH10 10.1.9), and the TST-LOG-007 random check of REQ-LOG-007.
#include <catch2/catch_test_macros.hpp>

#include <charconv>
#include <cmath>
#include <cstdint>
#include <ios>
#include <limits>
#include <string>

#include "core/rng/key.hpp"
#include "core/serial/number.hpp"
#include "pharos/rng.hpp"
#include "serial_test_util.hpp"

using sim::serial::format_jcs_number;
using sim::serial::format_toml_float;
using sim::serial::format_txt;
using serial_test::from_bits;

namespace {

struct Tv001Row {
  std::uint64_t bits;
  const char* csv;
  const char* toml;
  const char* jcs;
};

// CH12 12.2.2, TV-LOG-001 table, all 31 rows as printed.
constexpr Tv001Row kTvLog001[] = {
    {0x0000000000000000ull, "0", "0.0", "0"},
    {0x8000000000000000ull, "0", "0.0", "0"},
    {0x3fb999999999999aull, "0.1", "0.1", "0.1"},
    {0x4059000000000000ull, "100", "100.0", "100"},
    {0x3e7ad7f29abcaf48ull, "1e-07", "1e-07", "1e-7"},
    {0x4341c37937e08000ull, "1e+16", "1e+16", "10000000000000000"},
    {0x0000000000000001ull, "5e-324", "5e-324", "5e-324"},
    {0x7fefffffffffffffull, "1.7976931348623157e+308", "1.7976931348623157e+308", "1.7976931348623157e+308"},
    {0x40c3880000000000ull, "10000", "10000.0", "10000"},
    {0x40f86a0000000000ull, "1e+05", "1e+05", "100000"},
    {0x3f50624dd2f1a9fcull, "0.001", "0.001", "0.001"},
    {0x3f1a36e2eb1c432dull, "1e-04", "1e-04", "0.0001"},
    {0x40fe240c9fbe76c9ull, "123456.789", "123456.789", "123456.789"},
    {0xc004000000000000ull, "-2.5", "-2.5", "-2.5"},
    {0x4132d68700000000ull, "1234567", "1234567.0", "1234567"},
    {0x3eb92a737110e454ull, "1.5e-06", "1.5e-06", "0.0000015"},
    {0x402ba18a998fffa0ull, "13.815510557964274", "13.815510557964274", "13.815510557964274"},
    {0x4340000000000000ull, "9007199254740992", "9007199254740992.0", "9007199254740992"},
    {0x430c6bf526340000ull, "1e+15", "1e+15", "1000000000000000"},
    {0x3fd5555555555555ull, "0.3333333333333333", "0.3333333333333333", "0.3333333333333333"},
    {0x0010000000000000ull, "2.2250738585072014e-308", "2.2250738585072014e-308", "2.2250738585072014e-308"},
    {0x441ac53a7e04bcdaull, "123456789012345683968", "123456789012345683968.0", "123456789012345680000"},
    {0x43b0000000000010ull, "1152921504606851072", "1152921504606851072.0", "1152921504606851000"},
    {0x4480f0cf064dd592ull, "1e+22", "1e+22", "1e+22"},
    {0xbf201f31f46ed246ull, "-0.000123", "-0.000123", "-0.000123"},
    {0x3f91df46a2529d39ull, "0.017453292519943295", "0.017453292519943295", "0.017453292519943295"},
    {0x3fa999999999999aull, "0.05", "0.05", "0.05"},
    {0x41b1de784a000000ull, "299792458", "299792458.0", "299792458"},
    {0x410095cee147ae14ull, "135865.86", "135865.86", "135865.86"},
    {0x3f90624dd2f1a9fcull, "0.016", "0.016", "0.016"},
    {0x415854a640000000ull, "6378137", "6378137.0", "6378137"},
};

std::string raw_to_chars(double x) {
  char b[64];
  const auto r = std::to_chars(b, b + sizeof b, x);
  return std::string(b, r.ptr);
}

// EQ-12-001, right-hand boundary form, written from CH12 12.2.2 independently of format_txt: shortest digits D
// (l digits) and q, fix(x) when -3 <= q <= 4 (l = 1) or -(l+3) <= q <= 5 (l >= 2), else sci(x); fix(x) for q >= 0
// is the exact integer value of x.
std::string boundary_form(double x) {
  if (x == 0.0) return "0";
  const std::string sign = x < 0 ? "-" : "";
  char b[64];
  const auto r = std::to_chars(b, b + sizeof b, std::fabs(x), std::chars_format::scientific);
  std::string m(b, r.ptr);
  const auto epos = m.find('e');
  std::string digits;
  for (std::size_t i = 0; i < epos; ++i) {
    if (m[i] != '.') digits.push_back(m[i]);
  }
  const int e = std::stoi(m.substr(epos + 1));
  const int l = static_cast<int>(digits.size());
  const int q = e - (l - 1);
  const bool use_fix = l == 1 ? (-3 <= q && q <= 4) : (-(l + 3) <= q && q <= 5);
  if (use_fix) {
    if (q >= 0) {
      const auto rr = std::to_chars(b, b + sizeof b, std::fabs(x), std::chars_format::fixed, 0);
      return sign + std::string(b, rr.ptr);
    }
    if (-q < l) return sign + digits.substr(0, static_cast<std::size_t>(l + q)) + "." + digits.substr(static_cast<std::size_t>(l + q));
    return sign + "0." + std::string(static_cast<std::size_t>(-q - l), '0') + digits;
  }
  const int ex = q + l - 1;
  std::string s = sign + digits.substr(0, 1);
  if (l > 1) s += "." + digits.substr(1);
  s += ex < 0 ? "e-" : "e+";
  const std::string ed = std::to_string(ex < 0 ? -ex : ex);
  s += (ed.size() < 2 ? "0" : "") + ed;
  return s;
}

}  // namespace

TEST_CASE("TV-LOG-001: CSV and JSON text (EQ-12-001), TOML text (12.2.4), JCS text (12.7.3)", "[serial][TV-LOG-001][TST-LOG-007]") {
  for (const Tv001Row& row : kTvLog001) {
    const double x = from_bits(row.bits);
    INFO("bits " << std::hex << row.bits);
    const auto t = format_txt(x);
    REQUIRE(t.ok);
    CHECK(t.view() == row.csv);
    const auto tm = format_toml_float(x);
    REQUIRE(tm.ok);
    CHECK(tm.view() == row.toml);
    const auto j = format_jcs_number(x);
    REQUIRE(j.ok);
    CHECK(j.view() == row.jcs);
  }
}

TEST_CASE("TV-LOG-001: reading the text back gives the same binary64 (+0 for -0)", "[serial][TV-LOG-001]") {
  for (const Tv001Row& row : kTvLog001) {
    const double x = from_bits(row.bits);
    for (const char* s : {row.csv, row.toml, row.jcs}) {
      double y = 1.0;
      const std::string_view sv(s);
      const auto r = std::from_chars(sv.data(), sv.data() + sv.size(), y);
      REQUIRE(r.ec == std::errc{});
      CHECK(std::bit_cast<std::uint64_t>(y) == std::bit_cast<std::uint64_t>(x == 0.0 ? 0.0 : x));
    }
  }
}

TEST_CASE("number text refuses NaN and infinities (E-NUM is raised by the caller)", "[serial]") {
  for (const double x : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                         -std::numeric_limits<double>::infinity()}) {
    CHECK_FALSE(format_txt(x).ok);
    CHECK_FALSE(format_toml_float(x).ok);
    CHECK_FALSE(format_jcs_number(x).ok);
    std::string s = "keep";
    CHECK_FALSE(sim::serial::append_txt(s, x));
    CHECK(s == "keep");
  }
}

namespace {

struct Tv002Row {
  double x;
  const char* jcs;
  const char* to_chars;
  const char* toml;
};

volatile double g_g0 = 9.80665;  // 7 g0 must be the binary64 product, not a folded decimal constant

}  // namespace

TEST_CASE("TV-SCN-002: JCS number, to_chars shortest text and resolved TOML text (15 of 16 rows)",
          "[serial][TV-SCN-002][TST-SCN-006]") {
  const double seven_g0 = 7 * g_g0;
  const Tv002Row rows[] = {
      {0.1, "0.1", "0.1", "0.1"},
      {1e-7, "1e-7", "1e-07", "1e-07"},
      {1e-6, "0.000001", "1e-06", "1e-06"},
      {1e-4, "0.0001", "1e-04", "1e-04"},
      {2.5e-6, "0.0000025", "2.5e-06", "2.5e-06"},
      {4.0, "4", "4", "4.0"},
      {100.0, "100", "100", "100.0"},
      {-0.0, "0", "-0", "0.0"},
      {1e16, "10000000000000000", "1e+16", "1e+16"},
      {1e20, "100000000000000000000", "1e+20", "1e+20"},
      {1e21, "1e+21", "1e+21", "1e+21"},
      {seven_g0, "68.64654999999999", "68.64654999999999", "68.64654999999999"},
      {68.64655, "68.64655", "68.64655", "68.64655"},
      {5e-324, "5e-324", "5e-324", "5e-324"},
      {std::numeric_limits<double>::max(), "1.7976931348623157e+308", "1.7976931348623157e+308",
       "1.7976931348623157e+308"},
  };
  for (const Tv002Row& r : rows) {
    INFO("value " << raw_to_chars(r.x));
    CHECK(format_jcs_number(r.x).view() == r.jcs);
    CHECK(raw_to_chars(r.x) == r.to_chars);  // the "to_chars" column is std::to_chars itself (-0.0 stays "-0")
    CHECK(format_toml_float(r.x).view() == r.toml);
  }
  // Integers -> JSON strings (EQ-10-002), the line below the table.
  std::string s;
  sim::serial::append_int(s, 0);
  s += ' ';
  sim::serial::append_int(s, -3);
  s += ' ';
  sim::serial::append_int(s, INT64_MAX);
  CHECK(s == "0 -3 9223372036854775807");
}

TEST_CASE("TV-SCN-002 row 123456789012345680000: JCS column", "[serial][TV-SCN-002]") {
  CHECK(format_jcs_number(123456789012345680000.0).view() == "123456789012345680000");
}

// Spec defect: the value is the binary64 0x441ac53a7e04bcda, whose std::to_chars text is the
// exact integer 123456789012345683968 (CH12 12.2.2 and TV-LOG-001 row 441ac53a7e04bcda). The TV-SCN-002 "to_chars"
// and "TOML" cells print D*10^q instead. These checks keep the printed spec values and are expected to fail.
TEST_CASE("TV-SCN-002 row 123456789012345680000: to_chars and TOML columns as printed", "[serial][TV-SCN-002][!shouldfail]") {
  const double x = 123456789012345680000.0;
  CHECK(raw_to_chars(x) == "123456789012345680000");
  CHECK(format_toml_float(x).view() == "123456789012345680000.0");
}

TEST_CASE("TV-SCN-002 row 123456789012345680000: to_chars and TOML columns per EQ-12-001 and CH10 10.1.8",
          "[serial][TV-SCN-002]") {
  const double x = 123456789012345680000.0;
  CHECK(std::bit_cast<std::uint64_t>(x) == 0x441ac53a7e04bcdaull);
  CHECK(raw_to_chars(x) == "123456789012345683968");
  CHECK(format_toml_float(x).view() == "123456789012345683968.0");
}

TEST_CASE("RFC 8785 number examples quoted in CH10 10.1.9", "[serial]") {
  CHECK(format_jcs_number(1e21).view() == "1e+21");
  CHECK(format_jcs_number(1e-7).view() == "1e-7");
  CHECK(format_jcs_number(0.000001).view() == "0.000001");
  CHECK(format_jcs_number(295147905179352830000.0).view() == "295147905179352830000");
  CHECK(format_jcs_number(-1.5).view() == "-1.5");
  CHECK(format_jcs_number(-19.6133).view() == "-19.6133");
}

TEST_CASE("TST-LOG-007 (REQ-LOG-007): 10^6 random binary64 equal the EQ-12-001 boundary form", "[serial][TST-LOG-007]") {
  // CH12 REQ-LOG-007: raw next() outputs of the stream (M, r, purpose, entity, index) = (99, 0, 99 TEST, 0, 0) read as
  // binary64 bit patterns, NaN and +-inf skipped.
  // SPEC-GAP: "10^6 values" is read as 10^6 draws, of which the non-finite patterns are skipped.
  sim::rng::Stream s(sim::rng::derive_key(99, 0, sim::rng::Purpose::Test, 0, 0));
  std::size_t checked = 0;
  std::size_t mismatches = 0;
  std::string first_bad;
  for (int i = 0; i < 1000000; ++i) {
    const double x = from_bits(s.next());
    if (!std::isfinite(x)) continue;
    ++checked;
    const auto t = format_txt(x);
    const std::string want = boundary_form(x);
    if (!t.ok || t.view() != want) {
      if (mismatches++ == 0) first_bad = std::string(t.view()) + " vs " + want;
    }
    if ((i & 63) == 0) {  // round trip on a subset
      double y = 0.0;
      std::from_chars(t.buf, t.buf + t.len, y);
      if (std::bit_cast<std::uint64_t>(y) != std::bit_cast<std::uint64_t>(x == 0.0 ? 0.0 : x)) ++mismatches;
    }
  }
  INFO("first mismatch: " << first_bad);
  CHECK(checked > 999000);
  CHECK(mismatches == 0);
}

// Reference values (checked against an independent Python implementation of EQ-12-001 and of
// RFC 8785 sec. 3.2.2.3): the JCS exponent form with a mantissa of two digits, the bounds of its fixed forms, and
// the fix/sci choice of EQ-12-001 next to its boundary.
TEST_CASE("JCS and EQ-12-001 number text next to the form boundaries", "[serial]") {
  CHECK(format_jcs_number(1.5e22).view() == "1.5e+22");
  CHECK(format_jcs_number(1.2e-7).view() == "1.2e-7");
  CHECK(format_jcs_number(-2.5e-9).view() == "-2.5e-9");
  CHECK(format_jcs_number(999999999999999900000.0).view() == "999999999999999900000");  // n = 21
  CHECK(format_jcs_number(1.5e21).view() == "1.5e+21");                                  // n = 22
  CHECK(format_jcs_number(1234567890.125).view() == "1234567890.125");
  CHECK(format_jcs_number(0.000001234).view() == "0.000001234");                         // n = -5
  CHECK(format_jcs_number(0.0000001234).view() == "1.234e-7");                           // n = -6
  CHECK(format_txt(1.5e22).view() == "1.5e+22");
  CHECK(format_txt(123456.0).view() == "123456");     // l = 6, q = 0
  CHECK(format_txt(1234500.0).view() == "1234500");   // l = 5, q = 2
  CHECK(format_txt(1.5e6).view() == "1500000");       // l = 2, q = 5: fix (7 characters against 7)
  CHECK(format_txt(1.5e7).view() == "1.5e+07");       // l = 2, q = 6: sci
  CHECK(format_txt(0.00015).view() == "0.00015");     // l = 2, q = -5: fix
  CHECK(format_txt(0.000015).view() == "1.5e-05");    // l = 2, q = -6: sci
  CHECK(format_toml_float(1.5e6).view() == "1500000.0");
}
