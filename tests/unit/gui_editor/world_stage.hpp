// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/world_stage.hpp: the stage-S3 port of the validation worker (app::IScenarioStage) over the
// scenario resolver of sim_world (world::scenario::ScenarioResolver with keep_grids). It is the adapter the product
// needs in sim_app; it lives with the tests until its file has an owner.
#pragma once

#include <filesystem>
#include <string>

#include "app/preview.hpp"
#include "core/config/schema.hpp"

namespace edtest {

class WorldScenarioStage final : public sim::app::IScenarioStage {
 public:
  WorldScenarioStage(const sim::core::config::Schema& schema, std::string version)
      : schema_(&schema), version_(std::move(version)) {}
  sim::app::ScenarioStageResult run(const sim::core::config::ResolvedConfig& c,
                                    const sim::core::config::ScenarioInput& input,
                                    const std::filesystem::path& deploy_root,
                                    const sim::core::config::FileSource& files, std::int64_t master_seed,
                                    std::uint32_t run_index, const std::atomic<bool>& cancel,
                                    sim::core::config::ValidationLog& log) const override;

 private:
  const sim::core::config::Schema* schema_;
  std::string version_;
};

}  // namespace edtest
