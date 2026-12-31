// SPDX-License-Identifier: MIT
// One run of the validation worker (CH13 Algorithm 13.3, worker line): CH10 Algorithm 10.1 with write_files = false on
// (bytes, path) or on the saved file, presets from disk (10.1.2 search roots of the path), M and rho of the run-control
// boxes, then BUILD_PREVIEW (Algorithm 13.7) when stage S3 ended without an E-CFG. Pure function of its inputs and the
// files it reads; runs on the worker thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "app/preview.hpp"
#include "core/config/messages.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "gui/editor/provenance.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui::editor {

struct ValidationContext {
  const cfg::Schema* schema = nullptr;
  const core::registry::Registry* registry = nullptr;
  cfg::RegistrationTable plugins;              // the build's plug-in registration table
  std::filesystem::path deploy_root;           // second preset root (CH10 10.1.2) and base of <rel_path>
  const app::IScenarioStage* scenario_stage = nullptr;  // S3; without it the validation ends after S2
  const cfg::FileSource* files = nullptr;      // nullptr: the disk
};

struct ValidationInput {
  std::uint64_t job = 0;                       // increasing number of the request
  std::uint64_t revision = 0;
  std::string bytes;                           // unsaved: the serialized scenario layer (13.3.3)
  std::filesystem::path path;                  // saved: the file; unsaved: the virtual path (13.3.4)
  bool saved = false;                          // validate the file on disk (Algorithm 13.3 "saved")
  std::optional<std::string> file_sha256;      // saved: H_file, which the bytes read must match
  std::optional<std::int64_t> master_seed;     // M of the seed box; nullopt: none (CFG_REQUIRED unless in the file)
  std::optional<std::string> policy_assignment;
  std::uint32_t run_index = 0;                 // rho of the run-index box
};

// A file the validation read or looked for: its SHA-256, or nullopt when it did not exist (a preset candidate that
// was absent). H_in of Algorithm 13.3 is this list; a candidate that appears later also counts as a change.
struct InputFileState {
  std::filesystem::path path;
  std::optional<std::string> sha256;
};

struct ValidationResult {
  ValidationInput input;                       // with bytes = the bytes validated (the file bytes when saved)
  bool cancelled = false;                      // superseded: nothing below is valid
  bool saved = false;                          // input.saved and the file read still had H_file
  bool valid = false;                          // no message of class E-CFG
  cfg::Stage last_stage = cfg::Stage::kS0;     // last stage that ran
  std::vector<cfg::Message> messages;          // sorted (CH10 10.5.1)
  std::optional<cfg::ResolvedConfig> config;   // C when S0 - S2 passed
  std::string scenario_hash;                   // H_scn when S3 passed
  std::vector<InputFileState> files;           // scenario file (when read) and every preset candidate
  std::vector<PresetLayer> presets;
  std::optional<Provenance> provenance;        // with config
  std::optional<GuiParams> gui;                // display values when valid
  std::map<std::int64_t, std::string> source_groups;
  std::optional<PreviewData> preview;          // Algorithm 13.7 when S3 passed
};

ValidationResult run_validation(const ValidationContext& ctx, ValidationInput in, const std::atomic<bool>& cancel);

// Conversion of the sim_app preview to the view-model form (13.2.1).
PreviewData to_preview_data(const app::Preview& p);

}  // namespace sim::gui::editor
