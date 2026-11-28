// SPDX-License-Identifier: MIT
// TV-GUI-011 (EQ-13-023 unit input), the float64 field rows of TV-GUI-010 and the int64 field of 13.2.2.
#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "gui/display/display_labels.hpp"
#include "gui/display/input_parse.hpp"
#include "gui/model/strings.hpp"

using namespace sim::gui::display;

namespace {

std::int64_t us(std::string_view text) {
  const IntInput r = parse_us_input(text);
  INFO("input \"" << std::string(text) << "\" error " << std::string(to_token(r.error)));
  REQUIRE(r.ok);
  return r.value;
}

InputError us_error(std::string_view text) {
  const IntInput r = parse_us_input(text);
  CHECK(!r.ok);
  return r.error;
}

std::uint64_t float_bits(std::string_view text) {
  const FloatInput r = parse_float_field(text);
  INFO("input \"" << std::string(text) << "\" error " << std::string(to_token(r.error)));
  REQUIRE(r.ok);
  return std::bit_cast<std::uint64_t>(r.value);
}

InputError float_error(std::string_view text) {
  const FloatInput r = parse_float_field(text);
  CHECK(!r.ok);
  return r.error;
}

}  // namespace

TEST_CASE("TV-GUI-011 unit input to int64 us (EQ-13-023)", "[gui_display][TV-GUI-011]") {
  CHECK(us("0.1 s") == 100000);
  CHECK(us("0.25 s") == 250000);
  CHECK(us("1.000001 s") == 1000001);
  CHECK(us("0.0000005 s") == 1);  // exact 0.5 -> away from zero
  CHECK(us("0.0000015 s") == 2);
  CHECK(us("0.0000025 s") == 3);
  CHECK(us("123.4567895 s") == 123456790);
  CHECK(us("16.6667 ms") == 16667);
  CHECK(us("0.0005 ms") == 1);
  CHECK(us("0.0015 ms") == 2);
  CHECK(us("0.0001245 s") == 125);  // the binary64 product rule gives 124
  CHECK(us("180 s") == 180000000);
  CHECK(us("1e-6 s") == 1);
  CHECK(us("-0.1 s") == -100000);
  CHECK(us("250000 us") == 250000);
  CHECK(us("250000") == 250000);
  CHECK(us_error("1.5 us") == InputError::INTEGER_ONLY);
  CHECK(us_error("1.5") == InputError::INTEGER_ONLY);
  CHECK(us_error("+3 ms") == InputError::SYNTAX);
  CHECK(us_error(" 1 s") == InputError::SYNTAX);
  CHECK(us_error(".5 s") == InputError::SYNTAX);
  CHECK(us_error("1e400 s") == InputError::OUT_OF_RANGE);
}

TEST_CASE("EQ-13-023 grammar details", "[gui_display]") {
  CHECK(us("250000us") == 250000);                 // zero spaces between number and unit
  CHECK(us("250000   us") == 250000);              // several spaces
  CHECK(us("7 \xC2\xB5s") == 7);                   // U+00B5 micro sign
  CHECK(us("7 \xCE\xBCs") == 7);                   // U+03BC Greek mu
  CHECK(us("-0.0000005 s") == -1);                 // half away from zero on the negative side
  CHECK(us("-0.0000004 s") == 0);
  CHECK(us("-0") == 0);
  CHECK(us("007 ms") == 7000);
  CHECK(us("1.5e3 ms") == 1500000);
  CHECK(us("1E+2 s") == 100000000);
  CHECK(us("2.5e-7 s") == 0);                      // 0.25 -> 0
  CHECK(us("1e-400 s") == 0);                      // exponent bounded before scaling
  CHECK(us("9223372036854.775807 s") == std::numeric_limits<std::int64_t>::max());
  CHECK(us("-9223372036854.775808 s") == std::numeric_limits<std::int64_t>::min());
  CHECK(us("9223372036854775807") == std::numeric_limits<std::int64_t>::max());
  CHECK(us("-9223372036854775808 us") == std::numeric_limits<std::int64_t>::min());
  CHECK(us_error("9223372036854.7758075 s") == InputError::OUT_OF_RANGE);  // rounds to 2^63
  CHECK(us_error("9223372036854775808") == InputError::OUT_OF_RANGE);
  CHECK(us_error("1e99999999999999999999 s") == InputError::OUT_OF_RANGE);
  CHECK(us_error("1 s ") == InputError::SYNTAX);    // trailing blank
  CHECK(us_error("250000 ") == InputError::SYNTAX);
  CHECK(us_error("1\ts") == InputError::SYNTAX);    // 13.4.5: only U+0020 separates
  CHECK(us_error("1 m s") == InputError::SYNTAX);
  CHECK(us_error("1 min") == InputError::SYNTAX);
  CHECK(us_error("1e3") == InputError::INTEGER_ONLY);
  CHECK(us_error("1. s") == InputError::SYNTAX);
  CHECK(us_error("1e s") == InputError::SYNTAX);
  CHECK(us_error("- 1 s") == InputError::SYNTAX);
  CHECK(us_error("") == InputError::EMPTY);
  CHECK(us_error("s") == InputError::SYNTAX);
}

