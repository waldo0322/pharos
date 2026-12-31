// SPDX-License-Identifier: MIT
// The failure channel of src/core/failure.hpp: status values of sim_base and the exception types of sim::geo,
// sim::rng and the record encoders, turned into the RunAbort / run.stop rows of CH02 2.4b.3; and the source column
// of errors.hpp (CH12 12.3.3).
#include "core/failure.hpp"  // first: the header must be self-contained

#include <array>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace sim;
using namespace sim::core;

namespace {

// Runs f, which must throw, and returns the stop row that run_one would record.
template <class F>
StopRecord stop_of_throw(F&& f, Time engine_now) {
  try {
    f();
  } catch (...) {
    return stop_of_current_exception(engine_now);
  }
  return StopRecord{"NOT_THROWN", 0, "", "", StopText()};
}

}  // namespace

TEST_CASE("require_ok turns every num::Status but Ok into RunAbort with its rule token", "[kernel][failure]") {
  CHECK_NOTHROW(require_ok(num::Status::Ok, "site", 5));
  struct Row {
    num::Status status;
    ErrorClass cls;
    std::string_view rule;
  };
  const Row rows[] = {
      {num::Status::NotPositiveDefinite, ErrorClass::NUM, "NUM_CHOL_PIVOT"},
      {num::Status::ZeroPivot, ErrorClass::NUM, "NUM_LU_PIVOT"},
      {num::Status::NoBracket, ErrorClass::NUM, "NUM_ETA_BRACKET"},
      {num::Status::NoConvergence, ErrorClass::NUM, "NUM_ETA_ITER"},
      {num::Status::TooManyTerms, ErrorClass::NUM, "NUM_SERIES_TERMS"},
      {num::Status::OutOfDomain, ErrorClass::NUM, "NUM_DOMAIN"},
      {num::Status::TimeOverflow, ErrorClass::RES, "TIME_OVERFLOW"},
  };
  for (const Row& r : rows) {
    INFO(r.rule);
    try {
      require_ok(r.status, "imm.update.cholesky", 1234, Source::TRACKER);
      FAIL("no RunAbort");
    } catch (const RunAbort& e) {
      CHECK(e.error().cls == r.cls);
      CHECK(e.error().t_us == 1234);
      CHECK(e.error().rule == r.rule);
      CHECK(e.error().message.view() == "imm.update.cholesky");
      CHECK(e.error().src == Source::TRACKER);
    }
  }
}

TEST_CASE("value_or_abort gives the value of an Ok result and ends the run otherwise", "[kernel][failure]") {
  CHECK(value_or_abort(num::Scalar{num::Status::Ok, 2.5}, "site", 0) == 2.5);
  try {
    (void)value_or_abort(num::Scalar{num::Status::NoConvergence, 0.0}, "threshold.eta", 77);
    FAIL("no RunAbort");
  } catch (const RunAbort& e) {
    CHECK(std::string_view(e.what()) == "NUM_ETA_ITER: threshold.eta");
    CHECK(e.error().t_us == 77);
    CHECK(e.error().src == Source::ENGINE);
  }
}

TEST_CASE("require_finite: E-NUM NONFINITE with the site name and the index of the first bad element",
          "[kernel][failure]") {
  const std::array<double, 4> good{0.0, -1.5, 1e300, 5e-324};
  CHECK_NOTHROW(require_finite(good, "finish_look", 10));
  CHECK_NOTHROW(require_finite({}, "empty", 10));
  const std::array<double, 4> bad{1.0, std::numeric_limits<double>::infinity(),
                                  std::numeric_limits<double>::quiet_NaN(), 2.0};
  try {
    require_finite(bad, "finish_look", 2000, Source::SENSOR);
    FAIL("no RunAbort");
  } catch (const RunAbort& e) {
    CHECK(e.error().cls == ErrorClass::NUM);
    CHECK(e.error().t_us == 2000);
    CHECK(e.error().rule == "NONFINITE");
    CHECK(e.error().message.view() == "finish_look 1");
    CHECK(e.error().src == Source::SENSOR);
  }
}

