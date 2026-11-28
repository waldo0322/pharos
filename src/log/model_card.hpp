// SPDX-License-Identifier: MIT
// src/log/model_card.hpp (sim_log). The run model card of INF-MODELCARD-v1 (CH12 12.9.1, Algorithm 12.4): the header
// lines, the model table and the plug-in table of one run manifest, as Markdown (model_card.md, written at the run
// end) and as the two LaTeX longtables (model_card.tex, written by --model-card). The only input is the manifest
// text, parsed again, so the run end and --model-card share one code path (CH12 12.1.3 / Algorithm 12.1).
#pragma once

#include <stdexcept>
#include <string>
#include <string_view>

#include "core/serial/schema.hpp"
#include "log/log_sink.hpp"

namespace sim::log {

// The input is not a manifest the card can be made from (CH12 12.9 domain): E-CFG MODELCARD_INPUT, exit code 2
// (CH02 2.4b). The message is English and names the failing path or condition.
class ModelCardError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct RunCard {
  std::string md;            // model_card.md
  std::string tex;           // model_card.tex
  bool w_registry = false;   // the W-REGISTRY line is in the card; the caller also writes it to stderr (12.9.1)
};

// Algorithm 12.4 for one run manifest. executable_registry_hash: H_reg of the executable that makes the card; the
// W-REGISTRY line is added when it differs from registry.hash. schema: when given, the manifest is checked against
// it first. Throws ModelCardError for an unreadable or schema-invalid manifest and for a REJECTED run (CH12 12.9).
RunCard make_run_card(std::string_view manifest_bytes, std::string_view executable_registry_hash,
                      const serial::JsonSchema* schema = nullptr);

// The ModelCardWriter of LogSink: model_card.md of the run end, made by the same executable (no W-REGISTRY line
// when the registry hash matches, CH12 12.9.1).
ModelCardWriter make_model_card_writer(std::string executable_registry_hash);

}  // namespace sim::log
