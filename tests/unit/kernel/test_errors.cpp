// SPDX-License-Identifier: MIT
// Error transport of CH02 2.4b: TV-ARC-003 (EQ-02-003), abort_run formatting and cutting, RunAbort, the run.stop table
// of 2.4b.3 and the TIME_OVERFLOW wrappers.
#include "core/errors.hpp"  // first: the header must be self-contained

#include <bit>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using sim::Time;
using sim::core::ErrorClass;
using sim::core::RunAbort;

TEST_CASE("TV-ARC-003 exit codes (EQ-02-003), 13 cases", "[kernel][errors][TV-ARC-003]") {
  struct Row {
    const char* mode;
    bool gui;
    bool internal_error;
    bool cmd_cfg;
    std::vector<std::string_view> statuses;
    bool user_interrupt;
    bool verify_failed;
    bool script_failed;  // "--gui-script, step timeout" row
    int expected;
  };
  const std::vector<Row> rows = {
      {"CLI", false, false, false, {"OK", "OK", "OK"}, false, false, false, 0},
      {"CLI", false, false, false, {"OK", "ABORT_NUMERIC", "OK"}, false, false, false, 3},
      {"CLI", false, false, false, {"REJECTED", "ABORT_IO"}, false, false, false, 2},
      {"CLI", false, false, true, {}, false, false, false, 2},
      {"CLI", false, true, false, {"ABORT_PLUGIN"}, false, false, false, 1},
      {"CLI", false, false, false, {"OK", "ABORT_RESOURCE"}, true, false, false, 5},
      {"CLI", false, false, false, {}, false, true, false, 4},
      {"CLI(resume, no run left)", false, false, false, {"OK", "OK", "OK", "OK"}, false, false, false, 0},
      {"GUI", true, false, false, {"ABORT_USER"}, false, false, false, 0},
      {"GUI(--gui-script, script syntax error)", true, false, true, {}, false, false, false, 2},
      {"CLI(resume, RESUME_MISMATCH)", false, false, true, {"OK", "OK", "OK", "OK"}, false, false, false, 2},
      {"CLI(hash mismatch before aggregation)", false, true, false, {"OK", "OK", "OK", "OK"}, false, false, false, 1},
      {"GUI(--gui-script, step timeout)", true, false, false, {"ABORT_USER"}, false, false, true, 4},
  };
  REQUIRE(rows.size() == 13);
  int n = 0;
  for (const Row& r : rows) {
    ++n;
    INFO("TV-ARC-003 row " << n << ": " << r.mode);
    sim::core::ExitFacts f;
    f.process_internal_error = r.internal_error;
    f.command_cfg_error = r.cmd_cfg;
    f.gui_script_failed = r.script_failed;
    f.gui_mode = r.gui;
    f.interrupted_with_unstarted_runs = r.user_interrupt;
    f.verify_failed = r.verify_failed;
    for (std::string_view s : r.statuses) {
      if (s == "REJECTED") f.any_rejected = true;
      if (s.starts_with("ABORT_")) f.any_abort = true;
    }
    CHECK(sim::core::exit_code(f) == r.expected);
  }
}

TEST_CASE("abort_run template filling (CH02 2.4b.3)", "[kernel][errors]") {
  using sim::core::format_message;
  CHECK(format_message("job {} at {} us: {}", 12, Time{1000000}, "late").view() == "job 12 at 1000000 us: late");
  CHECK(format_message("{}", std::numeric_limits<std::int64_t>::min()).view() == "-9223372036854775808");
  CHECK(format_message("{}", std::numeric_limits<std::uint64_t>::max()).view() == "18446744073709551615");
  CHECK(format_message("{}", std::uint8_t{200}).view() == "200");
  CHECK(format_message("{}", std::int8_t{-5}).view() == "-5");
  CHECK(format_message("class {}", ErrorClass::IO).view() == "class 4");
  CHECK(format_message("{} and {}", std::string("x"), std::string_view("y")).view() == "x and y");
  CHECK(format_message("no places", 1, 2).view() == "no places");
  CHECK(format_message("a {} b {}", 1).view() == "a 1 b {}");
  CHECK(format_message("{}{}", 1, 2).view() == "12");
  CHECK(format_message("").view().empty());
}

