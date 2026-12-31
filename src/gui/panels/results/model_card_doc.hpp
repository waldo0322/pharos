// SPDX-License-Identifier: MIT
// The model card of a run (CH12 12.9.1, Algorithm 12.4) on the MODEL-CARD screen (CH13 13.2.14), headless: the
// Markdown of model_card.md read back into blocks (the title, the header lines, the note on the model table, the model
// table and the plug-in table) so that the screen draws the tables as tables. Only the forms Algorithm 12.4 writes are
// read: "#" headings, "- " lines, "|" table lines with the separator line, plain lines; cell escapes "\\" and "\|".
//
// "Make model card" of the RESULTS screen (13.2.12) is here too: the model card function of --model-card (sim_log
// make_run_card, CH12 12.9.1) applied to the folder's manifest, writing only the card files that are missing. An
// existing file is never replaced (CH12 W-REGISTRY: a card made by another executable must not change the run's card).
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sim::gui::results {

struct CardBlock {
  enum class Kind : std::uint8_t { HEADING, BULLET, TEXT, TABLE };
  Kind kind = Kind::TEXT;
  int level = 0;                                  // HEADING: number of '#'
  std::string text;                               // HEADING, BULLET (without "- "), TEXT
  std::vector<std::string> header;                // TABLE
  std::vector<std::vector<std::string>> rows;     // TABLE: each row has header.size() cells
};

// Blocks in file order; blank lines only separate.
std::vector<CardBlock> parse_model_card(std::string_view markdown);
// Cells of one "| a | b |" line: split at '|' not escaped, "\\" -> "\", "\|" -> "|", spaces trimmed.
std::vector<std::string> split_table_line(std::string_view line);

struct CardWrite {
  enum class Result : std::uint8_t { NOTHING_TO_DO, WRITTEN, FAILED };
  Result result = Result::NOTHING_TO_DO;
  std::vector<std::string> written;   // file names written (model_card.md, model_card.tex)
  std::string error;                  // FAILED: English reason (the card function's message, or the file)
  bool w_registry = false;            // the card carries the W-REGISTRY line (12.9.1)
};
// Makes the card of the run folder dir from its manifest.json and writes model_card.md and model_card.tex where they are
// missing. It holds the lock of the run or of its campaign (CH12 12.1.1) while it reads the manifest and writes.
// manifest_bytes: the manifest as the caller has read it, which tells the lock. registry_hash: H_reg of this executable.
CardWrite make_missing_model_card(const std::filesystem::path& dir, std::string_view manifest_bytes,
                                  std::string_view registry_hash, std::string_view requested = {});

}  // namespace sim::gui::results