TEST_CASE("Catch table of CH02 Algorithm 2.3: one row per exception type", "[kernel][failure]") {
  SECTION("RunAbort keeps its class, time, rule, message and source") {
    const StopRecord r = stop_of_throw(
        [] { abort_run_from(Source::PLUGIN, ErrorClass::PLG, 1500000, "PLUGIN_ERROR", "plugin {}", 2); }, 1500000);
    CHECK(r.status == "ABORT_PLUGIN");
    CHECK(r.t_us == 1500000);
    CHECK(r.code == "E-PLG");
    CHECK(r.rule == "PLUGIN_ERROR");
    CHECK(r.message.view() == "PLUGIN_ERROR: plugin 2");
    CHECK(r.src == Source::PLUGIN);
  }
  SECTION("sim::geo::DomainError is E-NUM with its rule and the condition of the rule at the engine time") {
    struct Row {
      const char* thrown;
      std::string_view rule;
      std::string_view message;
    };
    const Row rows[] = {   // the conditions of CH04 4.4.5
        {geo::kRuleRMin, "GEO_R_MIN", "GEO_R_MIN: range must be at least 1 m and cannot be NaN"},
        {geo::kRuleZenith, "GEO_ZENITH",
         "GEO_ZENITH: horizontal distance must be at least one millionth of the range"},
        {geo::kRuleUvEdge, "GEO_UV_EDGE", "GEO_UV_EDGE: 1 - u^2 - v^2 must be at least 1e-12 and cannot be NaN"},
        {geo::kRuleEcefCore, "GEO_ECEF_CORE",
         "GEO_ECEF_CORE: position must be more than about 43 km from the Earth's center and cannot be NaN"},
        {geo::kRuleLlaHeight, "GEO_LLA_HEIGHT",
         "GEO_LLA_HEIGHT: height must be from -100000 m to 100000000 m and cannot be NaN"},
        {geo::kRuleBasisPole, "GEO_BASIS_POLE",
         "GEO_BASIS_POLE: sine of the angle between local vertical and Earth's axis must be at least 0.001 and cannot "
         "be NaN"},
        {geo::kRuleHorizonH, "GEO_HORIZON_H", "GEO_HORIZON_H: height must be at least 0 m and cannot be NaN"},
    };
    for (const Row& row : rows) {
      INFO(row.rule);
      const StopRecord r = stop_of_throw([&row] { throw geo::DomainError(row.thrown); }, 42);
      CHECK(r.status == "ABORT_NUMERIC");
      CHECK(r.t_us == 42);
      CHECK(r.code == "E-NUM");
      CHECK(r.rule == row.rule);
      CHECK(r.message.view() == row.message);
    }
  }
  SECTION("sim::rng::DomainError is E-NUM RNG_DOMAIN") {
    const StopRecord r = stop_of_throw([] { throw rng::DomainError("RNG_DOMAIN"); }, 7);
    CHECK(r.status == "ABORT_NUMERIC");
    CHECK(r.t_us == 7);
    CHECK(r.rule == "RNG_DOMAIN");
    CHECK(r.message.view() == "RNG_DOMAIN: arguments of a random draw must be inside its domain and cannot be NaN");
  }
  SECTION("a record encoder failure is E-NUM NONFINITE with the record name and value index") {
    const StopRecord r = stop_of_throw([] { throw records::EncodeError("track/UPDATE", 3); }, 1101000);
    CHECK(r.status == "ABORT_NUMERIC");
    CHECK(r.t_us == 1101000);
    CHECK(r.rule == "NONFINITE");
    CHECK(r.message.view() == "NONFINITE: track/UPDATE 3");
  }
  SECTION("std::bad_alloc is E-RES MEMORY") {
    const StopRecord r = stop_of_throw([] { throw std::bad_alloc(); }, 9);
    CHECK(r.status == "ABORT_RESOURCE");
    CHECK(r.t_us == 9);
    CHECK(r.rule == "MEMORY");
    CHECK(r.message.view() == "MEMORY");
  }
  SECTION("any other exception is E-RES INTERNAL") {
    const StopRecord r = stop_of_throw([] { throw std::runtime_error("x"); }, 9);
    CHECK(r.status == "ABORT_RESOURCE");
    CHECK(r.rule == "INTERNAL");
    const StopRecord q = stop_of_throw([] { throw 5; }, 9);
    CHECK(q.rule == "INTERNAL");
  }
}