TEST_CASE("abort_run doubles use the INF-SERIAL-v1 notation (CH12 12.2.2, rows of TV-LOG-001)", "[kernel][errors]") {
  struct Row {
    std::uint64_t bits;
    const char* text;  // "CSV-JSON" column of TV-LOG-001
  };
  const Row rows[] = {
      {0x0000000000000000ull, "0"},
      {0x8000000000000000ull, "0"},
      {0x3fb999999999999aull, "0.1"},
      {0x4059000000000000ull, "100"},
      {0x3e7ad7f29abcaf48ull, "1e-07"},
      {0x4341c37937e08000ull, "1e+16"},
      {0x0000000000000001ull, "5e-324"},
      {0x7fefffffffffffffull, "1.7976931348623157e+308"},
      {0x40c3880000000000ull, "10000"},
      {0x40f86a0000000000ull, "1e+05"},
      {0x3f1a36e2eb1c432dull, "1e-04"},
      {0xc004000000000000ull, "-2.5"},
      {0x3eb92a737110e454ull, "1.5e-06"},
      {0x441ac53a7e04bcdaull, "123456789012345683968"},
      {0x43b0000000000010ull, "1152921504606851072"},
      {0x4480f0cf064dd592ull, "1e+22"},
      {0xbf201f31f46ed246ull, "-0.000123"},
      {0x3f91df46a2529d39ull, "0.017453292519943295"},
  };
  for (const Row& r : rows) {
    INFO("bits " << std::hex << r.bits);
    CHECK(sim::core::format_message("{}", std::bit_cast<double>(r.bits)).view() == r.text);
  }
}

TEST_CASE("The message is cut to 200 UTF-8 bytes at a character boundary", "[kernel][errors]") {
  using sim::core::format_message;
  const std::string a197(197, 'a');
  const std::string a198(198, 'a');
  const char* hangul2 = "\xEA\xB0\x80\xEB\x82\x98";  // two 3-byte characters
  // 197 + 3 = 200 fits; the second character is cut whole.
  auto m = format_message("{}{}", a197, hangul2);
  CHECK(m.size() == 200);
  CHECK(m.view() == a197 + "\xEA\xB0\x80");
  CHECK(m.cut());
  // 198 + 3 > 200: the character is dropped whole, 198 bytes remain.
  m = format_message("{}{}", a198, "\xEA\xB0\x80");
  CHECK(m.size() == 198);
  // 4-byte character across the limit.
  m = format_message("{}{}", std::string(198, 'b'), "\xF0\x9F\x98\x80");
  CHECK(m.size() == 198);
  // Once cut, later pieces are not appended (the text stays a prefix of the full message).
  m = format_message("{}{} tail {}", a198, "\xEA\xB0\x80", 7);
  CHECK(m.view() == a198);
  // Exactly 200 ASCII bytes are kept as they are.
  m = format_message(std::string(200, 'c'));
  CHECK(m.size() == 200);
  CHECK_FALSE(m.cut());
  m = format_message(std::string(201, 'c'));
  CHECK(m.size() == 200);
  CHECK(m.c_str()[200] == '\0');
}

TEST_CASE("RunAbort carries RunError; what() is run.stop.message", "[kernel][errors]") {
  try {
    sim::core::abort_run(ErrorClass::NUM, 1234, "NONFINITE", "{} element {}", "tracker.update", 3);
    FAIL("abort_run returned");
  } catch (const RunAbort& a) {
    CHECK(a.error().cls == ErrorClass::NUM);
    CHECK(a.error().t_us == 1234);
    CHECK(a.error().rule == "NONFINITE");
    CHECK(a.error().message.view() == "tracker.update element 3");
    CHECK(std::string(a.what()) == "NONFINITE: tracker.update element 3");
    const std::exception& base = a;
    CHECK(std::string(base.what()) == "NONFINITE: tracker.update element 3");
  }
  // A full 200-byte message still fits into what().
  try {
    sim::core::abort_run(ErrorClass::IO, -1, "MANIFEST_SCHEMA", "{}", std::string(250, 'x'));
  } catch (const RunAbort& a) {
    CHECK(a.error().message.size() == 200);
    CHECK(std::string(a.what()).size() == std::string("MANIFEST_SCHEMA: ").size() + 200);
  }
}

