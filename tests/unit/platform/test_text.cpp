// SPDX-License-Identifier: MIT
// sim_platform text functions: utf16_to_utf8 (CH02 2.4.6, 2.5.3 wmain arguments) and utc_now_text
// (CH02 2.4.6, CH12 12.7.1 env.wall_start_utc / env.wall_end_utc, pattern of the 12.7.6 schema).
#include "app/platform/platform.hpp"  // first: the header must be self-contained

#include <chrono>
#include <cstdint>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "app/platform/utc_text.hpp"

namespace {

using sim::platform::utf16_to_utf8;

std::string from_hex(std::string_view hex) {
  std::string out;
  for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
    auto nib = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    out.push_back(static_cast<char>(nib(hex[i]) * 16 + nib(hex[i + 1])));
  }
  return out;
}

std::wstring units(std::initializer_list<unsigned> u) {
  std::wstring s;
  for (unsigned x : u) s.push_back(static_cast<wchar_t>(x));
  return s;
}

}  // namespace

TEST_CASE("utf16_to_utf8 well-formed input", "[platform][text]") {
  struct Row {
    std::wstring in;
    const char* utf8_hex;
  };
  // UTF-8 bytes from Python str.encode("utf-8"); the UTF-16 code units are given one by one.
  const std::vector<Row> rows = {
      {units({}), ""},
      {units({0x61, 0x62, 0x63}), "616263"},
      {units({0x7F}), "7f"},
      {units({0x80}), "c280"},
      {units({0x7FF}), "dfbf"},
      {units({0x800}), "e0a080"},
      {units({0xFFFD}), "efbfbd"},
      {units({0xFFFF}), "efbfbf"},
      {units({0xD800, 0xDC00}), "f0908080"},  // U+10000
      {units({0xD83D, 0xDE00}), "f09f9880"},  // U+1F600
      {units({0xDBFF, 0xDFFF}), "f48fbfbf"},  // U+10FFFF
      {units({0xB17C, 0xBB38}), "eb85bcebacb8"},
      {units({0xC2DC, 0xB098, 0xB9AC, 0xC624, 0x2E, 0x74, 0x6F, 0x6D, 0x6C}), "ec8b9ceb8298eba6acec98a42e746f6d6c"},
      {units({0x61, 0x00, 0x62}), "610062"},  // an embedded NUL is kept
  };
  for (const Row& r : rows) {
    INFO("utf8 " << r.utf8_hex);
    const auto out = utf16_to_utf8(std::wstring_view(r.in));
    REQUIRE(out.has_value());
    CHECK(*out == from_hex(r.utf8_hex));
  }
}

TEST_CASE("utf16_to_utf8 rejects unpaired surrogates", "[platform][text]") {
  const std::vector<std::wstring> bad = {
      units({0xD800}),                // high surrogate at the end
      units({0xDC00}),                // low surrogate alone
      units({0xDC00, 0xD800}),        // reversed pair
      units({0x61, 0xD83D, 0x62}),    // high surrogate followed by a non-surrogate
      units({0xD83D, 0xD83D, 0xDE00}),
  };
  for (const std::wstring& s : bad) CHECK_FALSE(utf16_to_utf8(std::wstring_view(s)).has_value());
}

TEST_CASE("utf16_to_utf8 argument vector (wmain, CH02 2.5.3)", "[platform][text]") {
  const std::wstring a0 = L"pharos.exe";
  const std::wstring a1 = L"--run";
  const std::wstring a2 = units({0xC2DC, 0xB098, 0xB9AC, 0xC624, 0x2E, 0x74, 0x6F, 0x6D, 0x6C});
  const std::wstring bad = units({0x61, 0xDC00});
  const wchar_t* ok_argv[] = {a0.c_str(), a1.c_str(), a2.c_str()};
  const auto v = utf16_to_utf8(3, ok_argv);
  REQUIRE(v.has_value());
  REQUIRE(v->size() == 3);
  CHECK((*v)[0] == "pharos.exe");
  CHECK((*v)[1] == "--run");
  CHECK((*v)[2] == from_hex("ec8b9ceb8298eba6acec98a42e746f6d6c"));

  const wchar_t* bad_argv[] = {a0.c_str(), bad.c_str()};
  CHECK_FALSE(utf16_to_utf8(2, bad_argv).has_value());

  const auto empty = utf16_to_utf8(0, ok_argv);
  REQUIRE(empty.has_value());
  CHECK(empty->empty());
}

TEST_CASE("UTC text form YYYY-MM-DDThh:mm:ssZ", "[platform][text][utc]") {
  using sim::platform::detail::utc_text;
  CHECK(utc_text(2026, 10, 23, 0, 0, 0) == "2026-10-23T00:00:00Z");  // CH12 12.7.7 TV-LOG-006 sample manifest
  CHECK(utc_text(2026, 10, 23, 0, 0, 2) == "2026-10-23T00:00:02Z");
  CHECK(utc_text(2026, 10, 23, 0, 0, 30) == "2026-10-23T00:00:30Z");  // CH12 TV-LOG-010 sample campaign manifest
  CHECK(utc_text(1601, 1, 1, 0, 0, 0) == "1601-01-01T00:00:00Z");     // earliest Win32 system time
  CHECK(utc_text(9999, 12, 31, 23, 59, 59) == "9999-12-31T23:59:59Z");
  CHECK(utc_text(2016, 12, 31, 23, 59, 60) == "2016-12-31T23:59:60Z");  // leap second as Windows reports it
  CHECK(utc_text(7, 2, 3, 4, 5, 6) == "0007-02-03T04:05:06Z");
}

TEST_CASE("utc_now_text matches the schema pattern and the system clock", "[platform][text][utc]") {
  using namespace std::chrono;
  // The pattern of env.wall_start_utc in the manifest schema (CH12 12.7.6).
  const std::regex pattern("^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z$");
  const sys_seconds before = floor<seconds>(system_clock::now());
  const std::string text = sim::platform::utc_now_text();
  const sys_seconds after = floor<seconds>(system_clock::now());
  INFO(text);
  REQUIRE(std::regex_match(text, pattern));

  auto field = [&](std::size_t pos, std::size_t len) { return std::stoi(text.substr(pos, len)); };
  const year_month_day ymd{year{field(0, 4)}, month{static_cast<unsigned>(field(5, 2))},
                           day{static_cast<unsigned>(field(8, 2))}};
  REQUIRE(ymd.ok());
  const sys_seconds t = sys_days{ymd} + hours{field(11, 2)} + minutes{field(14, 2)} + seconds{field(17, 2)};
  CHECK(t >= before - seconds{1});
  CHECK(t <= after + seconds{1});
}