TEST_CASE("A stop before the first instant has run.stop.t_us = -1 whatever the error carries", "[kernel][failure]") {
  // Plug-in init runs at time 0 with Engine::now() = -1 (CH03 3.3.2 step 6).
  const StopRecord a =
      stop_of_throw([] { abort_run(ErrorClass::PLG, 0, "PLUGIN_META", "plugin {}", 0); }, -1);
  CHECK(a.status == "ABORT_PLUGIN");
  CHECK(a.t_us == -1);
  const StopRecord b = stop_of_throw([] { throw geo::DomainError(geo::kRuleZenith); }, -1);
  CHECK(b.t_us == -1);
  const StopRecord c = stop_of_throw([] { throw std::bad_alloc(); }, -1);
  CHECK(c.t_us == -1);
}

TEST_CASE("run.stop.t_us is the engine time of the catch, not the time inside the error", "[kernel][failure]") {
  // A thrower without a clock (the record bus) stamps its error with the last row time it saw, here 123, while the
  // engine is processing the instant 150 000 (CH02 2.4b.3: t_us = the engine time when the error was detected).
  const StopRecord early = stop_of_throw([] { abort_run(ErrorClass::NUM, 123, "NONFINITE", "{} {}", "looks.csv", 4); },
                                         150000);
  CHECK(early.status == "ABORT_NUMERIC");
  CHECK(early.t_us == 150000);
  CHECK(early.rule == "NONFINITE");
  CHECK(early.message.view() == "NONFINITE: looks.csv 4");
  // An error whose time lies after the engine time gets the engine time as well.
  const StopRecord late = stop_of_throw([] { abort_run(ErrorClass::RES, 900000, "INTERNAL", "x"); }, 150000);
  CHECK(late.t_us == 150000);
  // Equal times, and the row before the first instant, are unchanged.
  const StopRecord same = stop_of_throw([] { abort_run(ErrorClass::RES, 150000, "STEP_LIMIT", "x"); }, 150000);
  CHECK(same.t_us == 150000);
  const StopRecord before = stop_of_throw([] { abort_run(ErrorClass::RES, 0, "QUEUE_LIMIT", "x"); }, -1);
  CHECK(before.t_us == -1);
  // run_error_of_current_exception itself keeps the error as thrown (the plug-in host rethrows it unchanged).
  try {
    abort_run(ErrorClass::NUM, 123, "NONFINITE", "y");
  } catch (...) {
    const std::optional<sim::core::RunError> e = run_error_of_current_exception(150000);
    REQUIRE(e.has_value());
    CHECK(e->t_us == 123);
  }
}

TEST_CASE("current_exception_text gives what() in printable ASCII with at most 120 characters", "[kernel][failure]") {
  const auto text = [](auto&& f) {
    try {
      f();
    } catch (...) {
      return std::string(current_exception_text().view());
    }
    return std::string("not thrown");
  };
  CHECK(text([] { throw std::runtime_error("k = 7 is above 5"); }) == "k = 7 is above 5");
  // One '?' per byte outside 0x20 to 0x7E: tab, new line, DEL and the two bytes of U+00E9.
  CHECK(text([] { throw std::runtime_error("a\tb\nc\x7F" "d\xC3\xA9 ~"); }) == "a?b?c?d?? ~");
  CHECK(text([] { throw std::runtime_error(std::string(120, 'x')); }) == std::string(120, 'x'));
  // A longer text ends with "..." within the 120 characters.
  CHECK(text([] { throw std::runtime_error(std::string(121, 'x')); }) == std::string(117, 'x') + "...");
  CHECK(text([] { throw std::runtime_error(std::string(116, 'x') + "\ty" + std::string(300, 'z')); }) ==
        std::string(116, 'x') + "?...");
  CHECK(text([] { throw std::runtime_error(""); }).empty());
  CHECK(text([] { throw 5; }).empty());   // a type without a text
}