TEST_CASE("TV-GUI-010 float64 field: accepted bits and rejects (13.2.2)", "[gui_display][TV-GUI-010]") {
  CHECK(float_bits("0.1") == 0x3FB999999999999Aull);
  CHECK(float_bits("9007199254740993") == 0x4340000000000000ull);
  CHECK(float_bits("2.2250738585072011e-308") == 0x000FFFFFFFFFFFFFull);
  CHECK(float_bits("1e23") == 0x44B52D02C7E14AF6ull);
  CHECK(float_bits("4e-324") == 0x0000000000000001ull);
  CHECK(float_error(" 0.1") == InputError::SYNTAX);
  CHECK(float_error("+0.1") == InputError::SYNTAX);
  CHECK(float_error("0.1x") == InputError::SYNTAX);
  CHECK(float_error("nan") != InputError::NONE);
  CHECK(float_error("inf") != InputError::NONE);
  CHECK(float_error("1e400") == InputError::TOO_LARGE);
  CHECK(float_error("-1e400") == InputError::TOO_LARGE);
  CHECK(float_error("1e-400") == InputError::TOO_SMALL);
}

TEST_CASE("13.2.2 float64 field details", "[gui_display]") {
  CHECK(float_bits("-0") == 0x8000000000000000ull);  // a zero decimal value is accepted
  CHECK(float_bits("0e-999") == 0);
  CHECK(float_bits(".5") == std::bit_cast<std::uint64_t>(0.5));  // from_chars general accepts it (MSVC)
  CHECK(float_bits("5.") == std::bit_cast<std::uint64_t>(5.0));
  CHECK(float_bits("-2.5E+3") == std::bit_cast<std::uint64_t>(-2500.0));
  CHECK(float_error("2e-324") == InputError::TOO_SMALL);  // below half the smallest subnormal
  CHECK(float_error("0.1 ") == InputError::SYNTAX);
  CHECK(float_error("1,5") == InputError::SYNTAX);
  CHECK(float_error("") == InputError::EMPTY);
  CHECK(float_error("NaN") != InputError::NONE);
  CHECK(float_error("infinity") != InputError::NONE);
  CHECK(float_field_text(0.1) == "0.1");
  CHECK(float_field_text(100.0) == "100.0");
  CHECK(float_field_text(1e5) == "1e+05");
}

TEST_CASE("13.2.2 int64 field", "[gui_display]") {
  auto ok = [](std::string_view t) {
    const IntInput r = parse_int_field(t);
    REQUIRE(r.ok);
    return r.value;
  };
  auto err = [](std::string_view t) {
    const IntInput r = parse_int_field(t);
    CHECK(!r.ok);
    return r.error;
  };
  CHECK(ok("0") == 0);
  CHECK(ok("-42") == -42);
  CHECK(ok("0042") == 42);
  CHECK(ok("9223372036854775807") == std::numeric_limits<std::int64_t>::max());
  CHECK(ok("-9223372036854775808") == std::numeric_limits<std::int64_t>::min());
  CHECK(err("9223372036854775808") == InputError::OUT_OF_RANGE);
  CHECK(err("-9223372036854775809") == InputError::OUT_OF_RANGE);
  CHECK(err("+1") == InputError::SYNTAX);
  CHECK(err(" 1") == InputError::SYNTAX);
  CHECK(err("1 ") == InputError::SYNTAX);
  CHECK(err("1.0") == InputError::INTEGER_ONLY);
  CHECK(err("1e3") == InputError::INTEGER_ONLY);
  CHECK(err("1 us") == InputError::SYNTAX);  // units only on _us keys (parse_us_input)
  CHECK(err("") == InputError::EMPTY);
  CHECK(us_field_seconds(250000) == "0.250000");
}

TEST_CASE("Input messages come from the string table", "[gui_display]") {
  const sim::gui::Strings en{};
  for (int i = 1; i <= static_cast<int>(InputError::NOT_FINITE); ++i) {
    const InputError e = static_cast<InputError>(i);
    const std::string_view key = input_error_key(e);
    INFO(std::string(key));
    CHECK(sim::gui::is_string_key(key));
    CHECK(input_error_text(en, e) != std::string(key));  // the key resolves (tr returns the key when it is unknown)
  }
  CHECK(input_error_text(en, InputError::NONE).empty());
  CHECK(us_input_converted(en, 250000) == "= 250000 \xC2\xB5s (0.250000 s)");
  CHECK(display_mark(en) == "GUI estimate");
  CHECK(ellipse_legend(en, 2.447746830680816) == "Uncertainty ellipse · scale 2.448");
}
