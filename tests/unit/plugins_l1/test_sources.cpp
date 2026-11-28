// SPDX-License-Identifier: MIT
// The sources of the four plug-ins of this unit against what REQ-ALG-001 and REQ-ALG-002 forbid (the static part of
// TST-ALG-001 and TST-ALG-002, CH09 9.1.8): no truth or world header, no oracle_accel call, no random numbers outside
// ctx.rng, no wall clock, no thread, no unordered container, no file or environment access. Besides the C++ standard
// library, a plug-in includes the public plug-in header, its own header and sim_base headers only (CH02 2.1.3: the
// sim_plugins targets link sim_api and sim_base).
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

bool allowed_include(const std::string& inc) {
  // sim_base parts of src/core/ (CH02 2.1.3 table): time.hpp, constants.hpp, rng/, linalg/, num/, geo/, hash/sha256.
  for (const char* prefix : {"plugins/", "core/time.hpp", "core/constants.hpp", "core/rng/", "core/linalg/",
                             "core/num/", "core/geo/", "core/hash/sha256"})
    if (inc.rfind(prefix, 0) == 0) return true;
  return false;
}

}  // namespace

TEST_CASE("Plug-in sources: no truth, no oracle, no forbidden API (REQ-ALG-001, REQ-ALG-002)", "[sources]") {
  const std::filesystem::path root(PILOT_REPO_ROOT_U8);
  const char* const files[] = {"src/plugins/vkb/vkb.hpp", "src/plugins/vkb/vkb.cpp",   "src/plugins/wb/wb.hpp",
                               "src/plugins/wb/wb.cpp",   "src/plugins/tb/tb.hpp",     "src/plugins/tb/tb.cpp",
                               "src/plugins/mwmr/mwmr.hpp", "src/plugins/mwmr/mwmr.cpp"};
  const char* const banned[] = {"oracle_accel", "world/", "Truth", "<random>", "rand(", "std::thread", "unordered_",
                                "time(", "clock(", "chrono", "fopen", "fstream", "getenv", "thread_local"};
  for (const char* f : files) {
    INFO(f);
    std::ifstream in(root / f, std::ios::binary);
    REQUIRE(in.good());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (const char* b : banned) {
      INFO(b);
      CHECK(text.find(b) == std::string::npos);
    }
    std::size_t at = 0;
    while ((at = text.find("#include \"", at)) != std::string::npos) {
      const std::size_t end = text.find('"', at + 10);
      const std::string inc = text.substr(at + 10, end - at - 10);
      INFO(inc);
      CHECK(allowed_include(inc));
      at = end;
    }
    at = 0;
    while ((at = text.find("#include <", at)) != std::string::npos) {
      const std::size_t end = text.find('>', at + 10);
      const std::string inc = text.substr(at + 10, end - at - 10);
      INFO(inc);
      // The public plug-in header, or a standard library header (no directory part).
      CHECK((inc == "pharos/plugin_api.hpp" || inc.find('/') == std::string::npos));
      at = end;
    }
  }
}
