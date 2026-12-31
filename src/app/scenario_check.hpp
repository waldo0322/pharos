// SPDX-License-Identifier: MIT
// Stage S3 for input checks. Run execution handles failures through run_one.
#pragma once

#include <string>
#include <utility>

#include "core/failure.hpp"
#include "world/scenario/resolver.hpp"

namespace sim::app {

inline world::ResolvedScenario check_s3(const core::config::ResolvedConfig& c, std::int64_t master_seed,
                                        std::uint32_t run_index, world::scenario::ScenarioResolverOptions options,
                                        core::config::ValidationLog& log, const std::atomic<bool>* cancel = nullptr,
                                        const world::IScenarioResolver* resolver = nullptr) {
  namespace cfg = core::config;
  try {
    const world::scenario::ScenarioResolver standard(std::move(options));
    if (!resolver) resolver = &standard;
    return resolver->resolve(c, master_seed, run_index, log, cancel);
  } catch (...) {
    const auto stop = core::stop_of_current_exception(-1);
    cfg::Source source;
    source.rank = cfg::SourceRank::kScenario;
    source.where = c.files.empty() ? "<unsaved>" : c.files.front().rel_path;
    source.line = 1;
    source.column = 1;
    log.error(cfg::Stage::kS3, stop.rule, std::move(source), "-", "-",
              core::stop_finding_text("The scenario check stopped:", stop));
    log.sort();
    return {};
  }
}

}  // namespace sim::app
