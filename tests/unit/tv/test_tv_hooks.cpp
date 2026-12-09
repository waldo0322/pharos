// SPDX-License-Identifier: MIT
// Catch2 front end of the test-vector pipeline in the test-hooks build (pu_tv_pipeline_th_tests, linked with
// pu_scenario_th, PHAROS_TEST_HOOKS; CH14 14.1.2): one test case per binding whose runner is Runner::kTestHooks, named
// by its TV ID and tagged [TV][<family>][hooks]. TV-SCN-009 compares the candidates that the generator of stage S3
// reports to the observer of this build (CH10 10.4.6, Algorithm 10.2) with the vector.
#include <cstddef>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <catch2/interfaces/catch_interfaces_test_invoker.hpp>

#include "bindings/bindings.hpp"
#include "tv/binding.hpp"
#include "tv_test_util.hpp"
#include "world/scenario/resolver.hpp"

namespace {

using sim::test::tv::Binding;
using sim::test::tv::Runner;

class TvInvoker final : public Catch::ITestInvoker {
 public:
  explicit TvInvoker(const Binding& b) : b_(b) {}
  void invoke() const override { tvt::run_binding(b_); }

 private:
  const Binding& b_;
};

// The bindings of the test-hooks build are those of the scenario and target units (bind_scn_world.cpp).
struct Registrar {
  Registrar() {
    for (const Binding& b : sim::test::tv::scn_world_bindings()) {
      if (b.runner != Runner::kTestHooks) continue;
      const std::string family(b.id.substr(3, b.id.find('-', 3) - 3));
      const std::string tags = "[TV][" + family + "][hooks]" + tvt::acceptance_tags(b.id);
      const Catch::AutoReg reg(Catch::Detail::make_unique<TvInvoker>(b), CATCH_INTERNAL_LINEINFO, Catch::StringRef(),
                               Catch::NameAndTags{Catch::StringRef(b.id.data(), b.id.size()), Catch::StringRef(tags)});
    }
  }
};
const Registrar kRegistrar;

template <class T>
concept HasCandidateObserver = requires(T o) { o.candidates; };

}  // namespace

TEST_CASE("the test-hooks build has the candidate observer and evaluates TV-SCN-009", "[TV][hooks]") {
  STATIC_REQUIRE(HasCandidateObserver<sim::world::scenario::ScenarioResolverOptions>);
  std::size_t hooks = 0;
  for (const Binding& b : sim::test::tv::scn_world_bindings()) {
    if (b.runner != Runner::kTestHooks) continue;
    INFO(b.id);
    ++hooks;
    CHECK(b.id == "TV-SCN-009");
    CHECK(b.eval != nullptr);
  }
  CHECK(hooks == 1);
}
