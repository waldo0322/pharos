// SPDX-License-Identifier: MIT
// Atomic editor save (CH13 13.3.3). Write a new temporary file exclusively in the destination folder,
// flush it, then move it to the destination in one step. On failure the original file stays in place
// and the caller keeps the edits.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace sim::gui::editor {

// NO_PATH and STANDARD_FILE are refusals of the editor before any write (editor_service.hpp).
// CREATE is the failed move of a create-only save.
enum class SaveError : std::uint8_t { NONE, WRITE, FLUSH, RENAME, CREATE, NO_PATH, STANDARD_FILE };
std::string_view save_error_key(SaveError e) noexcept;  // string-table key (src/gui/strings/en_editor.toml)

struct SaveOutcome {
  SaveError error = SaveError::NONE;
  std::uint32_t os_error = 0;  // operating-system code of the failing step (0 when unavailable)
  std::filesystem::path left;  // the temporary file, if it could not be removed after the failure
  bool ok() const noexcept { return error == SaveError::NONE; }
};

// With allow_replace the move replaces an existing file. A create-only move fails if the target exists.
// A busy flush or move is retried up to 10 times at intervals of 20 ms.
SaveOutcome save_file_atomic(const std::filesystem::path& file, std::string_view bytes, bool allow_replace = true);

}  // namespace sim::gui::editor
