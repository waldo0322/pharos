// SPDX-License-Identifier: MIT
// Reading run-folder files for replay (CH12 12.11.4, CH13 13.2.15): a UTF-8 folder name to a path, whole-file reads
// (the file is closed at once, so an overwrite can rename the folder while replay is open, CH13 13.3a.2), SHA-256
// hex text and the DONE file of CH12 12.1.3, which REPLAY, COMPARE and RESULTS read with the same rule.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "log/run_folder.hpp"

namespace sim::gui::replay {

// A UTF-8 path name as a path, without the ANSI code page (the tree and run folders may hold non-ASCII names).
std::filesystem::path path_from_utf8(std::string_view utf8);
std::string path_to_utf8(const std::filesystem::path& p);

// The bytes of a file, or nothing when it does not exist or cannot be read.
std::optional<std::string> read_whole_file(const std::filesystem::path& p);

// Lower-case hex SHA-256 of bytes.
std::string sha256_hex(std::string_view bytes);

// The DONE file of CH12 12.1.3, read by the rule of the run folder (sim::log::parse_done).
using log::DoneLines;
using log::parse_done;

}  // namespace sim::gui::replay