TEST_CASE("run.stop table of CH02 2.4b.3", "[kernel][errors]") {
  using sim::core::RunError;
  SECTION("RunAbort rows") {
    struct Row {
      ErrorClass cls;
      const char* status;
      const char* code;
    };
    const Row rows[] = {{ErrorClass::PLG, "ABORT_PLUGIN", "E-PLG"},
                        {ErrorClass::NUM, "ABORT_NUMERIC", "E-NUM"},
                        {ErrorClass::RES, "ABORT_RESOURCE", "E-RES"},
                        {ErrorClass::IO, "ABORT_IO", "E-IO"}};
    for (const Row& r : rows) {
      const RunError e{r.cls, 50000, "RULE_X", sim::core::MessageText("detail 7")};
      const sim::core::StopRecord s = sim::core::stop_of(e);
      INFO(r.status);
      CHECK(s.status == r.status);
      CHECK(s.code == r.code);
      CHECK(s.t_us == 50000);
      CHECK(s.rule == "RULE_X");
      CHECK(s.message.view() == "RULE_X: detail 7");
    }
  }
  SECTION("bad_alloc, other exceptions, RunAbort{CFG}") {
    auto m = sim::core::stop_of_bad_alloc(-1);
    CHECK(m.status == "ABORT_RESOURCE");
    CHECK(m.t_us == -1);
    CHECK(m.code == "E-RES");
    CHECK(m.rule == "MEMORY");
    CHECK(m.message.view() == "MEMORY");
    auto o = sim::core::stop_of_other_exception(77);
    CHECK(o.rule == "INTERNAL");
    CHECK(o.message.view() == "INTERNAL");
    CHECK(o.t_us == 77);
    auto c = sim::core::stop_of(RunError{ErrorClass::CFG, 5, "CFG_X", sim::core::MessageText("m")});
    CHECK(c.rule == "INTERNAL");
  }
  SECTION("MXCSR_END and STOP_USER") {
    auto x = sim::core::stop_of_mxcsr_end(2000000, 0x1F80u, 0x9FC0u);
    CHECK(x.status == "ABORT_RESOURCE");
    CHECK(x.t_us == 2000000);
    CHECK(x.code == "E-RES");
    CHECK(x.rule == "MXCSR_END");
    CHECK(x.message.view() == "MXCSR_END: start=0x1F80, end=0x9FC0");
    auto u = sim::core::stop_of_user(1011000, -1);
    CHECK(u.status == "ABORT_USER");
    CHECK(u.code.empty());  // JSON null
    CHECK(u.rule == "STOP_USER");
    CHECK(u.message.view() == "STOP_USER: step=-1");
  }
  CHECK(sim::core::status_token(ErrorClass::CFG) == "REJECTED");
  CHECK(sim::core::code_token(ErrorClass::CFG) == "E-CFG");
}

TEST_CASE("TIME_OVERFLOW wrappers (CH03 3.1.1, REQ-EXE-002 values)", "[kernel][errors]") {
  CHECK(sim::core::time_add_or_abort(1, 2, 0) == 3);
  CHECK(sim::core::time_add_or_abort(sim::kTimeEnd - 2, 1, 0) == sim::kTimeEnd - 1);
  try {
    (void)sim::core::time_add_or_abort(sim::kTimeEnd - 1, 1, 50000);  // the inject_time_add values of TST-EXE-002
    FAIL("no RunAbort");
  } catch (const RunAbort& a) {
    CHECK(a.error().cls == ErrorClass::RES);
    CHECK(a.error().rule == "TIME_OVERFLOW");
    CHECK(a.error().t_us == 50000);
    CHECK(std::string(a.what()) == "TIME_OVERFLOW: time_add(4611686018427387903, 1)");
  }
  CHECK(sim::core::time_mul_or_abort(6, 1000, 0) == 6000);
  CHECK_THROWS_AS(sim::core::time_mul_or_abort(Time{1} << 31, 1, 0), RunAbort);
  CHECK_THROWS_AS(sim::core::time_add_or_abort(-1, 1, 0), RunAbort);  // kNoTime is not a time
}