#ifdef _WIN32
TEST_CASE("current_exception_text reads at most one byte past the 120 that it can keep", "[kernel][failure]") {
  struct AtBoundary final : std::exception {
    explicit AtBoundary(const char* text) : text_(text) {}
    const char* what() const noexcept override { return text_; }
    const char* text_;
  };
  SYSTEM_INFO info{};
  GetSystemInfo(&info);
  const std::size_t page = info.dwPageSize;
  const auto release = [](char* p) { VirtualFree(p, 0, MEM_RELEASE); };
  const std::unique_ptr<char, decltype(release)> pages(
      static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)), release);
  REQUIRE(pages);
  DWORD old = 0;
  REQUIRE(VirtualProtect(pages.get() + page, page, PAGE_NOACCESS, &old) != 0);
  const std::string given(121, 'x');  // the last byte shows that the text is longer than 120 characters
  char* text = pages.get() + page - given.size();
  given.copy(text, given.size());  // no terminator before the inaccessible page
  try {
    throw AtBoundary(text);
  } catch (...) {
    CHECK(current_exception_text().view() == std::string(117, 'x') + "...");
  }
}
#endif

TEST_CASE("A text or name in a message is cut at a character boundary and marked", "[kernel][failure]") {
  using sim::core::plugin_id;
  using sim::core::plugin_text;
  using sim::core::shortened;
  CHECK(shortened("abcdef", 6).view() == "abcdef");
  CHECK(shortened("abcdefg", 6).view() == "abc...");
  // U+00E9 takes bytes 2 and 3: a cut after byte 2 would leave half of it.
  CHECK(shortened("ab\xC3\xA9" "def", 6).view() == "ab...");
  CHECK(shortened("ab\xC3\xA9" "def", 7).view() == "ab\xC3\xA9" "def");
  CHECK(plugin_id(std::string(80, 'A')).view() == std::string(80, 'A'));
  CHECK(plugin_id(std::string(81, 'A')).view() == std::string(77, 'A') + "...");
  // The parts of a text count together: 60 + 1 + 59 bytes are the most that stay whole.
  CHECK(plugin_text({std::string(60, 'a'), ".", std::string(59, 'b')}).view() ==
        std::string(60, 'a') + "." + std::string(59, 'b'));
  CHECK(plugin_text({std::string(60, 'a'), ".", std::string(60, 'b')}).view() ==
        std::string(60, 'a') + "." + std::string(56, 'b') + "...");
}

TEST_CASE("run_error_of_current_exception leaves bad_alloc and unknown types to the caller", "[kernel][failure]") {
  const auto probe = [](auto&& f) {
    try {
      f();
    } catch (...) {
      return run_error_of_current_exception(100).has_value();
    }
    return false;
  };
  CHECK(probe([] { abort_run(ErrorClass::RES, 100, "INTERNAL", "x"); }));
  CHECK(probe([] { throw geo::DomainError(geo::kRuleUvEdge); }));
  CHECK(probe([] { throw rng::DomainError("RNG_DOMAIN"); }));
  CHECK(probe([] { throw records::EncodeError("meas/DET", 0); }));
  CHECK_FALSE(probe([] { throw std::bad_alloc(); }));
  CHECK_FALSE(probe([] { throw std::logic_error("x"); }));
}

TEST_CASE("Source tokens are the events.csv source column of CH12 12.3.3", "[kernel][errors]") {
  const std::string_view expected[] = {"ENGINE",   "TARGET_SIM", "SENSOR",     "TRACKER", "TRACK_MGMT",
                                       "HOST_JOB", "DISPATCHER", "SEARCH_MGR", "PLUGIN",  "EVALUATOR"};
  for (std::uint8_t i = 0; i < 10; ++i) CHECK(source_token(static_cast<Source>(i)) == expected[i]);
  // abort_run keeps the default source; the stop row of the 2.4b.3 table carries it.
  try {
    abort_run(ErrorClass::RES, 3, "QUEUE_LIMIT", "engine.event_queue_max = {}", 1024);
  } catch (const RunAbort& e) {
    CHECK(e.error().src == Source::ENGINE);
    CHECK(stop_of(e.error()).src == Source::ENGINE);
  }
  CHECK(stop_of_bad_alloc(0).src == Source::ENGINE);
  CHECK(stop_of_user(10, 2).src == Source::ENGINE);
}
