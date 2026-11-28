// SPDX-License-Identifier: MIT
// sim_platform environment functions: the manifest strings env.cpu_model and env.os (CH12 12.7.1),
// peak_working_set_bytes (CH02 2.11.6), and the C run-time floating-point environment (CH02 2.10.6,
// CH03 3.7.2 EQ-03-022, REQ-EXE-021), including the [D] records of CH02 2.10.6.
#include <math.h>  // _get_FMA3_enable (x64 UCRT)

#include <cstdint>
#include <cstring>
#include <regex>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "app/platform/platform.hpp"

namespace sp = sim::platform;

namespace {

bool is_utf8_text_without_controls(const std::string& s) {
  for (unsigned char c : s) {
    if (c < 0x20 || c == 0x7F) return false;
  }
  return true;
}

}  // namespace

TEST_CASE("cpu_model is a trimmed processor name", "[platform][env]") {
  const std::string m = sp::cpu_model();
  INFO(m);
  REQUIRE_FALSE(m.empty());
  CHECK(m != "unknown");  // this machine reports a processor name
  CHECK(m.front() != ' ');
  CHECK(m.back() != ' ');
  CHECK(is_utf8_text_without_controls(m));
  CHECK(sp::cpu_model() == m);
}

TEST_CASE("os_string is the OS name and build number (CH12 12.7.1 example form)", "[platform][env]") {
  const std::string s = sp::os_string();
  INFO(s);
  std::smatch g;
  REQUIRE(std::regex_match(s, g, std::regex("^Windows ([0-9]+)\\.([0-9]+)\\.([0-9]+)$")));
  CHECK(std::stoi(g[1].str()) >= 10);  // RtlGetVersion: not the 6.2 that GetVersionExW reports without a manifest
  CHECK(std::stol(g[3].str()) > 0);
}

TEST_CASE("peak_working_set_bytes follows a touched allocation", "[platform][env]") {
  const std::uint64_t before = sp::peak_working_set_bytes();
  REQUIRE(before > 0);
  constexpr std::size_t kBytes = std::size_t{64} << 20;
  {
    std::vector<unsigned char> block(kBytes);
    std::memset(block.data(), 0x5A, block.size());  // touch every page
    const std::uint64_t during = sp::peak_working_set_bytes();
    CHECK(during >= before + kBytes / 2);
  }
  CHECK(sp::peak_working_set_bytes() >= before + kBytes / 2);  // a peak never falls
}

TEST_CASE("disable_fma3 returns 0 and switches the CRT FMA3 path off (CH02 2.10.6, REQ-EXE-021)",
          "[platform][fp]") {
  const int before = _get_FMA3_enable();
  INFO("_get_FMA3_enable() before = " << before);
  CHECK((before == 0 || before == 1));
  CHECK(sp::disable_fma3() == 0);
  CHECK(_get_FMA3_enable() == 0);
  CHECK(sp::disable_fma3() == 0);  // a second call keeps the state

  // [D] record of 2.10.6: 0.1 * 10 - 1 is 0 (the product is rounded first, no contraction).
  volatile double tenth = 0.1;
  const double r = tenth * 10.0 - 1.0;
  CHECK(r == 0.0);
}

TEST_CASE("MXCSR of the main thread and of a new std::thread is standard (EQ-03-022, [D] of 2.10.6)",
          "[platform][fp]") {
  CHECK((sp::read_mxcsr() & sp::kMxcsrControlMask) == sp::kMxcsrStandard);
  std::uint32_t other = 0;
  std::thread t([&other] { other = sp::read_mxcsr(); });
  t.join();
  CHECK((other & sp::kMxcsrControlMask) == sp::kMxcsrStandard);
  CHECK(sp::kMxcsrStandard == 0x1F80u);
  CHECK(sp::kMxcsrControlMask == 0xFFC0u);
}

TEST_CASE("restore_mxcsr: run-end restore and the S2_CALL restore of Algorithm 2.6", "[platform][fp]") {
  REQUIRE((sp::read_mxcsr() & sp::kMxcsrControlMask) == sp::kMxcsrStandard);

  // A plug-in static function returns with flush-to-zero and round-toward-zero set.
  const std::uint32_t x = sp::read_mxcsr();
  sp::restore_mxcsr(sp::kMxcsrStandard | 0x8000u | 0x6000u);
  const std::uint32_t changed = sp::read_mxcsr();
  CHECK((changed & sp::kMxcsrControlMask) == 0xFF80u);
  CHECK((changed & sp::kMxcsrControlMask) != (x & sp::kMxcsrControlMask));  // the S2_CALL comparison
  volatile double tiny = 1e-308;
  volatile double half = 0.5;
  CHECK(tiny * half == 0.0);  // FTZ: the subnormal product is flushed
  sp::restore_mxcsr(x);       // S2_CALL: back to the value read before the call
  CHECK((sp::read_mxcsr() & sp::kMxcsrControlMask) == (x & sp::kMxcsrControlMask));
  CHECK(tiny * half != 0.0);  // gradual underflow again

  // Status flags (MXCSR[0:5]) are not part of the comparison: an inexact division may set PE.
  volatile double one = 1.0;
  volatile double three = 3.0;
  volatile double q = one / three;
  (void)q;
  CHECK((sp::read_mxcsr() & sp::kMxcsrControlMask) == sp::kMxcsrStandard);

  // End of a run (Algorithm 2.3): 0x1F80 whatever the run left.
  sp::restore_mxcsr(0x9FC0u);
  sp::restore_mxcsr(sp::kMxcsrStandard);
  CHECK(sp::read_mxcsr() == sp::kMxcsrStandard);
}
